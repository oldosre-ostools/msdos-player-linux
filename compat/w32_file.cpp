/*
	Win32 compatibility layer: drives, paths and files on POSIX.

	Drive letters come from the Wine prefix ($WINEPREFIX/dosdevices, or
	~/.wine/dosdevices), so the DOS view of the file system is the same
	one Wine programs get: same drive letters, same 8.3 aliases (Wine's
	hash), same hidden/system attributes (the Samba user.DOSATTRIB xattr
	that Wine reads and writes). Without a prefix we use Wine's default
	of Z: = /. MSDOS_DRIVE_<X>=<dir> overrides or adds a single drive.

	Internally all names are UTF-8; the A entry points convert from the
	file-API code page (OEM by default, as SetFileApisToOEM selects).
*/

#include "w32_internal.h"
#include <dirent.h>
#include <sys/statvfs.h>
#include <sys/xattr.h>
#include <sys/ioctl.h>
#include <poll.h>
#include <algorithm>
#include <unordered_map>

/* ------------------------------------------------------------------------
	drives
------------------------------------------------------------------------ */

struct drive_info {
	std::string root;		/* host directory, no trailing slash ("/" for the root) */
	std::vector<std::string> cwd;	/* current directory components (actual host names) */
};

static drive_info drives[26];
static int cur_drive = -1;
static std::mutex fs_lock;
static UINT file_api_cp = 0;	/* 0: ANSI until SetFileApisToOEM */

UINT w32_file_api_cp(void) { return file_api_cp ? file_api_cp : GetOEMCP(); }

static std::string wine_prefix(void)
{
	const char *p = getenv("WINEPREFIX");
	if(p && *p) return p;
	const char *h = getenv("HOME");
	return std::string(h ? h : "") + "/.wine";
}

static std::string normalize_host(const std::string &p)
{
	/* lexical cleanup: //, /./, /../ ; never walks above / */
	std::vector<std::string> parts;
	size_t i = 0;
	while(i <= p.size()) {
		size_t e = p.find('/', i);
		if(e == std::string::npos) e = p.size();
		std::string c = p.substr(i, e - i);
		if(c == "..") {
			if(!parts.empty()) parts.pop_back();
		} else if(!c.empty() && c != ".") {
			parts.push_back(c);
		}
		i = e + 1;
	}
	std::string out;
	for(auto &c : parts) out += "/" + c;
	return out.empty() ? "/" : out;
}

static bool set_drive_root(int d, const char *path)
{
	char real[PATH_MAX];
	struct stat st;
	if(realpath(path, real) == NULL || stat(real, &st) != 0 || !S_ISDIR(st.st_mode)) return false;
	drives[d].root = normalize_host(real);
	drives[d].cwd.clear();
	return true;
}

void w32_file_init(void)
{
	for(int d = 0; d < 26; d++) drives[d] = drive_info();

	/* 1. the Wine prefix's dosdevices: "c:" -> ../drive_c, "z:" -> / */
	std::string dd = wine_prefix() + "/dosdevices";
	if(DIR *dir = opendir(dd.c_str())) {
		while(struct dirent *de = readdir(dir)) {
			const char *n = de->d_name;
			/* "d:" is a drive; "d::" is the raw device behind it */
			if(strlen(n) == 2 && n[1] == ':' && isalpha((unsigned char)n[0])) {
				set_drive_root(toupper((unsigned char)n[0]) - 'A', (dd + "/" + n).c_str());
			}
		}
		closedir(dir);
	}
	/* 2. explicit overrides */
	for(int d = 0; d < 26; d++) {
		char name[] = "MSDOS_DRIVE_X";
		name[12] = (char)('A' + d);
		const char *v = getenv(name);
		if(v && *v) {
			if(!set_drive_root(d, v)) fprintf(stderr, "msdos: %s=%s is not a directory\n", name, v);
		}
	}
	/* 3. Wine's default when nothing is configured */
	bool any = false;
	for(int d = 0; d < 26; d++) if(!drives[d].root.empty()) any = true;
	if(!any) drives['Z' - 'A'].root = "/";

	/* current drive/directory from the host cwd */
	char cwd[PATH_MAX];
	if(getcwd(cwd, sizeof(cwd))) {
		std::string w = w32_host_to_path(cwd);
		if(!w.empty()) {
			cur_drive = toupper((unsigned char)w[0]) - 'A';
			std::string rest = w.substr(3);
			size_t i = 0;
			while(i < rest.size()) {
				size_t e = rest.find('\\', i);
				if(e == std::string::npos) e = rest.size();
				if(e > i) drives[cur_drive].cwd.push_back(rest.substr(i, e - i));
				i = e + 1;
			}
		}
	}
	if(cur_drive < 0) {
		for(int d = 2; d < 26 && cur_drive < 0; d++) if(!drives[d].root.empty()) cur_drive = d;
		for(int d = 0; d < 2 && cur_drive < 0; d++) if(!drives[d].root.empty()) cur_drive = d;
		if(cur_drive >= 0 && chdir(drives[cur_drive].root.c_str()) != 0) {}
	}
}

std::string w32_host_to_path(const std::string &host_in)
{
	std::string host = normalize_host(host_in);
	int best = -1;
	size_t best_len = 0;
	for(int d = 0; d < 26; d++) {
		const std::string &r = drives[d].root;
		if(r.empty()) continue;
		bool match = (r == "/") || host == r || (host.compare(0, r.size(), r) == 0 && host[r.size()] == '/');
		/* longest root wins; on a tie prefer C: and later letters over A:/B: */
		size_t len = (r == "/") ? 0 : r.size();
		if(match && (best < 0 || len > best_len)) {
			best = d;
			best_len = len;
		}
	}
	if(best < 0) return "";
	std::string rest = host.substr(best_len);
	std::string out(1, (char)('A' + best));
	out += ":\\";
	for(size_t i = 0; i < rest.size(); i++) {
		if(rest[i] == '/') {
			if(i == 0) continue;
			out += '\\';
		} else {
			out += rest[i];
		}
	}
	return out;
}

/* ------------------------------------------------------------------------
	names: Wine's 8.3 rules (dlls/ntdll/unix/file.c)
------------------------------------------------------------------------ */

static bool is_invalid_dos_char(wchar_t ch)
{
	static const char invalid[] = "*?<>|\"+=,;[] ~.";
	if((uint16_t)ch > 0x7F || ch == 0xE5) return true;
	return ch != 0 && strchr(invalid, (char)ch) != NULL;
}

static bool is_legal_8dot3_name(const wchar_t *name, int len)
{
	static const char invalid[] = "*?<>|\"+=,;[] :/\\";
	int dot = -1;
	if(len > 12) return false;
	if(len > 0 && name[0] == '.') return (len == 1 || (len == 2 && name[1] == '.'));
	for(int i = 0; i < len; i++) {
		if((uint16_t)name[i] > 0x7F) return false;
		if(strchr(invalid, (char)name[i]) && name[i] != 0) return false;
		if(name[i] == '.') {
			if(dot != -1) return false;
			dot = i;
		}
	}
	if(dot == -1) return len <= 8;
	if(dot > 8) return false;
	return len - dot > 1 && len - dot < 5;
}

static int hash_short_file_name(const wchar_t *name, int length, wchar_t *buffer)
{
	static const char hash_chars[33] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ012345";
	const wchar_t *p, *ext, *end = name + length;
	wchar_t *dst;
	unsigned short hash;
	int i;

	for(p = name, hash = 0xbeef; p < end - 1; p++)
		hash = (hash << 3) ^ (hash >> 5) ^ (uint16_t)w16_towlower(*p) ^ ((uint16_t)w16_towlower(p[1]) << 8);
	hash = (hash << 3) ^ (hash >> 5) ^ (uint16_t)w16_towlower(*p);

	p = name;
	while(*p == '.') ++p;
	for(p = p + 1, ext = NULL; p < end - 1; p++) if(*p == '.') ext = p;

	for(i = 4, p = name, dst = buffer; i > 0; p++) {
		if(p == end || p == ext) break;
		if(*p == '.') continue;
		*dst++ = is_invalid_dos_char(*p) ? L'_' : *p;
		i--;
	}
	while(i-- >= 0) *dst++ = L'~';

	*dst++ = (wchar_t)hash_chars[(hash >> 10) & 0x1f];
	*dst++ = (wchar_t)hash_chars[(hash >> 5) & 0x1f];
	*dst++ = (wchar_t)hash_chars[hash & 0x1f];

	if(ext) {
		*dst++ = L'.';
		for(i = 3, ext++; (i > 0) && ext < end; i--, ext++)
			*dst++ = is_invalid_dos_char(*ext) ? L'_' : *ext;
	}
	return (int)(dst - buffer);
}

/* short alias of a long name ("" when the long name is already 8.3) */
static std::string short_alias(const std::string &long_utf8)
{
	w16str w = w32_utf8_to_w16(long_utf8);
	if(w.empty() || is_legal_8dot3_name(W(w), (int)w.size())) return "";
	wchar_t buf[16];
	int n = hash_short_file_name(W(w), (int)w.size(), buf);
	std::string s;
	for(int i = 0; i < n; i++) s += (char)toupper((unsigned char)buf[i]);	/* all ASCII */
	return s;
}

std::string w32_short_name(const std::string &dir, const std::string &name)
{
	(void)dir;
	return short_alias(name);
}

static bool name_ieq(const std::string &a_utf8, const w16str &b)
{
	w16str a = w32_utf8_to_w16(a_utf8);
	if(a.size() != b.size()) return false;
	for(size_t i = 0; i < a.size(); i++) {
		if(w16_towlower(a[i]) != w16_towlower(b[i])) return false;
	}
	return true;
}

/* directory listings, cached until the directory's mtime changes */
struct dir_cache_entry {
	struct timespec mtime;
	std::vector<std::string> names;
};
static std::unordered_map<std::string, dir_cache_entry> dir_cache;

static const std::vector<std::string> *list_dir(const std::string &dir)
{
	struct stat st;
	if(stat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) return NULL;
	auto it = dir_cache.find(dir);
	if(it != dir_cache.end() && it->second.mtime.tv_sec == st.st_mtim.tv_sec && it->second.mtime.tv_nsec == st.st_mtim.tv_nsec) {
		return &it->second.names;
	}
	DIR *d = opendir(dir.c_str());
	if(!d) return NULL;
	dir_cache_entry e;
	e.mtime = st.st_mtim;
	while(struct dirent *de = readdir(d)) {
		if(strcmp(de->d_name, ".") && strcmp(de->d_name, "..")) e.names.push_back(de->d_name);
	}
	closedir(d);
	if(dir_cache.size() > 256) dir_cache.clear();
	auto &slot = dir_cache[dir];
	slot = std::move(e);
	return &slot.names;
}

static std::string join_host(const std::string &dir, const std::string &name)
{
	return dir == "/" ? "/" + name : dir + "/" + name;
}

/* find `comp` in host directory `dir` the way Wine's lookup_unix_name does */
static bool find_entry(const std::string &dir, const std::string &comp, std::string &actual)
{
	struct stat st;
	if(lstat(join_host(dir, comp).c_str(), &st) == 0) {
		actual = comp;
		return true;
	}
	const std::vector<std::string> *names = list_dir(dir);
	if(!names) return false;
	w16str wc = w32_utf8_to_w16(comp);
	for(auto &n : *names) {
		if(name_ieq(n, wc)) {
			actual = n;
			return true;
		}
	}
	bool maybe_short = is_legal_8dot3_name(W(wc), (int)wc.size()) && wc.size() >= 8 && wc[4] == u'~';
	if(maybe_short) {
		for(auto &n : *names) {
			std::string s = short_alias(n);
			if(!s.empty() && strcasecmp(s.c_str(), comp.c_str()) == 0) {
				actual = n;
				return true;
			}
		}
	}
	return false;
}

/* ------------------------------------------------------------------------
	Win32 path parsing
------------------------------------------------------------------------ */

enum path_kind { PK_FILE, PK_NUL, PK_CON, PK_CONIN, PK_CONOUT, PK_DEVICE, PK_BAD };

struct parsed_path {
	path_kind kind;
	int drive;
	std::vector<std::string> comps;	/* absolute, normalised, as written */
	bool trailing_sep;
};

static bool is_sep(char c) { return c == '\\' || c == '/'; }

static path_kind device_kind(const std::string &comp)
{
	/* DOS device names are devices in any directory, with any extension */
	std::string base = comp.substr(0, comp.find('.'));
	while(!base.empty() && base.back() == ' ') base.pop_back();
	const char *b = base.c_str();
	if(strcasecmp(b, "NUL") == 0) return PK_NUL;
	if(strcasecmp(b, "CON") == 0) return PK_CON;
	if(strcasecmp(b, "CONIN$") == 0) return PK_CONIN;
	if(strcasecmp(b, "CONOUT$") == 0) return PK_CONOUT;
	if(strcasecmp(b, "AUX") == 0 || strcasecmp(b, "PRN") == 0) return PK_DEVICE;
	if((strncasecmp(b, "COM", 3) == 0 || strncasecmp(b, "LPT", 3) == 0) && b[3] >= '1' && b[3] <= '9' && b[4] == 0) return PK_DEVICE;
	return PK_FILE;
}

static parsed_path parse_win32(const std::string &in)
{
	parsed_path pp;
	pp.kind = PK_FILE;
	pp.drive = cur_drive;
	pp.trailing_sep = false;
	std::string p = in;

	if(p.size() >= 4 && is_sep(p[0]) && is_sep(p[1]) && p[2] == '?' && is_sep(p[3])) p = p.substr(4);
	else if(p.size() >= 4 && is_sep(p[0]) && is_sep(p[1]) && p[2] == '.' && is_sep(p[3])) {
		std::string dev = p.substr(4);
		pp.kind = device_kind(dev);
		if(pp.kind == PK_FILE) pp.kind = PK_BAD;	/* \\.\A: and friends */
		return pp;
	} else if(p.size() >= 2 && is_sep(p[0]) && is_sep(p[1])) {
		pp.kind = PK_BAD;	/* UNC: no network shares here */
		return pp;
	}

	size_t pos = 0;
	bool absolute = false;
	if(p.size() >= 2 && p[1] == ':' && isalpha((unsigned char)p[0])) {
		pp.drive = toupper((unsigned char)p[0]) - 'A';
		pos = 2;
	}
	if(pos < p.size() && is_sep(p[pos])) absolute = true;
	if(pp.drive < 0 || pp.drive >= 26) {
		pp.kind = PK_BAD;
		return pp;
	}
	if(!absolute) pp.comps = drives[pp.drive].cwd;

	while(pos <= p.size()) {
		size_t e = pos;
		while(e < p.size() && !is_sep(p[e])) e++;
		std::string c = p.substr(pos, e - pos);
		if(c == "..") {
			if(!pp.comps.empty()) pp.comps.pop_back();
		} else if(c != "." && !c.empty()) {
			/* Win32 strips trailing dots and spaces from components */
			while(!c.empty() && (c.back() == '.' || c.back() == ' ')) c.pop_back();
			if(!c.empty()) pp.comps.push_back(c);
		}
		if(e >= p.size()) break;
		pos = e + 1;
	}
	pp.trailing_sep = !p.empty() && is_sep(p.back());
	if(!pp.comps.empty()) {
		path_kind k = device_kind(pp.comps.back());
		if(k != PK_FILE) pp.kind = k;
	}
	return pp;
}

static std::string parsed_to_win32(const parsed_path &pp)
{
	std::string out(1, (char)('A' + pp.drive));
	out += ":\\";
	for(size_t i = 0; i < pp.comps.size(); i++) {
		if(i) out += '\\';
		out += pp.comps[i];
	}
	return out;
}

/* resolve a parsed path to a host path; `actual` receives the on-disk names */
static bool resolve(const parsed_path &pp, std::string &host, std::vector<std::string> *actual, bool must_exist_parent)
{
	if(pp.kind == PK_BAD) { SetLastError(ERROR_BAD_NETPATH); return false; }
	if(pp.kind == PK_NUL) { host = "/dev/null"; return true; }
	if(pp.kind == PK_CON || pp.kind == PK_CONIN || pp.kind == PK_CONOUT) { host = "/dev/tty"; return true; }
	if(pp.kind == PK_DEVICE) { SetLastError(ERROR_FILE_NOT_FOUND); return false; }
	if(drives[pp.drive].root.empty()) { SetLastError(ERROR_PATH_NOT_FOUND); return false; }
	host = drives[pp.drive].root;
	if(actual) actual->clear();
	std::lock_guard<std::mutex> g(fs_lock);
	for(size_t i = 0; i < pp.comps.size(); i++) {
		bool last = (i + 1 == pp.comps.size());
		std::string found;
		if(find_entry(host, pp.comps[i], found)) {
			host = join_host(host, found);
			if(actual) actual->push_back(found);
			if(!last) {
				struct stat st;
				if(stat(host.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
					SetLastError(ERROR_PATH_NOT_FOUND);
					return false;
				}
			}
		} else if(last || !must_exist_parent) {
			host = join_host(host, pp.comps[i]);
			if(actual) actual->push_back(pp.comps[i]);
		} else {
			SetLastError(ERROR_PATH_NOT_FOUND);
			return false;
		}
	}
	return true;
}

bool w32_path_to_host(const char *win32_path, std::string &host, bool must_exist_parent)
{
	std::string u = w32_mb_to_utf8(win32_path, w32_file_api_cp());
	return resolve(parse_win32(u), host, NULL, must_exist_parent);
}

bool w32_wpath_to_host(const wchar_t *win32_path, std::string &host, bool must_exist_parent)
{
	return resolve(parse_win32(w32_w16_to_utf8(win32_path)), host, NULL, must_exist_parent);
}

static bool host_from_a(LPCSTR name, std::string &host)
{
	if(name == NULL || *name == 0) { SetLastError(ERROR_PATH_NOT_FOUND); return false; }
	return w32_path_to_host(name, host);
}
static bool host_from_w(LPCWSTR name, std::string &host)
{
	if(name == NULL || *name == 0) { SetLastError(ERROR_PATH_NOT_FOUND); return false; }
	return w32_wpath_to_host(name, host);
}

/* not-found error depends on whether the parent exists */
static void set_not_found(const std::string &host)
{
	std::string parent = host.substr(0, host.rfind('/'));
	if(parent.empty()) parent = "/";
	struct stat st;
	SetLastError((stat(parent.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) ? ERROR_FILE_NOT_FOUND : ERROR_PATH_NOT_FOUND);
}

/* ------------------------------------------------------------------------
	attributes and times
------------------------------------------------------------------------ */

#define DOSATTRIB_XATTR "user.DOSATTRIB"
#define XATTR_ATTRIBS_MASK (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)

static DWORD xattr_dos_attrib(const std::string &host)
{
	char data[65];
	ssize_t n = getxattr(host.c_str(), DOSATTRIB_XATTR, data, sizeof(data) - 1);
	if(n > 2 && data[0] == '0' && data[1] == 'x') {
		data[n] = 0;
		char *end;
		long v = strtol(data, &end, 16);
		if(!*end) return (DWORD)v & XATTR_ATTRIBS_MASK;
	}
	return 0;
}

DWORD w32_attributes_from_stat(const std::string &host, const struct stat *st)
{
	DWORD a = S_ISDIR(st->st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_ARCHIVE;
	if(!(st->st_mode & (S_IWUSR | S_IWGRP | S_IWOTH))) a |= FILE_ATTRIBUTE_READONLY;
	a |= xattr_dos_attrib(host);
	/* Wine hides dot files unless ShowDotFiles is set */
	size_t s = host.rfind('/');
	const char *base = host.c_str() + (s == std::string::npos ? 0 : s + 1);
	if(base[0] == '.' && strcmp(base, ".") && strcmp(base, "..")) a |= FILE_ATTRIBUTE_HIDDEN;
	return a;
}

static bool set_attributes_host(const std::string &host, DWORD attr)
{
	struct stat st;
	if(stat(host.c_str(), &st) != 0) { set_not_found(host); return false; }
	if(!S_ISDIR(st.st_mode)) {
		mode_t m = st.st_mode & 07777;
		if(attr & FILE_ATTRIBUTE_READONLY) {
			m &= ~(S_IWUSR | S_IWGRP | S_IWOTH);
		} else if(!(m & (S_IWUSR | S_IWGRP | S_IWOTH))) {
			mode_t mask = umask(0);
			umask(mask);
			m |= (S_IWUSR | S_IWGRP | S_IWOTH) & ~mask;
		}
		if(chmod(host.c_str(), m) != 0) { w32_set_errno_error(errno); return false; }
	}
	attr &= XATTR_ATTRIBS_MASK;
	if(attr) {
		char data[16];
		int n = snprintf(data, sizeof(data), "0x%x", attr);
		setxattr(host.c_str(), DOSATTRIB_XATTR, data, n, 0);	/* ENOTSUP is fine, as in Wine */
	} else {
		removexattr(host.c_str(), DOSATTRIB_XATTR);
	}
	return true;
}

static void stat_times(const struct stat *st, FILETIME *c, FILETIME *a, FILETIME *w)
{
	/* no portable birth time: Wine reports the change time... we use the
	   earlier of mtime/ctime so freshly copied files look sensible */
	if(c) w32_timespec_to_filetime(st->st_mtim.tv_sec < st->st_ctim.tv_sec ? &st->st_mtim : &st->st_ctim, c);
	if(a) w32_timespec_to_filetime(&st->st_atim, a);
	if(w) w32_timespec_to_filetime(&st->st_mtim, w);
}

/* ------------------------------------------------------------------------
	CreateFile and handle I/O
------------------------------------------------------------------------ */

static HANDLE create_file_host(const std::string &host, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags)
{
	(void)share;
	struct stat st;
	bool exists = stat(host.c_str(), &st) == 0;
	bool is_dir = exists && S_ISDIR(st.st_mode);

	int oflags = O_CLOEXEC;
	if(sa && sa->bInheritHandle) oflags &= ~O_CLOEXEC;
	bool want_write = access & (GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA | FILE_APPEND_DATA);
	bool want_read = access & (GENERIC_READ | GENERIC_ALL | FILE_READ_DATA | GENERIC_EXECUTE);
	if(is_dir) {
		if(!(flags & FILE_FLAG_BACKUP_SEMANTICS) || want_write) {
			SetLastError(ERROR_ACCESS_DENIED);
			return INVALID_HANDLE_VALUE;
		}
		oflags |= O_RDONLY | O_DIRECTORY;
	} else if(want_write && want_read) {
		oflags |= O_RDWR;
	} else if(want_write) {
		oflags |= O_WRONLY;
	} else {
		oflags |= O_RDONLY;
	}
	switch(disp) {
	case CREATE_NEW: oflags |= O_CREAT | O_EXCL; break;
	case CREATE_ALWAYS: oflags |= O_CREAT | (is_dir ? 0 : O_TRUNC); break;
	case OPEN_EXISTING: break;
	case OPEN_ALWAYS: oflags |= O_CREAT; break;
	case TRUNCATE_EXISTING: oflags |= O_TRUNC; break;
	default: SetLastError(ERROR_INVALID_PARAMETER); return INVALID_HANDLE_VALUE;
	}
	if((oflags & O_TRUNC) && (oflags & O_ACCMODE) == O_RDONLY) {
		oflags = (oflags & ~O_ACCMODE) | O_RDWR;
	}
	/* write-only access to a read-only file fails on Windows; mirror it */
	mode_t mode = (flags & FILE_ATTRIBUTE_READONLY) ? 0444 : 0666;
	int fd = open(host.c_str(), oflags, mode);
	if(fd < 0) {
		int e = errno;
		if(e == ENOENT) set_not_found(host);
		else if(e == EEXIST) SetLastError(ERROR_FILE_EXISTS);
		else w32_set_errno_error(e);
		return INVALID_HANDLE_VALUE;
	}
	if(!exists && (flags & XATTR_ATTRIBS_MASK)) {
		set_attributes_host(host, flags & (XATTR_ATTRIBS_MASK | FILE_ATTRIBUTE_READONLY));
	}
	w32_file *f = new w32_file();
	f->fd = fd;
	f->owns_fd = true;
	f->host_path = host;
	f->delete_on_close = (flags & FILE_FLAG_DELETE_ON_CLOSE) != 0;
	f->append = (access & FILE_APPEND_DATA) && !(access & (GENERIC_WRITE | FILE_WRITE_DATA));
	HANDLE h = w32_register_object(f);
	SetLastError((exists && (disp == OPEN_ALWAYS || disp == CREATE_ALWAYS)) ? ERROR_ALREADY_EXISTS : ERROR_SUCCESS);
	return h;
}

static HANDLE create_file_parsed(const parsed_path &pp, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags)
{
	if(pp.kind == PK_CONIN) return w32_console_open_in();
	if(pp.kind == PK_CONOUT) return w32_console_open_out();
	if(pp.kind == PK_CON) {
		return (access & GENERIC_WRITE) ? w32_console_open_out() : w32_console_open_in();
	}
	std::string host;
	if(!resolve(pp, host, NULL, true)) return INVALID_HANDLE_VALUE;
	return create_file_host(host, access, share, sa, disp, flags);
}

extern "C" HANDLE CreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE templ)
{
	(void)templ;
	if(name == NULL || *name == 0) { SetLastError(ERROR_PATH_NOT_FOUND); return INVALID_HANDLE_VALUE; }
	return create_file_parsed(parse_win32(w32_mb_to_utf8(name, w32_file_api_cp())), access, share, sa, disp, flags);
}

extern "C" HANDLE CreateFileW(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE templ)
{
	(void)templ;
	if(name == NULL || *name == 0) { SetLastError(ERROR_PATH_NOT_FOUND); return INVALID_HANDLE_VALUE; }
	return create_file_parsed(parse_win32(w32_w16_to_utf8(name)), access, share, sa, disp, flags);
}

extern "C" BOOL ReadFile(HANDLE h, LPVOID buf, DWORD len, LPDWORD nread, LPOVERLAPPED ov)
{
	(void)ov;
	w32_object *o = w32_get(h);
	if(o && o->type == W32_CONSOLE_IN) return ReadConsoleA(h, buf, len, nread, NULL);
	int fd = w32_fd_from_handle(h);
	if(fd < 0) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
	ssize_t n;
	do { n = read(fd, buf, len); } while(n < 0 && errno == EINTR);
	if(n < 0) {
		if(nread) *nread = 0;
		w32_set_errno_error(errno);
		return FALSE;
	}
	if(nread) *nread = (DWORD)n;
	return TRUE;
}

extern "C" BOOL WriteFile(HANDLE h, LPCVOID buf, DWORD len, LPDWORD written, LPOVERLAPPED ov)
{
	(void)ov;
	w32_object *o = w32_get(h);
	if(o && o->type == W32_CONSOLE_OUT) return WriteConsoleA(h, buf, len, written, NULL);
	w32_file *f = w32_get_as<w32_file>(h, W32_FILE);
	if(!f) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
	if(f->append) lseek(f->fd, 0, SEEK_END);
	const char *p = (const char *)buf;
	DWORD done = 0;
	while(done < len) {
		ssize_t n = write(f->fd, p + done, len - done);
		if(n < 0) {
			if(errno == EINTR) continue;
			if(written) *written = done;
			w32_set_errno_error(errno);
			return FALSE;
		}
		done += (DWORD)n;
	}
	if(written) *written = done;
	return TRUE;
}

extern "C" DWORD SetFilePointer(HANDLE h, LONG dist, PLONG dist_high, DWORD method)
{
	int fd = w32_fd_from_handle(h);
	if(fd < 0) { SetLastError(ERROR_INVALID_HANDLE); return INVALID_SET_FILE_POINTER; }
	int64_t off = dist_high ? (((int64_t)*dist_high << 32) | (uint32_t)dist) : (int64_t)dist;
	int whence = method == FILE_BEGIN ? SEEK_SET : method == FILE_CURRENT ? SEEK_CUR : SEEK_END;
	if(whence == SEEK_SET && off < 0) { SetLastError(ERROR_NEGATIVE_SEEK); return INVALID_SET_FILE_POINTER; }
	off_t r = lseek(fd, (off_t)off, whence);
	if(r < 0) {
		SetLastError(errno == EINVAL ? ERROR_NEGATIVE_SEEK : w32_map_errno(errno));
		return INVALID_SET_FILE_POINTER;
	}
	if(dist_high) *dist_high = (LONG)((int64_t)r >> 32);
	SetLastError(ERROR_SUCCESS);
	return (DWORD)r;
}

extern "C" BOOL SetEndOfFile(HANDLE h)
{
	int fd = w32_fd_from_handle(h);
	if(fd < 0) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
	off_t pos = lseek(fd, 0, SEEK_CUR);
	if(pos < 0 || ftruncate(fd, pos) != 0) { w32_set_errno_error(errno); return FALSE; }
	return TRUE;
}

extern "C" DWORD GetFileSize(HANDLE h, LPDWORD high)
{
	int fd = w32_fd_from_handle(h);
	struct stat st;
	if(fd < 0 || fstat(fd, &st) != 0) { SetLastError(ERROR_INVALID_HANDLE); return INVALID_FILE_SIZE; }
	/* a console fails here while NUL succeeds: msdos.cpp relies on that to
	   tell CON from NUL, since isatty() is true for both on Windows */
	if(isatty(fd)) { SetLastError(ERROR_INVALID_FUNCTION); return INVALID_FILE_SIZE; }
	uint64_t sz = S_ISREG(st.st_mode) ? (uint64_t)st.st_size : 0;
	if(high) *high = (DWORD)(sz >> 32);
	SetLastError(ERROR_SUCCESS);
	return (DWORD)sz;
}

extern "C" DWORD GetFileType(HANDLE h)
{
	w32_object *o = w32_get(h);
	if(o && (o->type == W32_CONSOLE_IN || o->type == W32_CONSOLE_OUT)) return FILE_TYPE_CHAR;
	int fd = w32_fd_from_handle(h);
	struct stat st;
	if(fd < 0 || fstat(fd, &st) != 0) { SetLastError(ERROR_INVALID_HANDLE); return FILE_TYPE_UNKNOWN; }
	if(S_ISREG(st.st_mode) || S_ISDIR(st.st_mode) || S_ISBLK(st.st_mode)) return FILE_TYPE_DISK;
	if(S_ISCHR(st.st_mode)) return FILE_TYPE_CHAR;
	return FILE_TYPE_PIPE;
}

extern "C" BOOL GetFileTime(HANDLE h, LPFILETIME c, LPFILETIME a, LPFILETIME w)
{
	int fd = w32_fd_from_handle(h);
	struct stat st;
	if(fd < 0 || fstat(fd, &st) != 0) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
	stat_times(&st, c, a, w);
	return TRUE;
}

extern "C" BOOL SetFileTime(HANDLE h, const FILETIME *c, const FILETIME *a, const FILETIME *w)
{
	(void)c;
	int fd = w32_fd_from_handle(h);
	if(fd < 0) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
	struct timespec ts[2];
	ts[0].tv_nsec = ts[1].tv_nsec = UTIME_OMIT;
	ts[0].tv_sec = ts[1].tv_sec = 0;
	if(a && (a->dwLowDateTime || a->dwHighDateTime)) w32_filetime_to_timespec(a, &ts[0]);
	if(w && (w->dwLowDateTime || w->dwHighDateTime)) w32_filetime_to_timespec(w, &ts[1]);
	if(futimens(fd, ts) != 0) { w32_set_errno_error(errno); return FALSE; }
	return TRUE;
}

static DWORD volume_serial(int drive);

extern "C" BOOL GetFileInformationByHandle(HANDLE h, LPBY_HANDLE_FILE_INFORMATION info)
{
	w32_file *f = w32_get_as<w32_file>(h, W32_FILE);
	struct stat st;
	if(!f || fstat(f->fd, &st) != 0) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
	memset(info, 0, sizeof(*info));
	info->dwFileAttributes = f->host_path.empty() ? (S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_ARCHIVE) : w32_attributes_from_stat(f->host_path, &st);
	stat_times(&st, &info->ftCreationTime, &info->ftLastAccessTime, &info->ftLastWriteTime);
	info->nFileSizeHigh = (DWORD)((uint64_t)st.st_size >> 32);
	info->nFileSizeLow = (DWORD)st.st_size;
	info->nNumberOfLinks = (DWORD)st.st_nlink;
	info->nFileIndexHigh = (DWORD)((uint64_t)st.st_ino >> 32);
	info->nFileIndexLow = (DWORD)st.st_ino;
	info->dwVolumeSerialNumber = (DWORD)st.st_dev;
	return TRUE;
}

extern "C" BOOL FlushFileBuffers(HANDLE h)
{
	int fd = w32_fd_from_handle(h);
	if(fd < 0) return w32_console_is_handle(h) ? TRUE : (SetLastError(ERROR_INVALID_HANDLE), FALSE);
	fsync(fd);
	return TRUE;
}

static BOOL do_lock(HANDLE h, DWORD off_lo, DWORD off_hi, DWORD len_lo, DWORD len_hi, short type)
{
	int fd = w32_fd_from_handle(h);
	if(fd < 0) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
	struct flock fl;
	memset(&fl, 0, sizeof(fl));
	fl.l_type = type;
	fl.l_whence = SEEK_SET;
	fl.l_start = (off_t)(((uint64_t)off_hi << 32) | off_lo);
	fl.l_len = (off_t)(((uint64_t)len_hi << 32) | len_lo);
	if(fl.l_len == 0) return TRUE;
	if(fl.l_start < 0 || fl.l_len < 0) fl.l_len = 0;	/* beyond off_t: lock to EOF */
#ifdef F_OFD_SETLK
	/* open-file-description locks conflict between handles of one process,
	   like Win32 byte-range locks do */
	int cmd = F_OFD_SETLK;
#else
	int cmd = F_SETLK;
#endif
	if(fcntl(fd, cmd, &fl) != 0) {
		if(errno == EINVAL && cmd != F_SETLK && fcntl(fd, F_SETLK, &fl) == 0) return TRUE;
		SetLastError(type == F_UNLCK ? ERROR_NOT_LOCKED : ERROR_LOCK_VIOLATION);
		return FALSE;
	}
	return TRUE;
}

extern "C" BOOL LockFile(HANDLE h, DWORD off_lo, DWORD off_hi, DWORD len_lo, DWORD len_hi)
{
	int fd = w32_fd_from_handle(h);
	int acc = fd >= 0 ? (fcntl(fd, F_GETFL) & O_ACCMODE) : O_RDWR;
	/* a write lock needs a writable fd; DOS lets read-only handles lock too */
	return do_lock(h, off_lo, off_hi, len_lo, len_hi, acc == O_RDONLY ? F_RDLCK : F_WRLCK);
}
extern "C" BOOL UnlockFile(HANDLE h, DWORD off_lo, DWORD off_hi, DWORD len_lo, DWORD len_hi)
{
	return do_lock(h, off_lo, off_hi, len_lo, len_hi, F_UNLCK);
}

extern "C" BOOL SetHandleInformation(HANDLE h, DWORD mask, DWORD flags)
{
	int fd = w32_fd_from_handle(h);
	if(fd < 0) return w32_console_is_handle(h) ? TRUE : FALSE;
	if(mask & HANDLE_FLAG_INHERIT) {
		int fl = fcntl(fd, F_GETFD);
		if(flags & HANDLE_FLAG_INHERIT) fl &= ~FD_CLOEXEC;
		else fl |= FD_CLOEXEC;
		fcntl(fd, F_SETFD, fl);
	}
	return TRUE;
}

extern "C" BOOL DuplicateHandle(HANDLE sp, HANDLE h, HANDLE tp, LPHANDLE out, DWORD access, BOOL inherit, DWORD options)
{
	(void)sp; (void)tp; (void)access; (void)options;
	if(w32_console_is_handle(h)) { *out = h; return TRUE; }
	int fd = w32_fd_from_handle(h);
	if(fd < 0) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
	int nfd = fcntl(fd, inherit ? F_DUPFD : F_DUPFD_CLOEXEC, 0);
	if(nfd < 0) { w32_set_errno_error(errno); return FALSE; }
	*out = w32_file_handle_for_fd(nfd, true);
	return TRUE;
}

extern "C" BOOL CreatePipe(PHANDLE rd, PHANDLE wr, LPSECURITY_ATTRIBUTES sa, DWORD size)
{
	(void)size;
	int fds[2];
	if(w32_pipe(fds, (sa && sa->bInheritHandle) ? 0 : O_CLOEXEC) != 0) { w32_set_errno_error(errno); return FALSE; }
	*rd = w32_file_handle_for_fd(fds[0], true);
	*wr = w32_file_handle_for_fd(fds[1], true);
	return TRUE;
}

extern "C" BOOL PeekNamedPipe(HANDLE h, LPVOID buf, DWORD size, LPDWORD nread, LPDWORD avail, LPDWORD left)
{
	(void)buf; (void)size;
	int fd = w32_fd_from_handle(h);
	if(fd < 0) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
	int n = 0;
	if(ioctl(fd, FIONREAD, &n) != 0) n = 0;
	if(n == 0) {
		/* distinguish "empty" from "writer closed" like Windows does */
		struct pollfd pfd = {fd, POLLIN, 0};
		if(poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLHUP)) { SetLastError(ERROR_BROKEN_PIPE); return FALSE; }
	}
	if(nread) *nread = 0;
	if(avail) *avail = (DWORD)n;
	if(left) *left = 0;
	return TRUE;
}

extern "C" BOOL DeviceIoControl(HANDLE h, DWORD code, LPVOID in, DWORD in_size, LPVOID out, DWORD out_size, LPDWORD returned, LPOVERLAPPED ov)
{
	(void)h; (void)code; (void)in; (void)in_size; (void)out; (void)out_size; (void)ov;
	if(returned) *returned = 0;
	SetLastError(ERROR_NOT_SUPPORTED);
	return FALSE;
}

/* ------------------------------------------------------------------------
	names, attributes, directories
------------------------------------------------------------------------ */

static DWORD get_attributes_host(const std::string &host)
{
	struct stat st;
	if(stat(host.c_str(), &st) != 0) {
		set_not_found(host);
		return INVALID_FILE_ATTRIBUTES;
	}
	return w32_attributes_from_stat(host, &st);
}

extern "C" DWORD GetFileAttributesA(LPCSTR name)
{
	std::string host;
	if(!host_from_a(name, host)) return INVALID_FILE_ATTRIBUTES;
	return get_attributes_host(host);
}
extern "C" DWORD GetFileAttributesW(LPCWSTR name)
{
	std::string host;
	if(!host_from_w(name, host)) return INVALID_FILE_ATTRIBUTES;
	return get_attributes_host(host);
}

static BOOL get_attributes_ex(const std::string &host, LPVOID info)
{
	struct stat st;
	if(stat(host.c_str(), &st) != 0) { set_not_found(host); return FALSE; }
	LPWIN32_FILE_ATTRIBUTE_DATA d = (LPWIN32_FILE_ATTRIBUTE_DATA)info;
	d->dwFileAttributes = w32_attributes_from_stat(host, &st);
	stat_times(&st, &d->ftCreationTime, &d->ftLastAccessTime, &d->ftLastWriteTime);
	uint64_t sz = S_ISDIR(st.st_mode) ? 0 : (uint64_t)st.st_size;
	d->nFileSizeHigh = (DWORD)(sz >> 32);
	d->nFileSizeLow = (DWORD)sz;
	return TRUE;
}
extern "C" BOOL GetFileAttributesExA(LPCSTR name, GET_FILEEX_INFO_LEVELS level, LPVOID info)
{
	(void)level;
	std::string host;
	return host_from_a(name, host) && get_attributes_ex(host, info);
}
extern "C" BOOL GetFileAttributesExW(LPCWSTR name, GET_FILEEX_INFO_LEVELS level, LPVOID info)
{
	(void)level;
	std::string host;
	return host_from_w(name, host) && get_attributes_ex(host, info);
}

extern "C" BOOL SetFileAttributesA(LPCSTR name, DWORD attr)
{
	std::string host;
	return host_from_a(name, host) && set_attributes_host(host, attr);
}
extern "C" BOOL SetFileAttributesW(LPCWSTR name, DWORD attr)
{
	std::string host;
	return host_from_w(name, host) && set_attributes_host(host, attr);
}

extern "C" DWORD w32_GetCompressedFileSizeA(LPCSTR name, LPDWORD high)
{
	std::string host;
	struct stat st;
	if(!host_from_a(name, host) || stat(host.c_str(), &st) != 0) { SetLastError(ERROR_FILE_NOT_FOUND); return INVALID_FILE_SIZE; }
	uint64_t sz = (uint64_t)st.st_blocks * 512;
	if(high) *high = (DWORD)(sz >> 32);
	return (DWORD)sz;
}
extern "C" DWORD w32_GetCompressedFileSizeW(LPCWSTR name, LPDWORD high)
{
	std::string host;
	struct stat st;
	if(!host_from_w(name, host) || stat(host.c_str(), &st) != 0) { SetLastError(ERROR_FILE_NOT_FOUND); return INVALID_FILE_SIZE; }
	uint64_t sz = (uint64_t)st.st_blocks * 512;
	if(high) *high = (DWORD)(sz >> 32);
	return (DWORD)sz;
}

static BOOL delete_host(const std::string &host)
{
	struct stat st;
	if(lstat(host.c_str(), &st) != 0) { set_not_found(host); return FALSE; }
	if(S_ISDIR(st.st_mode)) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
	/* Windows refuses to delete read-only files */
	if(!S_ISLNK(st.st_mode) && !(st.st_mode & (S_IWUSR | S_IWGRP | S_IWOTH))) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
	if(unlink(host.c_str()) != 0) { w32_set_errno_error(errno); return FALSE; }
	return TRUE;
}
extern "C" BOOL DeleteFileA(LPCSTR name) { std::string h; return host_from_a(name, h) && delete_host(h); }
extern "C" BOOL DeleteFileW(LPCWSTR name) { std::string h; return host_from_w(name, h) && delete_host(h); }

static BOOL copy_host(const std::string &from, const std::string &to, bool fail_if_exists)
{
	int in = open(from.c_str(), O_RDONLY | O_CLOEXEC);
	if(in < 0) { set_not_found(from); return FALSE; }
	struct stat st;
	fstat(in, &st);
	int out = open(to.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC | (fail_if_exists ? O_EXCL : O_TRUNC), st.st_mode & 0777);
	if(out < 0) {
		int e = errno;
		close(in);
		SetLastError(e == EEXIST ? ERROR_FILE_EXISTS : w32_map_errno(e));
		return FALSE;
	}
	char buf[65536];
	ssize_t n;
	while((n = read(in, buf, sizeof(buf))) > 0) {
		if(write(out, buf, n) != n) { int e = errno; close(in); close(out); w32_set_errno_error(e); return FALSE; }
	}
	struct timespec ts[2] = {st.st_atim, st.st_mtim};
	futimens(out, ts);
	close(in);
	close(out);
	return TRUE;
}

extern "C" BOOL CopyFileA(LPCSTR from, LPCSTR to, BOOL fail_if_exists)
{
	std::string hf, ht;
	return host_from_a(from, hf) && host_from_a(to, ht) && copy_host(hf, ht, fail_if_exists != 0);
}

static BOOL move_host(const std::string &from, const std::string &to, DWORD flags)
{
	struct stat st;
	if(lstat(from.c_str(), &st) != 0) { set_not_found(from); return FALSE; }
	struct stat dst;
	/* renaming to a different case of the same name is allowed */
	bool same = lstat(to.c_str(), &dst) == 0 && dst.st_ino == st.st_ino && dst.st_dev == st.st_dev;
	if(!same && lstat(to.c_str(), &dst) == 0) {
		if(!(flags & MOVEFILE_REPLACE_EXISTING) || S_ISDIR(dst.st_mode)) { SetLastError(ERROR_ALREADY_EXISTS); return FALSE; }
	}
	if(rename(from.c_str(), to.c_str()) == 0) return TRUE;
	if(errno == EXDEV && (flags & MOVEFILE_COPY_ALLOWED) && !S_ISDIR(st.st_mode)) {
		if(copy_host(from, to, false) && unlink(from.c_str()) == 0) return TRUE;
		return FALSE;
	}
	w32_set_errno_error(errno);
	return FALSE;
}

extern "C" BOOL MoveFileExA(LPCSTR from, LPCSTR to, DWORD flags)
{
	std::string hf, ht;
	if(!host_from_a(from, hf)) return FALSE;
	/* the destination keeps the case the caller wrote */
	parsed_path pp = parse_win32(w32_mb_to_utf8(to, w32_file_api_cp()));
	if(pp.comps.empty()) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
	std::string last = pp.comps.back();
	pp.comps.pop_back();
	std::string parent;
	if(!resolve(pp, parent, NULL, true)) return FALSE;
	std::string found;
	std::string target = join_host(parent, last);
	{
		std::lock_guard<std::mutex> g(fs_lock);
		if(find_entry(parent, last, found) && found != last) {
			/* an existing entry under another case/short name */
			struct stat a, b;
			if(lstat(hf.c_str(), &a) == 0 && lstat(join_host(parent, found).c_str(), &b) == 0 && !(a.st_ino == b.st_ino && a.st_dev == b.st_dev)) {
				target = join_host(parent, found);
			}
		}
	}
	return move_host(hf, target, flags);
}
extern "C" BOOL MoveFileA(LPCSTR from, LPCSTR to) { return MoveFileExA(from, to, MOVEFILE_COPY_ALLOWED); }

extern "C" BOOL CreateDirectoryA(LPCSTR name, LPSECURITY_ATTRIBUTES sa)
{
	(void)sa;
	std::string host;
	if(!host_from_a(name, host)) return FALSE;
	if(mkdir(host.c_str(), 0777) != 0) {
		SetLastError(errno == EEXIST ? ERROR_ALREADY_EXISTS : errno == ENOENT ? ERROR_PATH_NOT_FOUND : w32_map_errno(errno));
		return FALSE;
	}
	return TRUE;
}

extern "C" BOOL RemoveDirectoryA(LPCSTR name)
{
	std::string host;
	if(!host_from_a(name, host)) return FALSE;
	if(rmdir(host.c_str()) != 0) {
		SetLastError(errno == ENOENT ? ERROR_PATH_NOT_FOUND : errno == ENOTDIR ? ERROR_DIRECTORY : w32_map_errno(errno));
		return FALSE;
	}
	return TRUE;
}

/* ------------------------------------------------------------------------
	current directory
------------------------------------------------------------------------ */

static bool set_cwd_parsed(const parsed_path &pp, bool change_drive)
{
	std::string host;
	std::vector<std::string> actual;
	if(pp.kind != PK_FILE) { SetLastError(ERROR_DIRECTORY); return false; }
	if(!resolve(pp, host, &actual, true)) return false;
	struct stat st;
	if(stat(host.c_str(), &st) != 0) { SetLastError(ERROR_PATH_NOT_FOUND); return false; }
	if(!S_ISDIR(st.st_mode)) { SetLastError(ERROR_DIRECTORY); return false; }
	if(access(host.c_str(), X_OK) != 0) { SetLastError(ERROR_ACCESS_DENIED); return false; }
	drives[pp.drive].cwd = actual;
	if(change_drive || pp.drive == cur_drive) {
		cur_drive = pp.drive;
		if(chdir(host.c_str()) != 0) {}
	}
	return true;
}

extern "C" BOOL SetCurrentDirectoryA(LPCSTR name)
{
	if(!name || !*name) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
	return set_cwd_parsed(parse_win32(w32_mb_to_utf8(name, w32_file_api_cp())), true);
}

static std::string drive_cwd_win32(int d)
{
	parsed_path pp;
	pp.drive = d;
	pp.comps = drives[d].cwd;
	return parsed_to_win32(pp);
}

static DWORD copy_out_a(const std::string &utf8, LPSTR buf, DWORD size)
{
	std::string mb = w32_utf8_to_mb(utf8, w32_file_api_cp());
	DWORD n = (DWORD)mb.size();
	if(buf == NULL || size <= n) return n + 1;
	memcpy(buf, mb.c_str(), n + 1);
	return n;
}

static DWORD copy_out_w(const std::string &utf8, LPWSTR buf, DWORD size)
{
	w16str w = w32_utf8_to_w16(utf8);
	DWORD n = (DWORD)w.size();
	if(buf == NULL || size <= n) return n + 1;
	memcpy(buf, w.c_str(), (n + 1) * sizeof(wchar_t));
	return n;
}

extern "C" DWORD GetCurrentDirectoryA(DWORD size, LPSTR buf) { return copy_out_a(drive_cwd_win32(cur_drive), buf, size); }
extern "C" DWORD GetCurrentDirectoryW(DWORD size, LPWSTR buf) { return copy_out_w(drive_cwd_win32(cur_drive), buf, size); }

/* ------------------------------------------------------------------------
	path name conversion
------------------------------------------------------------------------ */

static std::string full_path_utf8(const std::string &in, size_t *file_part)
{
	parsed_path pp = parse_win32(in);
	if((pp.kind == PK_NUL || pp.kind == PK_CON || pp.kind == PK_DEVICE || pp.kind == PK_CONIN || pp.kind == PK_CONOUT) && !pp.comps.empty()) {
		std::string dev = "\\\\.\\" + pp.comps.back().substr(0, pp.comps.back().find('.'));
		if(file_part) *file_part = 4;
		return dev;
	}
	if(pp.kind == PK_BAD) {
		if(file_part) *file_part = std::string::npos;
		return in;
	}
	std::string out = parsed_to_win32(pp);
	if(pp.trailing_sep && !pp.comps.empty()) out += '\\';
	if(file_part) *file_part = (pp.comps.empty() || pp.trailing_sep) ? std::string::npos : out.rfind('\\') + 1;
	return out;
}

extern "C" DWORD GetFullPathNameA(LPCSTR name, DWORD size, LPSTR buf, LPSTR *file_part)
{
	if(!name || !*name) { SetLastError(ERROR_INVALID_NAME); return 0; }
	size_t fp;
	std::string u = full_path_utf8(w32_mb_to_utf8(name, w32_file_api_cp()), &fp);
	DWORD r = copy_out_a(u, buf, size);
	if(file_part) {
		*file_part = NULL;
		if(buf && r < size && fp != std::string::npos) {
			/* find the last component in the converted string */
			char *last = strrchr(buf, '\\');
			if(last && last[1]) *file_part = last + 1;
		}
	}
	return r;
}

extern "C" DWORD GetFullPathNameW(LPCWSTR name, DWORD size, LPWSTR buf, LPWSTR *file_part)
{
	if(!name || !*name) { SetLastError(ERROR_INVALID_NAME); return 0; }
	size_t fp;
	std::string u = full_path_utf8(w32_w16_to_utf8(name), &fp);
	DWORD r = copy_out_w(u, buf, size);
	if(file_part) {
		*file_part = NULL;
		if(buf && r < size && fp != std::string::npos) {
			wchar_t *last = w16_wcsrchr(buf, L'\\');
			if(last && last[1]) *file_part = last + 1;
		}
	}
	return r;
}

/* rewrite every component of an existing path, keeping the caller's form
   (relative stays relative, "." and ".." stay): want_short gives 8.3 names
   (components the caller already wrote as 8.3 keep their spelling, as on
   Windows), otherwise the on-disk long names */
static bool convert_path_names(const std::string &in, bool want_short, std::string &out)
{
	parsed_path pp = parse_win32(in);
	if(pp.kind != PK_FILE) { SetLastError(ERROR_FILE_NOT_FOUND); return false; }
	std::string host;
	if(!resolve(pp, host, NULL, true)) return false;
	struct stat st;
	if(stat(host.c_str(), &st) != 0) { set_not_found(host); return false; }

	size_t pos = 0;
	std::string prefix;
	int drive = cur_drive;
	if(in.size() >= 2 && in[1] == ':' && isalpha((unsigned char)in[0])) {
		prefix = in.substr(0, 2);
		drive = toupper((unsigned char)in[0]) - 'A';
		pos = 2;
	}
	std::string dir = drives[drive].root;
	if(pos < in.size() && is_sep(in[pos])) {
		prefix += '\\';
		pos++;
	} else {
		for(auto &c : drives[drive].cwd) dir = join_host(dir, c);
	}
	std::string body;
	std::lock_guard<std::mutex> g(fs_lock);
	while(pos < in.size()) {
		size_t e = pos;
		while(e < in.size() && !is_sep(in[e])) e++;
		std::string c = in.substr(pos, e - pos);
		std::string o = c;
		if(c == "..") {
			size_t s = dir.rfind('/');
			dir = (s == 0 || s == std::string::npos) ? "/" : dir.substr(0, s);
			if(dir.size() < drives[drive].root.size()) dir = drives[drive].root;
		} else if(!c.empty() && c != ".") {
			std::string actual;
			if(!find_entry(dir, c, actual)) { SetLastError(ERROR_PATH_NOT_FOUND); return false; }
			dir = join_host(dir, actual);
			if(want_short) {
				w16str wc = w32_utf8_to_w16(c);
				if(!is_legal_8dot3_name(W(wc), (int)wc.size())) {
					std::string a = short_alias(actual);
					o = a.empty() ? actual : a;
				}
			} else {
				o = actual;
			}
		}
		body += o;
		if(e < in.size()) body += '\\';
		pos = e + 1;
	}
	out = prefix + body;
	return true;
}

extern "C" DWORD GetShortPathNameA(LPCSTR name, LPSTR buf, DWORD size)
{
	if(!name) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
	std::string out;
	if(!convert_path_names(w32_mb_to_utf8(name, w32_file_api_cp()), true, out)) return 0;
	return copy_out_a(out, buf, size);
}
extern "C" DWORD GetShortPathNameW(LPCWSTR name, LPWSTR buf, DWORD size)
{
	if(!name) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
	std::string out;
	if(!convert_path_names(w32_w16_to_utf8(name), true, out)) return 0;
	return copy_out_w(out, buf, size);
}
extern "C" DWORD GetLongPathNameA(LPCSTR name, LPSTR buf, DWORD size)
{
	if(!name) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
	std::string out;
	if(!convert_path_names(w32_mb_to_utf8(name, w32_file_api_cp()), false, out)) return 0;
	return copy_out_a(out, buf, size);
}
extern "C" DWORD GetLongPathNameW(LPCWSTR name, LPWSTR buf, DWORD size)
{
	if(!name) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
	std::string out;
	if(!convert_path_names(w32_w16_to_utf8(name), false, out)) return 0;
	return copy_out_w(out, buf, size);
}

extern "C" BOOL GetVolumePathNameA(LPCSTR name, LPSTR buf, DWORD size)
{
	parsed_path pp = parse_win32(w32_mb_to_utf8(name, w32_file_api_cp()));
	if(pp.kind == PK_BAD || pp.drive < 0) { SetLastError(ERROR_INVALID_NAME); return FALSE; }
	char r[4] = {(char)('A' + pp.drive), ':', '\\', 0};
	if(size < 4) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return FALSE; }
	memcpy(buf, r, 4);
	return TRUE;
}
extern "C" BOOL GetVolumePathNameW(LPCWSTR name, LPWSTR buf, DWORD size)
{
	parsed_path pp = parse_win32(w32_w16_to_utf8(name));
	if(pp.kind == PK_BAD || pp.drive < 0) { SetLastError(ERROR_INVALID_NAME); return FALSE; }
	if(size < 4) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return FALSE; }
	buf[0] = (wchar_t)('A' + pp.drive); buf[1] = L':'; buf[2] = L'\\'; buf[3] = 0;
	return TRUE;
}

static std::string temp_dir_win32(void)
{
	const char *t = getenv("TMPDIR");
	std::string host = (t && *t) ? t : "/tmp";
	char real[PATH_MAX];
	if(realpath(host.c_str(), real)) host = real;
	std::string w = w32_host_to_path(host);
	if(w.empty()) {
		/* not reachable through any drive: fall back to the current directory */
		w = drive_cwd_win32(cur_drive);
	}
	if(w.back() != '\\') w += '\\';
	return w;
}
extern "C" DWORD GetTempPathA(DWORD size, LPSTR buf) { return copy_out_a(temp_dir_win32(), buf, size); }
extern "C" DWORD GetTempPathW(DWORD size, LPWSTR buf) { return copy_out_w(temp_dir_win32(), buf, size); }

static UINT temp_file_name(const std::string &dir, const std::string &prefix, UINT unique, std::string &out)
{
	std::string p = prefix.substr(0, 3);
	std::string d = dir;
	if(!d.empty() && d.back() != '\\' && d.back() != '/') d += '\\';
	UINT u = unique ? unique : (UINT)(GetTickCount() & 0xFFFF);
	for(int tries = 0; tries < 65536; tries++) {
		char name[16];
		snprintf(name, sizeof(name), "%X.TMP", u & 0xFFFF);
		out = d + p + name;
		if(unique) return u;
		std::string host;
		parsed_path pp = parse_win32(out);
		if(!resolve(pp, host, NULL, true)) return 0;
		int fd = open(host.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
		if(fd >= 0) {
			close(fd);
			return u & 0xFFFF;
		}
		if(errno != EEXIST) { w32_set_errno_error(errno); return 0; }
		u = (u + 1) & 0xFFFF;
		if(u == 0) u = 1;
	}
	SetLastError(ERROR_FILE_EXISTS);
	return 0;
}

extern "C" UINT GetTempFileNameA(LPCSTR path, LPCSTR prefix, UINT unique, LPSTR buf)
{
	std::string out;
	UINT r = temp_file_name(w32_mb_to_utf8(path, w32_file_api_cp()), w32_mb_to_utf8(prefix, w32_file_api_cp()), unique, out);
	if(r) {
		std::string mb = w32_utf8_to_mb(out, w32_file_api_cp());
		snprintf(buf, MAX_PATH, "%s", mb.c_str());
	}
	return r;
}
extern "C" UINT GetTempFileNameW(LPCWSTR path, LPCWSTR prefix, UINT unique, LPWSTR buf)
{
	std::string out;
	UINT r = temp_file_name(w32_w16_to_utf8(path), w32_w16_to_utf8(prefix), unique, out);
	if(r) {
		w16str w = w32_utf8_to_w16(out);
		size_t n = w.size() < MAX_PATH - 1 ? w.size() : MAX_PATH - 1;
		memcpy(buf, w.c_str(), n * sizeof(wchar_t));
		buf[n] = 0;
	}
	return r;
}

/* ------------------------------------------------------------------------
	drives and volumes
------------------------------------------------------------------------ */

static int root_drive(LPCSTR root)
{
	if(root == NULL) return cur_drive;
	if(isalpha((unsigned char)root[0]) && root[1] == ':') return toupper((unsigned char)root[0]) - 'A';
	return -1;
}

extern "C" UINT GetDriveTypeA(LPCSTR root)
{
	int d = root_drive(root);
	if(d < 0 || drives[d].root.empty()) return DRIVE_NO_ROOT_DIR;
	struct statvfs sv;
	(void)sv;
	return DRIVE_FIXED;
}

extern "C" DWORD GetLogicalDrives(void)
{
	DWORD m = 0;
	for(int d = 0; d < 26; d++) if(!drives[d].root.empty()) m |= 1u << d;
	return m;
}

extern "C" BOOL GetDiskFreeSpaceExA(LPCSTR root, PULARGE_INTEGER avail, PULARGE_INTEGER total, PULARGE_INTEGER freeb)
{
	int d = root_drive(root);
	struct statvfs sv;
	if(d < 0 || drives[d].root.empty() || statvfs(drives[d].root.c_str(), &sv) != 0) { SetLastError(ERROR_PATH_NOT_FOUND); return FALSE; }
	if(avail) avail->QuadPart = (ULONGLONG)sv.f_bavail * sv.f_frsize;
	if(total) total->QuadPart = (ULONGLONG)sv.f_blocks * sv.f_frsize;
	if(freeb) freeb->QuadPart = (ULONGLONG)sv.f_bfree * sv.f_frsize;
	return TRUE;
}

extern "C" BOOL GetDiskFreeSpaceA(LPCSTR root, LPDWORD spc, LPDWORD bps, LPDWORD freec, LPDWORD totalc)
{
	ULARGE_INTEGER avail, total;
	if(!GetDiskFreeSpaceExA(root, &avail, &total, NULL)) return FALSE;
	/* 4KB clusters, clamped to 32 bits like Windows does for this call */
	DWORD s = 8, b = 512;
	ULONGLONG fc = avail.QuadPart / (s * b), tc = total.QuadPart / (s * b);
	if(spc) *spc = s;
	if(bps) *bps = b;
	if(freec) *freec = fc > 0xFFFFFFFFull ? 0xFFFFFFFF : (DWORD)fc;
	if(totalc) *totalc = tc > 0xFFFFFFFFull ? 0xFFFFFFFF : (DWORD)tc;
	return TRUE;
}

static std::string read_small_file(const std::string &path)
{
	FILE *f = ::fopen(path.c_str(), "r");
	if(!f) return "";
	char buf[128] = {0};
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	std::string s(buf, n);
	while(!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
	return s;
}

static DWORD volume_serial(int d)
{
	/* Wine keeps a per-drive serial in .windows-serial (hex) */
	std::string s = read_small_file(drives[d].root + "/.windows-serial");
	if(!s.empty()) return (DWORD)strtoul(s.c_str(), NULL, 16);
	DWORD h = 0x811C9DC5u;
	for(char c : drives[d].root) h = (h ^ (unsigned char)c) * 16777619u;
	return h;
}

extern "C" BOOL GetVolumeInformationA(LPCSTR root, LPSTR label, DWORD label_size, LPDWORD serial, LPDWORD max_comp, LPDWORD flags, LPSTR fs, DWORD fs_size)
{
	int d = root_drive(root);
	if(d < 0 || drives[d].root.empty()) { SetLastError(ERROR_PATH_NOT_FOUND); return FALSE; }
	if(label && label_size) {
		/* Wine stores labels in .windows-label at the drive root */
		std::string l = w32_utf8_to_mb(read_small_file(drives[d].root + "/.windows-label"), w32_file_api_cp());
		snprintf(label, label_size, "%s", l.c_str());
	}
	if(serial) *serial = volume_serial(d);
	if(max_comp) *max_comp = 255;
	if(flags) *flags = FS_CASE_IS_PRESERVED | FS_UNICODE_STORED_ON_DISK | FILE_PERSISTENT_ACLS;
	if(fs && fs_size) snprintf(fs, fs_size, "NTFS");
	return TRUE;
}

/* DefineDosDevice/QueryDosDevice: SUBST-style drive letters */
extern "C" BOOL DefineDosDeviceA(DWORD flags, LPCSTR dev, LPCSTR target)
{
	int d = root_drive(dev);
	if(d < 0 || dev[2] != 0) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
	if(flags & DDD_REMOVE_DEFINITION) {
		drives[d] = drive_info();
		return TRUE;
	}
	std::string host;
	if(target == NULL || !host_from_a(target, host)) return FALSE;
	if(!set_drive_root(d, host.c_str())) { SetLastError(ERROR_PATH_NOT_FOUND); return FALSE; }
	return TRUE;
}

extern "C" DWORD QueryDosDeviceA(LPCSTR dev, LPSTR buf, DWORD size)
{
	std::string out;
	if(dev == NULL) {
		for(int d = 0; d < 26; d++) {
			if(!drives[d].root.empty()) { out += (char)('A' + d); out += ':'; out += '\0'; }
		}
	} else {
		int d = root_drive(dev);
		if(d < 0 || drives[d].root.empty()) { SetLastError(ERROR_FILE_NOT_FOUND); return 0; }
		/* report the host directory the way Wine shows unix paths */
		out = "\\??\\unix" + drives[d].root;
		out += '\0';
	}
	out += '\0';
	if(size < out.size()) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
	memcpy(buf, out.data(), out.size());
	return (DWORD)out.size();
}

extern "C" UINT GetSystemDirectoryA(LPSTR buf, UINT size)
{
	std::string s = "C:\\windows\\system32";
	if(!drives[2].root.empty()) {
		std::string host;
		if(resolve(parse_win32(s), host, NULL, true)) {
			struct stat st;
			if(stat(host.c_str(), &st) == 0) s = w32_host_to_path(host);
		}
	}
	return copy_out_a(s, buf, size);
}

extern "C" UINT GetWindowsDirectoryA(LPSTR buf, UINT size) { return copy_out_a("C:\\windows", buf, size); }

extern "C" UINT SetErrorMode(UINT mode)
{
	static UINT cur = 0;
	UINT old = cur;
	cur = mode;
	return old;
}

extern "C" void SetFileApisToOEM(void) { file_api_cp = GetOEMCP(); }
extern "C" void SetFileApisToANSI(void) { file_api_cp = GetACP(); }
extern "C" BOOL AreFileApisANSI(void) { return w32_file_api_cp() == GetACP(); }

extern "C" BOOLEAN w32_RtlIsNameLegalDOS8Dot3(PUNICODE_STRING_W32 name, void *oem, PBOOLEAN spaces)
{
	(void)oem;
	int len = name->Length / (int)sizeof(wchar_t);
	bool sp = false;
	for(int i = 0; i < len; i++) if(name->Buffer[i] == L' ') sp = true;
	if(spaces) *spaces = sp;
	/* the NT routine allows spaces (it reports them); Wine's helper does not */
	w16str w((const char16_t *)name->Buffer, len);
	for(auto &c : w) if(c == u' ') c = u'_';
	for(auto &c : w) c = (char16_t)w16_towupper((wchar_t)c);
	return is_legal_8dot3_name(W(w), (int)w.size());
}

/* ------------------------------------------------------------------------
	FindFirstFile / FindNextFile
------------------------------------------------------------------------ */

struct find_entry_data {
	std::string long_name;	/* utf-8 */
	std::string short_name;	/* ascii, "" if none */
	DWORD attr;
	FILETIME c, a, w;
	uint64_t size;
};

struct w32_find : w32_object {
	std::vector<find_entry_data> entries;
	size_t pos;
	w32_find() : w32_object(W32_FIND), pos(0) {}
};

/* Win32 wildcard match on UTF-16, case-insensitive. "*.*" matches names
   without a dot, and "name." matches "name" (both FsRtl rules). */
static bool wild_match(const wchar_t *m, const wchar_t *n)
{
	while(*m) {
		if(*m == L'*') {
			while(*m == L'*') m++;
			if(!*m) return true;
			for(const wchar_t *p = n; ; p++) {
				if(wild_match(m, p)) return true;
				if(!*p) return false;
			}
		}
		if(*m == L'?') {
			if(*n) n++;	/* '?' also matches nothing at the end */
			m++;
			continue;
		}
		if(*m == L'.' && *n == 0) {
			m++;
			continue;
		}
		if(w16_towlower(*m) != w16_towlower(*n)) return false;
		m++;
		n++;
	}
	return *n == 0;
}

static bool mask_matches(const w16str &mask, const std::string &name_utf8)
{
	if(mask == u"*" || mask == u"*.*") return true;
	w16str n = w32_utf8_to_w16(name_utf8);
	if(wild_match(W(mask), W(n))) return true;
	if(n.find(u'.') == w16str::npos) {
		w16str nd = n + u".";
		return wild_match(W(mask), W(nd));
	}
	return false;
}

static HANDLE find_first(const std::string &pattern_utf8)
{
	/* split "dir\mask" */
	size_t s = pattern_utf8.find_last_of("\\/");
	std::string dir_part, mask;
	if(s == std::string::npos) {
		if(pattern_utf8.size() >= 2 && pattern_utf8[1] == ':') {
			dir_part = pattern_utf8.substr(0, 2);
			mask = pattern_utf8.substr(2);
		} else {
			dir_part = "";
			mask = pattern_utf8;
		}
	} else {
		dir_part = pattern_utf8.substr(0, s + 1);
		mask = pattern_utf8.substr(s + 1);
	}
	if(mask.empty()) { SetLastError(ERROR_FILE_NOT_FOUND); return INVALID_HANDLE_VALUE; }
	parsed_path pp = parse_win32(dir_part.empty() ? std::string(".") : dir_part);
	if(pp.kind != PK_FILE) { SetLastError(ERROR_PATH_NOT_FOUND); return INVALID_HANDLE_VALUE; }
	std::string host;
	if(!resolve(pp, host, NULL, true)) return INVALID_HANDLE_VALUE;
	struct stat dst;
	if(stat(host.c_str(), &dst) != 0 || !S_ISDIR(dst.st_mode)) { SetLastError(ERROR_PATH_NOT_FOUND); return INVALID_HANDLE_VALUE; }

	w16str wmask = w32_utf8_to_w16(mask);
	bool wild = mask.find_first_of("*?") != std::string::npos;
	w32_find *f = new w32_find();

	std::vector<std::string> names;
	if(!wild) {
		/* exact name: one lookup instead of a scan (also finds short names) */
		std::string actual;
		std::lock_guard<std::mutex> g(fs_lock);
		if(find_entry(host, mask, actual)) names.push_back(actual);
	} else {
		std::lock_guard<std::mutex> g(fs_lock);
		const std::vector<std::string> *all = list_dir(host);
		if(all) names = *all;
		if(!pp.comps.empty()) {
			names.push_back(".");
			names.push_back("..");
		}
	}
	for(auto &n : names) {
		find_entry_data e;
		e.long_name = n;
		e.short_name = (n == "." || n == "..") ? "" : short_alias(n);
		if(wild && !mask_matches(wmask, n) && (e.short_name.empty() || !mask_matches(wmask, e.short_name))) continue;
		std::string full = join_host(host, n);
		struct stat st;
		if(stat(full.c_str(), &st) != 0 && lstat(full.c_str(), &st) != 0) continue;
		e.attr = w32_attributes_from_stat(n == "." || n == ".." ? host : full, &st);
		if(n == "." || n == "..") e.attr &= ~FILE_ATTRIBUTE_HIDDEN;
		stat_times(&st, &e.c, &e.a, &e.w);
		e.size = S_ISDIR(st.st_mode) ? 0 : (uint64_t)st.st_size;
		f->entries.push_back(e);
	}
	/* NTFS returns names in upper-case collation order; do the same */
	std::sort(f->entries.begin(), f->entries.end(), [](const find_entry_data &a, const find_entry_data &b) {
		if(a.long_name == "." || b.long_name == ".") return a.long_name == "." && b.long_name != ".";
		if(a.long_name == ".." || b.long_name == "..") return a.long_name == ".." && b.long_name != "..";
		w16str x = w32_utf8_to_w16(a.long_name), y = w32_utf8_to_w16(b.long_name);
		for(auto &c : x) c = w16_towupper(c);
		for(auto &c : y) c = w16_towupper(c);
		return x < y;
	});
	if(f->entries.empty()) {
		delete f;
		SetLastError(ERROR_FILE_NOT_FOUND);
		return INVALID_HANDLE_VALUE;
	}
	return w32_register_object(f);
}

static void fill_a(const find_entry_data &e, LPWIN32_FIND_DATAA d)
{
	memset(d, 0, sizeof(*d));
	d->dwFileAttributes = e.attr;
	d->ftCreationTime = e.c;
	d->ftLastAccessTime = e.a;
	d->ftLastWriteTime = e.w;
	d->nFileSizeHigh = (DWORD)(e.size >> 32);
	d->nFileSizeLow = (DWORD)e.size;
	std::string mb = w32_utf8_to_mb(e.long_name, w32_file_api_cp());
	snprintf(d->cFileName, sizeof(d->cFileName), "%s", mb.c_str());
	snprintf(d->cAlternateFileName, sizeof(d->cAlternateFileName), "%s", e.short_name.c_str());
}

static void fill_w(const find_entry_data &e, LPWIN32_FIND_DATAW d)
{
	memset(d, 0, sizeof(*d));
	d->dwFileAttributes = e.attr;
	d->ftCreationTime = e.c;
	d->ftLastAccessTime = e.a;
	d->ftLastWriteTime = e.w;
	d->nFileSizeHigh = (DWORD)(e.size >> 32);
	d->nFileSizeLow = (DWORD)e.size;
	w16str w = w32_utf8_to_w16(e.long_name);
	size_t n = w.size() < MAX_PATH - 1 ? w.size() : MAX_PATH - 1;
	memcpy(d->cFileName, w.c_str(), n * sizeof(wchar_t));
	for(size_t i = 0; i < e.short_name.size() && i < 13; i++) d->cAlternateFileName[i] = (wchar_t)(unsigned char)e.short_name[i];
}

extern "C" HANDLE FindFirstFileA(LPCSTR pattern, LPWIN32_FIND_DATAA data)
{
	HANDLE h = find_first(w32_mb_to_utf8(pattern, w32_file_api_cp()));
	if(h != INVALID_HANDLE_VALUE) {
		w32_find *f = w32_get_as<w32_find>(h, W32_FIND);
		fill_a(f->entries[f->pos++], data);
	}
	return h;
}
extern "C" BOOL FindNextFileA(HANDLE h, LPWIN32_FIND_DATAA data)
{
	w32_find *f = w32_get_as<w32_find>(h, W32_FIND);
	if(!f) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
	if(f->pos >= f->entries.size()) { SetLastError(ERROR_NO_MORE_FILES); return FALSE; }
	fill_a(f->entries[f->pos++], data);
	return TRUE;
}
extern "C" HANDLE FindFirstFileW(LPCWSTR pattern, LPWIN32_FIND_DATAW data)
{
	HANDLE h = find_first(w32_w16_to_utf8(pattern));
	if(h != INVALID_HANDLE_VALUE) {
		w32_find *f = w32_get_as<w32_find>(h, W32_FIND);
		fill_w(f->entries[f->pos++], data);
	}
	return h;
}
extern "C" BOOL FindNextFileW(HANDLE h, LPWIN32_FIND_DATAW data)
{
	w32_find *f = w32_get_as<w32_find>(h, W32_FIND);
	if(!f) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
	if(f->pos >= f->entries.size()) { SetLastError(ERROR_NO_MORE_FILES); return FALSE; }
	fill_w(f->entries[f->pos++], data);
	return TRUE;
}
extern "C" BOOL FindClose(HANDLE h)
{
	if(!w32_get_as<w32_find>(h, W32_FIND)) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
	return CloseHandle(h);
}

/* ------------------------------------------------------------------------
	MSVCRT file functions. fds are real POSIX fds; failures set both
	errno and _doserrno (the Win32 error), as MSVCRT does.
------------------------------------------------------------------------ */

static int crt_fail(DWORD err, int e)
{
	_doserrno = err;
	SetLastError(err);
	errno = e;
	return -1;
}

static int crt_open_host(const std::string &host, int flags, int pmode)
{
	int of = flags & (O_ACCMODE | O_CREAT | O_TRUNC | O_EXCL | O_APPEND);
	of |= O_CLOEXEC;	/* DOS handles are not for host children */
	int fd = open(host.c_str(), of, pmode ? ((pmode & _S_IWRITE) ? 0666 : 0444) : 0666);
	if(fd < 0) {
		int e = errno;
		DWORD err = w32_map_errno(e);
		if(e == ENOENT) { set_not_found(host); err = GetLastError(); }
		return crt_fail(err, e);
	}
	struct stat st;
	if(fstat(fd, &st) == 0 && S_ISDIR(st.st_mode)) {
		close(fd);
		return crt_fail(ERROR_ACCESS_DENIED, EACCES);
	}
	return fd;
}

extern "C" int _open(const char *name, int flags, ...)
{
	int pmode = 0;
	if(flags & O_CREAT) {
		va_list ap;
		va_start(ap, flags);
		pmode = va_arg(ap, int);
		va_end(ap);
	}
	parsed_path pp = parse_win32(w32_mb_to_utf8(name, w32_file_api_cp()));
	std::string host;
	if(!resolve(pp, host, NULL, true)) return crt_fail(GetLastError(), ENOENT);
	return crt_open_host(host, flags, pmode);
}

extern "C" int _wopen(const wchar_t *name, int flags, ...)
{
	int pmode = 0;
	if(flags & O_CREAT) {
		va_list ap;
		va_start(ap, flags);
		pmode = va_arg(ap, int);
		va_end(ap);
	}
	std::string host;
	if(!w32_wpath_to_host(name, host)) return crt_fail(GetLastError(), ENOENT);
	return crt_open_host(host, flags, pmode);
}

extern "C" int _sopen(const char *name, int flags, int share, ...)
{
	(void)share;
	int pmode = 0;
	if(flags & O_CREAT) {
		va_list ap;
		va_start(ap, share);
		pmode = va_arg(ap, int);
		va_end(ap);
	}
	return _open(name, flags, pmode);
}

extern "C" int _close(int fd)
{
	w32_fd_table_forget(fd);
	if(close(fd) != 0) return crt_fail(ERROR_INVALID_HANDLE, errno);
	return 0;
}

extern "C" int _read(int fd, void *buf, unsigned len)
{
	ssize_t n;
	do { n = read(fd, buf, len); } while(n < 0 && errno == EINTR);
	if(n < 0) return crt_fail(w32_map_errno(errno), errno);
	return (int)n;
}

extern "C" int _write(int fd, const void *buf, unsigned len)
{
	const char *p = (const char *)buf;
	unsigned done = 0;
	while(done < len) {
		ssize_t n = write(fd, p + done, len - done);
		if(n < 0) {
			if(errno == EINTR) continue;
			return crt_fail(w32_map_errno(errno), errno);
		}
		done += (unsigned)n;
	}
	return (int)done;
}

extern "C" long _lseek(int fd, long off, int whence)
{
	off_t r = lseek(fd, (off_t)off, whence);
	if(r < 0) return crt_fail(errno == EINVAL ? ERROR_NEGATIVE_SEEK : w32_map_errno(errno), errno);
	/* MSVCRT's long is 32-bit: positions past 2GB do not fit */
	if(r > 0x7FFFFFFF) return crt_fail(ERROR_INVALID_PARAMETER, EINVAL);
	return (long)r;
}
extern "C" long long _lseeki64(int fd, long long off, int whence)
{
	off_t r = lseek(fd, (off_t)off, whence);
	if(r < 0) return crt_fail(w32_map_errno(errno), errno);
	return (long long)r;
}
extern "C" long _tell(int fd) { return _lseek(fd, 0, SEEK_CUR); }

extern "C" int _dup(int fd)
{
	int r = fcntl(fd, F_DUPFD_CLOEXEC, 0);
	if(r < 0) return crt_fail(errno == EMFILE ? ERROR_TOO_MANY_OPEN_FILES : ERROR_INVALID_HANDLE, errno);
	return r;
}

extern "C" int _dup2(int fd, int fd2)
{
	if(fd == fd2) return 0;
	w32_fd_table_forget(fd2);	/* its handle wrapper dies with the old file */
	if(dup2(fd, fd2) < 0) return crt_fail(ERROR_INVALID_HANDLE, errno);
	if(fd2 > 2) fcntl(fd2, F_SETFD, FD_CLOEXEC);
	return 0;
}

extern "C" int _isatty(int fd) { return isatty(fd); }
extern "C" int _commit(int fd) { return fsync(fd) == 0 || errno == EINVAL ? 0 : crt_fail(ERROR_INVALID_HANDLE, errno); }
extern "C" int _eof(int fd)
{
	off_t cur = lseek(fd, 0, SEEK_CUR);
	struct stat st;
	if(cur < 0 || fstat(fd, &st) != 0) return crt_fail(ERROR_INVALID_HANDLE, EBADF);
	return cur >= st.st_size ? 1 : 0;
}
extern "C" int _chsize(int fd, long size) { return ftruncate(fd, size) == 0 ? 0 : crt_fail(w32_map_errno(errno), errno); }
extern "C" long _filelength(int fd)
{
	struct stat st;
	if(fstat(fd, &st) != 0) return crt_fail(ERROR_INVALID_HANDLE, EBADF);
	return (long)st.st_size;
}
extern "C" int _setmode(int fd, int mode) { (void)fd; (void)mode; return O_BINARY; }

extern "C" int _locking(int fd, int mode, long len)
{
	HANDLE h = (HANDLE)_get_osfhandle(fd);
	long pos = lseek(fd, 0, SEEK_CUR);
	BOOL ok;
	if(mode == _LK_UNLCK) ok = UnlockFile(h, (DWORD)pos, 0, (DWORD)len, 0);
	else {
		ok = LockFile(h, (DWORD)pos, 0, (DWORD)len, 0);
		/* _LK_LOCK/_LK_RLCK retry for 10 seconds */
		for(int i = 0; !ok && (mode == _LK_LOCK || mode == _LK_RLCK) && i < 10; i++) {
			Sleep(1000);
			ok = LockFile(h, (DWORD)pos, 0, (DWORD)len, 0);
		}
	}
	return ok ? 0 : crt_fail(GetLastError(), EACCES);
}

extern "C" FILE *_fdopen(int fd, const char *mode) { return fdopen(fd, mode); }

extern "C" FILE *w32_fopen(const char *name, const char *mode)
{
	if(name == NULL) return NULL;
	std::string host;
	if(!w32_path_to_host(name, host)) {
		errno = ENOENT;
		return NULL;
	}
	FILE *f = ::fopen(host.c_str(), mode);
	if(f == NULL) _doserrno = w32_map_errno(errno);
	else fcntl(fileno(f), F_SETFD, FD_CLOEXEC);
	return f;
}

extern "C" FILE *_wfopen(const wchar_t *name, const wchar_t *mode)
{
	std::string host;
	if(!w32_wpath_to_host(name, host)) {
		errno = ENOENT;
		return NULL;
	}
	std::string m = w32_w16_to_utf8(mode);
	FILE *f = ::fopen(host.c_str(), m.c_str());
	if(f == NULL) _doserrno = w32_map_errno(errno);
	return f;
}

extern "C" int w32_remove(const char *name)
{
	if(DeleteFileA(name)) return 0;
	_doserrno = GetLastError();
	errno = ENOENT;
	return -1;
}
extern "C" int _wremove(const wchar_t *name)
{
	if(DeleteFileW(name)) return 0;
	_doserrno = GetLastError();
	errno = ENOENT;
	return -1;
}

extern "C" int w32_rename(const char *from, const char *to)
{
	if(MoveFileExA(from, to, MOVEFILE_COPY_ALLOWED)) return 0;
	_doserrno = GetLastError();
	errno = _doserrno == ERROR_ALREADY_EXISTS ? EACCES : ENOENT;
	return -1;
}
extern "C" int _wrename(const wchar_t *from, const wchar_t *to)
{
	std::string f = w32_utf8_to_mb(w32_w16_to_utf8(from), w32_file_api_cp());
	std::string t = w32_utf8_to_mb(w32_w16_to_utf8(to), w32_file_api_cp());
	return w32_rename(f.c_str(), t.c_str());
}

static int access_host(const std::string &host, int mode)
{
	struct stat st;
	if(stat(host.c_str(), &st) != 0) return crt_fail(ERROR_FILE_NOT_FOUND, ENOENT);
	/* mode 2 (write) fails on read-only files; directories always pass */
	if((mode & 2) && !S_ISDIR(st.st_mode) && !(st.st_mode & (S_IWUSR | S_IWGRP | S_IWOTH))) return crt_fail(ERROR_ACCESS_DENIED, EACCES);
	return 0;
}
extern "C" int _access(const char *name, int mode)
{
	std::string host;
	if(!name || !w32_path_to_host(name, host)) return crt_fail(ERROR_PATH_NOT_FOUND, ENOENT);
	return access_host(host, mode);
}
extern "C" int _waccess(const wchar_t *name, int mode)
{
	std::string host;
	if(!name || !w32_wpath_to_host(name, host)) return crt_fail(ERROR_PATH_NOT_FOUND, ENOENT);
	return access_host(host, mode);
}

extern "C" int _chdir(const char *name)
{
	if(SetCurrentDirectoryA(name)) return 0;
	return crt_fail(GetLastError(), ENOENT);
}
extern "C" int _wchdir(const wchar_t *name)
{
	if(name && set_cwd_parsed(parse_win32(w32_w16_to_utf8(name)), true)) return 0;
	return crt_fail(GetLastError(), ENOENT);
}

extern "C" int _mkdir(const char *name)
{
	if(CreateDirectoryA(name, NULL)) return 0;
	return crt_fail(GetLastError(), GetLastError() == ERROR_ALREADY_EXISTS ? EEXIST : ENOENT);
}
extern "C" int _wmkdir(const wchar_t *name)
{
	std::string host;
	if(!w32_wpath_to_host(name, host)) return crt_fail(GetLastError(), ENOENT);
	if(mkdir(host.c_str(), 0777) != 0) return crt_fail(errno == EEXIST ? ERROR_ALREADY_EXISTS : w32_map_errno(errno), errno);
	return 0;
}
extern "C" int _rmdir(const char *name)
{
	if(RemoveDirectoryA(name)) return 0;
	return crt_fail(GetLastError(), ENOTEMPTY);
}
extern "C" int _wrmdir(const wchar_t *name)
{
	std::string host;
	if(!w32_wpath_to_host(name, host)) return crt_fail(GetLastError(), ENOENT);
	if(rmdir(host.c_str()) != 0) return crt_fail(errno == ENOTEMPTY ? ERROR_DIR_NOT_EMPTY : w32_map_errno(errno), errno);
	return 0;
}

extern "C" int _getdrive(void) { return cur_drive + 1; }

extern "C" int _chdrive(int drive)
{
	int d = drive - 1;
	if(d < 0 || d >= 26 || drives[d].root.empty()) return crt_fail(ERROR_INVALID_DRIVE, EACCES);
	parsed_path pp;
	pp.kind = PK_FILE;
	pp.drive = d;
	pp.comps = drives[d].cwd;
	pp.trailing_sep = false;
	if(!set_cwd_parsed(pp, true)) {
		/* the remembered directory vanished: fall back to the root */
		pp.comps.clear();
		if(!set_cwd_parsed(pp, true)) return crt_fail(ERROR_INVALID_DRIVE, EACCES);
	}
	return 0;
}

extern "C" char *_getdcwd(int drive, char *buf, int size)
{
	int d = drive == 0 ? cur_drive : drive - 1;
	if(d < 0 || d >= 26 || drives[d].root.empty()) { crt_fail(ERROR_INVALID_DRIVE, EACCES); return NULL; }
	std::string mb = w32_utf8_to_mb(drive_cwd_win32(d), w32_file_api_cp());
	if(buf == NULL) return strdup(mb.c_str());
	if((int)mb.size() >= size) { errno = ERANGE; return NULL; }
	memcpy(buf, mb.c_str(), mb.size() + 1);
	return buf;
}
extern "C" char *_getcwd(char *buf, int size) { return _getdcwd(0, buf, size); }

extern "C" wchar_t *_wgetdcwd(int drive, wchar_t *buf, int size)
{
	int d = drive == 0 ? cur_drive : drive - 1;
	if(d < 0 || d >= 26 || drives[d].root.empty()) { crt_fail(ERROR_INVALID_DRIVE, EACCES); return NULL; }
	w16str w = w32_utf8_to_w16(drive_cwd_win32(d));
	if(buf == NULL) {
		buf = (wchar_t *)malloc((w.size() + 1) * sizeof(wchar_t));
		size = (int)w.size() + 1;
	}
	if((int)w.size() >= size) { errno = ERANGE; return NULL; }
	memcpy(buf, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
	return buf;
}
extern "C" wchar_t *_wgetcwd(wchar_t *buf, int size) { return _wgetdcwd(0, buf, size); }

extern "C" unsigned _getdiskfree(unsigned drive, struct _diskfree_t *df)
{
	char root[4] = {(char)('A' + (drive ? drive - 1 : cur_drive)), ':', '\\', 0};
	DWORD spc, bps, fc, tc;
	if(!GetDiskFreeSpaceA(root, &spc, &bps, &fc, &tc)) return ERROR_INVALID_DRIVE;
	df->sectors_per_cluster = spc;
	df->bytes_per_sector = bps;
	df->avail_clusters = fc;
	df->total_clusters = tc;
	return 0;
}

extern "C" void _splitpath(const char *path, char *drive, char *dir, char *fname, char *ext)
{
	const char *p = path;
	if(drive) drive[0] = 0;
	if(p[0] && p[1] == ':') {
		if(drive) { drive[0] = p[0]; drive[1] = ':'; drive[2] = 0; }
		p += 2;
	}
	const char *last_sep = NULL, *dot = NULL;
	for(const char *q = p; *q; q++) {
		if(*q == '\\' || *q == '/') { last_sep = q; dot = NULL; }
		else if(*q == '.') dot = q;
	}
	const char *name = last_sep ? last_sep + 1 : p;
	if(dir) {
		size_t n = name - p;
		memcpy(dir, p, n);
		dir[n] = 0;
	}
	const char *end = dot ? dot : name + strlen(name);
	if(fname) {
		memcpy(fname, name, end - name);
		fname[end - name] = 0;
	}
	if(ext) strcpy(ext, dot ? dot : "");
}

extern "C" void _makepath(char *path, const char *drive, const char *dir, const char *fname, const char *ext)
{
	path[0] = 0;
	if(drive && *drive) { strncat(path, drive, 1); strcat(path, ":"); }
	if(dir && *dir) {
		strcat(path, dir);
		char c = path[strlen(path) - 1];
		if(c != '\\' && c != '/') strcat(path, "\\");
	}
	if(fname) strcat(path, fname);
	if(ext && *ext) {
		if(*ext != '.') strcat(path, ".");
		strcat(path, ext);
	}
}

extern "C" char *_fullpath(char *abs, const char *rel, size_t size)
{
	if(abs == NULL) {
		char tmp[MAX_PATH];
		DWORD n = GetFullPathNameA(rel, sizeof(tmp), tmp, NULL);
		return (n == 0 || n >= sizeof(tmp)) ? NULL : strdup(tmp);
	}
	DWORD n = GetFullPathNameA(rel, (DWORD)size, abs, NULL);
	return (n == 0 || n >= size) ? NULL : abs;
}
