"""Reproduce the RTX 4090 comparison with per-block GPU and host clocks."""
import csv, statistics, math, hashlib
from pathlib import Path
from collections import defaultdict

DATA=Path(__file__).resolve().parents[1]/'docs/data'
def rows(file):
    with (DATA/file).open(encoding='utf-8-sig',newline='') as f:return list(csv.DictReader(f))

def results():
    groups=defaultdict(list)
    for r in rows('prism4090/cross-frames.csv'):
        groups[r['control'], int(r['lights']), int(r['pair']), r['method']].append(r)
    if len(groups)!=320:raise ValueError('Missing paired blocks')
    for control,n in [('pt',n) for n in (1,128,256,512,1024,2048,4096)]+[('studio',4096)]:
        def clock(pair,m):
            data=groups[control,n,pair,m]
            if len(data)!=14:raise ValueError('Block length')
            t='t3' if m=='pt' else 't4'
            ms=statistics.median(1000*(int(r[t])-int(r['t0']))/int(r['frequency_hz']) for r in data)
            origins={(int(r['batch_start']),int(r['batch_end']),int(r['qpc_hz'])) for r in data}
            if len(origins)!=1:raise ValueError('Inconsistent time window')
            start,end,qpc=origins.pop()
            return ms,(end-start)/qpc
        a,b=([clock(i,m) for i in range(1,21)] for m in ['prism',control])
        saves=[100*(1-x[0]/y[0]) for x,y in zip(a,b)]
        yield dict(control=control, lights=n, pairs=20, frames_per_method=280,
            gpu_wins=sum(x>0 for x in saves),
            host_wins=sum(x[1]<y[1] for x,y in zip(a,b)),
            median_gpu_saved_pct=statistics.median(saves),min_gpu_saved_pct=min(saves),
            max_gpu_saved_pct=max(saves),
            prism_host_fps=280/sum(x[1] for x in a),control_host_fps=280/sum(x[1] for x in b))
def check():
    expected=list(results())
    recorded=rows('pairs4090.csv')
    if len(expected)!=len(recorded):raise ValueError('Incomplete pair report')
    for a,b in zip(expected,recorded):
        if a['control']!=b['control'] or not all(math.isclose(float(b[k]),v,abs_tol=1e-8,rel_tol=1e-10) for k,v in a.items() if k!='control'):
            raise ValueError('Timing mismatch for '+str(a['lights']))
    setup=rows('setup4090.csv')
    runs={r['run'] for r in rows('prism4090/runs.csv') if r['mode']=='prism'}
    if len(setup)!=16 or runs!={r['run'] for r in setup} or any(int(r['lit_vertices'])!=123569 or int(r['total_vertices'])!=248222 for r in setup):
        raise ValueError('Incomplete camera setup log')
    ms=statistics.median(float(r['preparation_ms']) for r in setup)
    if not math.isclose(ms,25.99645,abs_tol=1e-7):raise ValueError('Setup median')
    print(f"RTX 4090 at 4,096 vs raw DXR, {expected[-2]['gpu_wins']}/20 GPU wins and {expected[-2]['host_wins']}/20 host wins. Camera setup median {ms:.3f} ms.")
if __name__=='__main__':check()
