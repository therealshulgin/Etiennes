# Paired native 4K checks

Build from this directory on Windows x64 with Visual Studio C++ and the Windows SDK.
Keep the relative layout of [Prism](../../Prism/), [Studio](../../renderer.cpp),
[PT](../../../Bench/PT/PT.cpp) and [the frozen scene](../../../Bench/scene/).
Use the corresponding compiled shader directories. This executable uses no NGX libraries.

```powershell
.\build.ps1
.\Paired.exe --check
.\Paired.exe --studio --check
.\Paired.exe --plan --rest-ms 250
```

These are CPU-only checks. The build runs a synthetic schedule and CSV test.
The following commands submit real GPU workloads and require fresh CSV paths.

```powershell
.\Paired.exe --lights 4096 --csv raw-4096.csv
.\Paired.exe --lights 4096 --studio --csv studio-4096.csv
```

Use one invocation per lamp count, from 1 through 4096. Optional
`--prism-dir` and `--control-dir` replace the default runtime directories
`Champ12/Prism/studio/bin` and `Bench/PT` or `Champ12/studio/bin`.
The PT loader reads `../scene` relative to its own directory.

## What is measured

A is Prism. B is raw DXR or, with `--studio`, the original Studio.
Both instances remain initialized. A device LUID check enforces the same adapter.
The CPU waits for completion of every frame before submitting another.
Each submission draws a new 3840 × 2160 frame at the 24-second pose. Studio and
Prism use feature mask 20, shadows and indirect light enabled. The DXR control
uses the original PT.cpp scene loader, acceleration structures, dispatch code,
Trace.cso and Film.cso. The thin driver reproduces the raw two-dispatch sequence
of PT::run with one bounce, no RR, accumulation, jitter or image copy.
The seed is 1729 and each measured frameId from 0 to 279 is used once.
The warmed frames have separate indices 280 to 343.

Each method gets 64 discarded warmups, in blocks of 14, 14, 14, 14 and 8.
Twenty timed pairs follow, each containing one 14-frame block per method.
Four pairs in order AB, BA, BA, AB repeat five times. Each method leads ten pairs.
Optional `--rest-ms N` waits between consecutive timed pairs only, for 19 pauses.
The default is zero. Only the CPU block intervals and GPU stamps are timed.
Data are written after both renderers finish. Never mix cooldown policies when
comparing runs. Interleaving reduces exposure to gradual clock changes but cannot
lock clocks or remove thermal throttling.

## CSV

There are 560 timed rows. `pair`, `position` and `block` start at 1.
`frame` is the index within the method and `block_frame` starts at 0.
GPU milliseconds are 1000 times the difference in integer stamps divided by
`frequency_hz`. Compare each queue's stamps within that queue only.

| Method | GPU boundaries | Duration |
|---|---|---|
| prism, studio | t0 start, t1 field, t2 lighting, t3 models, t4 resolve | t4 − t0 |
| pt | t0 start, t1 trace, t2 equal to t1, t3 film, t4 empty | t3 − t0 |

Lighting includes field. The blank metric columns belong to the other method.
`batch_start` and `batch_end` are integer QPC ticks for the entire 14-frame
block. Their difference divided by `qpc_hz` gives the wall duration in seconds.
The program rejects reversed stamps, overlapping QPC intervals or a GPU block
span above 1.005 times the host interval plus one millisecond.
The timestamp counter frequency is not a GPU core clock measurement.
The result compares elapsed GPU time for two different rendering workloads.
It does not establish image-quality equivalence with path tracing.
