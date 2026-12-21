# Etienne's · Developer guide

## Quick start

Choose one command below in PowerShell from the **repository root**. Each builds only the selected sample. Omit `-Run` to compile without starting the program.

Use Windows x64, Visual Studio or Build Tools with **Desktop development with C++** (MSVC C++20 and C17), and the Windows SDK with DXC. Running either sample requires hardware Direct3D 12, feature level 12_0 and Shader Model 6.0. Prism also requires hardware logic operations. The two samples use the bundled assets and build locally without Python, Unreal Engine or a separate graphics SDK.

### Play the gallery

```powershell
.\tools\quickstart.ps1 -Target Viewer -Run
```

This launches the [Prism viewer](Champ12/Prism/README.md) at 1920 × 1080 with the 60-second Cinema cue. The opening is intentionally dark. Press **F2** for FPS, **Space** to pause, **H** to compare shadows and **Esc** to exit. To replay without rebuilding, run `.\src\Champ12\Prism\studio\bin\ChampStudio.exe --live --cinema --width 1920 --height 1080`.

### Render from C

```powershell
.\tools\quickstart.ps1 -Target CExample -Run
```

The [C example](Champ12/sdk/README.md) builds a DLL and a small host program. It prints the path to a new 3840 × 2160 PNG in `src/Champ12/sdk/demo/`. This sample uses the base renderer's 32-second cycle. Its lighting and timing differ from the Prism viewer.

### Find the relevant code

| What you want to inspect | File or guide |
| --- | --- |
| The path from lamp positions to group colors and centers | [Field.hlsli](Champ12/Prism/shaders/Field.hlsli) |
| Occlusion and direct lighting | [Visibility.hlsli](Champ12/Prism/shaders/Visibility.hlsli) |
| The Direct3D 12 renderer and command recording | [renderer.cpp](Champ12/Prism/renderer.cpp) |
| Calling the bundled scene from a host program | [C interface](Champ12/sdk/champ.h) and [sample](Champ12/sdk/example.c) |
| Adding support for an external scene | [Roadmap](../ROADMAP.md) |
| Building the comparison tools | [Full instructions below](#build-the-gallery-and-repeat-the-controls) |

If a build cannot find `dxc.exe`, install the Windows SDK with DXC or put its x64 tools on PATH. If a viewer cannot load its resources, rerun the [quick start script](../tools/quickstart.ps1) and keep each executable beside its own shaders and scene files.

## Build the gallery and repeat the controls

The measured gallery uses a fixed camera, a mirror floor and 17 static figures. The lights move vertically. Eight accent lights have separate projections. Other emitters share 128 views. Studio and Prism render detailed shadows with the same filtering. Prism also prepares visibility lists for this camera and the bounded light paths. A moving camera or deforming mesh would require fresh visibility data.

### Inspect the recorded results offline

Run `python -B verify.py` from the repository root with Python 3.11 or later. This checks the recorded counters and comparison reports using the standard library. See the [fixed gallery](../REPORT.md) and [moving gallery](../MOTION.md) reports for what each timer includes. Use `python -B benchmarks/motion_audit.py` to check only the moving study. The source below builds the fixed gallery. No GPU or engine SDK is required to verify the tables.

### Build on Windows x64

Use Visual Studio C++ x64 tools, the Windows SDK with DXC (10.0.26100.0 for the native PT script), Python 3.11+ and NumPy for scene verification. The optional gallery capture checker uses Pillow. From the repository root, run these PowerShell commands one at a time. Stop on any failure.

```powershell
python -B src/Bench/scene/verify.py
Set-Location -LiteralPath src/Champ12
.\build.ps1 -Legacy
.\studio\build.ps1
.\film\build.ps1
New-Item -ItemType Directory -Force -Path .\Prism\bin | Out-Null
Copy-Item -Path '.\bin\pose*.bin', '.\bin\ombre*.bin', '.\bin\placement.txt', '.\bin\Defile.wav' -Destination .\Prism\bin
.\Prism\shaders\build-shaders.ps1
.\Prism\studio\build.ps1
.\Prism\film\build.ps1
.\optStudy\exact\build.ps1
.\optStudy\matrixcheck\build.ps1
..\Bench\PT\compile.ps1
.\optStudy\paired\build.ps1
```

Keep the following working directory at **src/Champ12**. The first build includes the original Direct3D 11 scene through the matched benchmark bridge. The [DX11 demo](Champ/Defile/) also has a standalone MinGW-w64 build. [Prism’s build guide](Champ12/Prism/BUILD.md) covers the separate shader directories and RGB tests. Never mix shaders from different builds.

### Validate the build before rendering

```powershell
.\optStudy\exact\Exact.exe --check
.\optStudy\matrixcheck\MatrixCheck.exe --check
.\optStudy\paired\Paired.exe --check --studio
.\optStudy\paired\Paired.exe --check --control-dir ..\Bench\PT
python -B optStudy/race.py check
python -B optStudy/race.py plan
```

For the 60-second wave, run `.\Prism\studio\bin\ChampStudio.exe --live --cinema`. F2 toggles FPS, H switches shadow modes, L switches the lighting cue and Esc closes the viewer. Close the viewer before benchmarking.

### Measure the 60-second replay

These commands reproduce the earlier Study 03 Prism recording. The [Study 04 film](../MOTION.md#what-the-images-show) uses a separate experimental renderer.

Run the following command from `src/Champ12` to time all 3,600 poses at 3840 × 2160 without encoding. The native exporter’s `--preview` flag permits other supported GPUs at the same resolution. Use a fresh CSV path.

```powershell
.\Prism\studio\bin\Film.exe --features 52 --measure replay.csv --preview
```

For the 4K60 film with the counter and score, install the [export dependencies](Champ12/film/README.md). On an RTX 4090 run `python -B film/make.py cinematic --exe Prism/studio/bin/Film.exe --out measurements/film`. The explicit executable selects Prism. The Python wrapper defaults to Studio and its own preview mode uses a short, lower-resolution clip.

### Repeat the native 4K measurements

The sweep needs an NVIDIA GPU with DXR and the NVIDIA driver tools. Use the exact reported adapter name in place of the desktop example. Start each campaign in a fresh checkout. The paired test reuses completed CSV files in `measurements/cross` independently of the sweep’s `--out` setting. Record power profile, driver, temperatures and background activity.

```powershell
python -B optStudy/race.py run --gpu "NVIDIA GeForce RTX 4090" --out measurements/race
python -B optStudy/race.py audit --out measurements/race
python -B optStudy/cross.py run
.\optStudy\matrixcheck\MatrixCheck.exe --stills --csv stills.csv
.\optStudy\matrixcheck\MatrixCheck.exe --dense --csv classic.csv
.\optStudy\exact\Exact.exe --csv cinema.csv
```

The three image commands compare 145 settings and poses, 1,920 Classic frames and 3,600 Cinema frames. Only compare Studio with Prism within a single device. The rendering paths used by DXR and Unreal differ.

### Reproduction boundaries

- The recorded sweep ran the raw mode of a dual-purpose executable named `PT-RR.exe`. The local launcher selects `PT.exe` compiled from the included native DXR source. Both use a single camera sample, one diffuse bounce, no accumulation and no reconstruction. Output hashes and speeds can differ across tools and hardware.
- The frozen mesh and lamp table in [Bench/scene](Bench/scene/) match the recorded input hashes. The geometry is a Wavefront OBJ file. Its extension is also used for compiler output, so the repository explicitly keeps this one OBJ.
- The reconstruction and UE 5.8.2 measurements are historical controls. The data are included. Their external SDKs, engine projects and runtime libraries are outside this source tree.
- The comparison concerns this gallery. Initialization, presentation, game simulation and video encoding fall outside the quoted GPU intervals. The two NVIDIA cards were tested in different thermal conditions.
