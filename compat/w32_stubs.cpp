/*
	Win32 compatibility layer: subsystems with no POSIX counterpart yet.

	Each fails the way Windows fails when the feature is absent, so
	msdos.cpp takes its existing fallback paths: no registry keys, no
	clipboard, no serial ports, no network drives, no wave output.
	Keyboard/speaker helpers forward to the console.
*/

#include "w32_internal.h"

/* registry */
extern "C" LONG RegOpenKeyExA(HKEY key, LPCSTR sub, DWORD opt, REGSAM sam, PHKEY out)
{
	(void)key; (void)sub; (void)opt; (void)sam;
	if(out) *out = NULL;
	return ERROR_FILE_NOT_FOUND;
}
extern "C" LONG RegCloseKey(HKEY key) { (void)key; return ERROR_SUCCESS; }
extern "C" LONG RegQueryValueExA(HKEY key, LPCSTR name, LPDWORD res, LPDWORD type, LPBYTE data, LPDWORD size)
{
	(void)key; (void)name; (void)res; (void)type; (void)data; (void)size;
	return ERROR_FILE_NOT_FOUND;
}
extern "C" LONG RegEnumValueA(HKEY key, DWORD idx, LPSTR name, LPDWORD name_size, LPDWORD res, LPDWORD type, LPBYTE data, LPDWORD size)
{
	(void)key; (void)idx; (void)name; (void)name_size; (void)res; (void)type; (void)data; (void)size;
	return ERROR_NO_MORE_ITEMS;
}
extern "C" LONG RegEnumKeyExA(HKEY key, DWORD idx, LPSTR name, LPDWORD name_size, LPDWORD res, LPSTR cls, LPDWORD cls_size, LPFILETIME ft)
{
	(void)key; (void)idx; (void)name; (void)name_size; (void)res; (void)cls; (void)cls_size; (void)ft;
	return ERROR_NO_MORE_ITEMS;
}
extern "C" DWORD GetProfileStringA(LPCSTR app, LPCSTR key, LPCSTR def, LPSTR buf, DWORD size)
{
	(void)app; (void)key;
	snprintf(buf, size, "%s", def ? def : "");
	return (DWORD)strlen(buf);
}

/* clipboard: unavailable */
extern "C" BOOL OpenClipboard(HWND h) { (void)h; SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
extern "C" BOOL CloseClipboard(void) { return TRUE; }
extern "C" BOOL EmptyClipboard(void) { return FALSE; }
extern "C" HANDLE GetClipboardData(UINT fmt) { (void)fmt; return NULL; }
extern "C" HANDLE SetClipboardData(UINT fmt, HANDLE h) { (void)fmt; (void)h; return NULL; }
extern "C" BOOL IsClipboardFormatAvailable(UINT fmt) { (void)fmt; return FALSE; }

/* windows and GDI: there is no console window to move or read pixels from */
extern "C" HWND FindWindowA(LPCSTR cls, LPCSTR name) { (void)cls; (void)name; return NULL; }
extern "C" HWND FindWindowW(LPCWSTR cls, LPCWSTR name) { (void)cls; (void)name; return NULL; }
extern "C" HWND GetConsoleWindow(void) { return NULL; }
extern "C" BOOL SetWindowPos(HWND h, HWND after, int x, int y, int cx, int cy, UINT flags)
{
	(void)h; (void)after; (void)x; (void)y; (void)cx; (void)cy; (void)flags;
	return FALSE;
}
extern "C" BOOL GetClientRect(HWND h, LPRECT r) { (void)h; memset(r, 0, sizeof(*r)); return FALSE; }
extern "C" BOOL GetWindowRect(HWND h, LPRECT r) { (void)h; memset(r, 0, sizeof(*r)); return FALSE; }
extern "C" LRESULT SendMessageA(HWND h, UINT msg, WPARAM w, LPARAM l) { (void)h; (void)msg; (void)w; (void)l; return 0; }
extern "C" HDC GetDC(HWND h) { (void)h; return NULL; }
extern "C" int ReleaseDC(HWND h, HDC dc) { (void)h; (void)dc; return 1; }
extern "C" COLORREF GetPixel(HDC dc, int x, int y) { (void)dc; (void)x; (void)y; return CLR_INVALID; }
extern "C" COLORREF SetPixel(HDC dc, int x, int y, COLORREF c) { (void)dc; (void)x; (void)y; (void)c; return CLR_INVALID; }
extern "C" HIMC ImmGetContext(HWND h) { (void)h; return NULL; }
extern "C" BOOL ImmReleaseContext(HWND h, HIMC c) { (void)h; (void)c; return TRUE; }
extern "C" HWND ImmGetDefaultIMEWnd(HWND h) { (void)h; return NULL; }

extern "C" int MessageBoxA(HWND hwnd, LPCSTR text, LPCSTR caption, UINT type)
{
	(void)hwnd; (void)type;
	w32_console_shutdown();
	fprintf(stderr, "%s%s%s\n", caption ? caption : "", caption ? ": " : "", text ? text : "");
	return 1;	/* IDOK */
}

extern "C" void DebugBreak(void) { raise(SIGTRAP); }
extern "C" void OutputDebugStringA(LPCSTR s) { if(getenv("MSDOS_DEBUG")) fputs(s, stderr); }

extern "C" BOOL Beep(DWORD freq, DWORD duration)
{
	(void)freq; (void)duration;
	DWORD n;
	HANDLE h = w32_console_open_out();
	if(h != INVALID_HANDLE_VALUE) WriteConsoleA(h, "\a", 1, &n, NULL);
	return TRUE;
}
extern "C" BOOL MessageBeep(UINT type) { (void)type; return Beep(0, 0); }

/* user32 case helpers (ANSI code page; ASCII for anything else) */
extern "C" LPSTR CharUpperA(LPSTR s)
{
	if(((uintptr_t)s >> 16) == 0) return (LPSTR)(uintptr_t)toupper((int)(uintptr_t)s);
	for(char *p = s; *p; p++) *p = (char)toupper((unsigned char)*p);
	return s;
}
extern "C" LPSTR CharLowerA(LPSTR s)
{
	if(((uintptr_t)s >> 16) == 0) return (LPSTR)(uintptr_t)tolower((int)(uintptr_t)s);
	for(char *p = s; *p; p++) *p = (char)tolower((unsigned char)*p);
	return s;
}
extern "C" DWORD CharUpperBuffA(LPSTR s, DWORD len)
{
	for(DWORD i = 0; i < len; i++) s[i] = (char)toupper((unsigned char)s[i]);
	return len;
}
extern "C" DWORD CharLowerBuffA(LPSTR s, DWORD len)
{
	for(DWORD i = 0; i < len; i++) s[i] = (char)tolower((unsigned char)s[i]);
	return len;
}
extern "C" DWORD CharUpperBuffW(LPWSTR s, DWORD len)
{
	for(DWORD i = 0; i < len; i++) s[i] = w16_towupper(s[i]);
	return len;
}

/* winmm wave output: no audio device yet (DOS sound comes later via SDL) */
extern "C" MMRESULT waveOutOpen(HWAVEOUT *h, UINT dev, LPCWAVEFORMATEX fmt, DWORD_PTR cb, DWORD_PTR inst, DWORD flags)
{
	(void)dev; (void)fmt; (void)cb; (void)inst; (void)flags;
	if(h) *h = NULL;
	return 2;	/* MMSYSERR_BADDEVICEID */
}
extern "C" MMRESULT waveOutClose(HWAVEOUT h) { (void)h; return MMSYSERR_NOERROR; }
extern "C" MMRESULT waveOutPrepareHeader(HWAVEOUT h, LPWAVEHDR hdr, UINT size) { (void)h; (void)size; hdr->dwFlags |= WHDR_PREPARED; return MMSYSERR_NOERROR; }
extern "C" MMRESULT waveOutUnprepareHeader(HWAVEOUT h, LPWAVEHDR hdr, UINT size) { (void)h; (void)size; hdr->dwFlags &= ~WHDR_PREPARED; return MMSYSERR_NOERROR; }
extern "C" MMRESULT waveOutWrite(HWAVEOUT h, LPWAVEHDR hdr, UINT size) { (void)h; (void)size; hdr->dwFlags |= WHDR_DONE; return MMSYSERR_NOERROR; }
extern "C" MMRESULT waveOutReset(HWAVEOUT h) { (void)h; return MMSYSERR_NOERROR; }

/* network drives */
extern "C" DWORD WNetGetConnectionA(LPCSTR local, LPSTR remote, LPDWORD size)
{
	(void)local; (void)remote; (void)size;
	return ERROR_NOT_CONNECTED;
}
extern "C" DWORD WNetAddConnection2A(LPNETRESOURCEA nr, LPCSTR pass, LPCSTR user, DWORD flags)
{
	(void)nr; (void)pass; (void)user; (void)flags;
	return ERROR_NOT_SUPPORTED;
}
extern "C" DWORD WNetCancelConnection2A(LPCSTR name, DWORD flags, BOOL force)
{
	(void)name; (void)flags; (void)force;
	return ERROR_NOT_CONNECTED;
}

/* serial ports (SUPPORT_UART is off on POSIX for now) */
extern "C" BOOL GetCommState(HANDLE h, LPDCB dcb) { (void)h; (void)dcb; SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
extern "C" BOOL SetCommState(HANDLE h, LPDCB dcb) { (void)h; (void)dcb; SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
extern "C" BOOL GetCommProperties(HANDLE h, LPCOMMPROP p) { (void)h; (void)p; SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
extern "C" BOOL GetCommModemStatus(HANDLE h, LPDWORD s) { (void)h; if(s) *s = 0; SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
extern "C" BOOL ClearCommError(HANDLE h, LPDWORD e, LPCOMSTAT s) { (void)h; if(e) *e = 0; if(s) memset(s, 0, sizeof(*s)); SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
extern "C" BOOL EscapeCommFunction(HANDLE h, DWORD f) { (void)h; (void)f; SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
extern "C" BOOL SetCommTimeouts(HANDLE h, LPCOMMTIMEOUTS t) { (void)h; (void)t; return FALSE; }
extern "C" BOOL PurgeComm(HANDLE h, DWORD f) { (void)h; (void)f; return FALSE; }
extern "C" BOOL SetupComm(HANDLE h, DWORD i, DWORD o) { (void)h; (void)i; (void)o; return FALSE; }

extern "C" const GUID GUID_DEVINTERFACE_COMPORT = {0x86e0d1e0, 0x8089, 0x11d0, {0x9c, 0xe4, 0x08, 0x00, 0x3e, 0x30, 0x1f, 0x73}};
extern "C" HDEVINFO SetupDiGetClassDevsA(const GUID *guid, LPCSTR en, HWND parent, DWORD flags)
{
	(void)guid; (void)en; (void)parent; (void)flags;
	return INVALID_HANDLE_VALUE;
}
extern "C" BOOL SetupDiEnumDeviceInfo(HDEVINFO h, DWORD idx, PSP_DEVINFO_DATA d) { (void)h; (void)idx; (void)d; SetLastError(ERROR_NO_MORE_ITEMS); return FALSE; }
extern "C" HKEY SetupDiOpenDevRegKey(HDEVINFO h, PSP_DEVINFO_DATA d, DWORD scope, DWORD prof, DWORD kt, REGSAM sam)
{
	(void)h; (void)d; (void)scope; (void)prof; (void)kt; (void)sam;
	return (HKEY)INVALID_HANDLE_VALUE;
}
extern "C" BOOL SetupDiDestroyDeviceInfoList(HDEVINFO h) { (void)h; return TRUE; }

/* sockets: the debugger's telnet server is the only user */
extern "C" int WSAStartup(WORD ver, LPWSADATA data) { (void)ver; if(data) memset(data, 0, sizeof(*data)); return 0; }
extern "C" int WSACleanup(void) { return 0; }
extern "C" int WSAGetLastError(void) { return errno; }
