#!/usr/bin/env python3
"""tests/burnerd-client.py - a small client and helpers for tests/burnerd-test.sh (srs-burnerd's tests).

    burnerd-client.py ask SOCKET LINE...        send the lines on ONE connection, print one answer line per line
    burnerd-client.py raw SOCKET FILE           send FILE's bytes as they are, print everything until the service
                                                closes the connection (at most 10 s), then "CLOSED"
    burnerd-client.py idle SOCKET               connect, send nothing, print how many seconds until the service hangs up
    burnerd-client.py flood SOCKET N            hold N idle connections open, then print the answer to one more
    burnerd-client.py notify PATH OUT           a stand-in for systemd's notify socket: every message goes to OUT
    burnerd-client.py activate SOCKET -- CMD... listen on SOCKET and start CMD with it as fd 3 (LISTEN_PID /
                                                LISTEN_FDS), as systemd's socket activation does

It talks only to the socket paths it is given (the test's scratch folder). It never touches a GPU or a real service.

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
"""
import os
import socket
import sys
import time


def conn(path):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(10)
    s.connect(path)
    return s


def readline(s, buf):
    while b"\n" not in buf:
        chunk = s.recv(65536)
        if not chunk:
            return None, buf
        buf += chunk
    line, buf = buf.split(b"\n", 1)
    return line, buf


def main():
    mode = sys.argv[1]
    if mode == "ask":
        s = conn(sys.argv[2])
        buf = b""
        for line in sys.argv[3:]:
            s.sendall(line.encode() + b"\n")
            ans, buf = readline(s, buf)
            print(ans.decode("utf-8", "replace") if ans is not None else "CLOSED", flush=True)
            if ans is None:
                break
    elif mode == "raw":
        s = conn(sys.argv[2])
        with open(sys.argv[3], "rb") as f:
            data = f.read()
        try:
            s.sendall(data)
        except OSError:
            pass   # the service may hang up before it has read everything
        out = b""
        end = time.time() + 10
        try:
            while time.time() < end:
                chunk = s.recv(65536)
                if not chunk:
                    break
                out += chunk
        except OSError:
            pass
        sys.stdout.write(out.decode("utf-8", "replace"))
        print("CLOSED")
    elif mode == "idle":
        s = conn(sys.argv[2])
        s.settimeout(30)
        t0 = time.time()
        try:
            s.recv(1)
        except OSError:
            pass
        print("%.1f" % (time.time() - t0))
    elif mode == "flood":
        held = [conn(sys.argv[2]) for _ in range(int(sys.argv[3]))]
        time.sleep(0.3)
        s = conn(sys.argv[2])
        s.sendall(b'{"method":"status"}\n')
        ans, _ = readline(s, b"")
        print(ans.decode() if ans is not None else "CLOSED")
        for h in held:
            h.close()
    elif mode == "notify":
        path, out = sys.argv[2], sys.argv[3]
        s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        s.bind(path)
        print("ready", flush=True)
        while True:
            msg = s.recv(4096)
            with open(out, "ab") as f:
                f.write(msg.replace(b"\n", b"|") + b"\n")
    elif mode == "activate":
        path = sys.argv[2]
        cmd = sys.argv[sys.argv.index("--") + 1:]
        srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        srv.bind(path)
        srv.listen(8)
        pid = os.fork()
        if pid == 0:
            os.dup2(2, 1)   # not the caller's stdout: a shell's $(...) would wait for the service to end
            os.dup2(srv.fileno(), 3)
            os.set_inheritable(3, True)
            env = dict(os.environ, LISTEN_PID=str(os.getpid()), LISTEN_FDS="1")
            os.execve(cmd[0], cmd, env)
        srv.close()
        print(pid, flush=True)
    else:
        sys.exit("unknown mode " + mode)


if __name__ == "__main__":
    main()
