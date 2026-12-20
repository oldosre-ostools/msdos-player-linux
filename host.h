/*
	Host front end (SDL2 window, audio) as seen from the emulator core.

	On POSIX these come with the Win32 compatibility layer (compat/
	win32compat.h); on Windows they are declared here and implemented in
	compat/win_bridge.cpp, which works without SDL2 too (then there is no
	window and w32_graphics_available() is 0).
*/

#ifndef HOST_H
#define HOST_H

#include <stdint.h>

#ifdef _WIN32
extern "C" {
typedef int (*w32_frame_fn)(uint32_t *pixels, int max_w, int max_h, int *w, int *h);	/* 0xAARRGGBB */
int w32_graphics_available(void);
void w32_graphics_show(w32_frame_fn fn);
/* the pointer over the window: events (position 0..1 over the screen,
   buttons bit 0 left, 1 right, 2 middle) and where to draw the DOS mouse
   cursor (returns 0 when it is hidden) */
typedef void (*w32_mouse_event_fn)(int relative, double x, double y, int buttons, int wheel);	/* relative: x, y are window fractions moved */
typedef int (*w32_mouse_cursor_fn)(double *fx, double *fy);
void w32_window_set_mouse(w32_mouse_event_fn event, w32_mouse_cursor_fn cursor);
void w32_console_set_blink_source(const unsigned char *p, unsigned char mask);
void w32_console_set_palette_source(uint32_t (*fn)(int idx));
/* MSDOS_WINDOW: mirror the console in a window; close_handler runs when the
   user closes the window */
void w32_window_startup(void (*close_handler)(void));
void w32_window_shutdown(void);
}
#endif

#endif
