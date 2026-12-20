/*
	Win32 compatibility layer for building MS-DOS Player on POSIX hosts.

	This header stands in for <windows.h> and the MSVCRT headers on
	non-Windows systems. It only covers the subset of the API that
	msdos.cpp actually uses; anything that has no sensible POSIX
	equivalent is declared here and implemented as a stub that fails
	the same way Windows would for a missing feature.

	Build with -fshort-wchar so WCHAR/wchar_t is 16-bit like Win32.
	Wide-string helpers are redirected to our own implementations
	because glibc's assume a 32-bit wchar_t.
*/

#ifndef WIN32COMPAT_H
#define WIN32COMPAT_H

#ifdef _WIN32
#error "win32compat.h is only for non-Windows builds"
#endif

#ifndef __SIZEOF_WCHAR_T__
#error "unknown wchar_t size"
#elif __SIZEOF_WCHAR_T__ != 2
#error "build with -fshort-wchar (Win32 WCHAR is 16-bit)"
#endif

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <pthread.h>
#include <signal.h>
#ifdef __cplusplus
/* pull in the C++ library before min/max become macros, as MinGW's windows.h users must */
#include <cmath>
#include <cstdlib>
#include <algorithm>
#include <limits>
#include <memory>
#include <string>
#include <new>
#endif

/* ------------------------------------------------------------------------
	basic types
------------------------------------------------------------------------ */

#define WINAPI
#define APIENTRY
#define CALLBACK
#define WINAPIV
#undef __stdcall
#define __stdcall
#undef __cdecl
#define __cdecl
#undef _cdecl
#define _cdecl
#undef __fastcall
#define __fastcall
#undef __declspec
#define __declspec(x)
#define __forceinline inline __attribute__((always_inline))
#define FAR
#define NEAR
#define far
#define near
#define CONST const
#define VOID void
#define IN
#define OUT
#define OPTIONAL

#define __int64 long long
#define __int32 int
#define __int16 short
#define __int8 char

/* basetsd.h-style fixed-width types; #defined to themselves so that
   common.h's "#ifndef UINT64" fallbacks are skipped and these match
   <stdint.h> exactly (on LP64, long long != int64_t for C++ references) */
typedef uint64_t UINT64;
typedef int64_t INT64;
typedef int64_t SINT64;
#define UINT64 UINT64
#define INT64 INT64
#define SINT64 SINT64

typedef int BOOL;
typedef unsigned char BYTE;
typedef unsigned char BOOLEAN;
typedef unsigned char UCHAR;
typedef char CHAR;
typedef char CCHAR;
typedef short SHORT;
typedef unsigned short USHORT;
typedef unsigned short WORD;
typedef unsigned short ATOM;
typedef int INT;
typedef unsigned int UINT;
typedef int32_t LONG;
typedef uint32_t ULONG;
typedef uint32_t DWORD;
typedef int64_t LONGLONG;
typedef uint64_t ULONGLONG;
typedef uint64_t DWORDLONG;
typedef uint64_t DWORD64;
typedef float FLOAT;
typedef intptr_t INT_PTR;
typedef uintptr_t UINT_PTR;
typedef intptr_t LONG_PTR;
typedef uintptr_t ULONG_PTR;
typedef uintptr_t DWORD_PTR;
typedef uintptr_t SIZE_T;
typedef intptr_t SSIZE_T;
typedef ULONG_PTR *PULONG_PTR;
typedef DWORD_PTR *PDWORD_PTR;
typedef LONG_PTR LRESULT;
typedef UINT_PTR WPARAM;
typedef LONG_PTR LPARAM;
typedef LONG HRESULT;
typedef LONG NTSTATUS;
typedef DWORD LCID;
typedef WORD LANGID;
typedef DWORD LCTYPE;
typedef DWORD COLORREF;
typedef DWORD ACCESS_MASK;
typedef DWORD REGSAM;
typedef int errno_t;
typedef size_t rsize_t;

typedef wchar_t WCHAR;
typedef char TCHAR;	/* ANSI build, like the Windows makefiles */
typedef unsigned char _TUCHAR;

typedef void *PVOID, *LPVOID;
typedef const void *LPCVOID, *PCVOID;
typedef BOOL *PBOOL, *LPBOOL;
typedef BYTE *PBYTE, *LPBYTE;
typedef CHAR *PCHAR, *LPCH, *PCH, *LPSTR, *PSTR, *NPSTR;
typedef const CHAR *LPCCH, *PCCH, *LPCSTR, *PCSTR;
typedef WCHAR *PWCHAR, *LPWCH, *PWCH, *LPWSTR, *PWSTR, *NWPSTR;
typedef const WCHAR *LPCWCH, *PCWCH, *LPCWSTR, *PCWSTR;
typedef TCHAR *LPTSTR, *PTSTR;
typedef const TCHAR *LPCTSTR, *PCTSTR;
typedef SHORT *PSHORT;
typedef USHORT *PUSHORT;
typedef WORD *PWORD, *LPWORD;
typedef INT *PINT, *LPINT;
typedef UINT *PUINT, *LPUINT;
typedef LONG *PLONG, *LPLONG;
typedef ULONG *PULONG;
typedef DWORD *PDWORD, *LPDWORD;
typedef LONGLONG *PLONGLONG;
typedef ULONGLONG *PULONGLONG;
typedef SIZE_T *PSIZE_T;

typedef void *HANDLE;
typedef HANDLE *PHANDLE, *LPHANDLE;
typedef HANDLE HMODULE, HINSTANCE, HWND, HDC, HKEY, HGLOBAL, HLOCAL, HICON,
	HMENU, HBRUSH, HPEN, HFONT, HBITMAP, HGDIOBJ, HRGN, HPALETTE, HCURSOR,
	HRSRC, HWAVEOUT, HDEVINFO, HIMC, HKL, HDROP, HMONITOR;
typedef HKEY *PHKEY;
typedef intptr_t (*FARPROC)();
typedef intptr_t (*PROC)();
typedef unsigned int SOCKET;

typedef union _LARGE_INTEGER {
	struct { DWORD LowPart; LONG HighPart; };
	struct { DWORD LowPart; LONG HighPart; } u;
	LONGLONG QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER;

typedef union _ULARGE_INTEGER {
	struct { DWORD LowPart; DWORD HighPart; };
	struct { DWORD LowPart; DWORD HighPart; } u;
	ULONGLONG QuadPart;
} ULARGE_INTEGER, *PULARGE_INTEGER;

typedef struct _GUID {
	DWORD Data1; WORD Data2; WORD Data3; BYTE Data4[8];
} GUID, *LPGUID;
typedef const GUID *LPCGUID;
#define REFGUID const GUID &

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif
#ifndef NULL
#define NULL 0
#endif

#define INVALID_HANDLE_VALUE ((HANDLE)(LONG_PTR)-1)
#define MAX_PATH 260
#define _MAX_PATH 260
#define _MAX_DRIVE 3
#define _MAX_DIR 256
#define _MAX_FNAME 256
#define _MAX_EXT 256
#define MAXPNAMELEN 32
#define LF_FACESIZE 32
#define INFINITE 0xFFFFFFFF
#define WAIT_OBJECT_0 0
#define WAIT_TIMEOUT 258
#define WAIT_FAILED 0xFFFFFFFF
#define STILL_ACTIVE 259

#define LOBYTE(w) ((BYTE)(((DWORD_PTR)(w)) & 0xff))
#define HIBYTE(w) ((BYTE)((((DWORD_PTR)(w)) >> 8) & 0xff))
#define LOWORD(l) ((WORD)(((DWORD_PTR)(l)) & 0xffff))
#define HIWORD(l) ((WORD)((((DWORD_PTR)(l)) >> 16) & 0xffff))
#define MAKEWORD(a, b) ((WORD)(((BYTE)(((DWORD_PTR)(a)) & 0xff)) | ((WORD)((BYTE)(((DWORD_PTR)(b)) & 0xff))) << 8))
#define MAKELONG(a, b) ((LONG)(((WORD)(((DWORD_PTR)(a)) & 0xffff)) | ((DWORD)((WORD)(((DWORD_PTR)(b)) & 0xffff))) << 16))
#define RGB(r,g,b) ((COLORREF)(((BYTE)(r)|((WORD)((BYTE)(g))<<8))|(((DWORD)(BYTE)(b))<<16)))

/* min/max: msdos.cpp defines its own (as it must with MinGW's windows.h) */
#ifndef __cplusplus
#define min(a,b) (((a) < (b)) ? (a) : (b))
#define max(a,b) (((a) > (b)) ? (a) : (b))
#endif

#define ZeroMemory(p, n) memset((p), 0, (n))
#define FillMemory(p, n, c) memset((p), (c), (n))
#define CopyMemory(d, s, n) memcpy((d), (s), (n))
#define MoveMemory(d, s, n) memmove((d), (s), (n))
#define UNREFERENCED_PARAMETER(p) (void)(p)
#define _countof(a) (sizeof(a) / sizeof((a)[0]))
#define ARRAYSIZE(a) _countof(a)

#define MAKELANGID(p, s) ((((WORD)(s)) << 10) | (WORD)(p))
#define PRIMARYLANGID(lgid) ((WORD)(lgid) & 0x3ff)
#define SUBLANGID(lgid) ((WORD)(lgid) >> 10)
#define MAKELCID(lgid, srtid) ((DWORD)((((DWORD)((WORD)(srtid))) << 16) | ((DWORD)((WORD)(lgid)))))
#define SORT_DEFAULT 0
#define LANG_NEUTRAL 0x00
#define LANG_ENGLISH 0x09
#define LANG_JAPANESE 0x11
#define LANG_KOREAN 0x12
#define LANG_CHINESE 0x04
#define SUBLANG_DEFAULT 0x01
#define SUBLANG_NEUTRAL 0x00
#define SUBLANG_ENGLISH_US 0x01
#define LOCALE_USER_DEFAULT 0x0400
#define LOCALE_SYSTEM_DEFAULT 0x0800

/* ------------------------------------------------------------------------
	errors
------------------------------------------------------------------------ */

#define ERROR_SUCCESS                0L
#define NO_ERROR                     0L
#define ERROR_INVALID_FUNCTION       1L
#define ERROR_FILE_NOT_FOUND         2L
#define ERROR_PATH_NOT_FOUND         3L
#define ERROR_TOO_MANY_OPEN_FILES    4L
#define ERROR_ACCESS_DENIED          5L
#define ERROR_INVALID_HANDLE         6L
#define ERROR_ARENA_TRASHED          7L
#define ERROR_NOT_ENOUGH_MEMORY      8L
#define ERROR_INVALID_BLOCK          9L
#define ERROR_BAD_ENVIRONMENT        10L
#define ERROR_BAD_FORMAT             11L
#define ERROR_INVALID_ACCESS         12L
#define ERROR_INVALID_DATA           13L
#define ERROR_OUTOFMEMORY            14L
#define ERROR_INVALID_DRIVE          15L
#define ERROR_CURRENT_DIRECTORY      16L
#define ERROR_NOT_SAME_DEVICE        17L
#define ERROR_NO_MORE_FILES          18L
#define ERROR_WRITE_PROTECT          19L
#define ERROR_BAD_UNIT               20L
#define ERROR_NOT_READY              21L
#define ERROR_BAD_COMMAND            22L
#define ERROR_CRC                    23L
#define ERROR_BAD_LENGTH             24L
#define ERROR_SEEK                   25L
#define ERROR_NOT_DOS_DISK           26L
#define ERROR_SECTOR_NOT_FOUND       27L
#define ERROR_OUT_OF_PAPER           28L
#define ERROR_WRITE_FAULT            29L
#define ERROR_READ_FAULT             30L
#define ERROR_GEN_FAILURE            31L
#define ERROR_SHARING_VIOLATION      32L
#define ERROR_LOCK_VIOLATION         33L
#define ERROR_WRONG_DISK             34L
#define ERROR_SHARING_BUFFER_EXCEEDED 36L
#define ERROR_HANDLE_EOF             38L
#define ERROR_HANDLE_DISK_FULL       39L
#define ERROR_NOT_SUPPORTED          50L
#define ERROR_BAD_NETPATH            53L
#define ERROR_NETWORK_ACCESS_DENIED  65L
#define ERROR_BAD_NET_NAME           67L
#define ERROR_FILE_EXISTS            80L
#define ERROR_CANNOT_MAKE            82L
#define ERROR_FAIL_I24               83L
#define ERROR_INVALID_PARAMETER      87L
#define ERROR_NET_WRITE_FAULT        88L
#define ERROR_DRIVE_LOCKED           108L
#define ERROR_BROKEN_PIPE            109L
#define ERROR_OPEN_FAILED            110L
#define ERROR_BUFFER_OVERFLOW        111L
#define ERROR_DISK_FULL              112L
#define ERROR_INSUFFICIENT_BUFFER    122L
#define ERROR_INVALID_NAME           123L
#define ERROR_INVALID_LEVEL          124L
#define ERROR_MOD_NOT_FOUND          126L
#define ERROR_PROC_NOT_FOUND         127L
#define ERROR_NEGATIVE_SEEK          131L
#define ERROR_SEEK_ON_DEVICE         132L
#define ERROR_DIR_NOT_EMPTY          145L
#define ERROR_BUSY                   170L
#define ERROR_BAD_PATHNAME           161L
#define ERROR_ALREADY_EXISTS         183L
#define ERROR_FILENAME_EXCED_RANGE   206L
#define ERROR_BAD_EXE_FORMAT         193L
#define ERROR_MORE_DATA              234L
#define ERROR_NO_MORE_ITEMS          259L
#define ERROR_DIRECTORY              267L
#define ERROR_NOT_OWNER              288L
#define ERROR_INVALID_FLAGS          1004L
#define ERROR_NOACCESS               998L
#define ERROR_DEVICE_NOT_CONNECTED   1167L
#define ERROR_NOT_FOUND              1168L
#define ERROR_NO_UNICODE_TRANSLATION 1113L
#define ERROR_CALL_NOT_IMPLEMENTED   120L
#define ERROR_NOT_CONNECTED          2250L
#define ERROR_DIRECTORY_NOT_SUPPORTED 336L

#define S_OK ((HRESULT)0)
#define E_FAIL ((HRESULT)0x80004005L)
#define SUCCEEDED(hr) (((HRESULT)(hr)) >= 0)
#define FAILED(hr) (((HRESULT)(hr)) < 0)

/* ------------------------------------------------------------------------
	files
------------------------------------------------------------------------ */

#define GENERIC_READ     0x80000000
#define GENERIC_WRITE    0x40000000
#define GENERIC_EXECUTE  0x20000000
#define GENERIC_ALL      0x10000000
#define FILE_READ_DATA   0x0001
#define FILE_WRITE_DATA  0x0002
#define FILE_APPEND_DATA 0x0004
#define FILE_READ_ATTRIBUTES  0x0080
#define FILE_WRITE_ATTRIBUTES 0x0100
#define SYNCHRONIZE      0x00100000
#define FILE_SHARE_READ   0x00000001
#define FILE_SHARE_WRITE  0x00000002
#define FILE_SHARE_DELETE 0x00000004
#define CREATE_NEW        1
#define CREATE_ALWAYS     2
#define OPEN_EXISTING     3
#define OPEN_ALWAYS       4
#define TRUNCATE_EXISTING 5
#define INVALID_FILE_SIZE ((DWORD)0xFFFFFFFF)
#define INVALID_SET_FILE_POINTER ((DWORD)-1)
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#define FILE_BEGIN   0
#define FILE_CURRENT 1
#define FILE_END     2

#define FILE_ATTRIBUTE_READONLY            0x00000001
#define FILE_ATTRIBUTE_HIDDEN              0x00000002
#define FILE_ATTRIBUTE_SYSTEM              0x00000004
#define FILE_ATTRIBUTE_DIRECTORY           0x00000010
#define FILE_ATTRIBUTE_ARCHIVE             0x00000020
#define FILE_ATTRIBUTE_DEVICE              0x00000040
#define FILE_ATTRIBUTE_NORMAL              0x00000080
#define FILE_ATTRIBUTE_TEMPORARY           0x00000100
#define FILE_ATTRIBUTE_SPARSE_FILE         0x00000200
#define FILE_ATTRIBUTE_REPARSE_POINT       0x00000400
#define FILE_ATTRIBUTE_COMPRESSED          0x00000800
#define FILE_ATTRIBUTE_OFFLINE             0x00001000
#define FILE_ATTRIBUTE_NOT_CONTENT_INDEXED 0x00002000
#define FILE_ATTRIBUTE_ENCRYPTED           0x00004000
#define FILE_FLAG_WRITE_THROUGH       0x80000000
#define FILE_FLAG_OVERLAPPED          0x40000000
#define FILE_FLAG_NO_BUFFERING        0x20000000
#define FILE_FLAG_RANDOM_ACCESS       0x10000000
#define FILE_FLAG_SEQUENTIAL_SCAN     0x08000000
#define FILE_FLAG_DELETE_ON_CLOSE     0x04000000
#define FILE_FLAG_BACKUP_SEMANTICS    0x02000000

#define FILE_TYPE_UNKNOWN 0x0000
#define FILE_TYPE_DISK    0x0001
#define FILE_TYPE_CHAR    0x0002
#define FILE_TYPE_PIPE    0x0003

#define DRIVE_UNKNOWN     0
#define DRIVE_NO_ROOT_DIR 1
#define DRIVE_REMOVABLE   2
#define DRIVE_FIXED       3
#define DRIVE_REMOTE      4
#define DRIVE_CDROM       5
#define DRIVE_RAMDISK     6

#define FILE_CASE_SENSITIVE_SEARCH  0x00000001
#define FILE_CASE_PRESERVED_NAMES   0x00000002
#define FILE_UNICODE_ON_DISK        0x00000004
#define FILE_PERSISTENT_ACLS        0x00000008
#define FILE_SUPPORTS_LONG_NAMES    0x00004000 /* not a real Win32 flag; FS_ names below */
#define FS_CASE_SENSITIVE           FILE_CASE_SENSITIVE_SEARCH
#define FS_CASE_IS_PRESERVED        FILE_CASE_PRESERVED_NAMES
#define FS_UNICODE_STORED_ON_DISK   FILE_UNICODE_ON_DISK
#define FILE_VOLUME_IS_COMPRESSED   0x00008000

#define MOVEFILE_REPLACE_EXISTING 0x00000001
#define MOVEFILE_COPY_ALLOWED     0x00000002

#define HANDLE_FLAG_INHERIT 0x00000001
#define HANDLE_FLAG_PROTECT_FROM_CLOSE 0x00000002

#define SEM_FAILCRITICALERRORS 0x0001
#define SEM_NOGPFAULTERRORBOX 0x0002
#define SEM_NOOPENFILEERRORBOX 0x8000

typedef struct _FILETIME {
	DWORD dwLowDateTime;
	DWORD dwHighDateTime;
} FILETIME, *PFILETIME, *LPFILETIME;

typedef struct _SYSTEMTIME {
	WORD wYear;
	WORD wMonth;
	WORD wDayOfWeek;
	WORD wDay;
	WORD wHour;
	WORD wMinute;
	WORD wSecond;
	WORD wMilliseconds;
} SYSTEMTIME, *PSYSTEMTIME, *LPSYSTEMTIME;

typedef struct _TIME_ZONE_INFORMATION {
	LONG Bias;
	WCHAR StandardName[32];
	SYSTEMTIME StandardDate;
	LONG StandardBias;
	WCHAR DaylightName[32];
	SYSTEMTIME DaylightDate;
	LONG DaylightBias;
} TIME_ZONE_INFORMATION, *PTIME_ZONE_INFORMATION, *LPTIME_ZONE_INFORMATION;
#define TIME_ZONE_ID_UNKNOWN 0
#define TIME_ZONE_ID_STANDARD 1
#define TIME_ZONE_ID_DAYLIGHT 2
#define TIME_ZONE_ID_INVALID 0xFFFFFFFF

typedef struct _WIN32_FIND_DATAA {
	DWORD dwFileAttributes;
	FILETIME ftCreationTime;
	FILETIME ftLastAccessTime;
	FILETIME ftLastWriteTime;
	DWORD nFileSizeHigh;
	DWORD nFileSizeLow;
	DWORD dwReserved0;
	DWORD dwReserved1;
	CHAR cFileName[MAX_PATH];
	CHAR cAlternateFileName[14];
} WIN32_FIND_DATAA, *PWIN32_FIND_DATAA, *LPWIN32_FIND_DATAA;

typedef struct _WIN32_FIND_DATAW {
	DWORD dwFileAttributes;
	FILETIME ftCreationTime;
	FILETIME ftLastAccessTime;
	FILETIME ftLastWriteTime;
	DWORD nFileSizeHigh;
	DWORD nFileSizeLow;
	DWORD dwReserved0;
	DWORD dwReserved1;
	WCHAR cFileName[MAX_PATH];
	WCHAR cAlternateFileName[14];
} WIN32_FIND_DATAW, *PWIN32_FIND_DATAW, *LPWIN32_FIND_DATAW;

typedef WIN32_FIND_DATAA WIN32_FIND_DATA;
typedef LPWIN32_FIND_DATAA LPWIN32_FIND_DATA;

typedef struct _BY_HANDLE_FILE_INFORMATION {
	DWORD dwFileAttributes;
	FILETIME ftCreationTime;
	FILETIME ftLastAccessTime;
	FILETIME ftLastWriteTime;
	DWORD dwVolumeSerialNumber;
	DWORD nFileSizeHigh;
	DWORD nFileSizeLow;
	DWORD nNumberOfLinks;
	DWORD nFileIndexHigh;
	DWORD nFileIndexLow;
} BY_HANDLE_FILE_INFORMATION, *PBY_HANDLE_FILE_INFORMATION, *LPBY_HANDLE_FILE_INFORMATION;

typedef struct _SECURITY_ATTRIBUTES {
	DWORD nLength;
	LPVOID lpSecurityDescriptor;
	BOOL bInheritHandle;
} SECURITY_ATTRIBUTES, *PSECURITY_ATTRIBUTES, *LPSECURITY_ATTRIBUTES;

typedef struct _OVERLAPPED {
	ULONG_PTR Internal;
	ULONG_PTR InternalHigh;
	DWORD Offset;
	DWORD OffsetHigh;
	HANDLE hEvent;
} OVERLAPPED, *LPOVERLAPPED;

#ifdef __cplusplus
extern "C" {
#endif

DWORD GetLastError(void);
void SetLastError(DWORD err);
DWORD win32_error_from_errno(int e);

HANDLE CreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE templ);
HANDLE CreateFileW(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE templ);
BOOL CloseHandle(HANDLE h);
BOOL ReadFile(HANDLE h, LPVOID buf, DWORD len, LPDWORD read, LPOVERLAPPED ov);
BOOL WriteFile(HANDLE h, LPCVOID buf, DWORD len, LPDWORD written, LPOVERLAPPED ov);
DWORD SetFilePointer(HANDLE h, LONG dist, PLONG dist_high, DWORD method);
BOOL SetEndOfFile(HANDLE h);
DWORD GetFileSize(HANDLE h, LPDWORD high);
DWORD GetFileType(HANDLE h);
BOOL GetFileTime(HANDLE h, LPFILETIME c, LPFILETIME a, LPFILETIME w);
BOOL SetFileTime(HANDLE h, const FILETIME *c, const FILETIME *a, const FILETIME *w);
BOOL GetFileInformationByHandle(HANDLE h, LPBY_HANDLE_FILE_INFORMATION info);
BOOL FlushFileBuffers(HANDLE h);
BOOL LockFile(HANDLE h, DWORD off_lo, DWORD off_hi, DWORD len_lo, DWORD len_hi);
BOOL UnlockFile(HANDLE h, DWORD off_lo, DWORD off_hi, DWORD len_lo, DWORD len_hi);
BOOL SetHandleInformation(HANDLE h, DWORD mask, DWORD flags);
BOOL DuplicateHandle(HANDLE sp, HANDLE h, HANDLE tp, LPHANDLE out, DWORD access, BOOL inherit, DWORD options);
BOOL CreatePipe(PHANDLE rd, PHANDLE wr, LPSECURITY_ATTRIBUTES sa, DWORD size);
BOOL PeekNamedPipe(HANDLE h, LPVOID buf, DWORD size, LPDWORD read, LPDWORD avail, LPDWORD left);
BOOL DeviceIoControl(HANDLE h, DWORD code, LPVOID in, DWORD in_size, LPVOID out, DWORD out_size, LPDWORD returned, LPOVERLAPPED ov);

DWORD GetFileAttributesA(LPCSTR name);
DWORD GetFileAttributesW(LPCWSTR name);
BOOL SetFileAttributesA(LPCSTR name, DWORD attr);
BOOL SetFileAttributesW(LPCWSTR name, DWORD attr);
BOOL DeleteFileA(LPCSTR name);
BOOL DeleteFileW(LPCWSTR name);
BOOL MoveFileA(LPCSTR from, LPCSTR to);
BOOL MoveFileExA(LPCSTR from, LPCSTR to, DWORD flags);
BOOL CopyFileA(LPCSTR from, LPCSTR to, BOOL fail_if_exists);
BOOL CreateDirectoryA(LPCSTR name, LPSECURITY_ATTRIBUTES sa);
BOOL RemoveDirectoryA(LPCSTR name);
BOOL SetCurrentDirectoryA(LPCSTR name);
DWORD GetCurrentDirectoryA(DWORD size, LPSTR buf);
DWORD GetCurrentDirectoryW(DWORD size, LPWSTR buf);

HANDLE FindFirstFileA(LPCSTR pattern, LPWIN32_FIND_DATAA data);
BOOL FindNextFileA(HANDLE h, LPWIN32_FIND_DATAA data);
HANDLE FindFirstFileW(LPCWSTR pattern, LPWIN32_FIND_DATAW data);
BOOL FindNextFileW(HANDLE h, LPWIN32_FIND_DATAW data);
BOOL FindClose(HANDLE h);

DWORD GetFullPathNameA(LPCSTR name, DWORD size, LPSTR buf, LPSTR *file_part);
DWORD GetFullPathNameW(LPCWSTR name, DWORD size, LPWSTR buf, LPWSTR *file_part);
DWORD GetShortPathNameA(LPCSTR name, LPSTR buf, DWORD size);
DWORD GetShortPathNameW(LPCWSTR name, LPWSTR buf, DWORD size);
DWORD GetLongPathNameA(LPCSTR name, LPSTR buf, DWORD size);
DWORD GetLongPathNameW(LPCWSTR name, LPWSTR buf, DWORD size);
BOOL GetVolumePathNameA(LPCSTR name, LPSTR buf, DWORD size);
BOOL GetVolumePathNameW(LPCWSTR name, LPWSTR buf, DWORD size);
DWORD GetTempPathA(DWORD size, LPSTR buf);
DWORD GetTempPathW(DWORD size, LPWSTR buf);
UINT GetTempFileNameA(LPCSTR path, LPCSTR prefix, UINT unique, LPSTR buf);
UINT GetTempFileNameW(LPCWSTR path, LPCWSTR prefix, UINT unique, LPWSTR buf);
UINT GetDriveTypeA(LPCSTR root);
DWORD GetLogicalDrives(void);
BOOL GetDiskFreeSpaceA(LPCSTR root, LPDWORD spc, LPDWORD bps, LPDWORD free, LPDWORD total);
BOOL GetDiskFreeSpaceExA(LPCSTR root, PULARGE_INTEGER avail, PULARGE_INTEGER total, PULARGE_INTEGER free);
BOOL GetVolumeInformationA(LPCSTR root, LPSTR label, DWORD label_size, LPDWORD serial, LPDWORD max_comp, LPDWORD flags, LPSTR fs, DWORD fs_size);
DWORD QueryDosDeviceA(LPCSTR dev, LPSTR buf, DWORD size);
BOOL DefineDosDeviceA(DWORD flags, LPCSTR dev, LPCSTR target);
#define DDD_RAW_TARGET_PATH 0x00000001
#define DDD_REMOVE_DEFINITION 0x00000002
#define DDD_EXACT_MATCH_ON_REMOVE 0x00000004
#define DDD_NO_BROADCAST_SYSTEM 0x00000008
UINT GetSystemDirectoryA(LPSTR buf, UINT size);
UINT GetWindowsDirectoryA(LPSTR buf, UINT size);
UINT SetErrorMode(UINT mode);
void SetFileApisToOEM(void);
void SetFileApisToANSI(void);
BOOL AreFileApisANSI(void);

BOOL FileTimeToLocalFileTime(const FILETIME *ft, LPFILETIME lft);
BOOL LocalFileTimeToFileTime(const FILETIME *lft, LPFILETIME ft);
BOOL FileTimeToSystemTime(const FILETIME *ft, LPSYSTEMTIME st);
BOOL SystemTimeToFileTime(const SYSTEMTIME *st, LPFILETIME ft);
BOOL FileTimeToDosDateTime(const FILETIME *ft, LPWORD date, LPWORD time);
BOOL DosDateTimeToFileTime(WORD date, WORD time, LPFILETIME ft);
void GetSystemTimeAsFileTime(LPFILETIME ft);
void GetLocalTime(LPSYSTEMTIME st);
void GetSystemTime(LPSYSTEMTIME st);
BOOL SetLocalTime(const SYSTEMTIME *st);
DWORD GetTimeZoneInformation(LPTIME_ZONE_INFORMATION tz);
DWORD GetTickCount(void);
ULONGLONG GetTickCount64(void);
BOOL QueryPerformanceCounter(LARGE_INTEGER *c);
BOOL QueryPerformanceFrequency(LARGE_INTEGER *f);
DWORD timeGetTime(void);
UINT timeBeginPeriod(UINT p);
UINT timeEndPeriod(UINT p);

/* ------------------------------------------------------------------------
	process / threads / sync
------------------------------------------------------------------------ */

typedef struct _CRITICAL_SECTION {
	pthread_mutex_t mutex;
	int initialized;
} CRITICAL_SECTION, *PCRITICAL_SECTION, *LPCRITICAL_SECTION;

void InitializeCriticalSection(LPCRITICAL_SECTION cs);
BOOL InitializeCriticalSectionAndSpinCount(LPCRITICAL_SECTION cs, DWORD spin);
void DeleteCriticalSection(LPCRITICAL_SECTION cs);
void EnterCriticalSection(LPCRITICAL_SECTION cs);
void LeaveCriticalSection(LPCRITICAL_SECTION cs);
BOOL TryEnterCriticalSection(LPCRITICAL_SECTION cs);

typedef DWORD (WINAPI *LPTHREAD_START_ROUTINE)(LPVOID);
HANDLE CreateThread(LPSECURITY_ATTRIBUTES sa, SIZE_T stack, LPTHREAD_START_ROUTINE fn, LPVOID arg, DWORD flags, LPDWORD tid);
HANDLE CreateEventA(LPSECURITY_ATTRIBUTES sa, BOOL manual, BOOL initial, LPCSTR name);
BOOL SetEvent(HANDLE h);
BOOL ResetEvent(HANDLE h);
DWORD WaitForSingleObject(HANDLE h, DWORD ms);
DWORD WaitForMultipleObjects(DWORD n, const HANDLE *h, BOOL all, DWORD ms);
BOOL TerminateThread(HANDLE h, DWORD code);
BOOL GetExitCodeThread(HANDLE h, LPDWORD code);
void Sleep(DWORD ms);
DWORD SleepEx(DWORD ms, BOOL alertable);
BOOL SwitchToThread(void);
DWORD GetCurrentThreadId(void);
DWORD GetCurrentProcessId(void);
HANDLE GetCurrentProcess(void);
HANDLE GetCurrentThread(void);
LONG InterlockedIncrement(LONG volatile *p);
LONG InterlockedDecrement(LONG volatile *p);
LONG InterlockedExchange(LONG volatile *p, LONG v);
LONG InterlockedCompareExchange(LONG volatile *p, LONG x, LONG c);

#define NORMAL_PRIORITY_CLASS       0x00000020
#define IDLE_PRIORITY_CLASS         0x00000040
#define HIGH_PRIORITY_CLASS         0x00000080
#define REALTIME_PRIORITY_CLASS     0x00000100
#define BELOW_NORMAL_PRIORITY_CLASS 0x00004000
#define ABOVE_NORMAL_PRIORITY_CLASS 0x00008000
#define THREAD_PRIORITY_NORMAL 0
#define THREAD_PRIORITY_ABOVE_NORMAL 1
#define THREAD_PRIORITY_HIGHEST 2
BOOL SetPriorityClass(HANDLE h, DWORD cls);
DWORD GetPriorityClass(HANDLE h);
BOOL SetThreadPriority(HANDLE h, int prio);

typedef struct _STARTUPINFOA {
	DWORD cb;
	LPSTR lpReserved;
	LPSTR lpDesktop;
	LPSTR lpTitle;
	DWORD dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute;
	DWORD dwFlags;
	WORD wShowWindow;
	WORD cbReserved2;
	LPBYTE lpReserved2;
	HANDLE hStdInput;
	HANDLE hStdOutput;
	HANDLE hStdError;
} STARTUPINFOA, *LPSTARTUPINFOA, STARTUPINFO, *LPSTARTUPINFO;
#define STARTF_USESTDHANDLES 0x00000100
#define STARTF_USESHOWWINDOW 0x00000001

typedef struct _PROCESS_INFORMATION {
	HANDLE hProcess;
	HANDLE hThread;
	DWORD dwProcessId;
	DWORD dwThreadId;
} PROCESS_INFORMATION, *PPROCESS_INFORMATION, *LPPROCESS_INFORMATION;

#define CREATE_NEW_CONSOLE 0x00000010
#define CREATE_NO_WINDOW   0x08000000
#define DETACHED_PROCESS   0x00000008
BOOL CreateProcessA(LPCSTR app, LPSTR cmd, LPSECURITY_ATTRIBUTES psa, LPSECURITY_ATTRIBUTES tsa, BOOL inherit, DWORD flags, LPVOID env, LPCSTR dir, LPSTARTUPINFOA si, LPPROCESS_INFORMATION pi);
BOOL GetExitCodeProcess(HANDLE h, LPDWORD code);
BOOL TerminateProcess(HANDLE h, UINT code);
HANDLE OpenProcess(DWORD access, BOOL inherit, DWORD pid);
#define PROCESS_QUERY_INFORMATION 0x0400
#define PROCESS_VM_READ 0x0010
#define PROCESS_QUERY_LIMITED_INFORMATION 0x1000
#define SYNCHRONIZE_ACCESS SYNCHRONIZE
void ExitProcess(UINT code);

/* toolhelp */
#define TH32CS_SNAPPROCESS 0x00000002
typedef struct tagPROCESSENTRY32 {
	DWORD dwSize;
	DWORD cntUsage;
	DWORD th32ProcessID;
	ULONG_PTR th32DefaultHeapID;
	DWORD th32ModuleID;
	DWORD cntThreads;
	DWORD th32ParentProcessID;
	LONG pcPriClassBase;
	DWORD dwFlags;
	CHAR szExeFile[MAX_PATH];
} PROCESSENTRY32, *PPROCESSENTRY32, *LPPROCESSENTRY32;
HANDLE CreateToolhelp32Snapshot(DWORD flags, DWORD pid);
BOOL Process32First(HANDLE h, LPPROCESSENTRY32 pe);
BOOL Process32Next(HANDLE h, LPPROCESSENTRY32 pe);
DWORD GetModuleFileNameExA(HANDLE proc, HMODULE mod, LPSTR buf, DWORD size);

/* environment */
DWORD GetEnvironmentVariableA(LPCSTR name, LPSTR buf, DWORD size);
DWORD GetEnvironmentVariableW(LPCWSTR name, LPWSTR buf, DWORD size);
BOOL SetEnvironmentVariableA(LPCSTR name, LPCSTR value);
DWORD ExpandEnvironmentStringsA(LPCSTR src, LPSTR dst, DWORD size);
BOOL GetComputerNameA(LPSTR buf, LPDWORD size);
BOOL GetUserNameA(LPSTR buf, LPDWORD size);

/* modules */
HMODULE GetModuleHandleA(LPCSTR name);
HMODULE GetModuleHandleW(LPCWSTR name);
HMODULE LoadLibraryA(LPCSTR name);
#define LoadLibrary LoadLibraryA
BOOL FreeLibrary(HMODULE h);
FARPROC GetProcAddress(HMODULE h, LPCSTR name);
DWORD GetModuleFileNameA(HMODULE h, LPSTR buf, DWORD size);
DWORD GetModuleFileNameW(HMODULE h, LPWSTR buf, DWORD size);

/* memory */
#define MEM_COMMIT     0x00001000
#define MEM_RESERVE    0x00002000
#define MEM_DECOMMIT   0x00004000
#define MEM_RELEASE    0x00008000
#define PAGE_NOACCESS  0x01
#define PAGE_READONLY  0x02
#define PAGE_READWRITE 0x04
#define PAGE_EXECUTE_READWRITE 0x40
#define HEAP_ZERO_MEMORY 0x00000008
#define GMEM_MOVEABLE 0x0002
#define GMEM_ZEROINIT 0x0040
#define GHND (GMEM_MOVEABLE | GMEM_ZEROINIT)
LPVOID VirtualAlloc(LPVOID addr, SIZE_T size, DWORD type, DWORD prot);
BOOL VirtualFree(LPVOID addr, SIZE_T size, DWORD type);
HANDLE GetProcessHeap(void);
LPVOID HeapAlloc(HANDLE heap, DWORD flags, SIZE_T size);
LPVOID HeapReAlloc(HANDLE heap, DWORD flags, LPVOID p, SIZE_T size);
BOOL HeapFree(HANDLE heap, DWORD flags, LPVOID p);
HGLOBAL GlobalAlloc(UINT flags, SIZE_T size);
LPVOID GlobalLock(HGLOBAL h);
BOOL GlobalUnlock(HGLOBAL h);
HGLOBAL GlobalFree(HGLOBAL h);
SIZE_T GlobalSize(HGLOBAL h);
HANDLE CreateFileMappingA(HANDLE file, LPSECURITY_ATTRIBUTES sa, DWORD prot, DWORD size_hi, DWORD size_lo, LPCSTR name);
LPVOID MapViewOfFile(HANDLE map, DWORD access, DWORD off_hi, DWORD off_lo, SIZE_T size);
BOOL UnmapViewOfFile(LPCVOID p);
#define FILE_MAP_WRITE 0x0002
#define FILE_MAP_READ 0x0004
#define FILE_MAP_ALL_ACCESS 0x000f001f

/* version */
typedef struct _OSVERSIONINFOA {
	DWORD dwOSVersionInfoSize;
	DWORD dwMajorVersion;
	DWORD dwMinorVersion;
	DWORD dwBuildNumber;
	DWORD dwPlatformId;
	CHAR szCSDVersion[128];
} OSVERSIONINFOA, *LPOSVERSIONINFOA, OSVERSIONINFO, *LPOSVERSIONINFO;
typedef struct _OSVERSIONINFOEXA {
	DWORD dwOSVersionInfoSize;
	DWORD dwMajorVersion;
	DWORD dwMinorVersion;
	DWORD dwBuildNumber;
	DWORD dwPlatformId;
	CHAR szCSDVersion[128];
	WORD wServicePackMajor;
	WORD wServicePackMinor;
	WORD wSuiteMask;
	BYTE wProductType;
	BYTE wReserved;
} OSVERSIONINFOEXA, *LPOSVERSIONINFOEXA, OSVERSIONINFOEX, *LPOSVERSIONINFOEX;
#define VER_PLATFORM_WIN32s 0
#define VER_PLATFORM_WIN32_WINDOWS 1
#define VER_PLATFORM_WIN32_NT 2
#define VER_MINORVERSION 0x0000001
#define VER_MAJORVERSION 0x0000002
#define VER_BUILDNUMBER 0x0000004
#define VER_PLATFORMID 0x0000008
#define VER_SERVICEPACKMINOR 0x0000010
#define VER_SERVICEPACKMAJOR 0x0000020
#define VER_EQUAL 1
#define VER_GREATER 2
#define VER_GREATER_EQUAL 3
#define VER_LESS 4
#define VER_LESS_EQUAL 5
#define VER_NT_WORKSTATION 0x0000001
DWORD GetVersion(void);
BOOL GetVersionExA(LPOSVERSIONINFOA vi);
#define GetVersionEx GetVersionExA
BOOL VerifyVersionInfoA(LPOSVERSIONINFOEXA vi, DWORD type, DWORDLONG cond);
#define VerifyVersionInfo VerifyVersionInfoA
ULONGLONG VerSetConditionMask(ULONGLONG mask, DWORD type, BYTE cond);

/* locale / codepages */
#define CP_ACP 0
#define CP_OEMCP 1
#define CP_MACCP 2
#define CP_THREAD_ACP 3
#define CP_UTF7 65000
#define CP_UTF8 65001
#define MB_PRECOMPOSED 0x00000001
#define MB_COMPOSITE 0x00000002
#define MB_USEGLYPHCHARS 0x00000004
#define MB_ERR_INVALID_CHARS 0x00000008
#define WC_COMPOSITECHECK 0x00000200
#define WC_DEFAULTCHAR 0x00000040
#define WC_NO_BEST_FIT_CHARS 0x00000400
#define MAX_DEFAULTCHAR 2
#define MAX_LEADBYTES 12
typedef struct _cpinfo {
	UINT MaxCharSize;
	BYTE DefaultChar[MAX_DEFAULTCHAR];
	BYTE LeadByte[MAX_LEADBYTES];
} CPINFO, *LPCPINFO;
int MultiByteToWideChar(UINT cp, DWORD flags, LPCSTR src, int srclen, LPWSTR dst, int dstlen);
int WideCharToMultiByte(UINT cp, DWORD flags, LPCWSTR src, int srclen, LPSTR dst, int dstlen, LPCSTR defchar, LPBOOL used_default);
BOOL GetCPInfo(UINT cp, LPCPINFO info);
BOOL IsValidCodePage(UINT cp);
UINT GetACP(void);
UINT GetOEMCP(void);
BOOL IsDBCSLeadByte(BYTE c);
BOOL IsDBCSLeadByteEx(UINT cp, BYTE c);
LANGID GetUserDefaultLangID(void);
LANGID GetSystemDefaultLangID(void);
LANGID GetUserDefaultUILanguage(void);
LCID GetUserDefaultLCID(void);
LCID GetSystemDefaultLCID(void);
LCID GetThreadLocale(void);
BOOL SetThreadLocale(LCID lcid);
int GetLocaleInfoA(LCID lcid, LCTYPE type, LPSTR buf, int size);
BOOL SetLocaleInfoA(LCID lcid, LCTYPE type, LPCSTR data);
#define LOCALE_NOUSEROVERRIDE 0x80000000
#define LOCALE_RETURN_NUMBER 0x20000000
#define LOCALE_ILANGUAGE 0x00000001
#define LOCALE_SLANGUAGE 0x00000002
#define LOCALE_SENGLANGUAGE 0x00001001
#define LOCALE_SABBREVLANGNAME 0x00000003
#define LOCALE_ICOUNTRY 0x00000005
#define LOCALE_SCOUNTRY 0x00000006
#define LOCALE_SENGCOUNTRY 0x00001002
#define LOCALE_IDEFAULTANSICODEPAGE 0x00001004
#define LOCALE_IDEFAULTCODEPAGE 0x0000000B
#define LOCALE_SLIST 0x0000000C
#define LOCALE_IMEASURE 0x0000000D
#define LOCALE_SDECIMAL 0x0000000E
#define LOCALE_STHOUSAND 0x0000000F
#define LOCALE_SGROUPING 0x00000010
#define LOCALE_IDIGITS 0x00000011
#define LOCALE_ILZERO 0x00000012
#define LOCALE_SCURRENCY 0x00000014
#define LOCALE_SINTLSYMBOL 0x00000015
#define LOCALE_SMONDECIMALSEP 0x00000016
#define LOCALE_SMONTHOUSANDSEP 0x00000017
#define LOCALE_ICURRDIGITS 0x00000019
#define LOCALE_ICURRENCY 0x0000001B
#define LOCALE_INEGCURR 0x0000001C
#define LOCALE_SDATE 0x0000001D
#define LOCALE_STIME 0x0000001E
#define LOCALE_SSHORTDATE 0x0000001F
#define LOCALE_SLONGDATE 0x00000020
#define LOCALE_STIMEFORMAT 0x00001003
#define LOCALE_IDATE 0x00000021
#define LOCALE_ILDATE 0x00000022
#define LOCALE_ITIME 0x00000023
#define LOCALE_ICENTURY 0x00000024
#define LOCALE_ITLZERO 0x00000025
#define LOCALE_IDAYLZERO 0x00000026
#define LOCALE_IMONLZERO 0x00000027
#define LOCALE_S1159 0x00000028
#define LOCALE_S2359 0x00000029
#define LOCALE_ICALENDARTYPE 0x00001009
#define LOCALE_IFIRSTDAYOFWEEK 0x0000100C
#define LOCALE_SISO639LANGNAME 0x00000059
#define LOCALE_SISO3166CTRYNAME 0x0000005A

/* registry (always fails on POSIX) */
#define HKEY_CLASSES_ROOT ((HKEY)(ULONG_PTR)0x80000000)
#define HKEY_CURRENT_USER ((HKEY)(ULONG_PTR)0x80000001)
#define HKEY_LOCAL_MACHINE ((HKEY)(ULONG_PTR)0x80000002)
#define HKEY_USERS ((HKEY)(ULONG_PTR)0x80000003)
#define KEY_QUERY_VALUE 0x0001
#define KEY_SET_VALUE 0x0002
#define KEY_ENUMERATE_SUB_KEYS 0x0008
#define KEY_READ 0x20019
#define KEY_WRITE 0x20006
#define KEY_WOW64_64KEY 0x0100
#define KEY_WOW64_32KEY 0x0200
#define REG_NONE 0
#define REG_SZ 1
#define REG_EXPAND_SZ 2
#define REG_BINARY 3
#define REG_DWORD 4
#define REG_MULTI_SZ 7
LONG RegOpenKeyExA(HKEY key, LPCSTR sub, DWORD opt, REGSAM sam, PHKEY out);
LONG RegCloseKey(HKEY key);
LONG RegQueryValueExA(HKEY key, LPCSTR name, LPDWORD res, LPDWORD type, LPBYTE data, LPDWORD size);
LONG RegEnumValueA(HKEY key, DWORD idx, LPSTR name, LPDWORD name_size, LPDWORD res, LPDWORD type, LPBYTE data, LPDWORD size);
LONG RegEnumKeyExA(HKEY key, DWORD idx, LPSTR name, LPDWORD name_size, LPDWORD res, LPSTR cls, LPDWORD cls_size, LPFILETIME ft);
DWORD GetProfileStringA(LPCSTR app, LPCSTR key, LPCSTR def, LPSTR buf, DWORD size);
#define GetProfileString GetProfileStringA

/* user32/gdi bits used for window placement, clipboard, beeps */
typedef struct tagRECT { LONG left, top, right, bottom; } RECT, *PRECT, *LPRECT;
typedef struct tagPOINT { LONG x, y; } POINT, *PPOINT, *LPPOINT;
#define SWP_NOSIZE 0x0001
#define SWP_NOMOVE 0x0002
#define SWP_NOZORDER 0x0004
#define SWP_NOACTIVATE 0x0010
#define SWP_SHOWWINDOW 0x0040
#define HWND_TOP ((HWND)0)
#define HWND_TOPMOST ((HWND)-1)
#define HWND_NOTOPMOST ((HWND)-2)
#define WM_IME_CONTROL 0x0283
#define CF_TEXT 1
#define CF_OEMTEXT 7
#define CF_UNICODETEXT 13
#define MB_OK 0x00000000
#define MB_ICONERROR 0x00000010
#define MB_ICONWARNING 0x00000030
#define MB_ICONINFORMATION 0x00000040
#define MB_ICONHAND MB_ICONERROR
#define MB_ICONASTERISK MB_ICONINFORMATION
#define VK_LBUTTON 0x01
#define VK_RBUTTON 0x02
#define VK_CANCEL 0x03
#define VK_MBUTTON 0x04
#define VK_BACK 0x08
#define VK_TAB 0x09
#define VK_CLEAR 0x0C
#define VK_RETURN 0x0D
#define VK_SHIFT 0x10
#define VK_CONTROL 0x11
#define VK_MENU 0x12
#define VK_PAUSE 0x13
#define VK_CAPITAL 0x14
#define VK_KANA 0x15
#define VK_KANJI 0x19
#define VK_ESCAPE 0x1B
#define VK_CONVERT 0x1C
#define VK_NONCONVERT 0x1D
#define VK_SPACE 0x20
#define VK_PRIOR 0x21
#define VK_NEXT 0x22
#define VK_END 0x23
#define VK_HOME 0x24
#define VK_LEFT 0x25
#define VK_UP 0x26
#define VK_RIGHT 0x27
#define VK_DOWN 0x28
#define VK_SELECT 0x29
#define VK_PRINT 0x2A
#define VK_EXECUTE 0x2B
#define VK_SNAPSHOT 0x2C
#define VK_INSERT 0x2D
#define VK_DELETE 0x2E
#define VK_HELP 0x2F
#define VK_LWIN 0x5B
#define VK_RWIN 0x5C
#define VK_APPS 0x5D
#define VK_SLEEP 0x5F
#define VK_NUMPAD0 0x60
#define VK_NUMPAD1 0x61
#define VK_NUMPAD2 0x62
#define VK_NUMPAD3 0x63
#define VK_NUMPAD4 0x64
#define VK_NUMPAD5 0x65
#define VK_NUMPAD6 0x66
#define VK_NUMPAD7 0x67
#define VK_NUMPAD8 0x68
#define VK_NUMPAD9 0x69
#define VK_MULTIPLY 0x6A
#define VK_ADD 0x6B
#define VK_SEPARATOR 0x6C
#define VK_SUBTRACT 0x6D
#define VK_DECIMAL 0x6E
#define VK_DIVIDE 0x6F
#define VK_F1 0x70
#define VK_F2 0x71
#define VK_F3 0x72
#define VK_F4 0x73
#define VK_F5 0x74
#define VK_F6 0x75
#define VK_F7 0x76
#define VK_F8 0x77
#define VK_F9 0x78
#define VK_F10 0x79
#define VK_F11 0x7A
#define VK_F12 0x7B
#define VK_NUMLOCK 0x90
#define VK_SCROLL 0x91
#define VK_LSHIFT 0xA0
#define VK_RSHIFT 0xA1
#define VK_LCONTROL 0xA2
#define VK_RCONTROL 0xA3
#define VK_LMENU 0xA4
#define VK_RMENU 0xA5
#define VK_OEM_1 0xBA
#define VK_OEM_PLUS 0xBB
#define VK_OEM_COMMA 0xBC
#define VK_OEM_MINUS 0xBD
#define VK_OEM_PERIOD 0xBE
#define VK_OEM_2 0xBF
#define VK_OEM_3 0xC0
#define VK_OEM_4 0xDB
#define VK_OEM_5 0xDC
#define VK_OEM_6 0xDD
#define VK_OEM_7 0xDE
#define VK_OEM_102 0xE2
#define MAPVK_VK_TO_VSC 0
#define MAPVK_VSC_TO_VK 1
#define MAPVK_VK_TO_CHAR 2

SHORT GetKeyState(int vk);
SHORT GetAsyncKeyState(int vk);
UINT MapVirtualKeyA(UINT code, UINT type);
#define MapVirtualKey MapVirtualKeyA
BOOL MessageBeep(UINT type);
BOOL Beep(DWORD freq, DWORD duration);
int MessageBoxA(HWND hwnd, LPCSTR text, LPCSTR caption, UINT type);
HWND FindWindowA(LPCSTR cls, LPCSTR name);
HWND FindWindowW(LPCWSTR cls, LPCWSTR name);
HWND GetConsoleWindow(void);
BOOL SetWindowPos(HWND h, HWND after, int x, int y, int cx, int cy, UINT flags);
BOOL GetClientRect(HWND h, LPRECT r);
BOOL GetWindowRect(HWND h, LPRECT r);
LRESULT SendMessageA(HWND h, UINT msg, WPARAM w, LPARAM l);
HDC GetDC(HWND h);
int ReleaseDC(HWND h, HDC dc);
COLORREF GetPixel(HDC dc, int x, int y);
COLORREF SetPixel(HDC dc, int x, int y, COLORREF c);
BOOL OpenClipboard(HWND h);
BOOL CloseClipboard(void);
BOOL EmptyClipboard(void);
HANDLE GetClipboardData(UINT fmt);
HANDLE SetClipboardData(UINT fmt, HANDLE h);
BOOL IsClipboardFormatAvailable(UINT fmt);
LPSTR CharUpperA(LPSTR s);
LPSTR CharLowerA(LPSTR s);
DWORD CharUpperBuffA(LPSTR s, DWORD len);
DWORD CharLowerBuffA(LPSTR s, DWORD len);
DWORD CharUpperBuffW(LPWSTR s, DWORD len);
HIMC ImmGetContext(HWND h);
BOOL ImmReleaseContext(HWND h, HIMC c);
HWND ImmGetDefaultIMEWnd(HWND h);
void DebugBreak(void);
void OutputDebugStringA(LPCSTR s);

/* winmm wave output (used for the PC speaker / beep) */
#define WAVE_FORMAT_PCM 1
#define WAVE_MAPPER ((UINT)-1)
#define CALLBACK_FUNCTION 0x00030000
#define CALLBACK_NULL 0
#define WOM_OPEN 0x3BB
#define WOM_CLOSE 0x3BC
#define WOM_DONE 0x3BD
#define MMSYSERR_NOERROR 0
#define WHDR_DONE 0x00000001
#define WHDR_PREPARED 0x00000002
typedef UINT MMRESULT;
typedef struct tWAVEFORMATEX {
	WORD wFormatTag;
	WORD nChannels;
	DWORD nSamplesPerSec;
	DWORD nAvgBytesPerSec;
	WORD nBlockAlign;
	WORD wBitsPerSample;
	WORD cbSize;
} WAVEFORMATEX, *LPWAVEFORMATEX;
typedef const WAVEFORMATEX *LPCWAVEFORMATEX;
typedef struct wavehdr_tag {
	LPSTR lpData;
	DWORD dwBufferLength;
	DWORD dwBytesRecorded;
	DWORD_PTR dwUser;
	DWORD dwFlags;
	DWORD dwLoops;
	struct wavehdr_tag *lpNext;
	DWORD_PTR reserved;
} WAVEHDR, *PWAVEHDR, *LPWAVEHDR;
MMRESULT waveOutOpen(HWAVEOUT *h, UINT dev, LPCWAVEFORMATEX fmt, DWORD_PTR cb, DWORD_PTR inst, DWORD flags);
MMRESULT waveOutClose(HWAVEOUT h);
MMRESULT waveOutPrepareHeader(HWAVEOUT h, LPWAVEHDR hdr, UINT size);
MMRESULT waveOutUnprepareHeader(HWAVEOUT h, LPWAVEHDR hdr, UINT size);
MMRESULT waveOutWrite(HWAVEOUT h, LPWAVEHDR hdr, UINT size);
MMRESULT waveOutReset(HWAVEOUT h);

/* network drives (WNet) */
typedef struct _NETRESOURCEA {
	DWORD dwScope;
	DWORD dwType;
	DWORD dwDisplayType;
	DWORD dwUsage;
	LPSTR lpLocalName;
	LPSTR lpRemoteName;
	LPSTR lpComment;
	LPSTR lpProvider;
} NETRESOURCEA, *LPNETRESOURCEA, NETRESOURCE, *LPNETRESOURCE;
#define RESOURCETYPE_ANY 0x00000000
#define RESOURCETYPE_DISK 0x00000001
#define RESOURCETYPE_PRINT 0x00000002
#define CONNECT_UPDATE_PROFILE 0x00000001
DWORD WNetGetConnectionA(LPCSTR local, LPSTR remote, LPDWORD size);
DWORD WNetAddConnection2A(LPNETRESOURCEA nr, LPCSTR pass, LPCSTR user, DWORD flags);
DWORD WNetCancelConnection2A(LPCSTR name, DWORD flags, BOOL force);

/* serial ports */
typedef struct _DCB {
	DWORD DCBlength;
	DWORD BaudRate;
	DWORD fBinary: 1;
	DWORD fParity: 1;
	DWORD fOutxCtsFlow: 1;
	DWORD fOutxDsrFlow: 1;
	DWORD fDtrControl: 2;
	DWORD fDsrSensitivity: 1;
	DWORD fTXContinueOnXoff: 1;
	DWORD fOutX: 1;
	DWORD fInX: 1;
	DWORD fErrorChar: 1;
	DWORD fNull: 1;
	DWORD fRtsControl: 2;
	DWORD fAbortOnError: 1;
	DWORD fDummy2: 17;
	WORD wReserved;
	WORD XonLim;
	WORD XoffLim;
	BYTE ByteSize;
	BYTE Parity;
	BYTE StopBits;
	char XonChar;
	char XoffChar;
	char ErrorChar;
	char EofChar;
	char EvtChar;
	WORD wReserved1;
} DCB, *LPDCB;
typedef struct _COMMPROP {
	WORD wPacketLength;
	WORD wPacketVersion;
	DWORD dwServiceMask;
	DWORD dwReserved1;
	DWORD dwMaxTxQueue;
	DWORD dwMaxRxQueue;
	DWORD dwMaxBaud;
	DWORD dwProvSubType;
	DWORD dwProvCapabilities;
	DWORD dwSettableParams;
	DWORD dwSettableBaud;
	WORD wSettableData;
	WORD wSettableStopParity;
	DWORD dwCurrentTxQueue;
	DWORD dwCurrentRxQueue;
	DWORD dwProvSpec1;
	DWORD dwProvSpec2;
	WCHAR wcProvChar[1];
} COMMPROP, *LPCOMMPROP;
typedef struct _COMSTAT {
	DWORD fCtsHold: 1;
	DWORD fDsrHold: 1;
	DWORD fRlsdHold: 1;
	DWORD fXoffHold: 1;
	DWORD fXoffSent: 1;
	DWORD fEof: 1;
	DWORD fTxim: 1;
	DWORD fReserved: 25;
	DWORD cbInQue;
	DWORD cbOutQue;
} COMSTAT, *LPCOMSTAT;
typedef struct _COMMTIMEOUTS {
	DWORD ReadIntervalTimeout;
	DWORD ReadTotalTimeoutMultiplier;
	DWORD ReadTotalTimeoutConstant;
	DWORD WriteTotalTimeoutMultiplier;
	DWORD WriteTotalTimeoutConstant;
} COMMTIMEOUTS, *LPCOMMTIMEOUTS;
#define NOPARITY 0
#define ODDPARITY 1
#define EVENPARITY 2
#define MARKPARITY 3
#define SPACEPARITY 4
#define ONESTOPBIT 0
#define ONE5STOPBITS 1
#define TWOSTOPBITS 2
#define SETRTS 3
#define CLRRTS 4
#define SETDTR 5
#define CLRDTR 6
#define SETBREAK 8
#define CLRBREAK 9
#define MS_CTS_ON 0x0010
#define MS_DSR_ON 0x0020
#define MS_RING_ON 0x0040
#define MS_RLSD_ON 0x0080
#define CE_RXOVER 0x0001
#define CE_OVERRUN 0x0002
#define CE_RXPARITY 0x0004
#define CE_FRAME 0x0008
#define CE_BREAK 0x0010
#define PURGE_TXABORT 0x0001
#define PURGE_RXABORT 0x0002
#define PURGE_TXCLEAR 0x0004
#define PURGE_RXCLEAR 0x0008
#define DTR_CONTROL_DISABLE 0
#define DTR_CONTROL_ENABLE 1
#define RTS_CONTROL_DISABLE 0
#define RTS_CONTROL_ENABLE 1
BOOL GetCommState(HANDLE h, LPDCB dcb);
BOOL SetCommState(HANDLE h, LPDCB dcb);
BOOL GetCommProperties(HANDLE h, LPCOMMPROP p);
BOOL GetCommModemStatus(HANDLE h, LPDWORD stat);
BOOL ClearCommError(HANDLE h, LPDWORD err, LPCOMSTAT stat);
BOOL EscapeCommFunction(HANDLE h, DWORD func);
BOOL SetCommTimeouts(HANDLE h, LPCOMMTIMEOUTS t);
BOOL PurgeComm(HANDLE h, DWORD flags);
BOOL SetupComm(HANDLE h, DWORD in, DWORD out);

/* setupapi (COM port enumeration) */
#define DIGCF_PRESENT 0x00000002
#define DIGCF_DEVICEINTERFACE 0x00000010
#define DICS_FLAG_GLOBAL 0x00000001
#define DIREG_DEV 0x00000001
typedef struct _SP_DEVINFO_DATA {
	DWORD cbSize;
	GUID ClassGuid;
	DWORD DevInst;
	ULONG_PTR Reserved;
} SP_DEVINFO_DATA, *PSP_DEVINFO_DATA;
HDEVINFO SetupDiGetClassDevsA(const GUID *guid, LPCSTR enumerator, HWND parent, DWORD flags);
#define SetupDiGetClassDevs SetupDiGetClassDevsA
BOOL SetupDiEnumDeviceInfo(HDEVINFO h, DWORD idx, PSP_DEVINFO_DATA data);
HKEY SetupDiOpenDevRegKey(HDEVINFO h, PSP_DEVINFO_DATA data, DWORD scope, DWORD profile, DWORD keytype, REGSAM sam);
BOOL SetupDiDestroyDeviceInfoList(HDEVINFO h);
extern const GUID GUID_DEVINTERFACE_COMPORT;

/* sockets (FOSSIL / telnet redirection is not supported on POSIX yet) */
typedef struct WSAData { WORD wVersion; WORD wHighVersion; char szDescription[257]; char szSystemStatus[129]; } WSADATA, *LPWSADATA;
int WSAStartup(WORD ver, LPWSADATA data);
int WSACleanup(void);
int WSAGetLastError(void);
#define INVALID_SOCKET ((SOCKET)(~0))
#define SOCKET_ERROR (-1)
#define closesocket close
#define ioctlsocket ioctl

/* winioctl bits used for removable media checks */
typedef enum _MEDIA_TYPE {
	Unknown, F5_1Pt2_512, F3_1Pt44_512, F3_2Pt88_512, F3_20Pt8_512, F3_720_512, F5_360_512, F5_320_512, F5_320_1024, F5_180_512, F5_160_512,
	RemovableMedia, FixedMedia, F3_120M_512, F3_640_512, F5_640_512, F5_720_512, F3_1Pt2_512, F3_1Pt23_1024, F5_1Pt23_1024, F3_128Mb_512,
	F3_230Mb_512, F8_256_128, F3_200Mb_512, F3_240M_512, F3_32M_512
} MEDIA_TYPE, *PMEDIA_TYPE;
typedef struct _DISK_GEOMETRY {
	LARGE_INTEGER Cylinders;
	MEDIA_TYPE MediaType;
	DWORD TracksPerCylinder;
	DWORD SectorsPerTrack;
	DWORD BytesPerSector;
} DISK_GEOMETRY, *PDISK_GEOMETRY;
#define IOCTL_STORAGE_CHECK_VERIFY 0x002d4800
#define IOCTL_STORAGE_CHECK_VERIFY2 0x002d0800
#define IOCTL_STORAGE_GET_HOTPLUG_INFO 0x002d0c14
#define IOCTL_DISK_GET_DRIVE_GEOMETRY 0x00070000
#define IOCTL_STORAGE_GET_MEDIA_TYPES_EX 0x002d0c04

#ifdef __cplusplus
}
#endif

/* ------------------------------------------------------------------------
	console
------------------------------------------------------------------------ */

#define STD_INPUT_HANDLE  ((DWORD)-10)
#define STD_OUTPUT_HANDLE ((DWORD)-11)
#define STD_ERROR_HANDLE  ((DWORD)-12)

#define FOREGROUND_BLUE      0x0001
#define FOREGROUND_GREEN     0x0002
#define FOREGROUND_RED       0x0004
#define FOREGROUND_INTENSITY 0x0008
#define BACKGROUND_BLUE      0x0010
#define BACKGROUND_GREEN     0x0020
#define BACKGROUND_RED       0x0040
#define BACKGROUND_INTENSITY 0x0080
#define COMMON_LVB_LEADING_BYTE  0x0100
#define COMMON_LVB_TRAILING_BYTE 0x0200
#define COMMON_LVB_GRID_HORIZONTAL 0x0400
#define COMMON_LVB_GRID_LVERTICAL 0x0800
#define COMMON_LVB_GRID_RVERTICAL 0x1000
#define COMMON_LVB_REVERSE_VIDEO 0x4000
#define COMMON_LVB_UNDERSCORE 0x8000

#define ENABLE_PROCESSED_INPUT 0x0001
#define ENABLE_LINE_INPUT 0x0002
#define ENABLE_ECHO_INPUT 0x0004
#define ENABLE_WINDOW_INPUT 0x0008
#define ENABLE_MOUSE_INPUT 0x0010
#define ENABLE_INSERT_MODE 0x0020
#define ENABLE_QUICK_EDIT_MODE 0x0040
#define ENABLE_EXTENDED_FLAGS 0x0080
#define ENABLE_AUTO_POSITION 0x0100
#define ENABLE_VIRTUAL_TERMINAL_INPUT 0x0200
#define ENABLE_PROCESSED_OUTPUT 0x0001
#define ENABLE_WRAP_AT_EOL_OUTPUT 0x0002
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#define DISABLE_NEWLINE_AUTO_RETURN 0x0008
#define ENABLE_LVB_GRID_WORLDWIDE 0x0010

#define KEY_EVENT 0x0001
#define MOUSE_EVENT 0x0002
#define WINDOW_BUFFER_SIZE_EVENT 0x0004
#define MENU_EVENT 0x0008
#define FOCUS_EVENT 0x0010

#define RIGHT_ALT_PRESSED 0x0001
#define LEFT_ALT_PRESSED 0x0002
#define RIGHT_CTRL_PRESSED 0x0004
#define LEFT_CTRL_PRESSED 0x0008
#define SHIFT_PRESSED 0x0010
#define NUMLOCK_ON 0x0020
#define SCROLLLOCK_ON 0x0040
#define CAPSLOCK_ON 0x0080
#define ENHANCED_KEY 0x0100

#define FROM_LEFT_1ST_BUTTON_PRESSED 0x0001
#define RIGHTMOST_BUTTON_PRESSED 0x0002
#define FROM_LEFT_2ND_BUTTON_PRESSED 0x0004
#define MOUSE_MOVED 0x0001
#define DOUBLE_CLICK 0x0002
#define MOUSE_WHEELED 0x0004
#define MOUSE_HWHEELED 0x0008

#define CTRL_C_EVENT 0
#define CTRL_BREAK_EVENT 1
#define CTRL_CLOSE_EVENT 2
#define CTRL_LOGOFF_EVENT 5
#define CTRL_SHUTDOWN_EVENT 6

#define CONSOLE_FULLSCREEN_MODE 1
#define CONSOLE_WINDOWED_MODE 2

typedef struct _COORD { SHORT X; SHORT Y; } COORD, *PCOORD;
typedef struct _SMALL_RECT { SHORT Left; SHORT Top; SHORT Right; SHORT Bottom; } SMALL_RECT, *PSMALL_RECT;
typedef const SMALL_RECT *PCSMALL_RECT;

typedef struct _CHAR_INFO {
	union { WCHAR UnicodeChar; CHAR AsciiChar; } Char;
	WORD Attributes;
} CHAR_INFO, *PCHAR_INFO;

typedef struct _CONSOLE_SCREEN_BUFFER_INFO {
	COORD dwSize;
	COORD dwCursorPosition;
	WORD wAttributes;
	SMALL_RECT srWindow;
	COORD dwMaximumWindowSize;
} CONSOLE_SCREEN_BUFFER_INFO, *PCONSOLE_SCREEN_BUFFER_INFO;

typedef struct _CONSOLE_CURSOR_INFO {
	DWORD dwSize;
	BOOL bVisible;
} CONSOLE_CURSOR_INFO, *PCONSOLE_CURSOR_INFO;

typedef struct _CONSOLE_FONT_INFO {
	DWORD nFont;
	COORD dwFontSize;
} CONSOLE_FONT_INFO, *PCONSOLE_FONT_INFO;

typedef struct _CONSOLE_FONT_INFOEX {
	ULONG cbSize;
	DWORD nFont;
	COORD dwFontSize;
	UINT FontFamily;
	UINT FontWeight;
	WCHAR FaceName[LF_FACESIZE];
} CONSOLE_FONT_INFOEX, *PCONSOLE_FONT_INFOEX;

typedef struct _KEY_EVENT_RECORD {
	BOOL bKeyDown;
	WORD wRepeatCount;
	WORD wVirtualKeyCode;
	WORD wVirtualScanCode;
	union { WCHAR UnicodeChar; CHAR AsciiChar; } uChar;
	DWORD dwControlKeyState;
} KEY_EVENT_RECORD, *PKEY_EVENT_RECORD;

typedef struct _MOUSE_EVENT_RECORD {
	COORD dwMousePosition;
	DWORD dwButtonState;
	DWORD dwControlKeyState;
	DWORD dwEventFlags;
} MOUSE_EVENT_RECORD, *PMOUSE_EVENT_RECORD;

typedef struct _WINDOW_BUFFER_SIZE_RECORD { COORD dwSize; } WINDOW_BUFFER_SIZE_RECORD;
typedef struct _MENU_EVENT_RECORD { UINT dwCommandId; } MENU_EVENT_RECORD;
typedef struct _FOCUS_EVENT_RECORD { BOOL bSetFocus; } FOCUS_EVENT_RECORD;

typedef struct _INPUT_RECORD {
	WORD EventType;
	union {
		KEY_EVENT_RECORD KeyEvent;
		MOUSE_EVENT_RECORD MouseEvent;
		WINDOW_BUFFER_SIZE_RECORD WindowBufferSizeEvent;
		MENU_EVENT_RECORD MenuEvent;
		FOCUS_EVENT_RECORD FocusEvent;
	} Event;
} INPUT_RECORD, *PINPUT_RECORD;

typedef BOOL (WINAPI *PHANDLER_ROUTINE)(DWORD type);

#ifdef __cplusplus
extern "C" {
#endif

HANDLE GetStdHandle(DWORD which);
BOOL SetStdHandle(DWORD which, HANDLE h);
BOOL AllocConsole(void);
BOOL FreeConsole(void);
BOOL AttachConsole(DWORD pid);
#define ATTACH_PARENT_PROCESS ((DWORD)-1)
BOOL GetConsoleMode(HANDLE h, LPDWORD mode);
BOOL SetConsoleMode(HANDLE h, DWORD mode);
UINT GetConsoleCP(void);
BOOL SetConsoleCP(UINT cp);
UINT GetConsoleOutputCP(void);
BOOL SetConsoleOutputCP(UINT cp);
DWORD GetConsoleTitleA(LPSTR buf, DWORD size);
DWORD GetConsoleTitleW(LPWSTR buf, DWORD size);
BOOL SetConsoleTitleA(LPCSTR title);
BOOL SetConsoleTitleW(LPCWSTR title);
BOOL SetConsoleCtrlHandler(PHANDLER_ROUTINE fn, BOOL add);
BOOL GetConsoleScreenBufferInfo(HANDLE h, PCONSOLE_SCREEN_BUFFER_INFO info);
BOOL SetConsoleScreenBufferSize(HANDLE h, COORD size);
BOOL SetConsoleWindowInfo(HANDLE h, BOOL absolute, const SMALL_RECT *rect);
COORD GetLargestConsoleWindowSize(HANDLE h);
BOOL SetConsoleCursorPosition(HANDLE h, COORD pos);
BOOL GetConsoleCursorInfo(HANDLE h, PCONSOLE_CURSOR_INFO info);
BOOL SetConsoleCursorInfo(HANDLE h, const CONSOLE_CURSOR_INFO *info);
BOOL SetConsoleTextAttribute(HANDLE h, WORD attr);
BOOL GetCurrentConsoleFont(HANDLE h, BOOL max, PCONSOLE_FONT_INFO info);
BOOL GetCurrentConsoleFontEx(HANDLE h, BOOL max, PCONSOLE_FONT_INFOEX info);
BOOL SetCurrentConsoleFontEx(HANDLE h, BOOL max, PCONSOLE_FONT_INFOEX info);
COORD GetConsoleFontSize(HANDLE h, DWORD font);
BOOL GetConsoleDisplayMode(LPDWORD mode);
BOOL SetConsoleDisplayMode(HANDLE h, DWORD flags, PCOORD size);
BOOL WriteConsoleA(HANDLE h, const void *buf, DWORD len, LPDWORD written, LPVOID reserved);
BOOL WriteConsoleW(HANDLE h, const void *buf, DWORD len, LPDWORD written, LPVOID reserved);
BOOL ReadConsoleA(HANDLE h, LPVOID buf, DWORD len, LPDWORD read, LPVOID ctl);
BOOL WriteConsoleOutputA(HANDLE h, const CHAR_INFO *buf, COORD size, COORD coord, PSMALL_RECT region);
BOOL WriteConsoleOutputW(HANDLE h, const CHAR_INFO *buf, COORD size, COORD coord, PSMALL_RECT region);
BOOL ReadConsoleOutputA(HANDLE h, PCHAR_INFO buf, COORD size, COORD coord, PSMALL_RECT region);
BOOL WriteConsoleOutputCharacterA(HANDLE h, LPCSTR chars, DWORD len, COORD coord, LPDWORD written);
BOOL WriteConsoleOutputCharacterW(HANDLE h, LPCWSTR chars, DWORD len, COORD coord, LPDWORD written);
BOOL WriteConsoleOutputAttribute(HANDLE h, const WORD *attr, DWORD len, COORD coord, LPDWORD written);
BOOL ReadConsoleOutputCharacterA(HANDLE h, LPSTR chars, DWORD len, COORD coord, LPDWORD read);
BOOL ReadConsoleOutputAttribute(HANDLE h, LPWORD attr, DWORD len, COORD coord, LPDWORD read);
BOOL FillConsoleOutputCharacterA(HANDLE h, CHAR c, DWORD len, COORD coord, LPDWORD written);
BOOL FillConsoleOutputAttribute(HANDLE h, WORD attr, DWORD len, COORD coord, LPDWORD written);
BOOL ScrollConsoleScreenBufferA(HANDLE h, const SMALL_RECT *scroll, const SMALL_RECT *clip, COORD dest, const CHAR_INFO *fill);
#define ScrollConsoleScreenBuffer ScrollConsoleScreenBufferA
BOOL ReadConsoleInputA(HANDLE h, PINPUT_RECORD buf, DWORD len, LPDWORD read);
BOOL ReadConsoleInputW(HANDLE h, PINPUT_RECORD buf, DWORD len, LPDWORD read);
BOOL PeekConsoleInputA(HANDLE h, PINPUT_RECORD buf, DWORD len, LPDWORD read);
BOOL PeekConsoleInputW(HANDLE h, PINPUT_RECORD buf, DWORD len, LPDWORD read);
BOOL WriteConsoleInputA(HANDLE h, const INPUT_RECORD *buf, DWORD len, LPDWORD written);
BOOL GetNumberOfConsoleInputEvents(HANDLE h, LPDWORD n);
BOOL FlushConsoleInputBuffer(HANDLE h);
HANDLE CreateConsoleScreenBuffer(DWORD access, DWORD share, const SECURITY_ATTRIBUTES *sa, DWORD flags, LPVOID data);
BOOL SetConsoleActiveScreenBuffer(HANDLE h);
#define CONSOLE_TEXTMODE_BUFFER 1

#ifdef __cplusplus
}
#endif

/* ------------------------------------------------------------------------
	MSVCRT
------------------------------------------------------------------------ */

#define _O_RDONLY O_RDONLY
#define _O_WRONLY O_WRONLY
#define _O_RDWR O_RDWR
#define _O_APPEND O_APPEND
#define _O_CREAT O_CREAT
#define _O_TRUNC O_TRUNC
#define _O_EXCL O_EXCL
#define _O_TEXT 0
#define _O_BINARY 0
#define _O_NOINHERIT O_CLOEXEC
#define _O_SEQUENTIAL 0
#define _O_RANDOM 0
#define _O_TEMPORARY 0
#define _O_SHORT_LIVED 0
#ifndef O_BINARY
#define O_BINARY 0
#endif
#ifndef O_TEXT
#define O_TEXT 0
#endif
#define _S_IREAD S_IRUSR
#define _S_IWRITE S_IWUSR
#define _S_IFDIR S_IFDIR
#define _S_IFREG S_IFREG
#define _S_IFCHR S_IFCHR
#define _S_IFMT S_IFMT
#define _SH_DENYRW 0x10
#define _SH_DENYWR 0x20
#define _SH_DENYRD 0x30
#define _SH_DENYNO 0x40
#define _LK_UNLCK 0
#define _LK_LOCK 1
#define _LK_NBLCK 2
#define _LK_RLCK 3
#define _LK_NBRLCK 4
#define _MAX_ENV 32767

#define _stat64 stat
#define _fstat64(fd, st) fstat((fd), (st))
#define _fstat(fd, st) fstat((fd), (st))
#define _stat stat

typedef int64_t __time64_t;

struct _diskfree_t {
	unsigned total_clusters;
	unsigned avail_clusters;
	unsigned sectors_per_cluster;
	unsigned bytes_per_sector;
};

#ifdef __cplusplus
extern "C" {
#endif

int _open(const char *name, int flags, ...);
int _wopen(const wchar_t *name, int flags, ...);
int _sopen(const char *name, int flags, int share, ...);
int _close(int fd);
int _read(int fd, void *buf, unsigned len);
int _write(int fd, const void *buf, unsigned len);
long _lseek(int fd, long off, int whence);
long long _lseeki64(int fd, long long off, int whence);
long _tell(int fd);
int _dup(int fd);
int _dup2(int fd, int fd2);
int _isatty(int fd);
int _commit(int fd);
int _locking(int fd, int mode, long len);
int _chsize(int fd, long size);
long _filelength(int fd);
int _eof(int fd);
int _setmode(int fd, int mode);
intptr_t _get_osfhandle(int fd);
int _open_osfhandle(intptr_t h, int flags);
FILE *_fdopen(int fd, const char *mode);
FILE *_wfopen(const wchar_t *name, const wchar_t *mode);
int _access(const char *name, int mode);
int _waccess(const wchar_t *name, int mode);
int _chdir(const char *name);
int _wchdir(const wchar_t *name);
int _mkdir(const char *name);
int _wmkdir(const wchar_t *name);
int _rmdir(const char *name);
int _wrmdir(const wchar_t *name);
int _wremove(const wchar_t *name);
int _wrename(const wchar_t *from, const wchar_t *to);
char *_getcwd(char *buf, int size);
wchar_t *_wgetcwd(wchar_t *buf, int size);
char *_getdcwd(int drive, char *buf, int size);
wchar_t *_wgetdcwd(int drive, wchar_t *buf, int size);
int _getdrive(void);
int _chdrive(int drive);
unsigned _getdiskfree(unsigned drive, struct _diskfree_t *df);
void _splitpath(const char *path, char *drive, char *dir, char *fname, char *ext);
void _makepath(char *path, const char *drive, const char *dir, const char *fname, const char *ext);
char *_fullpath(char *abs, const char *rel, size_t size);
int _kbhit(void);
int _getch(void);
int _getche(void);
int _putch(int c);
void _set_invalid_parameter_handler(void *h);
int _getmbcp(void);
int _setmbcp(int cp);

char *_strupr(char *s);
char *_strlwr(char *s);
char *_strdup(const char *s);
char *_itoa(int v, char *buf, int radix);
char *_ultoa(unsigned long v, char *buf, int radix);
int _vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int _snprintf(char *buf, size_t size, const char *fmt, ...);
#define _stricmp strcasecmp
#define _strnicmp strncasecmp
#define stricmp strcasecmp
#define strnicmp strncasecmp
#define _strcmpi strcasecmp
#define strcmpi strcasecmp
#define _stricoll strcasecmp
#define strcpy_s(d, n, s) (snprintf((d), (n), "%s", (s)), 0)
#define strncpy_s(d, n, s, c) (snprintf((d), (n), "%.*s", (int)(c), (s)), 0)
#define strcat_s(d, n, s) (strncat((d), (s), (n) - strlen(d) - 1), 0)
#define sprintf_s snprintf
#define _TRUNCATE ((size_t)-1)
#if !(defined(__i386__) || defined(__x86_64__))
#define _mm_pause() ((void)0)
#endif

/* multibyte (MBCS) helpers: DBCS-aware via the active code page */
unsigned char *_mbschr(const unsigned char *s, unsigned int c);
unsigned char *_mbsrchr(const unsigned char *s, unsigned int c);
unsigned char *_mbsstr(const unsigned char *s, const unsigned char *sub);
int _mbsnicmp(const unsigned char *a, const unsigned char *b, size_t n);
int _mbsicmp(const unsigned char *a, const unsigned char *b);
unsigned char *_mbsupr(unsigned char *s);
unsigned char *_mbstok(unsigned char *s, const unsigned char *delim);
size_t _mbstrlen(const char *s);
size_t _mbslen(const unsigned char *s);
int _ismbblead(unsigned int c);
int _ismbbtrail(unsigned int c);
int _ismbcspace(unsigned int c);
#define _MB_CP_OEM -2
#define _MB_CP_ANSI -3
#define _MB_CP_LOCALE -4

/* 16-bit wide-string helpers (glibc's wcs* assume 32-bit wchar_t) */
size_t w16_wcslen(const wchar_t *s);
wchar_t *w16_wcscpy(wchar_t *d, const wchar_t *s);
wchar_t *w16_wcsncpy(wchar_t *d, const wchar_t *s, size_t n);
wchar_t *w16_wcscat(wchar_t *d, const wchar_t *s);
int w16_wcscmp(const wchar_t *a, const wchar_t *b);
int w16_wcsncmp(const wchar_t *a, const wchar_t *b, size_t n);
int w16_wcsicmp(const wchar_t *a, const wchar_t *b);
int w16_wcsnicmp(const wchar_t *a, const wchar_t *b, size_t n);
wchar_t *w16_wcschr(const wchar_t *s, wchar_t c);
wchar_t *w16_wcsrchr(const wchar_t *s, wchar_t c);
wchar_t *w16_wcsstr(const wchar_t *s, const wchar_t *sub);
wchar_t *w16_wcspbrk(const wchar_t *s, const wchar_t *set);
wchar_t *w16_wcsupr(wchar_t *s);
wchar_t *w16_wcslwr(wchar_t *s);
wchar_t *w16_wcsdup(const wchar_t *s);
size_t w16_wcstombs(char *d, const wchar_t *s, size_t n);
size_t w16_mbstowcs(wchar_t *d, const char *s, size_t n);
int w16_swprintf(wchar_t *buf, size_t n, const wchar_t *fmt, ...);
int w16_wprintf(const wchar_t *fmt, ...);
wchar_t w16_towupper(wchar_t c);
wchar_t w16_towlower(wchar_t c);

/* UTF-8 <-> UTF-16 for passing names to the host */
int w16_to_utf8(const wchar_t *src, char *dst, int dstlen);
int utf8_to_w16(const char *src, wchar_t *dst, int dstlen);

#ifdef __cplusplus
}
#endif

#define wcslen w16_wcslen
#define wcscpy w16_wcscpy
#define wcsncpy w16_wcsncpy
#define wcscat w16_wcscat
#define wcscmp w16_wcscmp
#define wcsncmp w16_wcsncmp
#define _wcsicmp w16_wcsicmp
#define _wcsnicmp w16_wcsnicmp
#define wcschr w16_wcschr
#define wcsrchr w16_wcsrchr
#define wcsstr w16_wcsstr
#define wcspbrk w16_wcspbrk
#define _wcsupr w16_wcsupr
#define _wcslwr w16_wcslwr
#define _wcsdup w16_wcsdup
#define wcstombs w16_wcstombs
#define mbstowcs w16_mbstowcs
#ifdef __cplusplus
/* MSVCRT's legacy two-argument form, swprintf(buf, fmt, ...) */
int w16_swprintf_legacy(wchar_t *buf, const wchar_t *fmt, ...);
static inline int w16_swprintf_any(wchar_t *buf, size_t n, const wchar_t *fmt) { return w16_swprintf(buf, n, fmt); }
#define swprintf(buf, a, ...) w16_swprintf_dispatch(buf, a, ##__VA_ARGS__)
template <typename... T> static inline int w16_swprintf_dispatch(wchar_t *buf, const wchar_t *fmt, T... args) { return w16_swprintf_legacy(buf, fmt, args...); }
template <typename... T> static inline int w16_swprintf_dispatch(wchar_t *buf, size_t n, const wchar_t *fmt, T... args) { return w16_swprintf(buf, n, fmt, args...); }
#else
#define swprintf w16_swprintf
#endif
#define _snwprintf w16_swprintf
#define wprintf w16_wprintf
#define towupper w16_towupper
#define towlower w16_towlower
#define wcscpy_s(d, n, s) (w16_wcsncpy((d), (s), (n)), (d)[(n) - 1] = 0, 0)
#define wcscat_s(d, n, s) (w16_wcscat((d), (s)), 0)

/* tchar.h (ANSI build) */
#define _T(x) x
#define _TEXT(x) x
#define TEXT(x) x
#define _tcslen strlen
#define _tcscpy strcpy
#define _tcsncpy strncpy
#define _tcscpy_s strcpy_s
#define _tcscat strcat
#define _tcschr strchr
#define _tcsrchr strrchr
#define _tcscmp strcmp
#define _tcsicmp strcasecmp
#define _tcsnicmp strncasecmp
#define _tcsstr strstr
#define _tcstok strtok
#define _tcstol strtol
#define _tcstoul strtoul
#define _stprintf sprintf
#define _sntprintf snprintf
#define _tprintf printf
#define _ftprintf fprintf
#define _tfopen fopen
#define _ttoi atoi
#define _tstoi atoi
#define _istspace isspace
#define _istdigit isdigit
#define _totupper toupper
#define _totlower tolower

/* A/W name selection (ANSI build) */
#define CreateFile CreateFileA
#define FindFirstFile FindFirstFileA
#define FindNextFile FindNextFileA
#define GetFileAttributes GetFileAttributesA
#define SetFileAttributes SetFileAttributesA
#define DeleteFile DeleteFileA
#define GetFullPathName GetFullPathNameA
#define GetShortPathName GetShortPathNameA
#define GetLongPathName GetLongPathNameA
#define GetTempPath GetTempPathA
#define GetTempFileName GetTempFileNameA
#define GetModuleFileName GetModuleFileNameA
#define GetModuleHandle GetModuleHandleA
#define GetEnvironmentVariable GetEnvironmentVariableA
#define SetEnvironmentVariable SetEnvironmentVariableA
#define GetVolumeInformation GetVolumeInformationA
#define GetDriveType GetDriveTypeA
#define GetDiskFreeSpace GetDiskFreeSpaceA
#define GetCurrentDirectory GetCurrentDirectoryA
#define SetCurrentDirectory SetCurrentDirectoryA
#define CreateDirectory CreateDirectoryA
#define RemoveDirectory RemoveDirectoryA
#define MoveFile MoveFileA
#define CopyFile CopyFileA
#define CreateProcess CreateProcessA
#define CreateEvent CreateEventA
#define GetConsoleTitle GetConsoleTitleA
#define SetConsoleTitle SetConsoleTitleA
#define WriteConsole WriteConsoleA
#define ReadConsole ReadConsoleA
#define ReadConsoleInput ReadConsoleInputA
#define PeekConsoleInput PeekConsoleInputA
#define WriteConsoleOutput WriteConsoleOutputA
#define ReadConsoleOutput ReadConsoleOutputA
#define WriteConsoleOutputCharacter WriteConsoleOutputCharacterA
#define ReadConsoleOutputCharacter ReadConsoleOutputCharacterA
#define FillConsoleOutputCharacter FillConsoleOutputCharacterA
#define GetLocaleInfo GetLocaleInfoA
#define SetLocaleInfo SetLocaleInfoA
#define RegOpenKeyEx RegOpenKeyExA
#define RegQueryValueEx RegQueryValueExA
#define MessageBox MessageBoxA
#define SendMessage SendMessageA
#define FindWindow FindWindowA
#define CharUpper CharUpperA
#define CharLower CharLowerA
#define CharUpperBuff CharUpperBuffA
#define CharLowerBuff CharLowerBuffA
#define QueryDosDevice QueryDosDeviceA
#define DefineDosDevice DefineDosDeviceA
#define GetComputerName GetComputerNameA
#define OutputDebugString OutputDebugStringA
#define WNetGetConnection WNetGetConnectionA
#define WNetAddConnection2 WNetAddConnection2A
#define WNetCancelConnection2 WNetCancelConnection2A
#define GetSystemDirectory GetSystemDirectoryA
#define MoveFileEx MoveFileExA

/* intrin.h */
#define __debugbreak() __builtin_trap()
#define _ReadWriteBarrier() __asm__ __volatile__("" ::: "memory")
#define _InterlockedIncrement(p) __sync_add_and_fetch((p), 1)
#define _InterlockedDecrement(p) __sync_sub_and_fetch((p), 1)


/* ------------------------------------------------------------------------
	misc additions found while compiling msdos.cpp
------------------------------------------------------------------------ */

#define NTAPI
typedef BOOLEAN *PBOOLEAN;

/* PE/MZ headers: used to classify executables before running them */
#define IMAGE_DOS_SIGNATURE 0x5A4D
#define IMAGE_OS2_SIGNATURE 0x454E
#define IMAGE_NT_SIGNATURE 0x00004550
#define IMAGE_FILE_MACHINE_I386 0x014c
#define IMAGE_FILE_MACHINE_AMD64 0x8664
#define IMAGE_FILE_MACHINE_ARM64 0xAA64
#define IMAGE_SUBSYSTEM_WINDOWS_GUI 2
#define IMAGE_SUBSYSTEM_WINDOWS_CUI 3
#define IMAGE_SIZEOF_SECTION_HEADER 40
#define IMAGE_SCN_CNT_INITIALIZED_DATA 0x00000040
#define IMAGE_SCN_MEM_DISCARDABLE 0x02000000
#pragma pack(push, 2)
typedef struct _IMAGE_DOS_HEADER {
	WORD e_magic, e_cblp, e_cp, e_crlc, e_cparhdr, e_minalloc, e_maxalloc, e_ss, e_sp, e_csum, e_ip, e_cs, e_lfarlc, e_ovno;
	WORD e_res[4];
	WORD e_oemid, e_oeminfo;
	WORD e_res2[10];
	LONG e_lfanew;
} IMAGE_DOS_HEADER, *PIMAGE_DOS_HEADER;
#pragma pack(pop)
#define CLR_INVALID 0xFFFFFFFF
#define GMEM_FIXED 0x0000
#define FSCTL_LOCK_VOLUME 0x00090018
#define FSCTL_UNLOCK_VOLUME 0x0009001c
#define FSCTL_DISMOUNT_VOLUME 0x00090020
#define ERROR_NOT_LOCKED 158L
#define WHDR_BEGINLOOP 0x00000004
#define WHDR_ENDLOOP 0x00000008
#define KEYEVENTF_EXTENDEDKEY 0x0001
#define KEYEVENTF_KEYUP 0x0002
#define BAUD_075 0x00000001
#define BAUD_110 0x00000002
#define BAUD_134_5 0x00000004
#define BAUD_150 0x00000008
#define BAUD_300 0x00000010
#define BAUD_600 0x00000020
#define BAUD_1200 0x00000040
#define BAUD_1800 0x00000080
#define BAUD_2400 0x00000100
#define BAUD_4800 0x00000200
#define BAUD_7200 0x00000400
#define BAUD_9600 0x00000800
#define BAUD_14400 0x00001000
#define BAUD_19200 0x00002000
#define BAUD_38400 0x00004000
#define BAUD_56K 0x00008000
#define BAUD_128K 0x00010000
#define BAUD_115200 0x00020000
#define BAUD_57600 0x00040000

typedef enum _GET_FILEEX_INFO_LEVELS { GetFileExInfoStandard, GetFileExMaxInfoLevel } GET_FILEEX_INFO_LEVELS;
typedef struct _WIN32_FILE_ATTRIBUTE_DATA {
	DWORD dwFileAttributes;
	FILETIME ftCreationTime;
	FILETIME ftLastAccessTime;
	FILETIME ftLastWriteTime;
	DWORD nFileSizeHigh;
	DWORD nFileSizeLow;
} WIN32_FILE_ATTRIBUTE_DATA, *LPWIN32_FILE_ATTRIBUTE_DATA;

typedef struct timecaps_tag { UINT wPeriodMin; UINT wPeriodMax; } TIMECAPS, *PTIMECAPS, *LPTIMECAPS;
#define TIMERR_NOERROR 0

#ifdef __cplusplus
extern "C" {
#endif
/* MSVCRT keeps the last Win32 error of a failed CRT file call here */
extern __thread unsigned long _doserrno;
BOOL GetFileAttributesExA(LPCSTR name, GET_FILEEX_INFO_LEVELS level, LPVOID info);
BOOL GetFileAttributesExW(LPCWSTR name, GET_FILEEX_INFO_LEVELS level, LPVOID info);
#define GetFileAttributesEx GetFileAttributesExA
MMRESULT timeGetDevCaps(LPTIMECAPS caps, UINT size);
void keybd_event(BYTE vk, BYTE scan, DWORD flags, ULONG_PTR extra);
int wsprintfW(LPWSTR buf, LPCWSTR fmt, ...);
int wsprintfA(LPSTR buf, LPCSTR fmt, ...);
#define wsprintf wsprintfA
int _eof(int fd);
#ifdef __cplusplus
}
#endif
#define eof _eof
#define strtok_s strtok_r

#if defined(__i386__) || defined(__x86_64__)
#include <cpuid.h>
#include <x86intrin.h>
static inline void w32_cpuid(int info[4], int leaf)
{
	unsigned a = 0, b = 0, c = 0, d = 0;
	__cpuid_count(leaf, 0, a, b, c, d);
	info[0] = a; info[1] = b; info[2] = c; info[3] = d;
}
#undef __cpuid
#define __cpuid w32_cpuid
#else
static inline void __cpuid(int info[4], int leaf) { (void)leaf; info[0] = info[1] = info[2] = info[3] = 0; }
static inline unsigned long long __rdtsc(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (unsigned long long)ts.tv_sec * 1000000000ull + ts.tv_nsec; }
#endif

#ifdef __cplusplus
extern "C" {
#endif
/* called first thing in main(): sets up drives, console and returns a
   Windows-style environment block to use instead of the host one */
char **w32_startup(int argc, char **argv, char **envp);
/* the console renderer blinks attribute bit 7 while (*p & mask) */
void w32_console_set_blink_source(const unsigned char *p, unsigned char mask);
/* text colours: attribute index 0-15 to 0xRRGGBB (the VGA palette registers
   and DAC); the terminal (24-bit colour) and the window use it */
void w32_console_set_palette_source(uint32_t (*fn)(int idx));
/* graphics window for VGA graphics modes (SDL2): the frame source renders
   8-bit pixels and a 256-entry ARGB palette, returning 0 when there is no
   graphics frame. Passing NULL returns to the text display. */
typedef int (*w32_frame_fn)(uint32_t *pixels, int max_w, int max_h, int *w, int *h);	/* 0xAARRGGBB */
int w32_graphics_available(void);
void w32_graphics_show(w32_frame_fn fn);
/* the pointer over the window: events (position 0..1 over the screen,
   buttons bit 0 left, 1 right, 2 middle) and where to draw the DOS mouse
   cursor (returns 0 when it is hidden) */
typedef void (*w32_mouse_event_fn)(int relative, double x, double y, int buttons, int wheel);	/* relative: x, y are window fractions moved */
typedef int (*w32_mouse_cursor_fn)(double *fx, double *fy);
void w32_window_set_mouse(w32_mouse_event_fn event, w32_mouse_cursor_fn cursor);
/* closes the window (and joins its thread) before the program exits, so
   that nothing is still drawing while libraries clean up */
void w32_window_shutdown(void);
FILE *w32_fopen(const char *name, const char *mode);
int w32_remove(const char *name);
int w32_rename(const char *from, const char *to);
int w32_system(const char *cmd);
/* Windows programs on the host (Wine): see w32_core.cpp. Returns the exit
   code, or -1 if the launcher could not be started. */
int w32_windows_launcher_available(const char *launcher);
int w32_run_windows_program(const char *launcher, const char *helper, const char *exe, const char *args,
                            const char *in, const char *out, int append_out, const char *err, int append_err);
#ifdef __cplusplus
}
#endif
#define fopen w32_fopen
#define remove w32_remove
#define rename w32_rename
#define system w32_system

#include "w32_consts.h"

#endif /* WIN32COMPAT_H */
