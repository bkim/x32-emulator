#!/usr/bin/env python3
"""Loopback OSC relay between X32-Edit/M32-Edit and the emulated console.

The firmware reports its address on QEMU's private network (10.0.2.15) in
/xinfo and /status replies, and the editors then connect to that unreachable
address. This relay rewrites it to 127.0.0.1.

Subscriptions expire unless renewed, and M32-Edit has been seen to send no
/renew to the emulator, which froze its meters after about 25 seconds. So the
relay renews for any editor that has subscribed, until it unsubscribes from
everything or closes its port. It sends /xremote for them too: without it the
console does not report changes, such as the other fader of a linked pair.

Usage: osc_relay.py <listen_port> <qemu_forward_port> [renew_seconds]
"""
import select
import socket
import sys
import time

# Both are 9 bytes, so OSC string padding is unchanged.
GUEST, HOST = b"10.0.2.15", b"127.0.0.1"
SUBSCRIBE = {b"/subscribe", b"/batchsubscribe", b"/formatsubscribe"}
RENEW = b"/renew\0\0,\0\0\0"  # no argument: renew everything
XREMOTE = b"/xremote\0\0\0\0,\0\0\0"  # send me changes made on the console


def is_open(port: int) -> bool:
    """True while some program still holds this local UDP port."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        try:
            probe.bind(("0.0.0.0", port))
        except OSError:
            return True
    return False


def main() -> None:
    listen_port, console_port = int(sys.argv[1]), int(sys.argv[2])
    server = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    server.bind(("127.0.0.1", listen_port))
    renew_every = float(sys.argv[3]) if len(sys.argv) > 3 else 8.0
    upstream, clients = {}, {}  # one console-side socket per editor
    subscribed = set()  # editors whose subscriptions need renewing
    next_renew = time.monotonic() + renew_every
    while True:
        wait = max(next_renew - time.monotonic(), 0)
        ready = select.select([server, *clients], [], [], wait)[0]
        if time.monotonic() >= next_renew:
            next_renew = time.monotonic() + renew_every
            for addr in list(subscribed):
                if is_open(addr[1]):
                    for message in (RENEW, XREMOTE):
                        upstream[addr].sendto(message, ("127.0.0.1", console_port))
                else:
                    subscribed.discard(addr)
        for sock in ready:
            data, addr = sock.recvfrom(65535)
            if sock is server:
                if addr not in upstream:
                    out = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                    upstream[addr], clients[out] = out, addr
                upstream[addr].sendto(data, ("127.0.0.1", console_port))
                name = data.split(b"\0", 1)[0]
                if name in SUBSCRIBE:
                    if addr not in subscribed:
                        upstream[addr].sendto(XREMOTE, ("127.0.0.1", console_port))
                    subscribed.add(addr)
                elif name == b"/unsubscribe" and data[len(b"/unsubscribe"):].strip(b"\0,") == b"":
                    subscribed.discard(addr)
            else:
                server.sendto(data.replace(GUEST, HOST), clients[sock])


if __name__ == "__main__":
    main()
