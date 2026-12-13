Known limits found on the real card (4.1): what the GPU runs on the test PC (a Radeon RX 9070 XT with the tester's everyday GPU tuning) showed that SRS cannot fix by itself.

### Known limits

- **OpenCL (Rusticl): "FP32 matrix multiply, own kernel" showed WRONG RESULT once.** On the test PC it happened in 1 of the 3
  GPU Compute runs with the 4.1 test build in which the Rusticl column finished (2026-12-12). In the 9 runs since 2026-12-01
  with earlier builds in which the Rusticl column finished, that row was always right, and every other back end, which runs
  the same kernel, was always right. The cause is not known. No change in 4.1 that would explain it was found, but one wrong
  result cannot tell a change in 4.1 from a driver fault (one suspect: Mesa's Rusticl driver and the order between the
  multiply and SRS's check of its result, which use one output buffer again and again). SRS shows it as an error, as it
  should; the compare step is not changed until a test on the real card can tell the cause.
- **GPU runs hung the graphics card on the test PC.** With 60 s per test, five runs since 2026-12-02 ended with the graphics
  driver resetting the card (the screen goes black for a moment and what is in video memory is lost): three GPU Benchmark
  runs, each in one of its memory tests (copy, read, download; 3 of its 5 runs with 60 s per test that were not stopped), and
  two GPU Compute runs, in a ROCm column. One more reset (2026-12-11, after an earlier reset that day) came a minute and a
  half into a GPU Compute run with ROCm allowed, whose time per test was not recorded (the two runs just before it used
  30 s). Four of these six resets came with builds from before 4.1, so the hangs did not start with 4.1 (the download test is
  unchanged since 4.0.0). The card was overclocked and undervolted at the time. The three GPU Compute runs with 20 s per test
  that ran to the end on 2026-12-12 did not hang. If a run hangs your card, go back to the card's stock settings first. A
  shorter time per test hung less often here, but it did not rule a hang out. After the card has been reset once, restart the
  PC before running more GPU tests; until then it hangs more easily.
