#!/usr/bin/env python3
"""End-to-end check for CARD=tones: route Card 1-16 to channels 1-16 over OSC
and compare the console's input meters with the level sent on each channel.

Changes the console's input routing, so run it against a copy of the SD card.
"""
import math
import socket
import struct
import sys
import time

addr = ("127.0.0.1", int(sys.argv[1]) if len(sys.argv) > 1 else 10023)
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.settimeout(2)


def pad(b):
    return b + b"\0" * (4 - len(b) % 4)


def send(path, *args):
    tags, body = ",", b""
    for a in args:
        if isinstance(a, str):
            tags, body = tags + "s", body + pad(a.encode())
        else:
            tags, body = tags + "i", body + struct.pack(">i", a)
    s.sendto(pad(path.encode()) + pad(tags.encode()) + body, addr)


def recv_for(path, seconds=3):
    end = time.time() + seconds
    while time.time() < end:
        try:
            d = s.recv(8192)
        except socket.timeout:
            continue
        if d.startswith(path.encode() + b"\0"):
            return d
    raise SystemExit("FAIL: no reply for " + path)


# Routing block values 16 and 17 are Card 1-8 and Card 9-16.
for block, value in (("1-8", 16), ("9-16", 17)):
    path = "/config/routing/IN/" + block
    send(path, value)
    time.sleep(0.5)
    send(path)
    got = struct.unpack(">i", recv_for(path)[-4:])[0]
    print("%s = %d" % (path, got))
    assert got == value, "routing not accepted"
time.sleep(2)

send("/meters", "/meters/1")
time.sleep(1)
while True:  # discard meter packets queued before the routing settled
    s.settimeout(0)
    try:
        s.recv(8192)
    except OSError:
        break
s.settimeout(2)
d = recv_for("/meters/1")
start = (d.index(b",b") + 4)
count = struct.unpack_from("<i", d, start + 4)[0]
levels = struct.unpack_from("<%df" % count, d, start + 8)
bad = 0
for k in range(16):
    db = 20 * math.log10(levels[k]) if levels[k] > 0 else -200.0
    want = -6 - 3 * k
    ok = abs(db - want) < 1.0
    bad += not ok
    print("CH%02d  sent %6.1f dBFS  meter %7.1f dBFS  %s" % (k + 1, want, db, "ok" if ok else "FAIL"))
raise SystemExit("FAIL: %d channel(s) wrong" % bad if bad else 0)
