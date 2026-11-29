#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# tests/fake-lactd.py - a stand-in for LACT's daemon (lactd) for the "Apply through LACT" tests (SRS 3.0, Quick tune).
# It answers on a SCRATCH socket only, as LACT 0.10.1 answers (the shapes of the coordinator's read-only probe of a real
# lactd, 2026-11-29; every value here is MADE UP): one JSON line per request, {"command": NAME, "args": ...}, one line
# back, {"status": "ok", "data": ...} or {"status": "error", "data": "..."}. It logs every request (one JSON line each)
# and what its confirm timer did, so a test can check the sequence: get, set, then confirm only after the user's click;
# revert when the user does not keep them; LACT's own timer putting the old values back.
#
#   tests/fake-lactd.py SOCKET LOG [--version V] [--timer S] [--refuse-set] [--id ID] [--auto-switch] [--card DIR]
#
# It never touches /run/lactd.sock, LACT's settings file or a graphics card. --card DIR (a MADE-UP card's device folder
# under the test's made-up root) makes it write what LACT would write there - the voltage offset and core clock offset
# into pp_od_clk_voltage (and its .committed copy when there is one), the power limit into hwmon*/power1_cap - each time
# a configuration is applied, kept or put back; it refuses any folder that is not under /tmp.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
import json
import os
import socket
import sys
import threading

args = sys.argv[1:]
if len(args) < 2:
    sys.exit("usage: fake-lactd.py SOCKET LOG [--version V] [--timer S] [--refuse-set] [--id ID]")
SOCK, LOG = args[0], args[1]
opt = {"--version": "0.10.1", "--timer": "5", "--id": "1002:7550-1234:5678-0000:0c:00.0", "--card": ""}
flags = set()
i = 2
while i < len(args):
    if args[i] in opt and i + 1 < len(args):
        opt[args[i]] = args[i + 1]
        i += 2
    else:
        flags.add(args[i])
        i += 1
if os.path.realpath(SOCK) == "/run/lactd.sock" or SOCK == "/run/lactd.sock":
    sys.exit("fake-lactd: never the real socket")
CARD = opt["--id"]
TIMER = int(opt["--timer"])
lock = threading.Lock()
# made-up settings of the made-up card, in the shape LACT 0.10.1 gives them
config = {
    "fan_control_enabled": True,
    "fan_control_settings": {"mode": "curve", "static_speed": 0.5, "temperature_key": "edge", "interval_ms": 750,
                             "curve": {"30": 0.2, "50": 0.35, "70": 0.6, "85": 1.0}, "spindown_delay_ms": 2000, "change_threshold": 3},
    "pmfw_options": {"acoustic_target": 1500, "minimum_pwm": 20, "zero_rpm": False},
    "power_cap": 290.0,
    "performance_level": "auto",
    "min_memory_clock": 97,
    "max_memory_clock": 1258,
    "gpu_clock_offsets": {"0": 100},
    "voltage_offset": -40,
}
state = {"config": config, "pending": None, "timer": None}


def card_write(cfg):
    """what LACT would write to the made-up card (only a folder under /tmp, never /sys)"""
    d = opt["--card"]
    if not d:
        return
    d = os.path.realpath(d)
    if not d.startswith("/tmp/"):
        sys.exit("fake-lactd: --card must be a made-up folder under /tmp")
    import glob
    import re
    for f in (d + "/pp_od_clk_voltage", d + "/pp_od_clk_voltage.committed"):
        if not os.path.exists(f):
            continue
        t = open(f).read()
        if "voltage_offset" in cfg:
            t = re.sub(r"(OD_VDDGFX_OFFSET:\n)-?\d+mV", lambda m: m.group(1) + "%dmV" % cfg["voltage_offset"], t)
        off = (cfg.get("gpu_clock_offsets") or {}).get("0")
        if off is not None:
            t = re.sub(r"(OD_SCLK_OFFSET:\n)-?\d+Mhz", lambda m: m.group(1) + "%dMhz" % off, t)
        open(f, "w").write(t)
    if "power_cap" in cfg:
        for f in glob.glob(d + "/hwmon/hwmon*/power1_cap"):
            open(f, "w").write("%d\n" % int(round(cfg["power_cap"] * 1000000)))


def log(obj):
    with open(LOG, "a") as f:
        f.write(json.dumps(obj, sort_keys=True) + "\n")


def revert_by_timer(token):
    with lock:
        if state["pending"] is not None and state["pending"][0] == token:
            state["config"] = state["pending"][1]
            state["pending"] = None
            card_write(state["config"])
            log({"timer": "reverted"})


def answer(req):
    cmd = req.get("command")
    a = req.get("args")
    if cmd == "ping":
        return {"status": "ok", "data": None}
    if cmd == "system_info":
        return {"status": "ok", "data": {"version": opt["--version"], "commit": "made-up", "profile": "release", "distro": "Made-Up Linux",
                                         "kernel_version": "0.0.0-test", "amdgpu_overdrive_enabled": True, "amdgpu_params_configurator": None}}
    if cmd == "list_devices":
        return {"status": "ok", "data": [{"id": CARD, "name": "Made-Up Radeon RX Test", "device_type": "Dedicated"}]}
    if cmd == "list_profiles":
        return {"status": "ok", "data": {"profiles": {"Made-Up Quiet": None, "default": None}, "profile_hooks": {}, "current_profile": "Made-Up Quiet",
                                         "auto_switch": "--auto-switch" in flags, "watcher_state": None}}
    if cmd == "get_gpu_config":
        if not isinstance(a, dict) or a.get("id") != CARD:
            return {"status": "error", "data": "no such gpu"}
        return {"status": "ok", "data": state["config"]}
    if cmd == "set_gpu_config":
        if "--refuse-set" in flags:
            return {"status": "error", "data": "Could not apply settings (made-up refusal)"}
        if not isinstance(a, dict) or a.get("id") != CARD or not isinstance(a.get("config"), dict):
            return {"status": "error", "data": "bad args"}
        if state["pending"] is not None:
            return {"status": "error", "data": "There is an unconfirmed configuration change pending"}
        old = state["config"]
        state["config"] = a["config"]
        card_write(state["config"])
        token = object()
        state["pending"] = (token, old)
        t = threading.Timer(TIMER, revert_by_timer, (token,))
        t.daemon = True
        t.start()
        return {"status": "ok", "data": TIMER}
    if cmd == "confirm_pending_config":
        if state["pending"] is None:
            return {"status": "error", "data": "No pending config changes"}
        if a == "confirm":
            state["pending"] = None
            return {"status": "ok", "data": None}
        if a == "revert":
            state["config"] = state["pending"][1]
            state["pending"] = None
            card_write(state["config"])
            return {"status": "ok", "data": None}
        return {"status": "error", "data": "bad args"}
    return {"status": "error", "data": "unknown command"}


def serve(conn):
    buf = b""
    with conn:
        while b"\n" not in buf:
            d = conn.recv(65536)
            if not d:
                return
            buf += d
        line = buf.split(b"\n", 1)[0]
        try:
            req = json.loads(line)
        except ValueError:
            log({"bad": line.decode(errors="replace")})
            conn.sendall(b'{"status":"error","data":"bad json"}\n')
            return
        log({"request": req})
        with lock:
            ans = answer(req)
        conn.sendall((json.dumps(ans) + "\n").encode())


try:
    os.unlink(SOCK)
except FileNotFoundError:
    pass
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s.bind(SOCK)
os.chmod(SOCK, 0o600)
s.listen(8)
print("fake-lactd: ready", flush=True)
while True:
    c, _ = s.accept()
    serve(c)
