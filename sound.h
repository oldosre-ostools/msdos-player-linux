/*
	Sound: Sound Blaster 16 (DSP 4.05, CT1745 mixer), OPL3 FM synthesis
	(AdLib compatible, Nuked OPL3) and, on POSIX, the PC speaker, mixed
	into one 44.1 kHz stereo stream for the host's audio device.

	Everything runs on the CPU thread, timed by the PIT clock (1.193182 MHz
	ticks, as msdos.cpp's pit_now()): port accesses act at once and
	sound_update() renders the samples up to the current time, reading
	Sound Blaster DMA as it goes and raising its interrupts on time. The
	host's audio thread only drains a ring buffer.

	Settings (environment):
	  MSDOS_SOUND=0          no Sound Blaster/AdLib (ports read FFh)
	  MSDOS_SOUND_WAV=file   also write everything played to a WAV file
	  BLASTER                if set, its A/I/D/H values configure the card;
	                         otherwise BLASTER=A220 I5 D1 H5 P330 T6 is
	                         put into the DOS environment
*/

#ifndef SOUND_H
#define SOUND_H

#include <stdint.h>

typedef unsigned long long sound_time;	// PIT ticks

struct sound_hooks {
	// raise an interrupt request line (IRQ 0-15)
	void (*irq)(int irq);
	// memory -> device DMA on channel 0-7: up to 'units' transfers (bytes on
	// channels 0-3, words on 5-7, stored little-endian in buf). Returns the
	// number done; *tc is set when the count ran out (terminal count).
	int (*dma_read)(int channel, uint8_t *buf, int units, bool *tc);
};

bool sound_init(const sound_hooks *hooks, sound_time now);
void sound_shutdown();
bool sound_enabled();
const char *sound_blaster_env();

void sound_update(sound_time now);
bool sound_io_read(unsigned port, sound_time now, uint8_t *val);
bool sound_io_write(unsigned port, uint8_t val, sound_time now);

// PC speaker: port 61h bits 0-1 and counter 2's mode, count and start
void sound_speaker(sound_time now, int port61, int pit2_mode, unsigned pit2_count, sound_time pit2_start, bool pit2_running);
// true when the mixer plays the speaker (an audio device is open); msdos.cpp's
// own beep code (Windows waveOut) then stays quiet
bool sound_owns_speaker();

// host side: called by the audio backend for 'frames' stereo frames
void sound_pull(int16_t *out, int frames);

#endif
