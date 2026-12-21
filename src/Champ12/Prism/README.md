# Champ 03 | Prism

**Défilé** is a fixed-camera installation with 17 figures and a canopy of 4,096 animated light sources. Prism accelerates the detailed Direct3D 12 lighting and shadow mode introduced in Champ Studio.

## Play

On Windows x64, follow the [build guide](../../README.md) and launch `studio/bin/ChampStudio.exe` from this directory. The first launch initializes the 4K scene, including the camera visibility lists. Keep the executable, meshes, WAV, placement and shaders together. We tested the RTX 4090 and RTX 3080 Laptop GPU. Shader Model 6, hardware logic operations and a recent driver are required.

The default mode is a repeating 60-second wave with all 4,096 fixtures. The opening is intentionally dark. The gallery reaches full cyan and amber at 30 seconds.

| Key | Action |
|---|---|
| F1 | Display controls |
| F2 | Toggle the frame rate in the lower right |
| H | Compare detailed and standard shadows in the current pose |
| L | Switch between the 60-second Cinema cue and 32-second Classic cue |
| F or Alt+Enter | Toggle full screen |
| Space | Pause or resume |
| + / − | Change the speed |
| T | Toggle vertical synchronization |
| M / V | Cycle the light count / run the light sweep |
| O / G | Toggle shadows / indirect light |
| R | Toggle the slower individual-light benchmark |
| B | Toggle the gallery score |
| Esc | Exit |

For a 1080p internal render use `ChampStudio.exe --live --width 1920 --height 1080`. Resizing the window alone retains the rendering resolution. The meter counts returns from Present over elapsed wall time and includes any VSync stalls. The film overlay uses a separate headless replay and reports an independent rate.

## What changes in Prism

The models retain their original mesh positions, normals and poses. Both camera passes use the same depth and visibility rules during startup to find which triangles can contribute to the main image and the mirrored image. Prism shades the union of their vertices. All figures can still cast shadows.

The eight principal lamps move only vertically. Prism bounds their travel for the entire loop and builds compact lists of potential shadow casters. It keeps uncertain projections along the room boundaries. The room still uses a full-resolution shadow bit mask, eight coverage samples on silhouette edges and the same integer filter weights. The compute shader shares horizontal filter results among adjacent pixels.

Prism uses the same eight dominant lights and 128 background groups as Studio. The additional index buffers increase memory use. This renderer is designed for the supplied gallery. Camera or geometry changes would require rebuilding the lists. Arbitrary games and deforming characters need a different visibility strategy.

The Studio and Prism executables have the same file name to preserve the exporter interface. Always use each version with its own shader directory.
