# Etienne's

**Thousands of light sources at near-zero cost**

[**Benchmarks**](benchmarks/) · [Compare shadows](#quality) · [Project page ↗](https://therealshulgin.github.io/Etiennes/) · [Film with sound](https://therealshulgin.github.io/Etiennes/#film) · [Download 4K60](https://github.com/therealshulgin/Etiennes/releases/download/defile/Etiennes-Defile-4K60.mp4) · [**Quick start**](src/README.md#quick-start) · [**Roadmap**](ROADMAP.md)

<a href="https://therealshulgin.github.io/Etiennes/studio/defile-silent.mp4">
  <picture>
    <source media="(prefers-reduced-motion: no-preference)" type="image/avif" srcset="docs/studio/defile-preview.avif">
    <img src="docs/studio/motion-poster.jpg" width="100%" alt="Play Défilé without sound. A wave of 4,096 lights moves over seventeen figures for 60 seconds.">
  </picture>
</a>

*Défilé · Hybrid + Tube · [Play without sound](https://therealshulgin.github.io/Etiennes/studio/defile-silent.mp4). The film keeps all seventeen figures still. Its counter tracks a separate offscreen run with three frames in flight (285.8 FPS overall).*

## Moving figures · 4,096 animated lights · RTX 4090

Etienne's rendered the moving gallery at **native 4K in 3.322 ms** of median GPU time. The renderer completed **261.1 frames per second offscreen**. Even the slowest of the 10,800 measured GPU frames took **6.353 ms**, within the 6.944 ms budget at 144 Hz.

| Study 04 · 60 seconds · 4K output | Input | Median GPU ms | P95 ms | GPU-equiv. FPS | Offscreen FPS |
| --- | ---: | ---: | ---: | ---: | ---: |
| **Etienne's · Hybrid + Tube** | **2160p** | **3.322** | **4.729** | **301.0** | **261.1** |
| Path tracing + NVIDIA DLSS RR Native | 2160p | 9.699 | 11.575 | 103.1 | 89.5 |
| Path tracing + NVIDIA DLSS RR Quality | 1440p | 4.564 | 6.360 | 219.1 | 168.0 |
| UE 5.8.2 · RHI frame with MegaLights | 2160p | 10.183 | 15.378 | 98.2 | — |

On this scene, Etienne's used **65.7% less median GPU time** than our DXR path tracer with NVIDIA Ray Reconstruction at native 4K and **27.2% less** than the same tracer in Quality mode. Unreal's figure covers a full engine GPU frame. Its MegaLights pass alone measured 3.149 ms. The renderers use different shading and visibility models, and the images differ.

**How much do additional lights cost?** In a separate four-second test, increasing the active lamp count from 128 to 4,096 added **0.415 ms** to Etienne's median GPU time. All runs used the same grid with space for 4,096 lamps. Activating the last 2,048 added 0.082 ms.

The moving build is experimental. The [public viewer](src/Champ12/Prism/) reproduces Study 03. [Study 04 methodology and image findings](MOTION.md) · [All 28 results](docs/data/motion4090/summary.csv) · [Check the numbers](benchmarks/motion_audit.py)

## Quality?

**42 seconds · Finger shadows.** Look at the gaps between the fingers in the shadow on the hip. Each crop shows the same 704 × 576 region of the 4K frame. Click a crop to inspect it at full size.

| Etienne's | DXR + RR Quality | UE 5.8.2 · MegaLights |
| :---: | :---: | :---: |
| [![Fingers casting a shadow on the hip at 42 s, Etienne's](docs/motion/etiennes-42.png)](docs/motion/etiennes-42.png) | [![Fingers casting a shadow on the hip at 42 s, DXR + RR Quality](docs/motion/quality-42.png)](docs/motion/quality-42.png) | [![Fingers casting a shadow on the hip at 42 s, UE 5.8.2 · MegaLights](docs/motion/megalights-42.png)](docs/motion/megalights-42.png) |

**0 and 27 seconds · From shadow to full light.** Compare the underside of the chin in the first row and the shoulder in the second. Etienne's casts deeper shadows than the offline DXR reference in parts of both views. Unreal uses a simplified room with different materials and reflections disabled.

| Etienne's | DXR + RR Quality | UE 5.8.2 · MegaLights |
| :---: | :---: | :---: |
| [![Dark opening, chin and torso at 0 s, Etienne's](docs/motion/etiennes-00.png)](docs/motion/etiennes-00.png) | [![Dark opening, chin and torso at 0 s, DXR + RR Quality](docs/motion/quality-00.png)](docs/motion/quality-00.png) | [![Dark opening, chin and torso at 0 s, UE 5.8.2 · MegaLights](docs/motion/megalights-00.png)](docs/motion/megalights-00.png) |
| [![Bright wave, shoulder and arm at 27 s, Etienne's](docs/motion/etiennes-27.png)](docs/motion/etiennes-27.png) | [![Bright wave, shoulder and arm at 27 s, DXR + RR Quality](docs/motion/quality-27.png)](docs/motion/quality-27.png) | [![Bright wave, shoulder and arm at 27 s, UE 5.8.2 · MegaLights](docs/motion/megalights-27.png)](docs/motion/megalights-27.png) |

[Compare all five renders ↗](https://therealshulgin.github.io/Etiennes/#motion-compare) · [Native RR and the 512-sample reference](MOTION.md#what-the-images-show)

All crops come from the moving benchmark with identical coordinates and original RGB values. Six poses were captured. Evaluating flicker requires matched moving footage.

## How it works

In the [released Direct3D 12 demo](src/Champ12/Prism/), **Etienne's renders 4,096 moving lamps with 136 shadow views.** Each lamp keeps its own position, color and brightness, so you can still pick out individual bulbs overhead and in the floor reflection.

Eight accent lights cast their own shadows. The GPU divides the ceiling into **128 blocks of 4 × 8 lamp positions**. Every frame, it [combines the remaining lamps in each block](src/Champ12/Prism/shaders/Field.hlsli#L89-L120) into one virtual light. It sums their red, green and blue intensities and places the light at their brightness-weighted center. As one side of the block brightens, the center shifts toward it.

To shade a point on a mannequin's shoulder, the GPU [checks whether light from each block can reach it](src/Champ12/Prism/shaders/Visibility.hlsli#L117-L154). **One shadow test can cover up to 32 lamps.** That's why doubling the active lamp count from 2,048 to 4,096 leaves the number of shadow views unchanged. If a hand hides only a few lamps in a block, this approximation can merge several distinct shadows into one.

In that version, the camera and mannequins stay still. At startup, the renderer identifies which surfaces appear in the camera view or the floor reflection and which triangles could cast shadows as the eight accent lights move.

The moving prototype also estimates how widely a group's light is spread. This matters when part of the group lights a shoulder while the rest lies behind its surface. At mixed shadow edges it checks four smaller regions. For the strongest individual lights, it models the length of the glowing tube to soften the shadow on the body.

[<img src="docs/studio/desktop-4.png" width="49%" alt="Standard shadows at ten seconds, with visible bands across the figure">](https://therealshulgin.github.io/Etiennes/#studio) [<img src="docs/studio/desktop-20.png" width="49%" alt="Detailed shadows at the same instant, with smoother shading on the torso and wall">](https://therealshulgin.github.io/Etiennes/#studio)

*Standard shadows on the left, detailed shadows on the right. Both crops come from the same 4K view at ten seconds. [Compare the captures ↗](https://therealshulgin.github.io/Etiennes/#studio)*

## Earlier studies

<details>
<summary>Study 03 · Fixed gallery, 4,096 lights and pixel checks</summary>

Study 03 calls the reference build **Studio** and the optimized build **Prism**. At the fixed 24-second pose, the optimization cut median GPU time by **28.16%**. In the separate 60-second lamp animation, Prism completed **796.49 FPS offscreen** with the figures still. The current film uses the newer Hybrid + Tube build.

In this fixed view, doubling the number of lights from 2,048 to 4,096 added **0.0205 ms** to the median GPU time, from 1.1028 to 1.1233 ms. Both settings use the same 136 shadow views.

| 4,096 lights · 4K | Study | Frames | Median ms | P95 ms | GPU-equiv. FPS |
| --- | ---: | ---: | ---: | ---: | ---: |
| Prism · Detail | 03 | 280 | 1.1233 | 1.4653 | 890.21 |
| Studio · Detail | 03 | 280 | 1.5636 | 1.9220 | 639.53 |
| Path tracing + DLSS RR · Quality | 02 · earlier | 280 | 4.4027 | 6.4102 | 227.13 |
| UE 5.8.2 · RHI frame (MegaLights) | 02 · earlier | 140 | 13.1162 | 14.7281 | 76.24 |

Studio and Prism render the same fixed pose with detailed shadows. In the earlier tests, NVIDIA DLSS Ray Reconstruction in Quality mode reconstructed a 4K image from a 1440p input. The Unreal Engine row covers the entire RHI GPU frame, including the MegaLights pass, which can overlap other work.

**GPU-equivalent FPS** divides 1,000 by the median GPU time in milliseconds. Prism completed **723.11 FPS offscreen** in the fixed test with one frame in flight. The moving replay allowed three. These measurements exclude display presentation.

Prism and Studio matched every RGB8 pixel in **5,665 comparisons on each GPU** before encoding. Each device ran 3,600 Cinema frames, 1,920 Classic frames and 145 additional checks. This measures agreement with Studio’s detailed mode. The test does not establish physical accuracy or visual parity with path tracing or Unreal.

The optimization adds **28.51 MiB** of scene data. On the RTX 4090, preparing camera visibility took **25.996 ms** at the median of 16 starts, outside the timed frames. Moving the camera or deforming the figures would require updated visibility data. The [laptop results](REPORT.md) also document thermal limits during those runs.

[Study 03 report](REPORT.md) · [Full timing sweep](docs/data/prism4090/summary.csv) · [Illustrated PDF](https://therealshulgin.github.io/Etiennes/field-notes.pdf)

</details>

## How to

| Goal | Start here |
| --- | --- |
| Run the 60-second gallery | Follow the [Windows quick start](src/README.md#quick-start). Press **F2** for FPS, **H** for shadow quality and **Space** to pause. |
| Render a frame from C | The [C example](src/Champ12/sdk/README.md) saves a 4K PNG of the bundled scene. |
| Use your own lights | See the [integration roadmap](ROADMAP.md#making-it-easy-to-adopt). The current C interface controls the gallery's lights. |
| Verify the measurements | Run `python -B benchmarks/motion_audit.py` for Study 04 or `python -B verify.py` for all studies from the repository root with Python 3.11 or later. Both work offline without a GPU. |
| Inspect the source | Start with the [Direct3D 12 viewer](src/Champ12/Prism/), [Direct3D 11 version](src/Champ/Defile/) or [C interface](src/Champ12/sdk/). The [benchmark guide](benchmarks/) maps each experiment to its data and checks. |
| Reproduce Study 03 | Follow the [full build guide](src/README.md#build-the-gallery-and-repeat-the-controls) and [measurement protocol](REPORT.md). Open [docs/index.html](docs/index.html) to explore the results offline. |

## License

The **source code and scripts** are available under the [MIT License](LICENSE-CODE.md). All rights are reserved for the film, music, images, logos, 3D models and other scene assets. The reports and benchmark data are outside the code license.
