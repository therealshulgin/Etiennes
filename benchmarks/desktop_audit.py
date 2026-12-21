"""Recompute the original desktop Studio campaign from the 22 bundled CSV files.

Run with Python 3.11+ or call audit(path_to_desktop). This offline check uses
the standard library. It does not open binaries, images, films or engine logs.
The SHA-256 list checks consistency of this copy. It cannot identify hardware.
"""
import csv
import hashlib
import io
import math
import re
import statistics
from collections import defaultdict
from fractions import Fraction
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1] / 'docs/data/desktop'
COUNTS = (1, 128, 256, 512, 1024, 2048, 4096)
FRAMES = 140
QPC = 10_000_000
GPU = 1_000_000_000
SIZES = {
    'Tables/API-STUDIO-pooled': 61, 'Tables/API-STUDIO-runs': 122,
    'Tables/API-STUDIO-ratios': 183, 'Tables/submission-gaps': 66,
    'Tables/image-pairs': 15, 'Tables/input-signatures': 98,
    'Tables/frame-counts': 3, 'Tables/cinema-continuity': 3600,
    'Engine/engine-conditions': 63, 'Engine/engine-runs': 67,
    'Engine/engine-evidence': 67, 'Engine/engine-profiler': 28,
    'Cinema/telemetry': 3600, 'Cinema/lamps': 3600, 'Cinema/cinematic-lamps': 3600,
    'Ramp/lamps': 1800, 'Ramp/clean-lamps': 1800, 'Ramp/showcase-lamps': 1800,
    'raw/api/samples': 12880, 'raw/api/studio-samples': 4200,
    'raw/engine/gpu-frames': 8400, 'raw/engine/ue-frames': 980,
}


def check(ok, message):
    if not ok:
        raise ValueError(message)


def load(root):
    lines = (root / 'sha256.txt').read_text(encoding='utf-8-sig').splitlines()
    hashes = {name: h for h, name in (line.split('  ', 1) for line in lines)}
    check(len(lines) == len(SIZES) and set(hashes) == {s+'.csv' for s in SIZES}, 'Manifest coverage')
    tables = {}
    for key, size in SIZES.items():
        name = key + '.csv'
        data = (root / name).read_bytes()
        check(hashlib.sha256(data).hexdigest() == hashes[name], 'Checksum mismatch in ' + name)
        reader = csv.DictReader(io.StringIO(data.decode('utf-8-sig')), strict=True)
        check(len(reader.fieldnames) == len(set(reader.fieldnames)), 'Duplicate column in ' + name)
        rows = list(reader)
        check(len(rows) == size and all(None not in r and None not in r.values() for r in rows),
              'Row count or width in ' + name)
        tables[key] = rows
    return tables


def number(x):
    value = float(x)
    check(math.isfinite(value), 'Non-finite number')
    return value


def compare(row, expected, label, tol=1e-8):
    for field, value in expected.items():
        cell = row[field]
        if isinstance(value, float):
            valid = math.isclose(number(cell), value, abs_tol=tol, rel_tol=1e-11)
        else:
            valid = cell == str(value)
        check(valid, f'{label} differs in {field}')


def index(rows, key):
    result = {key(r): r for r in rows}
    check(len(result) == len(rows), 'Duplicate record')
    return result


def group(rows, key):
    result = defaultdict(list)
    for r in rows:
        result[key(r)].append(r)
    return result


def p95(values):
    # Nearest rank over all source frames, including slow frames.
    return sorted(values)[(95*len(values)+99)//100 - 1]


def stats(values):
    return dict(median_ms=statistics.median(values), p95_ms=p95(values), mean_ms=statistics.mean(values))


def host_batch(rows, dx11=False):
    """Keep GPU queue ticks and CPU performance-counter ticks in separate domains."""
    start, end = int(rows[0]['batch_start']), int(rows[0]['batch_end'])
    check(0 < start < end, 'Invalid QPC batch')
    prior, last_gpu = start, 0
    metrics = defaultdict(list)
    for i, row in enumerate(rows):
        compare(row, dict(frame=i, qpc_hz=QPC, frequency_hz=GPU, batch_start=start, batch_end=end),
                'Frame clock')
        submit, done = int(row['submit_start']), int(row['submit_end'])
        check(prior <= submit < done <= end, 'CPU submission order')
        if i:
            metrics['gaps'].append(1000*(submit-prior)/QPC)
        metrics['submit_ms'].append(1000*(done-submit)/QPC)
        prior = done
        a, b, c, d, e = (int(row['t'+str(j)]) for j in range(5))
        check(last_gpu <= a <= b < c < d < e and (a == b) == dx11, 'GPU pass order')
        last_gpu = e
        metrics['gpu'].append(1000*(e-a)/GPU)
        if not dx11:
            metrics['field_ms'].append(1000*(b-a)/GPU)
        # Lighting includes field generation.
        metrics['lighting_ms'].append(1000*(c-a)/GPU)
        metrics['models_ms'].append(1000*(d-c)/GPU)
        metrics['resolve_ms'].append(1000*(e-d)/GPU)
    elapsed = (end-start)/QPC
    check(0 < (last_gpu-int(rows[0]['t0']))/GPU <= elapsed+.001, 'GPU span outside CPU batch')
    return metrics, elapsed


def pool(batches):
    values = defaultdict(list)
    for metrics, _ in batches:
        for field, sequence in metrics.items():
            values[field].extend(sequence)
    gpu, gaps = values.pop('gpu'), values.pop('gaps')
    result = stats(gpu)
    total = math.fsum(s for _, s in batches)
    result.update(frames=len(gpu), rounds=len(batches), elapsed_s=total, fps=len(gpu)/total,
                  equivalent_fps=1000/result['median_ms'], p95_equivalent_fps=1000/result['p95_ms'],
                  median_submit_gap_ms=statistics.median(gaps), p95_submit_gap_ms=p95(gaps),
                  field_ms='')
    result.update({k: statistics.median(v) for k, v in values.items()})
    return result


def configurations():
    # A key contains stage, mode, mask, width, lights and queue depth.
    for n in COUNTS:
        for mode, mask in [('dx11', 0), ('dx12', 0), ('fast', 4)]:
            yield 'main', mode, mask, 3840, n, 1
            if n in (128, 4096):
                for width in (1920, 3840):
                    yield 'main', mode, mask, width, n, 3
            if n == 4096:
                yield 'motion', mode, mask, 3840, n, 3
        yield 'studio', 'standard', 4, 3840, n, 3
        yield 'studio', 'detail', 20, 3840, n, 3
    yield 'studio', 'cinema', 52, 3840, 4096, 3
    for mask in (0, 4, 1, 7, 2, 8, 3, 6, 11, 5):
        yield 'ablation', 'dx12', mask, 3840, 4096, 1


def config(row, prefix=''):
    return (row[prefix+'stage'], row[prefix+'mode'], int(row[prefix+'mask']),
            int(row['width']), int(row['lights']), int(row[prefix+'depth']))


def comparison(a, b):
    stage, mode, mask, width, lights, depth = a
    other, new, variant, w, n, q = b
    if (width, lights) != (w, n):
        return
    if stage == other and depth == q:
        if stage in ('main', 'motion'):
            return {('dx11', 'dx12'): 'dx11_to_dx12', ('dx11', 'fast'): 'dx11_to_indexed',
                    ('dx12', 'fast'): 'dx12_to_indexed'}.get((mode, new))
        if stage == 'studio' and (mode, new) == ('standard', 'detail'):
            return 'standard_to_detail'
        if stage == 'ablation' and mask == 0 and variant:
            return 'shader_mask_0_to_variant'
    if stage == 'main' and mode == new:
        if other == 'main' and (depth, q) == (1, 3):
            return 'depth_1_to_3'
        if other == 'motion' and depth == q == 3:
            return 'static_to_motion'


def ratios(rows, values):
    expected = {(a, b, trial): comparison(a, b) for a in configurations() for b in configurations()
                if comparison(a, b) for trial in ('1', '2', 'pooled')}
    for row in rows:
        a, b, trial = config(row, 'reference_'), config(row, 'candidate_'), row['trial']
        ref, new = values[a, trial], values[b, trial]
        result = dict(comparison=expected.pop((a, b, trial)), frames_per_side=ref['frames'], height=a[3]*9//16)
        for field in ('median_ms', 'p95_ms', 'fps'):
            x, y = ref[field], new[field]
            result['reference_'+field], result['candidate_'+field] = x, y
            if field == 'fps':
                result.update(throughput_ratio=y/x, throughput_change_pct=100*(y/x-1),
                              throughput_regression=int(y < x))
            else:
                prefix = field.split('_')[0]
                result[prefix+'_time_ratio'] = x/y
                result[prefix+'_time_saved_pct'] = 100*(1-y/x)
                result[prefix+'_regression'] = int(y > x)
        compare(row, result, 'Paired ratio')
    check(not expected, 'Missing comparison')


def api(t):
    blocks = {}
    for key in ('raw/api/samples', 'raw/api/studio-samples'):
        for run, rows in group(t[key], lambda r: r['run']).items():
            check(run not in blocks and len(rows) == FRAMES and
                  run.startswith('studio-') == ('studio-' in key), 'Batch grouping')
            blocks[run] = rows
    reports = index(t['Tables/API-STUDIO-runs'] + t['Tables/API-STUDIO-pooled'],
                    lambda r: (config(r), r['trial']))
    gaps = index(t['Tables/submission-gaps'], lambda r: r['run'])
    values, order, windows = {}, defaultdict(list), []
    stalls = 0
    for key in configurations():
        stage, mode, mask, width, lights, depth = key
        cycle = 32 if stage == 'motion' else 60 if mode == 'cinema' else 0
        start = 0 if cycle else 24
        batches = []
        for trial in ('1', '2', 'pooled'):
            name = ''
            if trial != 'pooled':
                name = f'{stage}-{mode}-m{mask}-{width}-{lights}-q{depth}-r{trial}-s{start}'
                rows = blocks.pop(name)
                metrics, elapsed = host_batch(rows, mode == 'dx11')
                batches.append((metrics, elapsed))
                begin, end = int(rows[0]['batch_start']), int(rows[0]['batch_end'])
                order[stage, trial].append((begin, key))
                windows.append((begin, end))
                if stage == 'main':
                    slow = sum(x > 10 for x in metrics['gaps'])
                    compare(gaps.pop(name), dict(mode=mode, width=width, lights=lights, depth=depth,
                            trial=trial, frames=FRAMES, gpu_median_ms=statistics.median(metrics['gpu']),
                            cpu_submit_median_ms=statistics.median(metrics['submit_ms']),
                            median_gap_ms=statistics.median(metrics['gaps']), gaps_over_10ms=slow,
                            batch_wall_ms=1000*elapsed, measured_fps=FRAMES/elapsed), 'Gap table', 5.1e-7)
                    stalls += int(mode == 'dx11' and depth == 1 and slow == FRAMES-1)
            result = pool(batches if not name else batches[-1:])
            values[key, trial] = result
            compare(reports.pop((key, trial)), dict(run=name, height=width*9//16, warmup_per_round=64,
                    start_s=start, step_s=cycle/FRAMES, **result), 'API or Studio summary')
    check(not blocks and not reports and not gaps, 'Unmatched API or Studio records')
    windows.sort()
    check(all(a[1] <= b[0] for a, b in zip(windows, windows[1:])), 'Overlapping API batches')
    for stage in ('ablation', 'main', 'motion', 'studio'):
        a, b = [sorted(order[stage, trial]) for trial in ('1', '2')]
        check(a[-1][0] < b[0][0] and [k for _, k in a] == [k for _, k in reversed(b)],
              'Unexpected repeat order')
    ratios(t['Tables/API-STUDIO-ratios'], values)
    print('Recomputed 17,080 API and Studio frames, 122 batches, 61 pooled rows and 183 comparisons.')
    print(f'DX11 4K depth one had every inter-submit gap above 10 ms in {stalls} of 14 batches.')


def engine_stats(row, times):
    stats_ms = stats(times)
    compare(row, dict(n=len(times), fps_at_median_ms=1000/stats_ms['median_ms'],
                      fps_at_p95_ms=1000/stats_ms['p95_ms'], **stats_ms), 'Renderer summary')


def engine(t):
    methods = ('champ', 'exhaustive', 'pt', 'ris', 'quality', 'performance', 'native', 'resample', 'ue')
    rr = {'quality', 'performance', 'native', 'resample'}
    scopes = {'GPUTime': 'csv_gpu_ms', 'GPU/MegaLights': 'csv_megalights_ms',
              'GPU/LightGrid': 'csv_light_grid_ms', 'FrameTime': 'csv_frame_ms'}
    def key(r):
        return r['method'], int(r['lights']), r['run']
    raw = group(t['raw/engine/gpu-frames'] + t['raw/engine/ue-frames'], key)
    runs = index(t['Engine/engine-runs'], key)
    evidence = index(t['Engine/engine-evidence'], key)
    conditions = index(t['Engine/engine-conditions'], lambda r: (r['method'], int(r['lights'])))
    prof = index(t['Engine/engine-profiler'], lambda r: (int(r['lights']), r['scope']))
    for method in methods:
        for n in COUNTS:
            ue = method == 'ue'
            raster = method in ('champ', 'exhaustive')
            labels = [f'M{n}'] if ue else ['round1']
            if n == 4096 and method in ('champ', 'exhaustive', 'pt', 'quality'):
                labels.append('round2')
            pooled = []
            for label in labels:
                name = method, n, label
                rows, proof = raw.pop(name), evidence.pop(name)
                check(len(rows) == FRAMES, 'Incomplete engine batch')
                compare(proof, dict(renderer='UE 5.8.2' if ue else 'Measure12.exe' if raster else 'PT-RR.exe',
                        adapter='0' if ue else '', projections=(136 if method == 'champ' else n) if raster else '',
                        successful_rr_evaluations=204 if method in rr else ''), 'Engine evidence')
                for field in ('metadata', 'log', 'timing', 'profiler', 'png'):
                    value = proof[field+'_sha256']
                    check(value == '' if field == 'profiler' and not ue else re.fullmatch('[0-9a-f]{64}', value),
                          'Invalid engine digest')
                times, end = [], 0
                for i, r in enumerate(rows):
                    if ue:
                        # The RHI counter and CSV profiler are independent sample streams.
                        duration = 1000*int(r['cycles64'])/QPC
                        compare(r, dict(stream_index=i, frequency_hz=QPC, gpu_ms=duration), 'UE RHI')
                    else:
                        a, b, c, d = (int(r[f't{k}_ticks']) for k in range(4))
                        check(end <= a < b <= c < d and (b == c) == (method in ('pt','ris')),
                              'Renderer timestamp order')
                        end = d
                        duration = 1000*(d-a)/GPU
                        names = ('lighting_ms', 'models_ms', 'resolve_ms') if raster else ('trace_ms','rr_ms','film_ms')
                        passes = {k: 1000*v/GPU for k, v in zip(names, (b-a, c-b, d-c))}
                        compare(r, dict(frame=i, frequency_hz=GPU, total_ms=duration, **passes), 'Renderer clocks')
                    check(duration > 0, 'Nonpositive GPU duration')
                    times.append(duration)
                if ue:
                    for scope, column in scopes.items():
                        values = [number(r[column]) for r in rows]
                        check(min(values) > 0, 'Unexpected zero or negative UE CSV sample')
                        compare(prof.pop((n, scope)), dict(run=label, n=FRAMES, zero_index='', **stats(values)),
                                'UE CSV profiler')
                engine_stats(runs.pop(name), times)
                pooled.extend(times)
            record = conditions.pop((method, n))
            check(int(record['runs']) == len(labels), 'Incorrect engine repetitions')
            engine_stats(record, pooled)
    check(not any((raw, runs, evidence, conditions, prof)), 'Unmatched engine records')
    print('Recomputed 9,380 engine frames in 67 runs, 63 conditions and 28 separate UE profiler summaries.')


def replay_metrics(rows):
    check(len(rows)==3600,'Incomplete Cinema replay')
    metrics, elapsed = host_batch(rows)
    done = [int(rows[0]['batch_start'])] + [int(r['completed']) for r in rows]
    rates = []
    for i, r in enumerate(rows):
        check(done[i] <= done[i+1] <= int(r['batch_end']) and int(r['submit_end']) <= done[i+1]
              and done[max(0, i-2)] <= int(r['submit_start']), 'Depth-three completion order')
        # The first second shares the first complete window. Subsequent windows slide by one.
        last = max(60, i+1)
        first = last-60
        check(done[last] > done[first], 'Invalid rate window')
        rates.append(60*QPC/(done[last]-done[first]))
        compare(r, dict(lights=4096, features=52, width=3840, height=2160, depth=3,
                window_first=first, window_last=last-1, window_start_qpc=done[first],
                window_end_qpc=done[last], fps=rates[-1]), 'Cinema counter')
        check(abs(number(r['time'])-i/60) < .000003, 'Cinema pose clock')
    return metrics,elapsed


def cinema(t):
    rows = t['Cinema/telemetry']
    metrics,elapsed=replay_metrics(rows)
    prior = None
    for i, row in enumerate(t['Tables/cinema-continuity']):
        compare(row, dict(frame=i, seconds=i/60), 'Film timeline', 5.1e-7)
        gray = number(row['mean_gray'])
        check(0 <= gray <= 255, 'Grayscale range')
        delta = row['mean_abs_change_from_previous']
        if prior is None:
            check(not delta, 'First frame change')
        else:
            check(abs(gray-prior)-.00011 <= number(delta) <= 255, 'Inconsistent luminance change')
        prior = gray
    cuts = index(t['Tables/frame-counts'], lambda r: r['cut'])
    for cut in ('cinematic', 'clean', 'showcase'):
        is_movie = cut == 'cinematic'
        count = 3600 if is_movie else 1800
        folder = 'Cinema/' if is_movie else 'Ramp/'
        cue = t[folder+cut+'-lamps']
        check(cue == t[folder+'lamps'], 'Lamp cues disagree')
        lamps = [int(r['lights']) for r in cue]
        check([int(r['frame']) for r in cue] == list(range(count)), 'Lamp frame order')
        if is_movie:
            check(set(lamps) == {4096}, 'Cinema light count')
        else:
            check(lamps == sorted(lamps) and [lamps[60*s] for s in (0,2,4,6,8,10,12,16,20,24)]
                  == [1,8,64,128,256,512,1024,2048,4096,4096], 'Ramp cue')
        row = cuts[cut]
        compare(row, dict(mask=52 if is_movie else 20, video_frames=count, video_packets=count,
                distinct_video_pts=count, fps=60, width=3840, height=2160, duration_s=count//60,
                first_pts=0, drops=0, duplicates=0, first_lights=lamps[0], last_lights=lamps[-1],
                lamp_rows=count, codec='H.264 High', pixel_format='yuv420p',
                audio='Silent' if cut == 'clean' else 'AAC stereo 48 kHz',
                audio_duration_s='' if cut == 'clean' else count/60), 'Film summary')
        check(int(row['last_pts'])*Fraction(row['time_base']) == Fraction(count-1, 60)
              and re.fullmatch('[0-9a-f]{64}', row['sha256']), 'Film endpoint or checksum format')
    print(f'Cinema replay over 3,600 frames measured {len(rows)/elapsed:.2f} offscreen FPS, '
          f'{statistics.median(metrics["gpu"]):.6f} ms GPU median and {p95(metrics["gpu"]):.6f} ms P95.')


def supporting_tables(t):
    entries = index(t['Tables/input-signatures'], lambda r: r['input'])
    check(all(re.fullmatch('[0-9a-f]{64}', r['sha256']) for r in entries.values()), 'Invalid input digest')
    for asset in ['placement.txt'] + [f'{p}{i}.bin' for p in ('pose','ombre') for i in range(4)]:
        folders = ('studio/bin', 'EngineStudy/Bench/Champ12/bin', 'bin')
        check(len({entries['Kit/'+folder+'/'+asset]['sha256'] for folder in folders}) == 1,
              'Mesh signature mismatch')
    pairs = index(t['Tables/image-pairs'], lambda r: r['pair'])
    for r in pairs.values():
        x, y, w, h, count, changed, high, p99, peak = (
            int(r[k]) for k in 'left top width height pixels changed above_8 p99 peak'.split())
        check(0 <= x < x+w <= 3840 and 0 <= y < y+h <= 2160 and count == w*h
              and 0 <= high <= changed <= count and 0 <= p99 <= peak <= 255
              and 0 <= number(r['rms']) <= peak and bool(peak) == bool(changed), 'Image statistics')
        compare(r, dict(percent=100*changed/count), 'Changed pixels', 5.1e-7)
        if peak:
            check(x <= int(r['peak_x']) < x+w and y <= int(r['peak_y']) < y+h, 'Peak outside crop')
    for pair in ('Cinema seam', 'Champ vs fast', 'API baseline vs indexed'):
        check(pairs[pair]['changed'] == '0', 'Unexpected reported RGB difference')


def audit(root=None):
    tables = load(ROOT if root is None else Path(root))
    api(tables)
    engine(tables)
    cinema(tables)
    supporting_tables(tables)
    print('All 22 CSV checksums match. Media, device identity and engine logs remain outside this audit.')


if __name__ == '__main__':
    audit()
