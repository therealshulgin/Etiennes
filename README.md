# Etienne's

**4,096 moving lights. Seventeen figures. One minute in a gallery.**

[**Project page ↗**](https://therealshulgin.github.io/Etiennes/) · [Film with sound](https://therealshulgin.github.io/Etiennes/#film) · [Download 4K60](https://github.com/therealshulgin/Etiennes/releases/download/defile/Etiennes-Defile-4K60.mp4) · [Benchmarks](https://therealshulgin.github.io/Etiennes/#desktop) · [Build guide](src/README.md) · [Field notes · PDF](https://therealshulgin.github.io/Etiennes/field-notes.pdf)

<a href="https://therealshulgin.github.io/Etiennes/studio/defile-silent.mp4">
  <picture>
    <source media="(prefers-reduced-motion: no-preference)" type="image/avif" srcset="docs/studio/defile-preview.avif">
    <img src="docs/studio/prism-4090.jpg" width="100%" alt="Play Défilé without sound. A wave of 4,096 lights moves over seventeen figures for 60 seconds.">
  </picture>
</a>

Etienne's renders this scene at **native 4K in 1.123 ms** of median GPU time on an RTX 4090 at the fixed 24-second pose. Across the moving sequence the renderer completed **796.49 frames per second** offscreen. The counter in the film shows the rolling 60-frame average before encoding.

In our 4K gallery benchmark, Etienne's outperformed the real-time ray tracing configurations we tested, using **11.89% less GPU time than raw DXR path tracing**. In separate tests on the same GPU, DXR with NVIDIA Ray Reconstruction took 4.403 ms and Unreal Engine 5’s MegaLights pass took 6.759 ms. These timings cover different workloads. The optimized renderer matched **every RGB pixel** of the Studio reference across all 3,600 frames.

[Direct3D 12](src/Champ12/Prism/) · [Direct3D 11](src/Champ/Defile/) · [Raw DXR](src/Bench/PT/) · [Technical report](REPORT.md) · [Measurements](docs/data/)

## How it works

A wave of light passes over a row of mannequins. Watch the shoulders, the wall behind them and the reflections on the floor. Eight accent lights cast individual shadows. The other lamps share 128 shadow views.

The camera and the figures stay still. At startup, the renderer finds the surfaces visible to the camera or in the mirrored floor. It also checks each accent light’s entire path to find which triangles could cast a shadow. Adjacent pixels share part of the shadow filtering work.

[<img src="docs/studio/desktop-4.png" width="49%" alt="Standard shadows at ten seconds, with visible bands across the figure">](https://therealshulgin.github.io/Etiennes/#studio) [<img src="docs/studio/desktop-20.png" width="49%" alt="Detailed shadows at the same instant, with smoother shading on the torso and wall">](https://therealshulgin.github.io/Etiennes/#studio)

*Standard shadows on the left, detailed shadows on the right. Both crops come from the same 4K view at ten seconds. [Compare the captures ↗](https://therealshulgin.github.io/Etiennes/#studio)*

## RTX 4090 at 4,096 lights

The benchmark calls the reference build **Studio** and the optimized build **Prism**. The optimization cut median GPU time by **28.16%** at 4,096 lights.

| 4,096 lights · 4K | Study | Frames | Median ms | P95 ms | GPU-equiv. FPS |
| --- | ---: | ---: | ---: | ---: | ---: |
| Prism · Detail | 03 · current | 280 | 1.1233 | 1.4653 | 890.21 |
| Studio · Detail | 03 · current | 280 | 1.5636 | 1.9220 | 639.53 |
| Raw DXR · 1 spp | 03 · current | 280 | 1.2749 | 1.6691 | 784.39 |
| DXR + RR Quality | 02 · earlier | 280 | 4.4027 | 6.4102 | 227.13 |
| UE 5.8.2 · RHI frame (MegaLights) | 02 · earlier | 140 | 13.1162 | 14.7281 | 76.24 |

The first three rows use the same fixed pose. Studio and Prism share the same rendering objective. Raw DXR traces one camera sample and a diffuse bounce without denoising. The earlier tests used NVIDIA Ray Reconstruction from 1440p and a broader Unreal Engine GPU frame with MegaLights. The separate MegaLights pass took 6.759 ms and can overlap other work.

**GPU-equivalent FPS** divides 1,000 by the median GPU time in milliseconds. Prism completed **723.11 FPS offscreen** in the fixed test with one frame in flight. The moving replay allowed three. These measurements exclude display presentation.

<details>
<summary>All seven light counts and the alternating trials</summary>

| Lights | Prism ms | Studio ms | Raw DXR ms | Prism eq. FPS | Studio eq. FPS | DXR eq. FPS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 0.6287 | 1.1336 | 1.1725 | 1,590.49 | 882.17 | 852.89 |
| 128 | 0.9032 | 1.3773 | 1.1837 | 1,107.21 | 726.07 | 844.78 |
| 256 | 0.9518 | 1.3906 | 1.1919 | 1,050.65 | 719.13 | 838.97 |
| 512 | 0.9748 | 1.4120 | 1.2052 | 1,025.80 | 708.21 | 829.70 |
| 1,024 | 1.0199 | 1.4546 | 1.2288 | 980.48 | 687.49 | 813.80 |
| 2,048 | 1.1028 | 1.5421 | 1.2544 | 906.74 | 648.45 | 797.19 |
| 4,096 | 1.1233 | 1.5636 | 1.2749 | 890.21 | 639.53 | 784.39 |

The sweep pooled two 140-frame rounds after 64 warmups each. In a separate alternating test, Prism had the lower median GPU time in 140 of 140 pairs against raw DXR. At 4,096 lights, it led in 20 of 20 pairs on GPU time and 12 of 20 on elapsed host time.

[Full sweep](docs/data/prism4090/summary.csv) · [Paired GPU timings](docs/data/prism4090/cross.csv) · [Host windows](docs/data/pairs4090.csv)

</details>

## Quality?

Prism and Studio matched every RGB8 pixel in **5,665 comparisons on each GPU** before encoding. Each device ran 3,600 Cinema frames, 1,920 Classic frames and 145 additional checks. This measures agreement with Studio’s detailed mode. The test does not establish physical accuracy or visual parity with path tracing or Unreal.

The optimization adds **28.51 MiB** of scene data. On the RTX 4090, preparing camera visibility took **25.996 ms** at the median of 16 starts, outside the timed frames. Moving the camera or deforming the figures would require updated visibility data. The [laptop results](REPORT.md) also document thermal limits during those runs.

## How to

1. Follow the [Windows build guide](src/README.md) to compile the gallery from C++ and HLSL. Launch `Prism/studio/bin/ChampStudio.exe --live --cinema` from `src/Champ12`. Press **F2** for live FPS, **H** for shadow quality and **Space** to pause the wave.
2. Run `python -B verify.py` from the repository root with Python 3.11 or later to check the recorded timings and RGB comparison logs. The offline checks use the standard library and require no GPU.
3. Read the [measurement protocol](REPORT.md) for the controls, queue depths and limits of each comparison. To explore the study offline, open [docs/index.html](docs/index.html) in a browser.

## License

The **source code and scripts** are available under the [MIT License](LICENSE-CODE.md). All rights are reserved for the film, music, images, logos, 3D models and other scene assets. The reports and benchmark data are outside the code license.
