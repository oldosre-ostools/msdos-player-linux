/*
	Win32 compatibility layer: the console, on a POSIX terminal.

	msdos.cpp drives the Win32 console as its text screen, reading it
	back as well as writing it. Here the console is a virtual screen
	buffer. A renderer thread diffs it against what the terminal shows
	and sends only the changes as VT sequences:

	  - every code page byte is shown as its glyph, including the VGA
	    control-range symbols (0x01 = U+263A and so on) and 0x7F;
	  - colours are the program's own VGA palette (palette registers and
	    DAC) in 24-bit colour when the terminal advertises it (COLORTERM),
	    otherwise the 16 ANSI colours. A palette change applies to cells
	    written after it; the window repaints in full;
	  - attribute bit 7 blinks in software when the BIOS blink bit is on
	    (INT 10h AX=1003h), else it is a bright background, as on VGA.

	Rendering is inline, like a Windows console window: the program's
	screen starts where the shell cursor is, cells the program never
	touched are left alone, and full-screen scrolls become real newlines
	so output stays in the terminal's scrollback.

	Input is read from the terminal in raw mode and turned into
	INPUT_RECORD key events with virtual-key and set 1 scan codes. If
	the terminal speaks the kitty keyboard protocol we get real key-up
	events and bare modifier keys, which INT 9 programs need.
*/

#include "w32_internal.h"
#include "w32_console_internal.h"
#include "cp437.h"
#include <termios.h>
#include <sys/ioctl.h>
#include <poll.h>
#include <deque>
#include <thread>
#include <atomic>

/* ------------------------------------------------------------------------
	state
------------------------------------------------------------------------ */

enum { CELL_LEAD = 1, CELL_TRAIL = 2 };

struct cell {
	uint32_t ch;	/* code point as stored (controls stay controls) */
	uint16_t attr;
	uint8_t byte;	/* code page byte for ReadConsoleOutputA */
	uint8_t flags;
	/* 24-bit colour: the palette's colours when the cell was written, for
	   the foreground, the background and the background while attribute
	   bit 7 blinks (palette registers 0-7) */
	uint32_t fg_rgb, bg_rgb, bg7_rgb;
};

/* what is on the terminal (or unknown) */
struct drawn {
	uint32_t glyph;
	uint32_t fg, bg;	/* palette index or 0x1000000|rgb */
	uint8_t ul;
	uint8_t known;
	bool operator==(const drawn &o) const { return known && o.known && glyph == o.glyph && fg == o.fg && bg == o.bg && ul == o.ul; }
};

struct w32_console_obj : w32_object {
	w32_console_obj(w32_type t) : w32_object(t) {}
};

static std::recursive_mutex con_lock;
static std::condition_variable_any render_cv;

static int width = 80, height = 25;
static std::vector<cell> buf;
static std::vector<uint8_t> touched;
static std::vector<drawn> shadow;
static int cur_x = 0, cur_y = 0;
static WORD cur_attr = 7;
static CONSOLE_CURSOR_INFO cursor_info = {25, TRUE};
static DWORD in_mode = ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_MOUSE_INPUT | ENABLE_INSERT_MODE | ENABLE_QUICK_EDIT_MODE | ENABLE_EXTENDED_FLAGS;
static DWORD out_mode = ENABLE_PROCESSED_OUTPUT | ENABLE_WRAP_AT_EOL_OUTPUT;
static std::string title;
static bool dirty = false;
static int scroll_pending = 0;	/* full-screen scroll-ups not yet sent */

static const unsigned char *blink_src = NULL;
static unsigned char blink_mask = 0;

static int tty_fd = -1;		/* our own descriptor on the terminal */
static bool active = false;	/* raw mode + renderer running */
static bool shut_down_once = false;
static struct termios saved_tio;
static bool have_saved_tio = false;
static int term_cols = 80, term_rows = 25;
static int origin_row = 0;	/* terminal row (0-based) of buffer row 0 */

/* mouse: reported by the terminal (xterm SGR protocol) while a program has
   console mouse input on, i.e. ENABLE_MOUSE_INPUT without quick edit, as
   msdos sets it when a DOS program uses the mouse */
static bool mouse_reporting = false;
static DWORD mouse_buttons = 0;
static void update_mouse_reporting(void);
static bool truecolor = false;
static bool kitty_keys = false;
static std::atomic<bool> resize_flag{false};
static int wake_pipe[2] = {-1, -1};
static bool window_mode = false;	/* MSDOS_WINDOW: SDL window instead of the terminal */
static std::atomic<int> window_state{0};	/* 0 idle, 1 starting, 2 failed */

static w32_console_obj *con_in_obj = NULL, *con_out_obj = NULL;

static std::deque<INPUT_RECORD> inq;
static std::condition_variable_any input_cv;

static std::vector<PHANDLER_ROUTINE> ctrl_handlers;
static bool ctrl_c_ignored = false;

static DWORD mod_state = 0;	/* modifier and toggle state for GetKeyState */

static void ensure_active(void);
static void render_now(void);

/* ------------------------------------------------------------------------
	terminal helpers
------------------------------------------------------------------------ */

static void tty_write(const char *s, size_t n)
{
	while(n > 0 && tty_fd >= 0) {
		ssize_t r = ::write(tty_fd, s, n);
		if(r < 0) {
			if(errno == EINTR) continue;
			if(errno == EAGAIN) { struct pollfd p = {tty_fd, POLLOUT, 0}; poll(&p, 1, 100); continue; }
			return;
		}
		s += r;
		n -= r;
	}
}
static void tty_write(const std::string &s) { tty_write(s.data(), s.size()); }

static void query_term_size(void)
{
	struct winsize ws;
	if(tty_fd >= 0 && ioctl(tty_fd, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
		term_cols = ws.ws_col;
		term_rows = ws.ws_row;
	}
}

static int high_fd(int fd)
{
	/* keep our descriptors out of the low numbers DOS handles live in */
	if(fd < 0) return fd;
	int h = fcntl(fd, F_DUPFD_CLOEXEC, 200);
	if(h < 0) return fd;
	close(fd);
	return h;
}

static void on_sigwinch(int) { resize_flag = true; if(wake_pipe[1] >= 0) { char c = 'w'; if(write(wake_pipe[1], &c, 1)) {} } }

static inline void paint(struct cell &c);

static void reset_buffer(int w, int h)
{
	std::vector<cell> nb(w * h);
	std::vector<uint8_t> nt(w * h, 0);
	std::vector<drawn> ns(w * h);
	cell blank = {' ', cur_attr, ' ', 0};
	paint(blank);
	drawn unknown = {0, 0, 0, 0, 0};
	for(int i = 0; i < w * h; i++) { nb[i] = blank; ns[i] = unknown; }
	for(int y = 0; y < h && y < height; y++) {
		for(int x = 0; x < w && x < width; x++) {
			if(!buf.empty()) {
				nb[y * w + x] = buf[y * width + x];
				nt[y * w + x] = touched[y * width + x];
				ns[y * w + x] = shadow[y * width + x];
			}
		}
	}
	buf.swap(nb);
	touched.swap(nt);
	shadow.swap(ns);
	width = w;
	height = h;
	if(cur_x >= w) cur_x = w - 1;
	if(cur_y >= h) cur_y = h - 1;
	dirty = true;
}

/* read terminal replies during start-up (cursor position, kitty flags) */
static bool read_reply(std::string &out, char final, int timeout_ms)
{
	out.clear();
	for(;;) {
		struct pollfd p = {tty_fd, POLLIN, 0};
		if(poll(&p, 1, timeout_ms) <= 0) return false;
		char c;
		if(::read(tty_fd, &c, 1) != 1) return false;
		out += c;
		if(c == final && out.size() >= 3) return true;
		if(out.size() > 64) return false;
	}
}

static void start_input_thread(void);
static void start_render_thread(void);

static bool open_window(void)
{
#ifdef HAVE_SDL2
	const char *w = getenv("MSDOS_WINDOW");
	if(!w || !*w || strcmp(w, "0") == 0) return false;
	/* without a graphical session SDL may pick a headless driver and the
	   output would go nowhere; SDL_VIDEODRIVER overrides the check */
	const char *dpy = getenv("DISPLAY"), *wl = getenv("WAYLAND_DISPLAY"), *drv = getenv("SDL_VIDEODRIVER");
	if(!(dpy && *dpy) && !(wl && *wl) && !(drv && *drv)) {
		fprintf(stderr, "msdos: MSDOS_WINDOW needs a graphical session (no DISPLAY or WAYLAND_DISPLAY), using the terminal\n");
		return false;
	}
	int cols = 80, rows = 25;
	if(strchr(w, 'x')) sscanf(w, "%dx%d", &cols, &rows);
	if(cols < 40 || cols > 256) cols = 80;
	if(rows < 10 || rows > 128) rows = 25;
	term_cols = cols;
	term_rows = rows;
	reset_buffer(cols, rows);
	window_state = 1;
	if(w32_window_start(cols, rows)) {
		window_mode = true;
		return true;
	}
	window_state = 2;
	return false;
#else
	static bool warned = false;
	const char *w = getenv("MSDOS_WINDOW");
	if(w && *w && strcmp(w, "0") != 0 && !warned) {
		warned = true;
		fprintf(stderr, "msdos: built without SDL2, MSDOS_WINDOW ignored\n");
	}
	return false;
#endif
}

static bool have_display(void)
{
	const char *dpy = getenv("DISPLAY"), *wl = getenv("WAYLAND_DISPLAY"), *drv = getenv("SDL_VIDEODRIVER");
	return (dpy && *dpy) || (wl && *wl) || (drv && *drv);
}

int w32_graphics_available(void)
{
#ifdef HAVE_SDL2
	/* MSDOS_GRAPHICS=0 keeps the old memory layout (conventional memory up
	   to B8000h) and ignores graphics mode sets */
	const char *g = getenv("MSDOS_GRAPHICS");
	if(g && strcmp(g, "0") == 0) return 0;
	return have_display() ? 1 : 0;
#else
	return 0;
#endif
}

#ifndef HAVE_SDL2
void w32_window_set_mouse(w32_mouse_event_fn event, w32_mouse_cursor_fn cursor)
{
	(void)event;
	(void)cursor;
}
#endif

void w32_graphics_show(w32_frame_fn fn)
{
#ifdef HAVE_SDL2
	w32_window_graphics(fn);
#else
	(void)fn;
#endif
}

void w32con_window_failed(void) { window_state = 2; }
bool w32con_window_pending(void) { return window_state == 1; }

static bool open_terminal(void)
{
	if(window_mode || tty_fd >= 0) return true;
	static bool tried_window = false;
	if(!tried_window) {
		tried_window = true;
		if(open_window()) return true;
	}
	int fd = open("/dev/tty", O_RDWR | O_NOCTTY | O_CLOEXEC);
	if(fd < 0) return false;
	tty_fd = high_fd(fd);
	if(w32_pipe(wake_pipe, O_CLOEXEC | O_NONBLOCK) == 0) {
		wake_pipe[0] = high_fd(wake_pipe[0]);
		wake_pipe[1] = high_fd(wake_pipe[1]);
	}
	const char *ct = getenv("COLORTERM");
	truecolor = ct && (strstr(ct, "truecolor") || strstr(ct, "24bit"));
	const char *mc = getenv("MSDOS_COLORS");
	if(mc) truecolor = atoi(mc) > 16;
	query_term_size();
	/* the console starts as large as the terminal window, like conhost */
	int w = term_cols, h = term_rows;
	if(w > 256) w = 256;
	if(h > 128) h = 128;
	reset_buffer(w, h);
	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_sigwinch;
	sa.sa_flags = SA_RESTART;
	sigaction(SIGWINCH, &sa, NULL);
	return true;
}

static void enter_raw(void)
{
	if(tcgetattr(tty_fd, &saved_tio) == 0) {
		have_saved_tio = true;
		struct termios t = saved_tio;
		t.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
		t.c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
		t.c_cflag |= CS8;
		t.c_cc[VMIN] = 1;
		t.c_cc[VTIME] = 0;
		tcsetattr(tty_fd, TCSANOW, &t);
	}
}

static void locate_origin(void)
{
	/* where is the shell cursor? that is where our screen starts */
	std::string r;
	int row = -1, col = 0;
	tty_write("\x1b[6n");
	if(read_reply(r, 'R', 500)) {
		size_t e = r.find('[');
		if(e != std::string::npos) sscanf(r.c_str() + e + 1, "%d;%d", &row, &col);
	}
	if(row < 1) {
		/* no answer: take over the whole window */
		tty_write("\x1b[H\x1b[2J");
		row = 1;
		col = 1;
	}
	query_term_size();
	/* buffer row 0 is the top of the terminal window; the cursor
	   continues from the shell's position */
	origin_row = 0;
	cur_y = row - 1;
	cur_x = col - 1;
	if(cur_y >= height) cur_y = height - 1;
	if(cur_x >= width) cur_x = width - 1;
}

static void detect_kitty(void)
{
	const char *k = getenv("MSDOS_KITTY_KEYS");
	if(k && atoi(k) == 0) return;
	std::string r;
	/* ask for progressive-enhancement flags; DA1 afterwards so terminals
	   that do not know the query still answer something */
	tty_write("\x1b[?u\x1b[c");
	kitty_keys = false;
	for(int i = 0; i < 2; i++) {
		if(!read_reply(r, r.empty() ? 'u' : 'c', 300)) break;
		if(r.find("?") != std::string::npos && r.back() == 'u') kitty_keys = true;
		if(r.back() == 'c') break;
		std::string rest;
		if(!read_reply(rest, 'c', 300)) break;
		break;
	}
	if(kitty_keys) {
		/* 1 disambiguate + 2 event types + 8 all keys as escapes + 16 text */
		tty_write("\x1b[>27u");
	}
}

static void ensure_active(void)
{
	if(active) return;
	if(!open_terminal()) return;
	if(window_mode) {
		active = true;
		dirty = true;
		return;
	}
	enter_raw();
	locate_origin();
	detect_kitty();
	for(auto &d : shadow) d.known = 0;
	for(auto &t : touched) t = 0;
	scroll_pending = 0;
	active = true;
	update_mouse_reporting();	/* a program may have the mouse on already */
	static bool threads = false;
	if(!threads) {
		threads = true;
		start_input_thread();
		start_render_thread();
	}
	dirty = true;
}

extern "C" void w32_window_shutdown(void)
{
	w32_console_shutdown();
}

void w32_console_shutdown(void)
{
#ifdef HAVE_SDL2
	/* before taking con_lock: stopping joins the window thread, which takes
	   it for each text frame */
	if(window_mode) {
		w32_window_stop();
	} else {
		w32_window_graphics(NULL);	/* a window opened for a graphics mode */
	}
#endif
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!active) return;
	if(window_mode) {
		active = false;
		shut_down_once = true;
		return;
	}
	render_now();
	std::string s = "\x1b[0m";
	if(kitty_keys) s += "\x1b[<u";
	if(mouse_reporting) {
		s += "\x1b[?1006l\x1b[?1003l\x1b[?1000l";
		mouse_reporting = false;
	}
	/* leave the shell cursor just after the program's cursor */
	char b[32];
	int row = origin_row + cur_y + 1;
	if(row > term_rows) row = term_rows;
	snprintf(b, sizeof(b), "\x1b[%d;%dH", row, cur_x + 1);
	s += b;
	s += "\x1b[0 q\x1b[?25h";
	tty_write(s);
	if(have_saved_tio) tcsetattr(tty_fd, TCSANOW, &saved_tio);
	active = false;
	shut_down_once = true;
	/* get the input thread out of its wait on the terminal */
	if(wake_pipe[1] >= 0) {
		if(write(wake_pipe[1], "x", 1)) {}
	}
}

static void atexit_shutdown(void) { w32_console_shutdown(); }

static void fatal_signal(int sig)
{
	/* restore the terminal on crashes and kills, then die normally */
	if(have_saved_tio && tty_fd >= 0) {
		tcsetattr(tty_fd, TCSANOW, &saved_tio);
		const char *s = "\x1b[0m\x1b[<u\x1b[0 q\x1b[?25h\r\n";
		if(write(tty_fd, s, strlen(s))) {}
	}
	signal(sig, SIG_DFL);
	raise(sig);
}

/* ------------------------------------------------------------------------
	handles
------------------------------------------------------------------------ */

static void console_init_once(void)
{
	static bool done = false;
	if(done) return;
	done = true;
	con_in_obj = new w32_console_obj(W32_CONSOLE_IN);
	con_out_obj = new w32_console_obj(W32_CONSOLE_OUT);
	w32_register_object(con_in_obj);
	w32_register_object(con_out_obj);
	atexit(atexit_shutdown);
	int sigs[] = {SIGTERM, SIGHUP, SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL, SIGQUIT};
	for(int s : sigs) signal(s, fatal_signal);
}

HANDLE w32_console_open_in(void)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	console_init_once();
	if(!open_terminal()) { SetLastError(ERROR_FILE_NOT_FOUND); return INVALID_HANDLE_VALUE; }
	ensure_active();
	return (HANDLE)con_in_obj;
}

HANDLE w32_console_open_out(void)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	console_init_once();
	if(!open_terminal()) { SetLastError(ERROR_FILE_NOT_FOUND); return INVALID_HANDLE_VALUE; }
	ensure_active();
	return (HANDLE)con_out_obj;
}

bool w32_console_is_handle(HANDLE h)
{
	return h != NULL && (h == (HANDLE)con_in_obj || h == (HANDLE)con_out_obj);
}

bool w32_console_fd_is_terminal(int fd) { return isatty(fd); }

static bool is_out(HANDLE h)
{
	if(h == (HANDLE)con_out_obj && con_out_obj) { ensure_active(); return active; }
	SetLastError(ERROR_INVALID_HANDLE);
	return false;
}
static bool is_in(HANDLE h)
{
	if(h == (HANDLE)con_in_obj && con_in_obj) { ensure_active(); return active; }
	SetLastError(ERROR_INVALID_HANDLE);
	return false;
}

extern "C" HANDLE GetStdHandle(DWORD which)
{
	int fd = which == STD_INPUT_HANDLE ? 0 : which == STD_OUTPUT_HANDLE ? 1 : which == STD_ERROR_HANDLE ? 2 : -1;
	if(fd < 0) { SetLastError(ERROR_INVALID_PARAMETER); return INVALID_HANDLE_VALUE; }
	if(isatty(fd)) return fd == 0 ? w32_console_open_in() : w32_console_open_out();
	return w32_file_handle_for_fd(fd, false);
}
extern "C" BOOL SetStdHandle(DWORD which, HANDLE h) { (void)which; (void)h; return TRUE; }
extern "C" BOOL AllocConsole(void) { return w32_console_open_out() != INVALID_HANDLE_VALUE; }
extern "C" BOOL FreeConsole(void) { w32_console_shutdown(); return TRUE; }
extern "C" BOOL AttachConsole(DWORD pid) { (void)pid; return AllocConsole(); }

static uint32_t (*palette_src)(int) = NULL;

extern "C" void w32_console_set_palette_source(uint32_t (*fn)(int idx))
{
	palette_src = fn;
}

extern "C" void w32_console_set_blink_source(const unsigned char *p, unsigned char mask)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	blink_src = p;
	blink_mask = mask;
	dirty = true;
}

/* ------------------------------------------------------------------------
	rendering
------------------------------------------------------------------------ */

static const uint32_t vga_rgb[16] = {
	0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
	0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
};
/* the 16 text colours now: the program's palette (VGA palette registers and
   DAC), or the standard colours before the emulator sets a source */
static inline uint32_t text_rgb(int i)
{
	return palette_src ? palette_src(i & 15) : vga_rgb[i & 15];
}

static void text_palette(uint32_t pal[16])
{
	for(int i = 0; i < 16; i++) pal[i] = text_rgb(i);
}

/* a cell takes the palette of the moment it is written */
static inline void paint(cell &c)
{
	if(!truecolor) return;
	c.fg_rgb = text_rgb(c.attr);
	c.bg_rgb = text_rgb(c.attr >> 4);
	c.bg7_rgb = text_rgb((c.attr >> 4) & 7);
}

/* Windows attribute order is B=1 G=2 R=4; ANSI is R=1 G=2 B=4 */
static const int ansi_of[8] = {0, 4, 2, 6, 1, 5, 3, 7};

static bool blink_phase_on(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	/* VGA blinks at ~1.875 Hz: 16 frames on, 16 off at 60 Hz */
	return ((ts.tv_sec * 1000 + ts.tv_nsec / 1000000) / 267) % 2 == 0;
}

static drawn cell_appearance(const cell &c, bool phase_on, bool blink_enabled)
{
	drawn d;
	d.known = 1;
	uint32_t g = c.ch;
	if(c.flags & CELL_TRAIL) g = 0;
	else if(g < 0x20 || g == 0x7F) g = dos_control_glyph(g);
	else if(g == 0xFFFD || (g >= 0xD800 && g <= 0xDFFF)) g = '?';
	int fg = c.attr & 0x0F, bg = (c.attr >> 4) & 0x0F;
	uint32_t fg_rgb = c.fg_rgb, bg_rgb = c.bg_rgb;
	if(c.attr & COMMON_LVB_REVERSE_VIDEO) { std::swap(fg, bg); std::swap(fg_rgb, bg_rgb); }
	if(blink_enabled && (bg & 8)) {
		bg &= 7;
		if(!(c.attr & COMMON_LVB_REVERSE_VIDEO)) bg_rgb = c.bg7_rgb;
		if(!phase_on) { fg = bg; fg_rgb = bg_rgb; }	/* text vanishes in the off phase */
	}
	d.glyph = g;
	if(truecolor) {
		d.fg = 0x1000000u | fg_rgb;
		d.bg = 0x1000000u | bg_rgb;
	} else {
		d.fg = (uint32_t)fg;
		d.bg = (uint32_t)bg;
	}
	d.ul = (c.attr & COMMON_LVB_UNDERSCORE) ? 1 : 0;
	return d;
}

/* In 24-bit colour, cells keep the palette's colours from when they were
   written. A palette change alone repaints nothing on the terminal; cells
   written after it show the new colours. */
static void sgr_for(std::string &o, const drawn &d)
{
	char b[64];
	if(truecolor) {
		uint32_t f = d.fg & 0xFFFFFF, k = d.bg & 0xFFFFFF;
		snprintf(b, sizeof(b), "\x1b[0;38;2;%u;%u;%u;48;2;%u;%u;%u%sm", f >> 16, (f >> 8) & 255, f & 255, k >> 16, (k >> 8) & 255, k & 255, d.ul ? ";4" : "");
	} else {
		int f = ansi_of[d.fg & 7] + ((d.fg & 8) ? 90 : 30);
		int k = ansi_of[d.bg & 7] + ((d.bg & 8) ? 100 : 40);
		snprintf(b, sizeof(b), "\x1b[0;%d;%d%sm", f, k, d.ul ? ";4" : "");
	}
	o += b;
}

static void render_locked(bool force_cursor)
{
	if(!active || tty_fd < 0) return;
	if(resize_flag.exchange(false)) {
		query_term_size();
		for(auto &d : shadow) d.known = 0;	/* terminals reflow: repaint */
		dirty = true;
	}
	bool blink_enabled = blink_src && (*blink_src & blink_mask);
	bool phase = blink_phase_on();
	std::string o;
	o.reserve(8192);
	o += "\x1b[?2026h\x1b[?25l";
	int vis_rows = std::min(height, term_rows - origin_row);
	int vis_cols = std::min(width, term_cols);

	if(scroll_pending > 0) {
		/* move the real terminal contents up so lines enter scrollback */
		int n = std::min(scroll_pending, vis_rows);
		char b[48];
		if(origin_row + height < term_rows) {
			snprintf(b, sizeof(b), "\x1b[%d;%dr", origin_row + 1, origin_row + height);
			o += b;
		}
		o += "\x1b[0m";
		snprintf(b, sizeof(b), "\x1b[%d;1H", origin_row + vis_rows);
		o += b;
		for(int i = 0; i < n; i++) o += '\n';
		if(origin_row + height < term_rows) o += "\x1b[r";
		/* the shadow moves with it; the new bottom lines are default-blank */
		drawn blank;
		blank.known = 1; blank.glyph = ' '; blank.fg = 7; blank.bg = 0; blank.ul = 0;
		for(int y = 0; y < height; y++) {
			for(int x = 0; x < width; x++) {
				shadow[y * width + x] = (y + n < height) ? shadow[(y + n) * width + x] : blank;
			}
		}
		scroll_pending = 0;
	}

	int tx = -1, ty = -1;	/* where the terminal cursor is after our output */
	drawn cur_sgr;
	cur_sgr.known = 0;
	for(int y = 0; y < vis_rows; y++) {
		for(int x = 0; x < vis_cols; x++) {
			int i = y * width + x;
			if(!touched[i]) continue;
			const cell &c = buf[i];
			if(c.flags & CELL_TRAIL) continue;
			drawn d = cell_appearance(c, phase, blink_enabled);
			bool wide = (c.flags & CELL_LEAD) && x + 1 < vis_cols;
			if(d == shadow[i] && (!wide || shadow[i + 1].known)) continue;
			if(tx != x || ty != y) {
				char b[24];
				snprintf(b, sizeof(b), "\x1b[%d;%dH", origin_row + y + 1, x + 1);
				o += b;
			}
			if(!cur_sgr.known || cur_sgr.fg != d.fg || cur_sgr.bg != d.bg || cur_sgr.ul != d.ul) {
				sgr_for(o, d);
				cur_sgr = d;
			}
			char u[4];
			o.append(u, w32_utf8_put(u, d.glyph ? d.glyph : ' '));
			shadow[i] = d;
			tx = x + 1;
			ty = y;
			if(wide) {
				shadow[i + 1] = d;
				shadow[i + 1].glyph = 0;
				tx = x + 2;
			}
			if(tx >= term_cols) tx = -1;	/* pending wrap: reposition next time */
		}
	}
	bool cells_sent = (tx != -1 || ty != -1);
	/* cursor */
	static int last_cx = -1, last_cy = -1, last_shape = -1;
	static bool last_vis = false;
	bool vis = cursor_info.bVisible && cur_y < vis_rows && cur_x < vis_cols;
	int shape = cursor_info.dwSize > 50 ? 1 : 3;
	bool cursor_changed = vis != last_vis || cur_x != last_cx || cur_y != last_cy || (vis && shape != last_shape);
	if(!cells_sent && !cursor_changed && !force_cursor && o.size() == strlen("\x1b[?2026h\x1b[?25l")) {
		dirty = false;	/* nothing to send */
		return;
	}
	o += "\x1b[0m";
	if(cur_y < vis_rows && cur_x < vis_cols) {
		char b[40];
		snprintf(b, sizeof(b), "\x1b[%d;%dH", origin_row + cur_y + 1, cur_x + 1);
		o += b;
	}
	if(vis) {
		char b[24];
		snprintf(b, sizeof(b), "\x1b[%d q\x1b[?25h", shape);
		o += b;
	}
	o += "\x1b[?2026l";
	tty_write(o);
	last_cx = cur_x;
	last_cy = cur_y;
	last_vis = vis;
	last_shape = shape;
	dirty = false;
}

static void render_now(void)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	render_locked(true);
}

static void start_render_thread(void)
{
	std::thread([] {
		bool last_phase = blink_phase_on();
		for(;;) {
			std::unique_lock<std::recursive_mutex> g(con_lock);
			render_cv.wait_for(g, std::chrono::milliseconds(16));
			bool phase = blink_phase_on();
			bool blink_on = blink_src && (*blink_src & blink_mask);
			if(active && (dirty || resize_flag || (blink_on && phase != last_phase))) {
				render_locked(false);
			}
			last_phase = phase;
		}
	}).detach();
}

/* a cell was written: show it, in the palette of now */
static inline void mark(int i) { paint(buf[i]); touched[i] = 1; dirty = true; }
/* a cell was moved: show it, keeping the colours it was written in */
static inline void mark_moved(int i) { touched[i] = 1; dirty = true; }

/* ------------------------------------------------------------------------
	screen buffer API
------------------------------------------------------------------------ */

static void put_cell(int x, int y, uint32_t ch, uint8_t byte, WORD attr, uint8_t flags)
{
	if(x < 0 || y < 0 || x >= width || y >= height) return;
	int i = y * width + x;
	cell &c = buf[i];
	c.ch = ch;
	c.byte = byte;
	c.attr = attr;
	c.flags = flags;
	mark(i);
}

static void scroll_up_full(int n, WORD fill_attr)
{
	if(n <= 0) return;
	if(n > height) n = height;
	memmove(&buf[0], &buf[n * width], (size_t)(height - n) * width * sizeof(cell));
	memmove(&touched[0], &touched[n * width], (size_t)(height - n) * width);
	cell blank = {' ', fill_attr, ' ', 0};
	paint(blank);
	for(int i = (height - n) * width; i < height * width; i++) {
		buf[i] = blank;
		touched[i] = 1;
	}
	scroll_pending += n;
	dirty = true;
}

/* decode code page bytes into cells (DBCS pairs become lead/trail) */
struct decoded { uint32_t ch; uint8_t b; uint8_t flags; };
static std::vector<decoded> decode_bytes(UINT cp, const unsigned char *s, int n)
{
	std::vector<decoded> out;
	bool dbcs = w32_cp_is_dbcs(cp);
	for(int i = 0; i < n; i++) {
		if(dbcs && w32_cp_is_lead(cp, s[i]) && i + 1 < n) {
			uint32_t ch;
			w32_cp_to_unicode(cp, s + i, 2, &ch, 1, false);
			out.push_back({ch, s[i], CELL_LEAD});
			out.push_back({ch, s[i + 1], CELL_TRAIL});
			i++;
		} else {
			uint32_t ch;
			w32_cp_to_unicode(cp, s + i, 1, &ch, 1, false);
			out.push_back({ch, s[i], 0});
		}
	}
	return out;
}

static uint8_t byte_for(uint32_t ch)
{
	int b = w32_unicode_to_cp(w32_console_output_cp(), ch);
	return b < 0 ? '?' : (uint8_t)b;
}

/* teletype output with conhost's processed-output rules */
static void tty_out(const std::vector<decoded> &d)
{
	bool processed = out_mode & ENABLE_PROCESSED_OUTPUT;
	bool wrap = out_mode & ENABLE_WRAP_AT_EOL_OUTPUT;
	for(size_t i = 0; i < d.size(); i++) {
		uint32_t ch = d[i].ch;
		if(processed) {
			if(ch == '\r') { cur_x = 0; continue; }
			if(ch == '\n') {
				if(!(out_mode & DISABLE_NEWLINE_AUTO_RETURN)) cur_x = 0;
				if(++cur_y >= height) { scroll_up_full(1, cur_attr); cur_y = height - 1; }
				continue;
			}
			if(ch == '\b') { if(cur_x > 0) cur_x--; continue; }
			if(ch == '\t') {
				int nx = (cur_x / 8 + 1) * 8;
				while(cur_x < nx && cur_x < width) put_cell(cur_x++, cur_y, ' ', ' ', cur_attr, 0);
				if(cur_x >= width) {
					cur_x = 0;
					if(++cur_y >= height) { scroll_up_full(1, cur_attr); cur_y = height - 1; }
				}
				continue;
			}
			if(ch == 7) { tty_write("\a", 1); continue; }
		}
		/* a DBCS pair must not be split across lines */
		if((d[i].flags & CELL_LEAD) && cur_x == width - 1 && wrap) {
			put_cell(cur_x, cur_y, ' ', ' ', cur_attr, 0);
			cur_x = 0;
			if(++cur_y >= height) { scroll_up_full(1, cur_attr); cur_y = height - 1; }
		}
		put_cell(cur_x, cur_y, ch, d[i].b, cur_attr, d[i].flags);
		if(++cur_x >= width) {
			if(wrap) {
				cur_x = 0;
				if(++cur_y >= height) { scroll_up_full(1, cur_attr); cur_y = height - 1; }
			} else {
				cur_x = width - 1;
			}
		}
	}
}

extern "C" BOOL WriteConsoleA(HANDLE h, const void *b, DWORD len, LPDWORD written, LPVOID reserved)
{
	(void)reserved;
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_out(h)) {
		/* a redirected std handle: plain write */
		int fd = w32_fd_from_handle(h);
		if(fd < 0) return FALSE;
		return WriteFile(h, b, len, written, NULL);
	}
	tty_out(decode_bytes(w32_console_output_cp(), (const unsigned char *)b, (int)len));
	if(written) *written = len;
	render_cv.notify_all();
	return TRUE;
}

extern "C" BOOL WriteConsoleW(HANDLE h, const void *b, DWORD len, LPDWORD written, LPVOID reserved)
{
	(void)reserved;
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_out(h)) return FALSE;
	const wchar_t *w = (const wchar_t *)b;
	std::vector<decoded> d;
	for(DWORD i = 0; i < len; i++) {
		uint32_t c = (uint16_t)w[i];
		if(c >= 0xD800 && c <= 0xDBFF && i + 1 < len) {
			c = 0x10000 + ((c - 0xD800) << 10) + ((uint16_t)w[i + 1] - 0xDC00);
			i++;
		}
		d.push_back({c, byte_for(c), 0});
	}
	tty_out(d);
	if(written) *written = len;
	render_cv.notify_all();
	return TRUE;
}

static int lin(COORD c) { return c.Y * width + c.X; }
static bool in_buf(COORD c) { return c.X >= 0 && c.Y >= 0 && c.X < width && c.Y < height; }

extern "C" BOOL WriteConsoleOutputCharacterA(HANDLE h, LPCSTR chars, DWORD len, COORD co, LPDWORD written)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_out(h)) return FALSE;
	if(!in_buf(co)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
	std::vector<decoded> d = decode_bytes(w32_console_output_cp(), (const unsigned char *)chars, (int)len);
	int i = lin(co);
	DWORD n = 0;
	for(auto &e : d) {
		if(i >= width * height) break;
		buf[i].ch = e.ch;
		buf[i].byte = e.b;
		buf[i].flags = e.flags;
		mark(i++);
		n++;
	}
	if(written) *written = n;
	return TRUE;
}

extern "C" BOOL WriteConsoleOutputCharacterW(HANDLE h, LPCWSTR chars, DWORD len, COORD co, LPDWORD written)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_out(h)) return FALSE;
	if(!in_buf(co)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
	int i = lin(co);
	DWORD n = 0;
	for(DWORD k = 0; k < len && i < width * height; k++, n++) {
		uint32_t c = (uint16_t)chars[k];
		buf[i].ch = c;
		buf[i].byte = byte_for(c);
		buf[i].flags = 0;
		mark(i++);
	}
	if(written) *written = n;
	return TRUE;
}

extern "C" BOOL WriteConsoleOutputAttribute(HANDLE h, const WORD *attr, DWORD len, COORD co, LPDWORD written)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_out(h)) return FALSE;
	if(!in_buf(co)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
	int i = lin(co);
	DWORD n = 0;
	for(; n < len && i < width * height; n++, i++) {
		buf[i].attr = attr[n] & ~(COMMON_LVB_LEADING_BYTE | COMMON_LVB_TRAILING_BYTE);
		mark(i);
	}
	if(written) *written = n;
	return TRUE;
}

extern "C" BOOL FillConsoleOutputCharacterA(HANDLE h, CHAR c, DWORD len, COORD co, LPDWORD written)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_out(h)) return FALSE;
	if(!in_buf(co)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
	uint32_t ch;
	w32_cp_to_unicode(w32_console_output_cp(), (const unsigned char *)&c, 1, &ch, 1, false);
	int i = lin(co);
	DWORD n = 0;
	for(; n < len && i < width * height; n++, i++) {
		buf[i].ch = ch;
		buf[i].byte = (uint8_t)c;
		buf[i].flags = 0;
		mark(i);
	}
	if(written) *written = n;
	return TRUE;
}

extern "C" BOOL FillConsoleOutputAttribute(HANDLE h, WORD attr, DWORD len, COORD co, LPDWORD written)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_out(h)) return FALSE;
	if(!in_buf(co)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
	int i = lin(co);
	DWORD n = 0;
	for(; n < len && i < width * height; n++, i++) {
		buf[i].attr = attr;
		mark(i);
	}
	if(written) *written = n;
	return TRUE;
}

extern "C" BOOL ReadConsoleOutputCharacterA(HANDLE h, LPSTR chars, DWORD len, COORD co, LPDWORD nread)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_out(h)) return FALSE;
	if(!in_buf(co)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
	int i = lin(co);
	DWORD n = 0;
	for(; n < len && i < width * height; n++, i++) chars[n] = (char)buf[i].byte;
	if(nread) *nread = n;
	return TRUE;
}

extern "C" BOOL ReadConsoleOutputAttribute(HANDLE h, LPWORD attr, DWORD len, COORD co, LPDWORD nread)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_out(h)) return FALSE;
	if(!in_buf(co)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
	int i = lin(co);
	DWORD n = 0;
	for(; n < len && i < width * height; n++, i++) {
		WORD a = buf[i].attr;
		if(buf[i].flags & CELL_LEAD) a |= COMMON_LVB_LEADING_BYTE;
		if(buf[i].flags & CELL_TRAIL) a |= COMMON_LVB_TRAILING_BYTE;
		attr[n] = a;
	}
	if(nread) *nread = n;
	return TRUE;
}

/* clip a region to the buffer; false if nothing is left */
static bool clip_region(SMALL_RECT &r)
{
	if(r.Left < 0) r.Left = 0;
	if(r.Top < 0) r.Top = 0;
	if(r.Right >= width) r.Right = (SHORT)(width - 1);
	if(r.Bottom >= height) r.Bottom = (SHORT)(height - 1);
	return r.Left <= r.Right && r.Top <= r.Bottom;
}

static BOOL write_output(HANDLE h, const CHAR_INFO *src, COORD size, COORD coord, PSMALL_RECT region, bool wide)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_out(h)) return FALSE;
	SMALL_RECT r = *region;
	/* the source rectangle limits the region too */
	int maxw = size.X - coord.X, maxh = size.Y - coord.Y;
	if(r.Right - r.Left + 1 > maxw) r.Right = (SHORT)(r.Left + maxw - 1);
	if(r.Bottom - r.Top + 1 > maxh) r.Bottom = (SHORT)(r.Top + maxh - 1);
	SMALL_RECT want = r;
	if(!clip_region(r)) {
		region->Right = (SHORT)(region->Left - 1);
		region->Bottom = (SHORT)(region->Top - 1);
		return TRUE;
	}
	UINT cp = w32_console_output_cp();
	bool dbcs = !wide && w32_cp_is_dbcs(cp);
	for(int y = r.Top; y <= r.Bottom; y++) {
		const CHAR_INFO *row = src + (coord.Y + (y - want.Top)) * size.X + coord.X + (r.Left - want.Left);
		for(int x = r.Left; x <= r.Right; x++) {
			const CHAR_INFO &ci = row[x - r.Left];
			int i = y * width + x;
			uint32_t ch;
			uint8_t b, fl = 0;
			if(wide) {
				ch = (uint16_t)ci.Char.UnicodeChar;
				b = byte_for(ch);
			} else {
				b = (uint8_t)ci.Char.AsciiChar;
				if(dbcs && (ci.Attributes & COMMON_LVB_LEADING_BYTE) && x + 1 <= r.Right) {
					unsigned char pair[2] = {b, (unsigned char)row[x - r.Left + 1].Char.AsciiChar};
					w32_cp_to_unicode(cp, pair, 2, &ch, 1, false);
					fl = CELL_LEAD;
				} else if(dbcs && (ci.Attributes & COMMON_LVB_TRAILING_BYTE) && x > 0 && (buf[i - 1].flags & CELL_LEAD)) {
					ch = buf[i - 1].ch;
					fl = CELL_TRAIL;
				} else if(dbcs && w32_cp_is_lead(cp, b) && x + 1 <= r.Right) {
					unsigned char pair[2] = {b, (unsigned char)row[x - r.Left + 1].Char.AsciiChar};
					w32_cp_to_unicode(cp, pair, 2, &ch, 1, false);
					fl = CELL_LEAD;
					/* the next cell becomes the trail byte */
					buf[i].ch = ch; buf[i].byte = b; buf[i].attr = ci.Attributes & 0xFF; buf[i].flags = fl;
					mark(i);
					if(x + 1 <= r.Right) {
						x++;
						i++;
						buf[i].ch = ch; buf[i].byte = pair[1]; buf[i].attr = row[x - r.Left].Attributes & 0xFF; buf[i].flags = CELL_TRAIL;
						mark(i);
					}
					continue;
				} else {
					w32_cp_to_unicode(cp, &b, 1, &ch, 1, false);
				}
			}
			buf[i].ch = ch;
			buf[i].byte = b;
			buf[i].attr = ci.Attributes & ~(COMMON_LVB_LEADING_BYTE | COMMON_LVB_TRAILING_BYTE);
			buf[i].flags = fl;
			mark(i);
		}
	}
	*region = r;
	return TRUE;
}

extern "C" BOOL WriteConsoleOutputA(HANDLE h, const CHAR_INFO *b, COORD size, COORD coord, PSMALL_RECT region) { return write_output(h, b, size, coord, region, false); }
extern "C" BOOL WriteConsoleOutputW(HANDLE h, const CHAR_INFO *b, COORD size, COORD coord, PSMALL_RECT region) { return write_output(h, b, size, coord, region, true); }

extern "C" BOOL ReadConsoleOutputA(HANDLE h, PCHAR_INFO dst, COORD size, COORD coord, PSMALL_RECT region)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_out(h)) return FALSE;
	SMALL_RECT r = *region;
	int maxw = size.X - coord.X, maxh = size.Y - coord.Y;
	if(r.Right - r.Left + 1 > maxw) r.Right = (SHORT)(r.Left + maxw - 1);
	if(r.Bottom - r.Top + 1 > maxh) r.Bottom = (SHORT)(r.Top + maxh - 1);
	SMALL_RECT want = r;
	if(!clip_region(r)) {
		region->Right = (SHORT)(region->Left - 1);
		region->Bottom = (SHORT)(region->Top - 1);
		return TRUE;
	}
	for(int y = r.Top; y <= r.Bottom; y++) {
		CHAR_INFO *row = dst + (coord.Y + (y - want.Top)) * size.X + coord.X + (r.Left - want.Left);
		for(int x = r.Left; x <= r.Right; x++) {
			const cell &c = buf[y * width + x];
			CHAR_INFO &o = row[x - r.Left];
			o.Char.UnicodeChar = 0;
			o.Char.AsciiChar = (CHAR)c.byte;
			WORD a = c.attr;
			if(c.flags & CELL_LEAD) a |= COMMON_LVB_LEADING_BYTE;
			if(c.flags & CELL_TRAIL) a |= COMMON_LVB_TRAILING_BYTE;
			o.Attributes = a;
		}
	}
	*region = r;
	return TRUE;
}

extern "C" BOOL ScrollConsoleScreenBufferA(HANDLE h, const SMALL_RECT *scroll, const SMALL_RECT *clip, COORD dest, const CHAR_INFO *fill)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_out(h)) return FALSE;
	SMALL_RECT src = *scroll;
	if(!clip_region(src)) return TRUE;
	SMALL_RECT cl = clip ? *clip : SMALL_RECT{0, 0, (SHORT)(width - 1), (SHORT)(height - 1)};
	if(!clip_region(cl)) return TRUE;
	int dx = dest.X - src.Left, dy = dest.Y - src.Top;

	/* recognise "whole screen up by n" so it reaches the scrollback */
	if(clip == NULL && src.Left == 0 && src.Right == width - 1 && src.Bottom == height - 1 && dx == 0 && dy < 0 && src.Top == -dy && fill) {
		uint32_t ch;
		uint8_t b = (uint8_t)fill->Char.AsciiChar;
		w32_cp_to_unicode(w32_console_output_cp(), &b, 1, &ch, 1, false);
		scroll_up_full(-dy, fill->Attributes);
		/* scroll_up_full fills with spaces; honour a different fill char */
		if(ch != ' ') {
			for(int i = (height + dy) * width; i < height * width; i++) { buf[i].ch = ch; buf[i].byte = b; }
		}
		return TRUE;
	}

	std::vector<cell> copy = buf;
	cell f = {' ', 7, ' ', 0};
	if(fill) {
		f.byte = (uint8_t)fill->Char.AsciiChar;
		w32_cp_to_unicode(w32_console_output_cp(), &f.byte, 1, &f.ch, 1, false);
		f.attr = fill->Attributes;
	}
	/* 1. fill the source area (within the clip) */
	for(int y = src.Top; y <= src.Bottom; y++) {
		for(int x = src.Left; x <= src.Right; x++) {
			if(x < cl.Left || x > cl.Right || y < cl.Top || y > cl.Bottom) continue;
			buf[y * width + x] = f;
			mark(y * width + x);
		}
	}
	/* 2. copy the saved source to the destination (within buffer and clip) */
	for(int y = src.Top; y <= src.Bottom; y++) {
		for(int x = src.Left; x <= src.Right; x++) {
			int tx = x + dx, ty = y + dy;
			if(tx < 0 || ty < 0 || tx >= width || ty >= height) continue;
			if(tx < cl.Left || tx > cl.Right || ty < cl.Top || ty > cl.Bottom) continue;
			buf[ty * width + tx] = copy[y * width + x];
			mark_moved(ty * width + tx);
		}
	}
	return TRUE;
}

extern "C" BOOL GetConsoleScreenBufferInfo(HANDLE h, PCONSOLE_SCREEN_BUFFER_INFO info)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_out(h)) return FALSE;
	info->dwSize.X = (SHORT)width;
	info->dwSize.Y = (SHORT)height;
	info->dwCursorPosition.X = (SHORT)cur_x;
	info->dwCursorPosition.Y = (SHORT)cur_y;
	info->wAttributes = cur_attr;
	info->srWindow.Left = 0;
	info->srWindow.Top = 0;
	info->srWindow.Right = (SHORT)(width - 1);
	info->srWindow.Bottom = (SHORT)(height - 1);
	info->dwMaximumWindowSize.X = (SHORT)std::min(term_cols, 256);
	info->dwMaximumWindowSize.Y = (SHORT)std::min(term_rows, 128);
	return TRUE;
}

extern "C" BOOL SetConsoleScreenBufferSize(HANDLE h, COORD size)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_out(h)) return FALSE;
	if(size.X < 1 || size.Y < 1 || size.X > 256 || size.Y > 9999) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
	int nh = std::min((int)size.Y, 128);
	if(size.X != width || nh != height) {
		/* the area beyond the new size is no longer ours to draw */
		reset_buffer(size.X, nh);
	}
	return TRUE;
}

extern "C" BOOL SetConsoleWindowInfo(HANDLE h, BOOL absolute, const SMALL_RECT *rect)
{
	(void)absolute; (void)rect;
	std::lock_guard<std::recursive_mutex> g(con_lock);
	return is_out(h);	/* the window always shows the whole buffer */
}

extern "C" COORD GetLargestConsoleWindowSize(HANDLE h)
{
	(void)h;
	std::lock_guard<std::recursive_mutex> g(con_lock);
	query_term_size();
	COORD c = {(SHORT)std::min(term_cols, 256), (SHORT)std::min(term_rows, 128)};
	return c;
}

extern "C" BOOL SetConsoleCursorPosition(HANDLE h, COORD pos)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_out(h)) return FALSE;
	if(!in_buf(pos)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
	if(cur_x != pos.X || cur_y != pos.Y) {
		cur_x = pos.X;
		cur_y = pos.Y;
		dirty = true;
	}
	return TRUE;
}

extern "C" BOOL GetConsoleCursorInfo(HANDLE h, PCONSOLE_CURSOR_INFO info)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_out(h)) return FALSE;
	*info = cursor_info;
	return TRUE;
}

extern "C" BOOL SetConsoleCursorInfo(HANDLE h, const CONSOLE_CURSOR_INFO *info)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_out(h)) return FALSE;
	if(info->dwSize < 1 || info->dwSize > 100) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
	cursor_info = *info;
	dirty = true;
	return TRUE;
}

extern "C" BOOL SetConsoleTextAttribute(HANDLE h, WORD attr)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_out(h)) return FALSE;
	cur_attr = attr;
	return TRUE;
}

extern "C" BOOL GetCurrentConsoleFont(HANDLE h, BOOL max, PCONSOLE_FONT_INFO info)
{
	(void)h; (void)max;
	info->nFont = 0;
	info->dwFontSize.X = 8;
	info->dwFontSize.Y = 16;
	return TRUE;
}
extern "C" BOOL GetCurrentConsoleFontEx(HANDLE h, BOOL max, PCONSOLE_FONT_INFOEX info)
{
	(void)h; (void)max;
	info->nFont = 0;
	info->dwFontSize.X = 8;
	info->dwFontSize.Y = 16;
	info->FontFamily = 0x30;
	info->FontWeight = 400;
	const char *face = "Terminal";
	for(int i = 0; i < LF_FACESIZE; i++) info->FaceName[i] = (wchar_t)(i < 8 ? face[i] : 0);
	return TRUE;
}
extern "C" BOOL SetCurrentConsoleFontEx(HANDLE h, BOOL max, PCONSOLE_FONT_INFOEX info) { (void)h; (void)max; (void)info; return FALSE; }
extern "C" COORD GetConsoleFontSize(HANDLE h, DWORD font) { (void)h; (void)font; COORD c = {8, 16}; return c; }
extern "C" BOOL GetConsoleDisplayMode(LPDWORD mode) { *mode = 0; return TRUE; }
extern "C" BOOL SetConsoleDisplayMode(HANDLE h, DWORD flags, PCOORD size) { (void)h; (void)flags; (void)size; return FALSE; }

extern "C" DWORD GetConsoleTitleA(LPSTR b, DWORD size)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(size == 0) return 0;
	snprintf(b, size, "%s", title.c_str());
	return (DWORD)strlen(b);
}
extern "C" DWORD GetConsoleTitleW(LPWSTR b, DWORD size)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	w16str w = w32_utf8_to_w16(title);
	if(size == 0) return 0;
	size_t n = std::min((size_t)size - 1, w.size());
	memcpy(b, w.c_str(), n * sizeof(wchar_t));
	b[n] = 0;
	return (DWORD)n;
}
static void set_title_utf8(const std::string &t)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	title = t;
	if(tty_fd >= 0) tty_write("\x1b]2;" + t + "\x07");
}
extern "C" BOOL SetConsoleTitleA(LPCSTR t) { set_title_utf8(w32_mb_to_utf8(t, CP_ACP)); return TRUE; }
extern "C" BOOL SetConsoleTitleW(LPCWSTR t) { set_title_utf8(w32_w16_to_utf8(t)); return TRUE; }

static void update_mouse_reporting(void)
{
	bool quick_edit = (in_mode & ENABLE_EXTENDED_FLAGS) && (in_mode & ENABLE_QUICK_EDIT_MODE);
	bool want = active && !window_mode && tty_fd >= 0 && (in_mode & ENABLE_MOUSE_INPUT) && !quick_edit;
	if(want == mouse_reporting) return;
	/* any-event tracking (the DOS cursor follows the pointer), SGR coordinates */
	tty_write(want ? "\x1b[?1000h\x1b[?1003h\x1b[?1006h" : "\x1b[?1006l\x1b[?1003l\x1b[?1000l");
	mouse_reporting = want;
	mouse_buttons = 0;
}

extern "C" BOOL GetConsoleMode(HANDLE h, LPDWORD mode)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(h == (HANDLE)con_in_obj && con_in_obj) { *mode = in_mode; return TRUE; }
	if(h == (HANDLE)con_out_obj && con_out_obj) { *mode = out_mode; return TRUE; }
	SetLastError(ERROR_INVALID_HANDLE);
	return FALSE;
}
extern "C" BOOL SetConsoleMode(HANDLE h, DWORD mode)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(h == (HANDLE)con_in_obj && con_in_obj) {
		in_mode = mode;
		update_mouse_reporting();
		return TRUE;
	}
	if(h == (HANDLE)con_out_obj && con_out_obj) { out_mode = mode; return TRUE; }
	SetLastError(ERROR_INVALID_HANDLE);
	return FALSE;
}

extern "C" HANDLE CreateConsoleScreenBuffer(DWORD access, DWORD share, const SECURITY_ATTRIBUTES *sa, DWORD flags, LPVOID data)
{
	(void)access; (void)share; (void)sa; (void)flags; (void)data;
	SetLastError(ERROR_NOT_SUPPORTED);
	return INVALID_HANDLE_VALUE;
}
extern "C" BOOL SetConsoleActiveScreenBuffer(HANDLE h) { return h == (HANDLE)con_out_obj; }

extern "C" BOOL SetConsoleCtrlHandler(PHANDLER_ROUTINE fn, BOOL add)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(fn == NULL) {
		ctrl_c_ignored = add != 0;
		return TRUE;
	}
	if(add) {
		ctrl_handlers.push_back(fn);
	} else {
		for(auto it = ctrl_handlers.begin(); it != ctrl_handlers.end(); ++it) {
			if(*it == fn) { ctrl_handlers.erase(it); break; }
		}
	}
	return TRUE;
}

static void raise_ctrl_event(DWORD type)
{
	std::vector<PHANDLER_ROUTINE> hs;
	{
		std::lock_guard<std::recursive_mutex> g(con_lock);
		if(type == CTRL_C_EVENT && ctrl_c_ignored) return;
		hs = ctrl_handlers;
	}
	/* like Windows: newest handler first, on a separate thread */
	std::thread([hs, type] {
		for(auto it = hs.rbegin(); it != hs.rend(); ++it) {
			if((*it)(type)) return;
		}
		w32_console_shutdown();
		_exit(0xC000013A & 0xFF);
	}).detach();
}

/* ------------------------------------------------------------------------
	keyboard input
------------------------------------------------------------------------ */

struct keydef { WORD vk; WORD scan; };

/* US layout: ASCII -> (vk, set 1 scan code, shift needed) */
static bool ascii_key(uint32_t ch, WORD &vk, WORD &scan, bool &shift)
{
	static const char *row1 = "qwertyuiop", *row2 = "asdfghjkl", *row3 = "zxcvbnm";
	shift = false;
	if(ch >= 'A' && ch <= 'Z') { shift = true; ch += 32; }
	if(ch >= 'a' && ch <= 'z') {
		vk = (WORD)(ch - 32);
		const char *p;
		if((p = strchr(row1, (int)ch))) scan = (WORD)(0x10 + (p - row1));
		else if((p = strchr(row2, (int)ch))) scan = (WORD)(0x1E + (p - row2));
		else { p = strchr(row3, (int)ch); scan = (WORD)(0x2C + (p - row3)); }
		return true;
	}
	if(ch >= '1' && ch <= '9') { vk = (WORD)ch; scan = (WORD)(0x02 + ch - '1'); return true; }
	if(ch == '0') { vk = '0'; scan = 0x0B; return true; }
	static const struct { char c, base; WORD vk, scan; bool shift; } sym[] = {
		{'!', '1', '1', 0x02, true}, {'@', '2', '2', 0x03, true}, {'#', '3', '3', 0x04, true}, {'$', '4', '4', 0x05, true},
		{'%', '5', '5', 0x06, true}, {'^', '6', '6', 0x07, true}, {'&', '7', '7', 0x08, true}, {'*', '8', '8', 0x09, true},
		{'(', '9', '9', 0x0A, true}, {')', '0', '0', 0x0B, true},
		{'-', 0, VK_OEM_MINUS, 0x0C, false}, {'_', 0, VK_OEM_MINUS, 0x0C, true},
		{'=', 0, VK_OEM_PLUS, 0x0D, false}, {'+', 0, VK_OEM_PLUS, 0x0D, true},
		{'[', 0, VK_OEM_4, 0x1A, false}, {'{', 0, VK_OEM_4, 0x1A, true},
		{']', 0, VK_OEM_6, 0x1B, false}, {'}', 0, VK_OEM_6, 0x1B, true},
		{';', 0, VK_OEM_1, 0x27, false}, {':', 0, VK_OEM_1, 0x27, true},
		{'\'', 0, VK_OEM_7, 0x28, false}, {'"', 0, VK_OEM_7, 0x28, true},
		{'`', 0, VK_OEM_3, 0x29, false}, {'~', 0, VK_OEM_3, 0x29, true},
		{'\\', 0, VK_OEM_5, 0x2B, false}, {'|', 0, VK_OEM_5, 0x2B, true},
		{',', 0, VK_OEM_COMMA, 0x33, false}, {'<', 0, VK_OEM_COMMA, 0x33, true},
		{'.', 0, VK_OEM_PERIOD, 0x34, false}, {'>', 0, VK_OEM_PERIOD, 0x34, true},
		{'/', 0, VK_OEM_2, 0x35, false}, {'?', 0, VK_OEM_2, 0x35, true},
		{' ', 0, VK_SPACE, 0x39, false},
	};
	for(auto &s : sym) {
		if((uint32_t)(unsigned char)s.c == ch) { vk = s.vk; scan = s.scan; shift = s.shift; return true; }
	}
	return false;
}

static const struct { WORD vk; WORD scan; bool enhanced; } special_keys[] = {
	{VK_UP, 0x48, true}, {VK_DOWN, 0x50, true}, {VK_RIGHT, 0x4D, true}, {VK_LEFT, 0x4B, true},
	{VK_HOME, 0x47, true}, {VK_END, 0x4F, true}, {VK_INSERT, 0x52, true}, {VK_DELETE, 0x53, true},
	{VK_PRIOR, 0x49, true}, {VK_NEXT, 0x51, true},
	{VK_F1, 0x3B, false}, {VK_F2, 0x3C, false}, {VK_F3, 0x3D, false}, {VK_F4, 0x3E, false},
	{VK_F5, 0x3F, false}, {VK_F6, 0x40, false}, {VK_F7, 0x41, false}, {VK_F8, 0x42, false},
	{VK_F9, 0x43, false}, {VK_F10, 0x44, false}, {VK_F11, 0x57, false}, {VK_F12, 0x58, false},
	{VK_ESCAPE, 0x01, false}, {VK_RETURN, 0x1C, false}, {VK_TAB, 0x0F, false}, {VK_BACK, 0x0E, false},
	{VK_SHIFT, 0x2A, false}, {VK_CONTROL, 0x1D, false}, {VK_MENU, 0x38, false},
	{VK_CAPITAL, 0x3A, false}, {VK_NUMLOCK, 0x45, false}, {VK_SCROLL, 0x46, false},
	{VK_PAUSE, 0x45, false}, {VK_SNAPSHOT, 0x37, true}, {VK_APPS, 0x5D, true},
	{VK_LWIN, 0x5B, true}, {VK_RWIN, 0x5C, true},
	{VK_NUMPAD0, 0x52, false}, {VK_NUMPAD1, 0x4F, false}, {VK_NUMPAD2, 0x50, false}, {VK_NUMPAD3, 0x51, false},
	{VK_NUMPAD4, 0x4B, false}, {VK_NUMPAD5, 0x4C, false}, {VK_NUMPAD6, 0x4D, false}, {VK_NUMPAD7, 0x47, false},
	{VK_NUMPAD8, 0x48, false}, {VK_NUMPAD9, 0x49, false}, {VK_MULTIPLY, 0x37, false}, {VK_ADD, 0x4E, false},
	{VK_SUBTRACT, 0x4A, false}, {VK_DECIMAL, 0x53, false}, {VK_DIVIDE, 0x35, true},
};

static WORD scan_of(WORD vk, bool *enhanced)
{
	for(auto &k : special_keys) {
		if(k.vk == vk) { if(enhanced) *enhanced = k.enhanced; return k.scan; }
	}
	if(enhanced) *enhanced = false;
	/* letters, digits and OEM keys through the ASCII table */
	for(uint32_t c = 0x20; c < 0x7F; c++) {
		WORD v, s;
		bool sh;
		if(ascii_key(c, v, s, sh) && v == vk) return s;
	}
	return 0;
}

extern "C" UINT MapVirtualKeyA(UINT code, UINT type)
{
	if(type == MAPVK_VK_TO_VSC) return scan_of((WORD)code, NULL);
	if(type == MAPVK_VSC_TO_VK) {
		for(auto &k : special_keys) if(k.scan == code && !k.enhanced) return k.vk;
		for(uint32_t c = 0x20; c < 0x7F; c++) {
			WORD v, s;
			bool sh;
			if(ascii_key(c, v, s, sh) && s == code) return v;
		}
		return 0;
	}
	if(type == MAPVK_VK_TO_CHAR) {
		if(code >= 'A' && code <= 'Z') return code;
		if(code >= '0' && code <= '9') return code;
		return 0;
	}
	return 0;
}

static void push_key_now(bool down, WORD vk, WORD scan, uint32_t ch, DWORD ctrl, WORD repeat = 1)
{
	/* track modifiers for GetKeyState and the control state */
	DWORD bit = 0;
	if(vk == VK_SHIFT) bit = SHIFT_PRESSED;
	else if(vk == VK_CONTROL) bit = (ctrl & ENHANCED_KEY) ? RIGHT_CTRL_PRESSED : LEFT_CTRL_PRESSED;
	else if(vk == VK_MENU) bit = (ctrl & ENHANCED_KEY) ? RIGHT_ALT_PRESSED : LEFT_ALT_PRESSED;
	if(bit) mod_state = down ? (mod_state | bit) : (mod_state & ~bit);
	if(down && vk == VK_CAPITAL) mod_state ^= CAPSLOCK_ON;
	if(down && vk == VK_NUMLOCK) mod_state ^= NUMLOCK_ON;
	if(down && vk == VK_SCROLL) mod_state ^= SCROLLLOCK_ON;
	ctrl |= mod_state & (CAPSLOCK_ON | NUMLOCK_ON | SCROLLLOCK_ON);

	/* Ctrl+C is a signal when processed input is on */
	if(down && ch == 3 && (in_mode & ENABLE_PROCESSED_INPUT)) {
		raise_ctrl_event(CTRL_C_EVENT);
		return;
	}
	static FILE *keylog = NULL;
	static bool keylog_checked = false;
	if(!keylog_checked) {
		keylog_checked = true;
		if(const char *p = getenv("MSDOS_KEYLOG")) keylog = ::fopen(p, "a");
	}
	if(keylog) {
		fprintf(keylog, "%s vk=%02X scan=%02X ch=%04X ctrl=%04X\n", down ? "down" : "up  ", vk, scan, ch, ctrl);
		fflush(keylog);
	}
	INPUT_RECORD r;
	memset(&r, 0, sizeof(r));
	r.EventType = KEY_EVENT;
	r.Event.KeyEvent.bKeyDown = down;
	r.Event.KeyEvent.wRepeatCount = repeat;
	r.Event.KeyEvent.wVirtualKeyCode = vk;
	r.Event.KeyEvent.wVirtualScanCode = scan;
	r.Event.KeyEvent.uChar.UnicodeChar = (wchar_t)(ch > 0xFFFF ? '?' : ch);
	r.Event.KeyEvent.dwControlKeyState = ctrl;
	inq.push_back(r);
}

/* synthetic modifier releases wait a little so the program can see the
   modifier held while it handles the key (BIOS shift flags) */
struct deferred_key { uint64_t due; bool down; WORD vk, scan; uint32_t ch; DWORD ctrl; };
static std::deque<deferred_key> deferred;

static uint64_t mono_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void flush_deferred(bool all)
{
	uint64_t now = mono_ms();
	while(!deferred.empty() && (all || deferred.front().due <= now)) {
		deferred_key d = deferred.front();
		deferred.pop_front();
		push_key_now(d.down, d.vk, d.scan, d.ch, d.ctrl);
	}
}

static void push_key(bool down, WORD vk, WORD scan, uint32_t ch, DWORD ctrl, WORD repeat = 1)
{
	flush_deferred(true);	/* keep order: earlier releases go first */
	push_key_now(down, vk, scan, ch, ctrl, repeat);
}

static void push_key_later(bool down, WORD vk, WORD scan, uint32_t ch, DWORD ctrl, int ms)
{
	deferred.push_back({mono_ms() + ms, down, vk, scan, ch, ctrl});
}

/* one key press (down + up unless the terminal reports releases itself) */
static void press(WORD vk, WORD scan, uint32_t ch, DWORD ctrl, int event /* 0 both, 1 down, 2 repeat, 3 up */)
{
	/* A legacy terminal only reports modifiers as flags on the key itself.
	   Programs that track Shift/Ctrl/Alt from scan codes (ZZT's Shift+arrow,
	   anything with its own INT 9 handler) need the modifier's own press and
	   release, so wrap the key in them the way a real keyboard would. */
	static const struct { DWORD bit; WORD vk; WORD scan; DWORD enh; } mods[] = {
		{SHIFT_PRESSED, VK_SHIFT, 0x2A, 0},
		{LEFT_CTRL_PRESSED, VK_CONTROL, 0x1D, 0},
		{RIGHT_CTRL_PRESSED, VK_CONTROL, 0x1D, ENHANCED_KEY},
		{LEFT_ALT_PRESSED, VK_MENU, 0x38, 0},
		{RIGHT_ALT_PRESSED, VK_MENU, 0x38, ENHANCED_KEY},
	};
	bool wrap = event == 0 && vk != VK_SHIFT && vk != VK_CONTROL && vk != VK_MENU;
	DWORD held = 0;
	if(wrap) {
		DWORD state = ctrl & ~(CAPSLOCK_ON | NUMLOCK_ON | SCROLLLOCK_ON | ENHANCED_KEY);
		for(auto &m : mods) {
			if((state & m.bit) && !(mod_state & m.bit)) {
				held |= state & m.bit;
				push_key(true, m.vk, m.scan, 0, (held & ~m.bit) | m.bit | m.enh);
			}
		}
	}
	if(event == 0 || event == 1 || event == 2) push_key(true, vk, scan, ch, ctrl);
	if(event == 0 || event == 3) push_key(false, vk, scan, ch, ctrl);
	if(wrap) {
		for(int i = (int)(sizeof(mods) / sizeof(mods[0])) - 1; i >= 0; i--) {
			if(held & mods[i].bit) {
				held &= ~mods[i].bit;
				push_key_later(false, mods[i].vk, mods[i].scan, 0, held | mods[i].enh, 120);
			}
		}
	}
}

static DWORD mods_to_ctrl(int mods)
{
	/* xterm/kitty modifier parameter minus one: 1 shift, 2 alt, 4 ctrl */
	DWORD c = 0;
	if(mods & 1) c |= SHIFT_PRESSED;
	if(mods & 2) c |= LEFT_ALT_PRESSED;
	if(mods & 4) c |= LEFT_CTRL_PRESSED;
	if(mods & 64) c |= CAPSLOCK_ON;
	if(mods & 128) c |= NUMLOCK_ON;
	return c;
}

/* a printable or control character from the legacy byte stream */
static void key_from_char(uint32_t ch, DWORD extra)
{
	WORD vk = 0, scan = 0;
	bool shift = false;
	DWORD ctrl = extra;
	if(ch == '\r') { vk = VK_RETURN; scan = 0x1C; }
	else if(ch == '\n') { vk = VK_RETURN; scan = 0x1C; ctrl |= LEFT_CTRL_PRESSED; }
	else if(ch == '\t') { vk = VK_TAB; scan = 0x0F; }
	else if(ch == 0x7F || ch == 0x08) { vk = VK_BACK; scan = 0x0E; ch = 0x08; }
	else if(ch == 0x1B) { vk = VK_ESCAPE; scan = 0x01; }
	else if(ch == 0) { vk = '2'; scan = 0x03; ctrl |= LEFT_CTRL_PRESSED; }
	else if(ch < 0x1B) { ascii_key(ch + 0x60, vk, scan, shift); ctrl |= LEFT_CTRL_PRESSED; }
	else if(ch < 0x20) {
		static const char map[] = "\\]^_";
		ascii_key((uint32_t)(unsigned char)map[ch - 0x1C], vk, scan, shift);
		ctrl |= LEFT_CTRL_PRESSED;
	} else if(ch < 0x80) {
		ascii_key(ch, vk, scan, shift);
		if(shift) ctrl |= SHIFT_PRESSED;
	}
	/* Alt+letter: Windows reports the plain character with ALT set */
	press(vk, scan, ch, ctrl, 0);
}

static void key_special(WORD vk, DWORD ctrl, int event)
{
	bool enh;
	WORD scan = scan_of(vk, &enh);
	if(enh) ctrl |= ENHANCED_KEY;
	uint32_t ch = 0;
	if(vk == VK_RETURN) ch = '\r';
	else if(vk == VK_TAB) ch = '\t';
	else if(vk == VK_BACK) ch = 8;
	else if(vk == VK_ESCAPE) ch = 0x1B;
	press(vk, scan, ch, ctrl, event);
}

/* kitty functional key codes */
static WORD kitty_vk(uint32_t code, DWORD *ctrl)
{
	switch(code) {
	case 27: return VK_ESCAPE;
	case 13: return VK_RETURN;
	case 9: return VK_TAB;
	case 127: return VK_BACK;
	case 57358: return VK_CAPITAL;
	case 57359: return VK_SCROLL;
	case 57360: return VK_NUMLOCK;
	case 57361: return VK_SNAPSHOT;
	case 57362: return VK_PAUSE;
	case 57363: return VK_APPS;
	case 57399: return VK_NUMPAD0; case 57400: return VK_NUMPAD1; case 57401: return VK_NUMPAD2;
	case 57402: return VK_NUMPAD3; case 57403: return VK_NUMPAD4; case 57404: return VK_NUMPAD5;
	case 57405: return VK_NUMPAD6; case 57406: return VK_NUMPAD7; case 57407: return VK_NUMPAD8;
	case 57408: return VK_NUMPAD9; case 57409: return VK_DECIMAL; case 57410: return VK_DIVIDE;
	case 57411: return VK_MULTIPLY; case 57412: return VK_SUBTRACT; case 57413: return VK_ADD;
	case 57414: *ctrl |= ENHANCED_KEY; return VK_RETURN;
	case 57417: return VK_LEFT; case 57418: return VK_RIGHT; case 57419: return VK_UP;
	case 57420: return VK_DOWN; case 57421: return VK_PRIOR; case 57422: return VK_NEXT;
	case 57423: return VK_HOME; case 57424: return VK_END; case 57425: return VK_INSERT;
	case 57426: return VK_DELETE;
	case 57441: return VK_SHIFT; case 57447: return VK_SHIFT;
	case 57442: return VK_CONTROL; case 57448: *ctrl |= ENHANCED_KEY; return VK_CONTROL;
	case 57443: return VK_MENU; case 57449: *ctrl |= ENHANCED_KEY; return VK_MENU;
	case 57444: return VK_LWIN; case 57450: return VK_RWIN;
	default: return 0;
	}
}

/* parse one sequence at the start of `s`; returns bytes consumed,
   0 if incomplete */
static size_t parse_input(const std::string &s, bool flush)
{
	unsigned char c = (unsigned char)s[0];
	if(c != 0x1B) {
		/* UTF-8 text */
		int n = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
		if((int)s.size() < n) return flush ? s.size() : 0;
		uint32_t ch = c;
		if(n > 1) {
			ch = c & (0x3F >> (n - 1));
			for(int i = 1; i < n; i++) ch = (ch << 6) | (s[i] & 0x3F);
		}
		key_from_char(ch, 0);
		return n;
	}
	if(s.size() == 1) {
		if(!flush) return 0;
		key_from_char(0x1B, 0);
		return 1;
	}
	unsigned char c1 = (unsigned char)s[1];
	if(c1 == '[' || c1 == 'O') {
		/* CSI / SS3: params then a final byte 0x40-0x7E */
		size_t i = 2;
		while(i < s.size() && ((unsigned char)s[i] < 0x40 || (unsigned char)s[i] > 0x7E)) i++;
		if(i >= s.size()) return flush ? s.size() : 0;
		char fin = s[i];
		std::string params = s.substr(2, i - 2);
		/* split "a:b;c:d;e" */
		std::vector<std::vector<long>> p;
		std::vector<long> cur;
		std::string num;
		for(size_t k = 0; k <= params.size(); k++) {
			char ch = k < params.size() ? params[k] : ';';
			if(ch >= '0' && ch <= '9') num += ch;
			else if(ch == ':' || ch == ';') {
				cur.push_back(num.empty() ? -1 : atol(num.c_str()));
				num.clear();
				if(ch == ';') { p.push_back(cur); cur.clear(); }
			}
		}
		auto P = [&](size_t a, size_t b, long def) -> long { return (a < p.size() && b < p[a].size() && p[a][b] >= 0) ? p[a][b] : def; };
		int mods = (int)P(1, 0, 1) - 1;
		int event = (int)P(1, 1, 0);	/* kitty: 1 press, 2 repeat, 3 release */
		if(event < 0) event = 0;
		DWORD ctrl = mods > 0 ? mods_to_ctrl(mods) : 0;
		if(params.size() && params[0] == '?') {
			/* replies (e.g. to the kitty query) arriving late: ignore */
			return i + 1;
		}
		if(params.size() && params[0] == '<' && (fin == 'M' || fin == 'm')) {
			/* SGR mouse: CSI < button ; column ; row M (press/motion) or m (release) */
			long b = P(0, 0, 0), x = P(1, 0, 1) - 1, y = P(2, 0, 1) - 1 - origin_row;
			INPUT_RECORD r;
			memset(&r, 0, sizeof(r));
			r.EventType = MOUSE_EVENT;
			if(x < 0) x = 0;
			if(y < 0) y = 0;
			if(x >= width) x = width - 1;
			if(y >= height) y = height - 1;
			r.Event.MouseEvent.dwMousePosition.X = (SHORT)x;
			r.Event.MouseEvent.dwMousePosition.Y = (SHORT)y;
			DWORD mctrl = 0;
			if(b & 4) mctrl |= SHIFT_PRESSED;
			if(b & 8) mctrl |= LEFT_ALT_PRESSED;
			if(b & 16) mctrl |= LEFT_CTRL_PRESSED;
			r.Event.MouseEvent.dwControlKeyState = mctrl | (mod_state & (CAPSLOCK_ON | NUMLOCK_ON | SCROLLLOCK_ON));
			static const DWORD bits[3] = { FROM_LEFT_1ST_BUTTON_PRESSED, FROM_LEFT_2ND_BUTTON_PRESSED, RIGHTMOST_BUTTON_PRESSED };
			if(b & 64) {
				/* wheel: 64 up, 65 down */
				r.Event.MouseEvent.dwEventFlags = MOUSE_WHEELED;
				r.Event.MouseEvent.dwButtonState = mouse_buttons | ((DWORD)(WORD)((b & 1) ? -120 : 120) << 16);
			} else {
				if(b & 32) {
					r.Event.MouseEvent.dwEventFlags = MOUSE_MOVED;
				} else if((b & 3) != 3) {
					if(fin == 'M') mouse_buttons |= bits[b & 3];
					else mouse_buttons &= ~bits[b & 3];
				}
				r.Event.MouseEvent.dwButtonState = mouse_buttons;
			}
			if(mouse_reporting) inq.push_back(r);
			return i + 1;
		}
		switch(fin) {
		case 'A': key_special(VK_UP, ctrl, event); break;
		case 'B': key_special(VK_DOWN, ctrl, event); break;
		case 'C': key_special(VK_RIGHT, ctrl, event); break;
		case 'D': key_special(VK_LEFT, ctrl, event); break;
		case 'H': key_special(VK_HOME, ctrl, event); break;
		case 'F': key_special(VK_END, ctrl, event); break;
		case 'E': key_special(VK_NUMPAD5, ctrl, event); break;
		case 'P': key_special(VK_F1, ctrl, event); break;
		case 'Q': key_special(VK_F2, ctrl, event); break;
		case 'R': if(c1 == 'O' || !params.empty()) key_special(VK_F3, ctrl, event); break;
		case 'S': key_special(VK_F4, ctrl, event); break;
		case 'Z': key_special(VK_TAB, SHIFT_PRESSED, event); break;
		case '~': {
			static const struct { int n; WORD vk; } t[] = {
				{1, VK_HOME}, {2, VK_INSERT}, {3, VK_DELETE}, {4, VK_END}, {5, VK_PRIOR}, {6, VK_NEXT},
				{7, VK_HOME}, {8, VK_END}, {11, VK_F1}, {12, VK_F2}, {13, VK_F3}, {14, VK_F4}, {15, VK_F5},
				{17, VK_F6}, {18, VK_F7}, {19, VK_F8}, {20, VK_F9}, {21, VK_F10}, {23, VK_F11}, {24, VK_F12},
			};
			long n = P(0, 0, 0);
			for(auto &e : t) if(e.n == n) { key_special(e.vk, ctrl, event); break; }
			break;
		}
		case 'u': {
			/* kitty: CSI code[:shifted[:base]] ; mods[:event] ; text u */
			uint32_t code = (uint32_t)P(0, 0, 0);
			DWORD kc = ctrl;
			WORD vk = kitty_vk(code, &kc);
			uint32_t text = (uint32_t)P(2, 0, 0);
			if(vk) {
				if(vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN || vk == VK_CAPITAL || vk == VK_NUMLOCK || vk == VK_SCROLL) {
					bool enh;
					WORD scan = scan_of(vk, &enh);
					if(vk == VK_SHIFT && code == 57447) scan = 0x36;
					if(enh) kc |= ENHANCED_KEY;
					press(vk, scan, 0, kc, event);
				} else if(vk >= VK_NUMPAD0 && vk <= VK_DIVIDE && text) {
					bool enh;
					WORD scan = scan_of(vk, &enh);
					if(enh) kc |= ENHANCED_KEY;
					press(vk, scan, text, kc, event);
				} else {
					key_special(vk, kc, event);
				}
			} else {
				/* a text key: code is the unshifted character */
				WORD v = 0, scan = 0;
				bool shift;
				ascii_key(code < 0x80 ? code : 0, v, scan, shift);
				uint32_t ch = text ? text : code;
				if(kc & LEFT_CTRL_PRESSED) {
					if(code >= 'a' && code <= 'z') ch = code - 0x60;
					else if(code == '[') ch = 0x1B;
					else if(code == '\\') ch = 0x1C;
					else if(code == ']') ch = 0x1D;
					else if(code == '@' || code == ' ' || code == '2') ch = 0;
				} else if(!text && (kc & SHIFT_PRESSED) && code < 0x80) {
					/* no text (release): derive the shifted character */
					for(uint32_t t = 0x20; t < 0x7F; t++) {
						WORD tv, ts;
						bool tsh;
						if(ascii_key(t, tv, ts, tsh) && tv == v && tsh) { ch = t; break; }
					}
				}
				press(v, scan, ch, kc, event);
			}
			break;
		}
		default:
			break;	/* mouse, focus and other reports: ignored for now */
		}
		return i + 1;
	}
	/* ESC + key: Alt */
	std::string rest = s.substr(1);
	unsigned char k = (unsigned char)rest[0];
	int n = k < 0x80 ? 1 : k >= 0xF0 ? 4 : k >= 0xE0 ? 3 : k >= 0xC0 ? 2 : 1;
	if((int)rest.size() < n) return flush ? s.size() : 0;
	uint32_t ch = k;
	if(n > 1) {
		ch = k & (0x3F >> (n - 1));
		for(int i = 1; i < n; i++) ch = (ch << 6) | (rest[i] & 0x3F);
	}
	key_from_char(ch, LEFT_ALT_PRESSED);
	return 1 + n;
}

static void start_input_thread(void)
{
	std::thread([] {
		std::string pending;
		for(;;) {
			if(!active) {
				/* a host program owns the terminal: leave its input alone */
				pending.clear();
				struct pollfd w = {wake_pipe[0], POLLIN, 0};
				if(poll(&w, wake_pipe[0] >= 0 ? 1 : 0, 50) > 0) {
					char tmp[64];
					while(read(wake_pipe[0], tmp, sizeof(tmp)) > 0) {}
				}
				continue;
			}
			struct pollfd p[2] = {{tty_fd, POLLIN, 0}, {wake_pipe[0], POLLIN, 0}};
			int timeout = pending.empty() ? -1 : 30;	/* lone ESC after 30ms */
			{
				std::lock_guard<std::recursive_mutex> g(con_lock);
				if(!deferred.empty()) {
					int64_t left = (int64_t)deferred.front().due - (int64_t)mono_ms();
					if(left < 0) left = 0;
					if(timeout < 0 || left < timeout) timeout = (int)left;
				}
			}
			int r = poll(p, wake_pipe[0] >= 0 ? 2 : 1, timeout);
			if(r < 0 && errno == EINTR) continue;
			if(p[1].revents & POLLIN) {
				char tmp[64];
				while(read(wake_pipe[0], tmp, sizeof(tmp)) > 0) {}
				std::lock_guard<std::recursive_mutex> g(con_lock);
				dirty = true;
				render_cv.notify_all();
			}
			bool flush = (r == 0);
			if(r > 0 && (p[0].revents & POLLIN)) {
				/* the console may have been handed to a host program while
				   we waited, and taking it back reads replies itself (with
				   con_lock held): read only while it is ours */
				std::unique_lock<std::recursive_mutex> lk(con_lock);
				if(!active) continue;
				char tmp[256];
				ssize_t n = read(tty_fd, tmp, sizeof(tmp));
				lk.unlock();
				if(n > 0) pending.append(tmp, n);
				else if(n == 0) { usleep(10000); continue; }
			} else if(r > 0 && (p[0].revents & (POLLHUP | POLLERR))) {
				usleep(10000);
				continue;
			}
			if(!active) continue;	/* a host program owns the terminal */
			std::lock_guard<std::recursive_mutex> g(con_lock);
			size_t before = inq.size();
			flush_deferred(false);
			if(r == 0 && pending.empty()) {
				if(inq.size() != before) input_cv.notify_all();
				continue;
			}
			while(!pending.empty()) {
				size_t used = parse_input(pending, flush);
				if(used == 0) break;
				pending.erase(0, used);
			}
			if(inq.size() != before) input_cv.notify_all();
		}
	}).detach();
}

bool w32_console_wait_input(DWORD ms)
{
	std::unique_lock<std::recursive_mutex> g(con_lock);
	ensure_active();
	if(!inq.empty()) return true;
	if(ms == 0) return false;
	/* the program is about to block on input: make sure the screen is current */
	if(dirty || scroll_pending) render_locked(false);
	if(ms == INFINITE) input_cv.wait(g, [] { return !inq.empty(); });
	else input_cv.wait_for(g, std::chrono::milliseconds(ms), [] { return !inq.empty(); });
	return !inq.empty();
}

static void convert_char_a(INPUT_RECORD &r)
{
	if(r.EventType != KEY_EVENT) return;
	uint32_t ch = (uint16_t)r.Event.KeyEvent.uChar.UnicodeChar;
	int b = ch < 0x80 ? (int)ch : w32_unicode_to_cp(w32_console_input_cp(), ch);
	r.Event.KeyEvent.uChar.UnicodeChar = 0;
	r.Event.KeyEvent.uChar.AsciiChar = (CHAR)(b < 0 ? '?' : b);
}

static BOOL read_input(HANDLE h, PINPUT_RECORD out, DWORD len, LPDWORD nread, bool peek, bool ansi)
{
	std::unique_lock<std::recursive_mutex> g(con_lock);
	if(!is_in(h)) return FALSE;
	if(!peek) {
		if(inq.empty() && (dirty || scroll_pending)) render_locked(false);
		input_cv.wait(g, [] { return !inq.empty(); });
	}
	DWORD n = 0;
	for(auto it = inq.begin(); it != inq.end() && n < len; ++it, n++) {
		out[n] = *it;
		if(ansi) convert_char_a(out[n]);
	}
	if(!peek) inq.erase(inq.begin(), inq.begin() + n);
	if(nread) *nread = n;
	return TRUE;
}

extern "C" BOOL ReadConsoleInputA(HANDLE h, PINPUT_RECORD b, DWORD len, LPDWORD n) { return read_input(h, b, len, n, false, true); }
extern "C" BOOL ReadConsoleInputW(HANDLE h, PINPUT_RECORD b, DWORD len, LPDWORD n) { return read_input(h, b, len, n, false, false); }
extern "C" BOOL PeekConsoleInputA(HANDLE h, PINPUT_RECORD b, DWORD len, LPDWORD n) { return read_input(h, b, len, n, true, true); }
extern "C" BOOL PeekConsoleInputW(HANDLE h, PINPUT_RECORD b, DWORD len, LPDWORD n) { return read_input(h, b, len, n, true, false); }

extern "C" BOOL GetNumberOfConsoleInputEvents(HANDLE h, LPDWORD n)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_in(h)) return FALSE;
	*n = (DWORD)inq.size();
	return TRUE;
}

extern "C" BOOL FlushConsoleInputBuffer(HANDLE h)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_in(h)) return FALSE;
	inq.clear();
	return TRUE;
}

extern "C" BOOL WriteConsoleInputA(HANDLE h, const INPUT_RECORD *b, DWORD len, LPDWORD written)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	if(!is_in(h)) return FALSE;
	for(DWORD i = 0; i < len; i++) {
		INPUT_RECORD r = b[i];
		if(r.EventType == KEY_EVENT) {
			unsigned char a = (unsigned char)r.Event.KeyEvent.uChar.AsciiChar;
			uint32_t ch = a;
			if(a >= 0x80) w32_cp_to_unicode(w32_console_input_cp(), &a, 1, &ch, 1, false);
			r.Event.KeyEvent.uChar.UnicodeChar = (wchar_t)ch;
		}
		inq.push_back(r);
	}
	if(written) *written = len;
	input_cv.notify_all();
	return TRUE;
}

/* cooked line input (ENABLE_LINE_INPUT) or raw characters */
extern "C" BOOL ReadConsoleA(HANDLE h, LPVOID b, DWORD len, LPDWORD nread, LPVOID ctl)
{
	(void)ctl;
	static std::string pending;	/* rest of a line longer than the caller's buffer */
	char *out = (char *)b;
	if(!is_in(h)) return FALSE;
	if(pending.empty()) {
		bool line = in_mode & ENABLE_LINE_INPUT;
		bool echo = in_mode & ENABLE_ECHO_INPUT;
		std::string s;
		for(;;) {
			INPUT_RECORD r;
			DWORD n;
			if(!ReadConsoleInputA(h, &r, 1, &n)) return FALSE;
			if(r.EventType != KEY_EVENT || !r.Event.KeyEvent.bKeyDown) continue;
			char c = r.Event.KeyEvent.uChar.AsciiChar;
			if(c == 0) continue;
			if(!line) {
				s += c;
				break;
			}
			if(c == '\r') {
				s += "\r\n";
				if(echo) WriteConsoleA(con_out_obj, "\r\n", 2, &n, NULL);
				break;
			}
			if(c == 8) {
				if(!s.empty()) {
					s.pop_back();
					if(echo) WriteConsoleA(con_out_obj, "\b \b", 3, &n, NULL);
				}
				continue;
			}
			s += c;
			if(echo) WriteConsoleA(con_out_obj, &c, 1, &n, NULL);
		}
		pending = s;
	}
	DWORD n = (DWORD)std::min((size_t)len, pending.size());
	memcpy(out, pending.data(), n);
	pending.erase(0, n);
	if(nread) *nread = n;
	return TRUE;
}

/* CRT conio */
int w32_console_kbhit(void)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	ensure_active();
	for(auto &r : inq) {
		if(r.EventType == KEY_EVENT && r.Event.KeyEvent.bKeyDown) return 1;
	}
	return 0;
}

int w32_console_getch(void)
{
	static int pending_scan = -1;
	if(pending_scan >= 0) {
		int s = pending_scan;
		pending_scan = -1;
		return s;
	}
	for(;;) {
		INPUT_RECORD r;
		DWORD n;
		if(!ReadConsoleInputA(w32_console_open_in(), &r, 1, &n)) return -1;
		if(r.EventType != KEY_EVENT || !r.Event.KeyEvent.bKeyDown) continue;
		unsigned char c = (unsigned char)r.Event.KeyEvent.uChar.AsciiChar;
		if(c) return c;
		WORD vk = r.Event.KeyEvent.wVirtualKeyCode;
		if(vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_CAPITAL || vk == VK_NUMLOCK || vk == VK_SCROLL) continue;
		/* extended key: 0 or 0xE0 followed by the scan code */
		pending_scan = r.Event.KeyEvent.wVirtualScanCode;
		return (r.Event.KeyEvent.dwControlKeyState & ENHANCED_KEY) ? 0xE0 : 0;
	}
}

extern "C" int _kbhit(void) { return w32_console_kbhit(); }
extern "C" int _getch(void) { return w32_console_getch(); }
extern "C" int _getche(void)
{
	int c = w32_console_getch();
	if(c > 0 && c != 0xE0) {
		char ch = (char)c;
		DWORD n;
		WriteConsoleA(w32_console_open_out(), &ch, 1, &n, NULL);
	}
	return c;
}
extern "C" int _putch(int c)
{
	char ch = (char)c;
	DWORD n;
	WriteConsoleA(w32_console_open_out(), &ch, 1, &n, NULL);
	return c;
}

extern "C" SHORT GetKeyState(int vk)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	switch(vk) {
	case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: return (mod_state & SHIFT_PRESSED) ? (SHORT)0x8000 : 0;
	case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: return (mod_state & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED)) ? (SHORT)0x8000 : 0;
	case VK_MENU: case VK_LMENU: case VK_RMENU: return (mod_state & (LEFT_ALT_PRESSED | RIGHT_ALT_PRESSED)) ? (SHORT)0x8000 : 0;
	case VK_CAPITAL: return (mod_state & CAPSLOCK_ON) ? 1 : 0;
	case VK_NUMLOCK: return (mod_state & NUMLOCK_ON) ? 1 : 0;
	case VK_SCROLL: return (mod_state & SCROLLLOCK_ON) ? 1 : 0;
	default: return 0;
	}
}
extern "C" SHORT GetAsyncKeyState(int vk) { return GetKeyState(vk) & (SHORT)0x8000; }

extern "C" void keybd_event(BYTE vk, BYTE scan, DWORD flags, ULONG_PTR extra)
{
	(void)extra;
	std::lock_guard<std::recursive_mutex> g(con_lock);
	DWORD ctrl = (flags & KEYEVENTF_EXTENDEDKEY) ? ENHANCED_KEY : 0;
	push_key(!(flags & KEYEVENTF_KEYUP), vk, scan, 0, ctrl);
	input_cv.notify_all();
}

/* ------------------------------------------------------------------------
	window front end
------------------------------------------------------------------------ */

void w32con_snapshot(con_snapshot &s)
{
	std::lock_guard<std::recursive_mutex> g(con_lock);
	s.w = width;
	s.h = height;
	s.cells.resize((size_t)width * height);
	for(int i = 0; i < width * height; i++) s.cells[i] = (uint16_t)(buf[i].byte | ((buf[i].attr & 0xFF) << 8));
	s.cx = cur_x;
	s.cy = cur_y;
	s.cursor_visible = cursor_info.bVisible != 0;
	s.cursor_size = (int)cursor_info.dwSize;
	s.blink_enabled = blink_src && (*blink_src & blink_mask);
	text_palette(s.pal);
	s.title = title;
}

void w32con_key(bool down, WORD vk, WORD scan, uint32_t ch, DWORD ctrl, bool repeat)
{
	(void)repeat;
	std::lock_guard<std::recursive_mutex> g(con_lock);
	push_key(down, vk, scan, ch, ctrl);
	input_cv.notify_all();
}

void w32con_close_event(void)
{
	raise_ctrl_event(CTRL_CLOSE_EVENT);
}
