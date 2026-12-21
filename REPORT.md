# Etienne's

**A real-time lighting method for thousands of moving lamps** · Field notes 03

Etienne's is a real-time lighting method. Studio and Prism are the two versions compared here. In the Défilé gallery, eight lights cast individual shadows. The remaining lamps share 128 shadow views.

[Interactive comparison](https://therealshulgin.github.io/Etiennes/) · [Illustrated PDF](https://therealshulgin.github.io/Etiennes/field-notes.pdf) · [Reader’s guide](README.md) · [Desktop RTX 4090](https://therealshulgin.github.io/Etiennes/#desktop) · [Watch the 60-second film](https://therealshulgin.github.io/Etiennes/#film)

## RTX 4090 / 4,096 lights at 4K

**With 4,096 lights at native 4K, Etienne's took 1.123 ms on the RTX 4090. That’s 28.16% less median GPU time than the reference build and 11.89% less than raw path tracing in this gallery.**

| 4,096 lights · 4K | Study | Frames | Median ms | P95 ms | GPU-equiv. FPS |
| --- | ---: | ---: | ---: | ---: | ---: |
| Prism · Detail | 03 · current | 280 | 1.1233 | 1.4653 | 890.21 |
| Studio · Detail | 03 · current | 280 | 1.5636 | 1.9220 | 639.53 |
| Raw DXR · 1 spp | 03 · current | 280 | 1.2749 | 1.6691 | 784.39 |
| DXR + RR Quality | 02 · earlier | 280 | 4.4027 | 6.4102 | 227.13 |
| UE 5.8.2 · RHI frame | 02 · earlier | 140 | 13.1162 | 14.7281 | 76.24 |

The first three rows time the current offscreen renderers at the fixed 24-second pose. The last two come from Study 02 on the same RTX 4090. NVIDIA Ray Reconstruction (RR) Quality takes a 2,560 × 1,440 input to 4K. Unreal’s timer covers its entire RHI GPU frame with MegaLights. That wider interval includes work beyond lighting.

Prism optimizes the detailed shadows in Champ Studio. The fixed test uses Detail at 24 seconds with one frame in flight and mask 20. The new DXR run traces one sample per pixel at native 4K with one diffuse bounce. It uses a frozen scene and raw frames without accumulation or denoising. Materials, visibility and light transport differ from Champ. Timing alone cannot establish equivalent image quality.

GPU-equivalent FPS is 1,000 divided by the unrounded median GPU time in milliseconds. P95 gives the GPU time at the 95th percentile, using nearest rank.

[Current timings](docs/data/prism4090/summary.csv) · [Earlier engine results](docs/data/desktop/Engine/engine-conditions.csv)

## RTX 4090 / Seven light counts

| Lights | Prism ms | Studio ms | Raw DXR ms | Prism eq. FPS | Studio eq. FPS | DXR eq. FPS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 0.6287 | 1.1336 | 1.1725 | 1,590.49 | 882.17 | 852.89 |
| 128 | 0.9032 | 1.3773 | 1.1837 | 1,107.21 | 726.07 | 844.78 |
| 256 | 0.9518 | 1.3906 | 1.1919 | 1,050.65 | 719.13 | 838.97 |
| 512 | 0.9748 | 1.4120 | 1.2052 | 1,025.80 | 708.21 | 829.70 |
| 1,024 | 1.0199 | 1.4546 | 1.2288 | 980.48 | 687.49 | 813.80 |
| 2,048 | 1.1028 | 1.5421 | 1.2544 | 906.74 | 648.45 | 797.19 |
| 4,096 | 1.1233 | 1.5636 | 1.2749 | 890.21 | 639.53 | 784.39 |

The time columns show median GPU milliseconds. The second round reverses the order of the first. Each run has 64 warm-up frames and 140 recorded frames. Each result pools 280 measurements. Clock speeds, thermal limits and background work can affect the two rounds.

## RTX 4090 / Alternating trials

**Prism had the lower median GPU time in 140 of 140 pairs against raw DXR across the seven lamp counts.** The alternating runs used the same camera and one frame in flight. They share the desktop session with the longer sweep. Pauses and block length differ, so the two timing sets remain separate. Sensors reported no thermal slowdown at the paired run boundaries.

| Lights | Prism ms | PT ms | Prism eq. FPS | PT eq. FPS | Prism GPU wins | Paired PT / Prism |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 0.6645 | 1.2390 | 1,504.79 | 807.08 | 20 / 20 | 1.863× |
| 128 | 0.9523 | 1.2488 | 1,050.07 | 800.79 | 20 / 20 | 1.309× |
| 256 | 1.0056 | 1.2554 | 994.48 | 796.54 | 20 / 20 | 1.248× |
| 512 | 1.0332 | 1.2728 | 967.85 | 785.65 | 20 / 20 | 1.231× |
| 1,024 | 1.0793 | 1.2892 | 926.53 | 775.67 | 20 / 20 | 1.194× |
| 2,048 | 1.1715 | 1.3148 | 853.64 | 760.56 | 20 / 20 | 1.123× |
| 4,096 | 1.1950 | 1.3353 | 836.81 | 748.90 | 20 / 20 | 1.119× |

The time columns give medians over 280 frames per method. Prism wins a pair when its 14-frame median is lower. The last column takes the median of 20 ratios, each computed as PT time divided by Prism time within one pair. Values above 1 favour Prism.

**GPU time and host throughput.** At 4,096 lights Prism led raw PT in 20/20 pairs on median GPU time and 12/20 on elapsed host time. Across the timed blocks Prism completed 674.93 FPS and raw PT completed 619.99 FPS. These batch rates include CPU submission and waits. They exclude gaps between blocks. The fixed sweep and full replay use separate timing windows.

In a separate set of pairs at 4,096 lights, Prism took 1.1971 ms and Studio took 1.6640 ms at the median. Prism led in 20 of 20 pairs. The median Studio / Prism ratio was 1.389×. This test compares two implementations of the same lighting model.

Each method ran 64 warm-ups. Then each pair timed 14 frames per method. With Prism as A and the comparison renderer as B, the order repeated AB, BA, BA, AB with a 250 ms rest between pairs. Each method went first ten times. The GPU finished each frame before the next submission.

[Desktop pairs](docs/data/prism4090/cross.csv) · [Desktop paired frames](docs/data/prism4090/cross-frames.csv) · [Paired host rates](docs/data/pairs4090.csv)

## RTX 4090 / Offscreen throughput

**Prism completed 796.49 frames per second offscreen in the full 3,600-frame replay. The shorter Cinema test reached 800.24 FPS. The fixed test reached 723.11 FPS with one frame in flight.**

| Test · 4,096 lights | Depth | Median ms | P95 ms | GPU-equiv. FPS | Queue FPS | Host FPS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Studio · fixed | 1 | 1.5636 | 1.9220 | 639.53 | 537.74 | 537.34 |
| Prism · fixed | 1 | 1.1233 | 1.4653 | 890.21 | 723.83 | 723.11 |
| Raw DXR · fixed | 1 | 1.2749 | 1.6691 | 784.39 | 662.97 | — |
| Studio · Cinema | 3 | 1.5708 | 2.2528 | 636.61 | 580.61 | 579.74 |
| Prism · Cinema | 3 | 1.1284 | 1.6476 | 886.17 | 802.31 | 800.24 |
| Prism · full replay | 3 | 1.1366 | 1.6876 | 879.79 | 796.54 | 796.49 |

Cinema uses mask 52 with 4,096 lamps and up to three frames in flight. Each of two rounds samples the 60-second lighting cycle in 140 evenly spaced steps. The separate replay renders every pose before encoding. Changing the queue depth and lighting together prevents isolating the cost of motion. The film plays at 60 fps.

Queue FPS divides the frame count by the total GPU timestamp span across batches, including gaps within each batch. Host FPS counts completed offscreen frames over elapsed wall time through the final GPU wait. The fixed DXR sweep records no wall clock for the batch. The tests exclude display, game simulation and video encoding.

[Full replay counters](docs/data/prism4090/replay.csv) · [Camera setup](docs/data/setup4090.csv)

[![The moving canopy at 46 seconds, illustrated with the matching Studio still](docs/studio/cinema-46.jpg)](https://therealshulgin.github.io/Etiennes/#film)

The still above illustrates the Study 03 replay. The project page now plays the [Study 04 film](MOTION.md#what-the-images-show), which uses Hybrid + Tube and a separate offscreen counter. The Prism measurements here refer to the earlier recording.

## Studio and Prism / Image checks

**All 5,665 Studio and Prism pairs matched in RGB on each GPU. Each check compares the two builds on the same device. The test excludes path tracing and cross-device comparisons.**

| GPU · 4K | Cinema | Classic | Matrix | Pairs tested | RGB matches | Changed pixels | Max Δ / 255 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| RTX 4090 | 3,600 | 1,920 | 145 | 5,665 | 5,665 | 0 | 0 |
| RTX 3080 Laptop | 3,600 | 1,920 | 145 | 5,665 | 5,665 | 0 | 0 |

The separate image check compares each 8-bit red, green and blue value before encoding. A pixel counts once per pair if any channel changes. Alpha is excluded. These results measure agreement with Studio for the tested frames. Both builds retain grouped shadows, simplified wall casters and approximate indirect light.

### RTX 4090 / Paired GPU times at 4,096 lights

| Pair at 4,096 | Renderer | Median ms | P95 ms | GPU-equiv. FPS |
| --- | ---: | ---: | ---: | ---: |
| Prism / PT | Prism | 1.195 | 1.569 | 836.81 |
| Prism / PT | DXR · 1 spp | 1.335 | 1.843 | 748.90 |
| Prism / Studio | Prism | 1.197 | 1.689 | 835.38 |
| Prism / Studio | Studio | 1.664 | 2.041 | 600.96 |

Each Prism row belongs to its own comparison. The first uses raw DXR as the control and the second uses Studio.

### RTX 4090 / Where the time goes

| Run | Lighting ms | Models ms | Resolve ms | CPU submit ms | Round gap ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Studio · Detail | 0.996 | 0.154 | 0.414 | 0.073 | 0.000 |
| Prism · Detail | 0.664 | 0.080 | 0.380 | 0.073 | 0.002 |
| Studio · Cinema | 1.002 | 0.154 | 0.416 | 0.079 | 0.003 |
| Prism · Cinema | 0.667 | 0.080 | 0.381 | 0.075 | 0.004 |

Lighting includes field preparation and shadows. Models include the reflection. Resolve combines the room, fixtures and reflections. Each pass has its own median, so the values need not sum to the frame median. CPU submission can overlap GPU work. The round gap is the absolute difference between the two GPU medians.

### Study 03 desktop data

[Paired results](docs/data/prism4090/cross.csv) · [Paired frames](docs/data/prism4090/cross-frames.csv) · [Sustained test](docs/data/prism4090/summary.csv) · [Cinema RGB](docs/data/prism4090/exact.csv) · [Full replay](docs/data/prism4090/replay.csv) · [Classic RGB](docs/data/prism4090/classic.csv) · [Still matrix](docs/data/prism4090/matrix.csv) · [Check totals](docs/data/prism4090/proof.json) · [Paired sensors](docs/data/prism4090/cross-sensors.csv) · [Sustained frames](docs/data/prism4090/samples.csv) · [Individual runs](docs/data/prism4090/runs.csv) · [Telemetry](docs/data/prism4090/telemetry.csv)

## RTX 3080 Laptop / Alternating 4K trials

**At 4,096 lights on the RTX 3080 Laptop, Prism recorded a median GPU time of 8.65 ms and raw path tracing took 10.95 ms. Prism had the lower median in 20 of 20 paired trials.**

Prism optimizes the detailed shadows in Champ Studio. The fixed test uses Detail at 24 seconds with one frame in flight and mask 20. The new DXR run traces one sample per pixel at native 4K with one diffuse bounce. It uses a frozen scene and raw frames without accumulation or denoising. Materials, visibility and light transport differ from Champ. Timing alone cannot establish equivalent image quality.

| Lights | Prism ms | PT ms | Prism eq. FPS | PT eq. FPS | Prism GPU wins | Paired PT / Prism |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 3.5860 | 8.8105 | 278.86 | 113.50 | 20 / 20 | 2.457× |
| 128 | 9.1935 | 17.3998 | 108.77 | 57.47 | 20 / 20 | 1.926× |
| 256 | 5.7805 | 9.2923 | 173.00 | 107.62 | 20 / 20 | 1.533× |
| 512 | 5.9699 | 9.3358 | 167.51 | 107.11 | 20 / 20 | 1.509× |
| 1,024 | 9.4029 | 18.0424 | 106.35 | 55.43 | 20 / 20 | 1.861× |
| 2,048 | 10.0649 | 18.3424 | 99.36 | 54.52 | 20 / 20 | 1.796× |
| 4,096 | 8.6538 | 10.9542 | 115.56 | 91.29 | 20 / 20 | 1.317× |

The time columns give medians over 280 frames per method. Prism wins a pair when its 14-frame median is lower. The last column takes the median of 20 ratios, each computed as PT time divided by Prism time within one pair. Values above 1 favour Prism. GPU-equivalent FPS is 1,000 divided by the unrounded median GPU time in milliseconds. P95 gives the GPU time at the 95th percentile, using nearest rank.

> **Thermal conditions.** The laptop used the OEM Silent profile. Sensors showed thermal slowdown before and after the paired runs. Other 3D activity was visible between tests. Alternating the methods limits drift within pairs, but conditions still varied between lamp counts. Read each row independently.

In a separate set of pairs at 4,096 lights, Prism took 11.95 ms and Studio took 17.47 ms at the median. Prism led in 17 of 20 pairs. The median Studio / Prism ratio was 1.480×. This test compares two implementations of the same lighting model.

Each method ran 64 warm-ups. Then each pair timed 14 frames per method. With Prism as A and the comparison renderer as B, the order repeated AB, BA, BA, AB with a 250 ms rest between pairs. Each method went first ten times. The GPU finished each frame before the next submission.

[Paired results](docs/data/prism/cross.csv) · [Paired frames](docs/data/prism/cross-frames.csv)

### GPU frame times at 4,096 lights

| Pair at 4,096 | Renderer | Median ms | P95 ms | GPU-equiv. FPS |
| --- | ---: | ---: | ---: | ---: |
| Prism / PT | Prism | 8.654 | 15.123 | 115.56 |
| Prism / PT | DXR · 1 spp | 10.954 | 28.972 | 91.29 |
| Prism / Studio | Prism | 11.948 | 29.272 | 83.70 |
| Prism / Studio | Studio | 17.469 | 45.899 | 57.24 |

Each Prism row belongs to its own paired run. Scheduling and thermal state can change the times between runs.

## Earlier RTX 4090 session / Study 02

**With 4,096 lights at native 4K, Studio completed 583.43 frames per second offscreen with detailed shadows and 582.21 across the sampled Cinema wave. These results belong to the earlier Study 02 session.**

| Studio at 4,096 | Median ms | P95 ms | GPU-equiv. FPS | Offscreen FPS |
| --- | ---: | ---: | ---: | ---: |
| Standard · 4 | 0.9708 | 1.2974 | 1,030.13 | 967.13 |
| Detail · 20 | 1.5729 | 2.0767 | 635.78 | 583.43 |
| Cinema · 52 | 1.5729 | 2.1873 | 635.78 | 582.21 |

This earlier desktop run used a GeForce RTX 4090, a Ryzen 9 7950X and driver 621.01. Studio allowed three frames in flight. Standard and Detail used the fixed pose at 24 seconds. Cinema sampled the minute in 140 steps per round. Two rounds each followed 64 warm-ups with 140 recorded frames. Offscreen FPS counts completed frames over total wall time, including waits. The separate replay at all 3,600 poses measured 574.11 offscreen FPS, with a median of 1.585 ms per frame. Presentation and encoding fall outside the timer. The film plays at 60 fps.

### Studio at seven light counts

| Lights | Standard ms | Detail ms | Standard FPS | Detail FPS |
| --- | ---: | ---: | ---: | ---: |
| 1 | 0.6328 | 1.0844 | 1,432.63 | 827.73 |
| 128 | 0.6513 | 1.3865 | 1,378.14 | 662.74 |
| 256 | 0.6707 | 1.3978 | 1,357.16 | 657.10 |
| 512 | 0.7014 | 1.4203 | 1,286.55 | 644.66 |
| 1,024 | 0.7649 | 1.4633 | 1,192.59 | 631.02 |
| 2,048 | 0.8909 | 1.5514 | 1,017.75 | 587.50 |
| 4,096 | 0.9708 | 1.5729 | 967.13 | 583.43 |

Both FPS columns measure completed offscreen frames. Times are GPU medians.

### Desktop engine comparison

A separate desktop test used the indexed Champ renderer with standard shadows and one frame in flight. Individual gives each active lamp its own projection. Raw DXR traces one camera sample and a diffuse bounce. RIS resamples eight direct light candidates. NVIDIA Ray Reconstruction (RR) takes 1440p in Quality, 1080p in Performance and 4K in Native. All rows output 4K. The engine series recorded GPU times only.

| Engine test at 4,096 | Frames | Median ms | P95 ms | GPU-equiv. FPS |
| --- | ---: | ---: | ---: | ---: |
| Champ · indexed | 280 | 0.9144 | 0.9748 | 1,093.58 |
| Individual lights | 280 | 12.4815 | 14.4333 | 80.12 |
| DXR · raw PT | 280 | 1.2769 | 1.7162 | 783.13 |
| DXR + RR Quality | 280 | 4.4027 | 6.4102 | 227.13 |
| DXR + RR Performance | 140 | 2.9553 | 4.3069 | 338.38 |
| DXR + RR Native | 140 | 9.3076 | 11.2067 | 107.44 |
| DXR · RIS | 140 | 3.4703 | 4.7022 | 288.16 |
| RIS + RR Quality | 140 | 5.6340 | 7.7425 | 177.49 |
| UE 5.8.2 · RHI frame | 140 | 13.1162 | 14.7281 | 76.24 |

Unreal Engine 5.8.2 measured its complete RHI GPU frame with MegaLights, inline hardware rays, temporal anti-aliasing and full viewport scale. Indirect lighting and reflections were off. The dedicated renderers time narrower workloads. Differences in materials and transport also limit comparisons across rows. The separate MegaLights pass took 6.759 ms and can overlap other work.

[Desktop Studio CSV](docs/data/desktop/Tables/API-STUDIO-pooled.csv) · [Desktop engine CSV](docs/data/desktop/Engine/engine-conditions.csv) · [UE scopes](docs/data/desktop/Engine/engine-profiler.csv) · [Full Studio replay](docs/data/desktop/Cinema/telemetry.csv)

### Rear torso at 512 lights

| Standard | Detail |
| --- | --- |
| ![Standard shadows on the rear figure](docs/studio/desktop-4.png) | ![Detailed shadows on the rear figure](docs/studio/desktop-20.png) |

These native crops come from the same 10-second pose on the 4090. Detail smooths the bands across the rear torso and brings out the cast shadow behind the arm. Fine steps remain along fingers and silhouettes.

### Desktop engine sweep

Each cell gives median GPU milliseconds / GPU-equivalent FPS. Each run recorded 140 frames. At 4,096 lights, Champ, Individual, raw PT and RR Quality pooled two runs.

| Lights | Champ indexed | Raw PT | RR Quality | UE RHI frame |
| --- | ---: | ---: | ---: | ---: |
| 1 | 0.632 / 1,582.76 | 1.176 / 850.66 | 4.346 / 230.08 | 4.781 / 209.15 |
| 128 | 0.646 / 1,547.64 | 1.251 / 799.15 | 4.300 / 232.57 | 6.796 / 147.15 |
| 256 | 0.714 / 1,401.09 | 1.258 / 794.60 | 4.333 / 230.81 | 7.078 / 141.28 |
| 512 | 0.697 / 1,434.01 | 1.208 / 827.60 | 4.525 / 221.02 | 7.478 / 133.72 |
| 1,024 | 0.756 / 1,323.26 | 1.290 / 775.05 | 4.348 / 230.00 | 8.230 / 121.50 |
| 2,048 | 0.887 / 1,127.77 | 1.258 / 794.60 | 4.348 / 229.97 | 10.144 / 98.58 |
| 4,096 | 0.914 / 1,093.58 | 1.277 / 783.13 | 4.403 / 227.13 | 13.116 / 76.24 |

## RTX 3080 Laptop / Sustained test

> **Thermal warning.** The 46-batch laptop run was heavily confounded by thermal slowdown and changing load. At 4,096 lights raw PT took 40.45 ms in that run, 10.95 ms in the paired test and 9.14 ms in Study 02. The 40.45 ms result cannot be transferred to another session or used to estimate a general speed advantage.

The second round reverses the order of the first. Each run has 64 warm-up frames and 140 recorded frames. Each result pools 280 measurements. Clock speeds, thermal limits and background work can affect the two rounds. Cinema uses mask 52 with 4,096 lamps and up to three frames in flight. Each of two rounds samples the 60-second lighting cycle in 140 evenly spaced steps. The separate replay renders every pose before encoding. Changing the queue depth and lighting together prevents isolating the cost of motion. The film plays at 60 fps. The laptop’s independent Prism replay reached 115.16 offscreen FPS.

| Renderer | Median ms | P95 ms | GPU-equiv. FPS | Queue FPS | Offscreen FPS |
| --- | ---: | ---: | ---: | ---: | ---: |
| Studio | 14.636 | 49.185 | 68.32 | 45.14 | 45.13 |
| Prism | 10.905 | 11.351 | 91.70 | 98.97 | 98.90 |

Queue FPS divides the frame count by the total GPU timestamp span across batches, including gaps within each batch. Host FPS counts completed offscreen frames over elapsed wall time through the final GPU wait. The fixed DXR sweep records no wall clock for the batch. The tests exclude display, game simulation and video encoding.

[![Studio Cinema in the middle of the wave](docs/studio/cinema-30.jpg)](https://therealshulgin.github.io/Etiennes/#cinema)

*Studio preview from Study 02 at 30 seconds. [View the original captures](https://therealshulgin.github.io/Etiennes/#compare) or [compare the shadows](https://therealshulgin.github.io/Etiennes/#studio).*

## Image checks by sequence

We checked Studio and Prism at the 60 fps film cadence over the full minute and over the complete 32-second Classic cycle. The matrix adds 93 sampled poses and 52 settings changes.

### RTX 4090

| 4K test | Pairs | RGB matches | Pairs changed | Pixels changed | Max Δ / 255 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Cinema | 3,600 | 3,600 | 0 | 0 | 0 |
| Classic | 1,920 | 1,920 | 0 | 0 | 0 |
| Still matrix | 145 | 145 | 0 | 0 | 0 |

### RTX 3080 Laptop

| 4K test | Pairs | RGB matches | Pairs changed | Pixels changed | Max Δ / 255 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Cinema | 3,600 | 3,600 | 0 | 0 | 0 |
| Classic | 1,920 | 1,920 | 0 | 0 | 0 |
| Still matrix | 145 | 145 | 0 | 0 | 0 |

## Sustained laptop timings at 4,096 lights

The fixed scene used one frame in flight. These figures belong to the thermally affected 46-batch run.

| Renderer | Median ms | P95 ms | GPU-equiv. FPS | Queue FPS | Offscreen FPS |
| --- | ---: | ---: | ---: | ---: | ---: |
| Studio | 14.963 | 47.007 | 66.83 | 43.24 | 43.23 |
| Prism | 11.098 | 15.632 | 90.11 | 78.96 | 78.85 |
| DXR · 1 spp | 40.455 | 97.591 | 24.72 | 20.89 | — |

The following breakdown includes the moving Cinema test at depth three.

| Run | Lighting ms | Models ms | Resolve ms | CPU submit ms | Round gap ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Studio · Detail | 10.758 | 0.623 | 3.890 | 0.525 | 0.282 |
| Prism · Detail | 6.385 | 0.268 | 3.573 | 0.484 | 0.497 |
| Studio · Cinema | 10.484 | 0.624 | 3.483 | 0.549 | 0.569 |
| Prism · Cinema | 4.363 | 0.268 | 2.740 | 0.582 | 0.961 |

Lighting includes field preparation and shadows. Models include the reflection. Resolve combines the room, fixtures and reflections. Each pass has its own median, so the values need not sum to the frame median. CPU submission can overlap GPU work. The round gap is the absolute difference between the two GPU medians.

## How Prism works

**Cull shadow casters.** Each of the eight accent lights moves up and down along a known path. Prism bounds the whole path and drops triangles that cannot affect a projection. The remaining lists use 16-bit indices within each draw. A figure outside the camera can still cast a shadow.

**Light visible vertices.** A depth test at startup finds the triangles visible to the fixed camera and its reflection. Prism keeps two draw lists in the original order and combines their vertices into one lighting list. It also skips floor regions beyond the view while retaining samples for indirect light.

**Share filter work.** Each 8 × 8 tile shares 96 horizontal sums for the 5 × 5 shadow filter. Combining those rows vertically keeps the integer weights for all eight lights. A fully filtered tile uses 480 mask reads in place of 1,600. Actual savings depend on how much of the tile needs shadows.

At 4K the renderer reports 172.68 MiB of resource payload for Studio and 201.19 MiB for Prism (+28.51 MiB). This counts the data in the buffers and images. Heap alignment, temporary setup resources and driver allocations fall outside this figure. The corresponding increase in default GPU heap allocation was 28.56 MiB. These two measures overlap.

Preparing camera visibility took a median 25.996 ms over 16 RTX 4090 starts. The frame timings exclude that work. [Camera setup measurements](docs/data/setup4090.csv)

Startup builds the lists and reads the camera visibility map back once. Timed frames exclude this work. Changing the camera, geometry, resolution or light paths can require new lists. The Prism tests cover one gallery on two GPUs.

### Study 03 laptop data

[Paired results](docs/data/prism/cross.csv) · [Paired frames](docs/data/prism/cross-frames.csv) · [Sustained test](docs/data/prism/summary.csv) · [Cinema RGB](docs/data/prism/exact.csv) · [Full replay](docs/data/prism/replay.csv) · [Classic RGB](docs/data/prism/classic.csv) · [Still matrix](docs/data/prism/matrix.csv) · [Check totals](docs/data/prism/proof.json) · [Paired sensors](docs/data/prism/cross-sensors.csv) · [Sustained frames](docs/data/prism/samples.csv) · [Individual runs](docs/data/prism/runs.csv) · [Telemetry](docs/data/prism/telemetry.csv)

## Verify the combined measurements

From the extracted report folder, run `python -B verify.py` with Python 3.11 or later. The standard-library verifier checks recorded counters, summaries and image comparison records. It reads the pre-encoding checks without rendering the frames again.

[Main verifier](verify.py) · [Prism checks](benchmarks/prism_audit.py) · [Desktop checks](benchmarks/desktop_audit.py) · [Desktop table inventory](docs/data/desktop/sha256.txt)

---

# Study 02 / Earlier laptop session

The following results come from the earlier session. The main comparison uses standard shadows. Studio has its own detailed shadow measurements below. The interactive viewer keeps the [original comparisons](https://therealshulgin.github.io/Etiennes/#study02) together.

## 4K comparison at 4,096 lights

| Renderer | Median GPU ms | P95 ms | GPU-equiv. FPS | Offscreen FPS, depth 3 | Moving lights FPS, depth 3 |
| --- | ---: | ---: | ---: | ---: | ---: |
| DX11 | 7.83 | 8.90 | 127.64 | 124.82 | 117.53 |
| DX12 baseline | 6.87 | 7.40 | 145.56 | 143.96 | 140.88 |
| DX12 optimized | 5.20 | 5.72 | 192.46 | 190.74 | 190.49 |

At native 4K with 4,096 lamps, Champ took **7.83 ms** on DX11, **6.87 ms** after the DX12 port and **5.20 ms** after indexing the visible lamp rows. That is a **33.7%** drop in median GPU time compared with DX11 in this session. With three frames in flight, the optimized renderer completed **190.74 frames per second offscreen**. The cameras and poses were fixed for the headline test.

GPU times and their reciprocals come from a single frame in flight. The last two columns measure throughput with up to three submissions outstanding. A clock on the CPU counts every elapsed second, including waits and draining the queue. The moving-light run advances the 32-second ceiling animation by 32/140 seconds per frame. Each pass covers a complete cycle in 140 evenly spaced poses, independent of display refresh. No interpolation or frame generation is involved.

### Study 02 DXR, Ray Reconstruction and MegaLights runs

| Follow-up run | Frames | Median GPU ms | P95 ms | GPU-equiv. FPS |
| --- | ---: | ---: | ---: | ---: |
| DXR path tracing, 1 spp | 140 | 9.14 | 10.21 | 109.44 |
| DXR + NVIDIA RR Quality | 140 | 43.13 | 46.83 | 23.18 |
| UE 5.8.2 MegaLights, engine frame | 140 | 66.67 | 76.32 | 15.00 |

These [follow-up runs](docs/data/context.csv) used the same NVIDIA GeForce RTX 3080 Laptop GPU and driver 621.24. Each had 64 warm-up frames and 140 recorded frames at 4,096 lights. The DXR rows time a dedicated renderer. Unreal measures the full engine GPU frame. Different timing boundaries, materials and light transport rule out a direct speedup claim. All three FPS values are GPU equivalents.

Our DXR 1.1 tracer took one sample per pixel with one diffuse bounce. It traced at 3,840 × 2,160 for the raw run and at 2,560 × 1,440 for NVIDIA Ray Reconstruction (RR) Quality. The latter reconstructed a 4K output. NGX reported 204 successful evaluations, including warm-up. The median reconstruction pass took 38.21 ms. These measurements describe this integration and its workload.

Unreal Engine 5.8.2 ran at 100% viewport scale with temporal anti-aliasing. Hardware ray tracing sampled 4,096 shadow-casting point lights with four samples per reduced location on a 2 × 2 downsampled grid. Global illumination and reflections were off. The table uses the engine’s RHI frame history. Its 10 MHz clock produced 140 valid samples with zero disjoint events.

Unreal’s separate CSV profiler recorded medians of 42.82 ms for MegaLights and 6.68 ms for LightGrid. The CSV counters and RHI frame history have independent indices. Matching row numbers need not refer to the same rendered frame. The profiler reported zero for both passes on its last row. We retained that row. All 140 full-frame times were positive.

[Follow-up frame counters](docs/data/context-frames.csv) · [Runtime checks and file hashes](docs/data/context-evidence.txt)

### Earlier path tracing and Unreal measurements

| Older session | GPU ms | P95 ms | Eq. FPS |
| --- | ---: | ---: | ---: |
| Champ DX11, previous harness | 12.51 | 17.68 | 79.96 |
| DXR path tracing, 1 spp | 29.38 | 36.94 | 34.04 |
| DXR + NVIDIA RR Quality | 141.12 | 216.91 | 7.09 |
| UE 5.8 MegaLights, engine frame | 129.10 | 228.66 | 7.75 |

These [archived measurements](docs/data/historical.csv) came from an earlier session. The original DX11 harness and system load differed. Even the DX11 timing changed substantially between sessions. We kept each archived sample separate from the new runs. The difference between sessions remains unexplained, particularly for reconstruction. Independent replication would help establish how much these observations vary.

## What the port changed

The original DX11 renderer and its shaders are unchanged. A new DX11 measurement wrapper uses the same C++20 toolchain as the DX12 application. It compiles the original Shader Model 5 code through D3DCompiler. DX12 uses offline DXC compilation to Shader Model 6, graphics and compute pipelines on one direct queue, root constants, reusable descriptor tables and three command allocators. Both renderers use the same positions, proxy meshes, exposure, bounce approximation, reflection and output dimensions. The API, shader compiler and resource binding strategy changed together.

| Renderer | Field ms² | All lighting ms | Models ms | Final pass ms | Full GPU ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| DX11 | — | 2.36 | 0.61 | 4.86 | 7.83 |
| DX12 baseline | 0.01 | 2.37 | 0.62 | 3.87 | 6.87 |
| DX12 optimized | 0.02 | 2.38 | 0.62 | 2.19 | 5.20 |

² Field includes lamp reduction and fixture preparation. It is a subset of lighting. Lighting also contains shadow rendering and the direct-light solve. Stages are timed separately and their medians need not sum to the full-frame median. The port reduced median GPU time by 12.3% in this test. The additional index reduced it by 24.4% relative to the port. Final shading fell from 3.87 to 2.19 ms.

## Why an angular index helps

The camera sees the ceiling directly and through a planar floor reflection. A pixel shader that looks for hanging lights may visit many rows whose lamps could never affect that pixel. We move the rejection test into a compute pass over the light field.

1. For each of 1,024 horizontal directions, project the fixture capsules and their halo bounds onto 32 vertical bins. Include a safety margin for the full horizontal bin width, float rounding and cable coverage.
2. Transpose the bits in shared memory. Each tile now has one 64-bit candidate set for the eye and one for the virtual eye beneath the floor.
3. Intersect the set with the ray’s valid row interval. Visit the remaining rows in their original order, applying the same wire, capsule and bloom equations. Outside the indexed domain, fall back to the full valid interval.

The index changes work in the visible fixture and reflection shader. Both DX12 paths use the same grouping rule and output resolution. Eight accents keep their own projections. The rest of the 64 × 64 lattice shares 128 flux-weighted centres. The direct-light solver can still lose distinct shadows when a thin occluder separates neighbouring lamps. This study covers the grouped Champ renderer. Reciprocal HRC is a separate experiment.

## Does activating another lamp cost anything?

| Active lamps | DX11 ms | Eq. FPS | DX12 ms | Eq. FPS | Optimized ms | Eq. FPS | Final pass ms¹ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 7.84 | 127.62 | 6.92 | 144.55 | 3.59 | 278.78 | 0.58 |
| 128 | 7.83 | 127.69 | 6.91 | 144.69 | 3.68 | 271.95 | 0.67 |
| 256 | 7.83 | 127.66 | 6.92 | 144.53 | 3.78 | 264.58 | 0.77 |
| 512 | 7.83 | 127.72 | 6.90 | 144.85 | 3.94 | 253.52 | 0.94 |
| 1,024 | 7.83 | 127.77 | 6.88 | 145.37 | 4.29 | 233.13 | 1.28 |
| 2,048 | 7.82 | 127.82 | 6.85 | 146.04 | 5.03 | 198.81 | 2.03 |
| 4,096 | 7.83 | 127.64 | 6.87 | 145.56 | 5.20 | 192.46 | 2.19 |

¹ The final pass column is for the optimized renderer. With 128 and 4,096 active records, lighting takes 2.38 and 2.38 ms respectively. The projection budget stays at 136 and each batch reuses the same 64-tile atlas. A denser set of visible fixtures and reflections makes the final pass more expensive. Lamp powers stay fixed, so the room also gets brighter. A fixed number of shadow projections does not make the entire image constant-cost.

## Ten shader configurations

| Test | Mask | Median GPU ms | P95 ms | Eq. FPS | Lighting ms | Final pass ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Baseline | 0 | 6.850 | 6.89 | 146.00 | 2.37 | 3.86 |
| Wave sum | 1 | 6.867 | 6.90 | 145.63 | 2.37 | 3.87 |
| Skip empty projections | 2 | 6.922 | 6.95 | 144.46 | 2.43 | 3.87 |
| Wave + skip | 3 | 6.925 | 6.96 | 144.40 | 2.43 | 3.87 |
| Angular index | 4 | 5.191 | 5.23 | 192.65 | 2.38 | 2.19 |
| Index + wave | 5 | 5.188 | 5.23 | 192.77 | 2.38 | 2.18 |
| Index + skip | 6 | 5.242 | 5.28 | 190.77 | 2.44 | 2.18 |
| Index + wave + skip | 7 | 5.240 | 5.28 | 190.85 | 2.44 | 2.18 |
| Vertical rejection | 8 | 6.550 | 6.58 | 152.68 | 2.37 | 3.55 |
| Vertical + wave + skip | 11 | 6.605 | 6.64 | 151.41 | 2.43 | 3.55 |

Each row uses two independent batches, the second in reverse order. A short exploratory run at 4,096 lights selected mask 4 before the main timings. We kept that selection fixed. The wave path sums 32 weighted cells using wave intrinsics when the group fits in one wave. The skip path rejects inactive projections. The vertical test rejects out-of-range capsules without constructing an index. Very small differences between neighbouring variants are inconclusive. The 512 KiB is reserved in every DX12 mode for live switching. Only indexed variants populate it.

## CPU submission and sustained work

| Renderer | Output | Lights | CPU submit ms | Median GPU ms | Wall ms/frame | Measured FPS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| DX11 | 4K | 128 | 0.59 | 7.84 | 8.15 | 122.67 |
| DX12 baseline | 4K | 128 | 0.66 | 6.90 | 6.97 | 143.37 |
| DX12 optimized | 4K | 128 | 0.58 | 3.68 | 3.79 | 263.63 |
| DX11 | 4K | 4,096 | 0.33 | 7.83 | 8.01 | 124.82 |
| DX12 baseline | 4K | 4,096 | 0.38 | 6.87 | 6.95 | 143.96 |
| DX12 optimized | 4K | 4,096 | 0.37 | 5.19 | 5.24 | 190.74 |
| DX11 | 1080p | 128 | 0.27 | 4.13 | 4.90 | 204.21 |
| DX12 baseline | 1080p | 128 | 0.35 | 4.16 | 4.46 | 224.39 |
| DX12 optimized | 1080p | 128 | 0.25 | 3.15 | 3.29 | 304.06 |
| DX11 | 1080p | 4,096 | 0.44 | 4.13 | 4.77 | 209.75 |
| DX12 baseline | 1080p | 4,096 | 0.49 | 4.12 | 4.17 | 239.77 |
| DX12 optimized | 1080p | 4,096 | 0.65 | 3.55 | 3.93 | 254.44 |

The CPU clock brackets command recording and submission. It includes driver stalls. DX11 explicitly flushes the immediate context and polls completion with a thread yield. DX12 closes and submits a command list and uses fence events. Explicit slot waits are outside the submission interval. Their cost remains in wall throughput. A single-frame wait is especially sensitive to host scheduling, so we use three outstanding frames for the main throughput comparison. CPU submission and GPU execution overlap. Adding their medians would double-count time.

At 4K with 4,096 lights, CPU submission for the optimized path took 0.37 ms at the median. GPU time was 5.19 ms. At 1080p measured throughput was 254.44 FPS. These measurements indicate a GPU bottleneck for the 4K test. They do not predict the CPU cost of a full game.

| Mode | Run 1 ms | Run 2 ms | Run 1 FPS³ | Run 2 FPS³ |
| --- | ---: | ---: | ---: | ---: |
| DX11 | 8.32 | 7.83 | 126.71 | 122.98 |
| DX12 baseline | 6.88 | 6.86 | 143.94 | 143.98 |
| DX12 optimized | 5.21 | 5.19 | 191.53 | 189.96 |

³ GPU times use queue depth one. Actual FPS use queue depth three. We replay the timed cases in reverse order on the second round. The sample includes slow frames. Two rounds cannot establish a confidence interval. [Telemetry](docs/data/telemetry.csv) records the adapter, clocks, reported power and temperature before and after each run. Those snapshots do not explain individual stalls.

## Image checks

The indexed shader matched the baseline DX12 output exactly in **14 of 18** pairs of 4K images. The largest absolute channel difference across those checks was 1 on an 8-bit scale. These tests cover the seven light counts, eight other points on the wave and three changes to the rendering settings.

| Lights | Port RGB RMS | Port max | Port changed % | Index RMS | Index max | Index changed % |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 0.01 | 1.00 | 0.06 | 0.00 | 0.00 | 0.00 |
| 128 | 0.04 | 124.00 | 0.16 | 0.00 | 0.00 | 0.00 |
| 256 | 0.06 | 122.00 | 0.17 | 0.00 | 0.00 | 0.00 |
| 512 | 0.07 | 120.00 | 0.19 | 0.00 | 0.00 | 0.00 |
| 1,024 | 0.08 | 142.00 | 0.21 | 0.00 | 0.00 | 0.00 |
| 2,048 | 0.10 | 140.00 | 0.23 | 0.00 | 0.00 | 0.00 |
| 4,096 | 0.14 | 126.00 | 0.22 | 0.00 | 0.00 | 0.00 |

Port columns compare DX12 baseline to DX11. Index columns compare the optimized DX12 output to DX12 baseline. The port has a 0.1430 RGB RMS difference at 4,096 lights and a maximum channel change of 126. Low global error can coexist with sharp edge changes. RGB RMS pools the three channels across all pixels after tone mapping. Changed percentage counts pixels with at least one changed RGB channel. The [complete table](docs/data/images.csv) also tests shadows disabled, bounce disabled and 4,096 individual projections. The comparisons measure consistency with a specific renderer. They cannot establish physical accuracy or absence of all temporal artefacts.

[Original DX11 PNG](docs/frames/dx11.png) · [Original DX12 PNG](docs/frames/dx12.png) · [Original optimized PNG](docs/frames/fast.png)

## Memory and integration

| Scene allocation at 4K | Bytes |
|---|---:|
| Light records and rank table | 168,192 |
| Reused D16 shadow atlas | 8,388,608 |
| Angular row index | 524,288 |
| Removed vertex copy | 5,957,328 |
| Original DX11 logical payload | 166,762,432 |
| DX12 logical payload, including index | 161,329,344 |
| DX12 default heap allocation estimate | 162,463,744 |

The DX12 vertex buffer serves both indexed drawing and structured reads. The 48 bytes of per-draw parameters move into root constants. The logical payload falls by 5,433,088 bytes. The allocation estimate sums the device’s resource allocation information. Neither measure covers the whole application, driver allocations, shader code, presentation buffers or temporary staging and readback. The light field alone does not represent total VRAM.

The light grid, camera projection and planar reflection are scene-specific. A moving camera would require rebuilding conservative bounds from its pose. A production integration would need engine-owned resource lifetimes, camera transforms, materials, arbitrary emitters and dynamic occluders. Testing against MegaLights inside the same Unreal frame graph remains an open comparison.

## Studio shadows and Cinema

The Studio executable adds a second shadow setting and a 60-second lighting cycle to the indexed DX12 path. The earlier comparison and page 2 of the PDF use the original executable. The measurements below use the Studio executable for every row, including Standard.

| Studio mode | Mask | Median GPU ms | P95 ms | GPU-equiv. FPS | Offscreen FPS |
| --- | ---: | ---: | ---: | ---: | ---: |
| Standard, 24 s | 4 | 5.152 | 5.67 | 194.11 | 190.66 |
| Detail, 24 s | 20 | 10.236 | 11.13 | 97.70 | 96.62 |
| Cinema, full cycle | 52 | 10.254 | 11.16 | 97.52 | 95.31 |

With 4,096 lights at native 4K, Cinema completed **95.31 frames per second offscreen** across the sampled cycle. At the fixed 24-second pose, Detail took **5.084 ms more GPU time** than Standard at the median. These figures come from a [separate Studio study](docs/data/studio.csv) with three frames in flight.

### Shadows on the mannequins

| Detail off | Detail on |
|---|---|
| ![Mannequin shadow with standard maps](docs/studio/body-before.png) | ![Same area with stereographic accent maps](docs/studio/body-after.png) |

These are matching crops of the Cinema opening at 4,096 lights, with masks 36 and 52. Look at the light falling across the figure behind the foreground mannequin. Detail uses the full 496,392 triangles for the eight accent lights. Two batches of four 1,024 × 1,024 views reuse the 8 MiB depth atlas. A stereographic projection leaves more room for distant figures at grazing angles. The remaining 128 grouped maps still use a simplified mesh and 256 × 256 views.

### Shadows on the floor and walls

| Detail off | Detail on |
|---|---|
| ![Standard floor shadows under the feet](docs/studio/floor-before.png) | ![Same floor with output-resolution visibility](docs/studio/floor-after.png) |

The floor crops show Classic at 10 seconds with 512 lights, masks 4 and 20. The renderer projects the full mesh onto the floor and a 21,080-triangle proxy onto the walls. Each accent owns one bit of an R8_UINT pixel. A bitwise OR combines overlapping triangles, so a light contributes at most one occlusion bit at each pixel. A separable 5 × 5 filter uses weights of 1, 4, 6, 4, 1 horizontally and 1, 3, 4, 3, 1 vertically. The filtered shadow follows the current light positions without accumulating prior frames.

A separate band stores eight subpixel coverage bits per pixel for the mannequin silhouettes. The renderer builds it on the first detailed frame and reuses it while the camera and geometry stay fixed. A change to either would require rebuilding coverage. The wall proxy, the grouped lighting and the spatial filter still approximate visibility.

At 4K each Studio mode reserves **181,065,440 bytes** of scene payload (172.68 MiB). The two output-sized bands account for 16,588,800 bytes. A 3 MiB cache holds the grouped contribution for the room, with 1,568 additional bytes of alignment. These allocations remain in place when switching modes. This count excludes the rest of the application and driver memory.

### Cost at the same instant

| Lights | Standard GPU ms | Detail GPU ms | Change in ms | Standard FPS | Detail FPS |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1 | 3.588 | 6.437 | +2.849 | 266.43 | 150.25 |
| 128 | 3.678 | 8.762 | +5.084 | 265.20 | 112.23 |
| 256 | 3.783 | 8.872 | +5.089 | 254.31 | 109.12 |
| 512 | 3.948 | 9.045 | +5.097 | 242.01 | 103.37 |
| 1,024 | 4.297 | 9.388 | +5.091 | 218.54 | 103.13 |
| 2,048 | 5.043 | 10.530 | +5.487 | 191.77 | 93.42 |
| 4,096 | 5.152 | 10.236 | +5.084 | 190.66 | 96.62 |

Both settings use Classic at 24 seconds. Change in ms is the Detail median minus the Standard median. The FPS columns count completed frames divided by elapsed wall time. This comparison includes both the extra shadow work and silhouette filtering.

### The 60-second cycle

| 0 s | 16 s |
|---|---|
| ![Warm light at the start of the loop](docs/studio/cinema-0.jpg) | ![Light rising at 16 seconds](docs/studio/cinema-16.jpg) |
| **30 s** | **46 s** |
| ![Cyan and gold at 30 seconds](docs/studio/cinema-30.jpg) | ![The light recedes at 46 seconds](docs/studio/cinema-46.jpg) |

The gallery opens under a warm key light with a cool rim. The lamps brighten and shift toward cyan and gold, reach the Classic 24-second pose at 30 seconds, then fade back. The two endpoints use the same scene phase. The four previews come from separate 4K captures.

We ran two rounds with 64 warm-ups followed by 140 timed frames per configuration in each round. The second round reversed the order. Each Cinema round stepped through one complete cycle at 60/140 seconds per frame. That step samples the choreography independently of rendering speed. The 15 configurations yielded 4,200 timed frames. GPU-equivalent FPS is 1,000 divided by the unrounded median GPU time in milliseconds. Offscreen FPS includes submission and waits. The live counter counts calls to Present over elapsed time, so display synchronization can affect it.

**F2** toggles the live FPS counter. **L** switches between Cinema and Classic, **H** toggles detailed shadows and **F** switches to fullscreen. **Space** pauses the scene and **F1** shows the controls.

[Studio summary](docs/data/studio.csv) · [Per-run timings](docs/data/studio-runs.csv) · [Frame counters](docs/data/studio-samples.csv) · [Capture hashes and settings](docs/data/studio.json)

## Measurement record

NVIDIA GeForce RTX 3080 Laptop GPU · driver 621.24 · Windows-11-10.0.26300-SP0 · 3,840 × 2,160 native output unless specified.

The application ran 64 warm-ups before each 140-frame batch. The data contain 9,240 main frames, 2,800 shader-test frames and 840 animation frames. A further 22 single-frame image checks are outside the timed totals. Medians use the mean of the two middle observations for even samples. P95 uses nearest rank. Per-frame GPU milliseconds are the timestamp difference multiplied by 1,000 and divided by the recorded queue frequency. Throughput divides completed frames by total wall time across both batches.

[Frame counters](docs/data/samples.csv) · [Individual runs](docs/data/runs.csv) · [Static sweep](docs/data/summary.csv) · [Moving lights](docs/data/motion.csv) · [Shader variants](docs/data/ablation.csv) · [Run manifest](docs/data/run.json) · [Capture hashes](docs/data/captures.csv)
