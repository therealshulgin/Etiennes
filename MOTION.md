# Etienne's · The moving gallery

**Study 04 · GeForce RTX 4090 · Direct3D 12 · 3840 × 2160 output**

The camera holds a wide view as 4,096 lamps move above seventeen figures. Eight figures follow rigid paths. Every renderer visits the same 3,600 poses three times, from the dark opening through the bright wave and back.

| 60-second cycle | Input | Median GPU ms | P95 ms | GPU-equiv. FPS | Offscreen FPS |
| --- | ---: | ---: | ---: | ---: | ---: |
| **Etienne's · Hybrid + Tube** | **3840 × 2160** | **3.322** | **4.729** | **301.0** | **261.1** |
| DXR + NVIDIA DLSS Ray Reconstruction Native | 3840 × 2160 | 9.699 | 11.575 | 103.1 | 89.5 |
| DXR + NVIDIA DLSS Ray Reconstruction Quality | 2560 × 1440 | 4.564 | 6.360 | 219.1 | 168.0 |
| Unreal Engine 5.8.2 · RHI frame with MegaLights | 3840 × 2160 | 10.183 | 15.378 | 98.2 | — |

Etienne's used **65.7% less median GPU time** than the project's DXR tracer with Ray Reconstruction (RR) Native and **27.2% less** than the same tracer with RR Quality. The offscreen loop completed 2.92× and 1.55× as many frames per second, respectively. These results apply to the tested configurations in this gallery. Differences in shading, geometry and scheduling limit the comparisons.

[Frame durations](docs/data/motion4090/frames.csv) · [Trial clocks and UE diagnostics](docs/data/motion4090/trials.csv) · [All results](docs/data/motion4090/summary.csv) · [Offline audit](benchmarks/motion_audit.py)

## How consistent was the result?

For each pose, take the median GPU time of its three visits in each standalone renderer. Etienne's was faster at **3,600 of 3,600 poses** against Native and **3,560 of 3,600** against Quality. The poses belong to one continuous sequence. Adjacent poses are correlated.

| All three runs | Range of trial medians | Longest GPU frame | Frames within 1/144 s |
| --- | ---: | ---: | ---: |
| Etienne's | 3.315–3.323 ms | 6.353 ms | 10,800 / 10,800 |
| DXR + RR Native | 9.649–9.702 ms | 12.892 ms | 0 / 10,800 |
| DXR + RR Quality | 4.557–4.571 ms | 7.953 ms | 10,670 / 10,800 |
| UE frame with MegaLights | 10.063–10.196 ms | 18.874 ms | 0 / 10,800 |

At 240 Hz, 9,781 of Etienne's 10,800 GPU intervals fit the 4.167 ms budget. A game also needs time for simulation, other rendering and presentation. No monitor cadence was measured.

## How much did more lights cost?

The sweep replays the **same 240 poses from 24 to 28 seconds** at each light count. Each cell gives median GPU milliseconds and equivalent FPS. The bright phase is particularly expensive in Unreal, so the 4,096-light row here differs from the full minute above.

| Active lamps | Etienne's | RR Native | RR Quality | UE frame with MegaLights |
| ---: | ---: | ---: | ---: | ---: |
| 128 | 2.899 / 345.0 | 9.377 / 106.6 | 4.397 / 227.5 | 7.023 / 142.4 |
| 256 | 3.085 / 324.1 | 9.411 / 106.3 | 4.409 / 226.8 | 7.222 / 138.5 |
| 512 | 3.135 / 318.9 | 9.442 / 105.9 | 4.423 / 226.1 | 7.619 / 131.3 |
| 1,024 | 3.173 / 315.2 | 9.478 / 105.5 | 4.452 / 224.6 | 8.399 / 119.1 |
| 2,048 | 3.232 / 309.4 | 9.588 / 104.3 | 4.508 / 221.8 | 10.075 / 99.3 |
| 4,096 | 3.314 / 301.8 | 9.697 / 103.1 | 4.563 / 219.1 | 13.453 / 74.3 |

Etienne's starts with space for 4,096 lamps in a regular ceiling grid. It always dispatches 128 groups of 32 slots, retaining eight individual accents. Activating 32 times as many lamps raised its median by **0.415 ms (+14.3%)**. The increase was smaller for both RR configurations (+3.4% Native and +3.8% Quality), which started at higher GPU times. The UE frame rose by 91.5%. These numbers cannot predict the cost of resizing the grid, placing lights arbitrarily or tracing a separate shadow for every lamp.

## What did each timer include?

- **Etienne's.** The experimental build labelled Gauss 04 used the Hybrid + Tube settings, visible-surface evaluation, fine hands, per-pixel body shadows and two refined paths. It estimates the spread of each group's incoming light and refines visibility at mixed edges. Depth and distance estimates can miss thin blockers. The timer spans field updates through the final resolve.
- **DXR 1.1 + RR.** Our path tracer updates instances and acceleration structures, traces one jittered primary sample with one diffuse bounce, samples light visibility, renders the floor reflection and supplies reconstruction guides. NVIDIA DLSSD 310.9.16.0 reconstructs the image at native resolution in DLAA mode or upscales from 1440p in Quality mode. The reported totals include reconstruction and final output. The RR intervals alone measured 7.918 ms and 3.729 ms, respectively. Guide quality, especially for moving shadows and reflections, depends on the integration.
- **UE 5.8.2.** The RHI timer covers the whole engine GPU frame in a Development game with hardware ray tracing and MegaLights. The scene uses simpler room materials and fixtures, with Lumen GI and reflections disabled. The profiler reported **3.149 ms for MegaLights** and **1.470 ms for the light grid** over the minute. These scopes can overlap. Their sum would be misleading, as would treating the whole-frame ratio as a speedup over the lighting pass. The engine schedules its own work, so we leave the offscreen FPS cell empty.

## What the images show

We inspected the same view at 0, 2, 14, 27, 42 and 55 seconds. A separate offline DXR render holds each pose for 512 samples per pixel, with eight light candidates and one diffuse bounce. It provides a reference for that tracer's lighting model. Its rendering time is excluded.

[Inspect the three highlighted poses across five renderers ↗](https://therealshulgin.github.io/Etiennes/#motion-compare)

| Etienne's | DXR + RR Native | DXR · 512 spp |
| :---: | :---: | :---: |
| [![Dark opening, chin and torso at 0 s, Etienne's](docs/motion/etiennes-00.png)](docs/motion/etiennes-00.png) | [![Dark opening, chin and torso at 0 s, DXR + RR Native](docs/motion/native-00.png)](docs/motion/native-00.png) | [![Dark opening, chin and torso at 0 s, DXR · 512 spp](docs/motion/reference-00.png)](docs/motion/reference-00.png) |
| [![Bright wave, shoulder and arm at 27 s, Etienne's](docs/motion/etiennes-27.png)](docs/motion/etiennes-27.png) | [![Bright wave, shoulder and arm at 27 s, DXR + RR Native](docs/motion/native-27.png)](docs/motion/native-27.png) | [![Bright wave, shoulder and arm at 27 s, DXR · 512 spp](docs/motion/reference-27.png)](docs/motion/reference-27.png) |
| [![Fingers casting a shadow on the hip at 42 s, Etienne's](docs/motion/etiennes-42.png)](docs/motion/etiennes-42.png) | [![Fingers casting a shadow on the hip at 42 s, DXR + RR Native](docs/motion/native-42.png)](docs/motion/native-42.png) | [![Fingers casting a shadow on the hip at 42 s, DXR · 512 spp](docs/motion/reference-42.png)](docs/motion/reference-42.png) |

The rows show 0, 27 and 42 seconds in order. Each crop is 704 × 576 pixels with its top left at (1192, 656) for the first two rows and (1184, 996) for the last, measured from the top left of each 4K image. Each RGB value was checked against the source PNG before publication. The offline audit verifies the exported files against the [crop manifest](docs/motion/captures.csv). [RR Quality and MegaLights crops](README.md#quality)

- **Opening.** Etienne's keeps a clear silhouette but deepens the shadows under the chin and across the chest relative to the offline reference.
- **Bright wave at 27 seconds.** The foreground figure shows more contrast under the arm. The wall and floor differ substantially in the Unreal version. Thin wires and diagonal floor joints can break into steps or dots in Etienne's.
- **Hand at 42 seconds.** The individual finger shadows are easy to distinguish on the hip in Etienne's. RR Quality softens the hand and its shadow.

These six stills show differences in detail and shading. Assessing shimmer and temporal reconstruction needs synchronized moving footage. The separate 4K60 film uses a different view and stationary figures. Its counter uses a separate three-frame-in-flight run. The renderer completed 3,600 frames at 285.80 FPS offscreen before encoding. The counter shows a rolling 60-frame rate, using the first complete window throughout the first second.

## Recheck the numbers

Run `python -B benchmarks/motion_audit.py` from the repository root with Python 3.11 or later. This checks the three CSV hashes, frame order, timings and 28 summary rows. It also recomputes the pose comparisons and frame budgets. The tables contain numerical timing data only. The experimental renderer and the original workstation logs are separate from this checkout. The [released viewer](src/Champ12/Prism/) and [Study 03](REPORT.md) cover the fixed gallery.

Each configuration starts a new process and uses 96 history poses. Simulation advances by 1/60 s per frame. The 84 trials cover 60,480 measured GPU intervals. The first table uses the median of three trial medians and the median of three nearest-rank 95th percentiles. GPU-equivalent FPS is 1,000 divided by the unrounded median in milliseconds. Offscreen FPS uses elapsed performance-counter ticks through final GPU completion, one frame in flight, then the median of three rates. Startup, image readback, encoding, HUD and presentation are excluded.

The frame table contains one row per trial and pose, with GPU durations in nanoseconds. The last two columns contain RR intervals included in their respective totals. UE timings use the measured RHI slots. Separate profiler diagnostics in the trial table are per-run medians and may have pipeline latency.

### Conditions and exceptions

The workstation used an RTX 4090 with driver 621.01, a Ryzen 9 7950X, Windows 11 Pro build 26200, hardware GPU scheduling and a 450 W power limit. Engine blocks ran sequentially. DXR reached 84.41 °C and the software power-limit counter advanced by 145.77 seconds. Thermal slowdown counters did not advance. Background processes and changes in boost clocks may affect small differences.

An Unreal CSV reader initially counted a repeated header as a frame. The full campaign restarted after the reader was corrected. A later UE grid overflow required repeating the Unreal block with `r.Forward.MaxCulledLightsPerCell` raised from 32 to 128. This increases the grid's memory budget and may affect timing. All 28 replacement logs were free of overflow warnings. The rejected runs are archived separately. All three RR Quality trials at 256 lights remain included despite a **6.11% spread** in trial medians. That condition needs a repeat before interpreting small differences.
