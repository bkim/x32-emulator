#!/usr/bin/env python3
"""Stand in for the DSP server's card port and check what card_bridge_mac sends.

Usage: test_card_bridge.py /path/to/card_bridge_mac
"""
import math
import socket
import struct
import subprocess
import sys

MAGIC, CH, FRAMES = 0x32445243, 32, 4800
PACKET = struct.Struct("<4I32f")


def recv_exact(c, n):
    buf = b""
    while len(buf) < n:
        d = c.recv(n - len(buf))
        if not d:
            raise SystemExit("FAIL: bridge closed the connection")
        buf += d
    return buf


# --prefill sets the input buffer; nonsense is refused before connecting.
for bad in ("0", "abc", "99999999"):
    r = subprocess.run([sys.argv[1], "--connect", "127.0.0.1:1", "--tones", "--prefill", bad],
                       capture_output=True, timeout=5)
    assert r.returncode == 2, "--prefill %s was accepted" % bad

srv = socket.socket()
srv.bind(("127.0.0.1", 0))
srv.listen(1)
srv.settimeout(5)
proc = subprocess.Popen(
    [sys.argv[1], "--connect", "127.0.0.1:%d" % srv.getsockname()[1], "--tones", "--prefill", "1024"])
try:
    conn, _ = srv.accept()
    conn.settimeout(5)
    peak = [0.0] * CH
    for seq in range(FRAMES):
        conn.sendall(PACKET.pack(MAGIC, seq, 1, CH, *([0.0] * CH)))
        magic, _, frames, channels, *samples = PACKET.unpack(recv_exact(conn, PACKET.size))
        assert (magic, frames, channels) == (MAGIC, 1, CH), "bad header"
        peak = [max(p, abs(s)) for p, s in zip(peak, samples)]
    # A block of frames in one packet is answered with a block of the same size.
    for n in (64, 1, 256):
        conn.sendall(struct.pack("<4I", MAGIC, 0, n, CH) + bytes(n * CH * 4))
        magic, _, frames, channels = struct.unpack("<4I", recv_exact(conn, 16))
        assert (magic, frames, channels) == (MAGIC, n, CH), "bad block header"
        block = struct.unpack("<%df" % (n * CH), recv_exact(conn, n * CH * 4))
        assert n < 48 or max(abs(s) for s in block[0::CH]) > 0.49, "no tone in the block"
    # --tones: channel k (0-based, k < 16) peaks at -(6 + 3k) dBFS; 17-32 are silent.
    for k in range(16):
        db = 20 * math.log10(peak[k])
        assert abs(db + 6 + 3 * k) < 0.2, "channel %d peak %.2f dB" % (k + 1, db)
    assert max(peak[16:]) == 0.0, "channels 17-32 not silent"
    conn.close()
    assert proc.wait(timeout=5) == 0, "bridge did not exit cleanly on disconnect"
    print("bridge protocol test passed")
finally:
    if proc.poll() is None:
        proc.kill()
