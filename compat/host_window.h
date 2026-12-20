/*
	Interface between the SDL window (w32_window.cpp) and the console it
	shows and feeds: the POSIX console (w32_console.cpp) or, on Windows,
	the real console (win_bridge.cpp).
*/

#ifndef HOST_WINDOW_H
#define HOST_WINDOW_H

#ifdef _WIN32
#include <windows.h>
#include "../host.h"
#else
#include "w32_internal.h"
#endif
#include <stdint.h>
#include <string>
#include <vector>

struct con_snapshot {
	int w = 0, h = 0;
	std::vector<uint16_t> cells;	/* code page 437 byte | attribute << 8 */
	int cx = 0, cy = 0;
	bool cursor_visible = true;
	int cursor_size = 25;
	bool blink_enabled = false;
	uint32_t pal[16] = {};		/* 0xRRGGBB per attribute index */
	std::string title;
};

/* console side, called from the window thread */
void w32con_snapshot(con_snapshot &s);
void w32con_key(bool down, WORD vk, WORD scan, uint32_t ch, DWORD ctrl, bool repeat);
void w32con_close_event(void);
void w32con_window_failed(void);

/* window side */
bool w32_window_start(int cols, int rows);
void w32_window_stop(void);
void w32_window_graphics(w32_frame_fn fn);

#endif
