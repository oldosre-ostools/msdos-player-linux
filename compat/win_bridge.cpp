/*
	Windows: connects the SDL window (w32_window.cpp) to the real console.

	The window shows the console's screen buffer (ReadConsoleOutputW) or a
	VGA graphics frame, and its keys go into the console's input buffer
	(WriteConsoleInputW), where msdos reads them as it reads typed keys. So
	the emulator core works exactly as with the console alone, and the
	console window stays usable too.

	Built on Windows only; without SDL2 (HAVE_SDL2) everything here is a
	stub that reports no window.
*/

#ifdef _WIN32

#include "host_window.h"
#include "cp437.h"
#include <stdlib.h>
#include <string.h>

static const unsigned char *blink_src = NULL;
static unsigned char blink_mask = 0;
static void (*close_fn)(void) = NULL;

extern "C" void w32_console_set_blink_source(const unsigned char *p, unsigned char mask)
{
	blink_src = p;
	blink_mask = mask;
}

static uint32_t (*palette_src)(int) = NULL;

extern "C" void w32_console_set_palette_source(uint32_t (*fn)(int idx))
{
	palette_src = fn;
}

#ifdef HAVE_SDL2

static bool text_window = false;	/* MSDOS_WINDOW */

static HANDLE con_out(void)
{
	static HANDLE h = INVALID_HANDLE_VALUE;
	if(h == INVALID_HANDLE_VALUE) {
		h = CreateFileA("CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
	}
	return h;
}

static HANDLE con_in(void)
{
	static HANDLE h = INVALID_HANDLE_VALUE;
	if(h == INVALID_HANDLE_VALUE) {
		h = CreateFileA("CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
	}
	return h;
}

static uint8_t to_cp437(WCHAR c)
{
	static uint8_t rev[65536];
	static bool init = false;
	if(!init) {
		memset(rev, '?', sizeof(rev));
		for(int i = 255; i >= 0; i--) {
			rev[cp437_glyph[i]] = (uint8_t)i;
		}
		for(int i = 1; i < 0x20; i++) {
			rev[i] = (uint8_t)i;	/* raw control characters */
		}
		rev[0] = 0;
		rev[0x20] = 0x20;
		init = true;
	}
	return rev[c];
}

void w32con_snapshot(con_snapshot &s)
{
	CONSOLE_SCREEN_BUFFER_INFO bi;
	HANDLE out = con_out();
	if(!GetConsoleScreenBufferInfo(out, &bi)) {
		s.w = s.h = 0;
		s.cells.clear();
		return;
	}
	int w = bi.srWindow.Right - bi.srWindow.Left + 1;
	int h = bi.srWindow.Bottom - bi.srWindow.Top + 1;
	std::vector<CHAR_INFO> buf((size_t)w * h);
	COORD size = { (SHORT)w, (SHORT)h }, at = { 0, 0 };
	SMALL_RECT r = bi.srWindow;
	ReadConsoleOutputW(out, buf.data(), size, at, &r);
	s.w = w;
	s.h = h;
	s.cells.resize(buf.size());
	for(size_t i = 0; i < buf.size(); i++) {
		s.cells[i] = (uint16_t)(to_cp437(buf[i].Char.UnicodeChar) | ((buf[i].Attributes & 0xff) << 8));
	}
	s.cx = bi.dwCursorPosition.X - bi.srWindow.Left;
	s.cy = bi.dwCursorPosition.Y - bi.srWindow.Top;
	CONSOLE_CURSOR_INFO ci;
	if(GetConsoleCursorInfo(out, &ci)) {
		s.cursor_visible = ci.bVisible != FALSE;
		s.cursor_size = (int)ci.dwSize;
	}
	s.blink_enabled = blink_src != NULL && (*blink_src & blink_mask);
	/* the window shows the program's palette; the console itself keeps its
	   own colour table */
	static const uint32_t vga_rgb[16] = {
		0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
		0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
	};
	for(int i = 0; i < 16; i++) s.pal[i] = palette_src ? palette_src(i) : vga_rgb[i];
	char title[256];
	DWORD n = GetConsoleTitleA(title, sizeof(title));
	s.title.assign(title, n);
}

void w32con_key(bool down, WORD vk, WORD scan, uint32_t ch, DWORD ctrl, bool repeat)
{
	(void)repeat;
	INPUT_RECORD ir;
	memset(&ir, 0, sizeof(ir));
	ir.EventType = KEY_EVENT;
	ir.Event.KeyEvent.bKeyDown = down ? TRUE : FALSE;
	ir.Event.KeyEvent.wRepeatCount = 1;
	ir.Event.KeyEvent.wVirtualKeyCode = vk;
	ir.Event.KeyEvent.wVirtualScanCode = scan;
	ir.Event.KeyEvent.uChar.UnicodeChar = (WCHAR)(ch < 0x80 ? ch : (ch < 0x100 ? cp437_glyph[ch] : ch));
	ir.Event.KeyEvent.dwControlKeyState = ctrl;
	DWORD written;
	WriteConsoleInputW(con_in(), &ir, 1, &written);
}

void w32con_close_event(void)
{
	if(close_fn != NULL) {
		close_fn();
	}
}

void w32con_window_failed(void)
{
	text_window = false;
}

static bool have_display(void)
{
	const char *g = getenv("MSDOS_GRAPHICS");
	return !(g && strcmp(g, "0") == 0);
}

extern "C" int w32_graphics_available(void)
{
	return have_display() ? 1 : 0;
}

extern "C" void w32_graphics_show(w32_frame_fn fn)
{
	w32_window_graphics(fn);
}

extern "C" void w32_window_startup(void (*close_handler)(void))
{
	close_fn = close_handler;
	const char *w = getenv("MSDOS_WINDOW");
	/* any value but 0/off (a size such as 80x50 is the console's own here) */
	if(w && *w && strcmp(w, "0") != 0 && _stricmp(w, "off") != 0) {
		CONSOLE_SCREEN_BUFFER_INFO bi;
		int cols = 80, rows = 25;
		if(GetConsoleScreenBufferInfo(con_out(), &bi)) {
			cols = bi.srWindow.Right - bi.srWindow.Left + 1;
			rows = bi.srWindow.Bottom - bi.srWindow.Top + 1;
		}
		text_window = w32_window_start(cols, rows);
	}
}

extern "C" void w32_window_shutdown(void)
{
	if(text_window) {
		w32_window_stop();
		text_window = false;
	} else {
		w32_window_graphics(NULL);
	}
}

#else	/* no SDL2 */

extern "C" int w32_graphics_available(void) { return 0; }
extern "C" void w32_graphics_show(w32_frame_fn) {}
extern "C" void w32_window_startup(void (*close_handler)(void)) { close_fn = close_handler; }
extern "C" void w32_window_shutdown(void) {}
extern "C" void w32_window_set_mouse(w32_mouse_event_fn, w32_mouse_cursor_fn) {}

#endif	/* HAVE_SDL2 */

#endif	/* _WIN32 */
