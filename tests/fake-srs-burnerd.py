#!/usr/bin/env python3
"""tests/fake-srs-burnerd.py - a stand-in for srs-burnerd's socket, for tests/gpu-tune-test.sh: the answers the real
service never gives (an old or foreign service, silence, garbage, hostile bytes), and a log of every request.

    fake-srs-burnerd.py SOCKET LOG MODE

Listens on the Unix socket SOCKET (one JSON object per line in, one line out), writes every request line it receives
to LOG, and answers with made-up data. It touches no GPU and no real service. MODE:

    amd       a running service (protocol 1) that knows one AMD card (PCI 0000:03:00.0)
    nvidia    a running service that knows one NVIDIA card (PCI 0000:01:00.0)
    nocard    a running service with no card
    otherver  like amd, but from another SRS version (2.98.0)
    denied    answers every connection at once with "not-allowed" and hangs up
    old       a service that speaks protocol 2
    foreign   something on the socket that says it is not srs-burnerd
    silent    accepts the connection and never answers
    garbage   answers with a line that is not JSON
    hostile   one AMD card; the version, mode and refusal words hold a quote, a backslash, a control character and
              bytes that are not UTF-8 (written to the socket as raw bytes): whatever SRS prints must still be valid JSON

Any request other than "status" and "gpu_capabilities" is logged and refused: the test then fails, because SRS may
only ever send those two. Prints "ready" when it listens; ends on SIGTERM.

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
"""
import json
import os
import signal
import socket
import sys
import threading

CAPS = ["srs-burnerd-v1", "gpu-capabilities-v1", "gpu-telemetry-v1"]
LIMITS = {"voltage_floor_mv": -150, "voltage_floor_source": "default", "suggested_floor_mv": -110,
          "sclk_ceiling_mhz": 1000, "sclk_ceiling_source": "default", "sclk_suggested_cap_mhz": 500}
AMD = {"index": 0, "card": "card0", "pci": "0000:03:00.0", "vendor": "amd", "asleep": False, "overdrive": "offsets",
       "tuning": "read-only", "limits": LIMITS}
NVIDIA = {"index": 0, "card": "card0", "pci": "0000:01:00.0", "vendor": "nvidia", "asleep": False, "overdrive": "none",
          "tuning": "read-only", "limits": None}


def main():
    path, log, mode = sys.argv[1], sys.argv[2], sys.argv[3]
    cards = {"nvidia": [NVIDIA], "nocard": []}.get(mode, [AMD])
    lock = threading.Lock()

    def note(line):
        with lock, open(log, "a", encoding="utf-8") as f:
            f.write(line + "\n")

    def answer(line):
        note(line)
        try:
            req = json.loads(line)
        except ValueError:
            return {"ok": False, "error": "a request must be one JSON object", "code": "bad-request"}
        method = req.get("method")
        if method == "status":
            return {"ok": True, "result": {
                "service": "something-else" if mode == "foreign" else "srs-burnerd",
                "version": "2.99.0@CUT@" if mode == "hostile" else "2.98.0" if mode == "otherver" else "2.99.0", "build": "2.99.0",
                "protocol_major": 2 if mode == "old" else 1, "protocol_minor": 0, "capabilities": CAPS,
                "mode": "@HOSTILE@" if mode == "hostile" else "read-only", "session": None, "profile": None}}
        if method == "gpu_capabilities":
            return {"ok": True, "result": {"gpu_count": len(cards), "lact_running": False, "gpus": cards}}
        return {"ok": False, "error": f"REFUSED by the fake service: {method}", "code": "bad-request"}

    def serve(conn):
        with conn:
            if mode == "denied":
                conn.sendall(b'{"ok":false,"error":"this user (user id 1000) is not allowed to use srs-burnerd","code":"not-allowed"}\n')
                return
            data = b""
            while True:
                while b"\n" not in data:
                    chunk = conn.recv(4096)
                    if not chunk:
                        return
                    data += chunk
                raw, data = data.split(b"\n", 1)
                line = raw.decode("utf-8", "replace")
                if mode == "silent":
                    note(line)
                    threading.Event().wait(30)
                    return
                if mode == "garbage":
                    note(line)
                    conn.sendall(b"this is not JSON\n")
                    return
                out = json.dumps(answer(line)).encode()
                if mode == "hostile":
                    # the markers become a quote, a backslash, a tab (escaped, as JSON asks) and bytes that are not UTF-8
                    out = out.replace(b"@HOSTILE@", b'a\\"b\\\\c\\td\xffe\xc3').replace(b"@CUT@", b"x\xe2\x82")
                conn.sendall(out + b"\n")

    if os.path.exists(path):
        os.unlink(path)
    srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    srv.bind(path)
    srv.listen(8)
    signal.signal(signal.SIGTERM, lambda *_: os._exit(0))
    print("ready", flush=True)
    while True:
        conn, _ = srv.accept()
        threading.Thread(target=serve, args=(conn,), daemon=True).start()


if __name__ == "__main__":
    main()
