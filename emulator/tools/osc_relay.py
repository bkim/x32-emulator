#!/usr/bin/env python3
"""Loopback OSC relay between X32-Edit/M32-Edit and the emulated console.

The firmware reports its address on QEMU's private network (10.0.2.15) in
/xinfo and /status replies, and the editors then connect to that unreachable
address. This relay rewrites it to 127.0.0.1.

Usage: osc_relay.py <listen_port> <qemu_forward_port>
"""
import select
import socket
import sys

# Both are 9 bytes, so OSC string padding is unchanged.
GUEST, HOST = b"10.0.2.15", b"127.0.0.1"


def main() -> None:
    listen_port, console_port = int(sys.argv[1]), int(sys.argv[2])
    server = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    server.bind(("127.0.0.1", listen_port))
    upstream, clients = {}, {}  # one console-side socket per editor
    while True:
        for sock in select.select([server, *clients], [], [])[0]:
            data, addr = sock.recvfrom(65535)
            if sock is server:
                if addr not in upstream:
                    out = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                    upstream[addr], clients[out] = out, addr
                upstream[addr].sendto(data, ("127.0.0.1", console_port))
            else:
                server.sendto(data.replace(GUEST, HOST), clients[sock])


if __name__ == "__main__":
    main()
