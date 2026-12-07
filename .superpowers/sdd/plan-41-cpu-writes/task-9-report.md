# Task 9 report: CPU profiles (cpu_profile.c)

Status: DONE. Pure code; nothing sends a request, reads /sys or writes a CPU setting.

Files: cpu_profile.c/.h, tests/cpu_profile_unit.c, Makefile (SECS/SECHDRS, cpu-profile-unit rule, in test-cpu-write and test-asan),
burner_profile.c/.h (one added export, bpf_cfg_path: bpf_dir's base rule for another folder; bpf_name_ok, bpf_slug, bpf_slurp, bpf_write_file reused).

Interface deviation: cpw_profile has one extra field, `char notes[512]` (comment lines written under [Curve Optimizer], e.g. the L2
"# core5: BIOS CO +3 is not saved ..." line). The formatter refuses any notes line that is not a comment, so notes cannot smuggle a value.
cpw_prof_plan also returns -2 (a value not allowed; nothing planned) besides -1 (too many).

Safety: one `valid()` runs in parse, format, plan and save: CO -50..0 (never above 0; "+3", "-0", leading zeros refused), limits by cs_lim_arg
(codename 20 rows), max clock 100..10000, EPP exactly the four words, boost on/off, names by bpf_name_ok, printable-ASCII text only, lines <= 200,
text <= 64 KiB, unknown keys/sections, duplicates, key-before-section, core index >= cores refused. Folder $XDG_CONFIG_HOME/srs/cpu-profiles
(bpf_dir rule): lstat, a link/non-dir/foreign-owner is refused, 0700 on make, a group/other-writable folder is not read; files 0600 via
bpf_write_file (O_NOFOLLOW tmp, link() for no-replace); load/delete lstat-refuse links; list counts links and name-mismatch files as broken.
Fit: model string, codename and core count must all match; a profile without a recorded CPU never fits. Plan order per R-9 (unknown "now" = careful side).

Tests (30151 checks, ASan+UBSan, scratch XDG_CONFIG_HOME): all brief tests plus parse_good, format_refuses_invalid, files (modes, replace, rename,
delete, link file, link folder, loose folder) and a deterministic 30000-iteration mutation fuzz that checks invariants (no accepted positive CO / bad limit /
bad EPP; every accepted text round-trips). Mutation-checked: swapping the plan direction or removing the link check makes tests fail.
Results: make native 0 warnings; make test-cpu-write rc 0 (never-list test included).

Concerns: (1) limit ranges use codename-20 rows (the only table); another codename's profile with limits is checked by those ranges, and it never
fits anyway. (2) A loaded-then-resaved profile drops comment lines (they are not parsed back). (3) The red run was not shown before the code (tests
and code were written in one pass); mutation checks stand in for it. (4) Docs/guide/CLI ref not touched (not in the brief).
