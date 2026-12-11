/*
	Internal definitions shared by the POSIX Win32 compatibility layer.
*/

#ifndef W32_INTERNAL_H
#define W32_INTERNAL_H

/* the implementation uses the C++ library freely: no min/max macros */
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "win32compat.h"

/* msdos.cpp's path-taking libc calls are redirected to the drive-letter
   aware versions; inside the compat layer we need the real ones */
#undef fopen
#undef remove
#undef rename
#undef system

// pipe2() is Linux/BSD only (not macOS, Cygwin or the MSYS runtime)
#include <fcntl.h>
#include <unistd.h>
static inline int w32_pipe(int fds[2], int flags)
{
	if(pipe(fds) != 0) return -1;
	for(int i = 0; i < 2; i++) {
		if(flags & O_CLOEXEC) fcntl(fds[i], F_SETFD, fcntl(fds[i], F_GETFD) | FD_CLOEXEC);
		if(flags & O_NONBLOCK) fcntl(fds[i], F_SETFL, fcntl(fds[i], F_GETFL) | O_NONBLOCK);
	}
	return 0;
}
#include <string>
#include <vector>
#include <mutex>
#include <condition_variable>

/* NEVER use std::wstring here: libstdc++ ships basic_string<wchar_t>
   precompiled for a 32-bit wchar_t, which -fshort-wchar silently breaks.
   char16_t strings have the same 16-bit layout and are header-only. */
typedef std::u16string w16str;
static inline const wchar_t *W(const w16str &s) { return (const wchar_t *)s.c_str(); }
static inline const wchar_t *W(const char16_t *s) { return (const wchar_t *)s; }

/* ------------------------------------------------------------------------
	handles

	Every HANDLE we hand out points at a w32_object. The first member is
	a magic tag so that stray pointers (or the pseudo handles Windows
	uses, like GetCurrentProcess()) can be recognised.
------------------------------------------------------------------------ */

enum w32_type {
	W32_FILE = 1,		/* a POSIX fd: regular file, device, pipe end */
	W32_FIND,		/* FindFirstFile enumeration */
	W32_THREAD,
	W32_EVENT,
	W32_PROCESS,
	W32_CONSOLE_IN,
	W32_CONSOLE_OUT,
	W32_MAPPING,
	W32_DUMMY,		/* snapshot, devinfo, ...: valid but inert */
};

#define W32_MAGIC 0x57333221u

struct w32_object {
	uint32_t magic;
	w32_type type;
	w32_object(w32_type t) : magic(W32_MAGIC), type(t) {}
	virtual ~w32_object() { magic = 0; }
};

struct w32_file : w32_object {
	int fd;
	bool owns_fd;
	bool delete_on_close;
	bool append;		/* FILE_APPEND_DATA without write */
	std::string host_path;	/* for delete-on-close and diagnostics */
	w32_file() : w32_object(W32_FILE), fd(-1), owns_fd(true), delete_on_close(false), append(false) {}
	~w32_file();
};

struct w32_event : w32_object {
	std::mutex m;
	std::condition_variable cv;
	bool manual, signaled;
	w32_event(bool man, bool init) : w32_object(W32_EVENT), manual(man), signaled(init) {}
};

struct w32_thread : w32_object {
	pthread_t tid;
	std::mutex m;
	std::condition_variable cv;
	bool finished;
	DWORD exit_code;
	int refs;		/* handle + running thread */
	w32_thread() : w32_object(W32_THREAD), finished(false), exit_code(STILL_ACTIVE), refs(2) {}
};

struct w32_process : w32_object {
	pid_t pid;
	bool finished;
	DWORD exit_code;
	w32_process() : w32_object(W32_PROCESS), pid(-1), finished(false), exit_code(STILL_ACTIVE) {}
};

struct w32_dummy : w32_object {
	w32_dummy() : w32_object(W32_DUMMY) {}
};

HANDLE w32_register_object(w32_object *o);	/* files also enter the fd table */
w32_object *w32_get(HANDLE h);
template <class T> T *w32_get_as(HANDLE h, w32_type t)
{
	w32_object *o = w32_get(h);
	return (o && o->type == t) ? static_cast<T *>(o) : NULL;
}
HANDLE w32_file_handle_for_fd(int fd, bool owns);	/* wrap an existing fd */
int w32_fd_from_handle(HANDLE h);			/* -1 if not fd-backed */
void w32_fd_table_forget(int fd);			/* fd closed behind our back */

typedef struct { USHORT Length; USHORT MaximumLength; PWSTR Buffer; } UNICODE_STRING_W32, *PUNICODE_STRING_W32;

/* ------------------------------------------------------------------------
	errors
------------------------------------------------------------------------ */

void w32_set_errno_error(int e);		/* SetLastError(map(e)) */
DWORD w32_map_errno(int e);

/* ------------------------------------------------------------------------
	paths (w32_file.cpp)

	"Win32 paths" here are the drive-letter paths msdos.cpp passes to the
	API: C:\home\user\Long Name.txt, possibly with 8.3 components such as
	C:\HOME\USER\LONGNA~1.TXT, possibly relative to the current drive and
	directory. Names are in the file-API code page (OEM by default).
------------------------------------------------------------------------ */

/* resolve to a host path; returns false (and sets last error) if a
   directory component does not exist. The final component need not
   exist (for create): it is matched case-insensitively/short-name when
   present, else used verbatim. */
bool w32_path_to_host(const char *win32_path, std::string &host, bool must_exist_parent = true);
bool w32_wpath_to_host(const wchar_t *win32_path, std::string &host, bool must_exist_parent = true);

/* host path -> Win32 long path (C:\dir\Name.ext), or "" if no drive maps it */
std::string w32_host_to_path(const std::string &host);

/* the 8.3 alias of a host directory entry, "" if the long name is already a
   legal 8.3 name. `dir` is the host directory containing it. */
std::string w32_short_name(const std::string &dir, const std::string &name);

/* code page used by the A file APIs (SetFileApisToOEM/ANSI) */
UINT w32_file_api_cp(void);

/* multibyte <-> UTF-8 for names, in a given Windows code page */
std::string w32_mb_to_utf8(const char *s, UINT cp);
std::string w32_utf8_to_mb(const std::string &s, UINT cp, bool *lossy = NULL);
std::string w32_w16_to_utf8(const wchar_t *s, int len = -1);
w16str w32_utf8_to_w16(const std::string &s);

/* FILETIME helpers */
void w32_timespec_to_filetime(const struct timespec *ts, FILETIME *ft);
void w32_filetime_to_timespec(const FILETIME *ft, struct timespec *ts);
DWORD w32_attributes_from_stat(const std::string &name, const struct stat *st);

/* ------------------------------------------------------------------------
	console (w32_console.cpp)
------------------------------------------------------------------------ */

HANDLE w32_console_open_in(void);
HANDLE w32_console_open_out(void);
bool w32_console_is_handle(HANDLE h);
bool w32_console_fd_is_terminal(int fd);
void w32_console_shutdown(void);
int w32_console_kbhit(void);
int w32_console_getch(void);
bool w32_console_wait_input(DWORD ms);

/* code pages (w32_core.cpp) */
UINT w32_console_output_cp(void);
UINT w32_console_input_cp(void);
int w32_cp_to_unicode(UINT cp, const unsigned char *src, int len, uint32_t *out, int outlen, bool glyphs);
int w32_unicode_to_cp(UINT cp, uint32_t ch);	/* byte, or -1 */
bool w32_cp_is_dbcs(UINT cp);
bool w32_cp_is_lead(UINT cp, unsigned char c);

/* utf-8 encode one code point; returns bytes written */
int w32_utf8_put(char *dst, uint32_t cp);

#endif
