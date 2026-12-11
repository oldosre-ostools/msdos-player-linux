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
typedef int (*w32_frame_fn)(uint8_t *pixels, int max_w, int max_h, int *w, int *h, uint32_t *palette);
int w32_graphics_available(void);
void w32_graphics_show(w32_frame_fn fn);
void w32_console_set_blink_source(const unsigned char *p, unsigned char mask);
/* MSDOS_WINDOW: mirror the console in a window; close_handler runs when the
   user closes the window */
void w32_window_startup(void (*close_handler)(void));
void w32_window_shutdown(void);
}
#endif

#endif
