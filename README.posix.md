# MS-DOS Player on Linux and other POSIX systems

This branch builds MS-DOS Player natively on Linux (x86-64 and 32-bit x86
tested; other architectures should work, since the CPU is emulated). The
emulator core (`msdos.cpp`) is shared with the Windows build; the Win32 and
MSVCRT functions it uses are provided by a compatibility layer in `compat/`,
so upstream changes merge with few conflicts.

## Building

    cmake -B build
    cmake --build build -j
    ./build/bin/msdos_i386 GAME.EXE

Requirements: CMake, a C++17 compiler (GCC or Clang) and pthreads. SDL2 is
optional: when `pkg-config` finds it, the build includes the text-mode
window described below (`-DMSDOS_WINDOW=OFF` leaves it out). 32-bit hosts
build the same way. See `BUILDING.md` for CPU variants and other options.

## Terminal

The DOS text screen is drawn in the terminal you run it from, inline like a
Windows console window: output starts at your shell prompt and scrolls into
the terminal's scrollback, and anything the program never touched is left
alone.

* Every code page byte is shown as its PC glyph, including the control range
  (`0x01` ☺, `0x03` ♥, `0x10` ►, … `0x1F` ▼) and `0x7F` ⌂. Use a font with
  good Unicode coverage (DejaVu Sans Mono, Cascadia, Iosevka, …).
* Colours use the exact VGA palette in 24-bit colour when `COLORTERM` is
  `truecolor`/`24bit`, otherwise the 16 ANSI colours. `MSDOS_COLORS=16`
  forces ANSI colours, `MSDOS_COLORS=256` forces 24-bit.
* Attribute bit 7 blinks (the VGA default) until a program selects bright
  backgrounds with `INT 10h AX=1003h BL=0`.
* Keyboard: keys arrive as Win32-style key events with PC scan codes. In
  terminals that support the kitty keyboard protocol (kitty, foot, WezTerm,
  Ghostty, Alacritty, recent iTerm2) real key-release events are delivered,
  which programs reading port 60h need. Elsewhere a release is synthesised
  right after each press. `MSDOS_KITTY_KEYS=0` disables the protocol.
  `MSDOS_KEYLOG=/path/file` logs every key event, for troubleshooting.
  Keys pressed with Shift, Ctrl or Alt are wrapped in the modifier's own
  press and release, so programs that track modifiers through scan codes or
  the BIOS shift flags (ZZT's Shift+arrow) see them. A lone Alt tap is only
  visible with the kitty protocol, or in the window (below).
* The terminal is put back the way it was on exit, also on crashes and kills.

## Text-mode window (optional)

Some programs want a keyboard a terminal cannot fully provide, such as
QBasic's menus, which open on a bare Alt tap. For those, run with

    MSDOS_WINDOW=1 ./build/bin/msdos_i386 QBASIC.EXE

and the text screen is drawn in a window instead of the terminal, exactly as
a VGA shows it: the 9x16 VGA font (with the 9th-column line-drawing
extension), the VGA palette, blinking attributes and a blinking hardware
cursor, at 4:3, resizable. Keys arrive with real press and release events
and PC scan codes, independent of the terminal. `MSDOS_WINDOW=80x50` picks
another text size. The window is never opened unless you ask for it; without
a graphical session (no `DISPLAY`/`WAYLAND_DISPLAY`) the terminal is used.
The keyboard map assumes a US layout for the characters typed.

## Drives

Drive letters come from your Wine prefix, so DOS programs see the same file
system Wine programs do:

* `$WINEPREFIX/dosdevices/` (default `~/.wine/dosdevices/`) is read at
  start-up: `c:` → `drive_c`, `z:` → `/`, and anything you added in
  `winecfg`. Raw-device entries (`d::`) are ignored.
* With no prefix, Wine's default applies: `Z:` is `/`.
* `MSDOS_DRIVE_X=/some/dir` adds or overrides drive X.
* The current drive and directory come from your shell's working directory;
  each drive remembers its own current directory.

Long names get 8.3 aliases generated with Wine's own algorithm, so
`Program Files` is `PROG~FBU` here and in Wine alike. Lookups are
case-insensitive. Hidden and system attributes are stored in the
`user.DOSATTRIB` extended attribute (the Samba format Wine uses); dot files
are hidden; read-only maps to the write permission bits. Volume labels come
from `.windows-label` at the drive root, as in Wine.

## Environment

A Linux environment is mostly meaningless to DOS programs and often larger
than a DOS environment can hold, so only these are passed through:

* variables DOS software conventionally reads: `PROMPT`, `TZ`, `BLASTER`,
  `ULTRASND`, `DIRCMD`, `COPYCMD`, `LIB`, `INCLUDE`, `DOS4G`, `DJGPP`, …
* every `MSDOS_*` variable (MS-DOS Player's own settings);
* anything listed in `MSDOS_ENV`, e.g. `MSDOS_ENV=FOO,BAR`.

`TEMP`/`TMP` are set from `$TMPDIR` (or `/tmp`) as a drive-letter path. The
host `PATH` is not passed; use `MSDOS_PATH` for DOS program directories. It
accepts either form, `MSDOS_PATH=/opt/tc/bin:/opt/dos` or
`MSDOS_PATH=C:\TC\BIN;C:\DOS`.

When stdout is redirected (`msdos prog.exe > out.txt`, or a pipe), DOS
`CR LF` line endings become Unix `LF`.

## Not yet available on POSIX

* Serial ports (`SUPPORT_UART`), printers (np21 printer emulation), VDDs.
* Embedding a program into the executable (`-c`).
* Mouse input in the terminal.
* Graphics modes and sound: planned for the SDL window, using DOSBox's
  VGA and Sound Blaster code.

## Tests

`tests/posix/run.sh` assembles small DOS programs (needs `nasm`) and runs
them in a pseudo-terminal through a VT emulator (`pip install pyte`) to
check glyphs, colours, blinking, files, scrolling and keyboard input.
`tests/posix/cmp_alias.cpp` checks the 8.3 aliases against Wine's source.
