/*
	Interface between the console core (w32_console.cpp) and its optional
	SDL window front end (w32_window.cpp).
*/

#ifndef W32_CONSOLE_INTERNAL_H
#define W32_CONSOLE_INTERNAL_H

#include "w32_internal.h"

struct con_snapshot {
	int w = 0, h = 0;
	std::vector<uint16_t> cells;	/* code page byte | attribute << 8 */
	int cx = 0, cy = 0;
	bool cursor_visible = true;
	int cursor_size = 25;
	bool blink_enabled = false;
	std::string title;
};

/* console side, called from the window thread */
void w32con_snapshot(con_snapshot &s);
void w32con_key(bool down, WORD vk, WORD scan, uint32_t ch, DWORD ctrl, bool repeat);
void w32con_close_event(void);
void w32con_window_failed(void);
bool w32con_window_pending(void);

/* window side */
bool w32_window_start(int cols, int rows);
void w32_window_stop(void);
void w32_window_graphics(w32_frame_fn fn);

#endif
