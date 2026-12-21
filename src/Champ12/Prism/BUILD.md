# Champ Prism | Rebuild and compare

This local source kit contains two Studio renderers and the inputs for the
Défilé gallery. The original Studio is under `Champ12`. Prism lives
under `Champ12/Prism`. Keep `Champ/Defile` beside `Champ12` when extracting.
Start from an empty directory to avoid mixing shaders across builds.

Use Windows x64, PowerShell, Visual Studio with x64 C++20 tools and a Windows
SDK with DXC. The Studio scripts look for SDK 10.0.26100.0 first. Make
`dxc.exe` available on PATH if your installed SDK has a different version.
Rendering requires a Direct3D 12 adapter with Shader Model 6 support.

## Build both programs

Open PowerShell in the extracted **Champ12** directory. Run the following in
order. The first step builds the shared inputs from the sibling scene tree.
Copy only the eight meshes, placement file and score into Prism. Each renderer
must compile and keep its own shader objects.

```powershell
$ErrorActionPreference = 'Stop'
.\build.ps1
.\studio\build.ps1
.\film\build.ps1
New-Item -ItemType Directory -Force -Path .\Prism\bin | Out-Null
Copy-Item -Path '.\bin\pose*.bin', '.\bin\ombre*.bin', '.\bin\placement.txt', '.\bin\Defile.wav' -Destination .\Prism\bin
.\Prism\shaders\build-shaders.ps1
.\Prism\studio\build.ps1
.\Prism\film\build.ps1
.\optStudy\exact\build.ps1
.\optStudy\matrixcheck\build.ps1
```

The two output directories are `studio/bin` and `Prism/studio/bin`. Each holds
`ChampStudio.exe`, `Film.exe`, the geometry, the score and a shaders directory.
Keep those directories intact. Rebuild the base shader set and Studio after
editing a shared HLSL include. The separate `Prism/build.ps1` targets a
standalone base viewer. If you also need that target, first copy the same ten
scene inputs into `Prism/assets` so it can resolve them from its nested path.
The original SDK and optional legacy build are described in `../README.md`.

## Check paths and options without rendering

```powershell
.\Prism\studio\bin\ChampStudio.exe --help
.\Prism\studio\bin\Film.exe --features 52 --check
.\optStudy\exact\Exact.exe --check
.\optStudy\matrixcheck\MatrixCheck.exe --check
```

## Test on a GPU

Run each command separately. Use fresh output filenames. Mask 20 selects
detailed shadows at the classic lighting cue. Mask 52 also enables the
60-second Cinema cycle. The first two commands below run offscreen.

```powershell
.\studio\bin\ChampStudio.exe --bench --features 20 --lights 4096 --time 24 --depth 1 --warmup 64 --frames 140 --csv original.csv
.\Prism\studio\bin\ChampStudio.exe --bench --features 20 --lights 4096 --time 24 --depth 1 --warmup 64 --frames 140 --csv prism.csv
.\Prism\studio\bin\ChampStudio.exe --live --cinema
```

Close the viewer before comparing RGB8 output. The smoke test is an optional
eight-pair subset of the 145-pair matrix. That matrix covers 93 stills and
52 changes of settings. The dense test covers 1,920 classic poses at 4,096
lights. Exact covers all 3,600 Cinema poses. Both paths use 3840 × 2160.
The comparison programs return 0 for an exact match, 1 for an RGB difference
and 2 for an execution error. An exact match applies to the tested frames,
resolution, driver and adapter.

```powershell
.\optStudy\matrixcheck\MatrixCheck.exe --smoke --csv smoke.csv
.\optStudy\matrixcheck\MatrixCheck.exe --stills --csv stills.csv
.\optStudy\matrixcheck\MatrixCheck.exe --dense --csv classic.csv
.\optStudy\exact\Exact.exe --csv cinema.csv
```

For PNG comparisons with region statistics, install NumPy and Pillow in a
Python 3.11+ environment. Choose a new output directory for each run.

```powershell
python -B optStudy/quality.py stills studio/bin/ChampStudio.exe Prism/studio/bin/ChampStudio.exe --smoke --out comparisons
```

## Timing controls

See [the reproduction guide](../../README.md) for native DXR, the seven light counts, and the difference between the recorded and local executable names.
