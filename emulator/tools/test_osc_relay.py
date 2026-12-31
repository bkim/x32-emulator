#!/usr/bin/env python3
"""Check that osc_relay keeps an editor's subscriptions alive.

A fake console stands in for the emulator. Usage: python3 test_osc_relay.py
"""
import pathlib
import socket
import subprocess
import sys
import time

RELAY = pathlib.Path(__file__).with_name("osc_relay.py")
RENEW = b"/renew\0\0,\0\0\0"
XREMOTE = b"/xremote\0\0\0\0,\0\0\0"
failures = 0


def udp():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", 0))
    return s


def received(sock, seconds):
    out, end = [], time.time() + seconds
    while time.time() < end:
        sock.settimeout(max(end - time.time(), 0.01))
        try:
            out.append(sock.recv(2048))
        except OSError:
            pass
    return out


def check(name, ok):
    global failures
    failures += not ok
    print("ok  " if ok else "FAIL", name)


console = udp()
probe = udp()
port = probe.getsockname()[1]
probe.close()
relay = subprocess.Popen([sys.executable, str(RELAY), str(port),
                          str(console.getsockname()[1]), "0.2"])
try:
    time.sleep(0.5)
    editor = udp()
    send = lambda data: editor.sendto(data, ("127.0.0.1", port))

    send(b"/status\0,\0\0\0")
    check("no renewal without a subscription", RENEW not in received(console, 0.7))

    send(b"/batchsubscribe\0,\0\0\0")
    first = received(console, 0.05)
    check("asks for change updates at once (/xremote)", XREMOTE in first)
    later = received(console, 1.0)
    check("renews a silent editor's subscription", later.count(RENEW) >= 2)
    check("keeps asking for change updates", later.count(XREMOTE) >= 2)

    send(b"/unsubscribe\0\0\0\0,\0\0\0")
    received(console, 0.3)
    check("stops after /unsubscribe", RENEW not in received(console, 0.7))

    send(b"/formatsubscribe\0\0\0\0,\0\0\0")
    check("renews formatsubscribe too", RENEW in received(console, 0.7))

    editor.close()
    received(console, 0.5)
    check("stops once the editor has gone", RENEW not in received(console, 0.7))
finally:
    relay.kill()
    relay.wait()
sys.exit(1 if failures else 0)
