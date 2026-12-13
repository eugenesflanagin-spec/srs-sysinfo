Known limits found on the real card (4.1): what the GPU runs on the test PC (a Radeon RX 9070 XT with the tester's everyday GPU tuning) showed that SRS cannot fix by itself.

### Known limits

- **OpenCL (Rusticl): "FP32 matrix multiply, own kernel" sometimes shows WRONG RESULT.** On the test PC it did in 4 of 9
  GPU Compute runs since 2026-12-11, with 4.0.0 builds too; every other back end runs the same kernel and was always right.
  The cause is not proven (a suspect: Mesa's Rusticl driver and the order between the multiply and SRS's check of its
  result, which use one output buffer again and again). SRS shows it as an error, as it should; the compare step is not
  changed until a test on the real card can tell the cause.
- **Two long runs hung the graphics card on the test PC.** With 60 s per test, once in GPU Benchmark's download test and
  once in a ROCm column of GPU Compute, the graphics driver had to reset the card (the screen goes black for a moment and
  what is in video memory is lost). The card was overclocked and undervolted at the time, every run with 20 s per test was
  clean, and neither hang is tied to a change in 4.1 (the download test is unchanged since 4.0.0). If a run hangs your card,
  use a shorter time per test and the card's stock settings.
