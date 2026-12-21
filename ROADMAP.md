# Etienne's roadmap

[Overview](README.md) · [Build a sample](src/README.md#quick-start) · [C interface](src/Champ12/sdk/README.md) · [Moving gallery](MOTION.md) · [Fixed gallery](REPORT.md)

**Two tracks run in parallel.** The rendering work asks how much lighting detail we can preserve as a scene changes. The adoption work asks how little a developer has to change to try Etienne's in an existing renderer.

Our first shared milestone is small enough to test. A developer supplies moving lights from their own scene, gets a smaller set back, and uses the same camera, materials and shadow system to switch between the two sets.

| Stage | 1 · Evolving the method | 2 · Making it easy to adopt |
| --- | --- | --- |
| Now | Measure moving shadows and grouping error across two scenes. | Give the viewer, C sample and benchmark suite separate entry points. |
| Next | Group freely placed lights and keep groups stable in motion. | Accept an external light list in a minimal, asset-free sample. |
| Then | Refine visibility near blockers and support changing geometry. | Let a Direct3D 12 host own the device, frame and resources. |
| Later | Test varied light types, materials, animation and larger environments. | Prototype an Unreal Engine 5 plugin, then assess Vulkan and Unity. |

These are development goals. Only the items under **Available today** are part of the current public build.

## Available today

- [Prism viewer](src/Champ12/Prism/README.md) · A Direct3D 12 gallery with animated lights, a fixed camera and static figures. The gallery uses a regular ceiling grid, eight individual accents and 128 shared shadow views.
- [C example](src/Champ12/sdk/README.md) · A separate host program renders a supplied scene through the base Direct3D 12 renderer. The library owns its GPU device and queue. The host can set the light count and time. Custom lights, scene meshes and engine buffers are outside this interface.
- [Reproduction tools](src/README.md) · The Direct3D 11 and 12 implementations, comparison scripts, measurement logs and image checks remain available at their existing paths.

## Evolving the method

### Measure what the approximations lose

Use the moving gallery to study hands, shoulders and overlapping shadows. Use Éclipse to study reflections, marble, moving rings and dense curtains of light. Both are research prototypes. Keep their results separate from the published fixed-camera study.

[Study 04](MOTION.md) measured the moving gallery on the RTX 4090. Next, record synchronized clips of the hand crossing the hip and the feet crossing floor shadows. Compare successive frames against the same moving reference. Repeat the 256-light RR Quality test to investigate the spread across runs.

- Compare group centers, subdivision, Gaussian estimates of the spread of light, and the hybrid approach. Test tube-shaped emitters separately.
- Compare against individual lamp evaluation with geometry and materials held fixed. Include the dark opening, transitions and full illumination. Record error in linear light and inspect the same pixels over time for shimmer, popping and light leaks.
- Report the GPU time of each stage, total GPU time, measured throughput, memory use and setup cost. Separate equivalent GPU FPS from measured FPS. Include low light counts where the simpler method may win.

### Remove assumptions about the ceiling grid

Accept arbitrary positions, colors, intensities and source sizes. Keep dominant lights separate. Group nearby lights that illuminate similar regions, then split a group when an obstacle hides only part of it. Preserve group identity as lights move and measure the cost of updating it.

**Test of progress** — A moving light crosses a doorway, changes groups and returns. Compare both sides of the wall with the individual-light reference. Check for sudden brightness changes and light passing through the wall. Repeat with clustered lights, sparse lights and sources appearing or disappearing.

### Extend visibility to changing geometry

Start with moving cameras and rigid objects. Add skinned meshes and deforming blockers, including thin silhouettes and fast motion. Evaluate the cost of updating visibility data separately from shading. Test off-camera blockers and reflective surfaces before claiming support for a scene type.

## Making it easy to adopt

### Let a developer try one feature at a time

**Target** — With the tools installed, a developer should be able to compare Etienne's against their existing lights in their own scene within 15 minutes. Measure this with a fresh checkout and a developer unfamiliar with the code.

| Proposed integration | The host supplies | Etienne's returns |
| --- | --- | --- |
| **Lights** | Light IDs, positions, color, intensity, shape and a budget | Representative lights and a mapping to their sources. The host shades them and casts shadows. |
| **Hybrid** | Lights, camera, depth, normals, material data and access to visibility queries | Direct lighting for the host to composite, with refinement at shadow boundaries. |
| **Full** | Lights, surfaces and updatable scene geometry for visibility | Direct lighting, shadows, penumbrae and an optional indirect contribution. |

Start with **Lights**. Put the grouping logic in a small C++ and HLSL core with a versioned C interface. Give the first sample generated geometry and lights so developers can reuse it without any gallery models or recordings. Keep the existing gallery sample as a regression test.

### Fit an existing render loop

1. Let a Direct3D 12 application supply its device, command list and buffers. Document resource ownership, synchronization, units, color space and memory requirements.
2. Provide minimal examples for a single frame, moving lights and dynamic objects. Include a reference switch, GPU timings, memory counters and a test for accidental double lighting.
3. Package the core, graphics backends, engine plugins, examples and tests separately as they become usable. Preserve the existing benchmark paths. Keep the code usable offline with no account, service or telemetry dependency.

### Make the first engine integration reversible

Prototype a UE5 plugin that lets an artist select existing lights, preview the grouped result and restore the original setup. Start by feeding representative lights to the engine. Compare native MegaLights with and without grouping. Measure the cost of grouping, total frame time and image changes together. An improvement here is an open question.

Explore a deeper shader integration only after that comparison. Document engine version requirements, material coverage and limitations. Assess Vulkan and Unity once another renderer can use the same core without a fork.

## Evidence before release

Each milestone should ship with a runnable example, a reproducible test and a list of known failure cases. Keep cross-engine comparisons separate from tests that isolate grouping. Use matched poses, identify input and output resolutions, and distinguish a lighting pass from a complete GPU frame. Publish the evidence for any performance or quality claim.

The [MIT license](LICENSE-CODE.md) covers the project's source code and scripts. Models, music, images, films, branding, reports and benchmark data remain outside that grant. Keep third-party components under their own terms.
