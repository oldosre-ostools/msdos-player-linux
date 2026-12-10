#include "w32_internal.h"
extern "C" int wine_short(const unsigned short *n, int len, char *out);
std::string w32_short_name(const std::string &dir, const std::string &name);
int main(int argc, char **argv, char **envp) {
	setlocale(LC_ALL, "C.UTF-8");
	const char *names[] = {"Long File Name.txt","msdos-player","win32compat.h","My Documents",".hidden_config","a.b.c.d",
		"\xc3\x9cn\xc3\xafc\xc3\xb6\x64\xc3\xa9 file.doc","Program Files","x","README.md","verylongname","some file with spaces",
		"file+name=1.txt","CamelCase.TXT","...dots","tar.gz.backup","\xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82.txt",
		"Program Files (x86)","w32_consts.h",".bashrc","a~1","foo.","foo bar","[brackets]","semi;colon.txt","ABCDEFGHI.TXT","abc.defg", NULL};
	int bad = 0;
	for(int i = 0; names[i]; i++) {
		w16str w = w32_utf8_to_w16(names[i]);
		char ref[32];
		wine_short((const unsigned short *)w.c_str(), (int)w.size(), ref);
		std::string mine = w32_short_name("", names[i]);
		bool ok = mine == ref;
		bad += !ok;
		printf("%-28s wine=%-14s ours=%-14s %s\n", names[i], ref[0] ? ref : "(8.3)", mine.empty() ? "(8.3)" : mine.c_str(), ok ? "ok" : "MISMATCH");
	}
	printf("%d mismatches\n", bad);
	return bad != 0;
}
