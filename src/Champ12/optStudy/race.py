"""Reversible 4K light sweep and Cinema pass, one process at a time.

python -B race.py plan
python -B race.py check
python -B race.py run --gpu "NVIDIA GeForce RTX 3080 Laptop GPU" --out measurements
python -B race.py audit --out measurements

Only run starts a renderer or queries the GPU. Repeat run to resume. A successful
batch is published atomically under raw/. Interrupted attempts stay in .pending-*
directories for diagnosis. Audit checks the archived session without the engines.
Requires Python 3.11+ and, for acquisition, Windows with one NVIDIA adapter.
"""
import argparse
import csv
import hashlib
import json
import math
import os
import platform
import re
import statistics
import subprocess
import tempfile
from collections import defaultdict
from datetime import datetime, timezone
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
BENCH = ROOT.parent / 'Bench'
EXE = {'studio': ROOT / 'studio/bin/ChampStudio.exe',
       'prism': ROOT / 'Prism/studio/bin/ChampStudio.exe',
       'pt': BENCH / 'PT/PT.exe'}
COUNTS = (1, 128, 256, 512, 1024, 2048, 4096)
FRAMES, WARM, QPC = 140, 64, 10_000_000
TICKS = 't0 t1 t2 t3 t4'.split()
HOST = 'qpc_hz submit_start submit_end batch_start batch_end'.split()
DX_HEADER = ['frame', 'frequency_hz', *TICKS, *HOST]
PT_HEADER = 'frame trace_ms rr_ms film_ms total_ms frequency_hz t0_ticks t1_ticks t2_ticks t3_ticks'.split()
SENSORS = ('name,driver_version,uuid,pstate,temperature.gpu,clocks.current.graphics,'
           'clocks.current.memory,power.draw,utilization.gpu,memory.used')
STAGES = 'submit_ms field_ms lighting_ms models_ms resolve_ms trace_ms rr_ms film_ms'.split()
ENV = {k: v for k, v in os.environ.items()
       if not k.upper().startswith(('CHAMP_', 'DEFILE_', 'MARBRE_', 'STUDY_', 'PRISM_'))}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def digest(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def utc():
    return datetime.now(timezone.utc).isoformat()


def plan():
    """Round 2 reverses every item, including the two Cinema runs."""
    sweep = []
    methods = tuple(EXE)
    for i, count in enumerate(COUNTS):
        j = i % len(methods)
        for mode in methods[j:] + methods[:j]:
            sweep.append(('fixed', mode, count))
    sweep.extend(('cinema', mode, 4096) for mode in ('studio', 'prism'))
    for i, (stage, mode, n) in enumerate(sweep + sweep[::-1]):
        trial = 1 + (i >= len(sweep))
        moving = stage == 'cinema'
        yield dict(run=f'{i+1:02d}-{stage}-{mode}-{n}-r{trial}', order=i+1,
                   stage=stage, mode=mode, lights=n, trial=trial,
                   width=3840, height=2160, depth=3 if moving else 1,
                   mask=52 if moving else (20 if mode != 'pt' else ''),
                   time=0 if moving else 24, step=60/FRAMES if moving else 0,
                   warmup=WARM, frames=FRAMES)


def command(c):
    args = ['--width', c['width'], '--height', c['height'], '--lights', c['lights'],
            '--frames', c['frames'], '--warmup', c['warmup']]
    if c['mode'] == 'pt':
        # The frozen scene is t=24. PT.cpp waits for a fence after every frame.
        # Omit --rr, --accumulate, --out and --sequence, including the last frame.
        args += ['--bounces', 1, '--seed', 1729]
    else:
        args = ['--bench', '--features', c['mask'], *args, '--time', c['time'],
                '--step', c['step'], '--depth', c['depth'], '--csv', 'samples.csv']
    return list(map(str, args))


def signatures():
    assets = ['placement.txt'] + [f'{name}{i}.bin' for name in ('pose', 'ombre') for i in range(4)]
    inputs = {}
    for mode, exe in EXE.items():
        if mode == 'pt':
            paths = [exe, exe.parent / 'Trace.cso', exe.parent / 'Film.cso',
                     BENCH / 'scene/defile.obj', BENCH / 'scene/lights.csv']
            base = BENCH
        else:
            base = exe.parent
            paths = [exe, *(base / a for a in assets), *(base / 'shaders').glob('*.cso')]
            require({'DetailDirect.cso', 'DetailFilm.cso', 'DetailOmbre.cso', 'Cinema.cso'}
                    <= {p.name for p in paths}, 'Missing detailed shaders for ' + mode)
        inputs[mode] = {p.relative_to(base).as_posix(): digest(p) for p in sorted(paths)}
    for name in assets:
        require(inputs['studio'][name] == inputs['prism'][name], 'Scene mismatch in ' + name)
    require(inputs['studio'] != inputs['prism'], 'Both Studio builds are identical')
    return inputs


def telemetry():
    result = subprocess.run(['nvidia-smi', '--query-gpu=' + SENSORS, '--format=csv,noheader,nounits'],
                            capture_output=True, encoding='utf-8', timeout=30, check=True)
    rows = list(csv.reader(result.stdout.splitlines(), skipinitialspace=True))
    keys = SENSORS.split(',')
    require(len(rows) == 1 and len(rows[0]) == len(keys), 'Expected one NVIDIA adapter')
    info = dict(zip(keys, map(str.strip, rows[0])))
    uid = info.pop('uuid')
    require(uid.startswith('GPU-') and info['driver_version'], 'Missing adapter identity')
    info['adapter_sha256'] = hashlib.sha256(uid.encode()).hexdigest()
    return info


def identity(snapshot):
    return dict(gpu=snapshot['name'], driver=snapshot['driver_version'],
                adapter_sha256=snapshot['adapter_sha256'])


def pt_csv(log):
    require(log.count('BEGIN_CSV') == log.count('END_CSV') == 1, 'Expected exactly one PT CSV')
    body = log.split('BEGIN_CSV')[1].split('END_CSV')[0]
    return '\n'.join(line for line in body.splitlines() if line.strip()) + '\n'


def review(c, gpu, log, raw):
    """Reconstruct all timings from integer counters before computing any rates."""
    pt = c['mode'] == 'pt'
    name = c['run']
    header = PT_HEADER if pt else DX_HEADER
    reader = csv.DictReader(raw.splitlines(), strict=True)
    require(reader.fieldnames == header, name + ' unexpected header')
    rows = list(reader)
    require(len(rows) == FRAMES, name + ' invalid sample count')
    hz = int(rows[0]['frequency_hz'])
    require(hz > 0, name + ' invalid clock')
    info = {}
    if pt:
        require(raw.splitlines() == pt_csv(log).splitlines(), name + ' CSV differs from log')
        markers = [f'GPU {gpu} D3D12 DXR 1.1',
                   f'vertices=248222 triangles=496392 lights={c["lights"]} intensity_Y=',
                   f'input=3840x2160 output=3840x2160 bounces=1 warmup={WARM} frames={FRAMES} '
                   f'rr=0 accumulate=0 seed=1729 frequency_hz={hz}']
    else:
        markers = [f'GPU {gpu}\n',
                   'Champ12 mask={mask} depth={depth} lights={lights} individual=0 shadows=1 gi=1 '
                   'warmup={warmup} frames={frames} time={time} step={step:g}\n'.format(**c),
                   'Scene 3840x2160 vertices=248222 triangles=496392 shadow_triangles=21080']
        allocation = re.search(r'payload_bytes=(\d+) default_heap_bytes=(\d+)', log)
        require(allocation, name + ' missing memory report')
        info.update(payload_bytes=int(allocation[1]), default_heap_bytes=int(allocation[2]))
    for marker in markers:
        require(marker in log, name + ' missing ' + marker.strip())
    frames = []
    end = submit = 0
    for i, source in enumerate(rows):
        msg = f'{name} frame {i}'
        require(None not in source and all(source.values()), msg + ' wrong CSV width or empty cell')
        require(int(source['frame']) == i and int(source['frequency_hz']) == hz, msg + ' order or clock')
        ticks = [int(source[t+'_ticks' if pt else t]) for t in TICKS[:4 if pt else 5]]
        require(ticks[0] > 0 and ticks[0] >= end and ticks[-1] < 2**64, msg + ' overlapping GPU frames')
        end = ticks[-1]
        ms = lambda a, b: (ticks[b]-ticks[a])*1000/hz
        measured = dict(gpu_ms=ms(0, -1))
        if pt:
            require(ticks[0] < ticks[1] == ticks[2] < ticks[3], msg + ' raw DXR pass order')
            measured.update(trace_ms=ms(0, 1), rr_ms=ms(1, 2), film_ms=ms(2, 3))
            for k, value in measured.items():
                column = 'total_ms' if k == 'gpu_ms' else k
                require(abs(float(source[column])-value) < 1e-6, msg + ' inconsistent ' + column)
            host = {}
        else:
            require(all(x < y for x, y in zip(ticks, ticks[1:])), msg + ' DX12 pass order')
            host = {k: int(source[k]) for k in HOST}
            a, b = host['batch_start'], host['batch_end']
            require(host['qpc_hz'] == QPC and all(source[k] == rows[0][k] for k in HOST[-2:]),
                    msg + ' changed QPC window or invalid frequency')
            require(0 < a <= host['submit_start'] < host['submit_end'] <= b
                    and submit <= host['submit_start'], msg + ' invalid CPU submit')
            submit = host['submit_end']
            measured.update(submit_ms=(submit-host['submit_start'])*1000/QPC,
                            field_ms=ms(0, 1), lighting_ms=ms(0, 2),
                            models_ms=ms(2, 3), resolve_ms=ms(3, 4))
        frames.append(dict(frame=i, time_seconds=c['time']+i*c['step'], frequency_hz=hz,
                           **dict(zip(TICKS, ticks)), **host, **measured))
    info.update(frequency_hz=hz, first_tick=frames[0]['t0'], last_tick=end,
                queue_seconds=(end-frames[0]['t0'])/hz)
    values = sorted(r['gpu_ms'] for r in frames)
    median = statistics.median(values)
    if pt:
        checks = dict(median_ms=median, p95_ms=values[math.ceil(.95*FRAMES)-1],
                      gpu_fps_from_median=1000/median)
    else:
        elapsed = (b-a)/QPC
        require(info['queue_seconds'] <= elapsed*1.005 + .001, name + ' GPU timestamps exceed QPC batch')
        info.update(batch_seconds=elapsed, batch_start=a, batch_end=b, qpc_hz=QPC)
        checks = dict(median_gpu_ms=median, offscreen_fps=FRAMES/elapsed)
    for key, value in checks.items():
        match = re.search(r'\b'+key+r'=([\d.]+)', log)
        require(match and abs(float(match[1])-value) < (.000001 if pt else .000051),
                name + ' log disagrees with derived ' + key)
    return info, frames


def collect(folder, c, session):
    mode, exe = c['mode'], EXE[c['mode']]
    target = folder / 'raw' / c['run']
    attempt = Path(tempfile.mkdtemp(prefix='.pending-'+c['run']+'-', dir=target.parent))
    print('Starting', c['run'], flush=True)
    before = telemetry()
    require(identity(before) == session['adapter'], 'Adapter or driver changed')
    args = command(c)
    cmd = [str(exe), *args]
    if mode != 'pt':
        cmd[-1] = str(attempt / 'samples.csv')
    started = utc()
    result = subprocess.run(cmd, cwd=exe.parent, env=ENV, capture_output=True,
                            encoding='utf-8', errors='replace', timeout=600)
    ended = utc()
    log = result.stdout + '\n' + result.stderr
    (attempt / 'output.log').write_text(log, encoding='utf-8')
    after = telemetry()
    require(identity(after) == session['adapter'], 'Adapter or driver changed')
    require(result.returncode == 0, f'{attempt.name} failed: {log[-750:]}')
    if mode == 'pt':
        (attempt / 'samples.csv').write_text(pt_csv(log), encoding='ascii')
    review(c, before['name'], log, (attempt / 'samples.csv').read_text('ascii'))
    require(signatures() == session['inputs'], 'Runtime files changed while timing')
    meta = dict(case=c, args=args, started=started, ended=ended, before=before, after=after,
                session_sha256=digest(folder / 'session.json'),
                hashes={k: digest(attempt / k) for k in ('samples.csv', 'output.log')})
    (attempt / 'meta.json').write_text(json.dumps(meta, indent=2)+'\n', encoding='utf-8')
    attempt.rename(target)


def read_batch(folder, c, session):
    path = folder / 'raw' / c['run']
    meta = json.loads((path / 'meta.json').read_text('utf-8'))
    require(meta['case'] == c and meta['args'] == command(c)
            and meta['session_sha256'] == digest(folder / 'session.json'), c['run'] + ' settings changed')
    for point in ['before', 'after']:
        require(identity(meta[point]) == session['adapter'], 'Adapter or driver mismatch')
    for k in ('samples.csv', 'output.log'):
        require(digest(path / k) == meta['hashes'][k], c['run'] + ' modified ' + k)
    log = (path / 'output.log').read_text('utf-8')
    info, rows = review(c, session['adapter']['gpu'], log, (path / 'samples.csv').read_text('ascii'))
    return meta, info, rows


def summary(c, batches):
    rows = [r for info, frames in batches for r in frames]
    gpu = sorted(r['gpu_ms'] for r in rows)
    med = statistics.median(gpu)
    n = len(gpu)
    pct = lambda p: gpu[(p*n+99)//100-1]
    wall = math.fsum(info.get('batch_seconds', 0.) for info, frames in batches)
    span = math.fsum(info['queue_seconds'] for info, frames in batches)
    medians = [statistics.median(r['gpu_ms'] for r in frames) for info, frames in batches]
    record = {k: c[k] for k in ('stage','mode','lights','width','height','depth','mask','time','step','warmup')}
    record.update(frames=n, rounds=len(batches), median_ms=med, mean_ms=statistics.mean(gpu),
                  p05_ms=pct(5), p95_ms=pct(95), p99_ms=pct(99), stddev_ms=statistics.pstdev(gpu),
                  mad_ms=statistics.median(abs(x-med) for x in gpu),
                  round_spread_ms=max(medians)-min(medians) if len(medians)>1 else '',
                  equivalent_fps=1000/med, fps=n/wall if wall else '', queue_fps=n/span)
    for k in STAGES:
        record[k] = statistics.median(r[k] for r in rows) if k in rows[0] else ''
    return record


def save(path, rows):
    columns = list(dict.fromkeys(k for row in rows for k in row))
    temp = path.with_suffix('.tmp')
    with temp.open('w', encoding='utf-8', newline='') as f:
        writer = csv.DictWriter(f, fieldnames=columns, lineterminator='\n')
        writer.writeheader()
        for row in rows:
            writer.writerow({k: f'{v:.12f}' if isinstance(v, float) else v for k, v in row.items()})
    temp.replace(path)


def process(folder, session, acquire, limit=None):
    require(session.get('protocol') == 'champ-prism-v1' and session['plan'] == list(plan()), 'Plan mismatch')
    samples, runs, sensors = [], [], []
    groups = defaultdict(list)
    previous, hz = None, None
    for c in plan():
        label = c['run']
        if acquire and not (folder / 'raw' / label).exists():
            if limit == 0:
                print('Paused after', len(runs), 'verified runs. Repeat run to continue.')
                return
            collect(folder, c, session)
            if limit is not None:
                limit -= 1
        meta, info, frames = read_batch(folder, c, session)
        start, end = [datetime.fromisoformat(meta[k]) for k in ('started', 'ended')]
        require((previous is None or start >= previous) and end > start, label + ' batches out of order')
        previous = end
        hz = hz or info['frequency_hz']
        require(info['frequency_hz'] == hz, 'Queue frequency changed')
        prefix = {k: c[k] for k in ('run','order','trial','stage','mode','lights','depth')}
        for point in ('before', 'after'):
            sensors.append(dict(**prefix, point=point, started=start.isoformat(), ended=end.isoformat(),
                                **meta[point]))
        samples.extend(dict(**prefix, **row) for row in frames)
        metrics = summary(c, [(info, frames)])
        runs.append(dict(run=label, order=c['order'], trial=c['trial'], started=start.isoformat(),
                         ended=end.isoformat(), **metrics, **info, csv_sha256=meta['hashes']['samples.csv']))
        groups[c['stage'], c['lights'], c['mode']].append((c, info, frames))
        print(f'{label}  {metrics["median_ms"]:.4f} ms  P95 {metrics["p95_ms"]:.4f} ms', flush=True)
    tables = []
    for key, pair in groups.items():
        require([c['trial'] for c, info, frames in pair] == [1, 2], str(key) + ' unpaired trial')
        tables.append(summary(pair[0][0], [(info, frames) for c, info, frames in pair]))
    tables.sort(key=lambda t: (t['stage'] != 'fixed', t['lights'], tuple(EXE).index(t['mode'])))
    require((len(runs),len(samples),len(tables)) == (46,6440,23), 'Incomplete sweep')
    save(folder / 'summary.csv', tables)
    save(folder / 'runs.csv', runs)
    save(folder / 'samples.csv', samples)
    save(folder / 'telemetry.csv', sensors)
    print('Validated 46 batches and 6440 timed frames in', folder)


def run(folder, expected, limit):
    import msvcrt
    folder.mkdir(parents=True, exist_ok=True)
    marker = folder / 'session.json'
    require(marker.exists() or not any(p.name != 'session.lock' for p in folder.iterdir()),
            'Choose an empty directory for a new study')
    with (folder / 'session.lock').open('a+b') as lock:
        lock.seek(0)
        msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
        inputs = signatures()
        adapter = identity(telemetry())
        require(adapter['gpu'] == expected, 'Unexpected adapter ' + adapter['gpu'])
        session = dict(protocol='champ-prism-v1', adapter=adapter, os=platform.platform(),
                       cpu=platform.processor(), inputs=inputs, plan=list(plan()),
                       notes=['Raw DXR uses one camera sample, one diffuse bounce and a per-frame fence.',
                              'Studio and Prism report QPC throughput in fps. PT has no QPC batch clock.',
                              'queue_fps uses first-to-last GPU timestamps including interframe gaps.',
                              'equivalent_fps is 1000 / median_ms. The two rounds are pooled.',
                              'lighting_ms includes field_ms. PT uses t3 as its last timestamp.',
                              'Cinema steps through a 60-second cycle. It is not paced playback.'])
        if marker.exists():
            require(json.loads(marker.read_text('utf-8')) == session,
                    'Build, machine or configuration changed. Start a new session.')
        else:
            marker.write_text(json.dumps(session, indent=2)+'\n', encoding='utf-8')
        (folder / 'raw').mkdir(exist_ok=True)
        process(folder, session, True, limit)


def main():
    cli = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    cli.add_argument('action', choices=('plan', 'check', 'run', 'audit'))
    cli.add_argument('--out', type=Path, default=ROOT / 'measurements/race')
    cli.add_argument('--gpu', help='Exact NVIDIA adapter name, required for run')
    cli.add_argument('--limit', type=int, help='Pause after this many additional batches')
    args = cli.parse_args()
    if args.action == 'plan':
        for c in plan():
            print(c['run'], EXE[c['mode']].name, *command(c))
    elif args.action == 'check':
        for mode, files in signatures().items():
            print(mode, len(files), 'runtime files', files[EXE[mode].name if mode != 'pt' else 'PT/PT.exe'])
    elif args.action == 'audit':
        folder = args.out.resolve()
        process(folder, json.loads((folder / 'session.json').read_text('utf-8')), False)
    else:
        if not args.gpu or (args.limit is not None and args.limit < 1):
            cli.error('run requires --gpu and a positive --limit if specified')
        run(args.out.resolve(), args.gpu, args.limit)


if __name__ == '__main__':
    main()
