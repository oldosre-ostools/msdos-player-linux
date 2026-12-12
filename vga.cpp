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

static uint8_t vram[4][0x10000];
static uint8_t latch[4];
static int cur_mode = 3;
static int model = 0;		// of cur_mode: 0 text, 1 CGA, 2 planar, 3 packed
static const vga_mode_regs *cur_regs = NULL;
static vga_bios_mode bios;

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
	memset(vram, 0, sizeof(vram));
	cur_mode = 3;
	model = 0;
	cur_regs = find_mode(3);
	load_regs(cur_regs, true);
	vga_win_lo = vga_win_size = 0;
}

void vga_regs_changed()
{
	// the CPU window follows the graphics controller's memory map select
	if(model < 2) {
		vga_win_lo = vga_win_size = 0;
		return;
	}
	switch((vga_gfx_regs[6] >> 2) & 3) {
	case 0: vga_win_lo = 0xa0000; vga_win_size = 0x20000; break;
	case 1: vga_win_lo = 0xa0000; vga_win_size = 0x10000; break;
	case 2: vga_win_lo = 0xb0000; vga_win_size = 0x08000; break;
	case 3: vga_win_lo = 0xb8000; vga_win_size = 0x08000; break;
	}
}

bool vga_set_mode(int mode, bool clear)
{
	const vga_mode_regs *m = find_mode(mode);
	if(m == NULL || m->model == 0) {
		return false;
	}
	cur_mode = mode;
	model = m->model;
	cur_regs = m;
	load_regs(m, true);
	memset(latch, 0, sizeof(latch));
	if(clear) {
		memset(vram, 0, sizeof(vram));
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
	if(model != 0) {
		cur_mode = 3;
		model = 0;
		cur_regs = find_mode(3);
		load_regs(cur_regs, true);
	}
	vga_win_lo = vga_win_size = 0;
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
	uint8_t seq4 = vga_seq_regs[4];
	uint32_t off;
	int plane;
	if(seq4 & 0x08) {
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
		latch[p] = vram[p][off];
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
	uint8_t seq4 = vga_seq_regs[4];
	uint8_t enable = vga_seq_regs[2] & 0x0f;
	uint32_t off;
	if(seq4 & 0x08) {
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
			vram[p][off] = latch[p];
			continue;
		case 2:
			v = alu((data & (1 << p)) ? 0xff : 0x00, latch[p], op);
			break;
		default:
			v = alu((gc[0] & (1 << p)) ? 0xff : 0x00, latch[p], op);
			mask = bm & rot;
			break;
		}
		vram[p][off] = (v & mask) | (latch[p] & ~mask);
	}
}

// ---------------------------------------------------------------------------
// display
// ---------------------------------------------------------------------------

static uint32_t dac_argb(int i)
{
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

static int render_cga(uint8_t *px, int max_w, int max_h, int *w, int *h)
{
	// CGA layout: even lines at B8000h, odd lines at BA000h, 80 bytes each
	bool hires = (cur_mode == 6);
	int W = hires ? 640 : 320, H = 200;
	if(W > max_w || H > max_h) {
		return 0;
	}
	for(int y = 0; y < H; y++) {
		const uint8_t *line = mem + 0xb8000 + (y & 1) * 0x2000 + (y >> 1) * 80;
		uint8_t *d = px + y * W;
		for(int x = 0; x < W; x++) {
			uint8_t pix;
			if(hires) {
				pix = (line[x >> 3] >> (7 - (x & 7))) & 1;
			} else {
				pix = (line[x >> 2] >> ((3 - (x & 3)) * 2)) & 3;
			}
			d[x] = attr_color(pix);
		}
	}
	*w = W;
	*h = H;
	return 1;
}

int vga_render(uint8_t *px, int max_w, int max_h, int *w, int *h, uint32_t *palette)
{
	if(model == 0) {
		return 0;
	}
	for(int i = 0; i < 256; i++) {
		palette[i] = dac_argb(i);
	}
	if(model == 1) {
		return render_cga(px, max_w, max_h, w, h);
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
		uint8_t *d = px + y * W;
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
						d[x] = vram[p][a] & vga_pixel_mask;
					}
				}
			} else {
				uint8_t p0 = vram[0][a], p1 = vram[1][a], p2 = vram[2][a], p3 = vram[3][a];
				for(int b = 7; b >= 0; b--, x++) {
					if(x >= 0 && x < W) {
						uint8_t pix = ((p0 >> b) & 1) | (((p1 >> b) & 1) << 1) | (((p2 >> b) & 1) << 2) | (((p3 >> b) & 1) << 3);
						d[x] = attr_color(pix);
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
	// timing of the standard modes: 449 lines at 70 Hz, 525 at 60 Hz
	const uint8_t *cr = crtc_regs;
	int vde = (cr[0x12] | ((cr[7] & 0x02) << 7) | ((cr[7] & 0x40) << 3)) + 1;
	int total = (vde > 400) ? 525 : 449;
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
	return (uint32_t)(page * bios.page_size + y * (bios.width / 8) + (x >> 3)) & 0xffff;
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
		vram[o & 3][o & 0xfffc] = color;
	} else {
		uint32_t off = planar_offset(x, y, page);
		uint8_t bit = 0x80 >> (x & 7);
		for(int p = 0; p < 4; p++) {
			uint8_t on = (color & (1 << p)) ? bit : 0;
			if(color & 0x80) {
				vram[p][off] ^= on;
			} else {
				vram[p][off] = (vram[p][off] & ~bit) | on;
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
		return vram[o & 3][o & 0xfffc];
	}
	uint32_t off = planar_offset(x, y, page);
	uint8_t c = 0;
	for(int p = 0; p < 4; p++) {
		if(vram[p][off] & (0x80 >> (x & 7))) {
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
	bool xor_mode = (color & 0x80) && model != 3;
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
