"""Write the English rendering study after the clocks and captures have passed validation."""
from pathlib import Path
import csv,json
ROOT=Path(__file__).resolve().parents[1]
P=ROOT/'Report'
D=P/'docs'/'data'
def load(key):
    with (D/(key+'.csv')).open(encoding='utf-8-sig',newline='') as f:return list(csv.DictReader(f))
def md(head,rows):
    fmt=lambda row:'| '+' | '.join(str(x) for x in row)+' |'
    return '\n'.join([fmt(head),fmt(['---']+['---:']*(len(head)-1)),*[fmt(row) for row in rows]])
def n(x,d=2):return f'{float(x):,.{d}f}'
def number(r,k):return float(r[k])
def f(r,k):return n(number(r,k))
def gain(x,y,k='median_ms'):return n(100*(1-number(y,k)/number(x,k)),1)
def ratio(a,b,k):return n(number(a,k)/number(b,k))
def named(m):return {'dx11':'DX11','dx12':'DX12 baseline','fast':'DX12 optimized'}[m]


def studio_text():
    rows=load('studio')
    counts=(1,128,256,512,1024,2048,4096)
    modes=('standard','detail','cinema')
    data={(r['mode'],int(r['lights'])):r for r in rows}
    expected={(m,k) for k in counts for m in modes[:2]} | {('cinema',4096)}
    if set(data)!=expected or len(rows)!=len(expected) or any(
        tuple(int(r[k]) for k in ('width','height','depth','rounds','frames'))!=(3840,2160,3,2,280)
        for r in rows):
        raise ValueError('Expected paired 4K Studio runs and the 60-second cycle')
    standard,detail,cinema=(data[m,4096] for m in modes)
    delta=number(detail,'median_ms')-number(standard,'median_ms')
    overhead=(f'{abs(delta):.3f} ms ' + ('more' if delta>=0 else 'less'))
    keys=('median_ms','p95_ms','equivalent_fps','fps')
    timing=md(['Studio mode','Mask','Median GPU ms','P95 ms','GPU-equiv. FPS','Offscreen FPS'],[
        [name,mask,*[n(r[k],3 if k=='median_ms' else 2) for k in keys]]
        for name,mask,r in [('Standard, 24 s',4,standard),('Detail, 24 s',20,detail),
                            ('Cinema, full cycle',52,cinema)]])
    sweep=md(['Lights','Standard GPU ms','Detail GPU ms','Change in ms',
              'Standard FPS','Detail FPS'],[
                  [f'{count:,}',n(a['median_ms'],3),n(b['median_ms'],3),
                   f"{number(b,'median_ms')-number(a,'median_ms'):+.3f}",f(a,'fps'),f(b,'fps')]
                  for count in counts for a,b in [(data['standard',count],data['detail',count])]])
    controls='**F2** toggles the live FPS counter. **L** switches between Cinema and Classic, **H** toggles detailed shadows and **F** switches to fullscreen. **Space** pauses the scene and **F1** shows the controls.'
    result=f"""With 4,096 lights at native 4K, Cinema completed **{f(cinema,'fps')} frames per second offscreen** across the sampled cycle. At the fixed 24-second pose, Detail took **{overhead} GPU time** than Standard at the median. These figures come from a [separate Studio study](docs/data/studio.csv) with three frames in flight."""
    guide=f"""## Try Studio

`ChampStudio.exe` opens with 4,096 lights and detailed shadows. A warm key light gives way to cyan and gold, then returns over 60 seconds.

| Opening light | Halfway through the cycle |
|---|---|
| ![Warm key at zero seconds](docs/studio/cinema-0.jpg) | ![Cyan and gold at 30 seconds](docs/studio/cinema-30.jpg) |

{result}

{controls}

See the [shadow crops and the seven light counts](REPORT.md#studio-shadows-and-cinema) for the cost of the new settings. The original 4K comparison uses the standard executable."""
    study=f"""## Studio shadows and Cinema

The Studio executable adds a second shadow setting and a 60-second lighting cycle to the indexed DX12 path. The earlier comparison and page 2 of the PDF use the original executable. The measurements below use the Studio executable for every row, including Standard.

{timing}

{result}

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

{sweep}

Both settings use Classic at 24 seconds. Change in ms is the Detail median minus the Standard median. The FPS columns count completed frames divided by elapsed wall time. This comparison includes both the extra shadow work and silhouette filtering.

### The 60-second cycle

| 0 s | 16 s |
|---|---|
| ![Warm light at the start of the loop](docs/studio/cinema-0.jpg) | ![Light rising at 16 seconds](docs/studio/cinema-16.jpg) |
| **30 s** | **46 s** |
| ![Cyan and gold at 30 seconds](docs/studio/cinema-30.jpg) | ![The light recedes at 46 seconds](docs/studio/cinema-46.jpg) |

The gallery opens under a warm key light with a cool rim. The lamps brighten and shift toward cyan and gold, reach the Classic 24-second pose at 30 seconds, then fade back. The two endpoints use the same scene phase. The four previews come from separate 4K captures.

We ran two rounds with 64 warm-ups followed by 140 timed frames per configuration in each round. The second round reversed the order. Each Cinema round stepped through one complete cycle at 60/140 seconds per frame. That step samples the choreography independently of rendering speed. The 15 configurations yielded 4,200 timed frames. GPU-equivalent FPS is 1,000 divided by the unrounded median GPU time in milliseconds. Offscreen FPS includes submission and waits. The live counter counts calls to Present over elapsed time, so display synchronization can affect it.

{controls}

[Studio summary](docs/data/studio.csv) · [Per-run timings](docs/data/studio-runs.csv) · [Frame counters](docs/data/studio-samples.csv) · [Capture hashes and settings](docs/data/studio.json)"""
    return guide,study


def text():
    meta=json.loads((D/'run.json').read_text('utf-8'))
    main=load('summary');motion=load('motion');ab=load('ablation');pics=load('images');old=load('historical')
    lookup={(r['mode'],int(r['lights']),int(r['width']),int(r['depth'])):r for r in main}
    modes=['dx11','dx12','fast']
    def trio(lights=4096,width=3840,q=1):return [lookup[m,lights,width,q] for m in modes]
    def per(r,keys):return [f(r,k) if r[k] else '—' for k in keys]
    a,b,c=trio()
    x,y,z=trio(q=3)
    context={r['method']:r for r in load('context')}
    frames=load('context-frames')
    if set(context)!=set(('pt','quality','ue')) or any(
        int(row['n'])!=140 or int(row['lights'])!=4096 or int(row['warmup'])!=64
        or sum(x['method']==m for x in frames)!=140 for m,row in context.items()):
        raise ValueError('Expected three 4K follow-up samples at 4,096 lights')
    ue_zero=[r['frame'] for r in frames if r['method']=='ue'
             and min(float(r['csv_megalights_ms']),float(r['csv_light_grid_ms']))==0]
    zero_note=(' The profiler reported zero for both passes on its last row. We retained that row. '
               'All 140 full-frame times were positive.' if ue_zero==['139'] else '')
    followup=md(['Follow-up run','Frames','Median GPU ms','P95 ms','GPU-equiv. FPS'],[
        [name,context[m]['n'],*per(context[m],['median_ms','p95_ms','fps_at_median_ms'])]
        for m,name in [('pt','DXR path tracing, 1 spp'),('quality','DXR + NVIDIA RR Quality'),
                       ('ue','UE 5.8.2 MegaLights, engine frame')]])
    scope=f"""These [follow-up runs](docs/data/context.csv) used the same {meta['gpu']} and driver {meta['driver']}. Each had 64 warm-up frames and 140 recorded frames at 4,096 lights. The DXR rows time a dedicated renderer. Unreal measures the full engine GPU frame. Different timing boundaries, materials and light transport rule out a direct speedup claim. All three FPS values are GPU equivalents."""
    still=[r for r in pics if r['time']=='24' and not r['flags']]
    dx11err=next(r for r in still if r['mode']=='dx12' and r['lights']=='4096')
    diffs=[r for r in pics if r['mode']=='fast']
    exact=sum(float(r['max_delta'])==0 for r in diffs)
    peak=max(float(r['max_delta']) for r in diffs)
    headline=f"""At native 4K with 4,096 lamps, Champ took **{f(a,'median_ms')} ms** on DX11, **{f(b,'median_ms')} ms** after the DX12 port and **{f(c,'median_ms')} ms** after indexing the visible lamp rows. That is a **{gain(a,c)}%** drop in median GPU time compared with DX11 in this session. With three frames in flight, the optimized renderer completed **{f(z,'fps')} frames per second offscreen**. The cameras and poses were fixed for the headline test."""
    parity=f"""The indexed shader matched the baseline DX12 output exactly in **{exact} of {len(diffs)}** pairs of 4K images. The largest absolute channel difference across those checks was {peak:.0f} on an 8-bit scale. These tests cover the seven light counts, eight other points on the wave and three changes to the rendering settings."""
    table=md(['Renderer','Median GPU ms','P95 ms','GPU-equiv. FPS','Offscreen FPS, depth 3','Moving lights FPS, depth 3'],[
        [named(m),*per(steady,['median_ms','p95_ms','equivalent_fps']),f(pipeline,'fps'),f(anim,'fps')]
        for m,steady,pipeline,anim in zip(modes,trio(),trio(q=3),motion)])
    sweep=md(['Active lamps','DX11 ms','Eq. FPS','DX12 ms','Eq. FPS','Optimized ms','Eq. FPS','Final pass ms¹'],[
        [f'{i:,}',*[v for r in trio(i) for v in per(r,['median_ms','equivalent_fps'])],f(trio(i)[2],'resolve_ms')] for i in [1,128,256,512,1024,2048,4096]])
    costs=md(['Renderer','Field ms²','All lighting ms','Models ms','Final pass ms','Full GPU ms'],[
        [named(r['mode']),*per(r,['field_ms','lighting_ms','models_ms','resolve_ms','median_ms'])] for r in trio()])
    queue=md(['Renderer','Output','Lights','CPU submit ms','Median GPU ms','Wall ms/frame','Measured FPS'],[
        [named(r['mode']),'4K' if int(r['width'])==3840 else '1080p',f"{int(r['lights']):,}",*per(r,['submit_ms','median_ms']),n(1000/float(r['fps'])),f(r,'fps')]
        for r in main if r['depth']=='3'])
    label={0:'Baseline',1:'Wave sum',2:'Skip empty projections',3:'Wave + skip',4:'Angular index',5:'Index + wave',6:'Index + skip',7:'Index + wave + skip',8:'Vertical rejection',11:'Vertical + wave + skip'}
    choices=md(['Test','Mask','Median GPU ms','P95 ms','Eq. FPS','Lighting ms','Final pass ms'],[
        [label[int(r['mask'])],r['mask'],n(r['median_ms'],3),*per(r,['p95_ms','equivalent_fps','lighting_ms','resolve_ms'])] for r in ab])
    history=md(['Older session','GPU ms','P95 ms','Eq. FPS'],[
        [name,*per(next(r for r in old if r['method']==m and r['lights']=='4096'),['median_ms','p95_ms','fps_at_median_ms'])]
        for m,name in [('champ','Champ DX11, previous harness'),('pt','DXR path tracing, 1 spp'),('quality','DXR + NVIDIA RR Quality'),('ue','UE 5.8 MegaLights, engine frame')]])
    detail=md(['Lights','Port RGB RMS','Port max','Port changed %','Index RMS','Index max','Index changed %'],[
        [f'{i:,}',*[v for mode in ('dx12','fast') for v in per(next(r for r in still if r['mode']==mode and int(r['lights'])==i),['rms','max_delta','changed_pct'])]] for i in [1,128,256,512,1024,2048,4096]])
    runs=load('runs')
    spread=md(['Mode','Run 1 ms','Run 2 ms','Run 1 FPS³','Run 2 FPS³'],[
        [named(m),*[f(next(r for r in runs if r['mode']==m and r['stage']=='main' and r['lights']=='4096' and r['width']=='3840' and r['depth']==str(depth) and r['trial']==str(round)),key)
                    for key,depth in [('median_ms',1),('fps',3)] for round in [1,2]]] for m in modes])
    guide,studio=studio_text()
    summary=f"""# Champ / Défilé on Direct3D 12

[Interactive comparison](docs/index.html) · [Illustrated PDF](docs/field-notes.pdf) · [Technical report](REPORT.md) · [Timing CSV](docs/data/summary.csv)

![The runway under the cyan and amber wave, rendered with the DX12 angular index](docs/frames/fast.png)

{headline}

{table}

GPU-equivalent FPS is the reciprocal of the median GPU time measured one frame at a time. The two measured FPS columns count completed frames divided by elapsed time. All tests exclude display refresh and game simulation.

{parity}

## What changed

The C++20 renderer keeps the 4,096-cell light field, 136 shadow projections and an 8 MiB reused depth atlas. A new 512 KiB index helps the final shader find visible light fixtures and reflections. Each frame rebuilds this index from the current lamp positions.

The [full report](REPORT.md) separates the cost of the port from the effect of ten shader configurations, including the baseline.

{guide}

## Additional 4K runs with different timing scopes

{followup}

{scope}

The [archived measurements](docs/data/historical.csv) remain separate from this follow-up.

## Reproduce the analysis

Open [the viewer](docs/index.html) locally. All data and images are included in this folder. Run `python -B verify.py` with Python 3 to check the original GPU and CPU counters, image files and timing tables. The verifier uses only the standard library. The source and runtime kits are packaged separately.
"""
    paper=f"""# Champ / Field notes 02

[Interactive comparison](docs/index.html) · [Illustrated PDF](docs/field-notes.pdf) · [Reader’s guide](README.md)

## 4K comparison at 4,096 lights

{table}

{headline}

GPU times and their reciprocals come from a single frame in flight. The last two columns measure throughput with up to three submissions outstanding. A clock on the CPU counts every elapsed second, including waits and draining the queue. The moving-light run advances the 32-second ceiling animation by 32/140 seconds per frame. Each pass covers a complete cycle in 140 evenly spaced poses, independent of display refresh. No interpolation or frame generation is involved.

### New DXR, Ray Reconstruction and MegaLights runs

{followup}

{scope}

Our DXR 1.1 tracer took one sample per pixel with one diffuse bounce. It traced at 3,840 × 2,160 for the raw run and at 2,560 × 1,440 for NVIDIA Ray Reconstruction (RR) Quality. The latter reconstructed a 4K output. NGX reported 204 successful evaluations, including warm-up. The median reconstruction pass took {f(context['quality'],'rr_ms')} ms. These measurements describe this integration and its workload.

Unreal Engine 5.8.2 ran at 100% viewport scale with temporal anti-aliasing. Hardware ray tracing sampled 4,096 shadow-casting point lights with four samples per reduced location on a 2 × 2 downsampled grid. Global illumination and reflections were off. The table uses the engine’s RHI frame history. Its 10 MHz clock produced 140 valid samples with zero disjoint events.

Unreal’s separate CSV profiler recorded medians of {f(context['ue'],'megalights_ms')} ms for MegaLights and {f(context['ue'],'light_grid_ms')} ms for LightGrid. The CSV counters and RHI frame history have independent indices. Matching row numbers need not refer to the same rendered frame.{zero_note}

[Follow-up frame counters](docs/data/context-frames.csv) · [Runtime checks and file hashes](docs/data/context-evidence.txt)

### Earlier path tracing and Unreal measurements

{history}

These [archived measurements](docs/data/historical.csv) came from an earlier session. The original DX11 harness and system load differed. Even the DX11 timing changed substantially between sessions. We kept each archived sample separate from the new runs. The difference between sessions remains unexplained, particularly for reconstruction. Independent replication would help establish how much these observations vary.

## What the port changed

The original DX11 renderer and its shaders are unchanged. A new DX11 measurement wrapper uses the same C++20 toolchain as the DX12 application. It compiles the original Shader Model 5 code through D3DCompiler. DX12 uses offline DXC compilation to Shader Model 6, graphics and compute pipelines on one direct queue, root constants, reusable descriptor tables and three command allocators. Both renderers use the same positions, proxy meshes, exposure, bounce approximation, reflection and output dimensions. The API, shader compiler and resource binding strategy changed together.

{costs}

² Field includes lamp reduction and fixture preparation. It is a subset of lighting. Lighting also contains shadow rendering and the direct-light solve. Stages are timed separately and their medians need not sum to the full-frame median. The port reduced median GPU time by {gain(a,b)}% in this test. The additional index reduced it by {gain(b,c)}% relative to the port. Final shading fell from {f(b,'resolve_ms')} to {f(c,'resolve_ms')} ms.

## Why an angular index helps

The camera sees the ceiling directly and through a planar floor reflection. A pixel shader that looks for hanging lights may visit many rows whose lamps could never affect that pixel. We move the rejection test into a compute pass over the light field.

1. For each of 1,024 horizontal directions, project the fixture capsules and their halo bounds onto 32 vertical bins. Include a safety margin for the full horizontal bin width, float rounding and cable coverage.
2. Transpose the bits in shared memory. Each tile now has one 64-bit candidate set for the eye and one for the virtual eye beneath the floor.
3. Intersect the set with the ray’s valid row interval. Visit the remaining rows in their original order, applying the same wire, capsule and bloom equations. Outside the indexed domain, fall back to the full valid interval.

The index changes work in the visible fixture and reflection shader. Both DX12 paths use the same grouping rule and output resolution. Eight accents keep their own projections. The rest of the 64 × 64 lattice shares 128 flux-weighted centres. The direct-light solver can still lose distinct shadows when a thin occluder separates neighbouring lamps. This study covers the grouped Champ renderer. Reciprocal HRC is a separate experiment.

## Does activating another lamp cost anything?

{sweep}

¹ The final pass column is for the optimized renderer. With 128 and 4,096 active records, lighting takes {f(trio(128)[2],'lighting_ms')} and {f(c,'lighting_ms')} ms respectively. The projection budget stays at 136 and each batch reuses the same 64-tile atlas. A denser set of visible fixtures and reflections makes the final pass more expensive. Lamp powers stay fixed, so the room also gets brighter. A fixed number of shadow projections does not make the entire image constant-cost.

## Ten shader configurations

{choices}

Each row uses two independent batches, the second in reverse order. A short exploratory run at 4,096 lights selected mask 4 before the main timings. We kept that selection fixed. The wave path sums 32 weighted cells using wave intrinsics when the group fits in one wave. The skip path rejects inactive projections. The vertical test rejects out-of-range capsules without constructing an index. Very small differences between neighbouring variants are inconclusive. The 512 KiB is reserved in every DX12 mode for live switching. Only indexed variants populate it.

## CPU submission and sustained work

{queue}

The CPU clock brackets command recording and submission. It includes driver stalls. DX11 explicitly flushes the immediate context and polls completion with a thread yield. DX12 closes and submits a command list and uses fence events. Explicit slot waits are outside the submission interval. Their cost remains in wall throughput. A single-frame wait is especially sensitive to host scheduling, so we use three outstanding frames for the main throughput comparison. CPU submission and GPU execution overlap. Adding their medians would double-count time.

At 4K with 4,096 lights, CPU submission for the optimized path took {f(z,'submit_ms')} ms at the median. GPU time was {f(z,'median_ms')} ms. At 1080p measured throughput was {f(trio(4096,1920,3)[2],'fps')} FPS. These measurements indicate a GPU bottleneck for the 4K test. They do not predict the CPU cost of a full game.

{spread}

³ GPU times use queue depth one. Actual FPS use queue depth three. We replay the timed cases in reverse order on the second round. The sample includes slow frames. Two rounds cannot establish a confidence interval. [Telemetry](docs/data/telemetry.csv) records the adapter, clocks, reported power and temperature before and after each run. Those snapshots do not explain individual stalls.

## Image checks

{parity}

{detail}

Port columns compare DX12 baseline to DX11. Index columns compare the optimized DX12 output to DX12 baseline. The port has a {n(dx11err['rms'],4)} RGB RMS difference at 4,096 lights and a maximum channel change of {n(dx11err['max_delta'],0)}. Low global error can coexist with sharp edge changes. RGB RMS pools the three channels across all pixels after tone mapping. Changed percentage counts pixels with at least one changed RGB channel. The [complete table](docs/data/images.csv) also tests shadows disabled, bounce disabled and 4,096 individual projections. The comparisons measure consistency with a specific renderer. They cannot establish physical accuracy or absence of all temporal artefacts.

[Original DX11 PNG](docs/frames/dx11.png) · [Original DX12 PNG](docs/frames/dx12.png) · [Original optimized PNG](docs/frames/fast.png)

## Memory and integration

| Scene allocation at 4K | Bytes |
|---|---:|
| Light records and rank table | 168,192 |
| Reused D16 shadow atlas | 8,388,608 |
| Angular row index | 524,288 |
| Removed vertex copy | 5,957,328 |
| Original DX11 logical payload | 166,762,432 |
| DX12 logical payload, including index | {meta['payload_bytes']:,} |
| DX12 default heap allocation estimate | {meta['default_heap_bytes']:,} |

The DX12 vertex buffer serves both indexed drawing and structured reads. The 48 bytes of per-draw parameters move into root constants. The logical payload falls by {(166762432-meta['payload_bytes']):,} bytes. The allocation estimate sums the device’s resource allocation information. Neither measure covers the whole application, driver allocations, shader code, presentation buffers or temporary staging and readback. The light field alone does not represent total VRAM.

The light grid, camera projection and planar reflection are scene-specific. A moving camera would require rebuilding conservative bounds from its pose. A production integration would need engine-owned resource lifetimes, camera transforms, materials, arbitrary emitters and dynamic occluders. Testing against MegaLights inside the same Unreal frame graph remains an open comparison.

{studio}

## Measurement record

{meta['gpu']} · driver {meta['driver']} · {meta['os']} · 3,840 × 2,160 native output unless specified.

The application ran 64 warm-ups before each 140-frame batch. The data contain 9,240 main frames, 2,800 shader-test frames and 840 animation frames. A further 22 single-frame image checks are outside the timed totals. Medians use the mean of the two middle observations for even samples. P95 uses nearest rank. Per-frame GPU milliseconds are the timestamp difference multiplied by 1,000 and divided by the recorded queue frequency. Throughput divides completed frames by total wall time across both batches.

[Frame counters](docs/data/samples.csv) · [Individual runs](docs/data/runs.csv) · [Static sweep](docs/data/summary.csv) · [Moving lights](docs/data/motion.csv) · [Shader variants](docs/data/ablation.csv) · [Run manifest](docs/data/run.json) · [Capture hashes](docs/data/captures.csv)
"""
    (P/'README.md').write_text(summary,encoding='utf-8')
    (P/'REPORT.md').write_text(paper,encoding='utf-8')
if __name__=='__main__':text()
