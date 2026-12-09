#!/usr/bin/env python3
"""tests/fake-srs-burnerd.py - a stand-in for srs-burnerd's socket, for tests/gpu-tune-test.sh: the answers the real
service never gives (an old or foreign service, silence, garbage, hostile bytes), and a log of every request.

    fake-srs-burnerd.py SOCKET LOG MODE

Listens on the Unix socket SOCKET (one JSON object per line in, one line out), writes every request line it receives
to LOG, and answers with made-up data. It touches no GPU and no real service. MODE:

    amd       a running service (protocol 1) that knows one AMD card (PCI 0000:03:00.0)
    nvidia    a running service that knows one NVIDIA card (PCI 0000:01:00.0)
    nvhostile (3.0) one NVIDIA card whose "nvidia" block and curve answer (gpu_vf_snapshot) are hostile: ranges that are
              not lists or have the wrong length, huge and negative numbers, a 6000-character name and reason with
              quotes, backslashes and control characters, 300 curve points (some not numbers), "shaped" not a boolean
    nocard    a running service with no card
    otherver  like amd, but from another SRS version (2.98.0)
    denied    answers every connection at once with "not-allowed" and hangs up
    old       a service that speaks protocol 2
    foreign   something on the socket that says it is not srs-burnerd
    silent    accepts the connection and never answers
    garbage   answers with a line that is not JSON
    hostile   one AMD card; the version, mode and refusal words hold a quote, a backslash, a control character and
              bytes that are not UTF-8 (written to the socket as raw bytes): whatever SRS prints must still be valid JSON
    tuning    (3.0 phase 4) a service with changes allowed that RECORDS every request and plays the card: a change
              request (gpu_apply_settings, gpu_reset_defaults) is checked as strictly as srs-burnerd reads it (known
              fields only, the four PCI ids as "0x...." strings, whole numbers, true/false flags), then the made-up
              card's files under FAKE_ROOT are changed as the driver would show them, and the answer has "before" and
              "after". It refuses like the real service: above the factory power limit without "above_factory_power",
              above +500 MHz without "past_suggested_cap", while FAKE_ROOT/run/lactd.sock exists without
              "override_lact" (lact-running). LOG.refuse (one "CODE<TAB>sentence" per line) makes the next change
              requests refused with that code, one line each - for the refusals the window must explain.
              FAKE_PCI (default 0000:03:00.0) and FAKE_ALLOW_LACT=1 (allow_lact_override) shape the card.
              3.0 phase 5: it keeps ONE tuning session (tuning_session_begin / _heartbeat / _end, logged too; a change
              may name it with "session"; a change without the name while one is open is refused, session-active, as
              srs-burnerd does) and "how it was" (the card's values before its first change that was not refused;
              LOG.start, a JSON object, sets it instead); gpu_capabilities gives both (start_values, session).
              RTM review M4 / M5 (tuning): FAKE_SLOW_STATUS_IN_SESSION=1 - while a tuning session is open, every
              "status" is answered only after 1.5 s (longer than SRS waits for it); FAKE_END_FAIL=CODE - an end with the start values back
              ("restore": "start") is answered with an error of that code (the session is over: no second try).
    locked    like tuning, but its changes are locked (no-agreement): every change is refused with that code
    cpu17     (4.0, protocol 1.7) a service with the CPU CO session (cpu-co-read-v1, cpu-co-tune-v1; status "cpu" in its 1.7
              shape: agreement, floor, write ok, session, last_return, earlier_boot; a file LOG.hb holding a code makes every heartbeat
              answer with that error code; LOG.state, LOG.gone, LOG.oldlast and LOG.prev shape the status block, see cpu_status) that plays ONE session on a made-up
              8-core CPU at -10: cpu_co_session_begin, cpu_co_set (Core 0-7, CO -30..0 or the core's start; every core read
              back), cpu_co_heartbeat, cpu_co_session_end (the start values back) - each request logged, refusals in the
              service's words (no-session, outside-limits, no-such-core, cpu-session-active). It writes nothing anywhere. It is the
              OLD service for chain D's client (4.0 Task 7): cpu_boost_set and cpu_limits_set are answered "unknown method" (the 1.7 sentence)

    v18       (4.0, D's SYNC; L1) chain C's service before chain D: cpu17's one-session play plus protocol 1.8 and chain C's four read words
              (cpu-pm-read-v1, umc-read-v1, msr-read-v1, ec-read-v1); cpu_boost_set and cpu_limits_set are answered "unknown method" in the
              1.8 service's own sentence (burnerd_req.c on 4.0-dev before D). C's four reads themselves are not played (logged and refused)

    cpu19     (4.0 chain D, Task 8 fix round 1) cpu17 plus protocol 1.9 (cpu-boost-tune-v1): the begin answer carries a boost block (LOG.bbegin,
              if present, holds a JSON object merged into the begin result: boost, boost_why, boost_code), status "cpu" carries the "boost" block
              and agreement_needed, and cpu_boost_set is answered from LOG.bset (one JSON answer per line, used up in order, the last one repeats; default: a good
              whole-state answer). LOG.st2 makes every SECOND status request an error (D's own status request comes second); LOG.lastbad makes
              last_return not ok; LOG.sbad makes the session's cores unreadable. Every request is logged: the tests read the log. It writes nothing anywhere.
              (D Task 11) cpu19 plays a 1.9 build from BEFORE the limits step: no cpu-limits-tune-v1 in its capabilities, and cpu_limits_set is
              answered "not-yet" as that build did. The protocol minor stays 9 with the limits, so a client tells the two apart by that word only

    cpu19l    (4.0 chain D, Task 12) cpu19 plus cpu-limits-tune-v1: the begin answer carries a limits block (start PPT 88, TDC 75, EDC 150,
              Tctl 89; LOG.bbegin still overrides any key), status "cpu" carries "limits", and cpu_limits_set is answered from LOG.lset (one
              JSON answer per line, used up in order, the last one repeats; default: ok with the asked limits read back as asked)

    v16       (4.0, A Task 9 and chain C) a 3.2 service (protocol 1.6, cpu-co-read-v1): status has no "cpu" block,
              cpu_co_read is answered (no driver), and every request it does not know (the four CPU session methods,
              cpu_pm_read, umc_read, ...) gets the real 3.2 text "unknown method: ..." (burnerd_req.c), code bad-request, as a
              service running from before an update does until its next start. Logs every request; touches nothing

    co        (4.0 chain C, task 14) a running service that answers cpu_co_read with a made-up Raphael reading (core 0 -25, core 1 -20)
              after FAKE_CO_DELAY_S seconds (default 0), so a test can show the window never waits for it; every request is logged and
              anything but status, gpu_capabilities and cpu_co_read is refused

In every mode but tuning, locked, cpu17, v18, v16 (which answers cpu_co_read and refuses every 1.7 / 1.8 method) and co, any request
other than "status" and "gpu_capabilities" is logged and refused: the
test then fails, because SRS may only ever send those two there. Prints "ready" when it listens; ends on SIGTERM.

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
"""
import json
import os
import re
import signal
import socket
import sys
import threading

# the version srs-burnerd of this source tree says it is (SRS_VERSION in srs.h), so the fake follows the release bump
with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "srs.h")) as _h:
    SRS_VERSION = re.search(r'^#define SRS_VERSION "([^"]+)"', _h.read(), re.M).group(1)

CAPS = ["srs-burnerd-v1", "gpu-capabilities-v1", "gpu-telemetry-v1"]
LIMITS = {"voltage_floor_mv": -110, "voltage_floor_source": "default", "suggested_floor_mv": -110,
          "sclk_ceiling_mhz": 1000, "sclk_ceiling_source": "default", "sclk_suggested_cap_mhz": 500}
AMD = {"index": 0, "card": "card0", "pci": "0000:03:00.0", "vendor": "amd", "asleep": False, "overdrive": "offsets",
       "tuning": "read-only", "limits": LIMITS}
NVIDIA = {"index": 0, "card": "card0", "pci": "0000:01:00.0", "vendor": "nvidia", "asleep": False, "overdrive": "none",
          "tuning": "read-only", "limits": None}


LONG = ('"\\\x01\x7f' + "x" * 50) * 100
NVHOSTILE = dict(NVIDIA, tuning="writable", power_limit={"current_w": 1e300, "range_w": [{"x": 1}, None], "default_w": -7},
                 nvidia={"untested": True, "nvml": "ok", "why": LONG, "name": LONG,
                         "core_offset": {"current_mhz": 1e30, "range_mhz": "not a list"},
                         "memory_offset": {"current_mhz": -1e30, "range_mhz": [1]},
                         "clock_lock": {"range_mhz": [3105, 210, 99], "srs_min_mhz": "x", "srs_max_mhz": [], "readable": "no"},
                         "limited_by_mask": -5, "can_change": "everything",
                         "limits": {"core_offset_ceiling_mhz": 99999999999, "core_offset_suggested_cap_mhz": None,
                                    "memory_offset_ceiling_mhz": "big", "allow_lact_override": 3}},
                 start_values={"sclk_offset_mhz": 1e20, "memory_offset_mhz": "x", "core_lock_min_mhz": 5, "core_lock_max_mhz": None})
NV_POINTS = [{"index": i, "voltage_mv": (i * 7.5 if i % 7 else "x"), "clock_mhz": (1e300 if i % 11 == 0 else -5 if i % 13 == 0 else 900 + i)}
             for i in range(300)]
TUNE_CAPS = CAPS + ["amd-tuning-v1", "amd-lact-gate-v1", "amd-sclk-ceiling-v1", "amd-limits-file-v1", "gpu-reset-defaults-v1",
                    "tuning-session-v1", "gpu-reset-events-v1", "start-values-v1"]
STATE = {"session": None, "start": None}
ID_FIELDS = {"pci", "vendor_id", "device_id", "subsystem_vendor_id", "subsystem_device_id"}
WRITE_FIELDS = {
    "gpu_apply_settings": ID_FIELDS | {"voltage_offset_mv", "sclk_offset_mhz", "mclk_max_mhz", "power_limit_w", "override_lact",
                                       "past_suggested_cap", "above_factory_power", "session"},
    "gpu_reset_defaults": ID_FIELDS | {"override_lact", "session"},
}


class Card:
    """the made-up card's two files under FAKE_ROOT (card0), read and changed the way the driver shows them"""

    def __init__(self, root):
        self.od = os.path.join(root, "sys/class/drm/card0/device/pp_od_clk_voltage")
        hw = os.path.join(root, "sys/class/drm/card0/device/hwmon")
        self.hw = os.path.join(hw, sorted(os.listdir(hw))[0]) if os.path.isdir(hw) else ""
        self.root = root

    def _cap(self, name):
        with open(os.path.join(self.hw, name), encoding="utf-8") as f:
            return int(f.read().strip()) // 1000000

    def values(self):
        with open(self.od, encoding="utf-8") as f:
            lines = f.read().split("\n")
        v = {"voltage_offset_mv": None, "sclk_offset_mhz": None, "mclk_max_mhz": None, "power_limit_w": self._cap("power1_cap")}
        for i, ln in enumerate(lines):
            if ln == "OD_VDDGFX_OFFSET:":
                v["voltage_offset_mv"] = int(lines[i + 1].lower().replace("mv", ""))
            elif ln == "OD_SCLK_OFFSET:":
                v["sclk_offset_mhz"] = int(lines[i + 1].lower().replace("mhz", ""))
            elif ln.startswith("1: ") and v["mclk_max_mhz"] is None:
                v["mclk_max_mhz"] = int(ln[3:].lower().replace("mhz", ""))
        return v

    def set(self, key, val):
        if key == "power_limit_w":
            with open(os.path.join(self.hw, "power1_cap"), "w", encoding="utf-8") as f:
                f.write("%d\n" % (val * 1000000))
            return
        with open(self.od, encoding="utf-8") as f:
            lines = f.read().split("\n")
        for i, ln in enumerate(lines):
            if key == "voltage_offset_mv" and ln == "OD_VDDGFX_OFFSET:":
                lines[i + 1] = "%dmV" % val
            elif key == "sclk_offset_mhz" and ln == "OD_SCLK_OFFSET:":
                lines[i + 1] = "%dMhz" % val
            elif key == "mclk_max_mhz" and ln.startswith("1: "):
                lines[i] = "1: %dMHz" % val
                break
        with open(self.od, "w", encoding="utf-8") as f:
            f.write("\n".join(lines))

    def lact(self):
        return os.path.exists(os.path.join(self.root, "run/lactd.sock"))


def change(req, card, log, mode, allow_lact):
    """one change request in tuning / locked mode: the answer the real service would give (made up)"""
    method = req.get("method")
    fields = WRITE_FIELDS.get(method)
    if fields is None:
        return {"ok": False, "error": f"REFUSED by the fake service: {method}", "code": "bad-request"}
    for k in req:
        if k != "method" and k not in fields:
            return {"ok": False, "error": f"unknown field {k}", "code": "bad-request"}
    for k in ID_FIELDS:
        if k not in req or not isinstance(req[k], str) or (k != "pci" and not req[k].startswith("0x")):
            return {"ok": False, "error": f"the field {k} is missing or not a string", "code": "bad-request"}
    for k in ("voltage_offset_mv", "sclk_offset_mhz", "mclk_max_mhz", "power_limit_w"):
        if k in req and (not isinstance(req[k], int) or isinstance(req[k], bool)):
            return {"ok": False, "error": f"the field {k} must be a whole number", "code": "bad-request"}
    for k in ("override_lact", "past_suggested_cap", "above_factory_power"):
        if k in req and not isinstance(req[k], bool):
            return {"ok": False, "error": f"the field {k} must be true or false", "code": "bad-request"}
    if req["pci"] != os.environ.get("FAKE_PCI", "0000:03:00.0"):
        return {"ok": False, "error": "no graphics card at PCI " + req["pci"], "code": "no-card"}
    if "session" in req and (not isinstance(req["session"], str) or len(req["session"]) != 32):
        return {"ok": False, "error": "the field session must be the session's name", "code": "bad-request"}
    if STATE["session"] and req.get("session") != STATE["session"]:
        return {"ok": False, "code": "session-active", "error": "another tuning session is open on the card (the fake service)"}
    if not STATE["session"] and "session" in req:
        return {"ok": False, "code": "no-session", "error": "this request names a tuning session that is not open"}
    if mode == "locked":
        return {"ok": False, "code": "no-agreement", "error": "changes are locked: the GPU tuning agreement has not been accepted for "
                "this service. To accept it: pkexec /usr/lib/srs/srs-burnerd --setup --accept-agreement=1"}
    refuse = log + ".refuse"
    if os.path.exists(refuse):
        with open(refuse, encoding="utf-8") as f:
            todo = [x for x in f.read().split("\n") if x]
        if todo:
            with open(refuse, "w", encoding="utf-8") as f:
                f.write("\n".join(todo[1:]) + ("\n" if todo[1:] else ""))
            code, _, msg = todo[0].partition("\t")
            return {"ok": False, "code": code, "error": msg}
    if card.lact() and not req.get("override_lact"):
        return {"ok": False, "code": "lact-running", "error": "LACT is running and controls this card's voltage, clock and power settings"}
    if card.lact() and not allow_lact:
        return {"ok": False, "code": "lact-running", "error": "\"override_lact\" (test anyway) is switched off for this service"}
    factory = card._cap("power1_cap_default")
    if "power_limit_w" in req:
        if req["power_limit_w"] > card._cap("power1_cap_max") or req["power_limit_w"] < card._cap("power1_cap_min"):
            return {"ok": False, "code": "out-of-range", "error": "power limit %d W is outside the driver's range" % req["power_limit_w"]}
        if req["power_limit_w"] > factory and not req.get("above_factory_power"):
            return {"ok": False, "code": "needs-confirmation", "error": "above the factory power limit without above_factory_power"}
    if req.get("sclk_offset_mhz", 0) > 500 and not req.get("past_suggested_cap"):
        return {"ok": False, "code": "needs-confirmation", "error": "above the suggested cap without past_suggested_cap"}
    if req.get("voltage_offset_mv", 0) < -110:
        return {"ok": False, "code": "below-floor", "error": "below the floor"}
    before = card.values()
    if STATE["start"] is None:   # "how it was": before the first change that was not refused
        STATE["start"] = dict(before)
    if method == "gpu_reset_defaults":
        for k, v in (("voltage_offset_mv", 0), ("sclk_offset_mhz", 0), ("mclk_max_mhz", 1258), ("power_limit_w", factory)):
            card.set(k, v)
    else:
        for k in ("mclk_max_mhz", "sclk_offset_mhz", "voltage_offset_mv", "power_limit_w"):
            if k in req:
                card.set(k, req[k])
    after = card.values()
    # as srs-burnerd: "changed" = something was written. Every named OverDrive value is staged and committed (also one
    # the card's file shows); only a power limit equal to the card's is not written
    wrote = method == "gpu_reset_defaults" or any(k in req for k in ("mclk_max_mhz", "sclk_offset_mhz", "voltage_offset_mv")) or \
        ("power_limit_w" in req and req["power_limit_w"] != before["power_limit_w"])
    return {"ok": True, "result": {"pci": req["pci"], "card": "card0", "method": method, "lact_running": card.lact(),
                                   "override_lact": bool(req.get("override_lact")), "writes": [], "before": before, "after": after,
                                   "changed": wrote, "also_committed": {}, "note": ""}}


# (4.0, mode cpu17) the CPU CO session the fake plays: one at a time, 8 cores starting at -10
CPU_METHODS = ("cpu_co_session_begin", "cpu_co_set", "cpu_co_heartbeat", "cpu_co_session_end")
CPU = {"session": None, "id": None, "cur": None, "last": None}
CPU_START = [-10] * 8


def cpu_cores(vals):
    return [{"core": i, "co": v} for i, v in enumerate(vals)]


HOOK = {"log": None}


def cpu_status():
    """the status "cpu" block; files next to the log shape it (Task 9 fix round 1): LOG.state holds the open session's state word
    (returning), LOG.gone shows no session and no last return (a service that restarted), LOG.oldlast adds another session's last
    return, LOG.prev names an earlier boot's record"""
    log = HOOK["log"]
    s = None
    last = CPU["last"]
    if CPU["session"]:
        st = "open"
        if os.path.exists(log + ".state"):
            with open(log + ".state", encoding="utf-8") as f:
                st = f.read().strip()
        s = {"state": st, "uid": os.getuid(), "id": CPU["id"], "floor": -30, "cap": 0,
             "cores": [{"core": i, "start": CPU_START[i], "cur": v} for i, v in enumerate(CPU["cur"])]}
    if os.path.exists(log + ".oldlast") and last is None:
        last = {"id": "1111111111111111", "ok": True, "why": "the start values are back on every core (read back)", "at_boot_s": 0}
    prev = None
    if os.path.exists(log + ".prev"):
        with open(log + ".prev", encoding="utf-8") as f:
            pid = f.read().strip()
        prev = {"boot": "x", "uid": os.getuid(), "id": pid, "core": 3, "co": -28, "phase": "applied", "start": cpu_cores(CPU_START),
                "cur": cpu_cores(CPU_START), "time": None}
    if os.path.exists(log + ".gone"):
        s, last = None, None
    return {"agreement": 1, "floor": -30, "floor_source": "default", "write": "ok", "write_why": "", "session": s,
            "last_return": last, "earlier_boot": prev}


def cpu_answer(req, method):
    if method == "cpu_co_session_begin":
        if CPU["session"]:
            return {"ok": False, "code": "cpu-session-active", "error": "a CPU CO session is open (the fake service): only one at a time"}
        CPU["session"], CPU["id"], CPU["cur"] = "%032x" % (0xc0 + os.getpid()), "%016x" % (0xc0 + os.getpid()), list(CPU_START)
        return {"ok": True, "result": {"session": CPU["session"], "id": CPU["id"], "floor": -30, "cap": 0, "start": cpu_cores(CPU_START),
                                       "smu_tools": None, "kept_on_disk": True}}
    if not CPU["session"] or req.get("session") != CPU["session"]:
        return {"ok": False, "code": "no-session", "error": "no CPU CO session of that name is open (the fake service)"}
    if method == "cpu_co_heartbeat":
        return {"ok": True, "result": {"state": "open"}}
    if method == "cpu_co_session_end":
        CPU["session"], CPU["cur"] = None, None
        CPU["last"] = {"id": CPU["id"], "ok": True, "why": "the start values are back on every core (read back)", "at_boot_s": 0}
        return {"ok": True, "result": {"returned": True, "cores": cpu_cores(CPU_START)}}
    core, co = req.get("core"), req.get("co")
    if not isinstance(core, int) or isinstance(core, bool) or not 0 <= core <= 7:
        return {"ok": False, "code": "no-such-core", "error": "this CPU has no Core %s in this session (Core 0 to 7)" % core}
    if not isinstance(co, int) or isinstance(co, bool) or (co != CPU_START[core] and not -30 <= co <= 0):
        return {"ok": False, "code": "outside-limits", "error": "CO %s for Core %d is outside this session's limits (-30 to 0)" % (co, core)}
    CPU["cur"][core] = co
    return {"ok": True, "result": {"core": core, "co": co, "readback": cpu_cores(CPU["cur"])}}

STATE_N = {"status": 0}
BOOST_CORES = [{"core": i, "max_mhz": 5053, "min_mhz": 2983, "top_mhz": 5053} for i in range(8)]


def boost_state(boost=1, epp="balance_performance"):
    return {"boost": boost, "epp": epp, "epp_locked": False, "epp_why": "", "cores": BOOST_CORES}


def boost_status():
    tier = {"boost": 1, "epp": "balance_performance", "cores": [{"core": i, "max_mhz": 5053} for i in range(8)]}
    live = bool(CPU["session"])
    return {"write": "ok", "why": "", "start": tier if live else None, "cur": tier if live else None, "epp_locked": False, "epp_why": ""}


LIM_START = {"ppt": 88, "tdc": 75, "edc": 150, "tctl": 89}
LIM_CUR = dict(LIM_START)


def lim_block():
    return dict(LIM_START, tjmax=None, tjmax_source="none", max={"ppt": 1000, "tdc": 500, "edc": 500, "tctl": 89},
                floor={"ppt": 40, "tdc": 30, "edc": 40, "tctl": 60}, read_only=[])


def lim_answer(req, log):
    """(mode cpu19l) cpu_limits_set: LOG.lset scripts the answers (as LOG.bset does for boost)"""
    if not CPU["session"] or req.get("session") != CPU["session"]:
        return {"ok": False, "code": "no-session", "error": "no CPU CO session of that name is open (the fake service)"}
    if os.path.exists(log + ".lset"):
        with open(log + ".lset", encoding="utf-8") as f:
            lines = [l for l in f.read().split("\n") if l.strip()]
        if len(lines) > 1:
            with open(log + ".lset", "w", encoding="utf-8") as f:
                f.write("\n".join(lines[1:]) + "\n")
        return json.loads(lines[0])
    for k, rk in (("ppt", "ppt_w"), ("tdc", "tdc_a"), ("edc", "edc_a"), ("tctl", "tctl_c")):
        if isinstance(req.get(rk), int):
            LIM_CUR[k] = req[rk]
    return {"ok": True, "result": {"limits": dict(LIM_CUR)}}


def cpu19_answer(req, method, log, mode="cpu19"):
    """(mode cpu19) the begin answer's boost block and the scripted cpu_boost_set answers"""
    if method == "cpu_co_session_begin":
        ans = cpu_answer(req, method)
        if ans.get("ok"):
            blk = {"boost": boost_state(), "boost_why": "", "boost_code": None}
            if mode == "cpu19l":   # (Task 12) the limits block
                LIM_CUR.update(LIM_START)
                blk.update({"limits": lim_block(), "limits_why": "", "limits_code": None})
            if os.path.exists(log + ".bbegin"):
                with open(log + ".bbegin", encoding="utf-8") as f:
                    blk = json.loads(f.read().split("\n")[0])
            ans["result"].update(blk)
        return ans
    if method == "cpu_boost_set":
        if not CPU["session"] or req.get("session") != CPU["session"]:
            return {"ok": False, "code": "no-session", "error": "no CPU CO session of that name is open (the fake service)"}
        if os.path.exists(log + ".bset"):   # one answer per line; the first line is used up while more follow (the last one is answered again)
            with open(log + ".bset", encoding="utf-8") as f:
                lines = [l for l in f.read().split("\n") if l.strip()]
            if len(lines) > 1:
                with open(log + ".bset", "w", encoding="utf-8") as f:
                    f.write("\n".join(lines[1:]) + "\n")
            return json.loads(lines[0])
        return {"ok": True, "result": {"boost": boost_state(boost=0 if req.get("boost") is False else 1, epp=req.get("epp") or "balance_performance")}}
    return cpu_answer(req, method)


def main():
    path, log, mode = sys.argv[1], sys.argv[2], sys.argv[3]
    HOOK["log"] = log
    cards = {"nvidia": [NVIDIA], "nocard": [], "nvhostile": [NVHOSTILE]}.get(mode, [AMD])
    tuning = mode in ("tuning", "locked")
    allow_lact = os.environ.get("FAKE_ALLOW_LACT") == "1"
    card = Card(os.environ["FAKE_ROOT"]) if tuning else None
    if tuning:
        cards = [dict(AMD, pci=os.environ.get("FAKE_PCI", "0000:03:00.0"), tuning="writable",
                      limits=dict(LIMITS, allow_lact_override=allow_lact))]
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
            if tuning and os.environ.get("FAKE_SLOW_STATUS_IN_SESSION") == "1":
                with lock:
                    slow = STATE["session"] is not None
                if slow:
                    threading.Event().wait(1.5)
            res = {
                "service": "something-else" if mode == "foreign" else "srs-burnerd",
                "version": SRS_VERSION + "@CUT@" if mode == "hostile" else "2.98.0" if mode == "otherver" else SRS_VERSION, "build": SRS_VERSION,
                "protocol_major": 2 if mode == "old" else 1, "protocol_minor": 2 if tuning else 6 if mode == "v16" else 0,
                "capabilities": TUNE_CAPS if tuning else CAPS + ["nvidia-tuning-v1"] if mode == "nvhostile" else
                CAPS + ["cpu-co-read-v1"] if mode == "v16" else CAPS,
                "mode": "@HOSTILE@" if mode == "hostile" else "tuning" if mode == "tuning" else "read-only",
                "writes_locked": {"code": "no-agreement", "why": "changes are locked: the GPU tuning agreement has not been accepted for "
                                  "this service"} if mode == "locked" else None,
                "session": None, "profile": None}
            if mode == "v16":   # (4.0 Task 9) a 3.2 service: protocol 1.6, the CO read only
                res["protocol_minor"] = 6
                res["capabilities"] = CAPS + ["cpu-co-read-v1"]
            if mode == "cpu17":   # (4.0) protocol 1.7: the CPU CO session
                res["protocol_minor"] = 7
                res["capabilities"] = CAPS + ["cpu-co-read-v1", "cpu-co-tune-v1"]
                with lock:
                    res["cpu"] = cpu_status()
            if mode == "v18":   # (4.0, D's SYNC) protocol 1.8: chain C's service, before chain D
                res["protocol_minor"] = 8
                res["capabilities"] = CAPS + ["cpu-co-read-v1", "cpu-co-tune-v1", "cpu-pm-read-v1", "umc-read-v1", "msr-read-v1", "ec-read-v1"]
                with lock:
                    res["cpu"] = cpu_status()
            if mode in ("cpu19", "cpu19l"):   # (4.0 chain D) protocol 1.9
                res["protocol_minor"] = 9
                res["capabilities"] = CAPS + ["cpu-co-read-v1", "cpu-co-tune-v1", "cpu-boost-tune-v1"]
                if mode == "cpu19l":   # (Task 12) the limits step: the word, and status "limits"
                    res["capabilities"] = res["capabilities"] + ["cpu-limits-tune-v1"]
                with lock:
                    STATE_N["status"] += 1
                    if os.path.exists(log + ".st2") and STATE_N["status"] % 2 == 0:
                        return {"ok": False, "code": "busy", "error": "the fake service is busy (every second status request)"}
                    res["cpu"] = cpu_status()
                    res["cpu"]["boost"] = boost_status()
                    res["cpu"]["agreement_needed"] = 2
                    if mode == "cpu19l":
                        live = bool(CPU["session"])
                        res["cpu"]["limits"] = {"write": "ok", "why": "", "max": {"ppt": 1000, "tdc": 500, "edc": 500, "tctl": None},
                                                "floor": {"ppt": 40, "tdc": 30, "edc": 40, "tctl": 60}, "tjmax": None, "tjmax_source": "none",
                                                "start": dict(LIM_START) if live else None, "cur": dict(LIM_CUR) if live else None}
                    if os.path.exists(log + ".lastbad"):
                        res["cpu"]["last_return"] = {"id": "2222222222222222", "ok": False, "why": "the fake return did not read back; restart the PC", "at_boot_s": 0}
                    if os.path.exists(log + ".sbad") and res["cpu"]["session"]:
                        res["cpu"]["session"]["cores"] = [{"core": "x"}]
            if os.path.exists(log + ".cc"):   # (owner F4 / F6) the service's CoolerControl answer, as srs-burnerd's status gives it:
                with open(log + ".cc", encoding="utf-8") as f:   # STATE DEVICES (one line each) - the test sets it while this runs
                    cc = f.read().split("\n")
                res["coolercontrol"] = {"state": cc[0], "devices": cc[1] if len(cc) > 1 else "", "text": ""}
            return {"ok": True, "result": res}
        if method == "gpu_capabilities":
            if tuning:   # 3.0 phase 5: "how it was" and the session, per card
                start = STATE["start"]
                if os.path.exists(log + ".start"):
                    with open(log + ".start", encoding="utf-8") as f:
                        start = json.load(f)
                for c in cards:
                    c["start_values"] = start
                    c["session"] = "yours" if STATE["session"] else "none"
                    c["reset_wait_s"] = 0
            return {"ok": True, "result": {"gpu_count": len(cards), "lact_running": False, "gpus": cards}}
        if mode == "v16" and method == "cpu_co_read":   # 3.2: the CO read (no driver in the fake), in cs_json's shape
            return {"ok": True, "result": {"state": "no-driver", "codename": None, "family": None, "layout_verified": False, "tries": 0,
                                           "busy": None, "why": "the fake 3.2 service has no ryzen_smu driver", "cores": []}}
        if mode == "v16" and method in CPU_METHODS:   # the 3.2 service's own sentence (burnerd_req.c, before the CPU session existed)
            return {"ok": False, "code": "bad-request", "error": "unknown method: %s (this srs-burnerd knows status, gpu_capabilities, "
                    "gpu_telemetry, gpu_reset_events, gpu_apply_voltage_offset, gpu_apply_clock_offsets, gpu_apply_memory_clock, "
                    "gpu_apply_power_limit, gpu_apply_settings, gpu_reset_defaults, tuning_session_begin, tuning_session_heartbeat, "
                    "tuning_session_end, set_boot_profile, clear_boot_profile, apply_boot_profile, gpu_apply_fan_curve, gpu_apply_zero_rpm, "
                    "gpu_reset_fan, gpu_vf_snapshot, gpu_apply_locked_core_clock, gpu_reset_locked_core_clock and cpu_co_read)" % method}
        if mode in ("cpu17", "v18") and method == "cpu_co_heartbeat" and os.path.exists(log + ".hb"):   # (Task 9) the next heartbeats are answered with this code
            with open(log + ".hb", encoding="utf-8") as f:
                code = f.read().strip()
            return {"ok": False, "code": code, "error": "the fake service answers every heartbeat with " + code}
        if mode == "cpu17" and method in ("cpu_limits_set", "cpu_boost_set"):   # (4.0 chain D) a 1.7 service has neither: its own "unknown method" sentence
            return {"ok": False, "code": "bad-request", "error": "unknown method: %s (this srs-burnerd knows status, gpu_capabilities, "
                    "gpu_telemetry, gpu_reset_events, gpu_apply_voltage_offset, gpu_apply_clock_offsets, gpu_apply_memory_clock, "
                    "gpu_apply_power_limit, gpu_apply_settings, gpu_reset_defaults, tuning_session_begin, tuning_session_heartbeat, "
                    "tuning_session_end, set_boot_profile, clear_boot_profile, apply_boot_profile, gpu_apply_fan_curve, gpu_apply_zero_rpm, "
                    "gpu_reset_fan, gpu_vf_snapshot, gpu_apply_locked_core_clock, gpu_reset_locked_core_clock, cpu_co_read, "
                    "cpu_co_session_begin, cpu_co_set, cpu_co_heartbeat and cpu_co_session_end)" % method}
        if mode == "v18" and method in ("cpu_limits_set", "cpu_boost_set"):   # (4.0, D's SYNC) the 1.8 service's own "unknown method" sentence
            return {"ok": False, "code": "bad-request", "error": "unknown method: %s (this srs-burnerd knows status, gpu_capabilities, "
                    "gpu_telemetry, gpu_reset_events, gpu_apply_voltage_offset, gpu_apply_clock_offsets, gpu_apply_memory_clock, "
                    "gpu_apply_power_limit, gpu_apply_settings, gpu_reset_defaults, tuning_session_begin, tuning_session_heartbeat, "
                    "tuning_session_end, set_boot_profile, clear_boot_profile, apply_boot_profile, gpu_apply_fan_curve, gpu_apply_zero_rpm, "
                    "gpu_reset_fan, gpu_vf_snapshot, gpu_apply_locked_core_clock, gpu_reset_locked_core_clock, cpu_co_read, cpu_pm_read, "
                    "msr_read, umc_read, ec_read, cpu_co_session_begin, cpu_co_set, cpu_co_heartbeat and cpu_co_session_end)" % method}
        if mode in ("cpu17", "v18") and method in CPU_METHODS:
            with lock:
                return cpu_answer(req, method)
        if mode == "cpu19" and method == "cpu_limits_set":   # (D Task 11) a 1.9 build before the limits step (no cpu-limits-tune-v1)
            return {"ok": False, "code": "not-yet", "error": "cpu_limits_set comes with the limits step of this build; nothing was written"}
        if mode == "cpu19l" and method == "cpu_limits_set":   # (D Task 12) the limits step, scripted
            with lock:
                return lim_answer(req, log)
        if mode in ("cpu19", "cpu19l") and (method in CPU_METHODS or method == "cpu_boost_set"):   # (4.0 chain D)
            with lock:
                return cpu19_answer(req, method, log, mode)
        if mode == "nvhostile" and method == "gpu_vf_snapshot":
            return {"ok": True, "result": {"pci": req.get("pci"), "shaped": "yes", "points": NV_POINTS, "note": LONG}}
        if tuning and method == "tuning_session_begin":
            with lock:
                if STATE["session"]:
                    return {"ok": False, "code": "session-active", "error": "another tuning session is open (the fake service)"}
                if mode == "locked":
                    return {"ok": False, "code": "no-agreement", "error": "changes are locked: the GPU tuning agreement has not been accepted"}
                STATE["session"] = "%032x" % (0x5e55 + len(open(log, encoding="utf-8").read()))
                return {"ok": True, "result": {"session": STATE["session"], "pci": req.get("pci"), "start": card.values(),
                                               "heartbeat_every_s": 5, "heartbeat_timeout_s": 20, "quiet_wait_s": 15}}
        if tuning and method in ("tuning_session_heartbeat", "tuning_session_end"):
            with lock:
                if not STATE["session"] or req.get("session") != STATE["session"]:
                    return {"ok": False, "code": "no-session", "error": "no tuning session of that name is open"}
                if method == "tuning_session_end":
                    STATE["session"] = None
                    if os.environ.get("FAKE_END_FAIL") and req.get("restore") == "start":
                        return {"ok": False, "code": os.environ["FAKE_END_FAIL"],
                                "error": "the fake service could not put the start values back: the voltage offset write failed"}
                    return {"ok": True, "result": {"restore": req.get("restore"), "pending": False}}
                return {"ok": True, "result": {"state": "open"}}
        if tuning:
            with lock:
                return change(req, card, log, mode, allow_lact)
        if mode == "co" and method == "cpu_co_read":
            threading.Event().wait(float(os.environ.get("FAKE_CO_DELAY_S", "0")))
            return {"ok": True, "result": {"state": "ok", "codename": 20, "family": "Raphael", "layout_verified": True, "tries": 1, "busy": "",
                                           "why": "", "cores": [{"core": 0, "co": -25}, {"core": 1, "co": -20}],
                                           "raw": [{"core": 0, "word": "0xFFFFFFE7"}, {"core": 1, "word": "0xFFFFFFEC"}]}}
        if mode == "v16" and method != "cpu_co_read":   # srs-burnerd 1.6's own words for a method it does not know
            return {"ok": False, "code": "bad-request", "error": "unknown method: %s (this srs-burnerd knows status, gpu_capabilities, "
                    "gpu_telemetry, gpu_reset_events, gpu_apply_voltage_offset, gpu_apply_clock_offsets, gpu_apply_memory_clock, "
                    "gpu_apply_power_limit, gpu_apply_settings, gpu_reset_defaults, tuning_session_begin, tuning_session_heartbeat, "
                    "tuning_session_end, set_boot_profile, clear_boot_profile, apply_boot_profile, gpu_apply_fan_curve, "
                    "gpu_apply_zero_rpm, gpu_reset_fan, gpu_vf_snapshot, gpu_apply_locked_core_clock, gpu_reset_locked_core_clock "
                    "and cpu_co_read)" % str(method)[:40]}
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
