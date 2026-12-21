"""Audit the follow-up DXR and Unreal captures. No rendering, no archive import."""
import csv
import hashlib
import json
import math
import re
import statistics
from datetime import datetime
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / 'Report' / 'docs' / 'data'
DXR = ROOT / 'measurements' / 'context'
UE = ROOT.parent / 'Bench' / 'Unreal' / 'Mesures'
LABEL = 'DX12Study4096'
QPC = 10_000_000
N = 140
FRAME_KEYS = ('method frame frequency_hz t0_ticks t1_ticks t2_ticks t3_ticks cycles64 gpu_ms '
              'trace_ms rr_ms film_ms csv_gpu_ms csv_megalights_ms csv_light_grid_ms csv_frame_ms').split()
SCOPES = {'csv_gpu_ms': 'GPUTime', 'csv_megalights_ms': 'GPU/MegaLights',
          'csv_light_grid_ms': 'GPU/LightGrid', 'csv_frame_ms': 'FrameTime'}


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def read(path):
    with path.open(encoding='utf-8-sig', newline='') as f:
        return list(csv.DictReader(f, strict=True))


def save(name, table, columns):
    with (DATA / name).open('w', encoding='utf-8', newline='') as f:
        writer = csv.DictWriter(f, fieldnames=columns, lineterminator='\n')
        writer.writeheader()
        for r in table:
            writer.writerow({k: f'{v:.9f}' if isinstance(v, float) else v for k, v in r.items()})


def provenance(paths):
    for path in paths:
        if path.suffix == '.png':
            with Image.open(path) as im:
                require(im.format == 'PNG' and im.size == (3840, 2160), path.name)
                im.verify()
        yield hashlib.sha256(path.read_bytes()).hexdigest() + '  ' + path.name


def dxr(method, run):
    base = DXR / (method + '-4096')
    meta = json.loads(base.with_suffix('.json').read_text(encoding='utf-8-sig'))
    rr = method == 'quality'
    size = '2560x1440' if rr else '3840x2160'
    require(meta['method'] == method and meta['lights'] == 4096 and meta['warmup'] == 64
            and meta['frames'] == N and not meta['accumulate'] and not meta['sequence'], method)
    require(datetime.fromisoformat(meta['utc']) > datetime.fromisoformat(run['last_run_utc']),
            f'{method} is not a follow-up run')
    expected = ['--width','3840','--height','2160','--lights','4096','--frames','140',
                '--warmup','64','--bounces','1'] + (['--rr','quality'] if rr else [])
    require(meta['args'][0] == '--out' and meta['args'][2:] == expected, method + ' command line')
    for point in ['before','after']:
        require(meta[point]['name'] == run['gpu'] and meta[point]['driver_version'] == run['driver'],
                method + ' adapter or driver')
    log = base.with_suffix('.log').read_text(encoding='utf-8-sig')
    source = base.with_suffix('.csv')
    raw = read(source)
    require(len(raw) == N, method + ' row count')
    hz = int(raw[0]['frequency_hz'])
    require(hz > 0, 'Invalid DXR queue frequency')
    markers = [f'GPU {run["gpu"]} D3D12 DXR 1.1',
               'vertices=248222 triangles=496392 lights=4096',
               f'input={size} output=3840x2160 bounces=1 warmup=64 frames=140 rr={int(rr)} '
               f'accumulate=0 seed=1729 frequency_hz={hz}']
    if rr:
        markers.extend(['NGX DLSSD available=1 requested=2560x1440 output=3840x2160 optimal=2560x1440 queried=1',
                        'NGX module=nvngx_dlssd.dll version=310.9.16.0',
                        'NGX successful_evaluations=204'])
    for marker in markers:
        require(marker in log, f'{method} missing {marker}')
    original = [line for line in log.split('BEGIN_CSV', 1)[1].split('END_CSV', 1)[0].splitlines() if line]
    require(original == source.read_text(encoding='utf-8-sig').splitlines(), method + ' CSV differs from log')
    frames = []
    for i, raw_frame in enumerate(raw):
        require(int(raw_frame['frame']) == i and int(raw_frame['frequency_hz']) == hz, method + ' frame order')
        ticks = [int(raw_frame[f't{j}_ticks']) for j in range(4)]
        require(0 < ticks[0] < ticks[1] <= ticks[2] < ticks[3] and (ticks[2] > ticks[1]) == rr,
                f'{method} invalid timestamp order at {i}')
        frame = dict(method=method, frame=i, frequency_hz=hz,
                     **{f't{j}_ticks': tick for j, tick in enumerate(ticks)})
        for key, first, last in [('trace_ms',0,1), ('rr_ms',1,2), ('film_ms',2,3), ('total_ms',0,3)]:
            ms = (ticks[last]-ticks[first]) * 1000 / hz
            require(abs(ms-float(raw_frame[key])) < 1e-6, f'{method} {key} mismatch at {i}')
            frame['gpu_ms' if key == 'total_ms' else key] = ms
        frames.append(frame)
    evidence = [method + '  /  ' + meta['utc'], *markers]
    evidence.extend(provenance(base.with_suffix(ext) for ext in ['.csv','.json','.log','.png']))
    return frames, evidence


def unreal(run):
    history = UE / (LABEL + '_gpu.csv')
    profiler = UE / (LABEL + '.csv')
    logfile = UE / (LABEL + '.log')
    log = logfile.read_text(encoding='utf-8-sig', errors='replace')
    markers = ['Engine Version: 5.8.2-56702186', f'gpu="{run["gpu"]}"', f'gpudriver="{run["driver"]}"',
               'Chosen D3D12 Adapter Id = 0', 'shaderplatform="PCD3D_SM6"',
               'Camera eye_cm=X=-777.000 Y=0.000 Z=205.000 pitch=2.06101 horizontal_FOV=76.69582 PP_MegaLights=1',
               'OBJ vertices=248222 normals=248222 faces=496392',
               'Registered 4096 movable point lights, allow_mega=4096, cast_shadows=4096, attenuation_cm=5000',
               'Begin profile viewport=3840x2160 rayTracing=1 warmup=64 frames=140',
               'CullLights 60x34x32 NumLights 4096 NumCaptures 0',
               'GenerateSamples DownsampleFactor:2x2 SamplesPerPixel:2x2',
               'HardwareRayTraceLightSamples Inline FarField:0 HairVoxel:0',
               f'Finished {LABEL} GPU stream samples=140 disjoint=0']
    for marker in markers:
        require(marker in log, 'UE missing ' + marker)
    settings = ['MegaLights.HardwareRayTracing=1', 'MegaLights.HardwareRayTracing.Inline=1',
                'MegaLights.DownsampleMode=2', 'MegaLights.NumSamplesPerPixel=4',
                'MegaLights.EnableForProject=1', 'MegaLights.Allowed=1', 'RayTracing=1',
                'RayTracing.Geometry.ProceduralMeshes=1', 'ScreenPercentage=100',
                'SecondaryScreenPercentage.GameViewport=100', 'DynamicRes.OperationMode=0',
                'DynamicGlobalIlluminationMethod=0', 'ReflectionMethod=0', 'AntiAliasingMethod=2',
                'VSync=0', 'GPUCsvStatsEnabled=1']
    observed = set(re.findall(r'^LogLueurs: Display: r\.([A-Za-z0-9.]+=[0-9.]+)\s*$', log, re.M))
    require(set(settings) <= observed, 'UE settings differ ' + str(set(settings)-observed))
    raw = read(history)
    # UE repeats the header and metadata after the samples. Optional trailing
    # events give some frame rows a different width, so index scopes by name.
    lines = profiler.read_text(encoding='utf-8-sig').splitlines()
    require(len(raw) == N and len(lines) == N+3 and lines[-2].startswith('EVENTS,')
            and lines[-1].startswith('[HasHeaderRowAtEnd],1,'), 'Unexpected UE profiler layout')
    csv_rows = list(csv.DictReader(lines[:-2], strict=True))
    require(len(csv_rows) == N, 'Missing UE profiler samples')
    frames = []
    for i, row in enumerate(raw):
        cycles = int(row['cycles64'])
        ms = cycles*1000/QPC
        require(int(row['sample']) == i and cycles > 0 and abs(ms-float(row['gpu_ms'])) < 1e-6,
                f'UE RHI frame {i} does not match the 10 MHz clock')
        frame = dict(method='ue', frame=i, frequency_hz=QPC, cycles64=cycles, gpu_ms=ms)
        for key, field in SCOPES.items():
            val = float(csv_rows[i][field])
            require(math.isfinite(val) and val >= 0, f'Invalid UE scope {field} at {i}')
            frame[key] = val
        frames.append(frame)
    evidence = ['ue  /  ' + LABEL, *markers, *['r.'+s for s in settings],
                'RHI cycles use the Windows 10 MHz performance counter.',
                'The CSV scope series has its own sample order. Matching indices need not be the same frame.']
    for key, field in SCOPES.items():
        require(statistics.median(r[key] for r in frames) > 0, 'Missing UE counter ' + field)
        zeros = [r['frame'] for r in frames if r[key] == 0]
        if zeros:
            evidence.append(f'{field} retained zero readings at zero-based indices {zeros}.')
    evidence.extend(provenance([history, profiler, logfile, UE / (LABEL + '.png')]))
    return frames, evidence


def summary(rows):
    times = sorted(row['gpu_ms'] for row in rows)
    median = statistics.median(times)
    p95 = times[math.ceil(.95*len(times))-1]
    result = dict(method=rows[0]['method'], n=len(times), median_ms=median, p95_ms=p95,
                  fps_at_median_ms=1000/median, lights=4096, width=3840, height=2160, warmup=64,
                  mean_ms=statistics.mean(times), fps_at_p95_ms=1000/p95)
    for field in ['trace_ms','rr_ms','film_ms','megalights_ms','light_grid_ms']:
        key = 'csv_'+field if rows[0]['method'] == 'ue' else field
        result[field] = statistics.median(row[key] for row in rows) if key in rows[0] else ''
    return result


def build():
    run = json.loads((DATA / 'run.json').read_text(encoding='utf-8-sig'))
    with (DATA / 'samples.csv').open(encoding='utf-8-sig', newline='') as f:
        require({int(row['qpc_hz']) for row in csv.DictReader(f)} == {QPC}, 'Unexpected host clock')
    sets = [dxr('pt', run), dxr('quality', run), unreal(run)]
    tables = [summary(rows) for rows, _ in sets]
    evidence = ['Champ 02  /  4,096-light follow-up runs', run['gpu'] + '  /  driver ' + run['driver'],
                '64 warm-up and 140 recorded frames per renderer. Each has one run.',
                'GPU MS uses DXR queue ticks or full Unreal RHI frame cycles.',
                'Summary pass columns report medians. FPS is the reciprocal of frame time only.',
                'SHA-256 digests identify the source captures. Raw machine-specific logs remain local.']
    for rows, notes in sets:
        evidence.extend(['', *notes])
    require(not any(re.search(r'[a-zA-Z]:[\\/]|(?:Users|home)[\\/]', s) for s in evidence),
            'Local path in evidence')
    save('context-frames.csv', (r for rows, _ in sets for r in rows), FRAME_KEYS)
    save('context.csv', tables, list(tables[0]))
    (DATA / 'context-evidence.txt').write_text('\n'.join(evidence)+'\n', encoding='utf-8')
    for row in tables:
        print(row['method'], row['n'], 'frames, median', row['median_ms'], 'ms, P95', row['p95_ms'], 'ms')


if __name__ == '__main__':
    build()
