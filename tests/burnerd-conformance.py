#!/usr/bin/env python3
"""tests/burnerd-conformance.py - srs-burnerd against Tux Burner's service (tux-burnerd, phase 6 branch): the same
requests on the same made-up card, the same refusals, the same writes in the same order (design 2.4, phase 3).

    burnerd-conformance.py --srs SRS-BURNERD-TEST-BUILD --shim FAKE-SYSFS.SO --golden FILE
                           [--tux TUX-BURNERD [--record]]

Each case is one request in Tux Burner's form and the same request in SRS's form (a card named by PCI address and
ids instead of an index; the confirmations SRS's service requires where a client must have asked). Both services run
on a fresh copy of one made-up card with tests/fake_sysfs.c preloaded, which behaves like the amdgpu driver and logs
every write. For each case three things are compared: the result (written, or which refusal), the writes in order,
and the card's values afterwards. A difference fails the run unless the case declares it, with the reason; the
declared differences are printed as a table at the end.

Without --tux the services' answers are compared with Tux Burner's recorded answers (FILE, made with --record from a
live tux-burnerd). With --tux the live tux-burnerd is run too: it is compared with the recorded answers (so a change in
Tux Burner shows) and srs-burnerd with it.

SAFETY: both services run as the normal user, on a made-up /sys in a scratch folder, with every write logged and any
write to a real /sys, /proc/sys or /dev path refused and counted as a failure. tux-burnerd runs only with its own test
switches pointing into the scratch folder (its sysfs root, its limit files, its state files, LACT forced on or off);
the script refuses to start it otherwise. Nothing real is written, no GPU is loaded.

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
"""
import argparse
import json
import os
import re
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time

OD_RDNA4 = ("OD_SCLK_OFFSET:\n300Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1375MHz\nOD_RANGE:\nSCLK_OFFSET:    -500Mhz       1000Mhz\n"
            "MCLK:      97Mhz       1500Mhz\nVDDGFX_OFFSET:    -200mv          0mv\nOD_VDDGFX_OFFSET:\n-50mV\n")
OD_FACTORY = "OD_SCLK_OFFSET:\n0Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1258MHz\nOD_VDDGFX_OFFSET:\n0mV\n"
OD_RDNA3 = ("OD_SCLK:\n0: 500Mhz\n1: 2900Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1249MHz\nOD_VDDGFX_OFFSET:\n0mV\nOD_RANGE:\n"
            "SCLK:     500Mhz       5000Mhz\nMCLK:     97Mhz       1500Mhz\nVDDGFX_OFFSET:    -450mv          0mv\n")
ID0 = {"pci": "0000:03:00.0", "vendor_id": "0x1002", "device_id": "0x7550", "subsystem_vendor_id": "0x1eae", "subsystem_device_id": "0x8811"}
ID2 = {"pci": "0000:0b:00.0", "vendor_id": "0x1002", "device_id": "0x744c", "subsystem_vendor_id": "0x1eae", "subsystem_device_id": "0x8811"}


def case(name, tb, srs, lact=False, fault="", fixture=None, ceiling=None, div=None, allow=False):
    # allow: SRS's limits file allows "override_lact" (allow_lact_override = 1); Tux Burner has no such setting
    return {"name": name, "tb": tb, "srs": srs, "lact": lact, "fault": fault, "fixture": fixture or {}, "ceiling": ceiling, "div": div or {}, "allow": allow}


def V(x, **kw):   # an SRS request for card0
    d = {"method": x}
    d.update(ID0)
    d.update(kw)
    return d


R_RESET = ("SRS uses the driver's own reset (r, which on SMU 14 commits at once and also resets the OverDrive fan settings and the power "
           "percentage; then c and the factory power limit; design table 5, row 9); Tux Burner writes the stock values one by one")
R_STAGEBACK = ("after a commit the driver refused SRS puts the values the file showed before back WITH a commit and reads them back (amdgpu "
               "can send the table to the card before it reports the error, so the failed commit may have reached the card: RTM review M29); "
               "Tux Burner leaves it staged")
R_ALLOW = "\"override_lact\" counts in SRS only when root allowed it (allow_lact_override = 1 in limits.conf; owner's rule, pending OK)"
R_CAP = "the suggested clock cap (+500 MHz): SRS's service requires \"past_suggested_cap\": true (design 2.9); Tux Burner leaves the question to its window"
R_FACT = "above the factory power limit SRS's service requires \"above_factory_power\": true (owner's rule, stricter than the design); Tux Burner leaves it to its window"
R_CLOSED = "a missing power1_cap_max: SRS refuses before writing (fail closed); Tux Burner skipped its range check and wrote (here the made-up driver refused it)"
R_RECOMMIT = ("4.2.1 (drm/amd 5935): SRS writes the power limit BEFORE the commit, and a power limit alone on a card with a voltage or "
              "clock offset or a memory clock line stages the card's values again and commits once more (the re-commit): on Linux before "
              "7.3.9 a power limit written after the commit silently put the other values back to factory; Tux Burner writes the power "
              "limit alone, after the commit")
R_RESTAGE = ("4.2.1 (drm/amd 5935, Fable review finding 1): every commit of SRS's also stages the card's other OverDrive lines again at "
             "the values the file shows, so that the upload carries them (on Linux before 7.3.9 an upload put every line not staged "
             "since the last one back to factory); Tux Burner stages only the value asked for. The final values are the same")
R_REPAIR = ("4.2.1 (drm/amd 5935): when the commit puts the power limit back, SRS first stages the values again, writes the earlier limit "
            "and commits once more (the order that keeps the card's values on older kernels); this fault resets the limit at every commit, "
            "so it then writes the limit alone, as Tux Burner does")
R_NULL = "override_lact null: SRS refuses it as a request error (true or false only); Tux Burner reads null as absent"

CASES = [
    case("voltage -100 mV", {"method": "gpu_apply_voltage_offset", "gpu_index": 0, "voltage_offset_mv": -100}, V("gpu_apply_voltage_offset", voltage_offset_mv=-100), div={"writes": R_RESTAGE}),
    case("voltage -110 mV (the floor itself)", {"method": "gpu_apply_voltage_offset", "gpu_index": 0, "voltage_offset_mv": -110}, V("gpu_apply_voltage_offset", voltage_offset_mv=-110), div={"writes": R_RESTAGE}),
    case("voltage -111 mV (below the floor)", {"method": "gpu_apply_voltage_offset", "gpu_index": 0, "voltage_offset_mv": -111}, V("gpu_apply_voltage_offset", voltage_offset_mv=-111)),
    case("voltage -250 mV (outside OD_RANGE)", {"method": "gpu_apply_voltage_offset", "gpu_index": 0, "voltage_offset_mv": -250}, V("gpu_apply_voltage_offset", voltage_offset_mv=-250)),
    case("voltage 0 mV", {"method": "gpu_apply_voltage_offset", "gpu_index": 0, "voltage_offset_mv": 0}, V("gpu_apply_voltage_offset", voltage_offset_mv=0), div={"writes": R_RESTAGE}),
    case("voltage +10 mV on a card that allows +50", {"method": "gpu_apply_voltage_offset", "gpu_index": 0, "voltage_offset_mv": 10}, V("gpu_apply_voltage_offset", voltage_offset_mv=10), fixture={"vo_range": "-200mv          50mv"}),
    case("voltage -50 mV (the value the file shows)", {"method": "gpu_apply_voltage_offset", "gpu_index": 0, "voltage_offset_mv": -50}, V("gpu_apply_voltage_offset", voltage_offset_mv=-50), div={"writes": R_RESTAGE}),
    case("core clock +200 MHz", {"method": "gpu_apply_clock_offsets", "gpu_index": 0, "gpc_clk_vf_offset_mhz": 200}, V("gpu_apply_clock_offsets", sclk_offset_mhz=200), div={"writes": R_RESTAGE}),
    case("core clock -501 MHz (outside OD_RANGE)", {"method": "gpu_apply_clock_offsets", "gpu_index": 0, "gpc_clk_vf_offset_mhz": -501}, V("gpu_apply_clock_offsets", sclk_offset_mhz=-501)),
    case("core clock +1001 MHz (outside OD_RANGE)", {"method": "gpu_apply_clock_offsets", "gpu_index": 0, "gpc_clk_vf_offset_mhz": 1001}, V("gpu_apply_clock_offsets", sclk_offset_mhz=1001, past_suggested_cap=True)),
    case("core clock +600 MHz, confirmed", {"method": "gpu_apply_clock_offsets", "gpu_index": 0, "gpc_clk_vf_offset_mhz": 600}, V("gpu_apply_clock_offsets", sclk_offset_mhz=600, past_suggested_cap=True), div={"request": R_CAP, "writes": R_RESTAGE}),
    case("core clock +600 MHz, not confirmed", {"method": "gpu_apply_clock_offsets", "gpu_index": 0, "gpc_clk_vf_offset_mhz": 600}, V("gpu_apply_clock_offsets", sclk_offset_mhz=600), div={"class": R_CAP, "writes": R_CAP, "final": R_CAP}),
    case("core clock +350 MHz, ceiling +300", {"method": "gpu_apply_clock_offsets", "gpu_index": 0, "gpc_clk_vf_offset_mhz": 350}, V("gpu_apply_clock_offsets", sclk_offset_mhz=350), ceiling=300),
    case("core clock -200 MHz, ceiling +300", {"method": "gpu_apply_clock_offsets", "gpu_index": 0, "gpc_clk_vf_offset_mhz": -200}, V("gpu_apply_clock_offsets", sclk_offset_mhz=-200), ceiling=300, div={"writes": R_RESTAGE}),
    case("core clock on RDNA 3 (no offset)", {"method": "gpu_apply_clock_offsets", "gpu_index": 1, "gpc_clk_vf_offset_mhz": 100}, dict({"method": "gpu_apply_clock_offsets", "sclk_offset_mhz": 100}, **ID2)),
    case("memory clock 1400 MHz", {"method": "gpu_apply_clock_offsets", "gpu_index": 0, "mem_clk_vf_offset_mhz": 142}, V("gpu_apply_memory_clock", mclk_max_mhz=1400), div={"writes": R_RESTAGE}),
    case("memory clock 1501 MHz (outside OD_RANGE)", {"method": "gpu_apply_clock_offsets", "gpu_index": 0, "mem_clk_vf_offset_mhz": 243}, V("gpu_apply_memory_clock", mclk_max_mhz=1501)),
    case("power 300 W", {"method": "gpu_apply_power_limit", "gpu_index": 0, "power_limit_w": 300}, V("gpu_apply_power_limit", power_limit_w=300), div={"writes": R_RECOMMIT}),
    case("power 211 W (below the card's minimum)", {"method": "gpu_apply_power_limit", "gpu_index": 0, "power_limit_w": 211}, V("gpu_apply_power_limit", power_limit_w=211)),
    case("power 375 W (above the card's maximum)", {"method": "gpu_apply_power_limit", "gpu_index": 0, "power_limit_w": 375}, V("gpu_apply_power_limit", power_limit_w=375, above_factory_power=True)),
    case("power 330 W (above factory), confirmed", {"method": "gpu_apply_power_limit", "gpu_index": 0, "power_limit_w": 330}, V("gpu_apply_power_limit", power_limit_w=330, above_factory_power=True), div={"request": R_FACT, "writes": R_RECOMMIT}),
    case("power 330 W (above factory), not confirmed", {"method": "gpu_apply_power_limit", "gpu_index": 0, "power_limit_w": 330}, V("gpu_apply_power_limit", power_limit_w=330), div={"class": R_FACT, "writes": R_FACT, "final": R_FACT}),
    case("power 300 W, no power1_cap_max", {"method": "gpu_apply_power_limit", "gpu_index": 0, "power_limit_w": 300}, V("gpu_apply_power_limit", power_limit_w=300), fixture={"no_cap_max": True}, div={"class": R_CLOSED, "writes": R_CLOSED}),
    case("LACT running: voltage", {"method": "gpu_apply_voltage_offset", "gpu_index": 0, "voltage_offset_mv": -100}, V("gpu_apply_voltage_offset", voltage_offset_mv=-100), lact=True),
    case("LACT running: voltage, override false", {"method": "gpu_apply_voltage_offset", "gpu_index": 0, "voltage_offset_mv": -100, "override_lact": False}, V("gpu_apply_voltage_offset", voltage_offset_mv=-100, override_lact=False), lact=True),
    case("LACT running: voltage, override true", {"method": "gpu_apply_voltage_offset", "gpu_index": 0, "voltage_offset_mv": -100, "override_lact": True}, V("gpu_apply_voltage_offset", voltage_offset_mv=-100, override_lact=True), lact=True, allow=True, div={"request": R_ALLOW, "writes": R_RESTAGE}),
    case("LACT running: override true, not allowed", {"method": "gpu_apply_voltage_offset", "gpu_index": 0, "voltage_offset_mv": -100, "override_lact": True}, V("gpu_apply_voltage_offset", voltage_offset_mv=-100, override_lact=True), lact=True, div={"class": R_ALLOW, "writes": R_ALLOW, "final": R_ALLOW}),
    case("LACT running: core clock", {"method": "gpu_apply_clock_offsets", "gpu_index": 0, "gpc_clk_vf_offset_mhz": 200}, V("gpu_apply_clock_offsets", sclk_offset_mhz=200), lact=True),
    case("LACT running: memory clock", {"method": "gpu_apply_clock_offsets", "gpu_index": 0, "mem_clk_vf_offset_mhz": 142}, V("gpu_apply_memory_clock", mclk_max_mhz=1400), lact=True),
    case("LACT running: power", {"method": "gpu_apply_power_limit", "gpu_index": 0, "power_limit_w": 300}, V("gpu_apply_power_limit", power_limit_w=300), lact=True),
    case("LACT running: power, override true", {"method": "gpu_apply_power_limit", "gpu_index": 0, "power_limit_w": 300, "override_lact": True}, V("gpu_apply_power_limit", power_limit_w=300, override_lact=True), lact=True, allow=True, div={"request": R_ALLOW, "writes": R_RECOMMIT}),
    case("LACT running: factory reset", {"method": "gpu_reset_defaults", "gpu_index": 0}, V("gpu_reset_defaults"), lact=True),
    case("LACT running: below the floor, override true", {"method": "gpu_apply_voltage_offset", "gpu_index": 0, "voltage_offset_mv": -150, "override_lact": True}, V("gpu_apply_voltage_offset", voltage_offset_mv=-150, override_lact=True), lact=True, allow=True, div={"request": R_ALLOW}),
    case("override_lact null", {"method": "gpu_apply_voltage_offset", "gpu_index": 0, "voltage_offset_mv": -100, "override_lact": None}, V("gpu_apply_voltage_offset", voltage_offset_mv=-100, override_lact=None), div={"class": R_NULL, "writes": R_NULL, "final": R_NULL}),
    case("override_lact 1", {"method": "gpu_apply_voltage_offset", "gpu_index": 0, "voltage_offset_mv": -100, "override_lact": 1}, V("gpu_apply_voltage_offset", voltage_offset_mv=-100, override_lact=1)),
    case("voltage as a string", {"method": "gpu_apply_voltage_offset", "gpu_index": 0, "voltage_offset_mv": "-100"}, V("gpu_apply_voltage_offset", voltage_offset_mv="-100")),
    case("factory reset", {"method": "gpu_reset_defaults", "gpu_index": 0}, V("gpu_reset_defaults"), div={"writes": R_RESET}),
    case("a commit that resets the power limit", {"method": "gpu_apply_voltage_offset", "gpu_index": 0, "voltage_offset_mv": -100}, V("gpu_apply_voltage_offset", voltage_offset_mv=-100), fault="commit-resets-cap", div={"writes": R_REPAIR}),
    case("the driver refuses the commit", {"method": "gpu_apply_voltage_offset", "gpu_index": 0, "voltage_offset_mv": -100}, V("gpu_apply_voltage_offset", voltage_offset_mv=-100), fault="reject-commit", div={"writes": R_STAGEBACK}),
    case("the driver refuses the core clock", {"method": "gpu_apply_clock_offsets", "gpu_index": 0, "gpc_clk_vf_offset_mhz": 200}, V("gpu_apply_clock_offsets", sclk_offset_mhz=200), fault="reject-sclk"),
    case("no such card", {"method": "gpu_apply_voltage_offset", "gpu_index": 5, "voltage_offset_mv": -100}, dict(V("gpu_apply_voltage_offset", voltage_offset_mv=-100), pci="0000:7f:00.0")),
]


# (4.0) the methods only srs-burnerd has: Tux Burner's service has no counterpart, so they are never in its recorded answers
# (tests/burnerd_conformance/tux-burnerd.json is never edited for them). Chain A's four (the CPU CO session, protocol 1.7);
# chains C and D append theirs, in that order. For each, srs-burnerd must know the method (never "unknown method"), and its
# status must give the protocol minor of this source tree (BD_PROTOCOL_MINOR) and each method's capability word
SRS_ONLY_METHODS = [
    ("cpu_co_session_begin", {}, "cpu-co-tune-v1"),
    ("cpu_co_set", {"session": "0" * 32, "core": 3, "co": -20}, "cpu-co-tune-v1"),
    ("cpu_co_heartbeat", {"session": "0" * 32}, "cpu-co-tune-v1"),
    ("cpu_co_session_end", {"session": "0" * 32}, "cpu-co-tune-v1"),
    # chain C (protocol 1.8): the four CPU hardware reads, READ only (umc_read names a channel, never an address)
    ("cpu_pm_read", {}, "cpu-pm-read-v1"),
    ("msr_read", {}, "msr-read-v1"),
    ("umc_read", {"channel": 0}, "umc-read-v1"),
    ("ec_read", {}, "ec-read-v1"),
    # chain D (protocol 1.9): cpu_boost_set; cpu_limits_set (Task 11, the PBO limits in the same session)
    ("cpu_boost_set", {"session": "0" * 32, "boost": False}, "cpu-boost-tune-v1"),
    ("cpu_limits_set", {"session": "0" * 32, "ppt_w": 120}, "cpu-limits-tune-v1"),
    # 4.2.2 (protocol 1.10): each NVMe drive's power state, READ only (no field)
    ("nvme_ps_read", {}, "nvme-ps-read-v1"),
]


def source_minor():
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "burnerd_api.h")) as h:
        return int(re.search(r"^#define BD_PROTOCOL_MINOR (\d+)", h.read(), re.M).group(1))


def srs_only(binary, shim, scratch):
    """srs-burnerd answers every SRS-only method (known, never "unknown method"); status names the source tree's protocol
    minor and the capability words; none of the methods is a Tux Burner case. Returns the number of failures"""
    fails = 0
    tux = set(c["tb"]["method"] for c in CASES)
    work = tempfile.mkdtemp(prefix="o.", dir=scratch)
    root = os.path.join(work, "root")
    build_fixture(root, {})
    sock = os.path.join(work, "sock")
    etc = os.path.join(work, "etc", "srs-burner")
    os.makedirs(etc)
    os.chmod(etc, 0o755)
    open(os.path.join(etc, "srs-burnerd.conf"), "w").write("allowed_uids = %d\n" % os.getuid())
    env = {k: v for k, v in os.environ.items() if not k.startswith(("TUX_BURNER", "SRS_", "LD_PRELOAD", "FAKE_SYSFS", "NOTIFY_SOCKET"))}
    env.update({"LD_PRELOAD": shim, "FAKE_SYSFS_ROOT": root, "FAKE_SYSFS_LOG": os.path.join(work, "writes.log"), "SRS_TESTING": "1",
                "SRS_TEST_SYSFS_ROOT": root, "SRS_BURNERD_SOCKET": sock, "SRS_BURNERD_CONFIG": os.path.join(etc, "srs-burnerd.conf")})
    errlog = open(os.path.join(work, "service.log"), "wb")
    p = subprocess.Popen([binary], env=env, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=errlog)
    try:
        for _ in range(400):
            if os.path.exists(sock):
                try:
                    socket.socket(socket.AF_UNIX).connect(sock)
                    break
                except OSError:
                    pass
            if p.poll() is not None:
                sys.exit("srs did not start: %s" % open(os.path.join(work, "service.log")).read()[-2000:])
            time.sleep(0.02)
        st = ask(sock, {"method": "status"}).get("result", {})
        want = source_minor()
        if st.get("protocol_minor") == want:
            print("  ok    status: protocol 1.%d, as BD_PROTOCOL_MINOR in burnerd_api.h" % want)
        else:
            print("  FAIL  status: protocol_minor %s, but burnerd_api.h says %d" % (st.get("protocol_minor"), want))
            fails += 1
        for m, fields, cap in SRS_ONLY_METHODS:
            req = {"method": m}
            req.update(fields)
            ans = ask(sock, req)
            bad = []
            if m in tux:
                bad.append("it is a Tux Burner case")
            if "unknown method" in ans.get("error", ""):
                bad.append("srs-burnerd does not know it: " + ans.get("error", "")[:120])
            if cap not in st.get("capabilities", []):
                bad.append("status has no capability word " + cap)
            if bad:
                print("  FAIL  SRS-only method %s: %s" % (m, "; ".join(bad)))
                fails += 1
            else:
                print("  ok    SRS-only method %-30s known (%s), %s, not a Tux Burner case" % (m, classify_srs(ans), cap))
    finally:
        p.send_signal(signal.SIGTERM)
        try:
            p.wait(5)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait()
    shutil.rmtree(work)
    return fails


def classify_tb(ans):
    if ans.get("ok"):
        return "ok"
    e = ans.get("error", "")
    for pat, c in [(r"refused: LACT", "lact-running"), (r"outside the driver OD_RANGE", "out-of-range"), (r"outside power1_cap_min\.\.max", "out-of-range"),
                   (r"below the Tux Burner safety floor", "below-floor"), (r"would overvolt", "overvolt"), (r"above the Tux Burner clock ceiling", "above-ceiling"),
                   (r"exposes OD_SCLK min/max", "not-supported"), (r"read back", "read-back"), (r"failed: .*Invalid argument", "write-failed"), (r"must be an integer|must be a boolean|unknown request field", "bad-request"),
                   (r"index \d+ is out of range|not currently detected", "no-card"), (r"did not report a range", "no-range")]:
        if re.search(pat, e):
            return c
    return "other: " + re.sub(r"/\S+", "<path>", e)[:120]   # no scratch path in the recorded answers


def classify_srs(ans):
    return "ok" if ans.get("ok") else ans.get("code", "other: " + ans.get("error", "")[:120])


def build_fixture(root, fx):
    drm = os.path.join(root, "sys", "class", "drm")

    def card(n, vendor, device, driver, pci):
        d = os.path.join(drm, "card%d" % n, "device")
        os.makedirs(os.path.join(d, "power"))
        for f, v in [("vendor", vendor), ("device", device), ("subsystem_vendor", "0x1eae"), ("subsystem_device", "0x8811"), ("revision", "0xc0")]:
            open(os.path.join(d, f), "w").write(v + "\n")
        open(os.path.join(d, "uevent"), "w").write("DRIVER=%s\nPCI_SLOT_NAME=%s\n" % (driver, pci))
        open(os.path.join(d, "power", "runtime_status"), "w").write("active\n")
        return d

    d0 = card(0, "0x1002", "0x7550", "amdgpu", "0000:03:00.0")
    od = OD_RDNA4
    if fx.get("vo_range"):
        od = re.sub(r"^VDDGFX_OFFSET:.*", "VDDGFX_OFFSET:    " + fx["vo_range"], od, flags=re.M)
    open(os.path.join(d0, "pp_od_clk_voltage"), "w").write(od)
    open(os.path.join(d0, "pp_od_clk_voltage.factory"), "w").write(OD_FACTORY)
    open(os.path.join(d0, "pp_dpm_mclk"), "w").write("0: 97Mhz \n1: 456Mhz \n2: 772Mhz *\n3: 1258Mhz \n")
    open(os.path.join(d0, "unique_id"), "w").write("0123456789abcdef\n")
    h = os.path.join(d0, "hwmon", "hwmon4")
    os.makedirs(h)
    caps = [("power1_cap", "374000000"), ("power1_cap_min", "212000000"), ("power1_cap_default", "304000000")]
    if not fx.get("no_cap_max"):
        caps.append(("power1_cap_max", "374000000"))
    for f, v in caps + [("temp1_label", "junction"), ("temp1_input", "40000")]:
        open(os.path.join(h, f), "w").write(v + "\n")
    card(1, "0x10de", "0x2684", "nvidia", "0000:01:00.0")
    d2 = card(2, "0x1002", "0x744c", "amdgpu", "0000:0b:00.0")
    open(os.path.join(d2, "pp_od_clk_voltage"), "w").write(OD_RDNA3)
    os.makedirs(os.path.join(d2, "hwmon", "hwmon7"))
    os.makedirs(os.path.join(root, "proc", "4242"))
    os.makedirs(os.path.join(root, "run"))


def card_values(root):
    """the card's COMMITTED table (the fake driver keeps it beside the staged one, which the file shows) and power limit"""
    d = os.path.join(root, "sys", "class", "drm", "card0", "device")
    cp = os.path.join(d, "pp_od_clk_voltage.committed")
    t = open(cp if os.path.exists(cp) else os.path.join(d, "pp_od_clk_voltage")).read()
    m = lambda rx: (re.search(rx, t, re.M) or [None, None])[1]
    return {"voltage_offset_mv": m(r"^OD_VDDGFX_OFFSET:\n(-?\d+)"), "sclk_offset_mhz": m(r"^OD_SCLK_OFFSET:\n(-?\d+)"),
            "mclk_max_mhz": m(r"^1: (\d+)MHz"), "power1_cap": open(os.path.join(d, "hwmon", "hwmon4", "power1_cap")).read().strip()}


def ask(sock, req):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(15)
    s.connect(sock)
    s.sendall(json.dumps(req).encode() + b"\n")
    buf = b""
    while b"\n" not in buf:
        c = s.recv(65536)
        if not c:
            break
        buf += c
    s.close()
    return json.loads(buf.split(b"\n")[0])


def run_one(kind, binary, shim, c, scratch):
    work = tempfile.mkdtemp(prefix="c.", dir=scratch)
    root = os.path.join(work, "root")
    build_fixture(root, c["fixture"])
    log = os.path.join(work, "writes.log")
    sock = os.path.join(work, "sock")
    env = {k: v for k, v in os.environ.items() if not k.startswith(("TUX_BURNER", "SRS_", "LD_PRELOAD", "FAKE_SYSFS", "NOTIFY_SOCKET"))}
    env.update({"LD_PRELOAD": shim, "FAKE_SYSFS_ROOT": root, "FAKE_SYSFS_LOG": log, "FAKE_SYSFS_FAULT": c["fault"]})
    if kind == "srs":
        etc = os.path.join(work, "etc", "srs-burner")
        os.makedirs(etc)
        os.chmod(etc, 0o755)
        open(os.path.join(etc, "srs-burnerd.conf"), "w").write("allowed_uids = %d\nagreement = 1\n" % os.getuid())
        lim = ""
        if c["ceiling"] is not None:
            lim += "sclk_ceiling_mhz = %d\n" % c["ceiling"]
        if c["allow"]:
            lim += "allow_lact_override = 1\n"
        if lim:
            open(os.path.join(etc, "limits.conf"), "w").write(lim)
        if c["lact"]:
            open(os.path.join(root, "proc", "4242", "comm"), "w").write("lactd\n")
            open(os.path.join(root, "run", "lactd.sock"), "w").close()
        env.update({"SRS_TESTING": "1", "SRS_TEST_SYSFS_ROOT": root, "SRS_BURNERD_SOCKET": sock, "SRS_BURNERD_CONFIG": os.path.join(etc, "srs-burnerd.conf")})
        argv = [binary]
        req = c["srs"]
    else:
        home = os.path.join(work, "home")
        os.makedirs(home)
        stub = os.path.join(work, "scan_stub.py")
        open(stub, "w").write("import sys\nsys.exit(0)\n")
        rsys, rproc = os.path.join(work, "rtd3-sys", "0000:01:00.0"), os.path.join(work, "rtd3-proc", "0000:01:00.0")
        os.makedirs(os.path.join(rsys, "power"))
        os.makedirs(rproc)
        for f, v in [("vendor", "0x10de"), ("class", "0x030000"), ("power/control", "auto"), ("power/runtime_status", "active"),
                     ("power/runtime_active_time", "5123"), ("power/runtime_suspended_time", "60789")]:
            open(os.path.join(rsys, f), "w").write(v + "\n")
        open(os.path.join(rproc, "power"), "w").write("Runtime D3 status:          Disabled by default\nVideo Memory:               Off\n")
        floor = os.path.join(work, "amd-vddgfx-floor-mv")
        open(floor, "w").write("-110\n")   # the owner's floor rule for both services
        ceil = os.path.join(work, "amd-sclk-ceiling-mhz")
        if c["ceiling"] is not None:
            open(ceil, "w").write("%d\n" % c["ceiling"])
        env.update({"TUX_BURNER_DAEMON_PROGRAM_FILE": stub, "TUX_BURNER_HOME": home,
                    "TUX_BURNERD_TEST_STATE_FILE": os.path.join(work, "state.json"), "TUX_BURNERD_TEST_BOOT_STATE_FILE": os.path.join(work, "boot-state.json"),
                    "TUX_BURNERD_TEST_INERT_ENGINE": "1", "TUX_BURNERD_TEST_TIMINGS": "1",
                    "TUX_BURNERD_TEST_RTD3_SYSFS": os.path.dirname(rsys), "TUX_BURNERD_TEST_RTD3_PROC": os.path.dirname(rproc),
                    "TUX_BURNERD_TEST_LACT_ACTIVE": "1" if c["lact"] else "0", "TUX_BURNERD_AMD_VDDGFX_FLOOR_FILE": floor,
                    "TUX_BURNERD_AMD_SCLK_CEILING_FILE": ceil, "TUX_BURNERD_AMDGPU_SYSFS_ROOT": os.path.join(root, "sys", "class", "drm")})
        # the reference service only ever on the scratch tree
        for k in ("TUX_BURNERD_AMDGPU_SYSFS_ROOT", "TUX_BURNERD_AMD_VDDGFX_FLOOR_FILE", "TUX_BURNERD_AMD_SCLK_CEILING_FILE", "TUX_BURNER_HOME",
                  "TUX_BURNERD_TEST_STATE_FILE", "TUX_BURNERD_TEST_BOOT_STATE_FILE"):
            if not os.path.realpath(env[k]).startswith(os.path.realpath(work) + os.sep):
                sys.exit("refusing to start tux-burnerd: %s does not point into the scratch folder" % k)
        argv = [binary, "--socket", sock]
        req = c["tb"]
    errlog = open(os.path.join(work, "service.log"), "wb")
    p = subprocess.Popen(argv, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=errlog)
    try:
        for _ in range(400):
            if os.path.exists(sock):
                try:
                    socket.socket(socket.AF_UNIX).connect(sock)
                    break
                except OSError:
                    pass
            if p.poll() is not None:
                sys.exit("%s did not start: %s" % (kind, open(os.path.join(work, "service.log")).read()[-2000:]))
            time.sleep(0.02)
        ans = ask(sock, req)
    finally:
        p.send_signal(signal.SIGTERM)
        try:
            p.wait(5)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait()
    lines = [l.rstrip("\n").split("\t") for l in open(log)] if os.path.exists(log) else []
    blocked = [l for l in lines if len(l) > 2 and l[2] in ("BLOCKED", "DENIED")]
    writes = [l[1] for l in lines if len(l) > 2 and l[2] not in ("BLOCKED", "DENIED")]
    res = {"class": (classify_srs if kind == "srs" else classify_tb)(ans), "writes": writes, "final": card_values(root),
           "error": ans.get("error", ""), "blocked": blocked}
    shutil.rmtree(work)
    return res


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--srs", required=True)
    ap.add_argument("--shim", required=True)
    ap.add_argument("--golden", required=True)
    ap.add_argument("--tux")
    ap.add_argument("--record", action="store_true")
    a = ap.parse_args()
    scratch = tempfile.mkdtemp(prefix="srsc.", dir="/tmp" if len(tempfile.gettempdir()) > 40 else None)
    fails = 0
    golden = json.load(open(a.golden)) if os.path.exists(a.golden) else {"cases": {}}
    live = {}
    try:
        if a.tux:
            for c in CASES:
                live[c["name"]] = run_one("tb", os.path.abspath(a.tux), os.path.abspath(a.shim), c, scratch)
            if a.record:
                out = {"about": "tux-burnerd's answers to tests/burnerd-conformance.py's cases (Tux Burner phase 6, branch agent/daemon-lact-gate-ceiling, "
                                "27138a8), on the made-up card with tests/fake_sysfs.c. Written by make test-conformance RECORD=1.",
                       "cases": {k: {kk: v[kk] for kk in ("class", "writes", "final")} for k, v in live.items()}}
                with open(a.golden, "w") as f:
                    json.dump(out, f, indent=1, sort_keys=True)
                    f.write("\n")
                golden = out
                print("recorded %d cases into %s" % (len(live), a.golden))
        rows = []
        for c in CASES:
            ref = golden["cases"].get(c["name"])
            if ref is None:
                print("  FAIL  %s: no recorded Tux Burner answer (run make test-conformance RECORD=1)" % c["name"])
                fails += 1
                continue
            if c["name"] in live:
                tl = live[c["name"]]
                if tl["blocked"]:
                    print("  FAIL  %s: tux-burnerd tried a write outside the made-up card: %s" % (c["name"], tl["blocked"]))
                    fails += 1
                for k in ("class", "writes", "final"):
                    if tl[k] != ref[k]:
                        print("  FAIL  %s: the live tux-burnerd differs from its recorded answer (%s: %s, recorded %s)" % (c["name"], k, tl[k], ref[k]))
                        fails += 1
            s = run_one("srs", os.path.abspath(a.srs), os.path.abspath(a.shim), c, scratch)
            if s["blocked"]:
                print("  FAIL  %s: srs-burnerd tried a write outside the made-up card: %s" % (c["name"], s["blocked"]))
                fails += 1
            bad = []
            for k in ("class", "writes", "final"):
                if s[k] != ref[k] and k not in c["div"]:
                    bad.append("%s: srs %s, tux %s" % (k, s[k], ref[k]))
                if s[k] == ref[k] and k in c["div"]:
                    bad.append("%s is declared different but is the same (%s)" % (k, s[k]))
            if bad:
                print("  FAIL  %s: %s  [%s]" % (c["name"], "; ".join(bad), s["error"][:200]))
                fails += 1
            else:
                print("  ok    %-46s %-14s %s" % (c["name"], s["class"], "|".join(s["writes"]) or "(no write)"))
            if c["div"]:
                rows.append((c["name"], ref["class"], "|".join(ref["writes"]) or "-", s["class"], "|".join(s["writes"]) or "-", "; ".join(sorted(set(c["div"].values())))))
        print("\nSRS-only methods (no Tux Burner counterpart; tux-burnerd.json is never edited for them):")
        fails += srs_only(os.path.abspath(a.srs), os.path.abspath(a.shim), scratch)
        print("\ndeclared differences (srs-burnerd vs Tux Burner's service):")
        for r in rows:
            print("  - %s: Tux Burner %s [%s], SRS %s [%s]. Why: %s" % r)
        same = sum(1 for c in CASES if not c["div"])
        print("\n%d cases: %d the same in result, writes and final values; %d with declared differences%s" %
              (len(CASES), same, len(rows), " (live tux-burnerd also run)" if live else " (against the recorded answers)"))
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    print("ALL OK" if not fails else "SOME FAILED")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
