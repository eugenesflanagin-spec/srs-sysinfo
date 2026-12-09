#!/usr/bin/env python3
# tests/fixtures/pm-540104-sentinel.py - a made-up ryzen_smu folder with a PM table 0x540104 of sentinels (SRS 4.0, chain C
# task 3): every index the map uses (each checked and MAPPED row, each per-core place of 8 cores, and BOTH candidates of each
# formerly PROVISIONAL row; all unlocked at C-1) holds its own distinct value inside that row's range; every other index holds -777, outside every range.
# A row that read a neighbour, or two rows that shared an index, would decode the wrong sentinel.
#
#   python3 -I tests/fixtures/pm-540104-sentinel.py OUTDIR     (writes OUTDIR/pm_table, pm_table_version, pm_table_size, codename)
#
# The indices are the research note's (~/Documents/srs-40-octool/research-pm-map.md, sections 2 and 10) and the task 3 brief's;
# tests/cpu_pm_unit.c (t_cpm_sentinels) holds the same values and checks each field against them.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
import os
import struct
import sys

N = 426            # 0x6A8 bytes
OUTSIDE = -777.0   # below every row's lo

S = {
    2: 142.0,      # PPT limit (W), provisional, legacy
    3: 53.0,       # PPT (W), provisional candidate 0, legacy
    7: 57.0,       # PPT candidate 1 (SMUDebugTool)
    8: 108.0,      # TDC limit (A), provisional
    9: 49.0,       # TDC (A), provisional
    10: 90.0,      # THM limit (C), provisional
    11: 61.0,      # hotspot (C), checked
    52: 1.052,     # VDDCR_SOC (V), MAPPED
    57: 1.057,     # VDD_MISC (V), MAPPED
    61: 161.0,     # EDC limit (A), provisional
    62: 72.0,      # EDC (A), provisional candidate 0
    63: 73.0,      # EDC candidate 1 (Saku)
    70: 2000.0,    # FCLK (MHz), checked
    74: 1500.0,    # UCLK (MHz), checked; 1:2 with MCLK, so the fabric decode's coupling rule holds
    78: 3000.0,    # MCLK (MHz), checked
    268: 1.268,    # CLDO_VDDP (V), MAPPED
    271: 1.271,    # VCORE (V), checked
    275: 1.275,    # VID (V), checked
}
for i in range(8):
    S[301 + i] = 1.301 + i / 1000   # core voltage (V)
    S[309 + i] = 40.5 + i           # core temperature (C)
    S[317 + i] = 4.317 + i / 1000   # core requested (busy) clock (GHz), clk_req (C-1, C1-2)
    S[325 + i] = 4.325 + i / 1000   # core effective (sleep-inclusive) clock (GHz), clk_eff

assert len(set(S.values())) == len(S), "sentinels must be distinct"
assert all(0 <= k < N for k in S)

t = [OUTSIDE] * N
for k, v in S.items():
    t[k] = v

out = sys.argv[1]
os.makedirs(out, exist_ok=True)
with open(os.path.join(out, "pm_table"), "wb") as f:
    f.write(struct.pack("<%df" % N, *t))
with open(os.path.join(out, "pm_table_version"), "wb") as f:
    f.write(struct.pack("<I", 0x540104))
with open(os.path.join(out, "pm_table_size"), "wb") as f:
    f.write(struct.pack("<Q", N * 4))
with open(os.path.join(out, "codename"), "w") as f:
    f.write("20\n")
