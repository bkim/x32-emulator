#!/usr/bin/env python3
"""Honour sub-millisecond timer deadlines on hosts without ppoll (macOS).

Without ppoll, qemu_poll_ns() rounds every timeout up to a whole millisecond.
The CSPI model arms a few-microsecond timer for each word on the wire, so each
8-word burst of the X32's DSP streaming engine waited about 1.26 ms, and the
firmware's meter reads came round only about once a second.

For deadlines under 1 ms: take any ready descriptors, otherwise sleep for the
exact time and look again.
"""
import os
import pathlib
import sys

Q = pathlib.Path(os.environ.get("QEMU_DIR", "/root/qemu"))
p = Q / "util/qemu-timer.c"
t = p.read_text()

old = """#else
    return g_poll(fds, nfds, qemu_timeout_ns_to_ms(timeout));
#endif"""
new = """#else
#ifndef _WIN32
    /* X32: g_poll() only has millisecond resolution */
    if (timeout > 0 && timeout < 1000000) {
        int ready = g_poll(fds, nfds, 0);
        if (ready == 0) {
            struct timespec ts = { .tv_sec = 0, .tv_nsec = timeout };
            nanosleep(&ts, NULL);
            ready = g_poll(fds, nfds, 0);
        }
        return ready;
    }
#endif
    return g_poll(fds, nfds, qemu_timeout_ns_to_ms(timeout));
#endif"""

if new in t:
    print("  util/qemu-timer.c: already patched")
elif old not in t:
    print("FATAL: qemu_poll_ns pattern not found")
    sys.exit(1)
else:
    p.write_text(t.replace(old, new, 1))
    print("  util/qemu-timer.c: patched (sub-millisecond timeouts)")
