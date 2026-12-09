#!/usr/bin/env python3
# tests/fdpass-launch.py - hand descriptors to a program the way systemd does (socket activation plus OpenFile=), then exec it
# in place (SRS 4.0 "see everything", chain C, task 10). The program keeps this process's PID, so LISTEN_PID is right and the
# caller's recorded PID ends it.
#
#   python3 -I tests/fdpass-launch.py --socket PATH [--socket-last] [--file PATH:NAME[:rw]]... [--probe-write] -- PROGRAM ARGS...
#
#   --socket PATH     make a listening AF_UNIX stream socket at PATH (mode 0666, as srs-burnerd.socket) and pass it,
#                     named "srs-burnerd.socket"; without it no socket is passed
#   --socket-last     put the socket after the files (it is first by default)
#   --file PATH:NAME  open PATH read-only (as OpenFile=...:read-only does) and pass it named NAME; ":rw" opens it read-write
#                     instead (a test of a descriptor the service must refuse)
#   --probe-write     before the exec, try pwrite on every read-only file passed and say whether it was refused (EBADF)
#
# The descriptors land on 3, 4, ... in the order given; LISTEN_FDS, LISTEN_FDNAMES and LISTEN_PID are set.
#
# SAFETY: a test helper only. It refuses any PATH that resolves under /dev or /sys (but /dev/null, opened read-only), so a typo
# can never hand over a real /dev/cpu/N/msr: the tests pass the made-up ROOT/dev/cpu/N/msr files, which tests/fake_hw_c.c
# reports as char 202:N.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
import errno
import fcntl
import os
import socket
import stat
import sys


def die(msg):
    sys.stderr.write("fdpass-launch: %s\n" % msg)
    sys.exit(2)


def main(argv):
    sock_path, sock_last, files, probe, prog = None, False, [], False, None
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == "--":
            prog = argv[i + 1:]
            break
        if a == "--socket" and i + 1 < len(argv):
            sock_path = argv[i + 1]
            i += 2
        elif a == "--socket-last":
            sock_last = True
            i += 1
        elif a == "--file" and i + 1 < len(argv):
            parts = argv[i + 1].rsplit(":", 2)
            if len(parts) == 3 and parts[2] == "rw":
                files.append((parts[0], parts[1], True))
            else:
                p, _, n = argv[i + 1].rpartition(":")
                if not p or not n:
                    die("--file wants PATH:NAME")
                files.append((p, n, False))
            i += 2
        elif a == "--probe-write":
            probe = True
            i += 1
        else:
            die("unknown argument %r" % a)
    if not prog:
        die("no program after --")
    opened = []   # (fd, name)
    for path, name, rw in files:
        real = os.path.realpath(path)
        if real != "/dev/null" and (real == "/dev" or real.startswith("/dev/") or real == "/sys" or real.startswith("/sys/")):
            die("refusing %s: it is under /dev or /sys (the tests pass made-up files only)" % path)
        if real == "/dev/null" and rw:
            die("refusing /dev/null read-write")
        fd = os.open(path, os.O_RDWR if rw else os.O_RDONLY)
        if probe and not rw:
            try:
                os.pwrite(fd, b"\0" * 8, 0x10)
                print("fdpass-launch: pwrite on %s was NOT refused" % name, flush=True)
            except OSError as e:
                print("fdpass-launch: pwrite on %s refused: %s" % (name, errno.errorcode.get(e.errno, str(e.errno))), flush=True)
        opened.append((fd, name))
    if sock_path is not None:
        try:
            if stat.S_ISSOCK(os.lstat(sock_path).st_mode):
                os.unlink(sock_path)
        except FileNotFoundError:
            pass
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        old = os.umask(0o111)
        try:
            s.bind(sock_path)
        finally:
            os.umask(old)
        s.listen(16)
        sfd = (s.detach(), "srs-burnerd.socket")
        opened = opened + [sfd] if sock_last else [sfd] + opened
    # move every descriptor out of the way first, then onto 3, 4, ... (a target number may hold another one of ours)
    high = [(fcntl.fcntl(fd, fcntl.F_DUPFD_CLOEXEC, 3 + len(opened) + 16), name) for fd, name in opened]
    for fd, _ in opened:
        os.close(fd)
    for k, (fd, _) in enumerate(high):
        os.dup2(fd, 3 + k, inheritable=True)
        os.close(fd)
    env = dict(os.environ)
    env["LISTEN_FDS"] = str(len(high))
    env["LISTEN_FDNAMES"] = ":".join(n for _, n in high)
    env["LISTEN_PID"] = str(os.getpid())
    sys.stdout.flush()
    os.execvpe(prog[0], prog, env)


if __name__ == "__main__":
    main(sys.argv[1:])
