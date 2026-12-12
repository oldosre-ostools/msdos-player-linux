/*
	Sound Blaster 16, OPL3 and PC speaker; see sound.h.
*/

#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <atomic>
#include "sound.h"
extern "C" {
#include "nuked_opl3/opl3.h"
#include "dbopl/dbopl_api.h"
}

#if !defined(_WIN32) || defined(MSDOS_SDL_AUDIO)
#define USE_SDL_AUDIO
// compat/w32_audio.cpp (SDL2)
bool w32_audio_open(int rate, void (*pull)(int16_t *out, int frames));
void w32_audio_close();
#endif

#define RATE		44100
#define DBOPL_GAIN	1.0	// DBOPL's level, relative to Nuked OPL3
#define PIT_HZ		1193182ULL

static bool enabled = false;
static sound_hooks hooks;
static sound_time t_base;		// time of output sample 0
static unsigned long long produced;	// output samples rendered
static FILE *wav = NULL;
static unsigned long long wav_frames;
static char blaster_env[64];

// ---------------------------------------------------------------------------
// output ring (CPU thread -> audio thread)
// ---------------------------------------------------------------------------

#define RING_FRAMES	32768		// ~0.74 s
#define PREFILL		2048		// ~46 ms before playback starts
static int16_t ring[RING_FRAMES * 2];
static std::atomic<unsigned> ring_w{0}, ring_r{0};
static bool host_open = false;

static void ring_put(const int16_t *s, int frames)
{
	unsigned w = ring_w.load(std::memory_order_relaxed);
	unsigned r = ring_r.load(std::memory_order_acquire);
	if(!host_open) {
		return;
	}
	for(int i = 0; i < frames; i++) {
		if(w - r >= RING_FRAMES - 1) {
			break;	// the host stopped consuming: drop
		}
		ring[(w % RING_FRAMES) * 2 + 0] = s[i * 2 + 0];
		ring[(w % RING_FRAMES) * 2 + 1] = s[i * 2 + 1];
		w++;
	}
	ring_w.store(w, std::memory_order_release);
}

void sound_pull(int16_t *out, int frames)
{
	static bool playing = false;
	unsigned r = ring_r.load(std::memory_order_relaxed);
	unsigned w = ring_w.load(std::memory_order_acquire);
	unsigned avail = w - r;
	if(!playing && avail >= PREFILL) {
		playing = true;
	}
	int n = 0;
	if(playing) {
		// keep latency bounded if the emulation ran ahead
		if(avail > PREFILL * 4) {
			r = w - PREFILL * 2;
			avail = PREFILL * 2;
		}
		n = (int)((unsigned)frames < avail ? (unsigned)frames : avail);
		for(int i = 0; i < n; i++) {
			out[i * 2 + 0] = ring[(r % RING_FRAMES) * 2 + 0];
			out[i * 2 + 1] = ring[(r % RING_FRAMES) * 2 + 1];
			r++;
		}
		if(n < frames) {
			playing = false;	// underrun: build up the buffer again
		}
		ring_r.store(r, std::memory_order_release);
	}
	memset(out + n * 2, 0, (frames - n) * 4);
}

#ifndef USE_SDL_AUDIO
// waveOut, fed from the CPU thread (Windows builds without SDL2)
#define WO_BUFS		4
#define WO_FRAMES	1024
static HWAVEOUT wo = NULL;
static WAVEHDR wo_hdr[WO_BUFS];
static int16_t wo_data[WO_BUFS][WO_FRAMES * 2];
static bool wo_queued[WO_BUFS];

static bool host_audio_open()
{
	WAVEFORMATEX f;
	memset(&f, 0, sizeof(f));
	f.wFormatTag = WAVE_FORMAT_PCM;
	f.nChannels = 2;
	f.nSamplesPerSec = RATE;
	f.wBitsPerSample = 16;
	f.nBlockAlign = 4;
	f.nAvgBytesPerSec = RATE * 4;
	if(waveOutOpen(&wo, WAVE_MAPPER, &f, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
		wo = NULL;
		return false;
	}
	for(int i = 0; i < WO_BUFS; i++) {
		memset(&wo_hdr[i], 0, sizeof(WAVEHDR));
		wo_hdr[i].lpData = (LPSTR)wo_data[i];
		wo_hdr[i].dwBufferLength = sizeof(wo_data[i]);
		waveOutPrepareHeader(wo, &wo_hdr[i], sizeof(WAVEHDR));
		wo_queued[i] = false;
	}
	return true;
}

static void host_audio_feed()
{
	if(wo == NULL) {
		return;
	}
	for(int i = 0; i < WO_BUFS; i++) {
		if(wo_queued[i] && !(wo_hdr[i].dwFlags & WHDR_DONE)) {
			continue;
		}
		unsigned avail = ring_w.load() - ring_r.load();
		bool all_idle = true;
		for(int j = 0; j < WO_BUFS; j++) {
			if(wo_queued[j] && !(wo_hdr[j].dwFlags & WHDR_DONE)) all_idle = false;
		}
		if(avail < WO_FRAMES && !all_idle) {
			return;	// wait for a full buffer while something still plays
		}
		if(avail == 0) {
			return;
		}
		sound_pull(wo_data[i], WO_FRAMES);
		wo_hdr[i].dwFlags &= ~WHDR_DONE;
		waveOutWrite(wo, &wo_hdr[i], sizeof(WAVEHDR));
		wo_queued[i] = true;
	}
}

static void host_audio_close()
{
	if(wo != NULL) {
		waveOutReset(wo);
		for(int i = 0; i < WO_BUFS; i++) {
			waveOutUnprepareHeader(wo, &wo_hdr[i], sizeof(WAVEHDR));
		}
		waveOutClose(wo);
		wo = NULL;
	}
}
#else
static bool host_audio_open() { return w32_audio_open(RATE, sound_pull); }
static void host_audio_feed() {}
static void host_audio_close() { w32_audio_close(); }
#endif

// ---------------------------------------------------------------------------
// WAV dump
// ---------------------------------------------------------------------------

static void wav_header()
{
	if(wav == NULL) {
		return;
	}
	unsigned data = (unsigned)(wav_frames * 4);
	unsigned char h[44];
	memcpy(h, "RIFF", 4);
	unsigned v = 36 + data;
	memcpy(h + 4, &v, 4);
	memcpy(h + 8, "WAVEfmt ", 8);
	v = 16; memcpy(h + 16, &v, 4);
	unsigned short s = 1; memcpy(h + 20, &s, 2);	// PCM
	s = 2; memcpy(h + 22, &s, 2);
	v = RATE; memcpy(h + 24, &v, 4);
	v = RATE * 4; memcpy(h + 28, &v, 4);
	s = 4; memcpy(h + 32, &s, 2);
	s = 16; memcpy(h + 34, &s, 2);
	memcpy(h + 36, "data", 4);
	memcpy(h + 40, &data, 4);
	long pos = ftell(wav);
	fseek(wav, 0, SEEK_SET);
	fwrite(h, 1, 44, wav);
	fseek(wav, pos, SEEK_SET);
	fflush(wav);
}

// ---------------------------------------------------------------------------
// timed level changes (PC speaker, direct DAC writes)
// ---------------------------------------------------------------------------

struct spk_state {
	sound_time t;
	int port61;
	int mode;
	unsigned count;
	sound_time start;
	bool running;
};
#define SPK_EVENTS 4096
static spk_state spk_ev[SPK_EVENTS];
static unsigned spk_head = 0, spk_tail = 0;	// pending events
static spk_state spk_cur;
static bool spk_used = false;
static double spk_dc_x = 0, spk_dc_y = 0;

static int spk_level(const spk_state &s, sound_time t)
{
	if(!(s.port61 & 2)) {
		return 0;
	}
	if(!(s.port61 & 1) || !s.running || s.count == 0) {
		// counter gated off: OUT2 rests high (mode 0: low until counted)
		return s.mode == 0 && s.running ? 0 : 1;
	}
	sound_time e = (t > s.start) ? t - s.start : 0;
	switch(s.mode) {
	case 3:
		return (e % s.count) < (s.count + 1) / 2;
	case 2:
		return (e % s.count) != s.count - 1;
	case 0:
	case 1:
		return e >= s.count;
	default:
		return e != s.count;
	}
}

void sound_speaker(sound_time now, int port61, int pit2_mode, unsigned pit2_count, sound_time pit2_start, bool pit2_running)
{
	spk_state s = { now, port61, pit2_mode, pit2_count, pit2_start, pit2_running };
	if(port61 & 2) {
		spk_used = true;
	}
	if(spk_head - spk_tail < SPK_EVENTS) {
		spk_ev[spk_head++ % SPK_EVENTS] = s;
	}
}

bool sound_owns_speaker()
{
	return host_open;
}

// average speaker level over [t0, t1), in -1..1 around the resting level
static double spk_sample(sound_time t0, sound_time t1)
{
	const int SUB = 8;
	double sum = 0;
	for(int i = 0; i < SUB; i++) {
		sound_time t = t0 + (t1 - t0) * i / SUB;
		while(spk_tail != spk_head && spk_ev[spk_tail % SPK_EVENTS].t <= t) {
			spk_cur = spk_ev[spk_tail++ % SPK_EVENTS];
		}
		sum += spk_level(spk_cur, t);
	}
	double x = sum / SUB;
	// remove the DC offset (a speaker at rest is silent at either level)
	double y = x - spk_dc_x + 0.9995 * spk_dc_y;
	spk_dc_x = x;
	spk_dc_y = y;
	return y;
}

// ---------------------------------------------------------------------------
// OPL3
// ---------------------------------------------------------------------------

// two emulators: Nuked OPL3 (accurate, the default; also what DOSBox Staging
// uses now) or DOSBox's DBOPL (MSDOS_OPL=dosbox: lighter, the sound of
// DOSBox 0.74)
static opl3_chip opl;
static bool opl_dbopl = false;
static bool opl_used = false;
static uint16_t opl_addr[2];
static uint8_t opl_t1, opl_t2, opl_ctrl, opl_status;
static sound_time opl_t1_start, opl_t2_start;

// Each access to the chip takes ISA bus time (about 1 us), and programs
// time the chip's timers with loops of port reads, as the AdLib guide does;
// with the reads emulated much faster than that, a fast host could read the
// status before the timer runs out. So the chip's clock advances by one PIT
// tick (0.84 us) per access, and by real time, whichever is ahead.
static sound_time opl_bus;

static sound_time opl_clock(sound_time now)
{
	if(opl_bus < now) {
		opl_bus = now;
	}
	return ++opl_bus;
}

static void opl_timers(sound_time now)
{
	// timer 1 counts 80 us steps, timer 2 320 us steps, from the preset to 256
	if((opl_ctrl & 0x01) && !(opl_ctrl & 0x40)) {
		sound_time period = (256 - opl_t1) * PIT_HZ * 80 / 1000000;
		if(now - opl_t1_start >= period) {
			opl_status |= 0xc0;
		}
	}
	if((opl_ctrl & 0x02) && !(opl_ctrl & 0x20)) {
		sound_time period = (256 - opl_t2) * PIT_HZ * 320 / 1000000;
		if(now - opl_t2_start >= period) {
			opl_status |= 0xa0;
		}
	}
}

static void opl_write(int bank, uint8_t val, sound_time now)
{
	uint16_t reg = opl_addr[bank];
	if(bank == 0) {
		switch(reg) {
		case 0x02: opl_t1 = val; break;
		case 0x03: opl_t2 = val; break;
		case 0x04:
			if(val & 0x80) {
				opl_status = 0;	// reset the timer flags
				return;
			}
			if((val & 0x01) && !(opl_ctrl & 0x01)) opl_t1_start = now;
			if((val & 0x02) && !(opl_ctrl & 0x02)) opl_t2_start = now;
			opl_ctrl = val;
			return;
		}
	}
	if(!opl_used) {
		opl_used = true;
	}
	if(opl_dbopl) {
		dbopl_write(reg, val);
	} else {
		OPL3_WriteReg(&opl, reg, val);
	}
}

// ---------------------------------------------------------------------------
// Sound Blaster 16
// ---------------------------------------------------------------------------

static unsigned sb_base = 0x220;
static int sb_irq = 5, sb_dma8 = 1, sb_dma16 = 5;

static struct {
	// DSP
	bool reset_pending;
	uint8_t out[64];
	int out_r, out_w;
	uint8_t cmd;
	int need, have;
	uint8_t param[4];
	uint8_t test_reg;
	bool speaker;
	uint8_t time_constant;
	unsigned rate;		// frames per second
	unsigned block_size;	// units, for 0x1C/0x90/0x91 (from 0x48)
	// mixer
	uint8_t mix_addr;
	uint8_t mix[256];
	uint8_t irq_status;	// mixer 82h: bit 0 8-bit, bit 1 16-bit
	// DMA playback
	bool active, paused, autoinit, is16, stereo, sign, exit_autoinit, silence;
	int units_per_frame;
	long block_len, block_left;
	double pos;
	int16_t prev[2], cur[2];
	bool rate_from_tc;	// last set by 40h (else by 41h/42h)
} sb;

// direct DAC writes (command 10h), timed like the speaker
struct dac_event { sound_time t; int16_t v; };
#define DAC_EVENTS 8192
static dac_event dac_ev[DAC_EVENTS];
static unsigned dac_head = 0, dac_tail = 0;
static int16_t dac_cur = 0;
static sound_time dac_last = 0;

static inline int vol5(uint8_t reg)	// CT1745 volume register -> 0..31
{
	return reg >> 3;
}

static inline double gain(int v)
{
	// 2 dB steps, 31 = 0 dB, 0 = mute
	return v == 0 ? 0.0 : pow(10.0, (v - 31) * 2.0 / 20.0);
}

static void sb_mixer_reset()
{
	memset(sb.mix, 0, sizeof(sb.mix));
	// full volume, unlike the chip's -14 dB, so output is not unexpectedly quiet
	for(int r = 0x30; r <= 0x35; r++) sb.mix[r] = 0xf8;
	sb.mix[0x22] = sb.mix[0x04] = sb.mix[0x26] = 0xff;
	sb.mix[0x80] = (sb_irq == 2) ? 1 : (sb_irq == 5) ? 2 : (sb_irq == 7) ? 4 : 8;
	sb.mix[0x81] = (uint8_t)((1 << sb_dma8) | (1 << sb_dma16));
}

static void sb_out(uint8_t v)
{
	if(((sb.out_w + 1) & 63) != sb.out_r) {
		sb.out[sb.out_w] = v;
		sb.out_w = (sb.out_w + 1) & 63;
	}
}

static void sb_reset()
{
	sb.out_r = sb.out_w = 0;
	sb.need = sb.have = 0;
	sb.cmd = 0;
	sb.active = sb.paused = false;
	sb.speaker = false;
	sb.irq_status = 0;
	sb.rate_from_tc = true;
	dac_tail = dac_head;
	dac_cur = 0;
	sb.prev[0] = sb.prev[1] = sb.cur[0] = sb.cur[1] = 0;
	sb.rate = 22050;
	sb.block_size = 0x800;
	sb_out(0xaa);
}

static void sb_irq_raise(int bit)
{
	sb.irq_status |= bit;
	hooks.irq(sb_irq);
}

static void sb_start(bool is16, bool autoinit, bool stereo, bool sign, long len)
{
	sb.is16 = is16;
	sb.autoinit = autoinit;
	sb.stereo = stereo;
	sb.sign = sign;
	sb.units_per_frame = stereo ? 2 : 1;
	sb.block_len = len;
	sb.block_left = len;
	sb.active = true;
	sb.paused = false;
	sb.exit_autoinit = false;
	sb.silence = false;
	sb.pos = 1.0;	// fetch a frame at once
}

static unsigned sb_rate_from_tc()
{
	unsigned r = 1000000 / (256 - sb.time_constant);
	// SB Pro stereo: the time constant is for the interleaved byte rate
	if(sb.mix[0x0e] & 0x02) {
		r /= 2;
	}
	return r ? r : 1;
}

// fetch one frame from DMA into sb.cur; false if DMA has nothing for us
static bool sb_fetch()
{
	if(sb.silence) {
		sb.cur[0] = sb.cur[1] = 0;
	} else {
		uint8_t buf[8];
		bool tc = false;
		int units = sb.units_per_frame;
		int n = hooks.dma_read(sb.is16 ? sb_dma16 : sb_dma8, buf, units, &tc);
		if(n < units) {
			return false;
		}
		for(int c = 0; c < 2; c++) {
			int i = sb.stereo ? c : 0;
			int v;
			if(sb.is16) {
				v = (int16_t)(buf[i * 2] | (buf[i * 2 + 1] << 8));
				if(!sb.sign) v -= 32768;
			} else {
				v = buf[i];
				v = sb.sign ? (int8_t)v * 256 : (v - 128) * 256;
			}
			sb.cur[c] = (int16_t)v;
		}
	}
	sb.block_left -= sb.units_per_frame;
	if(sb.block_left <= 0) {
		sb_irq_raise(sb.is16 ? 2 : 1);
		if(sb.autoinit && !sb.exit_autoinit) {
			sb.block_left += sb.block_len;
		} else {
			sb.active = false;
		}
	}
	return true;
}

static sound_time sb_now;

static void sb_dsp_command()
{
	uint8_t *p = sb.param;
	switch(sb.cmd) {
	case 0x10:	// direct 8-bit output
		if(dac_head - dac_tail < DAC_EVENTS) {
			dac_ev[dac_head++ % DAC_EVENTS] = { sb_now, (int16_t)((p[0] - 128) * 256) };
		}
		break;
	case 0x14: case 0x15:	// 8-bit single-cycle DMA
		if(sb.rate_from_tc) sb.rate = sb_rate_from_tc();
		sb_start(false, false, (sb.mix[0x0e] & 2) != 0, false, (p[0] | (p[1] << 8)) + 1);
		break;
	case 0x1c:	// 8-bit auto-init DMA
		if(sb.rate_from_tc) sb.rate = sb_rate_from_tc();
		sb_start(false, true, (sb.mix[0x0e] & 2) != 0, false, sb.block_size);
		break;
	case 0x20:	// direct input
		sb_out(0x80);
		break;
	case 0x40:	// time constant
		sb.time_constant = p[0];
		sb.rate_from_tc = true;
		sb.rate = sb_rate_from_tc();
		break;
	case 0x41: case 0x42:	// output/input sample rate (SB16)
		sb.rate = (p[0] << 8) | p[1];
		if(sb.rate == 0) sb.rate = 1;
		sb.rate_from_tc = false;
		break;
	case 0x45:	// continue 8-bit auto-init
	case 0x47:	// continue 16-bit auto-init
		sb.autoinit = true;
		sb.exit_autoinit = false;
		break;
	case 0x48:	// block size
		sb.block_size = (p[0] | (p[1] << 8)) + 1;
		break;
	case 0x80:	// silence
		if(sb.rate_from_tc) sb.rate = sb_rate_from_tc();
		sb_start(false, false, false, false, (p[0] | (p[1] << 8)) + 1);
		sb.silence = true;
		break;
	case 0x90:	// high-speed 8-bit auto-init
		if(sb.rate_from_tc) sb.rate = sb_rate_from_tc();
		sb_start(false, true, (sb.mix[0x0e] & 2) != 0, false, sb.block_size);
		break;
	case 0x91:	// high-speed 8-bit single-cycle
		if(sb.rate_from_tc) sb.rate = sb_rate_from_tc();
		sb_start(false, false, (sb.mix[0x0e] & 2) != 0, false, sb.block_size);
		break;
	case 0xd0: case 0xd5:	// pause DMA
		sb.paused = true;
		break;
	case 0xd4: case 0xd6:	// continue DMA
		sb.paused = false;
		break;
	case 0xd1:
		sb.speaker = true;
		break;
	case 0xd3:
		sb.speaker = false;
		break;
	case 0xd8:
		sb_out(sb.speaker ? 0xff : 0x00);
		break;
	case 0xd9: case 0xda:	// leave auto-init after this block
		sb.exit_autoinit = true;
		break;
	case 0xe0:	// DSP identification
		sb_out((uint8_t)~p[0]);
		break;
	case 0xe1:	// version 4.05 (SB16)
		sb_out(4);
		sb_out(5);
		break;
	case 0xe3: {
		const char *s = "COPYRIGHT (C) CREATIVE TECHNOLOGY LTD, 1992.";
		for(; *s; s++) sb_out((uint8_t)*s);
		sb_out(0);
		break;
	}
	case 0xe4:
		sb.test_reg = p[0];
		break;
	case 0xe8:
		sb_out(sb.test_reg);
		break;
	case 0xf2:
		sb_irq_raise(1);
		break;
	case 0xf3:
		sb_irq_raise(2);
		break;
	case 0xf8:
		sb_out(0);
		break;
	default:
		if(sb.cmd >= 0xb0 && sb.cmd <= 0xcf && !(sb.cmd & 0x08)) {
			// SB16 DMA: B0h-BFh 16-bit, C0h-CFh 8-bit; bit 2 auto-init
			bool is16 = sb.cmd < 0xc0;
			long len = (p[1] | (p[2] << 8)) + 1;
			bool autoinit = (sb.cmd & 0x04) != 0;
			sb_start(is16, autoinit, (p[0] & 0x20) != 0, (p[0] & 0x10) != 0, len);
		}
		break;
	}
}

static int sb_params(uint8_t cmd)
{
	switch(cmd) {
	case 0x10: case 0x38: case 0x40: case 0xe0: case 0xe4:
		return 1;
	case 0x14: case 0x15: case 0x16: case 0x17: case 0x24: case 0x2c:
	case 0x41: case 0x42: case 0x48: case 0x74: case 0x75: case 0x76: case 0x77: case 0x80:
		return 2;
	}
	if(cmd >= 0xb0 && cmd <= 0xcf) {
		return 3;
	}
	return 0;
}

static void sb_mixer_write(uint8_t val)
{
	uint8_t a = sb.mix_addr;
	if(a == 0x00) {
		sb_mixer_reset();
		return;
	}
	sb.mix[a] = val;
	// SB Pro registers mirror into the SB16 ones (4-bit left/right)
	switch(a) {
	case 0x22: sb.mix[0x30] = (val & 0xf0) | 0x08; sb.mix[0x31] = (uint8_t)((val << 4) | 0x08); break;
	case 0x04: sb.mix[0x32] = (val & 0xf0) | 0x08; sb.mix[0x33] = (uint8_t)((val << 4) | 0x08); break;
	case 0x26: sb.mix[0x34] = (val & 0xf0) | 0x08; sb.mix[0x35] = (uint8_t)((val << 4) | 0x08); break;
	}
}

static uint8_t sb_mixer_read()
{
	if(sb.mix_addr == 0x82) {
		return (uint8_t)(sb.irq_status & 3);
	}
	return sb.mix[sb.mix_addr];
}

// ---------------------------------------------------------------------------
// rendering
// ---------------------------------------------------------------------------

static void render(int frames, sound_time t0)
{
	static int16_t buf[4096 * 2];
	double g_master[2] = { gain(vol5(sb.mix[0x30])), gain(vol5(sb.mix[0x31])) };
	double g_voice[2] = { gain(vol5(sb.mix[0x32])), gain(vol5(sb.mix[0x33])) };
	double g_fm[2] = { gain(vol5(sb.mix[0x34])), gain(vol5(sb.mix[0x35])) };
	double step = (double)sb.rate / RATE;
	static int fm_block[4096 * 2];
	if(opl_used && opl_dbopl) {
		dbopl_generate(fm_block, frames);
	}
	for(int i = 0; i < frames; i++) {
		double out[2] = { 0, 0 };
		// Sound Blaster DMA
		if(sb.active && !sb.paused) {
			sb.pos += step;
			while(sb.pos >= 1.0 && sb.active) {
				sb.pos -= 1.0;
				sb.prev[0] = sb.cur[0];
				sb.prev[1] = sb.cur[1];
				if(!sb_fetch()) {
					sb.pos = 0;	// DMA not ready: hold
					break;
				}
			}
			for(int c = 0; c < 2; c++) {
				double v = sb.prev[c] + (sb.cur[c] - sb.prev[c]) * sb.pos;
				out[c] += v * g_voice[c];
			}
		} else if(dac_cur != 0 || dac_tail != dac_head) {
			// direct DAC: the value written last before this sample
			sound_time t = t0 + (sound_time)((double)(i + 1) * PIT_HZ / RATE);
			while(dac_tail != dac_head && dac_ev[dac_tail % DAC_EVENTS].t <= t) {
				dac_cur = dac_ev[dac_tail++ % DAC_EVENTS].v;
				dac_last = t;
			}
			if(t - dac_last > PIT_HZ / 10) {
				dac_cur = 0;	// streaming stopped: back to silence
			}
			for(int c = 0; c < 2; c++) out[c] += dac_cur * g_voice[c];
		}
		// FM
		if(opl_used) {
			if(opl_dbopl) {
				for(int c = 0; c < 2; c++) out[c] += fm_block[i * 2 + c] * DBOPL_GAIN * g_fm[c];
			} else {
				int16_t fm[2];
				OPL3_GenerateResampled(&opl, fm);
				for(int c = 0; c < 2; c++) out[c] += fm[c] * g_fm[c];
			}
		}
		// PC speaker (not affected by the Sound Blaster mixer)
		double spk = 0;
		if(spk_used) {
			sound_time a = t0 + (sound_time)((double)i * PIT_HZ / RATE);
			sound_time b = t0 + (sound_time)((double)(i + 1) * PIT_HZ / RATE);
			spk = spk_sample(a, b) * 6000.0;
		}
		for(int c = 0; c < 2; c++) {
			double v = out[c] * g_master[c] + spk;
			if(v > 32767) v = 32767;
			if(v < -32768) v = -32768;
			buf[i * 2 + c] = (int16_t)v;
		}
	}
	ring_put(buf, frames);
	if(wav != NULL) {
		fwrite(buf, 4, frames, wav);
		wav_frames += frames;
		if(wav_frames % RATE < (unsigned)frames) {
			wav_header();	// keep the file valid as it grows
		}
	}
}

void sound_update(sound_time now)
{
	if(!enabled && !spk_used) {
		return;
	}
	if(now < t_base) {
		return;
	}
	unsigned long long target = (now - t_base) * RATE / PIT_HZ;
	if(target <= produced) {
		host_audio_feed();
		return;
	}
	unsigned long long n = target - produced;
	if(n > RATE / 10) {
		// the host stalled: skip what cannot be played in time anyway
		produced = target - RATE / 10;
		n = RATE / 10;
	}
	while(n > 0) {
		int chunk = n > 4096 ? 4096 : (int)n;
		sound_time t0 = t_base + produced * PIT_HZ / RATE;
		render(chunk, t0);
		produced += chunk;
		n -= chunk;
	}
	host_audio_feed();
}

// ---------------------------------------------------------------------------
// ports
// ---------------------------------------------------------------------------

bool sound_io_read(unsigned port, sound_time now, uint8_t *val)
{
	if(!enabled) {
		return false;
	}
	// FM status at 388h/38Ah, base+0/2/8 (OPL3: bits 1-2 read 0)
	if(port == 0x388 || port == 0x38a || port == sb_base || port == sb_base + 2 || port == sb_base + 8) {
		opl_timers(opl_clock(now));
		*val = opl_status;
		return true;
	}
	if(port == 0x389 || port == 0x38b || port == sb_base + 1 || port == sb_base + 3 || port == sb_base + 9) {
		*val = 0xff;
		return true;
	}
	if(port < sb_base || port >= sb_base + 0x10) {
		return false;
	}
	switch(port - sb_base) {
	case 0x05:
		*val = sb_mixer_read();
		return true;
	case 0x04:
		*val = sb.mix_addr;
		return true;
	case 0x06:
		*val = 0xff;
		return true;
	case 0x0a:	// read data
		if(sb.out_r != sb.out_w) {
			*val = sb.out[sb.out_r];
			sb.out_r = (sb.out_r + 1) & 63;
		} else {
			*val = 0;
		}
		return true;
	case 0x0c:	// write buffer status: always ready
		*val = 0x7f;
		return true;
	case 0x0e:	// read buffer status; acknowledges the 8-bit interrupt
		sb.irq_status &= ~1;
		*val = (sb.out_r != sb.out_w) ? 0xff : 0x7f;
		return true;
	case 0x0f:	// acknowledges the 16-bit interrupt
		sb.irq_status &= ~2;
		*val = 0xff;
		return true;
	}
	*val = 0xff;
	return true;
}

bool sound_io_write(unsigned port, uint8_t val, sound_time now)
{
	if(!enabled) {
		return false;
	}
	// FM: 388h-38Bh, and base+0..3 / base+8..9 on the card
	int fm = -1;
	if(port >= 0x388 && port <= 0x38b) fm = port - 0x388;
	else if(port >= sb_base && port <= sb_base + 3) fm = port - sb_base;
	else if(port == sb_base + 8 || port == sb_base + 9) fm = port - sb_base - 8;
	if(fm >= 0) {
		int bank = fm >> 1;
		now = opl_clock(now);
		if(fm & 1) {
			opl_write(bank, val, now);
		} else {
			opl_addr[bank] = (uint16_t)(val | (bank << 8));
		}
		return true;
	}
	if(port < sb_base || port >= sb_base + 0x10) {
		return false;
	}
	switch(port - sb_base) {
	case 0x04:
		sb.mix_addr = val;
		return true;
	case 0x05:
		sb_mixer_write(val);
		return true;
	case 0x06:	// DSP reset: 1 then 0
		if(val & 1) {
			sb.reset_pending = true;
		} else if(sb.reset_pending) {
			sb.reset_pending = false;
			sb_reset();
		}
		return true;
	case 0x0c:	// command / data
		if(sb.need > sb.have) {
			sb.param[sb.have++] = val;
		} else {
			sb.cmd = val;
			sb.need = sb_params(val);
			sb.have = 0;
		}
		if(sb.have == sb.need) {
			sb_now = now;
			sb_dsp_command();
			sb.need = sb.have = 0;
		}
		return true;
	}
	return true;
}

// ---------------------------------------------------------------------------

static void parse_blaster(const char *s)
{
	for(const char *p = s; *p; p++) {
		char c = *p & ~0x20;
		if(p != s && p[-1] != ' ') {
			continue;
		}
		switch(c) {
		case 'A': sb_base = (unsigned)strtoul(p + 1, NULL, 16); break;
		case 'I': sb_irq = atoi(p + 1); break;
		case 'D': sb_dma8 = atoi(p + 1); break;
		case 'H': sb_dma16 = atoi(p + 1); break;
		}
	}
	if(sb_base < 0x200 || sb_base > 0x2f0) sb_base = 0x220;
	if(sb_irq != 2 && sb_irq != 5 && sb_irq != 7 && sb_irq != 10) sb_irq = 5;
	if(sb_dma8 < 0 || sb_dma8 > 3) sb_dma8 = 1;
	if(sb_dma16 < 5 || sb_dma16 > 7) sb_dma16 = 5;
	if(sb_irq == 2) sb_irq = 9;	// IRQ 2 arrives as IRQ 9 on an AT
}

bool sound_init(const sound_hooks *h, sound_time now)
{
	hooks = *h;
	t_base = now;
	produced = 0;
	const char *e = getenv("MSDOS_SOUND");
	enabled = !(e && strcmp(e, "0") == 0);
	const char *b = getenv("BLASTER");
	if(b && *b) {
		parse_blaster(b);
	}
	snprintf(blaster_env, sizeof(blaster_env), "A%x I%d D%d H%d P330 T6", sb_base, sb_irq == 9 ? 2 : sb_irq, sb_dma8, sb_dma16);
	const char *o = getenv("MSDOS_OPL");
	opl_dbopl = o && (strcmp(o, "dosbox") == 0 || strcmp(o, "dbopl") == 0);
	if(opl_dbopl) {
		dbopl_init(RATE);
	} else {
		OPL3_Reset(&opl, RATE);
	}
	sb_mixer_reset();
	sb_reset();
	sb.out_r = sb.out_w = 0;	// no AAh until a reset
	const char *w = getenv("MSDOS_SOUND_WAV");
	if(w && *w) {
		wav = fopen(w, "wb");
		if(wav) {
			wav_frames = 0;
			wav_header();
			fseek(wav, 44, SEEK_SET);
		}
	}
	host_open = host_audio_open();
	if(!host_open && wav != NULL) {
		host_open = false;
	}
	return enabled;
}

void sound_shutdown()
{
	host_audio_close();
	host_open = false;
	if(wav != NULL) {
		wav_header();
		fclose(wav);
		wav = NULL;
	}
}

bool sound_enabled()
{
	return enabled;
}

const char *sound_blaster_env()
{
	return blaster_env;
}
