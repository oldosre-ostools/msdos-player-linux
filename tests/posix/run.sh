#!/bin/sh
# Assemble the DOS test programs and run them in a pseudo-terminal.
#   tests/posix/run.sh [path/to/msdos_binary]
# needs: nasm, python3 with pyte (pip install pyte)
set -e
here=$(cd "$(dirname "$0")" && pwd)
bin=${1:-$here/../../binary/msdos_i386}
bin=$(cd "$(dirname "$bin")" && pwd)/$(basename "$bin")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
for f in hello colors fstest scroll int9c poll16; do
	nasm -f bin -o "$work/$(echo $f | tr a-z A-Z).COM" "$here/$f.asm"
done
cd "$work"
printf 'contents of the long file\r\n' > "Long File Name.txt"
run() { python3 "$here/ptyrun.py" "$@"; }
echo "== hello";  run "$bin" HELLO.COM | sed -n 1p
echo "== glyphs, colours, blink, INT 16h (Up arrow)"; run --keys '<1200>|\x1b[A' "$bin" COLORS.COM | sed -n '2,3p;10,11p;23p'
echo "== files";  run "$bin" FSTEST.COM | sed -n '1,14p'
echo "== scrolling + line input"; run --keys '<1200>|abc|<300>|\x0d|<700>|q|<500>' "$bin" SCROLL.COM | sed -n '22,24p'
echo "== kitty key-up events via INT 9"; run --kitty --timeout 6 --keys '<1200>|\x1b[97;1:1u|<300>|\x1b[97;1:3u|<300>|\x1b[27;1:1u|<300>|\x1b[27;1:3u|<800>' "$bin" INT9C.COM | sed -n 1p
