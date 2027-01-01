#!/bin/sh
# Run the X32 emulator on macOS with a permanent SD card image.
#
#   sh tools/run_x32_mac.sh                  # start (Ctrl-C to stop)
#   sh tools/run_x32_mac.sh --no-panel       # without the console window
#
# The SD card is created on first run and then reused, so console settings
# are kept. Delete it to start over. The VNC screen, QEMU monitor and OSC port
# listen on 127.0.0.1 only; audio input is off unless AUDIO_IN is set.
#
# Optional overrides: SD, FIRMWARE, QEMU, AUDIO_OUT (coreaudio|none),
# AUDIO_IN (none|coreaudio), VNC_DISP (port 5900+N), MON_PORT, OSC_PORT,
# MODEL (M32|X32), BUILD, EMU (engine binary), CARD, CARD_PORT, CARD_BUFFER,
# CARD_BLOCK, OUT_BUFFER, OUT_DEVICE_BUFFER, STATS, OUT_TAP.
#
# Multichannel input: CARD="BlackHole 16ch" feeds that device into the emulated
# expansion card (channels 1-16 = Card 1-16; route them on the console under
# Routing > Inputs). "BlackHole 64ch" gives all 32. CARD=tones sends test tones
# on channels 1-16 instead. Needs AUDIO_OUT, which keeps the engine at real time.
#
# Build first (from emulator/):
#   sh tools/build_mac.sh
# BUILD selects another build directory. Put the firmware .update file in
# firmware/ at the top of the repository, or set FIRMWARE. Use a separate SD for
# each firmware version: the card holds files of the version that made it.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
BUILD=${BUILD:-"$ROOT/build-mac"}
case $BUILD in /*) ;; *) BUILD="$ROOT/$BUILD" ;; esac
EMU=${EMU:-"$BUILD/x32emu"}
case $EMU in /*) ;; *) EMU="$ROOT/$EMU" ;; esac
QEMU=${QEMU:-"${QEMU_DIR:-$HOME/qemu}/build/qemu-system-arm"}
SD=${SD:-"$ROOT/run/sd_mac.img"}
AUDIO_OUT=${AUDIO_OUT:-coreaudio}
AUDIO_IN=${AUDIO_IN:-none}
VNC_DISP=${VNC_DISP:-10}
VNC_PORT=$((5900 + VNC_DISP))
MON_PORT=${MON_PORT:-4590}
OSC_PORT=${OSC_PORT:-10023}
FWD_PORT=$((OSC_PORT + 1000))  # QEMU's side of the OSC relay
MODEL=${MODEL:-M32}
CARD=${CARD:-}
CARD_PORT=${CARD_PORT:-10025}
# Buffers, in sample frames at 48 kHz (48 = 1 ms).
CARD_BUFFER=${CARD_BUFFER:-2048}  # input, before the console; 1024 for less delay
CARD_BLOCK=${CARD_BLOCK:-64}      # per packet between engine and card bridge
OUT_BUFFER=${OUT_BUFFER:-1024}    # output, after the console
OUT_DEVICE_BUFFER=${OUT_DEVICE_BUFFER:-256}  # then in each of CoreAudio's 3 buffers
STATS=${STATS:-}                  # file for the engine's counters
OUT_TAP=${OUT_TAP:-monitor}       # console bus you hear: monitor (follows solo) or main

PANEL=1
case "${1:-}" in
    "") ;;
    --no-panel) PANEL=0 ;;
    *) echo "Usage: $0 [--no-panel]" >&2; exit 2 ;;
esac

die() { echo "error: $*" >&2; exit 1; }

[ -x "$EMU" ] || die "$EMU not found. Build it: sh tools/build_mac.sh"
[ -x "$QEMU" ] || die "$QEMU not found. Build it: sh tools/build_mac.sh"
if [ -z "${FIRMWARE:-}" ]; then
    FW_DIR=$(cd -- "$ROOT/.." && pwd)/firmware
    FIRMWARE="$FW_DIR/X32_Firmware_4.13.update"
    if [ ! -f "$FIRMWARE" ]; then  # any other name will do if there is only one
        set -- "$FW_DIR"/*.update
        [ -f "$1" ] || die "no firmware: put the .update file in $FW_DIR or set FIRMWARE=/path/to/file.update"
        [ $# -eq 1 ] || die "several .update files in $FW_DIR: choose one with FIRMWARE=/path/to/file.update"
        FIRMWARE=$1
    fi
fi
[ -f "$FIRMWARE" ] || die "firmware not found: $FIRMWARE"
for port in "$VNC_PORT" "$MON_PORT"; do
    if nc -z 127.0.0.1 "$port" 2>/dev/null; then
        die "port $port is in use (is the emulator already running?)"
    fi
done

if [ ! -f "$SD" ]; then
    echo "Creating SD card: $SD"
    mkdir -p "$(dirname -- "$SD")"
    "$EMU" mk-sd "$FIRMWARE" "$SD.tmp"
    mv "$SD.tmp" "$SD"
fi

if [ -n "$CARD" ]; then
    BRIDGE="$BUILD/card_bridge_mac"
    if [ ! -x "$BRIDGE" ] || [ "$ROOT/tools/card_bridge_mac.cpp" -nt "$BRIDGE" ] ||
        [ "$ROOT/tools/card_bridge_core.h" -nt "$BRIDGE" ]; then
        mkdir -p "$BUILD"
        clang++ -std=c++17 -O2 "$ROOT/tools/card_bridge_mac.cpp" \
            -framework CoreAudio -framework CoreFoundation -o "$BRIDGE" ||
            die "could not build the card bridge"
    fi
    [ "$AUDIO_OUT" != none ] || echo "warning: CARD without AUDIO_OUT runs unpaced" >&2
fi

WORK=$(mktemp -d "${TMPDIR:-/tmp}/x32.XXXXXX")
DSP_PID=""
RUN_PID=""
PANEL_PID=""
RELAY_PID=""
CARD_PID=""

cleanup() {
    trap - EXIT INT TERM HUP
    # The console saves changes only about every 100 seconds, so send its own
    # shutdown command (/-stat/lock 2), which saves within a second or two.
    # Then ask QEMU to quit so it closes the SD card cleanly.
    if [ -n "$RUN_PID" ] && kill -0 "$RUN_PID" 2>/dev/null; then
        echo "Saving console settings..."
        printf '/-stat/lock\000,i\000\000\000\000\000\002' |
            nc -u -w 1 127.0.0.1 "$FWD_PORT" >/dev/null 2>&1 || true
        sleep 3
        echo quit | nc -w 2 127.0.0.1 "$MON_PORT" >/dev/null 2>&1 || true
        wait "$RUN_PID" 2>/dev/null || true
    fi
    [ -z "$PANEL_PID" ] || kill "$PANEL_PID" 2>/dev/null || true
    if [ -n "$RELAY_PID" ]; then
        kill "$RELAY_PID" 2>/dev/null || true
        wait "$RELAY_PID" 2>/dev/null || true
    fi
    [ -z "$DSP_PID" ] || kill "$DSP_PID" 2>/dev/null || true
    # The card bridge exits (and logs its totals) once the DSP server is gone.
    if [ -n "$CARD_PID" ]; then
        sleep 0.5
        kill "$CARD_PID" 2>/dev/null || true
    fi
    echo "Stopped. Logs: $WORK"
}
trap cleanup EXIT
trap 'exit 130' INT TERM HUP

# Give the engine and QEMU their own process groups, so Ctrl-C reaches only this
# script and the console can still save.
set -m
"$EMU" dsp-server --sock "$WORK/dsp.sock" --tone-amp 0 \
    --audio-out "$AUDIO_OUT" --audio-in "$AUDIO_IN" --out-buffer "$OUT_BUFFER" --out-device-buffer "$OUT_DEVICE_BUFFER" --out-tap "$OUT_TAP" \
    ${STATS:+--stats "$STATS"} \
    ${CARD:+--card-bridge "tcp:127.0.0.1:$CARD_PORT" --card-block "$CARD_BLOCK"} >"$WORK/dsp.log" 2>&1 &
DSP_PID=$!
i=0
while [ ! -S "$WORK/dsp.sock" ]; do
    i=$((i + 1))
    [ "$i" -le 100 ] || die "DSP server did not start; see $WORK/dsp.log"
    sleep 0.1
done

if [ -n "$CARD" ]; then
    if [ "$CARD" = tones ]; then
        "$BRIDGE" --connect "127.0.0.1:$CARD_PORT" --tones --prefill "$CARD_BUFFER" >"$WORK/card.log" 2>&1 &
    else
        "$BRIDGE" --connect "127.0.0.1:$CARD_PORT" --device "$CARD" --prefill "$CARD_BUFFER" >"$WORK/card.log" 2>&1 &
    fi
    CARD_PID=$!
    sleep 0.5
    kill -0 "$CARD_PID" 2>/dev/null || die "card bridge failed: $(cat "$WORK/card.log")"
fi

X32_DSP_SOCK="$WORK/dsp.sock" X32_SURFACE_SOCK="$WORK/surface.sock" \
    "$EMU" run "$FIRMWARE" --qemu "$QEMU" --workdir "$WORK" --sd "$SD" \
    --config "LCD=800,480,0,80:MDL=$MODEL:MAC=00,11,22,33,44,55" \
    --vnc "127.0.0.1:$VNC_DISP" \
    --monitor "tcp:127.0.0.1:$MON_PORT,server,nowait" \
    --timeout 0 --no-trace >"$WORK/run.log" 2>&1 &
RUN_PID=$!
set +m
i=0
while ! nc -z 127.0.0.1 "$VNC_PORT" 2>/dev/null; do
    i=$((i + 1))
    kill -0 "$RUN_PID" 2>/dev/null && [ "$i" -le 100 ] || die "QEMU did not start; see $WORK/run.log"
    sleep 0.1
done

# OSC (X32-Edit / M32-Edit), this Mac only: editor -> relay -> QEMU -> console.
# The relay replaces the console's private address in its replies.
(echo "hostfwd_add udp:127.0.0.1:$FWD_PORT-:10023"; sleep 1) |
    nc 127.0.0.1 "$MON_PORT" >"$WORK/monitor.log"
python3 "$ROOT/tools/osc_relay.py" "$OSC_PORT" "$FWD_PORT" >"$WORK/relay.log" 2>&1 &
RELAY_PID=$!
sleep 0.5
if grep -q "Could not" "$WORK/monitor.log" || ! kill -0 "$RELAY_PID" 2>/dev/null; then
    echo "warning: OSC port $OSC_PORT or $FWD_PORT is in use; remote control is unavailable" >&2
fi

if [ "$PANEL" = 1 ]; then
    "$BUILD/x32panel" --surface "$WORK/surface.sock" --vnc "127.0.0.1:$VNC_PORT" \
        >"$WORK/panel.log" 2>&1 &
    PANEL_PID=$!
fi

echo "$MODEL running (screen on 127.0.0.1:$VNC_PORT, OSC on 127.0.0.1:$OSC_PORT, SD card $SD). Press Ctrl-C to stop."
wait "$RUN_PID"
