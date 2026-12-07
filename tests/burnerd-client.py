#!/usr/bin/env python3
"""tests/burnerd-client.py - a small client and helpers for tests/burnerd-test.sh (srs-burnerd's tests).

    burnerd-client.py ask SOCKET LINE...        send the lines on ONE connection, print one answer line per line
    burnerd-client.py raw SOCKET FILE           send FILE's bytes as they are, print everything until the service
                                                closes the connection (at most 10 s), then "CLOSED"
    burnerd-client.py idle SOCKET               connect, send nothing, print how many seconds until the service hangs up
    burnerd-client.py flood SOCKET N            hold N idle connections open, then print the answer to one more
    burnerd-client.py storm SOCKET N            N connections one after the other: print how many answers had each code
    burnerd-client.py keepalive SOCKET SECONDS  send an empty line every 0.3 s; print how many seconds until it hangs up
    burnerd-client.py change SOCKET FILE TEXT   ask "status", write TEXT into FILE, ask "status" again on the same
                                                connection; print both answers
    burnerd-client.py notify PATH OUT           a stand-in for systemd's notify socket: every message goes to OUT
    burnerd-client.py activate SOCKET -- CMD... listen on SOCKET and start CMD with it as fd 3 (LISTEN_PID /
                                                LISTEN_FDS), as systemd's socket activation does
    burnerd-client.py par SOCKET LINE...        send each line on its OWN connection, all at the same moment (one
                                                thread each); print the answers in the order of the lines
    burnerd-client.py hold SOCKET OUT SECONDS BEGIN-LINE [LINE...]
                                                a tuning session's client (phase 5): send BEGIN-LINE, then each LINE with
                                                @TOKEN@ replaced by the session's name; every answer goes to OUT (one per
                                                line, flushed); then a heartbeat every SECONDS (0 = none) until it is
                                                killed - the test kills it (kill -9) to play a crashed window
    burnerd-client.py hold-cpu SOCKET OUT SECONDS BEGIN-LINE [LINE...]
                                                (4.0) the same for a CPU CO session: the heartbeat is cpu_co_heartbeat

It talks only to the socket paths it is given (the test's scratch folder). It never touches a GPU or a real service.

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
"""
import json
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
            # RTM review L53: the service may answer at the door (not allowed, not set up, bad settings) and hang up
            # before the request is sent; sendall() then fails with EPIPE. Read the answer it already sent anyway (as
            # "raw" mode and the real client, gpu_tune.c, do), or print CLOSED
            try:
                s.sendall(line.encode() + b"\n")
            except (BrokenPipeError, ConnectionResetError):
                pass
            try:
                ans, buf = readline(s, buf)
            except (ConnectionResetError, BrokenPipeError):
                ans = None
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
    elif mode == "storm":
        counts = {}
        for _ in range(int(sys.argv[3])):
            s = conn(sys.argv[2])
            try:   # the service may answer at the door and hang up before the request is sent: read its answer anyway
                s.sendall(b'{"method":"status"}\n')
            except OSError:
                pass
            try:
                ans, _ = readline(s, b"")
            except OSError:
                ans = None
            s.close()
            code = "closed"
            if ans is not None:
                d = json.loads(ans)
                code = "ok" if d.get("ok") else d.get("code", "?")
            counts[code] = counts.get(code, 0) + 1
        print(" ".join("%s=%d" % kv for kv in sorted(counts.items())))
    elif mode == "keepalive":
        s = conn(sys.argv[2])
        t0 = time.time()
        end = t0 + float(sys.argv[3])
        s.settimeout(0.3)
        try:
            while time.time() < end:
                s.sendall(b"\n")
                try:
                    if s.recv(1) == b"":
                        break
                except socket.timeout:
                    pass
        except OSError:
            pass
        print("%.1f" % (time.time() - t0))
    elif mode == "change":
        s = conn(sys.argv[2])
        s.sendall(b'{"method":"status"}\n')
        ans, buf = readline(s, b"")
        print(ans.decode() if ans is not None else "CLOSED", flush=True)
        with open(sys.argv[3], "w") as f:
            f.write(sys.argv[4])
        try:
            s.sendall(b'{"method":"status"}\n')
            ans, buf = readline(s, buf)
        except OSError:
            ans = None
        print(ans.decode() if ans is not None else "CLOSED", flush=True)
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
    elif mode == "par":
        import threading
        lines = sys.argv[3:]
        out = [None] * len(lines)
        socks = [conn(sys.argv[2]) for _ in lines]
        go = threading.Barrier(len(lines))

        def one(i):
            go.wait()
            socks[i].sendall(lines[i].encode() + b"\n")
            ans, _ = readline(socks[i], b"")
            out[i] = ans.decode("utf-8", "replace") if ans is not None else "CLOSED"

        th = [threading.Thread(target=one, args=(i,)) for i in range(len(lines))]
        for t in th:
            t.start()
        for t in th:
            t.join()
        for a in out:
            print(a)
    elif mode in ("hold", "hold-cpu"):
        beat = "cpu_co_heartbeat" if mode == "hold-cpu" else "tuning_session_heartbeat"
        s = conn(sys.argv[2])
        out = open(sys.argv[3], "a")
        every = float(sys.argv[4])
        buf = b""
        s.sendall(sys.argv[5].encode() + b"\n")
        ans, buf = readline(s, buf)
        out.write((ans or b"CLOSED").decode("utf-8", "replace") + "\n")
        out.flush()
        token = json.loads(ans)["result"]["session"] if ans and json.loads(ans).get("ok") else ""
        for line in sys.argv[6:]:
            s.sendall(line.replace("@TOKEN@", token).encode() + b"\n")
            ans, buf = readline(s, buf)
            out.write((ans or b"CLOSED").decode("utf-8", "replace") + "\n")
            out.flush()
        out.write("HOLDING\n")
        out.flush()
        while True:
            time.sleep(every if every > 0 else 3600)
            if every > 0:
                s.sendall(('{"method":"%s","session":"%s"}\n' % (beat, token)).encode())
                ans, buf = readline(s, buf)
    else:
        sys.exit("unknown mode " + mode)


if __name__ == "__main__":
    main()
