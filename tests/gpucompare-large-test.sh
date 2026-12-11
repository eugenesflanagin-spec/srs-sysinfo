#!/usr/bin/env bash
# tests/gpucompare-large-test.sh - 4.1: the GPU Compute comparison's large-matrix rows (--matrix-large off / 4096 / 8192 / auto) on the
# FAKE GPU runtime of tests/gpu_stub.c (built by tests/gpu-stub-test.sh's recipe): the doubling guard stops a cell, the memory guard
# skips 8192 on a small made-up card, "Sizes" and the row names show the size that ran, the history keys (fma16, gemm16lib, gemm16mx,
# large=, xfer=) and the library-scan line in place of the "small size" note. No GPU, no driver, no real GPU library.
#   tests/gpucompare-large-test.sh SYSREPORT-SEARCH      (make test-bench passes the path)
# Phase 0 stub: the cases come with the large-matrix pass (agent 3).
set -u
BIN=${1:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH"; exit 2; }
echo "gpucompare-large-test: no cases yet (4.1 Phase 0 stub)"
exit 0
