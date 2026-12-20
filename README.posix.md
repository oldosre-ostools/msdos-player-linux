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
* Colours are 24-bit when `COLORTERM` is `truecolor`/`24bit`, otherwise
  the 16 ANSI colours. `MSDOS_COLORS=16` forces ANSI colours,
  `MSDOS_COLORS=256` forces 24-bit.

  In 24-bit colour, text follows the program's VGA palette as hardware
  does: attribute colour index, then the attribute controller's palette
  registers (with colour select and mode control bit 7), then the DAC. Mode
  3 starts with palette registers 0-5, 14h, 7, 38h-3Fh into the standard
  64-colour DAC. Palette changes (INT 10h AH=10h, ports 3C0h and 3C9h) apply
  to text written after them. What is already on the terminal keeps its
  colours rather than repainting everything. The window (`MSDOS_WINDOW=1`)
  repaints at once in the new palette. Setting a text mode restores the
  default palette unless default palette loading is off (INT 10h AX=1201h
  BL=31h).

  On Windows, a classic console window (conhost.exe) is given console
  cells, with the console's own 16-colour table. Any other host, i.e. a
  pseudo console such as Windows Terminal or PuTTY's pterm, is given
  ANSI output, which follows the VGA palette in 24-bit colour under the
  same `COLORTERM`/`MSDOS_COLORS` rule. `MSDOS_CONSOLE=ansi` or
  `MSDOS_CONSOLE=cells` overrides the choice; `-vt` toggles it.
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

## Graphics modes

When a program sets a CGA, EGA or VGA graphics mode (INT 10h modes 04h-06h,
0Dh-13h), a window opens and shows it; when the program goes back to a text
mode, the window closes and the terminal carries on. With `MSDOS_WINDOW`
the text window shows the graphics modes itself.

The VGA is emulated the way the hardware works rather than per BIOS mode:

* video memory is four 64 KB planes behind the graphics controller: latches,
  write modes 0-3 with set/reset, rotate, logical operations and the bit
  mask, read modes 0 and 1 (colour compare), chain-4 and odd/even
  addressing, and the memory map select;
* each frame is built from the CRTC (start address, offset, byte/word/
  doubleword addressing, line compare, double scan), the attribute
  controller (palette, colour select, colour plane enable, panning) and the
  DAC, so register-tweaked modes such as Mode X, page flipping, split
  screens and palette effects come out as on a VGA;
* port 3DAh reports display enable and vertical retrace from the CRTC
  timing (70 Hz, or 60 Hz for 480-line and SVGA modes);
* the BIOS writes text into graphics modes (teletype, write character,
  write string, with the 8x8, 8x14 or 8x16 ROM font) and DOS console output
  goes there too, as through a real CON driver; pixels, scrolling, CGA
  palettes, display pages and the DAC functions work through INT 10h.

Graphics modes need a graphical session (`DISPLAY`/`WAYLAND_DISPLAY`, or
`SDL_VIDEODRIVER`) and a build with SDL2. Windows builds with SDL2 have
the same window (see BUILDING.md): it shows the graphics modes, and with
`MSDOS_WINDOW=1` mirrors the console, whose input it shares. With them, conventional memory
ends at A0000h (640 KB) as on a PC, because A0000h-AFFFFh is video memory.
Without them, or with `MSDOS_GRAPHICS=0`, graphics mode sets are ignored
and conventional memory reaches up to B8000h (736 KB) as before.

## SVGA (optional)

`MSDOS_SVGA` adds a Super VGA to the VGA (default: none, a plain VGA):

* `MSDOS_SVGA=et4000`: a Tseng Labs ET4000 with 1 MB. Its BIOS modes are
  set with INT 10h AH=00h: 29h (800x600x16), 2Dh (640x350x256), 2Eh
  (640x480x256), 2Fh (640x400x256), 30h (800x600x256), 37h (1024x768x16)
  and 38h (1024x768x256). Video memory is banked through the segment select
  register at 3CDh (separate read and write banks), the extended CRTC
  registers 30h-3Fh hold the display start and offset extensions, and the
  key at 3BFh/3D8h is accepted. There is no VESA BIOS, as on most real
  ET4000 cards (programs that want one used a TSR such as UniVBE).
* `MSDOS_SVGA=s3`: an S3 Trio64 with 4 MB and a VESA BIOS (VBE 2.0):
  controller and mode information, mode set, the window (AX=4F05h and the
  window function the mode information points to), logical scan line
  length, display start (page flipping, scrolling), the 8-bit DAC and
  palette functions. The modes are the VESA ones (100h-107h at 256 and 16
  colours, 10Dh-11Bh at 15, 16 and 32 bits per pixel), S3's own OEM numbers
  (201h-208h, as programs written for S3 cards use them) and a few lower
  resolutions for games (150h-156h: 320x200, 320x240, 400x300, 512x384).
  The linear frame buffer is at E0000000h (VBE 2.0 programs and DOS
  extenders map it), banks also go through CRTC 35h/51h/6Ah, and the chip
  answers S3's identification (CRTC 2Dh-30h, unlocked with 38h/39h).
  `msdos_i286` and `msdos_i86`-class builds have no 32-bit addresses, so no
  linear frame buffer there.

`MSDOS_SVGA_MEM` sets the video memory in KB (512 to 4096; the ET4000 has up
to 1 MB); modes that do not fit are not offered. The window grows for the
higher resolutions while the desktop has room (up to 1280x1024).

Only the ET4000's own bank layout is emulated, not the older ET3000's
(3 bits each for the read and write bank). In programs that list both,
choose the ET4000 entry. In Moraff's World, that is the ET4000 entry of
the 1024x768x16 chip menu, not "Tseng Labs (Genoa 5400, Orchid,
Cardinal)".

Tested with Moraff's World (its 800x600x16, 1024x768x16 and 1024x768x256
modes on the ET4000, 1024x768x256 with its S3 choices) and FastDoom's VESA
builds, banked and with the linear frame buffer, from 320x200 to 1280x1024.

## Sound

A Sound Blaster 16 with OPL3 FM is built in, and on POSIX the PC speaker
plays too, all mixed into one stream for the default audio device (through
SDL2):

* **Sound Blaster 16** at `A220 I5 D1 H5` (DSP 4.05): direct DAC writes,
  8-bit and 16-bit DMA, single-cycle and auto-init, SB Pro stereo, high-
  speed mode, pause/continue, interrupts and their acknowledgement, the
  CT1745 mixer (volumes, IRQ/DMA settings and interrupt status). The DMA
  controller feeds the card from memory as the 8237 does, auto-init
  included, and interrupts arrive when the block is played, not earlier.
* **OPL3** (AdLib compatible) at 388h-38Bh and on the card: Nuked OPL3, a
  cycle-accurate YMF262 emulation (as in DOSBox Staging), plus the chip's
  two timers and status register, so AdLib detection routines find it.
  `MSDOS_OPL=dosbox` uses DOSBox's own emulator (DBOPL, from DOSBox 0.74)
  instead: lighter on the CPU, and the FM sound DOSBox users know.
* **PC speaker**: counter 2 square waves, and output bit-banged on port
  61h, which is rendered from timestamped events rather than polled.

`BLASTER=A220 I5 D1 H5 P330 T6` is put into the DOS environment unless you
set `BLASTER` yourself, in which case its address, IRQ and DMA channels are
used. `MSDOS_SOUND=0` removes the card (the speaker stays).
`MSDOS_SOUND_WAV=file.wav` also records everything played, which works
without an audio device too. Latency is about 50 ms.

## Windows programs

Win32/Win64 (PE) and Windows 3.x (NE) executables run on the host instead
of printing "This program cannot be run in DOS mode", both when given on
the command line and when a DOS program starts one (INT 21h EXEC):

* On POSIX they are passed to Wine (`MSDOS_WINE`, default `wine`; a
  command with arguments of its own works too). The program, as a host
  path, and the working directory go through the same drive mapping as DOS,
  which follows the Wine prefix, so the program sees the same files under
  the same drive letters. The terminal is handed over while it runs, so
  console programs can use it; `WINEDEBUG=-all` is set unless you set
  `WINEDEBUG`. Win16 programs can go through otvdm under Wine with
  `MSDOS_OTVDM=/path/to/otvdm.exe` (Wine's own 16-bit support is missing
  from some builds).
* On Windows, PE programs start directly. Win16 programs need otvdm
  (winevdm) on 64-bit Windows: `otvdm.exe` next to `msdos.exe`, in `PATH`,
  or named by `MSDOS_OTVDM`; 32-bit Windows runs them itself.

The exit code comes back as the DOS return code (INT 21h AH=4Dh), or as
msdos's own exit code for the program on the command line. OS/2 programs,
"bound" family-API programs and DOS-extended ones (LE/LX, DOS extender
stubs) keep running as DOS programs, and libraries are never handed off.
Without a launcher, a one-line hint is shown and the DOS stub runs.
`MSDOS_WINE=0` turns the hand-off off.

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

## Mouse

The INT 33h driver takes its input from wherever the program is shown:

* In the terminal, once a program uses the mouse driver (or a PS/2 mouse
  through INT 15h), xterm SGR mouse reporting (`?1000h ?1003h ?1006h`) is
  switched on. Most terminals support it (xterm, VTE/GNOME Terminal,
  Konsole, kitty, foot, Windows Terminal, iTerm2). Hold Shift to select
  text with the terminal as usual. Reporting is switched off on exit.
* In the window (text or graphics), the host pointer is used. While the DOS
  cursor is shown, the host cursor is hidden and the window draws the DOS
  one: an arrow in graphics modes, an inverted cell in text modes.

In the window the pointer is absolute: a place in the window is the same
place on the DOS screen, in the driver's units for the video mode (8 per
character cell in text modes, 16 in 40-column ones; 2 per pixel across
320-pixel graphics modes, 1 per pixel otherwise), kept within the range the
program sets.

Some programs scale positions their own way instead (Moraff's games set a
range of 0-500 in every video mode and draw their own cursor), so their
cursor cannot follow the host pointer. For those, capture the mouse:
**Ctrl+F10** toggles it, as in DOSBox, and `MSDOS_MOUSE=grab` captures it on
the first click in the window instead (that click is not passed on). While
captured, movement reaches the program as mickeys, like a real mouse: a move
across the window is 640 mickeys across and 480 down, which the program's
mickey ratio (8 per 8 units across and 16 down by default) turns into
positions, stopped at its range. `MSDOS_MOUSE_SPEED` scales it (default 1).
The window releases the mouse when it loses focus.

The wheel reaches INT 33h-unaware programs as cursor keys, as before.

For tests, `MSDOS_WINDOW_EVENTS="ms:move fx fy;ms:down b;ms:up b;ms:grab;ms:rel dfx dfy"`
replays pointer events in the window (times in milliseconds since it
opened, positions and motion as fractions of the window, buttons 1–3;
`grab` toggles capture), and `ms:key NAME [count]` presses a key in the
window (an SDL key name: `Down`, `Return`, `Escape`, `5`...).

## DOS-extended programs and Windows

Like upstream, the emulator tells programs that they run under Windows
(INT 2Fh AX=1600h/160Ah), unless `-d` is given. A program that asks for a
DPMI host and finds none, or uses VCPI (`-x`), is told it runs under plain
DOS instead, as long as it (or the DPMI host it left resident, such as
CWSDPMI) is loaded: no real Windows would leave it in that state, and
programs that see Windows pick Windows-only code paths (Quake's
"Win95" memory handling, for one).

EMS (`-x`) works by copying pages: mapping a page copies its 16 KB into
the page frame, and unmapping copies it back. One logical page can be
mapped into two frame slots at once, and programs rely on the two views
showing the same memory. CPU writes, DOS file reads and XMS moves into
the frame therefore reach every slot that holds the page. Without that,
Master of Magic drew its screens sheared into diagonal strips.

INT 21h AH=2Ch (get time) takes about 10 microseconds per call, as on a
fast PC of the time, instead of being answered at host speed. Some
programs count these calls over one second and multiply the count by a
delay in milliseconds in 32 bits. Millions of calls a second overflow that
product, and Duke Nukem 3D's SETUP sat at "Using Setup file" for many
minutes.

## Not yet available on POSIX

* Serial ports (`SUPPORT_UART`), printers (np21 printer emulation), VDDs.
* Embedding a program into the executable (`-c`).
* MIDI (MPU-401), Gravis Ultrasound; Sound Blaster recording.
* Windows programs inside the emulator itself: they run on the host (above).
* Graphics in the terminal itself; SVGA text modes (132 columns); the S3's
  accelerator (its 2D engine) and hardware cursor.

## Tests

`tests/posix/run.sh` assembles small DOS programs (needs `nasm`) and runs
them in a pseudo-terminal through a VT emulator (`pip install pyte`) to
check glyphs, colours, blinking, files, scrolling and keyboard input, the
keyboard controller and timer interrupts, graphics modes and the mouse, whose frames
are drawn offscreen (`SDL_VIDEODRIVER=offscreen`, `MSDOS_WINDOW_DUMP`) and
checked pixel by pixel with `tests/posix/gfxcheck.py`, and sound, recorded
with `MSDOS_SOUND_WAV` and checked for the expected tones with
`tests/posix/wavcheck.py`. Handing Windows programs to Wine is checked
with test executables from `tests/posix/mkwinexe.py` and a stand-in
launcher that records how it was called.
`tests/posix/cmp_alias.cpp` checks the 8.3 aliases against Wine's source.
