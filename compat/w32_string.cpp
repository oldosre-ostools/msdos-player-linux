/*
	Win32 compatibility layer: 16-bit wide strings and MSVCRT string helpers.

	The program is built with -fshort-wchar, so glibc's wcs* functions
	(which assume a 32-bit wchar_t) must never be called; these replace
	them. Case mapping covers Latin, Greek and Cyrillic, which is what
	DOS code pages can express.
*/

#include "w32_internal.h"

extern "C" wchar_t w16_towlower(wchar_t c)
{
	uint16_t u = (uint16_t)c;
	if(u >= 'A' && u <= 'Z') return (wchar_t)(u + 32);
	if(u < 0xC0) return c;
	if((u >= 0xC0 && u <= 0xDE && u != 0xD7)) return (wchar_t)(u + 32);
	if(u >= 0x100 && u <= 0x17F) {
		/* Latin Extended-A: mostly even upper / odd lower pairs */
		if((u >= 0x139 && u <= 0x148) || (u >= 0x179 && u <= 0x17E)) return (u & 1) ? (wchar_t)(u + 1) : c;
		if(u == 0x130) return L'i';
		if(u == 0x178) return (wchar_t)0xFF;
		return (u & 1) ? c : (wchar_t)(u + 1);
	}
	if(u >= 0x391 && u <= 0x3AB && u != 0x3A2) return (wchar_t)(u + 32);	/* Greek */
	if(u >= 0x410 && u <= 0x42F) return (wchar_t)(u + 32);			/* Cyrillic */
	if(u >= 0x400 && u <= 0x40F) return (wchar_t)(u + 80);
	if(u >= 0xFF21 && u <= 0xFF3A) return (wchar_t)(u + 32);		/* fullwidth */
	return c;
}

extern "C" wchar_t w16_towupper(wchar_t c)
{
	uint16_t u = (uint16_t)c;
	if(u >= 'a' && u <= 'z') return (wchar_t)(u - 32);
	if(u < 0xE0) return c;
	if(u >= 0xE0 && u <= 0xFE && u != 0xF7) return (wchar_t)(u - 32);
	if(u == 0xFF) return (wchar_t)0x178;
	if(u >= 0x100 && u <= 0x17F) {
		if((u >= 0x139 && u <= 0x148) || (u >= 0x179 && u <= 0x17E)) return (u & 1) ? c : (wchar_t)(u - 1);
		if(u == 0x131) return L'I';
		return (u & 1) ? (wchar_t)(u - 1) : c;
	}
	if(u >= 0x3B1 && u <= 0x3CB && u != 0x3C2) return (wchar_t)(u - 32);
	if(u >= 0x430 && u <= 0x44F) return (wchar_t)(u - 32);
	if(u >= 0x450 && u <= 0x45F) return (wchar_t)(u - 80);
	if(u >= 0xFF41 && u <= 0xFF5A) return (wchar_t)(u - 32);
	return c;
}

extern "C" size_t w16_wcslen(const wchar_t *s)
{
	size_t n = 0;
	while(s[n]) n++;
	return n;
}

extern "C" wchar_t *w16_wcscpy(wchar_t *d, const wchar_t *s)
{
	wchar_t *r = d;
	while((*d++ = *s++)) {}
	return r;
}

extern "C" wchar_t *w16_wcsncpy(wchar_t *d, const wchar_t *s, size_t n)
{
	size_t i = 0;
	for(; i < n && s[i]; i++) d[i] = s[i];
	for(; i < n; i++) d[i] = 0;
	return d;
}

extern "C" wchar_t *w16_wcscat(wchar_t *d, const wchar_t *s)
{
	w16_wcscpy(d + w16_wcslen(d), s);
	return d;
}

extern "C" int w16_wcscmp(const wchar_t *a, const wchar_t *b)
{
	while(*a && *a == *b) { a++; b++; }
	return (int)(uint16_t)*a - (int)(uint16_t)*b;
}

extern "C" int w16_wcsncmp(const wchar_t *a, const wchar_t *b, size_t n)
{
	for(size_t i = 0; i < n; i++) {
		if(a[i] != b[i] || !a[i]) return (int)(uint16_t)a[i] - (int)(uint16_t)b[i];
	}
	return 0;
}

extern "C" int w16_wcsicmp(const wchar_t *a, const wchar_t *b)
{
	for(;;) {
		wchar_t x = w16_towlower(*a++), y = w16_towlower(*b++);
		if(x != y || !x) return (int)(uint16_t)x - (int)(uint16_t)y;
	}
}

extern "C" int w16_wcsnicmp(const wchar_t *a, const wchar_t *b, size_t n)
{
	for(size_t i = 0; i < n; i++) {
		wchar_t x = w16_towlower(a[i]), y = w16_towlower(b[i]);
		if(x != y || !x) return (int)(uint16_t)x - (int)(uint16_t)y;
	}
	return 0;
}

extern "C" wchar_t *w16_wcschr(const wchar_t *s, wchar_t c)
{
	for(;; s++) {
		if(*s == c) return (wchar_t *)s;
		if(!*s) return NULL;
	}
}

extern "C" wchar_t *w16_wcsrchr(const wchar_t *s, wchar_t c)
{
	const wchar_t *r = NULL;
	for(;; s++) {
		if(*s == c) r = s;
		if(!*s) return (wchar_t *)r;
	}
}

extern "C" wchar_t *w16_wcsstr(const wchar_t *s, const wchar_t *sub)
{
	size_t n = w16_wcslen(sub);
	if(n == 0) return (wchar_t *)s;
	for(; *s; s++) {
		if(w16_wcsncmp(s, sub, n) == 0) return (wchar_t *)s;
	}
	return NULL;
}

extern "C" wchar_t *w16_wcspbrk(const wchar_t *s, const wchar_t *set)
{
	for(; *s; s++) {
		if(w16_wcschr(set, *s)) return (wchar_t *)s;
	}
	return NULL;
}

extern "C" wchar_t *w16_wcsupr(wchar_t *s)
{
	for(wchar_t *p = s; *p; p++) *p = w16_towupper(*p);
	return s;
}

extern "C" wchar_t *w16_wcslwr(wchar_t *s)
{
	for(wchar_t *p = s; *p; p++) *p = w16_towlower(*p);
	return s;
}

extern "C" wchar_t *w16_wcsdup(const wchar_t *s)
{
	size_t n = w16_wcslen(s) + 1;
	wchar_t *d = (wchar_t *)malloc(n * sizeof(wchar_t));
	if(d) memcpy(d, s, n * sizeof(wchar_t));
	return d;
}

/* the C runtime's multibyte encoding: the ANSI code page, like MSVCRT */
extern "C" size_t w16_wcstombs(char *d, const wchar_t *s, size_t n)
{
	int len = WideCharToMultiByte(CP_ACP, 0, s, -1, NULL, 0, NULL, NULL);
	if(len <= 0) return (size_t)-1;
	if(d == NULL) return (size_t)len - 1;
	std::string tmp(len, '\0');
	WideCharToMultiByte(CP_ACP, 0, s, -1, &tmp[0], len, NULL, NULL);
	size_t out = (size_t)len - 1 < n ? (size_t)len - 1 : n;
	memcpy(d, tmp.data(), out);
	if(out < n) d[out] = 0;
	return out;
}

extern "C" size_t w16_mbstowcs(wchar_t *d, const char *s, size_t n)
{
	int len = MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0);
	if(len <= 0) return (size_t)-1;
	if(d == NULL) return (size_t)len - 1;
	std::vector<wchar_t> tmp(len);
	MultiByteToWideChar(CP_ACP, 0, s, -1, tmp.data(), len);
	size_t out = (size_t)len - 1 < n ? (size_t)len - 1 : n;
	memcpy(d, tmp.data(), out * sizeof(wchar_t));
	if(out < n) d[out] = 0;
	return out;
}

/* minimal wide printf: converts the format and %s/%ls/%c arguments through
   UTF-8, then formats with the narrow printf. %s in a wide format is a
   wide string (MSVCRT semantics), %S/%hs narrow. */
static int w16_vformat(std::string &out, const wchar_t *fmt, va_list ap)
{
	std::string f = w32_w16_to_utf8(fmt);
	out.clear();
	for(size_t i = 0; i < f.size(); i++) {
		if(f[i] != '%') { out += f[i]; continue; }
		size_t j = i + 1;
		std::string spec = "%";
		while(j < f.size() && strchr("-+ #0123456789.*", f[j])) {
			if(f[j] == '*') spec += std::to_string(va_arg(ap, int));
			else spec += f[j];
			j++;
		}
		bool l = false, h = false, ll = false;
		while(j < f.size() && strchr("lhIwz", f[j])) {
			if(f[j] == 'l') { if(l) ll = true; l = true; }
			if(f[j] == 'h') h = true;
			if(f[j] == 'w') l = true;
			if(f[j] == 'I' && j + 2 < f.size() && f[j + 1] == '6' && f[j + 2] == '4') { ll = true; j += 2; }
			j++;
		}
		if(j >= f.size()) break;
		char c = f[j];
		char buf[512];
		switch(c) {
		case '%': out += '%'; break;
		case 's': case 'S': {
			bool wide = (c == 's') ? !h : l;
			std::string s;
			if(wide) { const wchar_t *w = va_arg(ap, const wchar_t *); s = w ? w32_w16_to_utf8(w) : "(null)"; }
			else { const char *n = va_arg(ap, const char *); s = n ? n : "(null)"; }
			spec += 's';
			snprintf(buf, sizeof(buf), spec.c_str(), s.c_str());
			out += buf;
			break;
		}
		case 'c': case 'C': {
			int ch = va_arg(ap, int);
			char u[4];
			out.append(u, w32_utf8_put(u, (uint32_t)(uint16_t)ch));
			break;
		}
		case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': {
			spec += ll ? "ll" : "";
			spec += c;
			if(ll) snprintf(buf, sizeof(buf), spec.c_str(), va_arg(ap, long long));
			else snprintf(buf, sizeof(buf), spec.c_str(), va_arg(ap, int));
			out += buf;
			break;
		}
		case 'p':
			snprintf(buf, sizeof(buf), "%p", va_arg(ap, void *));
			out += buf;
			break;
		case 'f': case 'g': case 'e': case 'G': case 'E':
			spec += c;
			snprintf(buf, sizeof(buf), spec.c_str(), va_arg(ap, double));
			out += buf;
			break;
		default:
			out += spec;
			out += c;
			break;
		}
		i = j;
	}
	return (int)out.size();
}

extern "C" int w16_swprintf(wchar_t *buf, size_t n, const wchar_t *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	std::string s;
	w16_vformat(s, fmt, ap);
	va_end(ap);
	w16str w = w32_utf8_to_w16(s);
	if(n == 0) return -1;
	size_t len = w.size() < n - 1 ? w.size() : n - 1;
	memcpy(buf, w.c_str(), len * sizeof(wchar_t));
	buf[len] = 0;
	return w.size() < n ? (int)w.size() : -1;
}

int w16_swprintf_legacy(wchar_t *buf, const wchar_t *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	std::string s;
	w16_vformat(s, fmt, ap);
	va_end(ap);
	w16str w = w32_utf8_to_w16(s);
	memcpy(buf, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
	return (int)w.size();
}

extern "C" int wsprintfW(LPWSTR buf, LPCWSTR fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	std::string s;
	w16_vformat(s, fmt, ap);
	va_end(ap);
	w16str w = w32_utf8_to_w16(s);
	if(w.size() > 1023) w.resize(1023);	/* wsprintf's documented limit */
	memcpy(buf, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
	return (int)w.size();
}

extern "C" int wsprintfA(LPSTR buf, LPCSTR fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	int r = vsnprintf(buf, 1024, fmt, ap);
	va_end(ap);
	return r;
}

extern "C" int w16_wprintf(const wchar_t *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	std::string s;
	w16_vformat(s, fmt, ap);
	va_end(ap);
	return (int)fwrite(s.data(), 1, s.size(), stdout);
}

/* ------------------------------------------------------------------------
	MSVCRT narrow helpers
------------------------------------------------------------------------ */

extern "C" char *_strupr(char *s)
{
	for(char *p = s; *p; p++) *p = (char)toupper((unsigned char)*p);
	return s;
}
extern "C" char *_strlwr(char *s)
{
	for(char *p = s; *p; p++) *p = (char)tolower((unsigned char)*p);
	return s;
}
extern "C" char *_strdup(const char *s) { return strdup(s); }

extern "C" char *_ultoa(unsigned long v, char *buf, int radix)
{
	char tmp[66];
	int i = 0;
	do {
		int d = (int)(v % radix);
		tmp[i++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
		v /= radix;
	} while(v);
	int j = 0;
	while(i) buf[j++] = tmp[--i];
	buf[j] = 0;
	return buf;
}
extern "C" char *_itoa(int v, char *buf, int radix)
{
	if(v < 0 && radix == 10) {
		buf[0] = '-';
		_ultoa((unsigned long)(-(long)v), buf + 1, radix);
		return buf;
	}
	return _ultoa((unsigned int)v, buf, radix);
}

extern "C" int _vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
	/* MSVCRT: -1 when truncated, and no terminator in that case */
	int r = vsnprintf(buf, size, fmt, ap);
	return (r < 0 || (size_t)r >= size) ? -1 : r;
}
extern "C" int _snprintf(char *buf, size_t size, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	int r = _vsnprintf(buf, size, fmt, ap);
	va_end(ap);
	return r;
}

/* ------------------------------------------------------------------------
	MBCS: DBCS-aware in the multibyte code page (_setmbcp), which MS-DOS
	Player keeps in step with the DOS active code page
------------------------------------------------------------------------ */

static int mb_cp = 0;	/* 0: single byte */

extern "C" int _getmbcp(void) { return mb_cp; }
extern "C" int _setmbcp(int cp)
{
	if(cp == _MB_CP_OEM) cp = (int)GetOEMCP();
	else if(cp == _MB_CP_ANSI || cp == _MB_CP_LOCALE) cp = (int)GetACP();
	mb_cp = w32_cp_is_dbcs((UINT)cp) ? cp : 0;
	return 0;
}

static inline bool mb_lead(unsigned char c) { return mb_cp && w32_cp_is_lead((UINT)mb_cp, c); }

extern "C" int _ismbblead(unsigned int c) { return mb_lead((unsigned char)c); }
extern "C" int _ismbbtrail(unsigned int c)
{
	if(!mb_cp) return 0;
	return mb_cp == 932 ? ((c >= 0x40 && c <= 0x7E) || (c >= 0x80 && c <= 0xFC)) : (c >= 0x40 && c <= 0xFE);
}
extern "C" int _ismbcspace(unsigned int c) { return c < 0x100 ? isspace((int)c) : 0; }

extern "C" unsigned char *_mbschr(const unsigned char *s, unsigned int c)
{
	for(;;) {
		if(mb_lead(*s) && s[1]) {
			if(c > 0xFF && (unsigned)((s[0] << 8) | s[1]) == c) return (unsigned char *)s;
			s += 2;
			continue;
		}
		if(*s == c) return (unsigned char *)s;
		if(!*s) return NULL;
		s++;
	}
}

extern "C" unsigned char *_mbsrchr(const unsigned char *s, unsigned int c)
{
	const unsigned char *r = NULL;
	for(;;) {
		if(mb_lead(*s) && s[1]) {
			if(c > 0xFF && (unsigned)((s[0] << 8) | s[1]) == c) r = s;
			s += 2;
			continue;
		}
		if(*s == c) r = s;
		if(!*s) return (unsigned char *)r;
		s++;
	}
}

extern "C" unsigned char *_mbsstr(const unsigned char *s, const unsigned char *sub)
{
	size_t n = strlen((const char *)sub);
	if(n == 0) return (unsigned char *)s;
	while(*s) {
		if(strncmp((const char *)s, (const char *)sub, n) == 0) return (unsigned char *)s;
		s += (mb_lead(*s) && s[1]) ? 2 : 1;
	}
	return NULL;
}

extern "C" int _mbsnicmp(const unsigned char *a, const unsigned char *b, size_t n)
{
	/* n counts characters */
	while(n--) {
		if(mb_lead(*a) && a[1]) {
			if(a[0] != b[0] || a[1] != b[1]) return (a[0] != b[0]) ? a[0] - b[0] : a[1] - b[1];
			a += 2; b += 2;
			continue;
		}
		int x = toupper(*a), y = toupper(*b);
		if(x != y || !x) return x - y;
		a++; b++;
	}
	return 0;
}

extern "C" int _mbsicmp(const unsigned char *a, const unsigned char *b) { return _mbsnicmp(a, b, (size_t)-1); }

extern "C" unsigned char *_mbsupr(unsigned char *s)
{
	for(unsigned char *p = s; *p; ) {
		if(mb_lead(*p) && p[1]) { p += 2; continue; }
		*p = (unsigned char)toupper(*p);
		p++;
	}
	return s;
}

extern "C" unsigned char *_mbstok(unsigned char *s, const unsigned char *delim)
{
	static unsigned char *next = NULL;
	if(s == NULL) s = next;
	if(s == NULL) return NULL;
	/* skip leading delimiters */
	while(*s && !(mb_lead(*s) && s[1]) && strchr((const char *)delim, *s)) s++;
	if(!*s) { next = NULL; return NULL; }
	unsigned char *start = s;
	while(*s) {
		if(mb_lead(*s) && s[1]) { s += 2; continue; }
		if(strchr((const char *)delim, *s)) {
			*s++ = 0;
			next = s;
			return start;
		}
		s++;
	}
	next = NULL;
	return start;
}

extern "C" size_t _mbslen(const unsigned char *s)
{
	size_t n = 0;
	while(*s) {
		s += (mb_lead(*s) && s[1]) ? 2 : 1;
		n++;
	}
	return n;
}

extern "C" size_t _mbstrlen(const char *s) { return _mbslen((const unsigned char *)s); }

extern "C" void _set_invalid_parameter_handler(void *h) { (void)h; }
