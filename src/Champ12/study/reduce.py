"""Audit one completed run and turn the raw clocks into portable local report data."""
import argparse, csv, json, statistics, math, shutil, hashlib, re
from collections import defaultdict
from pathlib import Path
import numpy as np
from PIL import Image
from run import ROOT, COUNTS, MODES, HEADER, plan, label, check, sha, review, read, inputs, CLOCKS
med=statistics.median
def save(path,rows):
    with path.open('w',encoding='utf-8',newline='') as f:
        out=csv.DictWriter(f,fieldnames=rows[0].keys(),lineterminator='\n')
        out.writeheader()
        for row in rows:
            out.writerow({k:f'{v:.8f}' if isinstance(v,float) else v for k,v in row.items()})
def load(path):
    with path.open('r',encoding='utf-8-sig',newline='') as f:return list(csv.DictReader(f))
def summary(c,trials):
    data=[row for trial in trials for row in trial]
    dt=lambda a,b:[(r[b]-r[a])*1000/r['frequency_hz'] for r in data]
    ms=sorted(dt('t0','t4'))
    elapsed=math.fsum((batch[0]['batch_end']-batch[0]['batch_start'])/batch[0]['qpc_hz'] for batch in trials)
    return dict(mode=c['mode'],width=c['width'],height=c['height'],lights=c['lights'],depth=c['depth'],
        mask=c['mask'],frames=len(ms),rounds=len(trials),median_ms=med(ms),p95_ms=ms[math.ceil(.95*len(ms))-1],
        mean_ms=statistics.mean(ms),equivalent_fps=1000/med(ms),fps=len(ms)/elapsed,
        submit_ms=med((r['submit_end']-r['submit_start'])*1000/r['qpc_hz'] for r in data),
        field_ms=med(dt('t0','t1')) if c['mode']!='dx11' else '',lighting_ms=med(dt('t0','t2')),
        models_ms=med(dt('t2','t3')),resolve_ms=med(dt('t3','t4')))
def difference(source,reference):
    with Image.open(source) as a, Image.open(reference) as b:
        check(a.size==b.size==(3840,2160),'Capture dimensions')
        a.load();b.load()
        # Process horizontal strips to keep the counters and memory footprint bounded.
        histogram=np.zeros(256,dtype=np.int64)
        changed=0
        for top in range(0,a.height,128):
            region=(0,top,a.width,min(a.height,top+128))
            x=np.asarray(a.crop(region).convert('RGB'),dtype=np.int16)
            y=np.asarray(b.crop(region).convert('RGB'),dtype=np.int16)
            d=np.abs(x-y)
            changed+=np.count_nonzero(np.any(d!=0,axis=2))
            histogram+=np.bincount(d.ravel(),minlength=256)
        total=a.width*a.height
        check(histogram.sum()==total*3,'Incomplete histogram')
        return dict(rms=math.sqrt(float(histogram@np.arange(256,dtype=np.int64)**2)/(total*3)),
            p99=int(np.searchsorted(histogram.cumsum(),math.ceil(.99*total*3))),
            max_delta=int(np.nonzero(histogram)[0][-1]),changed_pct=100.*int(changed)/total)
def images(captures,dest):
    pics=dest.parent/'frames';pics.mkdir(exist_ok=True)
    records=[]
    for mode in MODES:
        pic=captures[mode,4096,24,'']
        target=pics/(mode+'.png')
        shutil.copyfile(pic,target)
        records.append(dict(file=target.name,sha256=sha(target),bytes=target.stat().st_size))
    save(dest/'captures.csv',records)
    comparison=[]
    for (mode,n,t,flags),source in captures.items():
        ref='dx11' if mode=='dx12' else 'dx12'
        if mode=='dx11' or (ref,n,t,flags) not in captures:continue
        reference=captures[ref,n,t,flags]
        delta=difference(source,reference)
        comparison.append(dict(mode=mode,reference=ref,lights=n,time=t,flags=flags,**delta,sha256=sha(source),reference_sha256=sha(reference)))
        print(mode,'vs',ref,n,t,flags,f"RMS {delta['rms']:.5f} max {delta['max_delta']}",flush=True)
    check(len(comparison)==25,'Missing visual comparisons')
    save(dest/'images.csv',comparison)
def build(source,docs,winner):
    dest=docs/'data';dest.mkdir(parents=True,exist_ok=True)
    session=json.loads((source/'session.json').read_text('utf-8'))
    session['winner']=winner
    check(session['signatures']==inputs(),'Runtime files changed since timing')
    cases=[];samples=[];telemetry=[];captures={};order=[];allocations=set()
    for stage,file in [('ablation','ablation'),('main','summary'),('motion','motion'),('images',None)]:
        groups=defaultdict(list)
        for c in plan(stage,winner):
            key=label(c)
            meta=json.loads((source/(key+'.json')).read_text('utf-8'))
            check(meta['case']==c and meta['signatures']==session['signatures'],'Run parameters or binaries differ')
            raw=source/(key+'.csv')
            check(sha(raw)==meta['csv'],'Raw clock checksum mismatch')
            rows=review(raw,c)
            log=(source/(key+'.log')).read_text('utf-8')
            check('GPU '+session['gpu'] in log,'Adapter log mismatch')
            if c['mode']!='dx11' and c['width']==3840:
                match=re.search(r'payload_bytes=(\d+) default_heap_bytes=(\d+)',log)
                check(match is not None,'Missing allocation log');allocations.add(tuple(map(int,match.groups())))
            if c['image']:
                pic=source/(key+'.png')
                check(sha(pic)==meta['png'],'PNG checksum mismatch')
                captures[c['mode'],c['lights'],c['time'],' '.join(c['flags'])]=pic
            if not file:continue
            for point in ['before','after']:
                s=meta[point]
                check(s['name']==session['gpu'] and s['driver_version']==session['driver'],'GPU or driver changed')
                telemetry.append(dict(run=key,point=point,utc_start=meta['utc'],**s))
            order.append((meta['utc'],key))
            samples.extend(dict(run=key,**r) for r in rows)
            cases.append(dict(run=key,stage=stage,trial=c['trial'],**summary(c,[rows])))
            groups[c['mode'],c['width'],c['lights'],c['depth'],c['mask']].append((c,rows))
        if file:
            table=[]
            for k,items in groups.items():
                check([c['trial'] for c,rows in items]==[1,2],'Missing paired round')
                table.append(summary(items[0][0],[rows for c,rows in items]))
            table.sort(key=lambda t:(t['depth'], -t['width'], t['lights'], MODES.index(t['mode']),t['mask']))
            save(dest/(file+'.csv'),table)
    check(len(samples)==12880 and len(cases)==92 and len(captures)==43,'Incomplete experiment')
    check(len(allocations)==1,'4K memory layout changed')
    session['payload_bytes'],session['default_heap_bytes']=allocations.pop()
    session['order']=[key for dt,key in sorted(order)]
    session['warmup']=64
    session['timed_frames']=len(samples)
    session['start_utc']=min(order)[0]
    session['last_run_utc']=max(order)[0]
    (dest/'run.json').write_text(json.dumps(session,indent=2),encoding='utf-8')
    save(dest/'samples.csv',samples);save(dest/'runs.csv',cases);save(dest/'telemetry.csv',telemetry)
    images(captures,dest)
    historical=ROOT/'study'/'historical.csv'
    if historical.exists():shutil.copyfile(historical,dest/'historical.csv')
    keys=['summary','ablation','motion','images','historical','runs']
    payload={k:load(dest/(k+'.csv')) for k in keys if (dest/(k+'.csv')).exists()}
    payload['run']=session
    (dest/'results.js').write_text('window.CHAMP = '+json.dumps(payload,ensure_ascii=True,indent=2)+';\n',encoding='utf-8')
    print(len(samples),'samples',len(cases),'runs',len(captures),'validated images')
if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('source',type=Path)
    cli.add_argument('--docs',required=True,type=Path)
    cli.add_argument('--winner',type=int,default=4)
    args=cli.parse_args()
    build(args.source.resolve(),args.docs.resolve(),args.winner)
