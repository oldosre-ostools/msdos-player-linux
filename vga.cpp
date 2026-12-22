/*
	VGA graphics modes; see vga.h.
*/

#include <string.h>
#include <math.h>
#include "vga.h"
#include "vga_tables.h"
#include "vga_font.h"

// emulator state that lives in msdos.cpp
extern uint8_t mem[];
extern uint8_t crtc_regs[32];
extern uint8_t vga_attrib_regs[32];
extern uint8_t vga_seq_regs[8];
extern uint8_t vga_gfx_regs[16];
extern uint8_t vga_dac_regs[0x300];
extern uint8_t vga_pixel_mask;
extern uint8_t vga_ctrl;

uint32_t vga_win_lo = 0, vga_win_size = 0;
void cpu_fetch_flush();	// msdos.cpp: code is read through a page pointer

// video memory: one buffer, interleaved by plane (byte = offset * 4 + plane),
// as on the SVGA chips, so that in their 256-colour and direct-colour modes
// CPU addresses are simply linear; 256 KB on a VGA, up to 4 MB with SVGA
#define VRAM_MAX	0x400000
static uint8_t vram_buf[VRAM_MAX];
static uint32_t vram_mask = 0x3ffff;	// size - 1
#define VP(p, off)	vram_buf[((((uint32_t)(off)) << 2) | (p)) & vram_mask]
static uint8_t latch[4];
static int cur_mode = 3;
// of cur_mode: 0 text, 1 CGA, 2 planar, 3 packed (VGA chain-4), and the SVGA
// ones: 4 packed 8 bpp (linear), 5 planar 16 colours (planes over 64 KB),
// 6 direct colour (15, 16, 32 bpp)
static int model = 0;
static const vga_mode_regs *cur_regs = NULL;
static vga_bios_mode bios;

// ---------------------------------------------------------------------------
// SVGA: ET4000 and S3 Trio64
// ---------------------------------------------------------------------------

int vga_svga = SVGA_NONE;
uint32_t vga_vram_size = 0x40000;
uint32_t vga_lfb_base = 0, vga_lfb_size = 0;
bool vga_dac_8bit = false;

static uint8_t crtc_ext[256];		// CRTC 19h-FFh (the rest: crtc_regs)
static uint8_t et_segment = 0;		// ET4000 3CDh: read bank << 4 | write bank
static uint8_t et_key_3bf = 0, et_key_3d8 = 0;
static int s3_bank = 0;
static const vga_vbe_mode *svga_cur = NULL;

static const vga_vbe_mode svga_modes[] = {
	// Tseng ET4000 BIOS modes (INT 10h AH=00h)
	{0x29,  800,  600, 4, SVGA_ET4000},
	{0x2d,  640,  350, 8, SVGA_ET4000},
	{0x2e,  640,  480, 8, SVGA_ET4000},
	{0x2f,  640,  400, 8, SVGA_ET4000},
	{0x30,  800,  600, 8, SVGA_ET4000},
	{0x37, 1024,  768, 4, SVGA_ET4000},
	{0x38, 1024,  768, 8, SVGA_ET4000},
	// S3 Trio64 VESA modes
	{0x100,  640,  400,  8, SVGA_S3},
	{0x101,  640,  480,  8, SVGA_S3},
	{0x102,  800,  600,  4, SVGA_S3},
	{0x103,  800,  600,  8, SVGA_S3},
	{0x104, 1024,  768,  4, SVGA_S3},
	{0x105, 1024,  768,  8, SVGA_S3},
	{0x106, 1280, 1024,  4, SVGA_S3},
	{0x107, 1280, 1024,  8, SVGA_S3},
	{0x10d,  320,  200, 15, SVGA_S3},
	{0x10e,  320,  200, 16, SVGA_S3},
	{0x10f,  320,  200, 32, SVGA_S3},
	{0x110,  640,  480, 15, SVGA_S3},
	{0x111,  640,  480, 16, SVGA_S3},
	{0x112,  640,  480, 32, SVGA_S3},
	{0x113,  800,  600, 15, SVGA_S3},
	{0x114,  800,  600, 16, SVGA_S3},
	{0x115,  800,  600, 32, SVGA_S3},
	{0x116, 1024,  768, 15, SVGA_S3},
	{0x117, 1024,  768, 16, SVGA_S3},
	{0x118, 1024,  768, 32, SVGA_S3},
	{0x119, 1280, 1024, 15, SVGA_S3},
	{0x11a, 1280, 1024, 16, SVGA_S3},
	{0x11b, 1280, 1024, 32, SVGA_S3},
	// S3's own OEM numbers (Trio64 BIOS), which programs written for S3
	// cards use with AX=4F02h (Moraff's games, for one)
	{0x201,  640,  480,  8, SVGA_S3},
	{0x202,  800,  600,  4, SVGA_S3},
	{0x203,  800,  600,  8, SVGA_S3},
	{0x204, 1024,  768,  4, SVGA_S3},
	{0x205, 1024,  768,  8, SVGA_S3},
	{0x206, 1280,  960,  4, SVGA_S3},
	{0x207, 1152,  864,  8, SVGA_S3},
	{0x208, 1280, 1024,  4, SVGA_S3},
	// OEM modes, as later S3 BIOSes and UniVBE offer them (low resolutions
	// for games)
	{0x150,  320,  200,  8, SVGA_S3},
	{0x151,  320,  240,  8, SVGA_S3},
	{0x152,  400,  300,  8, SVGA_S3},
	{0x153,  512,  384,  8, SVGA_S3},
	{0x154,  320,  240, 16, SVGA_S3},
	{0x155,  400,  300, 16, SVGA_S3},
	{0x156,  512,  384, 16, SVGA_S3},
};

static inline int svga_bytes_per_pixel(const vga_vbe_mode *m)
{
	return (m->bpp == 32) ? 4 : (m->bpp >= 15) ? 2 : 1;
}

static inline int svga_default_pitch(const vga_vbe_mode *m)
{
	return (m->bpp == 4) ? m->width / 8 : m->width * svga_bytes_per_pixel(m);
}

static bool svga_fits(const vga_vbe_mode *m)
{
	// planar: four planes of (pitch x height)
	uint32_t need = (uint32_t)svga_default_pitch(m) * m->height * ((m->bpp == 4) ? 4 : 1);
	return need <= vga_vram_size;
}

const vga_vbe_mode *vga_svga_find(int number)
{
	for(const vga_vbe_mode &m : svga_modes) {
		if(m.number == number && m.chip == vga_svga && svga_fits(&m)) {
			return &m;
		}
	}
	return NULL;
}

const vga_vbe_mode *vga_svga_mode_list(int *count)
{
	*count = (int)(sizeof(svga_modes) / sizeof(svga_modes[0]));
	return svga_modes;
}

const vga_vbe_mode *vga_svga_current()
{
	return svga_cur;
}

void vga_svga_init(const char *chip, int mem_kb, bool lfb)
{
	vga_svga = SVGA_NONE;
	vga_vram_size = 0x40000;
	if(chip != NULL && (strcmp(chip, "et4000") == 0 || strcmp(chip, "tseng") == 0)) {
		vga_svga = SVGA_ET4000;
		vga_vram_size = 0x100000;		// 1 MB: up to 1024x768x256
	} else if(chip != NULL && (strcmp(chip, "s3") == 0 || strcmp(chip, "vesa") == 0 || strcmp(chip, "vbe") == 0)) {
		vga_svga = SVGA_S3;
		vga_vram_size = 0x400000;		// 4 MB: up to 1280x1024x32 (most of it)
	}
	if(vga_svga != SVGA_NONE && mem_kb > 0) {
		// a power of two, 512 KB to 4 MB (the ET4000 addresses 1 MB)
		uint32_t size = 0x80000;
		while(size < (uint32_t)mem_kb * 1024 && size < VRAM_MAX) {
			size <<= 1;
		}
		if(vga_svga == SVGA_ET4000 && size > 0x100000) {
			size = 0x100000;
		}
		vga_vram_size = size;
	}
	vram_mask = vga_vram_size - 1;
	memset(vram_buf, 0, sizeof(vram_buf));
	memset(crtc_ext, 0, sizeof(crtc_ext));
	if(vga_svga == SVGA_S3) {
		// chip ID (Trio64), memory size, linear frame buffer address
		crtc_ext[0x2d] = 0x88;
		crtc_ext[0x2e] = 0x11;
		crtc_ext[0x2f] = 0x00;
		crtc_ext[0x30] = 0xe1;
		crtc_ext[0x36] = 0x0e | ((vga_vram_size >= 0x400000) ? 0x00 : (vga_vram_size >= 0x200000) ? 0x80 : (vga_vram_size >= 0x100000) ? 0xc0 : 0xe0);
		crtc_ext[0x59] = (VGA_LFB_BASE >> 24) & 0xff;
		crtc_ext[0x5a] = (VGA_LFB_BASE >> 16) & 0xff;
		if(lfb) {
			vga_lfb_base = VGA_LFB_BASE;
			vga_lfb_size = vga_vram_size;
			cpu_fetch_flush();
		}
	} else if(vga_svga == SVGA_ET4000) {
		crtc_ext[0x37] = (vga_vram_size >= 0x100000) ? 0x0f : 0x0b;	// memory configuration
	}
}

// the 64 KB bank the A0000h window shows, as an offset (planar: per plane)
static inline uint32_t svga_bank_base(bool write)
{
	if(vga_svga == SVGA_ET4000) {
		return (uint32_t)((write ? et_segment : (et_segment >> 4)) & 0x0f) << 16;
	} else if(vga_svga == SVGA_S3) {
		return (uint32_t)s3_bank << 16;
	}
	return 0;
}

int vga_svga_bank()
{
	return s3_bank;
}

void vga_svga_set_bank(int bank)
{
	s3_bank = bank & 0x3f;
	crtc_ext[0x6a] = (uint8_t)s3_bank;
	crtc_ext[0x35] = (crtc_ext[0x35] & 0xf0) | (s3_bank & 0x0f);
	crtc_ext[0x51] = (crtc_ext[0x51] & 0xf3) | ((s3_bank >> 2) & 0x0c);
}

// display start and pitch, from the CRTC with the chips' extension bits
uint32_t vga_svga_start()
{
	uint32_t raw = ((uint32_t)crtc_regs[0x0c] << 8) | crtc_regs[0x0d];
	if(vga_svga == SVGA_ET4000) {
		raw |= (uint32_t)(crtc_ext[0x33] & 0x03) << 16;
	} else if(vga_svga == SVGA_S3) {
		if(crtc_ext[0x69] & 0x1f) {
			raw |= (uint32_t)(crtc_ext[0x69] & 0x1f) << 16;	// Trio64
		} else {
			raw |= ((uint32_t)(crtc_ext[0x31] >> 4) & 0x03) << 16;
			raw |= ((uint32_t)crtc_ext[0x51] & 0x03) << 18;
		}
	}
	return (model == 5) ? raw : raw * 4;
}

void vga_svga_set_start(uint32_t bytes)
{
	uint32_t raw = (model == 5) ? bytes : bytes / 4;
	crtc_regs[0x0c] = (raw >> 8) & 0xff;
	crtc_regs[0x0d] = raw & 0xff;
	if(vga_svga == SVGA_ET4000) {
		crtc_ext[0x33] = (crtc_ext[0x33] & 0xfc) | ((raw >> 16) & 0x03);
	} else if(vga_svga == SVGA_S3) {
		crtc_ext[0x69] = (raw >> 16) & 0x1f;
		crtc_ext[0x31] = (crtc_ext[0x31] & 0xcf) | (((raw >> 16) & 0x03) << 4);
		crtc_ext[0x51] = (crtc_ext[0x51] & 0xfc) | ((raw >> 18) & 0x03);
	}
}

int vga_svga_pitch()
{
	uint32_t raw = crtc_regs[0x13];
	if(vga_svga == SVGA_ET4000) {
		raw |= (uint32_t)(crtc_ext[0x3f] & 0x80) << 1;
	} else if(vga_svga == SVGA_S3) {
		if(crtc_ext[0x51] & 0x30) {
			raw |= (uint32_t)(crtc_ext[0x51] & 0x30) << 4;
		} else {
			raw |= (uint32_t)(crtc_ext[0x43] & 0x04) << 6;
		}
	}
	return (int)((model == 5) ? raw * 2 : raw * 8);
}

void vga_svga_set_pitch(int bytes)
{
	uint32_t raw = (model == 5) ? (bytes + 1) / 2 : (bytes + 7) / 8;
	crtc_regs[0x13] = raw & 0xff;
	if(vga_svga == SVGA_ET4000) {
		crtc_ext[0x3f] = (crtc_ext[0x3f] & 0x7f) | ((raw >> 1) & 0x80);
	} else if(vga_svga == SVGA_S3) {
		crtc_ext[0x51] = (crtc_ext[0x51] & 0xcf) | ((raw >> 4) & 0x30);
		crtc_ext[0x43] &= ~0x04;
	}
}

uint8_t vga_crtc_ext_read(uint8_t index)
{
	if(vga_svga == SVGA_NONE) {
		return 0xff;
	}
	return crtc_ext[index];
}

void vga_crtc_ext_write(uint8_t index, uint8_t data)
{
	if(vga_svga == SVGA_S3) {
		if(index == 0x38 || index == 0x39) {
			crtc_ext[index] = data;		// the locks
			return;
		}
		if(index >= 0x2d && index <= 0x30) {
			return;				// chip ID: read only
		}
		if(index == 0x36) {
			return;				// memory size straps
		}
		// S3 VGA registers (30h-3Fh) need CR38 = 48h, system and extended
		// registers (40h up) CR39 = A0h or A5h
		if(index >= 0x30 && index <= 0x3f && crtc_ext[0x38] != 0x48) {
			return;
		}
		if(index >= 0x40 && (crtc_ext[0x39] & 0xf0) != 0xa0) {
			return;
		}
		crtc_ext[index] = data;
		if(index == 0x35 || index == 0x51) {
			s3_bank = (crtc_ext[0x35] & 0x0f) | ((crtc_ext[0x51] & 0x0c) << 2);
		} else if(index == 0x6a) {
			s3_bank = data & 0x3f;
		}
	} else if(vga_svga == SVGA_ET4000) {
		// (the extended registers need the key on a real card; programs set
		// it first, and some read them back without it)
		crtc_ext[index] = data;
	}
}

uint8_t vga_et4000_segment_read()
{
	return (vga_svga == SVGA_ET4000) ? et_segment : 0xff;
}

void vga_et4000_segment_write(uint8_t data)
{
	if(vga_svga == SVGA_ET4000) {
		et_segment = data;
	}
}

void vga_et4000_key_write(uint16_t port, uint8_t data)
{
	if(port == 0x3bf) {
		et_key_3bf = data;
	} else {
		et_key_3d8 = data;
	}
}

uint8_t vga_lfb_read(uint32_t addr)
{
	return vram_buf[(addr - vga_lfb_base) & vram_mask];
}

void vga_lfb_write(uint32_t addr, uint8_t data)
{
	vram_buf[(addr - vga_lfb_base) & vram_mask] = data;
}

static const vga_mode_regs *find_mode(int mode)
{
	for(const vga_mode_regs &m : vga_mode_table) {
		if(m.mode == mode) {
			return &m;
		}
	}
	return NULL;
}

bool vga_is_graphics_mode(int mode)
{
	const vga_mode_regs *m = find_mode(mode);
	if(m == NULL && vga_svga == SVGA_ET4000 && mode < 0x80) {
		return vga_svga_find(mode) != NULL;	// the ET4000 BIOS modes
	}
	return m != NULL && m->model != 0;
}

static void load_regs(const vga_mode_regs *m, bool load_dac)
{
	vga_seq_regs[0] = 0x03;
	memcpy(vga_seq_regs + 1, m->seq, 4);
	vga_ctrl = m->misc;
	memcpy(crtc_regs, m->crtc, 25);
	memcpy(vga_attrib_regs, m->actl, 20);
	vga_attrib_regs[0x14] = 0;
	memcpy(vga_gfx_regs, m->grdc, 9);
	if(load_dac) {
		memset(vga_dac_regs, 0, sizeof(vga_dac_regs));
		memcpy(vga_dac_regs, m->dac, m->dac_size);
		if(m->dac_size == 64 * 3) {
			// the 64-entry tables repeat over the rest of the DAC on a real BIOS
			for(int i = 64 * 3; i < 0x300; i++) {
				vga_dac_regs[i] = m->dac[i % (64 * 3)];
			}
		}
		vga_pixel_mask = 0xff;
	}
}

void vga_init()
{
	memset(vram_buf, 0, vram_mask + 1);
	cur_mode = 3;
	model = 0;
	cur_regs = find_mode(3);
	load_regs(cur_regs, true);
	vga_win_lo = vga_win_size = 0;
	cpu_fetch_flush();
}

void vga_regs_changed()
{
	// the CPU window follows the graphics controller's memory map select
	uint32_t lo = vga_win_lo, size = vga_win_size;
	if(model < 2) {
		vga_win_lo = vga_win_size = 0;
	} else {
		switch((vga_gfx_regs[6] >> 2) & 3) {
		case 0: vga_win_lo = 0xa0000; vga_win_size = 0x20000; break;
		case 1: vga_win_lo = 0xa0000; vga_win_size = 0x10000; break;
		case 2: vga_win_lo = 0xb0000; vga_win_size = 0x08000; break;
		case 3: vga_win_lo = 0xb8000; vga_win_size = 0x08000; break;
		}
	}
	if(vga_win_lo != lo || vga_win_size != size) {
		cpu_fetch_flush();	// memory there is no longer what it was
	}
}

bool vga_svga_set_mode(const vga_vbe_mode *v, bool clear, bool lfb)
{
	(void)lfb;	// the linear frame buffer is always there (S3)
	if(v == NULL || v->chip != vga_svga || !svga_fits(v)) {
		return false;
	}
	// the registers of mode 12h (16 colours) or 13h, with the SVGA geometry
	const vga_mode_regs *base = find_mode((v->bpp == 4) ? 0x12 : 0x13);
	cur_mode = v->number;
	model = (v->bpp == 4) ? 5 : (v->bpp == 8) ? 4 : 6;
	cur_regs = base;
	svga_cur = v;
	load_regs(base, true);
	memset(latch, 0, sizeof(latch));
	vga_dac_8bit = false;
	et_segment = 0;
	vga_svga_set_bank(0);
	crtc_ext[0x31] &= 0xcf;
	crtc_ext[0x33] &= 0xfc;
	crtc_ext[0x69] = 0;
	crtc_ext[0x51] &= 0xfc;
	uint8_t *cr = crtc_regs;
	cr[0x01] = (uint8_t)(v->width / 8 - 1);
	int vde = v->height * ((v->height <= 240) ? 2 : 1) - 1;
	cr[0x12] = vde & 0xff;
	cr[0x07] = (cr[0x07] & ~0x42) | ((vde >> 7) & 0x02) | ((vde >> 3) & 0x40);
	if(vga_svga == SVGA_ET4000) {
		crtc_ext[0x35] = (crtc_ext[0x35] & ~0x02) | ((vde >> 9) & 0x02);
	} else {
		crtc_ext[0x5e] = (crtc_ext[0x5e] & ~0x02) | ((vde >> 9) & 0x02);
	}
	cr[0x09] = (cr[0x09] & 0xe0) | ((v->height <= 240) ? 0x01 : 0x00);	// low resolutions: doubled lines
	if(v->bpp != 4) {
		cr[0x09] &= 0x7f;
	}
	vga_svga_set_start(0);
	vga_svga_set_pitch(svga_default_pitch(v));
	if(clear) {
		memset(vram_buf, 0, vga_vram_size);
	}
	bios.width = v->width;
	bios.height = v->height;
	bios.char_height = (v->height >= 400) ? 16 : (v->height >= 350) ? 14 : 8;
	bios.cols = v->width / 8;
	bios.rows = v->height / bios.char_height;
	uint32_t page = (uint32_t)svga_default_pitch(v) * v->height;
	bios.page_size = (page > 0xffff) ? 0 : (int)page;
	bios.pages = 1;
	vga_regs_changed();
	return true;
}

bool vga_set_mode(int mode, bool clear)
{
	const vga_mode_regs *m = find_mode(mode);
	if(m == NULL && vga_svga == SVGA_ET4000 && mode < 0x80) {
		return vga_svga_set_mode(vga_svga_find(mode), clear, false);
	}
	if(m == NULL || m->model == 0) {
		return false;
	}
	svga_cur = NULL;
	vga_dac_8bit = false;
	et_segment = 0;
	cur_mode = mode;
	model = m->model;
	cur_regs = m;
	load_regs(m, true);
	memset(latch, 0, sizeof(latch));
	if(clear) {
		memset(vram_buf, 0, vram_mask + 1);
		if(model == 1) {
			memset(mem + 0xb8000, 0, 0x8000);
		}
	}
	bios.width = m->width;
	bios.height = m->height;
	bios.char_height = m->cheight;
	bios.cols = m->width / m->cwidth;
	bios.rows = m->height / m->cheight;
	if(model == 1) {
		bios.page_size = 0x4000;
		bios.pages = 1;
	} else if(model == 3) {
		bios.page_size = 0x10000;
		bios.pages = 1;
	} else {
		int size = m->width / 8 * m->height;
		bios.page_size = (size + 0xff) & ~0xff;	// as the IBM BIOS rounds it
		bios.pages = 0x10000 / bios.page_size;
		if(bios.pages > 8) {
			bios.pages = 8;
		}
	}
	vga_regs_changed();
	return true;
}

void vga_set_text()
{
	svga_cur = NULL;
	vga_dac_8bit = false;
	if(model != 0) {
		cur_mode = 3;
		model = 0;
		cur_regs = find_mode(3);
		load_regs(cur_regs, true);
	}
	vga_win_lo = vga_win_size = 0;
}

// A text mode set reloads the palette, as the BIOS does unless default
// palette loading is off (INT 10h AX=1201h BL=31h, 0040:0089h bit 3).
void vga_text_palette_reset()
{
	const vga_mode_regs *m = find_mode(3);
	memcpy(vga_attrib_regs, m->actl, 20);
	vga_attrib_regs[0x14] = 0;
	memset(vga_dac_regs, 0, sizeof(vga_dac_regs));
	memcpy(vga_dac_regs, m->dac, m->dac_size);
	if(m->dac_size == 64 * 3) {
		for(int i = 64 * 3; i < 0x300; i++) {
			vga_dac_regs[i] = m->dac[i % (64 * 3)];
		}
	}
	vga_pixel_mask = 0xff;
	vga_dac_8bit = false;
}

bool vga_graphics_active()
{
	return model != 0;
}

int vga_current_mode()
{
	return cur_mode;
}

const vga_bios_mode *vga_bios_info()
{
	return model != 0 ? &bios : NULL;
}

// ---------------------------------------------------------------------------
// CPU access to video memory
// ---------------------------------------------------------------------------

static inline uint8_t alu(uint8_t v, uint8_t l, int op)
{
	switch(op) {
	case 1: return v & l;
	case 2: return v | l;
	case 3: return v ^ l;
	}
	return v;
}

static inline uint8_t ror8(uint8_t v, int n)
{
	return n ? (uint8_t)((v >> n) | (v << (8 - n))) : v;
}

uint8_t vga_mem_read(uint32_t addr)
{
	uint32_t o = addr - vga_win_lo;
	if(model == 4 || model == 6) {
		// SVGA packed and direct colour: linear through the read bank
		return vram_buf[(svga_bank_base(false) + (o & 0xffff)) & vram_mask];
	}
	uint8_t seq4 = vga_seq_regs[4];
	uint32_t off;
	int plane;
	if(model == 5) {
		// SVGA 16 colours: the planes, 64 KB banks of each
		plane = vga_gfx_regs[4] & 3;
		off = svga_bank_base(false) + (o & 0xffff);
	} else if(seq4 & 0x08) {
		// chain-4: address bits 0-1 select the plane
		plane = o & 3;
		off = o & 0xfffc;
	} else if(!(seq4 & 0x04)) {
		// odd/even
		plane = (vga_gfx_regs[4] & 2) | (o & 1);
		off = o & 0xfffe;
	} else {
		plane = vga_gfx_regs[4] & 3;
		off = o & 0xffff;
	}
	for(int p = 0; p < 4; p++) {
		latch[p] = VP(p, off);
	}
	if(vga_gfx_regs[5] & 0x08) {
		// read mode 1: color compare
		uint8_t cc = vga_gfx_regs[2], dc = vga_gfx_regs[7];
		uint8_t res = 0xff;
		for(int p = 0; p < 4; p++) {
			if(dc & (1 << p)) {
				res &= ~(latch[p] ^ ((cc & (1 << p)) ? 0xff : 0x00));
			}
		}
		return res;
	}
	return latch[plane];
}

void vga_mem_write(uint32_t addr, uint8_t data)
{
	uint32_t o = addr - vga_win_lo;
	if(model == 4 || model == 6) {
		vram_buf[(svga_bank_base(true) + (o & 0xffff)) & vram_mask] = data;
		return;
	}
	uint8_t seq4 = vga_seq_regs[4];
	uint8_t enable = vga_seq_regs[2] & 0x0f;
	uint32_t off;
	if(model == 5) {
		off = svga_bank_base(true) + (o & 0xffff);
	} else if(seq4 & 0x08) {
		enable &= 1 << (o & 3);
		off = o & 0xfffc;
	} else if(!(seq4 & 0x04)) {
		enable &= (o & 1) ? 0x0a : 0x05;
		off = o & 0xfffe;
	} else {
		off = o & 0xffff;
	}
	if(!enable) {
		return;
	}
	const uint8_t *gc = vga_gfx_regs;
	int op = (gc[3] >> 3) & 3;
	uint8_t bm = gc[8];
	uint8_t rot = ror8(data, gc[3] & 7);
	for(int p = 0; p < 4; p++) {
		if(!(enable & (1 << p))) {
			continue;
		}
		uint8_t v, mask = bm;
		switch(gc[5] & 3) {
		case 0:
			v = (gc[1] & (1 << p)) ? ((gc[0] & (1 << p)) ? 0xff : 0x00) : rot;
			v = alu(v, latch[p], op);
			break;
		case 1:
			VP(p, off) = latch[p];
			continue;
		case 2:
			v = alu((data & (1 << p)) ? 0xff : 0x00, latch[p], op);
			break;
		default:
			v = alu((gc[0] & (1 << p)) ? 0xff : 0x00, latch[p], op);
			mask = bm & rot;
			break;
		}
		VP(p, off) = (v & mask) | (latch[p] & ~mask);
	}
}

// ---------------------------------------------------------------------------
// display
// ---------------------------------------------------------------------------

static uint32_t dac_argb(int i)
{
	if(vga_dac_8bit) {
		return 0xff000000u | ((uint32_t)vga_dac_regs[i * 3] << 16) | ((uint32_t)vga_dac_regs[i * 3 + 1] << 8) | vga_dac_regs[i * 3 + 2];
	}
	uint8_t r = vga_dac_regs[i * 3 + 0] & 0x3f;
	uint8_t g = vga_dac_regs[i * 3 + 1] & 0x3f;
	uint8_t b = vga_dac_regs[i * 3 + 2] & 0x3f;
	return 0xff000000u | ((uint32_t)((r << 2) | (r >> 4)) << 16) | ((uint32_t)((g << 2) | (g >> 4)) << 8) | (uint32_t)((b << 2) | (b >> 4));
}

// attribute controller: 4-bit pixel to DAC index
static inline uint8_t attr_color(uint8_t pix)
{
	const uint8_t *ac = vga_attrib_regs;
	uint8_t pal = ac[pix & ac[0x12] & 0x0f];
	uint8_t idx;
	if(ac[0x10] & 0x80) {
		idx = (pal & 0x0f) | ((ac[0x14] & 0x03) << 4);
	} else {
		idx = pal & 0x3f;
	}
	return (idx | ((ac[0x14] & 0x0c) << 4)) & vga_pixel_mask;
}

// text modes: the colour of attribute index 0-15 (0xRRGGBB), through the
// attribute controller's palette registers and the DAC like any pixel
uint32_t vga_text_rgb(int idx)
{
	return dac_argb(attr_color((uint8_t)(idx & 0x0f))) & 0xffffff;
}

static int render_cga(uint32_t *px, int max_w, int max_h, int *w, int *h, const uint32_t *pal)
{
	// CGA layout: even lines at B8000h, odd lines at BA000h, 80 bytes each
	bool hires = (cur_mode == 6);
	int W = hires ? 640 : 320, H = 200;
	if(W > max_w || H > max_h) {
		return 0;
	}
	for(int y = 0; y < H; y++) {
		const uint8_t *line = mem + 0xb8000 + (y & 1) * 0x2000 + (y >> 1) * 80;
		uint32_t *d = px + y * W;
		for(int x = 0; x < W; x++) {
			uint8_t pix;
			if(hires) {
				pix = (line[x >> 3] >> (7 - (x & 7))) & 1;
			} else {
				pix = (line[x >> 2] >> ((3 - (x & 3)) * 2)) & 3;
			}
			d[x] = pal[attr_color(pix)];
		}
	}
	*w = W;
	*h = H;
	return 1;
}

// SVGA modes: the mode's resolution, with the display start and pitch the
// program set (scrolling, page flipping, VBE 4F06h/4F07h)
static int render_svga(uint32_t *px, int max_w, int max_h, int *w, int *h, const uint32_t *pal)
{
	int W = svga_cur->width, H = svga_cur->height;
	if(W > max_w || H > max_h) {
		return 0;
	}
	uint32_t start = vga_svga_start();
	uint32_t pitch = (uint32_t)vga_svga_pitch();
	for(int y = 0; y < H; y++) {
		uint32_t *d = px + (size_t)y * W;
		uint32_t line = start + (uint32_t)y * pitch;
		if(model == 4) {
			for(int x = 0; x < W; x++) {
				d[x] = pal[vram_buf[(line + x) & vram_mask] & vga_pixel_mask];
			}
		} else if(model == 5) {
			for(int x = 0; x < W; x += 8) {
				uint32_t a = line + (x >> 3);
				uint8_t p0 = VP(0, a), p1 = VP(1, a), p2 = VP(2, a), p3 = VP(3, a);
				for(int b = 7, i = 0; b >= 0 && x + i < W; b--, i++) {
					uint8_t pix = ((p0 >> b) & 1) | (((p1 >> b) & 1) << 1) | (((p2 >> b) & 1) << 2) | (((p3 >> b) & 1) << 3);
					d[x + i] = pal[attr_color(pix)];
				}
			}
		} else if(svga_cur->bpp == 32) {
			for(int x = 0; x < W; x++) {
				uint32_t a = line + x * 4;
				d[x] = 0xff000000u | ((uint32_t)vram_buf[(a + 2) & vram_mask] << 16) | ((uint32_t)vram_buf[(a + 1) & vram_mask] << 8) | vram_buf[a & vram_mask];
			}
		} else {
			bool rgb565 = (svga_cur->bpp == 16);
			for(int x = 0; x < W; x++) {
				uint32_t a = line + x * 2;
				uint32_t v = vram_buf[a & vram_mask] | ((uint32_t)vram_buf[(a + 1) & vram_mask] << 8);
				uint32_t r, g, b;
				if(rgb565) {
					r = (v >> 11) & 0x1f; g = (v >> 5) & 0x3f; b = v & 0x1f;
					g = (g << 2) | (g >> 4);
				} else {
					r = (v >> 10) & 0x1f; g = (v >> 5) & 0x1f; b = v & 0x1f;
					g = (g << 3) | (g >> 2);
				}
				r = (r << 3) | (r >> 2);
				b = (b << 3) | (b >> 2);
				d[x] = 0xff000000u | (r << 16) | (g << 8) | b;
			}
		}
	}
	*w = W;
	*h = H;
	return 1;
}

int vga_render(uint32_t *px, int max_w, int max_h, int *w, int *h)
{
	if(model == 0) {
		return 0;
	}
	uint32_t pal[256];
	for(int i = 0; i < 256; i++) {
		pal[i] = dac_argb(i);
	}
	if(model == 1) {
		return render_cga(px, max_w, max_h, w, h, pal);
	}
	if(model >= 4 && svga_cur != NULL) {
		return render_svga(px, max_w, max_h, w, h, pal);
	}
	const uint8_t *cr = crtc_regs;
	int chars = cr[1] + 1;
	int vde = (cr[0x12] | ((cr[7] & 0x02) << 7) | ((cr[7] & 0x40) << 3)) + 1;
	int rep = ((cr[9] & 0x1f) + 1) * ((cr[9] & 0x80) ? 2 : 1);
	bool eight_bit = (vga_attrib_regs[0x10] & 0x40) != 0;
	int W = chars * 8 / (eight_bit ? 2 : 1);
	int H = vde / rep;
	if(W > max_w) W = max_w;
	if(H > max_h) H = max_h;
	if(W <= 0 || H <= 0) {
		return 0;
	}
	int line_compare = (cr[0x18] | ((cr[7] & 0x10) << 4) | ((cr[9] & 0x40) << 3)) / rep;
	uint32_t start = (cr[0x0c] << 8) | cr[0x0d];
	uint32_t pitch = cr[0x13] * 2;
	int shift = (cr[0x14] & 0x40) ? 2 : (cr[0x17] & 0x40) ? 0 : 1;
	int wrap_bit = (cr[0x17] & 0x20) ? 15 : 13;
	int pan = vga_attrib_regs[0x13] & 7;
	if(eight_bit) {
		pan >>= 1;
	} else if(pan >= 8) {
		pan = 0;
	}
	uint32_t ma = start;
	for(int y = 0; y < H; y++) {
		if(y == line_compare) {
			ma = 0;
			if(vga_attrib_regs[0x10] & 0x20) {
				pan = 0;	// the split screen is not panned
			}
		}
		uint32_t *d = px + y * W;
		int x = -pan;
		for(int c = 0; x < W; c++) {
			uint32_t a = ma + c;
			if(shift == 2) {
				a <<= 2;
			} else if(shift == 1) {
				a = (a << 1) | ((a >> wrap_bit) & 1);
			}
			a &= 0xffff;
			if(eight_bit) {
				for(int p = 0; p < 4; p++, x++) {
					if(x >= 0 && x < W) {
						d[x] = pal[VP(p, a) & vga_pixel_mask];
					}
				}
			} else {
				uint8_t p0 = VP(0, a), p1 = VP(1, a), p2 = VP(2, a), p3 = VP(3, a);
				for(int b = 7; b >= 0; b--, x++) {
					if(x >= 0 && x < W) {
						uint8_t pix = ((p0 >> b) & 1) | (((p1 >> b) & 1) << 1) | (((p2 >> b) & 1) << 2) | (((p3 >> b) & 1) << 3);
						d[x] = pal[attr_color(pix)];
					}
				}
			}
			if(c > 1024) {
				break;
			}
		}
		ma += pitch;
	}
	*w = W;
	*h = H;
	return 1;
}

uint8_t vga_input_status1(unsigned long long pit_ticks)
{
	// timing of the standard modes: 449 lines at 70 Hz, 525 at 60 Hz; SVGA
	// modes (more than 480 lines) at 60 Hz with about 5% of blanking, so
	// that retrace still comes (programs wait for it)
	const uint8_t *cr = crtc_regs;
	int vde = (cr[0x12] | ((cr[7] & 0x02) << 7) | ((cr[7] & 0x40) << 3)) + 1;
	if(svga_cur != NULL) {
		vde = svga_cur->height * ((svga_cur->height <= 240) ? 2 : 1);
	}
	int total = (vde > 480) ? vde + vde / 20 + 13 : (vde > 400) ? 525 : 449;
	double hz = (vde > 400) ? 60.0 : 70.086;
	double frame = 1193182.0 / hz;
	double line_ticks = frame / total;
	double t = fmod((double)pit_ticks, frame);
	int line = (int)(t / line_ticks);
	double in_line = t - line * line_ticks;
	uint8_t val = 0;
	if(line >= vde || in_line > line_ticks * 0.8) {
		val |= 0x01;	// display disabled (blanking)
	}
	if(line >= vde + 10 && line < vde + 13) {
		val |= 0x08;	// vertical retrace
	}
	return val;
}

// ---------------------------------------------------------------------------
// BIOS services
// ---------------------------------------------------------------------------

static inline uint32_t planar_offset(int x, int y, int page)
{
	if(model == 5) {
		return vga_svga_start() + (uint32_t)y * vga_svga_pitch() + (x >> 3);
	}
	return (uint32_t)(page * bios.page_size + y * (bios.width / 8) + (x >> 3)) & 0xffff;
}

// SVGA packed: the byte (or first byte) of a pixel
static inline uint32_t packed_offset(int x, int y)
{
	return (vga_svga_start() + (uint32_t)y * vga_svga_pitch() + (uint32_t)x * svga_bytes_per_pixel(svga_cur)) & vram_mask;
}

void vga_put_pixel(int x, int y, uint8_t color, int page)
{
	if(model == 0 || x < 0 || y < 0 || x >= bios.width || y >= bios.height) {
		return;
	}
	if(model == 1) {
		uint8_t *b;
		if(cur_mode == 6) {
			b = mem + 0xb8000 + (y & 1) * 0x2000 + (y >> 1) * 80 + (x >> 3);
			uint8_t bit = 0x80 >> (x & 7);
			if(color & 0x80) {
				*b ^= (color & 1) ? bit : 0;
			} else {
				*b = (*b & ~bit) | ((color & 1) ? bit : 0);
			}
		} else {
			b = mem + 0xb8000 + (y & 1) * 0x2000 + (y >> 1) * 80 + (x >> 2);
			int s = (3 - (x & 3)) * 2;
			if(color & 0x80) {
				*b ^= (color & 3) << s;
			} else {
				*b = (*b & ~(3 << s)) | ((color & 3) << s);
			}
		}
	} else if(model == 3) {
		uint32_t o = (uint32_t)(y * bios.width + x);
		VP(o & 3, o & 0xfffc) = color;
	} else if(model == 4) {
		vram_buf[packed_offset(x, y)] = color;
	} else if(model == 6) {
		// direct colour: the colour value as the low byte(s)
		uint32_t o = packed_offset(x, y);
		for(int i = 0; i < svga_bytes_per_pixel(svga_cur); i++) {
			vram_buf[(o + i) & vram_mask] = i ? 0 : color;
		}
	} else {
		uint32_t off = planar_offset(x, y, page);
		uint8_t bit = 0x80 >> (x & 7);
		for(int p = 0; p < 4; p++) {
			uint8_t on = (color & (1 << p)) ? bit : 0;
			if(color & 0x80) {
				VP(p, off) ^= on;
			} else {
				VP(p, off) = (VP(p, off) & ~bit) | on;
			}
		}
	}
}

uint8_t vga_get_pixel(int x, int y, int page)
{
	if(model == 0 || x < 0 || y < 0 || x >= bios.width || y >= bios.height) {
		return 0;
	}
	if(model == 1) {
		if(cur_mode == 6) {
			return (mem[0xb8000 + (y & 1) * 0x2000 + (y >> 1) * 80 + (x >> 3)] >> (7 - (x & 7))) & 1;
		}
		return (mem[0xb8000 + (y & 1) * 0x2000 + (y >> 1) * 80 + (x >> 2)] >> ((3 - (x & 3)) * 2)) & 3;
	} else if(model == 3) {
		uint32_t o = (uint32_t)(y * bios.width + x);
		return VP(o & 3, o & 0xfffc);
	} else if(model == 4 || model == 6) {
		return vram_buf[packed_offset(x, y)];
	}
	uint32_t off = planar_offset(x, y, page);
	uint8_t c = 0;
	for(int p = 0; p < 4; p++) {
		if(VP(p, off) & (0x80 >> (x & 7))) {
			c |= 1 << p;
		}
	}
	return c;
}

void vga_draw_char(int col, int row, uint8_t ch, uint8_t color, uint8_t bg, int page)
{
	if(model == 0) {
		return;
	}
	// the font is the one INT 43h points to, as the BIOS draws it, so that
	// programs can install their own (AX=1121h or the vector itself); in the
	// CGA modes characters 80h-FFh come from INT 1Fh's 8x8 table
	int ch_h = bios.char_height;
	uint8_t mode = mem[0x449] & 0x7f;
	uint8_t vec = (ch >= 0x80 && ch_h == 8 && mode >= 4 && mode <= 6) ? 0x1f : 0x43;
	uint32_t font = (uint32_t)(mem[vec * 4 + 2] | (mem[vec * 4 + 3] << 8)) * 16 + (mem[vec * 4] | (mem[vec * 4 + 1] << 8));
	const uint8_t *glyph = mem + ((font + (vec == 0x1f ? (ch - 0x80) : ch) * ch_h) & 0xfffff);
	int x0 = col * 8, y0 = row * ch_h;
	bool xor_mode = (color & 0x80) && (model == 1 || model == 2 || model == 5);
	for(int y = 0; y < ch_h; y++) {
		uint8_t bits = glyph[y];
		for(int x = 0; x < 8; x++) {
			bool on = bits & (0x80 >> x);
			if(xor_mode) {
				if(on) {
					vga_put_pixel(x0 + x, y0 + y, color, page);
				}
			} else {
				vga_put_pixel(x0 + x, y0 + y, on ? color : bg, page);
			}
		}
	}
}

void vga_scroll(int top, int left, int bottom, int right, int lines, uint8_t fill, bool up, int page)
{
	if(model == 0) {
		return;
	}
	if(right >= bios.cols) right = bios.cols - 1;
	if(bottom >= bios.rows) bottom = bios.rows - 1;
	if(top > bottom || left > right) {
		return;
	}
	int ch_h = bios.char_height;
	int rows = bottom - top + 1;
	if(lines <= 0 || lines > rows) {
		lines = rows;	// 0 clears the window
	}
	int x0 = left * 8, x1 = (right + 1) * 8;
	int y0 = top * ch_h, y1 = (bottom + 1) * ch_h;
	int dy = lines * ch_h;
	if(up) {
		for(int y = y0; y < y1; y++) {
			int src = y + dy;
			for(int x = x0; x < x1; x++) {
				vga_put_pixel(x, y, (src < y1) ? vga_get_pixel(x, src, page) : fill, page);
			}
		}
	} else {
		for(int y = y1 - 1; y >= y0; y--) {
			int src = y - dy;
			for(int x = x0; x < x1; x++) {
				vga_put_pixel(x, y, (src >= y0) ? vga_get_pixel(x, src, page) : fill, page);
			}
		}
	}
}

void vga_cga_color_select(uint8_t val)
{
	// background/border in palette 0, palette 1 picks the 2/4/6 or 3/5/7 set
	uint8_t *ac = vga_attrib_regs;
	if(cur_mode == 6) {
		ac[1] = val & 0x0f;	// foreground on 640x200
		ac[0] = 0;
		return;
	}
	ac[0] = (val & 0x0f) | ((val & 0x08) ? 0x10 : 0);
	ac[0x11] = ac[0];
	uint8_t base = (val & 0x20) ? 3 : 2;
	if(cur_mode == 5) {
		base = 3;	// mode 5: cyan/red/white
	}
	uint8_t intensity = (val & 0x10) ? 0x10 : 0;
	for(int i = 1; i < 4; i++) {
		ac[i] = (uint8_t)((base + (i - 1) * 2) | intensity);
	}
	if(cur_mode == 5) {
		ac[2] = 4 | intensity;
	}
}

void vga_copy_rom_fonts(uint8_t *dst)
{
	memcpy(dst, vga_font_8x8, sizeof(vga_font_8x8));
	memcpy(dst + sizeof(vga_font_8x8), vga_font_8x14, sizeof(vga_font_8x14));
	memcpy(dst + sizeof(vga_font_8x8) + sizeof(vga_font_8x14), vga_font_8x16, sizeof(vga_font_8x16));
}
