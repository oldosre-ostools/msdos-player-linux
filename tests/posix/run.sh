#!/bin/sh
# Assemble the DOS test programs and run them in a pseudo-terminal, checking
# what a VT terminal would show. Exits non-zero if any check fails.
#
#   tests/posix/run.sh path/to/msdos_i386
#
# needs: nasm, python3 with pyte (pip install pyte)
set -e
here=$(cd "$(dirname "$0")" && pwd)
bin=${1:?usage: run.sh path/to/msdos_binary}
bin=$(cd "$(dirname "$bin")" && pwd)/$(basename "$bin")
python3 -c 'import pyte' 2>/dev/null || { echo "SKIP: python3 module pyte not installed"; exit 0; }

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
for f in hello colors fstest scroll int9c int9 poll16 pit m12 m13 modex spk opl sb dac bang winexec mouse windows dmapage font xms keys svga ems clock palette codepage; do
	nasm -f bin -o "$work/$(echo $f | tr a-z A-Z).COM" "$here/$f.asm"
done
cd "$work"
printf 'contents of the long file\r\n' > "Long File Name.txt"

fails=0
run() { python3 "$here/ptyrun.py" "$@" 2>&1; }
# check NAME EXPECTED_TEXT OUTPUT
check() {
	if printf '%s\n' "$3" | grep -qF -- "$2"; then
		echo "ok   $1"
	else
		echo "FAIL $1: expected '$2'"
		printf '%s\n' "$3" | sed 's/^/     /' | head -30
		fails=$((fails + 1))
	fi
}

out=$(run "$bin" HELLO.COM)
check "teletype output" "Hello from DOS!" "$out"

out=$(run --keys '<1200>|\x1b[A' "$bin" COLORS.COM)
check "control-range glyphs" "☺ ☻ ♥ ♦ ♣ ♠ • ◘ ○ ◙ ♂ ♀ ♪ ♫ ☼" "$out"
check "box drawing glyphs" "╚ ╔ ╩ ╦ ╠ ═ ╬" "$out"
check "shade glyphs" "░ ▒ ▓ │ ┤" "$out"
check "house glyph 7Fh" "⌂" "$out"
check "INT 16h arrow key" "4800" "$out"

out=$(run --colors --keys '<1200>|\x1b[A' "$bin" COLORS.COM)
check "VGA brown" "aa5500" "$out"

# 24-bit colour: text takes the VGA palette (palette registers, DAC) of the
# moment it is written, and keeps it when the palette changes later
out=$(COLORTERM=truecolor run --colors --keys '<3000>| ' "$bin" PALETTE.COM)
check "text palette: as each letter was written" "('0000aa', '000000', 0, 'A'), ('ff8200', '000000', 1, 'B'), ('ffffff', '000000', 2, 'C'), ('4182c3', '000000', 3, 'D'), ('0000aa', '000000', 4, 'E'), ('00ff00', '000000', 5, 'F')" "$out"

out=$(run --size 80x60 "$bin" FSTEST.COM)
check "create file" "created TEST1.TXT" "$out"
check "Wine short name" "LONG~5R1.TXT" "$out"
check "rename" "renamed" "$out"
check "read through alias" "read: contents of the long file" "$out"

out=$(run --keys '<1200>|abc|<300>|\x0d|<700>|q|<500>' "$bin" SCROLL.COM)
check "scrolling" "40: the quick brown fox" "$out"
check "buffered line input" "You typed: abc" "$out"

out=$(run --kitty --timeout 6 --keys '<1200>|\x1b[97;1:1u|<300>|\x1b[97;1:3u|<300>|\x1b[27;1:1u|<300>|\x1b[27;1:3u|<800>' "$bin" INT9C.COM)
check "kitty key press (INT 9)" "1E" "$out"
check "kitty key release (INT 9)" "9E" "$out"

# a handler that reads port 60h itself and never chains to the BIOS
out=$(run --kitty --timeout 6 --keys '<1200>|\x1b[97;1:1u|<200>|\x1b[97;1:3u|<200>|\x1b[98;1:1u|<200>|\x1b[98;1:3u|<300>|\x1b[27;1:1u|<300>|\x1b[27;1:3u|<800>' "$bin" INT9.COM)
check "non-chaining INT 9 gets every scan code" "1E 9E 30 B0 01 81" "$out"

# IRQ 0 at 1000 Hz for 18 BIOS ticks: ~989 expected
out=$(run --timeout 8 "$bin" PIT.COM)
n=$(printf '%s\n' "$out" | sed -n 's/.*irq0: \([0-9]*\).*/\1/p' | head -1)
if [ -n "$n" ] && [ "$n" -ge 900 ] && [ "$n" -le 1080 ]; then
	echo "ok   IRQ 0 at 1 kHz ($n)"
else
	echo "FAIL IRQ 0 at 1 kHz: got '$n', expected about 989"
	fails=$((fails + 1))
fi

# graphics modes, drawn offscreen (needs a build with SDL2)
gfx() {	# NAME PROGRAM SIZE PIXEL...
	name=$1; prog=$2; shift 2
	rm -f "$work/frame.bmp"
	SDL_VIDEODRIVER=offscreen MSDOS_WINDOW_DUMP="$work/frame.bmp" python3 "$here/ptyrun.py" --timeout 8 "$bin" "$prog" >/dev/null 2>&1
	if [ ! -f "$work/frame.bmp" ]; then
		echo "skip $name (no graphics window: built without SDL2?)"
	elif python3 "$here/gfxcheck.py" "$work/frame.bmp" "$@"; then
		echo "ok   $name"
	else
		echo "FAIL $name"
		fails=$((fails + 1))
	fi
}
gfx "mode 13h: chain-4 memory, DAC writes" M13.COM 320x200 100,100=pal:150 100,198=828282 300,150=pal:44
gfx "mode 12h: write modes, set/reset, bit mask, BIOS pixels" M12.COM 640x480 \
	20,350=000000 60,350=0000AA 260,350=AA5500 80,200=FFFFFF 400,400=FFFF55 620,350=FFFFFF
gfx "Mode X: unchained planes, page flip" MODEX.COM 320x240 0,0=pal:64 5,100=pal:64 315,100=pal:95 160,239=pal:80

# sound, recorded with MSDOS_SOUND_WAV (no audio device needed)
snd() {	# NAME PROGRAM EXPECTED_TEXT START END FREQ
	rm -f "$work/out.wav"
	out=$(SDL_AUDIODRIVER=dummy MSDOS_SOUND_WAV="$work/out.wav" python3 "$here/ptyrun.py" --timeout 8 "$bin" $2 2>&1)
	if [ -n "$3" ] && ! printf '%s\n' "$out" | grep -qF -- "$3"; then
		echo "FAIL $1: expected '$3'"
		printf '%s\n' "$out" | sed 's/^/     /' | head -5
		fails=$((fails + 1))
	elif python3 "$here/wavcheck.py" "$work/out.wav" "$4" "$5" "$6"; then
		echo "ok   $1"
	else
		echo "FAIL $1"
		fails=$((fails + 1))
	fi
}
snd "PC speaker: counter 2 at 1 kHz" SPK.COM "" 0.05 0.4 1000
snd "AdLib: timer detection, OPL3 440 Hz note" OPL.COM "OPL detected, status C0" 0.1 0.4 440
MSDOS_OPL=dosbox snd "DOSBox OPL (DBOPL): 440 Hz note" OPL.COM "OPL detected, status C0" 0.1 0.4 440
for engine in nuked dosbox; do
	MSDOS_OPL=$engine snd "OPL3 mode, panned left ($engine): left" "OPL.COM 3" "OPL detected" 0.1 0.4 440
	if python3 "$here/wavcheck.py" "$work/out.wav" 0.1 0.4 0 right; then
		echo "ok   OPL3 mode, panned left ($engine): right silent"
	else
		echo "FAIL OPL3 mode, panned left ($engine): right silent"; fails=$((fails + 1))
	fi
done
snd "Sound Blaster: 8-bit auto-init DMA, IRQs" SB.COM "SB DSP 0405, 8-bit IRQs: 1" 0.1 0.8 505
snd "Sound Blaster: SB16 16-bit DMA IRQ" SB.COM "16-bit IRQs: 1" 0.1 0.8 505
snd "Sound Blaster: direct DAC from an 8 kHz timer" DAC.COM "" 0.05 0.4 500
snd "PC speaker: bit-banged on port 61h from an 8 kHz timer" BANG.COM "" 0.05 0.4 500

out=$(run "$bin" DMAPAGE.COM)
check "DMA page registers leave A20 alone" "A20 on, pages ok" "$out"

# XMS through its driver entry (-x), which must not use INT 43h (the font)
out=$(run "$bin" -x XMS.COM)
check "XMS driver call, INT 43h left to the font" "XMS 3.00, INT 43h font" "$out"

# without MSDOS_SVGA there is no VESA BIOS (and no ET4000 modes)
out=$(run "$bin" SVGA.COM V)
check "no SVGA by default: no VESA BIOS" "no VESA BIOS" "$out"

# EMS (-x): a page mapped into two physical pages is one page, for CPU
# writes and for DOS reads into the page frame (Master of Magic)
out=$(run "$bin" -x EMS.COM)
check "EMS: aliased pages stay the same memory" "cpu ok, dos ok" "$out"

# code is fetched through a pointer to its page: self-modifying code,
# paging changes and code that remaps its own page must all be seen
out=$(run "$bin" CODEPAGE.COM)
check "code fetch: self-modifying code and paging" "smc ok, paging ok" "$out"

# INT 21h AH=2Ch is not answered at host speed, or delay loops calibrated
# on it overflow (Duke Nukem 3D's SETUP hung for many minutes)
out=$(run "$bin" CLOCK.COM)
check "DOS clock calls are not too fast to count" "clock ok" "$out"

# Windows is hidden from DOS-extended programs (they look for DPMI first)
out=$(run "$bin" WINDOWS.COM)
check "Windows hidden after a DPMI installation check" "WD" "$out"
out=$(run "$bin" -d WINDOWS.COM)
check "-d: no Windows at all" "DD" "$out"

# INT 33h mouse: xterm SGR reports in the terminal (8 units per cell)
out=$(run --timeout 8 --keys '<1500>|\x1b[<35;30;10M|<200>|\x1b[<0;41;13M|<300>|\x1b[<0;43;14m|<500>' "$bin" MOUSE.COM)
check "terminal mouse: position, press and release counters" "click 320,96 presses 1 at 320,96 releases 1 at 336,104" "$out"
# ... and the pointer in the graphics window (mode 13h: 640x200 virtual)
rm -f "$work/frame.bmp"
out=$(SDL_VIDEODRIVER=offscreen MSDOS_WINDOW_DUMP="$work/frame.bmp" \
	MSDOS_WINDOW_EVENTS="600:move 0.5 0.5;900:move 0.25 0.75;1100:down 1;1400:move 0.5 0.25;1600:up 1" \
	run --timeout 10 "$bin" MOUSE.COM G)
if [ ! -f "$work/frame.bmp" ]; then
	echo "skip window mouse (no graphics window: built without SDL2?)"
else
	check "window mouse in mode 13h" "click 160,150 presses 1 at 160,150 releases 1 at 320,50" "$out"
	# the text window: programs that exit at once (before the window has
	# drawn) once crashed it, at start-up or in exit()
	crashes=0
	for i in 1 2 3 4 5 6; do
		rc=0; MSDOS_WINDOW=1 SDL_VIDEODRIVER=offscreen timeout 20 "$bin" XMS.COM </dev/null >/dev/null 2>&1 || rc=$?
		[ $rc -le 1 ] || crashes=$((crashes + 1))
	done
	if [ $crashes = 0 ]; then
		echo "ok   text window: quick programs start and exit cleanly"
	else
		echo "FAIL text window: quick programs start and exit cleanly ($crashes of 6 crashed)"; fails=$((fails + 1))
	fi
	# keys pressed in the window (scripted SDL key events) reach INT 16h
	out=$(MSDOS_WINDOW=1 SDL_VIDEODRIVER=offscreen \
		MSDOS_WINDOW_EVENTS="800:key 5;900:key Down;1000:key Escape;1100:key Return" \
		timeout 10 "$bin" KEYS.COM </dev/null 2>/dev/null | tr -d '\r' | tail -1)
	check "text window keys: digit, arrow, Escape, Enter" "0635 5000 011B 1C0D" "$out"
	# the text window repaints in the palette of now
	rm -f "$work/frame.bmp"
	MSDOS_WINDOW=1 SDL_VIDEODRIVER=offscreen MSDOS_WINDOW_DUMP="$work/frame.bmp" \
		run --timeout 8 --keys '<4000>| ' "$bin" PALETTE.COM >/dev/null
	out=$(python3 -c '
import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert("RGB")
print(" ".join(max(("%02x%02x%02x" % im.getpixel((c * 9 + x, y)) for x in range(9) for y in range(16)), key=lambda v: v != "000000") for c in range(6)))
' "$work/frame.bmp" 2>&1)
	check "text window: the palette of now" "00ff00 00ff00 00aa00 00aaaa 00ff00 00ff00" "$out"
	# SVGA (MSDOS_SVGA): ET4000 banks (3CDh), planar banks, the S3's VESA BIOS
	# (information, banks through AX=4F05h and the window function, scan line
	# length, 16 bpp, 8-bit DAC), retrace in 1024x768; each case's text, then
	# its picture
	svga_case() {	# chip case expected-text checks...
		local chip=$1 t=$2 want=$3 size=$4
		shift 4
		rm -f "$work/frame.bmp"
		out=$(MSDOS_SVGA=$chip SDL_VIDEODRIVER=offscreen MSDOS_WINDOW_DUMP="$work/frame.bmp" \
			run --timeout 8 --keys '<3000>| ' "$bin" SVGA.COM $t)
		check "SVGA $chip $t: $want" "$want" "$out"
		if python3 "$here/gfxcheck.py" "$work/frame.bmp" $size "$@"; then
			echo "ok   SVGA $chip $t: picture"
		else
			echo "FAIL SVGA $chip $t: picture"; fails=$((fails + 1))
		fi
	}
	svga_case et4000 E "ok" 1024x768 100,100=FFFFFF 0,0=0000AA 0,64=00AA00 1,0=000000
	svga_case et4000 P "ok" 1024x768 512,700=FFFFFF 519,700=FFFFFF 511,700=000000 520,700=000000
	svga_case s3 V "VESA 0200 64 S3 mode 105h 1024x768x8 attr 9F lfb E0000000 lines 2048 2048 1024" 1024x768 1000,700=FFFF55 0,320=FF5555 999,700=000000
	svga_case s3 H "ok" 640x480 320,240=FF0000 10,10=00FF00 11,10=000000
	svga_case s3 D "DAC 8" 640x480 0,0=123456 1,0=000000
	svga_case et4000 R "ok" 1024x768 0,0=000000
	# font pointers (AX=1130h) lead to the ROM fonts; AX=1121h fonts are drawn
	out=$(SDL_VIDEODRIVER=offscreen run "$bin" FONT.COM)
	check "BIOS font pointers (8x8, 8x14, 8x16, INT 1Fh, INT 43h)" "1236 1424 1622 996 1622" "$out"
	rm -f "$work/frame.bmp"
	SDL_VIDEODRIVER=offscreen MSDOS_WINDOW_DUMP="$work/frame.bmp" run --timeout 4 --keys '<2500>| ' "$bin" FONT.COM G >/dev/null
	if python3 "$here/gfxcheck.py" "$work/frame.bmp" 320x200 0,0=FFFFFF 7,7=FFFFFF 8,0=000000 0,8=000000; then
		echo "ok   graphics text uses the font set with AX=1121h"
	else
		echo "FAIL graphics text uses the font set with AX=1121h"; fails=$((fails + 1))
	fi
	# CGA mode 4 with the range set to 0-319 (pixels), as some games do: the
	# pointer stays where it is on the screen (0-639 across), within the range
	out=$(SDL_VIDEODRIVER=offscreen \
		MSDOS_WINDOW_EVENTS="600:move 0.1 0.5;900:move 0.125 0.5;1100:down 1;1400:move 0.999 0.999;1600:up 1" \
		run --timeout 10 "$bin" MOUSE.COM C)
	check "window mouse in CGA mode 4, range 0-319: screen position" "click 80,100 presses 1 at 80,100 releases 1 at 319,199" "$out"
	# captured (Ctrl+F10): relative motion in mickeys, as a real mouse; the
	# position starts at 319 (the centre, 320, clamped to the range)
	out=$(SDL_VIDEODRIVER=offscreen \
		MSDOS_WINDOW_EVENTS="600:grab;900:rel -0.25 0;1100:down 1;1400:rel 1 1;1600:up 1" \
		run --timeout 10 "$bin" MOUSE.COM C)
	check "captured mouse: mickeys, the program's range" "click 159,100 presses 1 at 159,100 releases 1 at 319,199" "$out"
	rm -f "$work/frame.bmp"
	SDL_VIDEODRIVER=offscreen MSDOS_WINDOW_DUMP="$work/frame.bmp" MSDOS_WINDOW_EVENTS="500:move 0.5 0.5" \
		run --timeout 9 "$bin" MOUSE.COM G >/dev/null
	if python3 "$here/gfxcheck.py" "$work/frame.bmp" 320x200 160,100=000000 161,102=FFFFFF 165,108=FFFFFF 150,100=000000; then
		echo "ok   window mouse: arrow pointer drawn"
	else
		echo "FAIL window mouse: arrow pointer drawn"; fails=$((fails + 1))
	fi
fi


# Windows programs go to a launcher (Wine); a stand-in records its calls
for k in win16 win32 os2 dll16; do
	python3 "$here/mkwinexe.py" $k "$work/$(echo $k | tr a-z A-Z).EXE"
done
cat > "$work/fakewine" <<'FAKE'
#!/bin/sh
{ printf 'argv:'; for a in "$@"; do printf ' [%s]' "$(basename "$a")"; done; printf ' cwd=%s WINEDEBUG=%s\n' "$(basename "$(pwd)")" "$WINEDEBUG"; } >> launcher.log
exit 42
FAKE
chmod +x "$work/fakewine"
rm -f "$work/launcher.log"
out=$(MSDOS_WINE="$work/fakewine" run "$bin" WINEXEC.COM)
check "EXEC of Win16/Win32 programs runs them on the host, OS/2 ones in DOS" "rc: 2A 2A STUB os2" "$out"
log=$(cat "$work/launcher.log" 2>/dev/null)
w=$(basename "$work")
check "launcher arguments, working directory, quiet Wine" "argv: [WIN16.EXE] [one] [t w] cwd=$w WINEDEBUG=-all" "$log"
rc=0; (cd "$work" && MSDOS_WINE="$work/fakewine" "$bin" WIN16.EXE </dev/null >/dev/null 2>&1) || rc=$?
if [ $rc -eq 42 ]; then echo "ok   Win16 program on the command line: launcher exit code"; else echo "FAIL Win16 program on the command line: exit $rc, expected 42"; fails=$((fails + 1)); fi
rc=0; (cd "$work" && MSDOS_WINE="$work/fakewine" "$bin" DLL16.EXE </dev/null >/dev/null 2>&1) || rc=$?
if [ $rc -eq 7 ]; then echo "ok   Win16 library: not handed off"; else echo "FAIL Win16 library: exit $rc, expected 7 (DOS stub)"; fails=$((fails + 1)); fi
out=$(MSDOS_WINE=/nonexistent/wine run "$bin" WINEXEC.COM)
check "without a launcher: hint, then the DOS stub" "This is a Windows program: install Wine" "$out"
check "without a launcher: stub return code" "07 STUB win32" "$out"

if [ $fails -ne 0 ]; then
	echo "$fails check(s) failed"
	exit 1
fi
echo "all checks passed"
