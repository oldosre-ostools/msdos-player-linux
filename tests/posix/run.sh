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
for f in hello colors fstest scroll int9c int9 poll16 pit m12 m13 modex; do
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

out=$(run "$bin" FSTEST.COM)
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

if [ $fails -ne 0 ]; then
	echo "$fails check(s) failed"
	exit 1
fi
echo "all checks passed"
