#!/usr/bin/env python3
"""tests/burnerd-client-test.py - the test client's "ask" mode when the service hangs up (RTM review L53).

srs-burnerd answers a caller it refuses at the door (not allowed, not set up, bad settings) and closes the connection
at once, sometimes before the client has sent its request. The client then got EPIPE from sendall(), printed a
traceback and no answer, and a check of test-burnerd failed now and then. Here a stand-in service on a scratch socket
answers the first request and closes, so the next send always meets a closed connection: the client must print the
answer it got, then CLOSED, without a traceback, every time.

    python3 -I tests/burnerd-client-test.py [ROUNDS]

Only a socket in a scratch folder; no service, no GPU.

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
"""
import os
import socket
import subprocess
import sys
import tempfile
import threading

HERE = os.path.dirname(os.path.abspath(__file__))
ROUNDS = int(sys.argv[1]) if len(sys.argv) > 1 else 40
ANSWER = b'{"ok":false,"code":"bad-settings","error":"made up for the test"}\n'


def main():
    with tempfile.TemporaryDirectory(prefix="srsc") as d:
        path = os.path.join(d, "door.sock")
        srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        srv.bind(path)
        srv.listen(16)

        def serve():
            for _ in range(ROUNDS):
                c, _ = srv.accept()
                try:
                    c.recv(65536)
                    c.sendall(ANSWER)
                finally:
                    c.close()

        t = threading.Thread(target=serve, daemon=True)
        t.start()
        bad = 0
        for _ in range(ROUNDS):
            r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "burnerd-client.py"), "ask", path,
                                '{"method":"status"}', '{"method":"status"}'], capture_output=True, text=True, timeout=20)
            lines = r.stdout.splitlines()
            if r.returncode or "Traceback" in r.stderr or lines != [ANSWER.decode().strip(), "CLOSED"]:
                bad += 1
                if bad == 1:
                    print("        exit %d, out %r, err %r" % (r.returncode, r.stdout, r.stderr[-400:]))
        t.join(5)
        srv.close()
    if bad:
        print("  FAIL  burnerd-client.py ask: %d of %d connections closed by the service gave a traceback or no answer" % (bad, ROUNDS))
        return 1
    print("  ok    burnerd-client.py ask: %d connections closed by the service right after its answer - the answer, then CLOSED, no traceback" % ROUNDS)
    return 0


if __name__ == "__main__":
    sys.exit(main())
