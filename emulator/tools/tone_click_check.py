#!/usr/bin/env python3
"""Count clicks in a recording of the emulator playing a steady 1 kHz tone.

With CARD=tones, channel 1 carries 1 kHz. Mute the other channels, route it to
the main bus (OUT_TAP=main), record the output at 48 kHz and pass the WAV file
here. A 1 kHz tone repeats every 48 samples, so any sample that differs from
the one 48 earlier marks a break. Exits 1 if there are any, or if it is silent.
"""
import array
import sys


def load(path):
    data = open(path, "rb").read()
    fmt = data.index(b"fmt ") + 8
    channels = int.from_bytes(data[fmt + 2:fmt + 4], "little")
    rate = int.from_bytes(data[fmt + 4:fmt + 8], "little")
    bits = int.from_bytes(data[fmt + 14:fmt + 16], "little")
    if rate != 48000 or bits not in (16, 32):
        sys.exit(f"{path}: need 48 kHz, 16 or 32-bit integer samples")
    samples = array.array("h" if bits == 16 else "i")
    body = data[data.index(b"data") + 8:]
    samples.frombytes(body[:len(body) // samples.itemsize * samples.itemsize])
    return [v / 2 ** (bits - 1) for v in samples[::channels]]


def clicks(x):
    """Start positions of the breaks, at most one per 200 samples."""
    peak = max(map(abs, x), default=0)
    found, last = [], -10 ** 9
    for n in range(48, len(x)):
        if abs(x[n] - x[n - 48]) > peak * 0.01:
            if n - last > 200:
                found.append(n)
            last = n
    return found


def main():
    x = load(sys.argv[1])[48000:]  # the first second may hold the start-up
    if max(map(abs, x), default=0) < 1e-3:
        print("FAIL silent recording")
        return 1
    found = clicks(x)
    print(f"{'FAIL' if found else 'ok'}   {len(found)} clicks in {len(x) / 48000:.1f} s")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
