#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# tests/fake-lactd.py - a stand-in for LACT's daemon (lactd) for the "Apply through LACT" tests (SRS 3.0, Quick tune).
# It answers on a SCRATCH socket only. It is STRICT: it reads every request line the way LACT 0.10.1's own serde types do
# (lact-schema/src/request.rs, lact-schema/src/config.rs at tag v0.10.1) and answers the way lact-daemon/src/server.rs and
# handler.rs do (lact-schema/src/response.rs), with made-up values:
#   - one JSON line per request, {"command": NAME, "args": ...} - Request is #[serde(tag = "command", content = "args",
#     rename_all = "snake_case")]: a unit command (ping, system_info, list_devices) takes no "args" (or null); a struct
#     command needs "args" as an object with its fields (get_gpu_config {id}, set_gpu_config {id, config},
#     list_profiles {include_state?}, get_profile {name?}); confirm_pending_config is a NEWTYPE variant of ConfirmCommand,
#     which is #[serde(tag = "command")]: its args are {"command": "confirm"} or {"command": "revert"}, never a bare word;
#   - set_gpu_config's config is LACT's GpuConfig: every field's type as serde takes it (an i32 is a JSON integer, not a
#     float and not true/false; power_cap a number; gpu_clock_offsets a map whose keys read as u32 ...);
#   - a line LACT cannot read gets LACT's own answer, before anything pending is looked at:
#     {"status":"error","data":{"description":"Failed to deserialize","source":{"description":"<serde's words>","source":null}}};
#   - every answer is one compact JSON line, {"status":"ok","data":...} or {"status":"error","data":{"description":...,
#     "source":...}} (serde_error::Error), with LACT's own words for its errors ("There is an unconfirmed configuration
#     change pending", "No pending config changes", "Controller '...' not found", "Could not apply settings").
# It logs every request it read (one JSON line each, {"request": ...}), every line it refused ({"refused": LINE,
# "error": WORDS}) and what its confirm timer did ({"timer": "reverted"}), so a test can check the sequence.
#
#   tests/fake-lactd.py SOCKET LOG [--version V] [--timer S] [--id ID] [--card DIR] [--auto-switch] [--refuse-set]
#                                  [--pending] [--confirm-error] [--cut COMMAND] [--silent-set]
#                                  [--vo MV] [--sclk MHZ] [--mclk MHZ] [--power W]
#   --timer S        LACT's apply_settings_timer (default 5); 0 = LACT puts every change back at once (as LACT 0.10.1)
#   --refuse-set     set_gpu_config: the card refuses the values ("Could not apply settings")
#   --pending        another program's change waits for its confirmation when the stand-in starts
#   --confirm-error  confirm_pending_config is answered with an error and the change stays pending (its timer reverts it)
#   --cut COMMAND    the answer to COMMAND is cut off: half of it, no newline, then the connection is closed
#   --silent-set     set_gpu_config is applied but never answered (the connection is held until the client goes)
#   --vo/--sclk/--mclk/--power   LACT's own starting values (made up)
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
    sys.exit("usage: fake-lactd.py SOCKET LOG [--version V] [--timer S] [--id ID] [--card DIR] [options]")
SOCK, LOG = args[0], args[1]
opt = {"--version": "0.10.1", "--timer": "5", "--id": "1002:7550-1234:5678-0000:0c:00.0", "--card": "", "--cut": "",
       "--vo": "-40", "--sclk": "100", "--mclk": "1258", "--power": "290"}
flags = set()
i = 2
while i < len(args):
    if args[i] in opt and i + 1 < len(args):
        opt[args[i]] = args[i + 1]
        i += 2
    else:
        flags.add(args[i])
        i += 1
if os.path.realpath(SOCK) == "/run/lactd.sock" or SOCK == "/run/lactd.sock" or os.path.realpath(SOCK).startswith("/run/"):
    sys.exit("fake-lactd: never the real socket")
CARD = opt["--id"]
TIMER = int(opt["--timer"])
lock = threading.Lock()
# made-up settings of the made-up card, in the shape LACT 0.10.1 gives them (GpuConfig's field order, no null fields)
config = {
    "fan_control_enabled": True,
    "fan_control_settings": {"mode": "curve", "static_speed": 0.5, "temperature_key": "edge", "interval_ms": 750,
                             "curve": {"30": 0.2, "50": 0.35, "70": 0.6, "85": 1.0}, "spindown_delay_ms": 2000, "change_threshold": 3},
    "pmfw_options": {"acoustic_target": 1500, "minimum_pwm": 20, "zero_rpm": False},
    "power_cap": float(opt["--power"]),
    "performance_level": "auto",
    "min_memory_clock": 97,
    "max_memory_clock": int(opt["--mclk"]),
    "gpu_clock_offsets": {"0": int(opt["--sclk"])},
    "voltage_offset": int(opt["--vo"]),
}
state = {"config": config, "pending": None}
if "--pending" in flags:   # another program's change, waiting for ITS confirmation (no timer here: it stays)
    state["pending"] = (object(), dict(config))


class Refuse(Exception):
    """serde could not read the line: the words serde_json gives (the inner error of "Failed to deserialize")"""


def jt(v):
    """serde's name of a JSON value's type, as in its "invalid type" words"""
    if v is None:
        return "null"
    if isinstance(v, bool):
        return "boolean `%s`" % ("true" if v else "false")
    if isinstance(v, int):
        return "integer `%d`" % v
    if isinstance(v, float):
        return "floating point `%s`" % json.dumps(v)
    if isinstance(v, str):
        return "string %s" % json.dumps(v)
    if isinstance(v, list):
        return "sequence"
    return "map"


def need(cond, v, what):
    if not cond:
        raise Refuse("invalid type: %s, expected %s" % (jt(v), what))


def is_int(v):
    return isinstance(v, int) and not isinstance(v, bool)


def is_num(v):
    return (isinstance(v, (int, float))) and not isinstance(v, bool)


def i32(v, opt_ok=True):
    if v is None and opt_ok:
        return
    need(is_int(v), v, "i32")
    if not -2 ** 31 <= v < 2 ** 31:
        raise Refuse("invalid value: integer `%d`, expected i32" % v)


def u64(v, opt_ok=True):
    if v is None and opt_ok:
        return
    need(is_int(v), v, "u64")
    if v < 0:
        raise Refuse("invalid value: integer `%d`, expected u64" % v)


def borrowed_str(v, field):
    """a &'a str field: serde_json borrows it from the line, which works only when the line holds it without escapes"""
    need(isinstance(v, str), v, "a borrowed string")
    if any(ch in v for ch in '"\\') or any(ord(ch) < 0x20 for ch in v):
        raise Refuse("invalid type: string %s, expected a borrowed string" % json.dumps(v))


def struct(a, fields, required, name):
    """a struct variant's args: an object (serde also takes a sequence; SRS never sends one, so the stand-in refuses it -
    stricter is safe), its required fields there (Option fields and #[serde(default)] ones may be left out)"""
    need(isinstance(a, dict), a, "struct variant Request::%s" % name)
    for f in required:
        if f not in a:
            raise Refuse("missing field `%s`" % f)
    return a


def int_map(m, kname, check):
    if m is None:
        return
    need(isinstance(m, dict), m, "a map")
    for k, v in m.items():
        try:
            if int(k) < 0 or str(int(k)) != k.strip():
                raise ValueError
        except ValueError:
            raise Refuse("Invalid key %s" % json.dumps(k))
        check(v)


def gpu_config(c):
    """LACT 0.10.1's GpuConfig (lact-schema/src/config.rs): each field as serde reads it; unknown fields are ignored"""
    need(isinstance(c, dict), c, "struct GpuConfig")
    if "fan_control_enabled" in c:
        need(isinstance(c["fan_control_enabled"], bool), c["fan_control_enabled"], "a boolean")
    f = c.get("fan_control_settings")
    if f is not None:
        need(isinstance(f, dict), f, "struct FanControlSettings")
        for k in ("temperature_key", "interval_ms", "curve"):
            if k not in f:
                raise Refuse("missing field `%s`" % k)
        need(isinstance(f["temperature_key"], str), f["temperature_key"], "a string")
        u64(f["interval_ms"], False)
        need(isinstance(f["curve"], dict), f["curve"], "a map")
        for k, v in f["curve"].items():
            need(is_num(v), v, "f32")
        if "static_speed" in f:
            need(is_num(f["static_speed"]), f["static_speed"], "f32")
        for k in ("spindown_delay_ms", "change_threshold", "auto_threshold"):
            u64(f.get(k))
    if "pmfw_options" in c:
        need(isinstance(c["pmfw_options"], dict), c["pmfw_options"], "struct PmfwOptions")
    if c.get("power_cap") is not None:
        need(is_num(c["power_cap"]), c["power_cap"], "f64")
    if c.get("performance_level") is not None:
        need(c["performance_level"] in ("auto", "high", "low", "manual"), c["performance_level"], "a performance level")
    for k in ("min_core_clock", "min_memory_clock", "min_voltage", "max_core_clock", "max_memory_clock", "max_voltage",
              "voltage_offset", "voltage_boost"):
        i32(c.get(k))
    int_map(c.get("gpu_clock_offsets"), "u32", lambda v: i32(v, False))
    int_map(c.get("mem_clock_offsets"), "u32", lambda v: i32(v, False))
    return c


UNIT = ("ping", "list_devices", "system_info", "enable_overdrive", "disable_overdrive", "generate_snapshot", "rest_config")
STRUCT = {"get_gpu_config": ["id"], "set_gpu_config": ["id", "config"], "list_profiles": [], "get_profile": [],
          "device_info": ["id"], "device_stats": ["id"]}


def parse(raw):
    """the request as LACT's serde reads it (the command and its args), or Refuse(serde's words)"""
    try:
        req = json.loads(raw)
    except ValueError as e:
        raise Refuse("%s at line 1 column %d" % (str(e).split(":")[0], getattr(e, "colno", 1)))
    need(isinstance(req, dict), req, "adjacently tagged enum Request")
    if "command" not in req:
        raise Refuse("missing field `command`")
    cmd = req["command"]
    need(isinstance(cmd, str), cmd, "variant identifier")
    a = req.get("args")
    if cmd in UNIT:
        if "args" in req and a is not None:
            raise Refuse("invalid type: %s, expected unit" % jt(a))
        return cmd, None
    if cmd == "confirm_pending_config":
        if "args" not in req:
            raise Refuse("missing field `args`")
        need(isinstance(a, dict), a, "internally tagged enum ConfirmCommand")
        if "command" not in a:
            raise Refuse("missing field `command`")
        need(isinstance(a["command"], str), a["command"], "variant identifier")
        if a["command"] not in ("confirm", "revert"):
            raise Refuse("unknown variant `%s`, expected `confirm` or `revert`" % a["command"])
        return cmd, a["command"]
    if cmd in STRUCT:
        if "args" not in req:
            raise Refuse("missing field `args`")
        struct(a, STRUCT[cmd], STRUCT[cmd], cmd)
        if "id" in STRUCT[cmd]:
            borrowed_str(a["id"], "id")
        if cmd == "list_profiles" and "include_state" in a:
            need(isinstance(a["include_state"], bool), a["include_state"], "a boolean")
        if cmd == "get_profile" and a.get("name") is not None:
            need(isinstance(a["name"], str), a["name"], "a string")
        if cmd == "set_gpu_config":
            gpu_config(a["config"])
        return cmd, a
    raise Refuse("unknown variant `%s`" % cmd)


def err(desc, source=None):
    """serde_error::Error as LACT sends it: {"description": ..., "source": {...} or null}"""
    return {"status": "error", "data": {"description": desc, "source": None if source is None else {"description": source, "source": None}}}


ORDER = ["fan_control_enabled", "fan_control_settings", "pmfw_options", "nvidia_thermal_options", "power_mizer_mode", "power_cap",
         "performance_level", "min_core_clock", "min_memory_clock", "min_voltage", "max_core_clock", "max_memory_clock", "max_voltage",
         "gpu_clock_offsets", "mem_clock_offsets", "gpu_vf_curve", "mem_vf_curve", "nvidia_gpu_vf_curve", "voltage_offset", "voltage_boost",
         "power_profile_mode_index", "custom_power_profile_mode_hueristics", "power_states"]


def normal(c):
    """GpuConfig as LACT keeps and sends it again: its own fields in its own order, no null ones, numbers as serde writes them"""
    out = {}
    for k in ORDER:
        if c.get(k) is None or (isinstance(c.get(k), (dict, list)) and not c[k] and k != "fan_control_settings"):
            continue
        v = c[k]
        if k == "power_cap":
            v = float(v)
        if k in ("gpu_clock_offsets", "mem_clock_offsets"):
            v = {str(int(x)): y for x, y in v.items()}
        out[k] = v
    return out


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


def answer(cmd, a):
    if cmd == "ping":
        return {"status": "ok", "data": None}
    if cmd == "system_info":
        return {"status": "ok", "data": {"version": opt["--version"], "commit": "made-up", "profile": "release", "distro": "Made-Up Linux",
                                         "kernel_version": "0.0.0-test", "amdgpu_overdrive_enabled": True, "amdgpu_params_configurator": {"Modprobe": None}}}
    if cmd == "list_devices":
        return {"status": "ok", "data": [{"id": CARD, "name": "Made-Up Radeon RX Test", "device_type": "Dedicated"}]}
    if cmd == "list_profiles":
        return {"status": "ok", "data": {"profiles": {"Made-Up Quiet": None, "default": None}, "profile_hooks": {"Made-Up Quiet": {}, "default": {}},
                                         "current_profile": "Made-Up Quiet", "auto_switch": "--auto-switch" in flags, "watcher_state": None}}
    if cmd == "get_gpu_config":   # (handler.rs: an id LACT has no settings for is not an error: null)
        return {"status": "ok", "data": state["config"] if a["id"] == CARD else None}
    if cmd == "set_gpu_config":   # (handler.rs edit_gpu_config: the pending check first, then the controller, then apply)
        if state["pending"] is not None:
            return err("There is an unconfirmed configuration change pending")
        if a["id"] != CARD:
            return err("Controller '%s' not found" % a["id"])
        if "--refuse-set" in flags:
            return err("Could not apply settings", "made-up refusal")
        old = state["config"]
        state["config"] = normal(a["config"])
        card_write(state["config"])
        token = object()
        state["pending"] = (token, old)
        t = threading.Timer(TIMER, revert_by_timer, (token,))   # (handler.rs: sleep(apply_timer) - 0 reverts at once)
        t.daemon = True
        t.start()
        return {"status": "ok", "data": TIMER}
    if cmd == "confirm_pending_config":
        if state["pending"] is None:
            return err("No pending config changes")
        if "--confirm-error" in flags:
            return err("Could not confirm config")
        if a == "confirm":
            state["pending"] = None
            log({"saved": True})
            return {"status": "ok", "data": None}
        state["config"] = state["pending"][1]
        state["pending"] = None
        card_write(state["config"])
        return {"status": "ok", "data": None}
    return err("made-up stand-in: %s is not answered here" % cmd)


def serve(conn):
    buf = b""
    with conn:
        while True:   # (server.rs handle_stream: one line, one answer, then the next line on the same connection)
            while b"\n" not in buf:
                d = conn.recv(65536)
                if not d:
                    return
                buf += d
            line, buf = buf.split(b"\n", 1)
            raw = line.decode(errors="replace")
            try:
                cmd, a = parse(raw)
            except Refuse as e:
                log({"refused": raw, "error": str(e)})
                conn.sendall((json.dumps(err("Failed to deserialize", str(e)), separators=(",", ":")) + "\n").encode())
                continue
            log({"request": json.loads(raw)})
            with lock:
                ans = answer(cmd, a)
            out = json.dumps(ans, separators=(",", ":")).encode()
            if opt["--cut"] == cmd:
                conn.sendall(out[: len(out) // 2])
                return
            if cmd == "set_gpu_config" and "--silent-set" in flags and ans["status"] == "ok":
                while conn.recv(65536):
                    pass
                return
            conn.sendall(out + b"\n")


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
    threading.Thread(target=serve, args=(c,), daemon=True).start()
