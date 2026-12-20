/*
	VGA graphics modes: video memory, BIOS mode tables and the display.

	Text modes keep going to the console as before; this covers the CGA,
	EGA and VGA graphics modes, which are shown in a window (SDL2, POSIX).
	Video memory behaves like the hardware's: four 64 KB planes with
	latches, the four write modes, both read modes, chain-4 and odd/even
	addressing, and the display is built from the CRTC, sequencer,
	attribute controller and DAC registers each frame, so tweaked modes
	(Mode X and friends), page flipping and palette effects show up.
	CGA modes 4-6 use the CGA layout at B8000h.

	Optionally (MSDOS_SVGA) a Tseng ET4000 or an S3 Trio64 with a VESA
	BIOS adds banked 256-colour, 16-colour and (S3) direct-colour modes and
	a linear frame buffer; video memory is then up to 4 MB, still
	interleaved by plane, which makes it linear in the packed modes.
*/

#ifndef VGA_H
#define VGA_H

#include <stdint.h>

// CPU addresses that go to vga_mem_read/vga_mem_write (vga_win_size is 0
// while no planar/packed graphics mode is active)
extern uint32_t vga_win_lo, vga_win_size;

// SVGA (optional, MSDOS_SVGA): a Tseng ET4000 (its BIOS modes, banks at
// 3CDh) or an S3 Trio64 with a VESA BIOS (VBE 2.0, banked and linear
// frame buffer). See vga_svga_init().
enum { SVGA_NONE = 0, SVGA_ET4000, SVGA_S3 };
extern int vga_svga;
extern uint32_t vga_vram_size;		// bytes
// the linear frame buffer (S3), a physical address range of video memory
#define VGA_LFB_BASE	0xe0000000u
extern uint32_t vga_lfb_base, vga_lfb_size;
// chip: "et4000" or "s3"; mem_kb 0 for the default (1 MB, 4 MB);
// lfb: whether 32-bit physical addresses exist (no LFB otherwise)
void vga_svga_init(const char *chip, int mem_kb, bool lfb);
uint8_t vga_lfb_read(uint32_t addr);
void vga_lfb_write(uint32_t addr, uint8_t data);
// extended CRTC registers (index 19h and up), sequencer, ET4000 segment
// select (3CDh) and the ET4000 key (3BFh, 3D8h)
uint8_t vga_crtc_ext_read(uint8_t index);
void vga_crtc_ext_write(uint8_t index, uint8_t data);
uint8_t vga_et4000_segment_read();
void vga_et4000_segment_write(uint8_t data);
void vga_et4000_key_write(uint16_t port, uint8_t data);

// VESA BIOS (S3): mode list and information
struct vga_vbe_mode {
	int number;		// VBE mode (100h...), or the ET4000 BIOS mode
	int width, height, bpp;	// bpp 4 (planar), 8, 15, 16, 32
	int chip;		// SVGA_ET4000 or SVGA_S3
};
const vga_vbe_mode *vga_svga_find(int number);
const vga_vbe_mode *vga_svga_mode_list(int *count);
bool vga_svga_set_mode(const vga_vbe_mode *m, bool clear, bool lfb);
const vga_vbe_mode *vga_svga_current();	// NULL outside SVGA modes
int vga_svga_pitch();			// bytes per scan line
void vga_svga_set_pitch(int bytes);
uint32_t vga_svga_start();		// display start, bytes (planar: per plane)
void vga_svga_set_start(uint32_t bytes);
int vga_svga_bank();			// 64 KB window position (S3)
void vga_svga_set_bank(int bank);
extern bool vga_dac_8bit;		// VBE 4F08h: DAC width 8 bits

void vga_init();
bool vga_is_graphics_mode(int mode);
// BIOS mode set; returns false if the mode is not a graphics mode
bool vga_set_mode(int mode, bool clear);
// back to a text mode (registers of mode 3, display from the console)
void vga_set_text();
void vga_text_palette_reset();		// mode 3's palette registers and DAC
uint32_t vga_text_rgb(int idx);		// attribute index 0-15 to 0xRRGGBB
bool vga_graphics_active();
int vga_current_mode();
void vga_regs_changed();

uint8_t vga_mem_read(uint32_t addr);
void vga_mem_write(uint32_t addr, uint8_t data);

// port 3DAh: display enable / vertical retrace from the CRTC timing, at a
// time given in 1.193182 MHz PIT ticks
uint8_t vga_input_status1(unsigned long long pit_ticks);

// renders the current frame as 0xAARRGGBB pixels (up to VGA_RENDER_MAX_W x
// VGA_RENDER_MAX_H). Returns 0 when no graphics mode is active.
#define VGA_RENDER_MAX_W	1280
#define VGA_RENDER_MAX_H	1024
int vga_render(uint32_t *pixels, int max_w, int max_h, int *w, int *h);

// BIOS services in graphics modes
struct vga_bios_mode {
	int cols, rows;		// text cells
	int char_height;	// 8, 14 or 16
	int width, height;	// pixels
	int page_size;		// bytes per page (BIOS data 44Ch)
	int pages;
};
const vga_bios_mode *vga_bios_info();
void vga_put_pixel(int x, int y, uint8_t color, int page);
uint8_t vga_get_pixel(int x, int y, int page);
void vga_draw_char(int col, int row, uint8_t ch, uint8_t color, uint8_t bg, int page);
// the ROM fonts, one after the other: 8x8, 8x14, 8x16 (9728 bytes)
void vga_copy_rom_fonts(uint8_t *dst);
void vga_scroll(int top, int left, int bottom, int right, int lines, uint8_t fill, bool up, int page);
// CGA color select (port 3D9h, INT 10h AH=0Bh)
void vga_cga_color_select(uint8_t val);

#endif
