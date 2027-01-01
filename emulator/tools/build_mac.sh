#!/bin/sh
# Build everything needed to run the emulator on a Mac from Terminal.
#
#   sh tools/build_mac.sh
#   sh tools/run_x32_mac.sh
#
# The first run also downloads and builds QEMU (qemu/build_qemu.sh) unless it is
# already in QEMU_DIR. Nothing is installed; missing tools are listed instead.
# tools/build_mac_app.sh uses this script too.
#
# Optional overrides: BUILD (folder, default build-mac), QEMU_DIR (default ~/qemu),
# QEMU (an already built qemu-system-arm), JOBS.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
BUILD=${BUILD:-"$ROOT/build-mac"}
case $BUILD in /*) ;; *) BUILD="$ROOT/$BUILD" ;; esac  # as in run_x32_mac.sh
export QEMU_DIR="${QEMU_DIR:-$HOME/qemu}"
QEMU=${QEMU:-"$QEMU_DIR/build/qemu-system-arm"}
JOBS=${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || echo 4)}

die() { echo "error: $*" >&2; exit 1; }

[ "$(uname -s)" = Darwin ] || die "this script is for macOS"
xcode-select -p >/dev/null 2>&1 || die "Apple's command line tools are missing. Run: xcode-select --install"

missing=""
command -v cmake >/dev/null || missing="$missing cmake"
if [ ! -x "$QEMU" ]; then
    command -v ninja >/dev/null || missing="$missing ninja"
    if command -v pkg-config >/dev/null; then
        pkg-config --exists glib-2.0 || missing="$missing glib"
        pkg-config --exists pixman-1 || missing="$missing pixman"
        pkg-config --exists slirp || missing="$missing libslirp"  # the console's network
    else
        missing="$missing pkg-config glib pixman libslirp"
    fi
fi
[ -z "$missing" ] || die "missing tools. With Homebrew (https://brew.sh), run: brew install$missing"

if [ ! -x "$QEMU" ]; then
    echo "Building QEMU in $QEMU_DIR (several minutes)..."
    sh "$ROOT/qemu/build_qemu.sh"
    [ -x "$QEMU" ] || die "QEMU was not built: $QEMU"
fi
grep -q X32_DSP_SOCK "$QEMU" || die "$QEMU is not the patched QEMU. Build it: sh qemu/build_qemu.sh"

echo "Building the emulator..."
cmake -S "$ROOT" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$BUILD" --parallel "$JOBS" --target x32emu x32panel
clang++ -std=c++17 -O2 "$ROOT/tools/card_bridge_mac.cpp" \
    -framework CoreAudio -framework CoreFoundation -o "$BUILD/card_bridge_mac"
echo "Built the emulator in $BUILD"
