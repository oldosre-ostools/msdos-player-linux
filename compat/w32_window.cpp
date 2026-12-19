/*
	Win32 compatibility layer: optional SDL2 window for the text console.

	Enabled with MSDOS_WINDOW=1 (or MSDOS_WINDOW=<cols>x<rows>). The
	console's screen buffer is drawn the way a VGA draws text mode: a
	9x16 character cell from the VGA font (with the 9th column repeated
	for the line-drawing range C0h-DFh), 16 colours, blinking attribute
	bit 7 and a blinking hardware cursor. The window shows a 4:3 image and
	scales to any size.

	Keyboard input comes from SDL with real press and release events and
	PC scan codes, so programs that hook INT 9 or react to a lone Alt
	(QBasic, editors, games) behave as on real hardware.

	The same window shows the VGA graphics modes (vga.cpp): it opens when a
	program sets a graphics mode and closes when it goes back to text,
	unless MSDOS_WINDOW keeps it open for text as well.

	Built only when SDL2 is available (HAVE_SDL2).
*/

#ifdef HAVE_SDL2

#include "host_window.h"
#include "../vga_font.h"
#define SDL_MAIN_HANDLED	/* main() stays the program's own */
#include <SDL.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <thread>
#include <atomic>

static const uint32_t vga_argb[16] = {
	0xFF000000, 0xFF0000AA, 0xFF00AA00, 0xFF00AAAA, 0xFFAA0000, 0xFFAA00AA, 0xFFAA5500, 0xFFAAAAAA,
	0xFF555555, 0xFF5555FF, 0xFF55FF55, 0xFF55FFFF, 0xFFFF5555, 0xFFFF55FF, 0xFFFFFF55, 0xFFFFFFFF,
};

/* SDL scancode -> (virtual key, set 1 scan code, enhanced) */
struct keymap { SDL_Scancode sc; WORD vk; WORD scan; bool enh; };
static const keymap keys[] = {
	{SDL_SCANCODE_ESCAPE, VK_ESCAPE, 0x01, false},
	{SDL_SCANCODE_1, '1', 0x02, false}, {SDL_SCANCODE_2, '2', 0x03, false}, {SDL_SCANCODE_3, '3', 0x04, false},
	{SDL_SCANCODE_4, '4', 0x05, false}, {SDL_SCANCODE_5, '5', 0x06, false}, {SDL_SCANCODE_6, '6', 0x07, false},
	{SDL_SCANCODE_7, '7', 0x08, false}, {SDL_SCANCODE_8, '8', 0x09, false}, {SDL_SCANCODE_9, '9', 0x0A, false},
	{SDL_SCANCODE_0, '0', 0x0B, false}, {SDL_SCANCODE_MINUS, VK_OEM_MINUS, 0x0C, false},
	{SDL_SCANCODE_EQUALS, VK_OEM_PLUS, 0x0D, false}, {SDL_SCANCODE_BACKSPACE, VK_BACK, 0x0E, false},
	{SDL_SCANCODE_TAB, VK_TAB, 0x0F, false},
	{SDL_SCANCODE_Q, 'Q', 0x10, false}, {SDL_SCANCODE_W, 'W', 0x11, false}, {SDL_SCANCODE_E, 'E', 0x12, false},
	{SDL_SCANCODE_R, 'R', 0x13, false}, {SDL_SCANCODE_T, 'T', 0x14, false}, {SDL_SCANCODE_Y, 'Y', 0x15, false},
	{SDL_SCANCODE_U, 'U', 0x16, false}, {SDL_SCANCODE_I, 'I', 0x17, false}, {SDL_SCANCODE_O, 'O', 0x18, false},
	{SDL_SCANCODE_P, 'P', 0x19, false}, {SDL_SCANCODE_LEFTBRACKET, VK_OEM_4, 0x1A, false},
	{SDL_SCANCODE_RIGHTBRACKET, VK_OEM_6, 0x1B, false}, {SDL_SCANCODE_RETURN, VK_RETURN, 0x1C, false},
	{SDL_SCANCODE_LCTRL, VK_CONTROL, 0x1D, false},
	{SDL_SCANCODE_A, 'A', 0x1E, false}, {SDL_SCANCODE_S, 'S', 0x1F, false}, {SDL_SCANCODE_D, 'D', 0x20, false},
	{SDL_SCANCODE_F, 'F', 0x21, false}, {SDL_SCANCODE_G, 'G', 0x22, false}, {SDL_SCANCODE_H, 'H', 0x23, false},
	{SDL_SCANCODE_J, 'J', 0x24, false}, {SDL_SCANCODE_K, 'K', 0x25, false}, {SDL_SCANCODE_L, 'L', 0x26, false},
	{SDL_SCANCODE_SEMICOLON, VK_OEM_1, 0x27, false}, {SDL_SCANCODE_APOSTROPHE, VK_OEM_7, 0x28, false},
	{SDL_SCANCODE_GRAVE, VK_OEM_3, 0x29, false}, {SDL_SCANCODE_LSHIFT, VK_SHIFT, 0x2A, false},
	{SDL_SCANCODE_BACKSLASH, VK_OEM_5, 0x2B, false}, {SDL_SCANCODE_NONUSBACKSLASH, VK_OEM_102, 0x56, false},
	{SDL_SCANCODE_Z, 'Z', 0x2C, false}, {SDL_SCANCODE_X, 'X', 0x2D, false}, {SDL_SCANCODE_C, 'C', 0x2E, false},
	{SDL_SCANCODE_V, 'V', 0x2F, false}, {SDL_SCANCODE_B, 'B', 0x30, false}, {SDL_SCANCODE_N, 'N', 0x31, false},
	{SDL_SCANCODE_M, 'M', 0x32, false}, {SDL_SCANCODE_COMMA, VK_OEM_COMMA, 0x33, false},
	{SDL_SCANCODE_PERIOD, VK_OEM_PERIOD, 0x34, false}, {SDL_SCANCODE_SLASH, VK_OEM_2, 0x35, false},
	{SDL_SCANCODE_RSHIFT, VK_SHIFT, 0x36, false}, {SDL_SCANCODE_KP_MULTIPLY, VK_MULTIPLY, 0x37, false},
	{SDL_SCANCODE_LALT, VK_MENU, 0x38, false}, {SDL_SCANCODE_SPACE, VK_SPACE, 0x39, false},
	{SDL_SCANCODE_CAPSLOCK, VK_CAPITAL, 0x3A, false},
	{SDL_SCANCODE_F1, VK_F1, 0x3B, false}, {SDL_SCANCODE_F2, VK_F2, 0x3C, false}, {SDL_SCANCODE_F3, VK_F3, 0x3D, false},
	{SDL_SCANCODE_F4, VK_F4, 0x3E, false}, {SDL_SCANCODE_F5, VK_F5, 0x3F, false}, {SDL_SCANCODE_F6, VK_F6, 0x40, false},
	{SDL_SCANCODE_F7, VK_F7, 0x41, false}, {SDL_SCANCODE_F8, VK_F8, 0x42, false}, {SDL_SCANCODE_F9, VK_F9, 0x43, false},
	{SDL_SCANCODE_F10, VK_F10, 0x44, false}, {SDL_SCANCODE_NUMLOCKCLEAR, VK_NUMLOCK, 0x45, false},
	{SDL_SCANCODE_SCROLLLOCK, VK_SCROLL, 0x46, false},
	{SDL_SCANCODE_KP_7, VK_NUMPAD7, 0x47, false}, {SDL_SCANCODE_KP_8, VK_NUMPAD8, 0x48, false},
	{SDL_SCANCODE_KP_9, VK_NUMPAD9, 0x49, false}, {SDL_SCANCODE_KP_MINUS, VK_SUBTRACT, 0x4A, false},
	{SDL_SCANCODE_KP_4, VK_NUMPAD4, 0x4B, false}, {SDL_SCANCODE_KP_5, VK_NUMPAD5, 0x4C, false},
	{SDL_SCANCODE_KP_6, VK_NUMPAD6, 0x4D, false}, {SDL_SCANCODE_KP_PLUS, VK_ADD, 0x4E, false},
	{SDL_SCANCODE_KP_1, VK_NUMPAD1, 0x4F, false}, {SDL_SCANCODE_KP_2, VK_NUMPAD2, 0x50, false},
	{SDL_SCANCODE_KP_3, VK_NUMPAD3, 0x51, false}, {SDL_SCANCODE_KP_0, VK_NUMPAD0, 0x52, false},
	{SDL_SCANCODE_KP_PERIOD, VK_DECIMAL, 0x53, false},
	{SDL_SCANCODE_F11, VK_F11, 0x57, false}, {SDL_SCANCODE_F12, VK_F12, 0x58, false},
	{SDL_SCANCODE_KP_ENTER, VK_RETURN, 0x1C, true}, {SDL_SCANCODE_RCTRL, VK_CONTROL, 0x1D, true},
	{SDL_SCANCODE_KP_DIVIDE, VK_DIVIDE, 0x35, true}, {SDL_SCANCODE_PRINTSCREEN, VK_SNAPSHOT, 0x37, true},
	{SDL_SCANCODE_RALT, VK_MENU, 0x38, true}, {SDL_SCANCODE_HOME, VK_HOME, 0x47, true},
	{SDL_SCANCODE_UP, VK_UP, 0x48, true}, {SDL_SCANCODE_PAGEUP, VK_PRIOR, 0x49, true},
	{SDL_SCANCODE_LEFT, VK_LEFT, 0x4B, true}, {SDL_SCANCODE_RIGHT, VK_RIGHT, 0x4D, true},
	{SDL_SCANCODE_END, VK_END, 0x4F, true}, {SDL_SCANCODE_DOWN, VK_DOWN, 0x50, true},
	{SDL_SCANCODE_PAGEDOWN, VK_NEXT, 0x51, true}, {SDL_SCANCODE_INSERT, VK_INSERT, 0x52, true},
	{SDL_SCANCODE_DELETE, VK_DELETE, 0x53, true}, {SDL_SCANCODE_LGUI, VK_LWIN, 0x5B, true},
	{SDL_SCANCODE_RGUI, VK_RWIN, 0x5C, true}, {SDL_SCANCODE_APPLICATION, VK_APPS, 0x5D, true},
	{SDL_SCANCODE_PAUSE, VK_PAUSE, 0x45, false},
};

/* the character a US keyboard produces; the console converts it to the
   input code page. Unshifted / shifted pairs by scan code. */
static uint32_t key_char(WORD vk, WORD scan, bool enh, DWORD ctrl)
{
	static const char normal[0x40] =
		"\0\0331234567890-=\b\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
	static const char shifted[0x40] =
		"\0\033!@#$%^&*()_+\b\tQWERTYUIOP{}\r\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
	bool shift = ctrl & SHIFT_PRESSED;
	bool caps = ctrl & CAPSLOCK_ON;
	bool ctl = ctrl & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED);
	bool alt = ctrl & (LEFT_ALT_PRESSED | RIGHT_ALT_PRESSED);
	if(enh) {
		if(vk == VK_RETURN) return '\r';
		if(vk == VK_DIVIDE) return '/';
		return 0;
	}
	if(vk >= VK_NUMPAD0 && vk <= VK_DECIMAL) {
		if(!(ctrl & NUMLOCK_ON) || shift) return (vk == VK_MULTIPLY) ? '*' : (vk == VK_ADD) ? '+' : (vk == VK_SUBTRACT) ? '-' : 0;
		if(vk <= VK_NUMPAD9) return '0' + (vk - VK_NUMPAD0);
		return vk == VK_DECIMAL ? '.' : vk == VK_MULTIPLY ? '*' : vk == VK_ADD ? '+' : '-';
	}
	if(scan >= 0x40 || scan == 0x56) return scan == 0x56 ? (shift ? '|' : '\\') : 0;
	char c = shift ? shifted[scan] : normal[scan];
	if(caps && c >= 'a' && c <= 'z' && !shift) c -= 32;
	else if(caps && c >= 'A' && c <= 'Z' && shift) c += 32;
	if(ctl && !alt) {
		if((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) return (uint32_t)(toupper(c) - '@');
		if(c == '[') return 0x1B;
		if(c == '\\') return 0x1C;
		if(c == ']') return 0x1D;
		if(c == '\r') return '\n';
		if(scan == 0x03) return 0;	/* Ctrl+2 */
		if(c == '\b') return 0x7F;
	}
	return (uint32_t)(unsigned char)c;
}

static DWORD control_state(void)
{
	SDL_Keymod m = SDL_GetModState();
	DWORD c = 0;
	if(m & KMOD_SHIFT) c |= SHIFT_PRESSED;
	if(m & KMOD_LCTRL) c |= LEFT_CTRL_PRESSED;
	if(m & KMOD_RCTRL) c |= RIGHT_CTRL_PRESSED;
	if(m & KMOD_LALT) c |= LEFT_ALT_PRESSED;
	if(m & KMOD_RALT) c |= RIGHT_ALT_PRESSED;
	if(m & KMOD_CAPS) c |= CAPSLOCK_ON;
	if(m & KMOD_NUM) c |= NUMLOCK_ON;
	return c;
}

static std::atomic<bool> window_ok{false};
static std::atomic<bool> window_quit{false};

/* the DOS mouse: where the pointer events go, and where its cursor is */
static std::atomic<w32_mouse_event_fn> mouse_ev{nullptr};
static std::atomic<w32_mouse_cursor_fn> mouse_cur{nullptr};

extern "C" void w32_window_set_mouse(w32_mouse_event_fn event, w32_mouse_cursor_fn cursor)
{
	mouse_ev = event;
	mouse_cur = cursor;
}

/* the mouse driver's default arrow: X outline, . fill */
static const char *const arrow[16] = {
	"X           ",
	"XX          ",
	"X.X         ",
	"X..X        ",
	"X...X       ",
	"X....X      ",
	"X.....X     ",
	"X......X    ",
	"X.......X   ",
	"X........X  ",
	"X.....XXXXX ",
	"X..X..X     ",
	"X.X X..X    ",
	"XX  X..X    ",
	"X    X..X   ",
	"     XXXX   ",
};

static void draw_arrow(uint32_t *px, int w, int h, int x0, int y0)
{
	for(int y = 0; y < 16; y++) {
		for(int x = 0; arrow[y][x]; x++) {
			int X = x0 + x, Y = y0 + y;
			if(X < 0 || Y < 0 || X >= w || Y >= h) continue;
			if(arrow[y][x] == 'X') px[Y * w + X] = 0xFF000000;
			else if(arrow[y][x] == '.') px[Y * w + X] = 0xFFFFFFFF;
		}
	}
}

/* testing: MSDOS_WINDOW_EVENTS="ms:move fx fy;ms:down b;ms:up b;..." (times
   from the window opening, b: 1 left, 2 right, 4 middle) */
struct scripted { uint32_t at; char what; double fx, fy; int b; SDL_Scancode sc; };
static std::vector<scripted> load_script(void)
{
	std::vector<scripted> v;
	const char *e = getenv("MSDOS_WINDOW_EVENTS");
	if(!e) return v;
	std::string s = e;
	size_t a = 0;
	while(a < s.size()) {
		size_t b = s.find(';', a);
		if(b == std::string::npos) b = s.size();
		std::string item = s.substr(a, b - a);
		scripted x = {0, 0, 0, 0, 0, SDL_SCANCODE_UNKNOWN};
		char what[16] = "", key[32] = "";
		unsigned at = 0;
		double p1 = 0, p2 = 0;
		int count = 1;
		/* "ms:key NAME [count]": presses a key (an SDL scancode name, such
		   as Down, Return, Escape, 5) through the window's own key events */
		if(sscanf(item.c_str(), "%u:key %31s %d", &at, key, &count) >= 2) {
			x.at = at;
			x.what = 'k';
			x.sc = SDL_GetScancodeFromName(key);
			x.b = count > 0 ? count : 1;
			if(x.sc != SDL_SCANCODE_UNKNOWN) v.push_back(x);
			a = b + 1;
			continue;
		}
		int n = sscanf(item.c_str(), "%u:%15s %lf %lf", &at, what, &p1, &p2);
		if(n >= 2) {
			x.at = at;
			x.what = what[0];
			if(x.what == 'm' || x.what == 'r') { x.fx = p1; x.fy = p2; }
			else x.b = (int)p1;
			v.push_back(x);
		}
		a = b + 1;
	}
	return v;
}

static void draw(uint32_t *px, int pitch_px, const con_snapshot &s, bool blink_on, bool cursor_on)
{
	int W = s.w * 9;
	for(int row = 0; row < s.h; row++) {
		for(int col = 0; col < s.w; col++) {
			uint16_t cell = s.cells[row * s.w + col];
			uint8_t ch = cell & 0xFF, attr = cell >> 8;
			uint32_t fg = vga_argb[attr & 15];
			uint32_t bg = vga_argb[(attr >> 4) & (s.blink_enabled ? 7 : 15)];
			bool hide = s.blink_enabled && (attr & 0x80) && !blink_on;
			const uint8_t *glyph = vga_font_8x16 + ch * 16;
			bool line_char = ch >= 0xC0 && ch <= 0xDF;
			for(int y = 0; y < 16; y++) {
				uint8_t bits = hide ? 0 : glyph[y];
				uint32_t *p = px + (row * 16 + y) * pitch_px + col * 9;
				for(int x = 0; x < 8; x++) p[x] = (bits & (0x80 >> x)) ? fg : bg;
				p[8] = (line_char && (bits & 1)) ? fg : bg;
			}
		}
	}
	/* hardware cursor: scan lines from the cursor size, like CGA/VGA */
	if(cursor_on && s.cursor_visible && s.cx >= 0 && s.cy >= 0 && s.cx < s.w && s.cy < s.h) {
		int lines = s.cursor_size >= 100 ? 16 : s.cursor_size > 50 ? 16 * s.cursor_size / 100 : 2;
		if(lines < 1) lines = 1;
		uint8_t attr = s.cells[s.cy * s.w + s.cx] >> 8;
		uint32_t fg = vga_argb[attr & 15];
		for(int y = 16 - lines; y < 16 - (lines == 2 ? 1 : 0); y++) {
			uint32_t *p = px + (s.cy * 16 + y) * pitch_px + s.cx * 9;
			for(int x = 0; x < 9; x++) p[x] = fg;
		}
	}
	(void)W;
}

static std::atomic<w32_frame_fn> frame_src{nullptr};
static std::thread *win_thread = NULL;	/* never destroyed: exit() must not terminate */
static bool win_running = false;
static bool win_text = false;	/* MSDOS_WINDOW: text is shown when no graphics */

/* text: also show the console when no graphics mode is active (MSDOS_WINDOW),
   otherwise the window exists for a graphics mode only */
static void window_thread(bool text)
{
	SDL_SetMainReady();
	if(SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
		fprintf(stderr, "msdos: window: %s%s\n", SDL_GetError(), text ? ", using the terminal" : "");
		if(text) w32con_window_failed();
		window_quit = true;
		return;
	}
	SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, text ? "linear" : "nearest");
	/* a VGA screen is shown at 4:3, like on a VGA monitor */
	int win_w = 1280, win_h = 960;
	SDL_Rect usable;
	if(SDL_GetDisplayUsableBounds(0, &usable) == 0) {
		while(win_h > usable.h * 9 / 10 && win_h > 480) { win_w = win_w * 3 / 4; win_h = win_h * 3 / 4; }
	}
	SDL_Window *win = SDL_CreateWindow("MS-DOS Player", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, win_w, win_h, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
	SDL_Renderer *ren = win ? SDL_CreateRenderer(win, -1, SDL_RENDERER_PRESENTVSYNC) : NULL;
	if(win && !ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
	if(!win || !ren) {
		fprintf(stderr, "msdos: window: %s%s\n", SDL_GetError(), text ? ", using the terminal" : "");
		if(win) SDL_DestroyWindow(win);
		SDL_QuitSubSystem(SDL_INIT_VIDEO);
		if(text) w32con_window_failed();
		window_quit = true;
		return;
	}
	window_ok = true;
	SDL_Texture *tex = NULL;
	int tex_w = 0, tex_h = 0;
	bool tex_graphics = false;
	std::vector<uint32_t> pixels;
	/* graphics frames, up to SVGA resolutions */
	const int frame_max_w = 1280, frame_max_h = 1024;
	std::vector<uint32_t> frame((size_t)frame_max_w * frame_max_h);
	con_snapshot snap, last;
	bool last_blink = false, last_cursor = false, have_last = false;
	int logical_w = 4 * 160, logical_h = 3 * 160;	/* what mouse coordinates refer to */
	int mbuttons = 0;
	double mfx = 0.5, mfy = 0.5;
	double last_cfx = -1, last_cfy = -1;
	bool system_cursor = true, system_cursor_dirty = false;
	std::vector<scripted> script = load_script();
	size_t script_pos = 0;
	uint32_t t_open = SDL_GetTicks();
	auto mouse_to_dos = [&]() {
		w32_mouse_event_fn f = mouse_ev.load();
		if(f) f(0, mfx, mfy, mbuttons, 0);
	};
	/* captured mouse: relative motion, like a real mouse (Ctrl+F10, or the
	   first click with MSDOS_MOUSE=grab, as DOSBox's autolock) */
	const char *mouse_opt = getenv("MSDOS_MOUSE");
	bool grab_on_click = mouse_opt && strcmp(mouse_opt, "grab") == 0;
	bool grabbed = false;
	std::string base_title = "MS-DOS Player", shown_title;
	auto update_title = [&]() {
		std::string t = base_title;
		if(grabbed) t += " - mouse captured (Ctrl+F10 releases)";
		if(t != shown_title) {
			SDL_SetWindowTitle(win, t.c_str());
			shown_title = t;
		}
	};
	auto set_grab = [&](bool on) {
		if(on == grabbed || !mouse_ev.load()) return;
		grabbed = on;
		SDL_SetRelativeMouseMode(on ? SDL_TRUE : SDL_FALSE);
		if(!on) system_cursor_dirty = true;
		update_title();
	};
	auto mouse_rel_to_dos = [&](double dfx, double dfy) {
		w32_mouse_event_fn f = mouse_ev.load();
		if(f) f(1, dfx, dfy, mbuttons, 0);
	};
	auto mouse_at = [&](int x, int y) {
		mfx = logical_w > 0 ? (double)x / logical_w : 0;
		mfy = logical_h > 0 ? (double)y / logical_h : 0;
		if(mfx < 0) mfx = 0;
		if(mfy < 0) mfy = 0;
		if(mfx > 0.9999) mfx = 0.9999;
		if(mfy > 0.9999) mfy = 0.9999;
	};
	auto button_bit = [](Uint8 b) { return b == SDL_BUTTON_LEFT ? 1 : b == SDL_BUTTON_RIGHT ? 2 : b == SDL_BUTTON_MIDDLE ? 4 : 0; };
	std::string last_title;
	const char *dump = getenv("MSDOS_WINDOW_DUMP");	/* testing: save each new frame */

	auto set_texture = [&](int w, int h, bool graphics) {
		if(w == tex_w && h == tex_h && graphics == tex_graphics && tex) return;
		if(tex) SDL_DestroyTexture(tex);
		tex_w = w;
		tex_h = h;
		tex_graphics = graphics;
		tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, tex_w, tex_h);
		pixels.assign((size_t)tex_w * tex_h, 0xFF000000);
	};
	auto present = [&]() {
		SDL_UpdateTexture(tex, NULL, pixels.data(), tex_w * 4);
		SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
		SDL_RenderClear(ren);
		SDL_RenderCopy(ren, tex, NULL, NULL);
		SDL_RenderPresent(ren);
		if(dump) {
			SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(pixels.data(), tex_w, tex_h, 32, tex_w * 4, SDL_PIXELFORMAT_ARGB8888);
			if(s) {
				/* whole files only: written aside, then renamed over */
				std::string tmp = std::string(dump) + ".tmp";
				if(SDL_SaveBMP(s, tmp.c_str()) == 0) {
					remove(dump);
					rename(tmp.c_str(), dump);
				}
				SDL_FreeSurface(s);
			}
		}
	};

	while(!window_quit) {
		SDL_Event ev;
		if(SDL_WaitEventTimeout(&ev, 14)) {
			do {
				switch(ev.type) {
				case SDL_QUIT:
					w32con_close_event();
					break;
				case SDL_KEYDOWN:
				case SDL_KEYUP: {
					if(ev.key.keysym.sym == SDLK_F10 && (SDL_GetModState() & KMOD_CTRL)) {
						if(ev.type == SDL_KEYDOWN && !ev.key.repeat) set_grab(!grabbed);
						break;	/* the window's own key */
					}
					for(auto &k : keys) {
						if(k.sc != ev.key.keysym.scancode) continue;
						DWORD ctrl = control_state();
						if(k.enh) ctrl |= ENHANCED_KEY;
						uint32_t ch = key_char(k.vk, k.scan, k.enh, ctrl);
						w32con_key(ev.type == SDL_KEYDOWN, k.vk, k.scan, ch, ctrl, ev.key.repeat != 0);
						break;
					}
					break;
				}
				case SDL_WINDOWEVENT:
					have_last = false;	/* exposed/resized: redraw */
					if(ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST) set_grab(false);
					break;
				case SDL_MOUSEMOTION:
					if(grabbed) {
						/* (scaled to the logical size, like the positions) */
						mouse_rel_to_dos((double)ev.motion.xrel / logical_w, (double)ev.motion.yrel / logical_h);
					} else {
						mouse_at(ev.motion.x, ev.motion.y);
						mouse_to_dos();
					}
					break;
				case SDL_MOUSEBUTTONDOWN:
				case SDL_MOUSEBUTTONUP:
					if(!grabbed && grab_on_click && ev.type == SDL_MOUSEBUTTONDOWN && mouse_ev.load()) {
						set_grab(true);
						break;	/* the capturing click is not the program's */
					}
					if(ev.type == SDL_MOUSEBUTTONDOWN) mbuttons |= button_bit(ev.button.button);
					else mbuttons &= ~button_bit(ev.button.button);
					if(grabbed) {
						mouse_rel_to_dos(0, 0);
					} else {
						mouse_at(ev.button.x, ev.button.y);
						mouse_to_dos();
					}
					break;
				default:
					break;
				}
			} while(SDL_PollEvent(&ev));
		}
		while(script_pos < script.size() && SDL_GetTicks() - t_open >= script[script_pos].at) {
			const scripted &e = script[script_pos++];
			if(e.what == 'g') { set_grab(!grabbed); continue; }
			if(e.what == 'k') {
				for(int i = 0; i < e.b; i++) {
					SDL_Event k;
					memset(&k, 0, sizeof(k));
					k.key.keysym.scancode = e.sc;
					k.key.keysym.sym = SDL_GetKeyFromScancode(e.sc);
					k.type = SDL_KEYDOWN;
					k.key.state = SDL_PRESSED;
					SDL_PushEvent(&k);
					k.type = SDL_KEYUP;
					k.key.state = SDL_RELEASED;
					SDL_PushEvent(&k);
				}
				continue;
			}
			if(e.what == 'r') { mouse_rel_to_dos(e.fx, e.fy); continue; }
			if(e.what == 'm') { mfx = e.fx; mfy = e.fy; }
			else if(e.what == 'd') mbuttons |= e.b;
			else if(e.what == 'u') mbuttons &= ~e.b;
			if(grabbed) mouse_rel_to_dos(0, 0);
			else mouse_to_dos();
		}
		/* the DOS mouse cursor, drawn by us while the driver shows it */
		double cfx = 0, cfy = 0;
		w32_mouse_cursor_fn cf = mouse_cur.load();
		bool dos_cursor = cf && cf(&cfx, &cfy) && cfx >= 0 && cfx <= 1 && cfy >= 0 && cfy <= 1;
		if(dos_cursor == system_cursor || system_cursor_dirty) {
			/* (hidden anyway while captured) */
			system_cursor = !dos_cursor;
			system_cursor_dirty = false;
			SDL_ShowCursor(system_cursor ? SDL_ENABLE : SDL_DISABLE);
		}
		if(!dos_cursor) cfx = cfy = -1;
		w32_frame_fn fn = frame_src.load();
		int gw = 0, gh = 0;
		if(fn && fn(frame.data(), frame_max_w, frame_max_h, &gw, &gh) && gw > 0 && gh > 0) {
			/* graphics: every frame, the program may change the palette only */
			if(!tex_graphics || gw != tex_w || gh != tex_h) {
				set_texture(gw, gh, true);
				/* 4:3 (5:4 for 1280x1024), at least 640x480; the window grows
				   for SVGA resolutions while the desktop has room */
				logical_w = (gw > 640) ? gw : 640;
				logical_h = (gw * 4 == gh * 5) ? logical_w * 4 / 5 : logical_w * 3 / 4;
				SDL_RenderSetLogicalSize(ren, logical_w, logical_h);
				int cw = 0, ch = 0;
				SDL_GetWindowSize(win, &cw, &ch);
				SDL_DisplayMode dm;
				if(logical_w > 640 && (cw < logical_w || ch < logical_h) &&
				   SDL_GetDesktopDisplayMode(SDL_GetWindowDisplayIndex(win), &dm) == 0 &&
				   logical_w <= dm.w * 9 / 10 && logical_h <= dm.h * 9 / 10 &&
				   !(SDL_GetWindowFlags(win) & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP))) {
					SDL_SetWindowSize(win, logical_w, logical_h);
				}
			}
			memcpy(pixels.data(), frame.data(), (size_t)gw * gh * sizeof(uint32_t));
			if(dos_cursor) draw_arrow(pixels.data(), gw, gh, (int)(cfx * gw), (int)(cfy * gh));
			present();
			have_last = false;
			continue;
		}
		if(!text) continue;	/* between modes: keep the last picture */

		uint32_t t = SDL_GetTicks();
		bool blink = (t / 267) % 2 == 0;	/* ~1.9 Hz, like VGA attribute blink */
		bool cursor = (t / 133) % 2 == 0;	/* cursor blinks twice as fast */
		w32con_snapshot(snap);
		if(snap.title != last_title) {
			base_title = snap.title.empty() ? "MS-DOS Player" : snap.title;
			update_title();
			last_title = snap.title;
		}
		bool changed = !have_last || snap.w != last.w || snap.h != last.h || snap.cells != last.cells ||
			snap.cx != last.cx || snap.cy != last.cy || snap.cursor_visible != last.cursor_visible ||
			snap.cursor_size != last.cursor_size || snap.blink_enabled != last.blink_enabled ||
			blink != last_blink || cursor != last_cursor || cfx != last_cfx || cfy != last_cfy;
		if(!changed) continue;
		if(tex_graphics || snap.w * 9 != tex_w || snap.h * 16 != tex_h) {
			set_texture(snap.w * 9, snap.h * 16, false);
			/* 4:3 for 25 (and 50) line modes, square cells otherwise */
			int lw = 4 * 120, lh = 3 * 120;
			if(snap.h != 25 && snap.h != 50 && snap.h != 43) { lw = tex_w; lh = tex_h; }
			logical_w = lw;
			logical_h = lh;
			SDL_RenderSetLogicalSize(ren, lw, lh);
		}
		draw(pixels.data(), tex_w, snap, blink, cursor);
		if(dos_cursor && snap.w > 0 && snap.h > 0) {
			/* text modes: the driver's default cursor inverts the cell */
			int cx = (int)(cfx * snap.w), cy = (int)(cfy * snap.h);
			cx = (cx < 0) ? 0 : (cx >= snap.w) ? snap.w - 1 : cx;
			cy = (cy < 0) ? 0 : (cy >= snap.h) ? snap.h - 1 : cy;
			for(int y = cy * 16; y < (cy + 1) * 16 && y < tex_h; y++) {
				for(int x = cx * 9; x < (cx + 1) * 9 && x < tex_w; x++) {
					pixels[(size_t)y * tex_w + x] ^= 0x00FFFFFF;
				}
			}
		}
		present();
		last = snap;
		last_blink = blink;
		last_cursor = cursor;
		last_cfx = cfx;
		last_cfy = cfy;
		have_last = true;
	}
	if(tex) SDL_DestroyTexture(tex);
	SDL_DestroyRenderer(ren);
	SDL_DestroyWindow(win);
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

static bool start(bool text)
{
	if(win_running) return window_ok;
	window_ok = false;
	window_quit = false;
	win_text = text;
	win_thread = new std::thread(window_thread, text);
	win_running = true;
	/* wait until the window is up (or failed) so output is not lost */
	for(int i = 0; i < 500 && !window_ok && !window_quit; i++) SDL_Delay(10);
	return window_ok;
}

static void stop(void)
{
	if(!win_running) return;
	window_quit = true;
	if(win_thread && win_thread->get_id() == std::this_thread::get_id()) {
		/* closing the window ends the program from the window thread */
		win_thread->detach();
		win_running = false;
		return;
	}
	if(win_thread && win_thread->joinable()) win_thread->join();
	delete win_thread;
	win_thread = NULL;
	win_running = false;
	window_ok = false;
}

bool w32_window_start(int cols, int rows)
{
	(void)cols;
	(void)rows;
	return start(true);
}

void w32_window_stop(void)
{
	if(!window_ok) return;
	/* let the last frame show */
	SDL_Delay(50);
	stop();
}

void w32_window_graphics(w32_frame_fn fn)
{
	frame_src = fn;
	if(win_running && win_text) return;	/* the text window shows graphics too */
	if(fn) {
		start(false);
	} else {
		stop();
	}
}

#endif /* HAVE_SDL2 */
