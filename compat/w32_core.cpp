/*
	Win32 compatibility layer: kernel32-style core services on POSIX.

	handles, last-error, synchronisation, threads, time, environment,
	modules, memory, version, code pages and process creation.
*/

#include "w32_internal.h"
#include "cp437.h"

#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/time.h>
#include <sys/utsname.h>
#include <sched.h>
#include <iconv.h>
#include <spawn.h>
#include <poll.h>
#include <unordered_set>
#include <unordered_map>
#include <map>
#include <atomic>

extern char **environ;

/* ------------------------------------------------------------------------
	handle registry
------------------------------------------------------------------------ */

static std::mutex reg_lock;
static std::unordered_set<w32_object *> &registry()
{
	static std::unordered_set<w32_object *> r;
	return r;
}
static std::unordered_map<int, w32_file *> &fd_table()
{
	static std::unordered_map<int, w32_file *> t;
	return t;
}

static HANDLE w32_register(w32_object *o)
{
	std::lock_guard<std::mutex> g(reg_lock);
	registry().insert(o);
	return (HANDLE)o;
}

HANDLE w32_register_object(w32_object *o)
{
	std::lock_guard<std::mutex> g(reg_lock);
	registry().insert(o);
	if(o->type == W32_FILE) {
		w32_file *f = static_cast<w32_file *>(o);
		fd_table()[f->fd] = f;
	}
	return (HANDLE)o;
}

w32_object *w32_get(HANDLE h)
{
	if(h == NULL || h == INVALID_HANDLE_VALUE) return NULL;
	std::lock_guard<std::mutex> g(reg_lock);
	w32_object *o = (w32_object *)h;
	if(registry().count(o) == 0 || o->magic != W32_MAGIC) return NULL;
	return o;
}

static bool w32_unregister(w32_object *o)
{
	std::lock_guard<std::mutex> g(reg_lock);
	if(registry().erase(o) == 0) return false;
	if(o->type == W32_FILE) {
		w32_file *f = static_cast<w32_file *>(o);
		auto it = fd_table().find(f->fd);
		if(it != fd_table().end() && it->second == f) fd_table().erase(it);
	}
	return true;
}

w32_file::~w32_file()
{
	if(owns_fd && fd >= 0) {
		::close(fd);
	}
	if(delete_on_close && !host_path.empty()) {
		::unlink(host_path.c_str());
	}
}

HANDLE w32_file_handle_for_fd(int fd, bool owns)
{
	if(fd < 0) return INVALID_HANDLE_VALUE;
	{
		std::lock_guard<std::mutex> g(reg_lock);
		auto it = fd_table().find(fd);
		if(it != fd_table().end()) return (HANDLE)it->second;
	}
	w32_file *f = new w32_file();
	f->fd = fd;
	f->owns_fd = owns;
	HANDLE h = w32_register(f);
	std::lock_guard<std::mutex> g(reg_lock);
	fd_table()[fd] = f;
	return h;
}

int w32_fd_from_handle(HANDLE h)
{
	w32_file *f = w32_get_as<w32_file>(h, W32_FILE);
	return f ? f->fd : -1;
}

void w32_fd_table_forget(int fd)
{
	w32_file *f = NULL;
	{
		std::lock_guard<std::mutex> g(reg_lock);
		auto it = fd_table().find(fd);
		if(it == fd_table().end()) return;
		f = it->second;
		fd_table().erase(it);
		registry().erase(f);
	}
	f->owns_fd = false;	/* caller closed it */
	delete f;
}

extern "C" int _open_osfhandle(intptr_t h, int flags)
{
	(void)flags;
	w32_file *f = w32_get_as<w32_file>((HANDLE)h, W32_FILE);
	if(f == NULL) {
		errno = EBADF;
		_doserrno = ERROR_INVALID_HANDLE;
		return -1;
	}
	std::lock_guard<std::mutex> g(reg_lock);
	fd_table()[f->fd] = f;
	return f->fd;
}

extern "C" intptr_t _get_osfhandle(int fd)
{
	if(fd < 0 || fcntl(fd, F_GETFD) == -1) {
		errno = EBADF;
		return (intptr_t)INVALID_HANDLE_VALUE;
	}
	/* fds we did not create (stdio, dup()ed) get a non-owning wrapper */
	return (intptr_t)w32_file_handle_for_fd(fd, false);
}

extern "C" BOOL CloseHandle(HANDLE h)
{
	w32_object *o = w32_get(h);
	if(o == NULL) {
		if(h == GetCurrentProcess() || h == GetCurrentThread()) return TRUE;
		SetLastError(ERROR_INVALID_HANDLE);
		return FALSE;
	}
	switch(o->type) {
	case W32_CONSOLE_IN:
	case W32_CONSOLE_OUT:
		/* the console objects are process-wide singletons */
		return TRUE;
	case W32_THREAD: {
		w32_thread *t = static_cast<w32_thread *>(o);
		bool last;
		{
			std::lock_guard<std::mutex> g(t->m);
			last = (--t->refs == 0);
		}
		if(last) {
			w32_unregister(o);
			delete t;
		}
		return TRUE;
	}
	default:
		break;
	}
	if(!w32_unregister(o)) {
		SetLastError(ERROR_INVALID_HANDLE);
		return FALSE;
	}
	delete o;
	return TRUE;
}

/* ------------------------------------------------------------------------
	last error
------------------------------------------------------------------------ */

static __thread DWORD last_error = 0;
__thread unsigned long _doserrno = 0;

extern "C" DWORD GetLastError(void) { return last_error; }
extern "C" void SetLastError(DWORD e) { last_error = e; }

DWORD w32_map_errno(int e)
{
	switch(e) {
	case 0: return ERROR_SUCCESS;
	case ENOENT: return ERROR_FILE_NOT_FOUND;
	case ENOTDIR: return ERROR_PATH_NOT_FOUND;
	case EMFILE: case ENFILE: return ERROR_TOO_MANY_OPEN_FILES;
	case EACCES: case EPERM: case EROFS: return ERROR_ACCESS_DENIED;
	case EBADF: return ERROR_INVALID_HANDLE;
	case ENOMEM: return ERROR_NOT_ENOUGH_MEMORY;
	case EEXIST: return ERROR_FILE_EXISTS;
	case EISDIR: return ERROR_ACCESS_DENIED;
	case ENOTEMPTY: return ERROR_DIR_NOT_EMPTY;
	case EXDEV: return ERROR_NOT_SAME_DEVICE;
	case ENOSPC: case EDQUOT: return ERROR_DISK_FULL;
	case EINVAL: return ERROR_INVALID_PARAMETER;
	case ENAMETOOLONG: return ERROR_FILENAME_EXCED_RANGE;
	case EAGAIN: return ERROR_LOCK_VIOLATION;
	case EBUSY: case ETXTBSY: return ERROR_SHARING_VIOLATION;
	case EPIPE: return ERROR_BROKEN_PIPE;
	case ESPIPE: return ERROR_SEEK_ON_DEVICE;
	case EIO: return ERROR_GEN_FAILURE;
	case ENXIO: case ENODEV: return ERROR_DEVICE_NOT_CONNECTED;
	case ELOOP: return ERROR_PATH_NOT_FOUND;
	default: return ERROR_GEN_FAILURE;
	}
}

DWORD win32_error_from_errno(int e) { return w32_map_errno(e); }

void w32_set_errno_error(int e)
{
	SetLastError(w32_map_errno(e));
}

/* ------------------------------------------------------------------------
	critical sections (recursive, like Win32), threads, events, waits
------------------------------------------------------------------------ */

extern "C" void InitializeCriticalSection(LPCRITICAL_SECTION cs)
{
	pthread_mutexattr_t a;
	pthread_mutexattr_init(&a);
	pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(&cs->mutex, &a);
	pthread_mutexattr_destroy(&a);
	cs->initialized = 1;
}
extern "C" BOOL InitializeCriticalSectionAndSpinCount(LPCRITICAL_SECTION cs, DWORD spin)
{
	(void)spin;
	InitializeCriticalSection(cs);
	return TRUE;
}
extern "C" void DeleteCriticalSection(LPCRITICAL_SECTION cs)
{
	if(cs->initialized) {
		pthread_mutex_destroy(&cs->mutex);
		cs->initialized = 0;
	}
}
extern "C" void EnterCriticalSection(LPCRITICAL_SECTION cs) { pthread_mutex_lock(&cs->mutex); }
extern "C" void LeaveCriticalSection(LPCRITICAL_SECTION cs) { pthread_mutex_unlock(&cs->mutex); }
extern "C" BOOL TryEnterCriticalSection(LPCRITICAL_SECTION cs) { return pthread_mutex_trylock(&cs->mutex) == 0; }

struct thread_start {
	w32_thread *t;
	LPTHREAD_START_ROUTINE fn;
	LPVOID arg;
};

static void *thread_trampoline(void *p)
{
	thread_start s = *(thread_start *)p;
	delete (thread_start *)p;
	DWORD code = s.fn(s.arg);
	bool last;
	{
		std::lock_guard<std::mutex> g(s.t->m);
		s.t->finished = true;
		s.t->exit_code = code;
		last = (--s.t->refs == 0);
	}
	s.t->cv.notify_all();
	if(last) {
		w32_unregister(s.t);
		delete s.t;
	}
	return NULL;
}

extern "C" HANDLE CreateThread(LPSECURITY_ATTRIBUTES sa, SIZE_T stack, LPTHREAD_START_ROUTINE fn, LPVOID arg, DWORD flags, LPDWORD tid)
{
	(void)sa; (void)flags;
	w32_thread *t = new w32_thread();
	w32_register(t);
	thread_start *s = new thread_start{t, fn, arg};
	pthread_attr_t a;
	pthread_attr_init(&a);
	/* Windows rounds tiny stack requests up to 64KB+; glibc needs room too */
	size_t sz = stack < 256 * 1024 ? 256 * 1024 : stack;
	pthread_attr_setstacksize(&a, sz);
	pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
	int r = pthread_create(&t->tid, &a, thread_trampoline, s);
	pthread_attr_destroy(&a);
	if(r != 0) {
		delete s;
		w32_unregister(t);
		delete t;
		w32_set_errno_error(r);
		return NULL;
	}
	if(tid) *tid = (DWORD)(uintptr_t)t;
	return (HANDLE)t;
}

extern "C" BOOL TerminateThread(HANDLE h, DWORD code) { (void)h; (void)code; SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
extern "C" BOOL GetExitCodeThread(HANDLE h, LPDWORD code)
{
	w32_thread *t = w32_get_as<w32_thread>(h, W32_THREAD);
	if(!t) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
	std::lock_guard<std::mutex> g(t->m);
	*code = t->exit_code;
	return TRUE;
}

extern "C" HANDLE CreateEventA(LPSECURITY_ATTRIBUTES sa, BOOL manual, BOOL initial, LPCSTR name)
{
	(void)sa; (void)name;
	return w32_register(new w32_event(manual != 0, initial != 0));
}
extern "C" BOOL SetEvent(HANDLE h)
{
	w32_event *e = w32_get_as<w32_event>(h, W32_EVENT);
	if(!e) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
	{
		std::lock_guard<std::mutex> g(e->m);
		e->signaled = true;
	}
	e->cv.notify_all();
	return TRUE;
}
extern "C" BOOL ResetEvent(HANDLE h)
{
	w32_event *e = w32_get_as<w32_event>(h, W32_EVENT);
	if(!e) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
	std::lock_guard<std::mutex> g(e->m);
	e->signaled = false;
	return TRUE;
}

static bool process_poll(w32_process *p)
{
	if(p->finished) return true;
	int status;
	pid_t r = waitpid(p->pid, &status, WNOHANG);
	if(r == p->pid) {
		p->finished = true;
		if(WIFEXITED(status)) p->exit_code = WEXITSTATUS(status);
		else if(WIFSIGNALED(status)) p->exit_code = 0xC0000000u | WTERMSIG(status);
		else p->exit_code = 1;
	} else if(r < 0) {
		p->finished = true;
		p->exit_code = 1;
	}
	return p->finished;
}

/* non-blocking readiness test used by the multi-object wait */
static int object_ready(HANDLE h)
{
	w32_object *o = w32_get(h);
	if(o == NULL) return -1;
	switch(o->type) {
	case W32_EVENT: {
		w32_event *e = static_cast<w32_event *>(o);
		std::lock_guard<std::mutex> g(e->m);
		if(e->signaled) {
			if(!e->manual) e->signaled = false;
			return 1;
		}
		return 0;
	}
	case W32_THREAD: {
		w32_thread *t = static_cast<w32_thread *>(o);
		std::lock_guard<std::mutex> g(t->m);
		return t->finished ? 1 : 0;
	}
	case W32_PROCESS:
		return process_poll(static_cast<w32_process *>(o)) ? 1 : 0;
	case W32_CONSOLE_IN:
		return w32_console_wait_input(0) ? 1 : 0;
	case W32_FILE: {
		/* pipes: signaled when readable (used to multiplex child output) */
		w32_file *f = static_cast<w32_file *>(o);
		struct pollfd pfd = {f->fd, POLLIN, 0};
		return (::poll(&pfd, 1, 0) > 0) ? 1 : 0;
	}
	default:
		return 1;
	}
}

static uint64_t now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

extern "C" DWORD WaitForSingleObject(HANDLE h, DWORD ms)
{
	w32_object *o = w32_get(h);
	if(o == NULL) {
		SetLastError(ERROR_INVALID_HANDLE);
		return WAIT_FAILED;
	}
	switch(o->type) {
	case W32_EVENT: {
		w32_event *e = static_cast<w32_event *>(o);
		std::unique_lock<std::mutex> g(e->m);
		if(ms == INFINITE) {
			e->cv.wait(g, [e] { return e->signaled; });
		} else if(!e->cv.wait_for(g, std::chrono::milliseconds(ms), [e] { return e->signaled; })) {
			return WAIT_TIMEOUT;
		}
		if(!e->manual) e->signaled = false;
		return WAIT_OBJECT_0;
	}
	case W32_THREAD: {
		w32_thread *t = static_cast<w32_thread *>(o);
		std::unique_lock<std::mutex> g(t->m);
		if(ms == INFINITE) {
			t->cv.wait(g, [t] { return t->finished; });
		} else if(!t->cv.wait_for(g, std::chrono::milliseconds(ms), [t] { return t->finished; })) {
			return WAIT_TIMEOUT;
		}
		return WAIT_OBJECT_0;
	}
	case W32_CONSOLE_IN:
		return w32_console_wait_input(ms) ? WAIT_OBJECT_0 : WAIT_TIMEOUT;
	default: {
		uint64_t start = now_ms();
		for(;;) {
			int r = object_ready(h);
			if(r < 0) return WAIT_FAILED;
			if(r > 0) return WAIT_OBJECT_0;
			if(ms != INFINITE && now_ms() - start >= ms) return WAIT_TIMEOUT;
			usleep(1000);
		}
	}
	}
}

extern "C" DWORD WaitForMultipleObjects(DWORD n, const HANDLE *h, BOOL all, DWORD ms)
{
	uint64_t start = now_ms();
	for(;;) {
		DWORD ready = 0;
		for(DWORD i = 0; i < n; i++) {
			int r = object_ready(h[i]);
			if(r < 0) { SetLastError(ERROR_INVALID_HANDLE); return WAIT_FAILED; }
			if(r > 0) {
				if(!all) return WAIT_OBJECT_0 + i;
				ready++;
			}
		}
		if(all && ready == n) return WAIT_OBJECT_0;
		if(ms != INFINITE && now_ms() - start >= ms) return WAIT_TIMEOUT;
		usleep(1000);
	}
}

extern "C" void Sleep(DWORD ms)
{
	if(ms == 0) {
		sched_yield();
		return;
	}
	struct timespec ts = {(time_t)(ms / 1000), (long)(ms % 1000) * 1000000L};
	while(nanosleep(&ts, &ts) == -1 && errno == EINTR) {}
}
extern "C" DWORD SleepEx(DWORD ms, BOOL alertable) { (void)alertable; Sleep(ms); return 0; }
extern "C" BOOL SwitchToThread(void) { sched_yield(); return TRUE; }

extern "C" DWORD GetCurrentThreadId(void)
{
	static std::atomic<DWORD> next{1};
	static __thread DWORD id = 0;
	if(id == 0) id = next++;
	return id;
}
extern "C" DWORD GetCurrentProcessId(void) { return (DWORD)getpid(); }
extern "C" HANDLE GetCurrentProcess(void) { return (HANDLE)(LONG_PTR)-1; }
extern "C" HANDLE GetCurrentThread(void) { return (HANDLE)(LONG_PTR)-2; }

extern "C" LONG InterlockedIncrement(LONG volatile *p) { return __sync_add_and_fetch(p, 1); }
extern "C" LONG InterlockedDecrement(LONG volatile *p) { return __sync_sub_and_fetch(p, 1); }
extern "C" LONG InterlockedExchange(LONG volatile *p, LONG v) { return __sync_lock_test_and_set(p, v); }
extern "C" LONG InterlockedCompareExchange(LONG volatile *p, LONG x, LONG c) { return __sync_val_compare_and_swap(p, c, x); }

extern "C" BOOL SetPriorityClass(HANDLE h, DWORD cls) { (void)h; (void)cls; return TRUE; }
extern "C" DWORD GetPriorityClass(HANDLE h) { (void)h; return NORMAL_PRIORITY_CLASS; }
extern "C" BOOL SetThreadPriority(HANDLE h, int prio) { (void)h; (void)prio; return TRUE; }

/* ------------------------------------------------------------------------
	time
------------------------------------------------------------------------ */

#define FT_EPOCH_DIFF 116444736000000000ULL	/* 1601-01-01 -> 1970-01-01 in 100ns */

static inline uint64_t ft_get(const FILETIME *ft) { return ((uint64_t)ft->dwHighDateTime << 32) | ft->dwLowDateTime; }
static inline void ft_set(FILETIME *ft, uint64_t v) { ft->dwLowDateTime = (DWORD)v; ft->dwHighDateTime = (DWORD)(v >> 32); }

void w32_timespec_to_filetime(const struct timespec *ts, FILETIME *ft)
{
	int64_t v = (int64_t)ts->tv_sec * 10000000LL + ts->tv_nsec / 100 + (int64_t)FT_EPOCH_DIFF;
	ft_set(ft, v < 0 ? 0 : (uint64_t)v);
}

void w32_filetime_to_timespec(const FILETIME *ft, struct timespec *ts)
{
	int64_t v = (int64_t)(ft_get(ft) - FT_EPOCH_DIFF);
	ts->tv_sec = (time_t)(v / 10000000LL);
	ts->tv_nsec = (long)(v % 10000000LL) * 100;
	if(ts->tv_nsec < 0) { ts->tv_nsec += 1000000000L; ts->tv_sec--; }
}

/* offset of local time from UTC at a given UTC instant, in 100ns units */
static int64_t local_offset_at(time_t t)
{
	struct tm tm;
	localtime_r(&t, &tm);
	return (int64_t)tm.tm_gmtoff * 10000000LL;
}

extern "C" BOOL FileTimeToLocalFileTime(const FILETIME *ft, LPFILETIME lft)
{
	uint64_t v = ft_get(ft);
	time_t t = (time_t)(((int64_t)v - (int64_t)FT_EPOCH_DIFF) / 10000000LL);
	ft_set(lft, v + local_offset_at(t));
	return TRUE;
}

extern "C" BOOL LocalFileTimeToFileTime(const FILETIME *lft, LPFILETIME ft)
{
	uint64_t v = ft_get(lft);
	time_t t = (time_t)(((int64_t)v - (int64_t)FT_EPOCH_DIFF) / 10000000LL);
	/* iterate once so the offset is the one in force at the UTC instant */
	int64_t off = local_offset_at(t);
	off = local_offset_at(t - off / 10000000LL);
	ft_set(ft, v - off);
	return TRUE;
}

/* proleptic Gregorian day counting, independent of time_t range */
static int64_t days_from_civil(int64_t y, unsigned m, unsigned d)
{
	y -= m <= 2;
	const int64_t era = (y >= 0 ? y : y - 399) / 400;
	const unsigned yoe = (unsigned)(y - era * 400);
	const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + (int64_t)doe - 719468;
}

static void civil_from_days(int64_t z, int *yy, unsigned *mm, unsigned *dd)
{
	z += 719468;
	const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
	const unsigned doe = (unsigned)(z - era * 146097);
	const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	const int64_t y = (int64_t)yoe + era * 400;
	const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	const unsigned mp = (5 * doy + 2) / 153;
	*dd = doy - (153 * mp + 2) / 5 + 1;
	*mm = mp + (mp < 10 ? 3 : -9);
	*yy = (int)(y + (*mm <= 2));
}

extern "C" BOOL FileTimeToSystemTime(const FILETIME *ft, LPSYSTEMTIME st)
{
	uint64_t v = ft_get(ft);
	uint64_t secs = v / 10000000ULL;
	int64_t days = (int64_t)(secs / 86400) - 134774;	/* days 1601 -> 1970 */
	unsigned rem = (unsigned)(secs % 86400);
	int y; unsigned m, d;
	civil_from_days(days, &y, &m, &d);
	if(y > 30827) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
	st->wYear = (WORD)y;
	st->wMonth = (WORD)m;
	st->wDay = (WORD)d;
	st->wDayOfWeek = (WORD)(((days % 7) + 11) % 7);	/* 1970-01-01 was a Thursday */
	st->wHour = (WORD)(rem / 3600);
	st->wMinute = (WORD)(rem / 60 % 60);
	st->wSecond = (WORD)(rem % 60);
	st->wMilliseconds = (WORD)(v / 10000ULL % 1000);
	return TRUE;
}

extern "C" BOOL SystemTimeToFileTime(const SYSTEMTIME *st, LPFILETIME ft)
{
	if(st->wMonth < 1 || st->wMonth > 12 || st->wDay < 1 || st->wDay > 31 || st->wHour > 23 || st->wMinute > 59 || st->wSecond > 59 || st->wMilliseconds > 999 || st->wYear < 1601) {
		SetLastError(ERROR_INVALID_PARAMETER);
		return FALSE;
	}
	int64_t days = days_from_civil(st->wYear, st->wMonth, st->wDay) + 134774;
	uint64_t v = (uint64_t)days * 86400ULL + st->wHour * 3600ULL + st->wMinute * 60ULL + st->wSecond;
	v = v * 10000000ULL + st->wMilliseconds * 10000ULL;
	ft_set(ft, v);
	return TRUE;
}

extern "C" BOOL FileTimeToDosDateTime(const FILETIME *ft, LPWORD date, LPWORD time)
{
	SYSTEMTIME st;
	if(!FileTimeToSystemTime(ft, &st)) return FALSE;
	if(st.wYear < 1980 || st.wYear > 2107) {
		SetLastError(ERROR_INVALID_PARAMETER);
		return FALSE;
	}
	*date = (WORD)(((st.wYear - 1980) << 9) | (st.wMonth << 5) | st.wDay);
	*time = (WORD)((st.wHour << 11) | (st.wMinute << 5) | (st.wSecond / 2));
	return TRUE;
}

extern "C" BOOL DosDateTimeToFileTime(WORD date, WORD time, LPFILETIME ft)
{
	SYSTEMTIME st = {0};
	st.wYear = (WORD)((date >> 9) + 1980);
	st.wMonth = (WORD)((date >> 5) & 15);
	st.wDay = (WORD)(date & 31);
	st.wHour = (WORD)(time >> 11);
	st.wMinute = (WORD)((time >> 5) & 63);
	st.wSecond = (WORD)((time & 31) * 2);
	if(st.wMonth == 0) st.wMonth = 1;
	if(st.wDay == 0) st.wDay = 1;
	if(st.wHour > 23) st.wHour = 23;
	if(st.wMinute > 59) st.wMinute = 59;
	if(st.wSecond > 59) st.wSecond = 59;
	return SystemTimeToFileTime(&st, ft);
}

extern "C" void GetSystemTimeAsFileTime(LPFILETIME ft)
{
	struct timespec ts;
	clock_gettime(CLOCK_REALTIME, &ts);
	w32_timespec_to_filetime(&ts, ft);
}

extern "C" void GetSystemTime(LPSYSTEMTIME st)
{
	FILETIME ft;
	GetSystemTimeAsFileTime(&ft);
	FileTimeToSystemTime(&ft, st);
}

extern "C" void GetLocalTime(LPSYSTEMTIME st)
{
	FILETIME ft, lft;
	GetSystemTimeAsFileTime(&ft);
	FileTimeToLocalFileTime(&ft, &lft);
	FileTimeToSystemTime(&lft, st);
}

extern "C" BOOL SetLocalTime(const SYSTEMTIME *st)
{
	/* the host clock is not ours to change; msdos.cpp keeps an offset */
	(void)st;
	SetLastError(ERROR_ACCESS_DENIED);
	return FALSE;
}

extern "C" DWORD GetTimeZoneInformation(LPTIME_ZONE_INFORMATION tz)
{
	memset(tz, 0, sizeof(*tz));
	time_t t = time(NULL);
	struct tm tm;
	localtime_r(&t, &tm);
	long std_off = tm.tm_isdst > 0 ? tm.tm_gmtoff - 3600 : tm.tm_gmtoff;
	tz->Bias = (LONG)(-std_off / 60);
	tz->DaylightBias = -60;
	w16str sn = w32_utf8_to_w16(tzname[0] ? tzname[0] : "UTC");
	w16str dn = w32_utf8_to_w16(tzname[1] ? tzname[1] : "UTC");
	for(size_t i = 0; i < sn.size() && i < 31; i++) tz->StandardName[i] = sn[i];
	for(size_t i = 0; i < dn.size() && i < 31; i++) tz->DaylightName[i] = dn[i];
	return tm.tm_isdst > 0 ? TIME_ZONE_ID_DAYLIGHT : TIME_ZONE_ID_STANDARD;
}

extern "C" DWORD GetTickCount(void) { return (DWORD)now_ms(); }
extern "C" ULONGLONG GetTickCount64(void) { return now_ms(); }
extern "C" DWORD timeGetTime(void) { return (DWORD)now_ms(); }
extern "C" UINT timeBeginPeriod(UINT p) { (void)p; return TIMERR_NOERROR; }
extern "C" UINT timeEndPeriod(UINT p) { (void)p; return TIMERR_NOERROR; }
extern "C" MMRESULT timeGetDevCaps(LPTIMECAPS caps, UINT size)
{
	(void)size;
	caps->wPeriodMin = 1;
	caps->wPeriodMax = 1000000;
	return TIMERR_NOERROR;
}

extern "C" BOOL QueryPerformanceFrequency(LARGE_INTEGER *f)
{
	f->QuadPart = 10000000;	/* 100ns ticks, like current Windows */
	return TRUE;
}
extern "C" BOOL QueryPerformanceCounter(LARGE_INTEGER *c)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	c->QuadPart = (LONGLONG)ts.tv_sec * 10000000LL + ts.tv_nsec / 100;
	return TRUE;
}

/* ------------------------------------------------------------------------
	environment

	We keep our own block so that GetEnvironmentVariable sees a
	Windows-shaped environment: case-insensitive names, drive-letter
	paths, and no host PATH (DOS programs could not run anything in it).
------------------------------------------------------------------------ */

static std::vector<std::string> env_block;
static std::vector<char *> env_ptrs;
static std::mutex env_lock;

static std::vector<std::string>::iterator env_find(const char *name)
{
	size_t n = strlen(name);
	for(auto it = env_block.begin(); it != env_block.end(); ++it) {
		if(it->size() > n && (*it)[n] == '=' && strncasecmp(it->c_str(), name, n) == 0) return it;
	}
	return env_block.end();
}

static void env_rebuild_ptrs(void)
{
	env_ptrs.clear();
	for(auto &s : env_block) env_ptrs.push_back(&s[0]);
	env_ptrs.push_back(NULL);
}

extern "C" DWORD GetEnvironmentVariableA(LPCSTR name, LPSTR buf, DWORD size)
{
	std::lock_guard<std::mutex> g(env_lock);
	auto it = env_find(name);
	if(it == env_block.end()) {
		SetLastError(203 /* ERROR_ENVVAR_NOT_FOUND */);
		return 0;
	}
	const char *v = it->c_str() + strlen(name) + 1;
	DWORD len = (DWORD)strlen(v);
	if(buf == NULL || size <= len) return len + 1;
	memcpy(buf, v, len + 1);
	return len;
}

extern "C" DWORD GetEnvironmentVariableW(LPCWSTR name, LPWSTR buf, DWORD size)
{
	std::string n = w32_w16_to_utf8(name);
	std::string v;
	{
		std::lock_guard<std::mutex> g(env_lock);
		auto it = env_find(n.c_str());
		if(it == env_block.end()) {
			SetLastError(203);
			return 0;
		}
		v = it->substr(n.size() + 1);
	}
	w16str w = w32_utf8_to_w16(v);
	DWORD len = (DWORD)w.size();
	if(buf == NULL || size <= len) return len + 1;
	memcpy(buf, w.c_str(), (len + 1) * sizeof(wchar_t));
	return len;
}

extern "C" BOOL SetEnvironmentVariableA(LPCSTR name, LPCSTR value)
{
	std::lock_guard<std::mutex> g(env_lock);
	auto it = env_find(name);
	if(value == NULL) {
		if(it != env_block.end()) env_block.erase(it);
	} else if(it != env_block.end()) {
		*it = std::string(name) + "=" + value;
	} else {
		env_block.push_back(std::string(name) + "=" + value);
	}
	env_rebuild_ptrs();
	return TRUE;
}

extern "C" DWORD ExpandEnvironmentStringsA(LPCSTR src, LPSTR dst, DWORD size)
{
	std::string out;
	for(const char *p = src; *p; ) {
		if(*p == '%') {
			const char *e = strchr(p + 1, '%');
			if(e) {
				std::string name(p + 1, e - p - 1);
				char v[4096];
				if(!name.empty() && GetEnvironmentVariableA(name.c_str(), v, sizeof(v)) && strlen(v) < sizeof(v)) {
					out += v;
					p = e + 1;
					continue;
				}
			}
		}
		out += *p++;
	}
	if(dst && size > out.size()) memcpy(dst, out.c_str(), out.size() + 1);
	return (DWORD)out.size() + 1;
}

extern "C" BOOL GetComputerNameA(LPSTR buf, LPDWORD size)
{
	char host[256] = "LOCALHOST";
	gethostname(host, sizeof(host) - 1);
	char *dot = strchr(host, '.');
	if(dot) *dot = 0;
	for(char *p = host; *p; p++) *p = (char)toupper((unsigned char)*p);
	host[15] = 0;	/* NetBIOS names are at most 15 characters */
	DWORD len = (DWORD)strlen(host);
	if(*size <= len) {
		*size = len + 1;
		SetLastError(ERROR_BUFFER_OVERFLOW);
		return FALSE;
	}
	memcpy(buf, host, len + 1);
	*size = len;
	return TRUE;
}

extern "C" BOOL GetUserNameA(LPSTR buf, LPDWORD size)
{
	const char *u = getenv("USER");
	if(!u) u = "user";
	DWORD len = (DWORD)strlen(u);
	if(*size <= len) { *size = len + 1; SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
	memcpy(buf, u, len + 1);
	*size = len + 1;
	return TRUE;
}

/* convert a host list (a:b:c of host paths) to a Win32 list (A;B;C) */
static std::string host_list_to_win32(const char *v)
{
	std::string out, item;
	std::string s(v);
	size_t start = 0;
	for(;;) {
		size_t e = s.find(':', start);
		item = s.substr(start, e == std::string::npos ? std::string::npos : e - start);
		if(!item.empty()) {
			std::string w = item[0] == '/' ? w32_host_to_path(item) : item;
			if(!w.empty()) {
				if(!out.empty()) out += ';';
				out += w;
			}
		}
		if(e == std::string::npos) break;
		start = e + 1;
	}
	return out;
}

static bool looks_like_host_path(const char *v)
{
	return v[0] == '/' || (v[0] == '.' && (v[1] == '/' || (v[1] == '.' && v[2] == '/')));
}

void w32_file_init(void);
void w32_cp_init(void);

extern "C" char **w32_startup(int argc, char **argv, char **envp)
{
	w32_cp_init();
	w32_file_init();

	/* host environment -> Windows-style block.

	   A Linux environment is mostly irrelevant to DOS programs and often
	   larger than a DOS environment segment can hold, so only these go
	   through: the variables DOS software conventionally reads, every
	   MSDOS_* variable (msdos.cpp's own settings), and any name listed in
	   MSDOS_ENV (comma or colon separated). Host paths in the MSDOS_PATH
	   family are converted to drive-letter paths. */
	static const char *dos_names[] = {
		"APPEND", "BLASTER", "COMSPEC", "COPYCMD", "DIRCMD", "GUS", "LASTDRIVE", "LIB", "INCLUDE",
		"NO_SEP", "PROMPT", "TZ", "ULTRASND", "ULTRADIR", "MIDI", "SOUND", "DOS4G", "DOS16M",
		"DOSX", "GO32", "DJGPP", "LANG", NULL
	};
	std::string extra;
	if(const char *e = getenv("MSDOS_ENV")) extra = std::string(",") + e + ",";
	for(auto &c : extra) if(c == ':' || c == ';' || c == ' ') c = ',';
	env_block.clear();
	for(char **p = envp; p && *p; p++) {
		const char *eq = strchr(*p, '=');
		if(eq == NULL || eq == *p) continue;
		std::string name(*p, eq - *p);
		const char *v = eq + 1;
		bool wanted = name.compare(0, 6, "MSDOS_") == 0 || extra.find("," + name + ",") != std::string::npos;
		for(int i = 0; !wanted && dos_names[i]; i++) wanted = (name == dos_names[i]);
		if(!wanted || strlen(v) > 1023) continue;
		if(name == "MSDOS_PATH" || name == "MSDOS_APPEND" || name == "APPEND") {
			if(strchr(v, '/')) {
				env_block.push_back(name + "=" + host_list_to_win32(v));
				continue;
			}
		}
		if(name == "MSDOS_COMSPEC" || name == "MSDOS_TEMP" || name == "MSDOS_TMP" || name == "COMSPEC") {
			if(looks_like_host_path(v)) {
				char abs[PATH_MAX];
				std::string w = w32_host_to_path(realpath(v, abs) ? abs : v);
				if(!w.empty()) {
					env_block.push_back(name + "=" + w);
					continue;
				}
			}
		}
		/* LANG is for our own language choice, not a DOS variable */
		if(name == "LANG") continue;
		env_block.push_back(std::string(*p));
	}
	{
		char tmp[MAX_PATH];
		if(GetTempPathA(sizeof(tmp), tmp)) {
			size_t n = strlen(tmp);
			if(n > 3 && tmp[n - 1] == '\\') tmp[n - 1] = 0;
			env_block.push_back(std::string("TEMP=") + tmp);
			env_block.push_back(std::string("TMP=") + tmp);
		}
	}
	env_rebuild_ptrs();

	/* the first non-option argument is the DOS program: accept host paths */
	for(int i = 1; i < argc; i++) {
		if(argv[i][0] == '-') continue;
		if(strchr(argv[i], '/') != NULL) {
			char abs[PATH_MAX];
			std::string w = w32_host_to_path(realpath(argv[i], abs) ? abs : argv[i]);
			if(!w.empty()) argv[i] = strdup(w.c_str());
		}
		break;
	}
	return env_ptrs.data();
}

/* ------------------------------------------------------------------------
	modules and GetProcAddress

	msdos.cpp looks up a handful of optional APIs at run time. We return
	our own implementations for the ones that matter and NULL otherwise,
	which takes the same fallback paths as on old Windows versions.
------------------------------------------------------------------------ */

extern "C" BOOLEAN w32_RtlIsNameLegalDOS8Dot3(PUNICODE_STRING_W32 name, void *oem, PBOOLEAN spaces);
extern "C" DWORD w32_GetCompressedFileSizeA(LPCSTR name, LPDWORD high);
extern "C" DWORD w32_GetCompressedFileSizeW(LPCWSTR name, LPDWORD high);

static int dummy_module_kernel32, dummy_module_ntdll, dummy_module_other;

extern "C" HMODULE GetModuleHandleA(LPCSTR name)
{
	if(name == NULL) return (HMODULE)&dummy_module_other;
	if(strcasecmp(name, "kernel32.dll") == 0 || strcasecmp(name, "kernel32") == 0) return (HMODULE)&dummy_module_kernel32;
	if(strcasecmp(name, "ntdll.dll") == 0 || strcasecmp(name, "ntdll") == 0) return (HMODULE)&dummy_module_ntdll;
	SetLastError(ERROR_MOD_NOT_FOUND);
	return NULL;
}
extern "C" HMODULE GetModuleHandleW(LPCWSTR name)
{
	if(name == NULL) return GetModuleHandleA(NULL);
	return GetModuleHandleA(w32_w16_to_utf8(name).c_str());
}
extern "C" HMODULE LoadLibraryA(LPCSTR name)
{
	HMODULE h = GetModuleHandleA(name);
	if(h == NULL) SetLastError(ERROR_MOD_NOT_FOUND);
	return h;
}
extern "C" BOOL FreeLibrary(HMODULE h) { (void)h; return TRUE; }

extern "C" FARPROC GetProcAddress(HMODULE h, LPCSTR name)
{
	struct entry { const char *name; FARPROC fn; };
	static const entry kernel32[] = {
		{"GetLongPathNameA", (FARPROC)GetLongPathNameA},
		{"GetShortPathNameW", (FARPROC)GetShortPathNameW},
		{"GetVolumePathNameW", (FARPROC)GetVolumePathNameW},
		{"VerifyVersionInfoA", (FARPROC)VerifyVersionInfoA},
		{"VerSetConditionMask", (FARPROC)VerSetConditionMask},
		{"GetVersionExA", (FARPROC)GetVersionExA},
		{"GetCompressedFileSizeA", (FARPROC)w32_GetCompressedFileSizeA},
		{"GetCompressedFileSizeW", (FARPROC)w32_GetCompressedFileSizeW},
		{"GetCurrentConsoleFont", (FARPROC)GetCurrentConsoleFont},
		{"GetCurrentConsoleFontEx", (FARPROC)GetCurrentConsoleFontEx},
		{NULL, NULL}
	};
	static const entry ntdll[] = {
		{"RtlIsNameLegalDOS8Dot3", (FARPROC)w32_RtlIsNameLegalDOS8Dot3},
		{NULL, NULL}
	};
	const entry *t = NULL;
	if(h == (HMODULE)&dummy_module_kernel32) t = kernel32;
	else if(h == (HMODULE)&dummy_module_ntdll) t = ntdll;
	for(; t && t->name; t++) {
		if(strcmp(t->name, name) == 0) return t->fn;
	}
	SetLastError(ERROR_PROC_NOT_FOUND);
	return NULL;
}

static std::string self_exe(void)
{
	char buf[PATH_MAX];
	ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
	if(n <= 0) return "";
	buf[n] = 0;
	return buf;
}

extern "C" DWORD GetModuleFileNameA(HMODULE h, LPSTR buf, DWORD size)
{
	(void)h;
	std::string w = w32_host_to_path(self_exe());
	std::string mb = w32_utf8_to_mb(w, w32_file_api_cp());
	if(size == 0) return 0;
	DWORD n = (DWORD)mb.size();
	if(n >= size) {
		memcpy(buf, mb.c_str(), size - 1);
		buf[size - 1] = 0;
		SetLastError(ERROR_INSUFFICIENT_BUFFER);
		return size;
	}
	memcpy(buf, mb.c_str(), n + 1);
	return n;
}

extern "C" DWORD GetModuleFileNameW(HMODULE h, LPWSTR buf, DWORD size)
{
	(void)h;
	w16str w = w32_utf8_to_w16(w32_host_to_path(self_exe()));
	if(size == 0) return 0;
	DWORD n = (DWORD)w.size();
	if(n >= size) {
		memcpy(buf, w.c_str(), (size - 1) * sizeof(wchar_t));
		buf[size - 1] = 0;
		SetLastError(ERROR_INSUFFICIENT_BUFFER);
		return size;
	}
	memcpy(buf, w.c_str(), (n + 1) * sizeof(wchar_t));
	return n;
}

/* ------------------------------------------------------------------------
	memory
------------------------------------------------------------------------ */

static std::mutex valloc_lock;
static std::map<void *, size_t> valloc_sizes;

extern "C" LPVOID VirtualAlloc(LPVOID addr, SIZE_T size, DWORD type, DWORD prot)
{
	(void)type;
	int p = PROT_READ | PROT_WRITE;
	if(prot == PAGE_NOACCESS) p = PROT_NONE;
	else if(prot == PAGE_READONLY) p = PROT_READ;
	else if(prot == PAGE_EXECUTE_READWRITE) p |= PROT_EXEC;
	void *r = mmap(addr, size, p, MAP_PRIVATE | MAP_ANONYMOUS | (addr ? MAP_FIXED : 0), -1, 0);
	if(r == MAP_FAILED) {
		SetLastError(ERROR_NOT_ENOUGH_MEMORY);
		return NULL;
	}
	/* remember the size so MEM_RELEASE (which passes size 0) can unmap */
	std::lock_guard<std::mutex> g(valloc_lock);
	valloc_sizes[r] = size;
	return r;
}

extern "C" BOOL VirtualFree(LPVOID addr, SIZE_T size, DWORD type)
{
	if(type & MEM_RELEASE) {
		std::lock_guard<std::mutex> g(valloc_lock);
		auto it = valloc_sizes.find(addr);
		if(it != valloc_sizes.end()) {
			munmap(addr, it->second);
			valloc_sizes.erase(it);
			return TRUE;
		}
		SetLastError(ERROR_INVALID_PARAMETER);
		return FALSE;
	}
	if(type & MEM_DECOMMIT) {
		madvise(addr, size, MADV_DONTNEED);
	}
	return TRUE;
}

static int process_heap_dummy;
extern "C" HANDLE GetProcessHeap(void) { return (HANDLE)&process_heap_dummy; }
extern "C" LPVOID HeapAlloc(HANDLE heap, DWORD flags, SIZE_T size)
{
	(void)heap;
	return (flags & HEAP_ZERO_MEMORY) ? calloc(1, size ? size : 1) : malloc(size ? size : 1);
}
extern "C" LPVOID HeapReAlloc(HANDLE heap, DWORD flags, LPVOID p, SIZE_T size) { (void)heap; (void)flags; return realloc(p, size); }
extern "C" BOOL HeapFree(HANDLE heap, DWORD flags, LPVOID p) { (void)heap; (void)flags; free(p); return TRUE; }

/* HGLOBAL: a size header in front of the block */
extern "C" HGLOBAL GlobalAlloc(UINT flags, SIZE_T size)
{
	size_t *p = (size_t *)((flags & GMEM_ZEROINIT) ? calloc(1, size + sizeof(size_t) * 2) : malloc(size + sizeof(size_t) * 2));
	if(!p) return NULL;
	p[0] = size;
	return (HGLOBAL)(p + 2);
}
extern "C" LPVOID GlobalLock(HGLOBAL h) { return (LPVOID)h; }
extern "C" BOOL GlobalUnlock(HGLOBAL h) { (void)h; return TRUE; }
extern "C" HGLOBAL GlobalFree(HGLOBAL h) { if(h) free((size_t *)h - 2); return NULL; }
extern "C" SIZE_T GlobalSize(HGLOBAL h) { return h ? ((size_t *)h - 2)[0] : 0; }

struct w32_mapping : w32_object {
	int fd;
	size_t size;
	w32_mapping() : w32_object(W32_MAPPING), fd(-1), size(0) {}
};

extern "C" HANDLE CreateFileMappingA(HANDLE file, LPSECURITY_ATTRIBUTES sa, DWORD prot, DWORD size_hi, DWORD size_lo, LPCSTR name)
{
	(void)sa; (void)prot; (void)name;
	w32_mapping *m = new w32_mapping();
	m->fd = w32_fd_from_handle(file);
	m->size = ((size_t)size_hi << 32) | size_lo;
	return w32_register(m);
}
extern "C" LPVOID MapViewOfFile(HANDLE map, DWORD access, DWORD off_hi, DWORD off_lo, SIZE_T size)
{
	w32_mapping *m = w32_get_as<w32_mapping>(map, W32_MAPPING);
	if(!m) { SetLastError(ERROR_INVALID_HANDLE); return NULL; }
	if(size == 0) size = m->size;
	int prot = PROT_READ | ((access & FILE_MAP_WRITE) ? PROT_WRITE : 0);
	void *r;
	if(m->fd >= 0) r = mmap(NULL, size, prot, MAP_SHARED, m->fd, ((off_t)off_hi << 32) | off_lo);
	else r = mmap(NULL, size, prot, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	if(r == MAP_FAILED) { w32_set_errno_error(errno); return NULL; }
	return r;
}
extern "C" BOOL UnmapViewOfFile(LPCVOID p) { (void)p; return TRUE; /* size unknown: leak the view */ }

/* ------------------------------------------------------------------------
	version: report Windows 10 so msdos.cpp enables its modern paths
------------------------------------------------------------------------ */

#define W32_VER_MAJOR 10
#define W32_VER_MINOR 0
#define W32_VER_BUILD 19045

extern "C" DWORD GetVersion(void)
{
	return (DWORD)(W32_VER_MAJOR | (W32_VER_MINOR << 8) | (W32_VER_BUILD << 16));
}

extern "C" BOOL GetVersionExA(LPOSVERSIONINFOA vi)
{
	vi->dwMajorVersion = W32_VER_MAJOR;
	vi->dwMinorVersion = W32_VER_MINOR;
	vi->dwBuildNumber = W32_VER_BUILD;
	vi->dwPlatformId = VER_PLATFORM_WIN32_NT;
	vi->szCSDVersion[0] = 0;
	if(vi->dwOSVersionInfoSize >= sizeof(OSVERSIONINFOEXA)) {
		LPOSVERSIONINFOEXA x = (LPOSVERSIONINFOEXA)vi;
		x->wServicePackMajor = 0;
		x->wServicePackMinor = 0;
		x->wSuiteMask = 0;
		x->wProductType = VER_NT_WORKSTATION;
	}
	return TRUE;
}

extern "C" ULONGLONG VerSetConditionMask(ULONGLONG mask, DWORD type, BYTE cond)
{
	for(int i = 0; i < 8; i++) {
		if(type & (1u << i)) {
			mask &= ~(7ULL << (i * 3));
			mask |= (ULONGLONG)(cond & 7) << (i * 3);
		}
	}
	return mask;
}

static bool ver_cmp(DWORD have, DWORD want, int cond)
{
	switch(cond) {
	case VER_EQUAL: return have == want;
	case VER_GREATER: return have > want;
	case VER_GREATER_EQUAL: return have >= want;
	case VER_LESS: return have < want;
	case VER_LESS_EQUAL: return have <= want;
	default: return true;
	}
}

extern "C" BOOL VerifyVersionInfoA(LPOSVERSIONINFOEXA vi, DWORD type, DWORDLONG mask)
{
	/* compare major.minor.sp as a tuple using the major's condition,
	   which is how Windows evaluates the usual "is at least" checks */
	DWORD have[4] = {W32_VER_MAJOR, W32_VER_MINOR, 0, 0};
	DWORD want[4] = {vi->dwMajorVersion, vi->dwMinorVersion, vi->wServicePackMajor, vi->wServicePackMinor};
	DWORD bits[4] = {VER_MAJORVERSION, VER_MINORVERSION, VER_SERVICEPACKMAJOR, VER_SERVICEPACKMINOR};
	int cond = 0;
	for(int i = 0; i < 8; i++) {
		if((1u << i) == VER_MAJORVERSION) cond = (int)((mask >> (i * 3)) & 7);
	}
	if(cond == 0) cond = VER_EQUAL;
	for(int i = 0; i < 4; i++) {
		if(!(type & bits[i])) continue;
		if(have[i] != want[i]) {
			if(!ver_cmp(have[i], want[i], cond)) {
				SetLastError(1150 /* ERROR_OLD_WIN_VERSION */);
				return FALSE;
			}
			return TRUE;
		}
	}
	if(cond == VER_GREATER || cond == VER_LESS) {
		SetLastError(1150);
		return FALSE;
	}
	return TRUE;
}

/* ------------------------------------------------------------------------
	code pages

	437 is built in (with the VGA glyphs for the control range); other
	single-byte pages are tabulated through iconv on first use; DBCS pages
	go through iconv per call.
------------------------------------------------------------------------ */

static UINT oem_cp = 437;
static UINT ansi_cp = 1252;
static UINT con_out_cp = 437;
static UINT con_in_cp = 437;

struct sbcs_table {
	bool valid;
	uint32_t to_uni[256];
	std::unordered_map<uint32_t, uint8_t> from_uni;
};
static std::mutex cp_lock;
static std::map<UINT, sbcs_table *> sbcs_tables;

static UINT resolve_cp(UINT cp)
{
	switch(cp) {
	case CP_ACP: case CP_THREAD_ACP: return ansi_cp;
	case CP_OEMCP: return oem_cp;
	case CP_MACCP: return 10000;
	default: return cp;
	}
}

bool w32_cp_is_dbcs(UINT cp)
{
	cp = resolve_cp(cp);
	return cp == 932 || cp == 936 || cp == 949 || cp == 950;
}

bool w32_cp_is_lead(UINT cp, unsigned char c)
{
	switch(resolve_cp(cp)) {
	case 932: return (c >= 0x81 && c <= 0x9F) || (c >= 0xE0 && c <= 0xFC);
	case 936: case 949: case 950: return c >= 0x81 && c <= 0xFE;
	default: return false;
	}
}

static const char *iconv_name(UINT cp, char *buf, size_t n)
{
	switch(cp) {
	case 932: return "CP932";
	case 936: return "GBK";
	case 949: return "CP949";
	case 950: return "BIG5";
	case 10000: return "MACINTOSH";
	case 20127: return "ASCII";
	case 28591: return "ISO-8859-1";
	default: snprintf(buf, n, "CP%u", cp); return buf;
	}
}

static sbcs_table *get_sbcs(UINT cp)
{
	std::lock_guard<std::mutex> g(cp_lock);
	auto it = sbcs_tables.find(cp);
	if(it != sbcs_tables.end()) return it->second;
	sbcs_table *t = new sbcs_table();
	t->valid = false;
	if(cp == 437) {
		for(int i = 0; i < 256; i++) t->to_uni[i] = (i < 0x20 || i == 0x7F) ? (uint32_t)i : cp437_glyph[i];
		t->valid = true;
	} else {
		char nb[32];
		iconv_t cd = iconv_open("UTF-32LE", iconv_name(cp, nb, sizeof(nb)));
		if(cd != (iconv_t)-1) {
			t->valid = true;
			for(int i = 0; i < 256; i++) {
				char in = (char)i;
				uint32_t out = 0;
				char *ip = &in, *op = (char *)&out;
				size_t il = 1, ol = 4;
				iconv(cd, NULL, NULL, NULL, NULL);
				if(iconv(cd, &ip, &il, &op, &ol) == (size_t)-1 || ol != 0) out = 0xFFFD;
				t->to_uni[i] = out;
			}
			iconv_close(cd);
		}
	}
	if(t->valid) {
		for(int i = 255; i >= 0; i--) {
			if(t->to_uni[i] != 0xFFFD) t->from_uni[t->to_uni[i]] = (uint8_t)i;
		}
		/* the VGA control glyphs map back to their bytes in every SBCS page */
		for(int i = 1; i < 0x20; i++) {
			if(t->from_uni.find(cp437_glyph[i]) == t->from_uni.end()) t->from_uni[cp437_glyph[i]] = (uint8_t)i;
		}
		if(t->from_uni.find(0x2302) == t->from_uni.end()) t->from_uni[0x2302] = 0x7F;
	}
	sbcs_tables[cp] = t;
	return t;
}

void w32_cp_init(void)
{
	const char *e = getenv("MSDOS_CODEPAGE");
	if(e && atoi(e) > 0) {
		UINT cp = (UINT)atoi(e);
		if(IsValidCodePage(cp)) oem_cp = con_out_cp = con_in_cp = cp;
	}
}

UINT w32_console_output_cp(void) { return con_out_cp; }
UINT w32_console_input_cp(void) { return con_in_cp; }

extern "C" UINT GetACP(void) { return ansi_cp; }
extern "C" UINT GetOEMCP(void) { return oem_cp; }
extern "C" UINT GetConsoleCP(void) { return con_in_cp; }
extern "C" UINT GetConsoleOutputCP(void) { return con_out_cp; }
extern "C" BOOL SetConsoleCP(UINT cp)
{
	if(!IsValidCodePage(cp)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
	con_in_cp = cp;
	return TRUE;
}
extern "C" BOOL SetConsoleOutputCP(UINT cp)
{
	if(!IsValidCodePage(cp)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
	con_out_cp = cp;
	return TRUE;
}

extern "C" BOOL IsValidCodePage(UINT cp)
{
	if(cp == CP_UTF8 || cp == 437) return TRUE;
	if(w32_cp_is_dbcs(cp)) {
		char nb[32];
		iconv_t cd = iconv_open("UTF-32LE", iconv_name(cp, nb, sizeof(nb)));
		if(cd == (iconv_t)-1) return FALSE;
		iconv_close(cd);
		return TRUE;
	}
	return get_sbcs(cp)->valid;
}

extern "C" BOOL GetCPInfo(UINT cp, LPCPINFO info)
{
	cp = resolve_cp(cp);
	if(!IsValidCodePage(cp)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
	memset(info, 0, sizeof(*info));
	info->DefaultChar[0] = '?';
	if(cp == CP_UTF8) {
		info->MaxCharSize = 4;
	} else if(w32_cp_is_dbcs(cp)) {
		info->MaxCharSize = 2;
		if(cp == 932) {
			info->LeadByte[0] = 0x81; info->LeadByte[1] = 0x9F;
			info->LeadByte[2] = 0xE0; info->LeadByte[3] = 0xFC;
		} else {
			info->LeadByte[0] = 0x81; info->LeadByte[1] = 0xFE;
		}
	} else {
		info->MaxCharSize = 1;
	}
	return TRUE;
}

extern "C" BOOL IsDBCSLeadByteEx(UINT cp, BYTE c) { return w32_cp_is_lead(cp, c); }
extern "C" BOOL IsDBCSLeadByte(BYTE c) { return w32_cp_is_lead(ansi_cp, c); }

static int utf8_decode(const unsigned char *s, int len, uint32_t *cp)
{
	unsigned char c = s[0];
	if(c < 0x80) { *cp = c; return 1; }
	int n = (c >= 0xF0) ? 4 : (c >= 0xE0) ? 3 : (c >= 0xC0) ? 2 : 0;
	if(n == 0 || n > len) { *cp = 0xFFFD; return 1; }
	uint32_t v = c & (0x3F >> (n - 1));
	for(int i = 1; i < n; i++) {
		if((s[i] & 0xC0) != 0x80) { *cp = 0xFFFD; return 1; }
		v = (v << 6) | (s[i] & 0x3F);
	}
	*cp = v;
	return n;
}

int w32_utf8_put(char *d, uint32_t cp)
{
	if(cp < 0x80) { d[0] = (char)cp; return 1; }
	if(cp < 0x800) { d[0] = (char)(0xC0 | (cp >> 6)); d[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
	if(cp < 0x10000) { d[0] = (char)(0xE0 | (cp >> 12)); d[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); d[2] = (char)(0x80 | (cp & 0x3F)); return 3; }
	d[0] = (char)(0xF0 | (cp >> 18)); d[1] = (char)(0x80 | ((cp >> 12) & 0x3F)); d[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); d[3] = (char)(0x80 | (cp & 0x3F));
	return 4;
}

/* decode `len` bytes in code page cp to code points; returns count */
int w32_cp_to_unicode(UINT cp, const unsigned char *src, int len, uint32_t *out, int outlen, bool glyphs)
{
	cp = resolve_cp(cp);
	int n = 0;
	if(cp == CP_UTF8) {
		for(int i = 0; i < len && n < outlen; ) {
			uint32_t c;
			i += utf8_decode(src + i, len - i, &c);
			out[n++] = c;
		}
		return n;
	}
	if(w32_cp_is_dbcs(cp)) {
		char nb[32];
		iconv_t cd = iconv_open("UTF-32LE", iconv_name(cp, nb, sizeof(nb)));
		for(int i = 0; i < len && n < outlen; ) {
			int clen = (w32_cp_is_lead(cp, src[i]) && i + 1 < len) ? 2 : 1;
			uint32_t c = 0xFFFD;
			if(clen == 1 && src[i] < 0x80) {
				c = src[i];
			} else if(cd != (iconv_t)-1) {
				char *ip = (char *)src + i, *op = (char *)&c;
				size_t il = clen, ol = 4;
				iconv(cd, NULL, NULL, NULL, NULL);
				if(iconv(cd, &ip, &il, &op, &ol) == (size_t)-1) c = 0xFFFD;
			}
			if(glyphs) c = dos_control_glyph(c);
			out[n++] = c;
			i += clen;
		}
		if(cd != (iconv_t)-1) iconv_close(cd);
		return n;
	}
	sbcs_table *t = get_sbcs(cp);
	if(!t->valid) t = get_sbcs(437);
	for(int i = 0; i < len && n < outlen; i++) {
		uint32_t c = t->to_uni[src[i]];
		if(glyphs) c = dos_control_glyph(c);
		out[n++] = c;
	}
	return n;
}

/* one code point -> one byte in an SBCS page (-1 if none) */
int w32_unicode_to_cp(UINT cp, uint32_t ch)
{
	cp = resolve_cp(cp);
	if(ch < 0x80 && !(cp == 437 && false)) return (int)ch;
	if(w32_cp_is_dbcs(cp) || cp == CP_UTF8) return ch < 0x80 ? (int)ch : -1;
	sbcs_table *t = get_sbcs(cp);
	if(!t->valid) t = get_sbcs(437);
	auto it = t->from_uni.find(ch);
	return it == t->from_uni.end() ? -1 : it->second;
}

extern "C" int MultiByteToWideChar(UINT cp, DWORD flags, LPCSTR src, int srclen, LPWSTR dst, int dstlen)
{
	if(src == NULL || dstlen < 0) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
	if(srclen < 0) srclen = (int)strlen(src) + 1;
	std::vector<uint32_t> cps(srclen + 1);
	int n = w32_cp_to_unicode(cp, (const unsigned char *)src, srclen, cps.data(), srclen, (flags & MB_USEGLYPHCHARS) != 0);
	/* MB_USEGLYPHCHARS must not turn the terminating NUL into a space */
	if(n > 0 && src[srclen - 1] == 0 && (flags & MB_USEGLYPHCHARS)) cps[n - 1] = 0;
	int need = 0;
	for(int i = 0; i < n; i++) need += cps[i] > 0xFFFF ? 2 : 1;
	if(dstlen == 0) return need;
	int o = 0;
	for(int i = 0; i < n; i++) {
		uint32_t c = cps[i];
		if(c > 0xFFFF) {
			if(o + 2 > dstlen) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
			c -= 0x10000;
			dst[o++] = (wchar_t)(0xD800 | (c >> 10));
			dst[o++] = (wchar_t)(0xDC00 | (c & 0x3FF));
		} else {
			if(o + 1 > dstlen) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
			dst[o++] = (wchar_t)c;
		}
	}
	return o;
}

extern "C" int WideCharToMultiByte(UINT cp, DWORD flags, LPCWSTR src, int srclen, LPSTR dst, int dstlen, LPCSTR defchar, LPBOOL used_default)
{
	(void)flags;
	if(src == NULL || dstlen < 0) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
	cp = resolve_cp(cp);
	if(srclen < 0) srclen = (int)w16_wcslen(src) + 1;
	char def = (defchar && *defchar) ? *defchar : '?';
	bool used = false;
	std::string out;
	iconv_t cd = (iconv_t)-1;
	if(w32_cp_is_dbcs(cp)) {
		char nb[32];
		cd = iconv_open(iconv_name(cp, nb, sizeof(nb)), "UTF-32LE");
	}
	for(int i = 0; i < srclen; i++) {
		uint32_t c = (uint16_t)src[i];
		if(c >= 0xD800 && c <= 0xDBFF && i + 1 < srclen && (uint16_t)src[i + 1] >= 0xDC00 && (uint16_t)src[i + 1] <= 0xDFFF) {
			c = 0x10000 + ((c - 0xD800) << 10) + ((uint16_t)src[i + 1] - 0xDC00);
			i++;
		}
		if(cp == CP_UTF8) {
			char b[4];
			out.append(b, w32_utf8_put(b, c));
		} else if(c < 0x80) {
			out += (char)c;
		} else if(cd != (iconv_t)-1) {
			char b[8];
			char *ip = (char *)&c, *op = b;
			size_t il = 4, ol = sizeof(b);
			iconv(cd, NULL, NULL, NULL, NULL);
			if(iconv(cd, &ip, &il, &op, &ol) == (size_t)-1) {
				out += def;
				used = true;
			} else {
				out.append(b, op - b);
			}
		} else {
			int b = w32_unicode_to_cp(cp, c);
			if(b < 0) { out += def; used = true; }
			else out += (char)b;
		}
	}
	if(cd != (iconv_t)-1) iconv_close(cd);
	if(used_default) *used_default = used;
	if(dstlen == 0) return (int)out.size();
	if((int)out.size() > dstlen) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
	memcpy(dst, out.data(), out.size());
	return (int)out.size();
}

std::string w32_mb_to_utf8(const char *s, UINT cp)
{
	std::string out;
	if(s == NULL) return out;
	cp = resolve_cp(cp);
	if(cp == CP_UTF8) return s;
	int len = (int)strlen(s);
	std::vector<uint32_t> cps(len + 1);
	int n = w32_cp_to_unicode(cp, (const unsigned char *)s, len, cps.data(), len, false);
	char b[4];
	for(int i = 0; i < n; i++) out.append(b, w32_utf8_put(b, cps[i]));
	return out;
}

std::string w32_utf8_to_mb(const std::string &s, UINT cp, bool *lossy)
{
	w16str w = w32_utf8_to_w16(s);
	BOOL used = FALSE;
	int n = WideCharToMultiByte(cp, 0, W(w), (int)w.size(), NULL, 0, NULL, &used);
	std::string out(n, '\0');
	WideCharToMultiByte(cp, 0, W(w), (int)w.size(), &out[0], n, NULL, &used);
	if(lossy) *lossy = used != 0;
	return out;
}

std::string w32_w16_to_utf8(const wchar_t *s, int len)
{
	std::string out;
	if(s == NULL) return out;
	if(len < 0) len = (int)w16_wcslen(s);
	char b[4];
	for(int i = 0; i < len; i++) {
		uint32_t c = (uint16_t)s[i];
		if(c >= 0xD800 && c <= 0xDBFF && i + 1 < len && (uint16_t)s[i + 1] >= 0xDC00 && (uint16_t)s[i + 1] <= 0xDFFF) {
			c = 0x10000 + ((c - 0xD800) << 10) + ((uint16_t)s[i + 1] - 0xDC00);
			i++;
		}
		out.append(b, w32_utf8_put(b, c));
	}
	return out;
}

w16str w32_utf8_to_w16(const std::string &s)
{
	w16str out;
	for(size_t i = 0; i < s.size(); ) {
		uint32_t c;
		i += utf8_decode((const unsigned char *)s.data() + i, (int)(s.size() - i), &c);
		if(c > 0xFFFF) {
			c -= 0x10000;
			out += (wchar_t)(0xD800 | (c >> 10));
			out += (wchar_t)(0xDC00 | (c & 0x3FF));
		} else {
			out += (wchar_t)c;
		}
	}
	return out;
}

extern "C" int w16_to_utf8(const wchar_t *src, char *dst, int dstlen)
{
	std::string s = w32_w16_to_utf8(src);
	if((int)s.size() >= dstlen) return -1;
	memcpy(dst, s.c_str(), s.size() + 1);
	return (int)s.size();
}

extern "C" int utf8_to_w16(const char *src, wchar_t *dst, int dstlen)
{
	w16str w = w32_utf8_to_w16(src);
	if((int)w.size() >= dstlen) return -1;
	memcpy(dst, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
	return (int)w.size();
}

/* ------------------------------------------------------------------------
	locale: US English, overridable through LANG for the language id
------------------------------------------------------------------------ */

static LANGID user_langid(void)
{
	const char *l = getenv("LC_ALL");
	if(!l || !*l) l = getenv("LC_MESSAGES");
	if(!l || !*l) l = getenv("LANG");
	if(!l) return 0x0409;
	static const struct { const char *p; LANGID id; } map[] = {
		{"ja", 0x0411}, {"ko", 0x0412}, {"zh_TW", 0x0404}, {"zh_HK", 0x0c04}, {"zh", 0x0804},
		{"de", 0x0407}, {"fr", 0x040c}, {"it", 0x0410}, {"es", 0x0c0a}, {"pt_BR", 0x0416}, {"pt", 0x0816},
		{"nl", 0x0413}, {"da", 0x0406}, {"sv", 0x041d}, {"fi", 0x040b}, {"ru", 0x0419}, {"en_GB", 0x0809},
		{NULL, 0}
	};
	for(int i = 0; map[i].p; i++) {
		if(strncmp(l, map[i].p, strlen(map[i].p)) == 0) return map[i].id;
	}
	return 0x0409;
}

extern "C" LANGID GetUserDefaultLangID(void) { return user_langid(); }
extern "C" LANGID GetSystemDefaultLangID(void) { return user_langid(); }
extern "C" LANGID GetUserDefaultUILanguage(void) { return user_langid(); }
extern "C" LCID GetUserDefaultLCID(void) { return MAKELCID(user_langid(), SORT_DEFAULT); }
extern "C" LCID GetSystemDefaultLCID(void) { return GetUserDefaultLCID(); }
extern "C" LCID GetThreadLocale(void) { return GetUserDefaultLCID(); }
extern "C" BOOL SetThreadLocale(LCID l) { (void)l; return TRUE; }

extern "C" int GetLocaleInfoA(LCID lcid, LCTYPE type, LPSTR buf, int size)
{
	(void)lcid;
	const char *v = NULL;
	char tmp[32];
	switch(type & ~(LOCALE_NOUSEROVERRIDE | LOCALE_RETURN_NUMBER)) {
	case LOCALE_ICOUNTRY: v = "1"; break;
	case LOCALE_IDEFAULTCODEPAGE: snprintf(tmp, sizeof(tmp), "%u", oem_cp); v = tmp; break;
	case LOCALE_IDEFAULTANSICODEPAGE: snprintf(tmp, sizeof(tmp), "%u", ansi_cp); v = tmp; break;
	case LOCALE_SLIST: v = ","; break;
	case LOCALE_IMEASURE: v = "1"; break;
	case LOCALE_SDECIMAL: v = "."; break;
	case LOCALE_STHOUSAND: v = ","; break;
	case LOCALE_SMONDECIMALSEP: v = "."; break;
	case LOCALE_SMONTHOUSANDSEP: v = ","; break;
	case LOCALE_IDIGITS: v = "2"; break;
	case LOCALE_ICURRDIGITS: v = "2"; break;
	case LOCALE_ICURRENCY: v = "0"; break;
	case LOCALE_SCURRENCY: v = "$"; break;
	case LOCALE_SDATE: v = "/"; break;
	case LOCALE_STIME: v = ":"; break;
	case LOCALE_IDATE: v = "0"; break;
	case LOCALE_ITIME: v = "0"; break;
	case LOCALE_SSHORTDATE: v = "M/d/yyyy"; break;
	case LOCALE_STIMEFORMAT: v = "h:mm:ss tt"; break;
	case LOCALE_S1159: v = "AM"; break;
	case LOCALE_S2359: v = "PM"; break;
	case LOCALE_ILANGUAGE: snprintf(tmp, sizeof(tmp), "%04x", user_langid()); v = tmp; break;
	case LOCALE_SISO639LANGNAME: v = "en"; break;
	case LOCALE_SISO3166CTRYNAME: v = "US"; break;
	case LOCALE_SENGLANGUAGE: case LOCALE_SLANGUAGE: v = "English"; break;
	case LOCALE_SENGCOUNTRY: case LOCALE_SCOUNTRY: v = "United States"; break;
	default: v = ""; break;
	}
	int n = (int)strlen(v) + 1;
	if(size == 0) return n;
	if(size < n) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
	memcpy(buf, v, n);
	return n;
}

extern "C" BOOL SetLocaleInfoA(LCID lcid, LCTYPE type, LPCSTR data) { (void)lcid; (void)type; (void)data; return TRUE; }

/* ------------------------------------------------------------------------
	processes

	CreateProcessA is how msdos.cpp runs non-DOS programs. On POSIX the
	command's program is resolved through the drive mapping and spawned
	with the requested standard handles.
------------------------------------------------------------------------ */

static std::vector<std::string> split_command_line(const char *cmd)
{
	/* CommandLineToArgvW rules: backslashes before a quote are escapes */
	std::vector<std::string> args;
	const char *p = cmd;
	for(;;) {
		while(*p == ' ' || *p == '\t') p++;
		if(!*p) break;
		std::string a;
		bool inq = false;
		while(*p && (inq || (*p != ' ' && *p != '\t'))) {
			if(*p == '\\') {
				int n = 0;
				while(*p == '\\') { n++; p++; }
				if(*p == '"') {
					a.append(n / 2, '\\');
					if(n % 2) { a += '"'; p++; }
				} else {
					a.append(n, '\\');
				}
			} else if(*p == '"') {
				if(inq && p[1] == '"') { a += '"'; p += 2; }
				else { inq = !inq; p++; }
			} else {
				a += *p++;
			}
		}
		args.push_back(a);
	}
	return args;
}

extern "C" BOOL CreateProcessA(LPCSTR app, LPSTR cmd, LPSECURITY_ATTRIBUTES psa, LPSECURITY_ATTRIBUTES tsa, BOOL inherit, DWORD flags, LPVOID env, LPCSTR dir, LPSTARTUPINFOA si, LPPROCESS_INFORMATION pi)
{
	(void)psa; (void)tsa; (void)inherit; (void)flags; (void)env;
	std::vector<std::string> args = split_command_line(cmd ? cmd : (app ? app : ""));
	if(args.empty()) { SetLastError(ERROR_FILE_NOT_FOUND); return FALSE; }
	std::string prog = app ? app : args[0];
	std::string host;
	if(prog.find('\\') != std::string::npos || (prog.size() > 1 && prog[1] == ':')) {
		if(!w32_path_to_host(prog.c_str(), host)) return FALSE;
		args[0] = host;
	}

	posix_spawn_file_actions_t fa;
	posix_spawn_file_actions_init(&fa);
	if(si && (si->dwFlags & STARTF_USESTDHANDLES)) {
		HANDLE hs[3] = {si->hStdInput, si->hStdOutput, si->hStdError};
		for(int i = 0; i < 3; i++) {
			int fd = w32_fd_from_handle(hs[i]);
			if(fd >= 0 && fd != i) posix_spawn_file_actions_adddup2(&fa, fd, i);
			/* console handles: leave the terminal on 0/1/2 */
		}
	}
	std::string host_dir;
	if(dir && *dir && w32_path_to_host(dir, host_dir)) {
#if defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 29))
		posix_spawn_file_actions_addchdir_np(&fa, host_dir.c_str());
#endif
	}
	std::vector<char *> av;
	for(auto &a : args) av.push_back(&a[0]);
	av.push_back(NULL);
	pid_t pid;
	int r = posix_spawnp(&pid, av[0], &fa, NULL, av.data(), environ);
	posix_spawn_file_actions_destroy(&fa);
	if(r != 0) {
		w32_set_errno_error(r);
		return FALSE;
	}
	w32_process *p = new w32_process();
	p->pid = pid;
	w32_register(p);
	if(pi) {
		pi->hProcess = (HANDLE)p;
		pi->hThread = (HANDLE)w32_register(new w32_dummy());
		pi->dwProcessId = (DWORD)pid;
		pi->dwThreadId = (DWORD)pid;
	}
	return TRUE;
}

extern "C" BOOL GetExitCodeProcess(HANDLE h, LPDWORD code)
{
	w32_process *p = w32_get_as<w32_process>(h, W32_PROCESS);
	if(!p) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
	process_poll(p);
	*code = p->exit_code;
	return TRUE;
}

extern "C" BOOL TerminateProcess(HANDLE h, UINT code)
{
	w32_process *p = w32_get_as<w32_process>(h, W32_PROCESS);
	if(!p) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
	kill(p->pid, SIGTERM);
	(void)code;
	return TRUE;
}

extern "C" HANDLE OpenProcess(DWORD access, BOOL inherit, DWORD pid)
{
	(void)access; (void)inherit; (void)pid;
	SetLastError(ERROR_ACCESS_DENIED);
	return NULL;
}

extern "C" void ExitProcess(UINT code)
{
	w32_console_shutdown();
	exit((int)code);
}

extern "C" int w32_system(const char *cmd)
{
	/* the terminal belongs to the console renderer; hand it back while a
	   host command runs, then take it again */
	w32_console_shutdown();
	if(cmd == NULL) return 1;
	std::vector<std::string> args = split_command_line(cmd);
	std::string line;
	for(size_t i = 0; i < args.size(); i++) {
		std::string a = args[i];
		if(i == 0 && (a.find('\\') != std::string::npos || (a.size() > 1 && a[1] == ':'))) {
			std::string host;
			if(w32_path_to_host(a.c_str(), host)) a = host;
		}
		std::string q = "'";
		for(char c : a) {
			if(c == '\'') q += "'\\''";
			else q += c;
		}
		q += "'";
		if(!line.empty()) line += ' ';
		line += q;
	}
	pid_t pid;
	const char *av[] = {"/bin/sh", "-c", line.c_str(), NULL};
	if(posix_spawn(&pid, "/bin/sh", NULL, NULL, (char *const *)av, environ) != 0) return -1;
	int status;
	while(waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* ------------------------------------------------------------------------
	Windows programs (Win16 NE, Win32/Win64 PE) are run by a host launcher,
	Wine by default. The program, the working directory and redirections
	are DOS paths, resolved through the same drive mapping DOS uses (which
	follows the Wine prefix), so the program sees the same files. Its own
	arguments are passed on as they are: they are DOS paths that Wine
	resolves with the same drives.
------------------------------------------------------------------------ */

static bool find_in_path(const std::string &name, std::string &out)
{
	if(name.find('/') != std::string::npos) {
		if(access(name.c_str(), X_OK) == 0) { out = name; return true; }
		return false;
	}
	const char *path = getenv("PATH");
	std::string p = path ? path : "/usr/local/bin:/usr/bin:/bin";
	size_t a = 0;
	while(a <= p.size()) {
		size_t b = p.find(':', a);
		if(b == std::string::npos) b = p.size();
		std::string dir = p.substr(a, b - a);
		if(dir.empty()) dir = ".";
		std::string f = dir + "/" + name;
		if(access(f.c_str(), X_OK) == 0) { out = f; return true; }
		a = b + 1;
	}
	return false;
}

extern "C" int w32_windows_launcher_available(const char *launcher)
{
	if(launcher == NULL) return 0;
	std::vector<std::string> av = split_command_line(launcher);
	std::string found;
	return !av.empty() && find_in_path(av[0], found);
}

static int open_redirect(const char *dos, int flags)
{
	if(dos == NULL || *dos == '\0') return -1;
	std::string host;
	if(!w32_path_to_host(dos, host)) return -1;
	return open(host.c_str(), flags | O_CLOEXEC, 0644);
}

extern "C" int w32_run_windows_program(const char *launcher, const char *helper, const char *exe, const char *args,
                                       const char *in, const char *out, int append_out, const char *err, int append_err)
{
	std::vector<std::string> av = split_command_line(launcher ? launcher : "");
	if(av.empty()) return -1;
	std::string prog;
	if(!find_in_path(av[0], prog)) return -1;
	/* DOS paths (relative ones too) through the drive mapping; a helper may
	   also be given as a host path */
	auto host_of = [](const char *p, std::string &h) {
		if(strchr(p, '/') != NULL) {
			h = p;
			return true;
		}
		char full[MAX_PATH];
		if(GetFullPathNameA(p, sizeof(full), full, NULL) == 0) return false;
		return w32_path_to_host(full, h);
	};
	std::string h;
	if(helper && *helper) {
		if(!host_of(helper, h)) return -1;
		av.push_back(h);
	}
	if(!host_of(exe, h)) return -1;
	av.push_back(h);
	for(auto &a : split_command_line(args ? args : "")) av.push_back(a);

	posix_spawn_file_actions_t fa;
	posix_spawn_file_actions_init(&fa);
	int fds[3] = {
		open_redirect(in, O_RDONLY),
		open_redirect(out, O_WRONLY | O_CREAT | (append_out ? O_APPEND : O_TRUNC)),
		open_redirect(err, O_WRONLY | O_CREAT | (append_err ? O_APPEND : O_TRUNC)),
	};
	for(int i = 0; i < 3; i++) {
		if(fds[i] >= 0) posix_spawn_file_actions_adddup2(&fa, fds[i], i);
	}
	char cwd[MAX_PATH];
	std::string host_cwd;
	if(GetCurrentDirectoryA(sizeof(cwd), cwd) && w32_path_to_host(cwd, host_cwd)) {
#if defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 29))
		posix_spawn_file_actions_addchdir_np(&fa, host_cwd.c_str());
#endif
	}
	/* the environment of the host, quiet Wine unless asked otherwise */
	std::vector<std::string> env;
	for(char **e = environ; *e; e++) env.push_back(*e);
	if(!getenv("WINEDEBUG")) env.push_back("WINEDEBUG=-all");
	std::vector<char *> ev;
	for(auto &e : env) ev.push_back(&e[0]);
	ev.push_back(NULL);
	std::vector<char *> argv;
	for(auto &a : av) argv.push_back(&a[0]);
	argv.push_back(NULL);

	/* like system(): the child gets the terminal and the keyboard signals */
	posix_spawnattr_t attr;
	posix_spawnattr_init(&attr);
	sigset_t def;
	sigemptyset(&def);
	sigaddset(&def, SIGINT);
	sigaddset(&def, SIGQUIT);
	posix_spawnattr_setsigdefault(&attr, &def);
	posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGDEF);
	struct sigaction ign, old_int, old_quit;
	memset(&ign, 0, sizeof(ign));
	ign.sa_handler = SIG_IGN;
	w32_console_shutdown();	/* taken again at the next console access */
	sigaction(SIGINT, &ign, &old_int);
	sigaction(SIGQUIT, &ign, &old_quit);
	pid_t pid;
	int r = posix_spawn(&pid, prog.c_str(), &fa, &attr, argv.data(), ev.data());
	int code = -1;
	if(r == 0) {
		int status;
		while(waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
		code = WIFEXITED(status) ? WEXITSTATUS(status) : 0xff;
	}
	sigaction(SIGINT, &old_int, NULL);
	sigaction(SIGQUIT, &old_quit, NULL);
	posix_spawnattr_destroy(&attr);
	posix_spawn_file_actions_destroy(&fa);
	for(int i = 0; i < 3; i++) {
		if(fds[i] >= 0) close(fds[i]);
	}
	return code;
}

/* toolhelp: no process enumeration (used only to find a parent console) */
extern "C" HANDLE CreateToolhelp32Snapshot(DWORD flags, DWORD pid) { (void)flags; (void)pid; return w32_register(new w32_dummy()); }
extern "C" BOOL Process32First(HANDLE h, LPPROCESSENTRY32 pe) { (void)h; (void)pe; SetLastError(ERROR_NO_MORE_FILES); return FALSE; }
extern "C" BOOL Process32Next(HANDLE h, LPPROCESSENTRY32 pe) { (void)h; (void)pe; SetLastError(ERROR_NO_MORE_FILES); return FALSE; }
extern "C" DWORD GetModuleFileNameExA(HANDLE proc, HMODULE mod, LPSTR buf, DWORD size) { (void)proc; return GetModuleFileNameA(mod, buf, size); }
