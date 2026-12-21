# Champ12 shaders

Run `./build-shaders.ps1` from this folder. The offline build selects the newest x64 Windows SDK DXC, or takes an explicit `-Dxc` path. It writes twelve validated Shader Model 6.0 DXIL objects to `../bin/shaders/`. Use `-BaselineOnly` to build the seven original entry points. This flag leaves any previously built variants on disk.

The port preserves the original 48-byte parameter block at b0, projection modes, shadow filtering, materials, bounce quadrature and film transform. `Field.hlsli` generates the lights and fixture table. `Visibility.hlsli` contains shadow projection and direct lighting. `Gallery.hlsli` shades the mannequins. `Resolve.hlsli` traces the room and visible ceiling, including the floor reflection.

| Entry | Macro | Stage | Inputs in addition to b0 | Output | Dispatch |
|---|---|---|---|---|---|
| Integrer | COMPRESS | CS | t3 ranks | u0 lamps | 16 × 8 |
| Afficher | AFFICHER | CS | t2 lamps | u0 lighting buffer | 16 × 8 |
| Ombre | SHADOW | VS | t2 lamps, t3 ranks | depth atlas | instanced |
| Direct | DIRECT | CS | t0 depth, s0 comparison sampler, t1 vertices, t2 lamps, t3 ranks | u0 lighting buffer | ceil((196608 + vertexCount) / 64) |
| Silhouette | MANNEQUIN | VS | t0 lighting buffer | interpolants | indexed |
| Porcelaine | MANNEQUIN | PS | interpolants | colour and signed distance | indexed |
| Rendre | RENDRE | CS | t0 lighting buffer, t1 model image | u0 output image | ceil(W / 8) × ceil(H / 8) |

## Optional paths

* **1 · FastIntegrer** computes the same seven sums with wave operations when all 32 cells belong to one participating wave. Otherwise it uses the original shared-memory tree. Devices without WaveOps must load Integrer. The addition order can change low bits of the centre or flux and occasionally move a shadow edge.
* **2 · FastDirect** skips complete thread groups in the reserved fixture strip, avoids redundant lamp loads in partial batches and skips inactive projections before evaluating shadow visibility. It keeps the original light order.
* **4 · FastAfficher + FastRendre** build and consume a conservative row index every frame. Always select both together. Allocate 32,768 additional float4 entries starting at `196608 + vertexCount` in the lighting buffer. Include these entries in both the SRV and UAV. The extra 524,288 bytes store bit patterns, so the buffer must retain all 32 bits of each component.
* **8 · LeanRendre** uses the baseline Afficher and requires no additional storage. It skips disabled bulbs and rejects halo candidates outside a conservative vertical bound after the cable test. Use this path independently of bit 4.

## Angular row index

The eye and its virtual reflection across the floor share the same horizontal position. At axial depth D, a ray at slopes (u, v) crosses the lamp plane at (D u, ±2.05 + D v). The index divides the horizontal slope interval [−1, 1) into 1,024 bins and the vertical interval [0, 0.5) into 32 bins. Rays outside these bounds keep all candidates. Each tile has two 64-bit masks, one per ray family. A set bit means the corresponding row **may** contribute.

For a given horizontal bin the possible X coordinates span less than one half-column. The builder checks both endpoint keys when that interval crosses a boundary, using the same neighbour selection as the visible ceiling. It tests capsule and halo support together. After subtracting the capsule half-length, let h denote the remaining vertical distance. The smallest possible squared perpendicular distance over all horizontal offsets is h² / (1 + v²). With v ≤ 0.5 and a squared cutoff of 0.115, a padded vertical interval of ±0.454 m covers the 0.072 m half-length and halo. Primary rays also retain any higher bins that could see the thin suspension wire. Its conservative width includes the pixel footprint at the current resolution.

Each Afficher group transposes packed elevation bits into row masks using shared memory. The resolve intersects a mask with the original depth interval and visits set bits in ascending order. Every retained candidate still runs the original analytic tests and compositing. No pixel sampling rate, light count or reflection detail changes. This index depends on the fixed camera, planar floor, row positions, capsule dimensions and halo cutoff. Update its bounds if those assumptions change.

Run `python -B check-cones.py` for deterministic CPU checks of the transpose, row intervals, angular boundary cases and candidate retention. The checks exercise the geometry in double precision. Compare actual GPU captures to validate floating-point behaviour and measure the complete frame including index construction. An optimization label alone gives no speed guarantee.
