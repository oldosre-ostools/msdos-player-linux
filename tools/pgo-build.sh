#!/bin/sh
# Profile-guided build: an instrumented build, a training run, then the
# optimised build from that profile, all in one build directory.
#
#   tools/pgo-build.sh [build-dir] [cmake options...]
#
# Default build directory: build-pgo. Extra options go to CMake both times,
# e.g. -DMSDOS_CPUS="i386;i486" or -DCMAKE_CXX_COMPILER=clang++.
#
# Training runs tests/posix/bench.asm and the test suite on every program
# (needs nasm; the suite also needs python3 with pyte and Pillow). Your own
# workload trains it best: set PGO_TRAIN to a command, which runs once per
# program with the program's path as its argument, for example a script that
# starts a game for a minute:
#   PGO_TRAIN='cd ~/dos/duke && timeout 60 "$0" -x DUKE3D.EXE'
# PGO_SUITE=0 skips the test suite.
set -e

src=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-build-pgo}
[ $# -gt 0 ] && shift
mkdir -p "$build"
build=$(cd "$build" && pwd)
pgo="$build/pgo"

step() { printf '\n== %s\n' "$*"; }

step "instrumented build"
rm -rf "$pgo"
cmake -S "$src" -B "$build" -DCMAKE_BUILD_TYPE=Release -DMSDOS_PGO=GENERATE "-DMSDOS_PGO_DIR=$pgo" "$@"
cmake --build "$build" --parallel

step "training"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
nasm -f bin -o "$work/BENCH.COM" "$src/tests/posix/bench.asm"
for prog in "$build"/bin/msdos_*; do
	case "$prog" in *.dll|*.pdb|*.ilk) continue ;; esac
	[ -x "$prog" ] || continue
	name=$(basename "$prog")
	echo "-- $name"
	case "$name" in
	msdos_i86*|msdos_v30*|msdos_i186*|msdos_i286*)
		;;	# 16-bit CPUs: the benchmark is 32-bit code
	*)
		(cd "$work" && "$prog" BENCH.COM 3 </dev/null >/dev/null 2>&1) || true
		;;
	esac
	if [ "${PGO_SUITE:-1}" != 0 ]; then
		# instrumented programs are slower: a timing check or two may fail
		sh "$src/tests/posix/run.sh" "$prog" >/dev/null 2>&1 || true
	fi
	if [ -n "$PGO_TRAIN" ]; then
		sh -c "$PGO_TRAIN" "$prog" </dev/null >/dev/null 2>&1 || true
	fi
done

# clang writes raw profiles to be merged per program
for d in "$pgo"/*/; do
	name=$(basename "$d")
	if ls "$d"*.profraw >/dev/null 2>&1; then
		profdata=$(command -v llvm-profdata || ls /usr/lib/llvm-*/bin/llvm-profdata 2>/dev/null | tail -1)
		"$profdata" merge -o "$d$name.profdata" "$d"*.profraw
	fi
done

step "optimised build"
cmake -S "$src" -B "$build" -DMSDOS_PGO=USE "-DMSDOS_PGO_DIR=$pgo" "$@"
cmake --build "$build" --parallel
echo
echo "done: $build/bin"
