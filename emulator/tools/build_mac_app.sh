#!/bin/sh
# Build "X32 Emulator.app", a double-clickable Mac app, from this source tree.
#
#   sh tools/build_mac_app.sh
#
# The app holds the engine, the console window, the card bridge, the patched
# QEMU and the libraries QEMU uses, so it runs without this folder or Homebrew.
# It does not hold any firmware: the app asks for the .update file.
#
# The first run also downloads and builds QEMU (qemu/build_qemu.sh) unless it is
# already in QEMU_DIR. Nothing is installed; missing tools are listed instead.
#
# Optional overrides: OUT (folder for the app, default build-app), QEMU_DIR
# (default ~/qemu), QEMU (an already built qemu-system-arm), SIGN_ID (a signing
# identity; the default signs for this Mac only), JOBS.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
OUT=${OUT:-"$ROOT/build-app"}
export QEMU_DIR="${QEMU_DIR:-$HOME/qemu}"
QEMU=${QEMU:-"$QEMU_DIR/build/qemu-system-arm"}
SIGN_ID=${SIGN_ID:--}
JOBS=${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || echo 4)}

die() { echo "error: $*" >&2; exit 1; }

[ "$(uname -s)" = Darwin ] || die "this builds a Mac app, so it needs a Mac"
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
KEYMAP="$(dirname -- "$QEMU")/../pc-bios/keymaps/en-us"  # QEMU's VNC screen needs it
[ -f "$KEYMAP" ] || die "missing QEMU file: $KEYMAP"
grep -q X32_DSP_SOCK "$QEMU" || die "$QEMU is not the patched QEMU. Build it: sh qemu/build_qemu.sh"

echo "Building the emulator..."
cmake -S "$ROOT" -B "$OUT/cmake" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$OUT/cmake" --parallel "$JOBS" --target x32emu x32panel

# Assembled beside the finished app, so a failed build leaves the old one alone.
APP="$OUT/new/X32 Emulator.app"
C="$APP/Contents"
rm -rf "$OUT/new"
mkdir -p "$C/MacOS" "$C/Helpers" "$C/Frameworks" "$C/Resources/emulator/tools" \
    "$C/share/qemu/keymaps"  # where QEMU looks, seen from Helpers
cp "$KEYMAP" "$C/share/qemu/keymaps/"
cp "$OUT/cmake/x32emu" "$OUT/cmake/x32panel" "$QEMU" "$C/Helpers/"
clang++ -std=c++17 -O2 "$ROOT/tools/card_bridge_mac.cpp" \
    -framework CoreAudio -framework CoreFoundation -o "$C/Helpers/card_bridge_mac"
clang++ -std=c++20 -O2 -Wall -fobjc-arc "$ROOT/tools/mac_app/main.mm" -framework Cocoa \
    -framework AVFoundation -framework CoreAudio -framework UniformTypeIdentifiers \
    -o "$C/MacOS/X32 Emulator"
cp "$ROOT/tools/run_x32_mac.sh" "$ROOT/tools/osc_relay.py" "$C/Resources/emulator/tools/"

VERSION=$(git -C "$ROOT" log -1 --format=%cd --date=format:%Y.%m.%d 2>/dev/null || echo 1.0)
COMMIT=$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo unknown)
cat > "$C/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleExecutable</key><string>X32 Emulator</string>
  <key>CFBundleIdentifier</key><string>org.x32emu.console</string>
  <key>CFBundleName</key><string>X32 Emulator</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>$VERSION</string>
  <key>CFBundleVersion</key><string>$COMMIT</string>
  <key>LSMultipleInstancesProhibited</key><true/>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSMicrophoneUsageDescription</key>
  <string>The emulated console's card inputs come from the audio device you choose.</string>
</dict></plist>
PLIST

# Copy in every library that is not part of macOS and point its users at the copy.
others() {  # libraries outside macOS that file $1 loads
    otool -L "$1" | awk 'NR > 1 { sub(/ \(compat.*/, ""); sub(/^[ \t]+/, ""); print }' |
        grep -vE '^(/usr/lib/|/System/|@loader_path/)' || true
}
again=1
while [ "$again" = 1 ]; do
    again=0
    for f in "$C"/Helpers/* "$C"/Frameworks/*.dylib; do
        [ -f "$f" ] || continue
        case $f in */Frameworks/*) to=@loader_path ;; *) to=@loader_path/../Frameworks ;; esac
        others "$f" | while IFS= read -r lib; do
            name=$(basename "$lib")
            if [ "$name" != "$(basename "$f")" ] && [ ! -f "$C/Frameworks/$name" ]; then
                src=$lib
                case $src in @*) src="$(brew --prefix)/lib/$name" ;; esac
                [ -f "$src" ] || { echo "error: $f needs $lib, which was not found" >&2; exit 1; }
                cp -L "$src" "$C/Frameworks/$name"
                chmod u+w "$C/Frameworks/$name"
            fi
            # install_name_tool warns that this breaks the signature; it is signed below.
            if [ "$name" = "$(basename "$f")" ]; then
                install_name_tool -id "@loader_path/$name" "$f" 2>/dev/null
            else
                install_name_tool -change "$lib" "$to/$name" "$f" 2>/dev/null
            fi
        done
        [ -z "$(others "$f")" ] || die "could not make $f independent of: $(others "$f")"
    done
    for f in "$C"/Frameworks/*.dylib; do
        [ -f "$f" ] && [ -n "$(others "$f")" ] && again=1
    done
done

for f in "$C"/Frameworks/*.dylib "$C"/Helpers/*; do
    [ ! -f "$f" ] || codesign --force --sign "$SIGN_ID" "$f" 2>/dev/null || die "could not sign $f"
done
codesign --force --sign "$SIGN_ID" "$APP" 2>/dev/null || die "could not sign the app"
codesign --verify --deep --strict "$APP"

rm -rf "$OUT/X32 Emulator.app"
mv "$APP" "$OUT/"
rmdir "$OUT/new"
echo "Built: $OUT/X32 Emulator.app ($(du -sh "$OUT/X32 Emulator.app" | cut -f1 | tr -d ' '))"
echo "Drag it to Applications, or open it where it is."
