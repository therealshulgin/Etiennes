"""Collect real samples from one GPU at a time. Never import another machine's measurements."""
from pathlib import Path
import argparse, csv, datetime, hashlib, json, os, platform, statistics, subprocess, sys
from itertools import product
from time import perf_counter

ROOT = Path(__file__).resolve().parents[1]
BIN = ROOT/'bin'
COUNTS = [1,128,256,512,1024,2048,4096]
VARIANTS = [0,4,1,7,2,8,3,6,11,5]
MODES = ['dx11','dx12','fast']
CLOCKS = 'name,driver_version,pstate,temperature.gpu,clocks.current.graphics,power.draw,utilization.gpu,memory.used'
HEADER = 'frame,frequency_hz,t0,t1,t2,t3,t4,qpc_hz,submit_start,submit_end,batch_start,batch_end'.split(',')
def check(v,msg):
    if not v:raise RuntimeError(msg)
def sha(file):
    return hashlib.sha256(file.read_bytes()).hexdigest()
def telemetry():
    p=subprocess.run(['nvidia-smi','--query-gpu='+CLOCKS,'--format=csv,noheader,nounits'],capture_output=True,encoding='utf-8',errors='replace',timeout=30)
    rows=list(csv.reader(p.stdout.splitlines(),skipinitialspace=True))
    check(not p.returncode and len(rows)==1 and len(rows[0])==8,'Expected one NVIDIA adapter and nvidia-smi')
    return dict(zip(CLOCKS.split(','),rows[0]))
def read(path):
    with path.open(encoding='ascii',newline='') as f:
        rd=csv.DictReader(f);check(rd.fieldnames==HEADER,'Unexpected CSV columns')
        return [{k:int(v) for k,v in r.items()} for r in rd]
def review(path,case):
    rows=read(path);check(len(rows)==case['frames'],'Missing frames')
    a=rows[0]
    for i,r in enumerate(rows):
        check(r['frame']==i and r['frequency_hz']>0 and r['qpc_hz']>0,'Invalid frame/clock')
        check(all(r[k]==a[k] for k in ('qpc_hz','batch_start','batch_end')),'Changed QPC window')
        check(r['batch_start']<=r['submit_start']<r['submit_end']<=r['batch_end'],'Submit outside trial')
        check(i==0 or rows[i-1]['submit_end']<=r['submit_start'],'Submit overlap')
        check(r['t0']<=r['t1']<r['t2']<r['t3']<r['t4'],'GPU intervals invalid')
        check((r['t0']==r['t1'])==(case['mode']=='dx11'),'Wrong field marker')
    return rows
def case(stage,mode,mask,lights=4096,depth=1,width=3840,trial=1,t=24,step=0,frames=140,warm=64,image=False,flags=()):
    return dict(stage=stage,mode=mode,mask=mask,lights=lights,depth=depth,width=width,height=width*9//16,
                trial=trial,time=t,step=step,frames=frames,warmup=warm,image=image,flags=list(flags))
def plan(stage,winner):
    masks={'dx11':0,'dx12':0,'fast':winner}
    if stage=='ablation':
        for rnd in [1,2]:
            for f in (VARIANTS if rnd==1 else VARIANTS[::-1]):
                yield case(stage,'dx12',f,trial=rnd)
    elif stage=='main':
        # Interleave the three methods and both queue depths. Repeat in exact reverse order.
        schedule=[]
        for i,(w,n,q) in enumerate([(3840,4096,3),(3840,128,1),(3840,2048,1),(1920,128,3),
            (3840,256,1),(3840,4096,1),(3840,1,1),(3840,512,1),(1920,4096,3),(3840,1024,1),(3840,128,3)]):
            for m in MODES[i%3:]+MODES[:i%3]:schedule.append((m,n,q,w))
        for rnd in (1,2):
            for m,n,q,w in (schedule if rnd==1 else schedule[::-1]):
                yield case(stage,m,masks[m],n,q,w,rnd,image=rnd==1 and q==1)
    elif stage=='motion':
        for rnd in (1,2):
            for m in (MODES if rnd==1 else MODES[::-1]):
                yield case(stage,m,masks[m],trial=rnd,depth=3,t=0,step=32/140)
    elif stage=='images':
        for t in (0,4,8,12,16,20,28,31.75):
            for m in ('dx12','fast'):
                yield case(stage,m,masks[m],t=t,frames=1,warm=1,image=True)
        for flag in ('--no-shadows','--no-gi','--individual'):
            for m in ('dx12','fast'):
                yield case(stage,m,masks[m],frames=1,warm=1,image=True,flags=[flag])
    else:raise ValueError(stage)
def label(c):
    return '{stage}-{mode}-m{mask}-{width}-{lights}-q{depth}-r{trial}-s{time}'.format(**c).replace('.','p')+''.join(c['flags'])
def run_one(folder,c,expected,signatures):
    base=folder/label(c)
    file=lambda ext:base.with_suffix('.'+ext)
    exe=BIN/('Champ11.exe' if c['mode']=='dx11' else 'Champ12.exe')
    if file('json').exists():
        info=json.loads(file('json').read_text('utf-8'))
        check(info['case']==c and info['signatures']==signatures and info['before']['name']==expected,'Run mismatch')
        check(info['csv']==sha(file('csv')) and (not c['image'] or info['png']==sha(file('png'))),'Existing result corrupted')
        review(file('csv'),c);return
    check(not any(file(k).exists() for k in ['csv','png','log']),'Partial run detected. Retain separately and resume. '+str(base))
    args=[exe,'--bench','--features',c['mask'],'--lights',c['lights'],'--width',c['width'],'--height',c['height'],
          '--time',c['time'],'--depth',c['depth'],'--step',c['step'],'--warmup',c['warmup'],'--frames',c['frames'],'--csv',file('csv'),*c['flags']]
    if c['image']:args.extend(['--png',file('png')])
    before=telemetry()
    check(before['name']==expected,'Unexpected GPU '+str(before))
    date=datetime.datetime.now(datetime.timezone.utc).isoformat()
    result=subprocess.run(list(map(str,args)),cwd=BIN,capture_output=True,encoding='utf-8',errors='replace',timeout=300)
    after=telemetry()
    file('log').write_text(result.stdout+'\n'+result.stderr,encoding='utf-8')
    check(result.returncode==0 and 'GPU '+expected in result.stdout and after['name']==expected,'Benchmark failed or wrong adapter. '+result.stdout[-300:]+result.stderr[-500:])
    rows=review(file('csv'),c)
    image=None
    if c['image']:
        from PIL import Image
        with Image.open(file('png')) as im:
            check(im.size==(c['width'],c['height']),'Unexpected PNG resolution');im.verify()
        image=sha(file('png'))
    metadata=dict(case=c,signatures=signatures,before=before,after=after,utc=date,csv=sha(file('csv')),png=image)
    file('json').write_text(json.dumps(metadata,indent=2),encoding='utf-8')
    a=rows[0]
    median=statistics.median((r['t4']-r['t0'])*1000/r['frequency_hz'] for r in rows)
    print(f"{label(c)}  {median:.3f} ms  {len(rows)*a['qpc_hz']/(a['batch_end']-a['batch_start']):.2f} offscreen FPS",flush=True)

def inputs():
    files=[f for f in BIN.rglob('*') if f.suffix.lower() in ('.exe','.bin','.txt','.cso','.hlsl')]
    return {f.relative_to(BIN).as_posix():sha(f) for f in sorted(files)}
if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('stage',choices=['ablation','main','motion','images','all','check'])
    cli.add_argument('--out',required=True,type=Path)
    cli.add_argument('--gpu',required=True,help='Exact adapter name from nvidia-smi')
    cli.add_argument('--winner',type=int,default=4,choices=[v for v in VARIANTS if v])
    args=cli.parse_args()
    folder=args.out.resolve()
    check(telemetry()['name']==args.gpu,'GPU mismatch')
    import numpy,PIL
    sig=inputs()
    check(all(f in sig for f in ('Champ11.exe','Champ12.exe','Defile.hlsl','placement.txt','shaders/FastRendre.cso')),'Incomplete kit')
    folder.mkdir(parents=True,exist_ok=True)
    identity=dict(gpu=args.gpu,driver=telemetry()['driver_version'],signatures=sig,os=platform.platform(),cpu=platform.processor())
    info=folder/'session.json'
    if info.exists():check(json.loads(info.read_text('utf-8'))==identity,'New build, OS or GPU. Start a fresh session.')
    else:info.write_text(json.dumps(identity,indent=2),encoding='utf-8')
    print(args.gpu,'verified',len(sig),'runtime files',flush=True)
    if args.stage=='check':sys.exit(0)
    import msvcrt
    with (folder/'session.lock').open('a+b') as lock:
        lock.seek(0);msvcrt.locking(lock.fileno(),msvcrt.LK_NBLCK,1)
        for stage in (['ablation','main','motion','images'] if args.stage=='all' else [args.stage]):
            for c in plan(stage,args.winner):run_one(folder,c,args.gpu,sig)
