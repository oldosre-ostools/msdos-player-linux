# Building MS-DOS Player

The build is CMake (3.16 or newer; presets need 3.21) for every platform:
Windows with Visual Studio or MinGW-w64, and Linux or other POSIX systems.

## Quick start

    cmake -B build
    cmake --build build -j

Executables land in `build/bin/` (`build/bin/Release/` with Visual Studio).
The default build type is Release.

With presets (`cmake --list-presets`):

| Preset      | Builds                                                    |
|-------------|-----------------------------------------------------------|
| `default`   | native release, Ninja                                     |
| `debug`     | native debug, Ninja                                       |
| `all-cpus`  | native release, every CPU variant                         |
| `vs-x86`    | newest installed Visual Studio, Win32, every variant + ntvdm |
| `vs-x64`    | newest installed Visual Studio, x64, every variant        |
| `mingw-x86` | 32-bit Windows from Linux (MinGW-w64), every variant + ntvdm |
| `mingw-x64` | 64-bit Windows from Linux (MinGW-w64), every variant      |

    cmake --preset mingw-x86 && cmake --build --preset mingw-x86

## What gets built

Each emulated CPU is its own executable, `msdos_<cpu>`:

* MAME cores: `i86 i186 v30 i286 i386 i486 pentium mediagx pentium_pro
  pentium_mmx pentium2 pentium3 pentium4`. `MSDOS_CPUS` picks them
  (default `i86;v30;i286;i386;i486`, or `all`):

      cmake -B build -DMSDOS_CPUS="i286;i386"

  Each executable is that CPU and nothing newer: a program using a later
  CPU's instructions stops with an invalid opcode (exception 06h), as on
  the real chip. Duke Nukem 3D and other Build engine games use the 486's
  `BSWAP`, for one, so they need `msdos_i486` or newer, or `msdos_ia32`.

* `msdos_ia32`: the Neko Project 21/W IA-32 core (`MSDOS_IA32`, on by
  default). Its sources are Shift-JIS; MSVC is told so, while GCC and clang
  read them as bytes (no comment there ends in a byte that would act as a
  line continuation).
* `ntvdm.exe`: the VDD helper, 32-bit Windows only (`MSDOS_NTVDM`, on by
  default there).

## SDL2 (window and audio)

With SDL2, graphics modes open a window, `MSDOS_WINDOW=1` shows text modes
in one too, and sound goes out through SDL (Windows without SDL2 uses
waveOut and has no window). CMake looks for SDL's own CMake package first,
then pkg-config; `-DMSDOS_WINDOW=ON` makes it required, `OFF` leaves it out.

* **Linux, macOS**: the distribution's SDL2 development package
  (`libsdl2-dev`, `SDL2-devel`, `brew install sdl2`).
* **Visual Studio**: `vcpkg install sdl2:x64-windows-static` (or
  `x86-windows-static`), then configure with
  `-DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake
  -DVCPKG_TARGET_TRIPLET=x64-windows-static`. The static triplet matches
  the static C runtime and gives a single `msdos.exe`.
* **MSYS2**: `pacman -S mingw-w64-clang-x86_64-SDL2` (or the package for
  your environment).
* **MinGW cross builds**: unpack SDL's `SDL2-devel-<version>-mingw.tar.gz`
  and pass `-DCMAKE_PREFIX_PATH=<dir>/x86_64-w64-mingw32` (or `i686-…`).

On Windows SDL2 is linked statically when the package has a static library
(`MSDOS_SDL2_STATIC`, default ON); otherwise `SDL2.dll` is copied next to
the programs.

Every executable includes the Sound Blaster 16 / OPL3 emulation
(`sound.cpp`, with Nuked OPL3 in `nuked_opl3/`, LGPL 2.1 or later, and
DOSBox's DBOPL in `dbopl/`, GPL 2 or later). Audio goes out through SDL2,
or waveOut on Windows builds without SDL2.

## Options

| Option            | Default | Meaning                                        |
|-------------------|---------|------------------------------------------------|
| `MSDOS_CPUS`      | 5 CPUs  | CPU variants, `;`-separated, or `all`          |
| `MSDOS_IA32`      | `ON`    | build `msdos_ia32`                             |
| `MSDOS_NTVDM`     | Win32   | build `ntvdm.exe`                              |
| `MSDOS_WINDOW`    | `AUTO`  | POSIX: SDL2 window for text and graphics modes (`AUTO/ON/OFF`) |
| `MSDOS_DEBUGGER`  | `OFF`   | built-in debugger (`USE_DEBUGGER`)             |
| `MSDOS_DEBUG_LOG` | `OFF`   | debug log (`ENABLE_DEBUG_LOG`)                 |

## Platform notes

* **Visual Studio**: static runtime (`/MT`), as the old projects used. The
  Vista manifest is embedded.
* **MinGW-w64**: statically linked (`-static`); the manifest goes in as a
  resource. Toolchain files for cross builds are in `cmake/toolchains/`.
* **MSYS2**: build from the CLANG64, UCRT64, MINGW64 or CLANG32/MINGW32
  shell with *that environment's* packages, for example in CLANG64:

      pacman -S mingw-w64-clang-x86_64-toolchain mingw-w64-clang-x86_64-cmake mingw-w64-clang-x86_64-ninja
      cmake -B build -G Ninja && cmake --build build

  (`mingw-w64-ucrt-x86_64-…` for UCRT64, `mingw-w64-x86_64-…` for MINGW64).
  `which cmake cc` should point into `/clang64/bin` etc., not `/usr/bin`:
  `/usr/bin/gcc` is MSYS2's own compiler, which builds programs for the
  POSIX-emulating msys-2.0.dll, and configuring stops with a message if it is
  picked up. A build directory configured with the wrong compiler has to be
  deleted first. Both GCC and clang (with lld and llvm-windres) are supported.
* **POSIX**: the Win32 functions the emulator uses come from `compat/`;
  see `README.posix.md`. SDL2 (found with `pkg-config`) adds the window
  for graphics modes and the optional text-mode window. A 32-bit build works on 32-bit hosts as is.

The old Visual C++ 6 projects (used for Windows 9x-compatible release
builds) are gone: no current CMake generator targets VC6.

## Tests

On POSIX, `ctest` runs DOS test programs in a pseudo-terminal and checks
the screen (needs `nasm`, and Python with `pip install pyte`):

    ctest --test-dir build --output-on-failure

## Faster builds: LTO and PGO

The CPU cores are interpreters, so how the compiler lays out their
instruction handlers matters a lot.

* **Link-time optimisation** (`MSDOS_LTO`, on by default) is used in
  Release builds whenever the compiler supports it.
* **Profile-guided optimisation** (`MSDOS_PGO`) builds the programs with
  counters, runs them on real work, and then builds them again using the
  counts. On a CPU-bound benchmark (`tests/posix/bench.asm`) it made
  `msdos_ia32` about 30% faster with GCC and `msdos_i486` 75% faster with
  Clang.

With GCC or Clang, `tools/pgo-build.sh` does all three steps in one build
directory:

    tools/pgo-build.sh build-pgo                        # GCC
    tools/pgo-build.sh build-pgo -G Ninja \
        -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++

Training runs the benchmark and the test suite (nasm, python3, pyte,
Pillow) on each program. The programs and games you actually run train it
best. Put them in `PGO_TRAIN`, a command run once per program with the
program's path as `$0`:

    PGO_TRAIN='cd ~/dos/duke && timeout 60 "$0" -x DUKE3D.EXE' tools/pgo-build.sh

`PGO_SUITE=0` skips the test suite. Clang needs its profile runtime
(Debian/Ubuntu: `libclang-rt-<version>-dev`) and `llvm-profdata`.

With Visual C++, do the steps yourself in a Developer Command Prompt,
which puts the profiling runtime (`pgort140.dll`) on the path:

    cmake --preset vs-x64 -B build\vs-x64-pgo -DMSDOS_PGO=GENERATE
    cmake --build build\vs-x64-pgo --config Release
    rem run the programs from build\vs-x64-pgo\bin\Release on real work
    cmake -B build\vs-x64-pgo -DMSDOS_PGO=USE
    cmake --build build\vs-x64-pgo --config Release

Each program keeps its training data (`.pgd`, `.pgc`) next to itself.
Training again means starting over from `MSDOS_PGO=GENERATE`.
