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
*/

#ifndef VGA_H
#define VGA_H

#include <stdint.h>

// CPU addresses that go to vga_mem_read/vga_mem_write (vga_win_size is 0
// while no planar/packed graphics mode is active)
extern uint32_t vga_win_lo, vga_win_size;

void vga_init();
bool vga_is_graphics_mode(int mode);
// BIOS mode set; returns false if the mode is not a graphics mode
bool vga_set_mode(int mode, bool clear);
// back to a text mode (registers of mode 3, display from the console)
void vga_set_text();
bool vga_graphics_active();
int vga_current_mode();
void vga_regs_changed();

uint8_t vga_mem_read(uint32_t addr);
void vga_mem_write(uint32_t addr, uint8_t data);

// port 3DAh: display enable / vertical retrace from the CRTC timing, at a
// time given in 1.193182 MHz PIT ticks
uint8_t vga_input_status1(unsigned long long pit_ticks);

// renders the current frame as 8-bit indices plus a 256-entry palette
// (0xAARRGGBB). Returns 0 when no graphics mode is active.
int vga_render(uint8_t *pixels, int max_w, int max_h, int *w, int *h, uint32_t *palette);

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
