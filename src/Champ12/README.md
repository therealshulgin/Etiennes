# Champ Studio | Défilé

A Windows x64 lighting study in C++20 and HLSL. The gallery holds up to 4,096 animated ceiling lights. Cinema opens in warm chiaroscuro and moves through a cool and amber wave before returning to the first lighting state in 60 seconds.

## Play

Keep the program next to its shaders, score, meshes and placement file. Follow the [build guide](../README.md) and launch `studio/bin/ChampStudio.exe`. Start with a recent discrete GPU with Direct3D 12 and Shader Model 6 support. The measurements cover the RTX 4090 and RTX 3080 Laptop GPU on Windows. The default internal resolution is 3840 × 2160 even in a small window. For 1080p run `ChampStudio.exe --live --width 1920 --height 1080`.

| Control | Effect |
|---|---|
| F1 / F2 | Show key guide / toggle live FPS |
| F or Alt+Enter | Toggle fullscreen |
| Space / + / − | Pause / faster / slower |
| L | Switch between the 60-second Cinema wave and the 32-second classic cycle |
| H | Compare detailed and standard shadows under the current light cue |
| T | Toggle vertical sync, initially enabled |
| B | Toggle the gallery score |
| M / V | Cycle the lamp population / sweep automatically |
| R | Toggle the much slower individual-light control |
| O / G | Toggle shadows / indirect lighting |
| Esc | Exit |

The live meter counts presentation calls over wall time. VSync and the window compositor can limit it. The movie exporter independently measures a three-frame offscreen queue and prints its measured rate over a fixed 60 fps film. The saved benchmark tables keep GPU time and measured throughput separate.

## Build from the source distribution

Preserve the relative locations of `Champ12` and `Champ/Defile`. Install Visual Studio's x64 C++ tools, a recent Windows SDK with DXC and PowerShell. From the Champ12 directory run these commands in order.

```powershell
.\build.ps1 -Legacy
.\studio\build.ps1
.\film\build.ps1
.\sdk\build.ps1
.\studio\bin\ChampStudio.exe --hidden-test 48 --width 1280 --height 720 --unlocked
.\studio\bin\ChampStudio.exe --live --cinema
```

The first build creates the matched DX11 and standard DX12 programs. The Studio build adds the two shadow and cinema features. The SDK sample exposes a C ABI around the standard renderer for an offscreen client or native window. It creates its own graphics resources. Unreal integration would require a separate engine adapter. The film tools have their own [export guide](film/README.md).

## Study design

Use Python 3.11+, NumPy, Pillow and nvidia-smi. Use fresh output directories for each machine, driver and build. Run one command at a time. Replace the GPU string with the exact NVIDIA adapter name.

```powershell
$gpu = "NVIDIA GeForce RTX 3080 Laptop GPU"
python -B study/run.py all --gpu "$gpu" --out runs/paired --winner 4
python -B study/reduce.py runs/paired --docs Report/docs
python -B study/studio.py --gpu "$gpu" --out runs/studio --docs Report/docs
python -B study/update.py
```

Standard DX12 uses a conservative tile index to reject irrelevant fixture rows. Studio refines eight dominant shadow projections with detailed meshes and directional filtering. The other emitters remain grouped. Cached silhouette coverage assumes this fixed camera and static poses. Walls still use a simplified occluder. This is a scene-specific approximation. It does not evaluate 4,096 independent full-resolution shadows, fully solve global light transport or promise a constant cost per added light.

Mask 4 selects the optimized standard path. Mask 20 adds detailed shadows. Mask 52 also enables Cinema. Use `--bench --features 52 --lights 4096 --time 0 --frames 1 --png opening.png` for a still. Select a fresh output name. The benchmark archive preserves the original measurements and hashes. Rebuilding can change binary identities. Keep new runs separate from those results.

The Unreal Engine comparison used a separate installation and licensed dependencies. This source tree includes the measurements from those runs.
