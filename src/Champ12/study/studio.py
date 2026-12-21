"""Independent Studio quality study. Reserve original measurements and never reuse a stale shader."""
from pathlib import Path
import json,csv,subprocess,datetime,shutil,argparse,re
from collections import defaultdict
from PIL import Image
from run import ROOT,COUNTS,check,sha,telemetry,review,case,label
from reduce import save,summary

BIN=ROOT/'studio'/'bin'
EXE=BIN/'ChampStudio.exe'
def plan():
    groups=[]
    for i,n in enumerate([4096,128,2048,256,512,1,1024]):
        for mode,mask in [('standard',4),('detail',20)][::(-1 if i%2 else 1)]:
            groups.append(case('studio',mode,mask,n,3))
    groups.append(case('studio','cinema',52,4096,3,t=0,step=60/140))
    for trial in (1,2):
        for c in groups[::(1 if trial==1 else -1)]:yield dict(c,trial=trial)
def invoke(folder,c,gpu,signatures):
    base=folder/label(c)
    file=lambda ext:base.with_suffix('.'+ext)
    if not file('json').exists():
        check(not any(file(k).exists() for k in ('csv','log','png')),'Partial result, preserve it before resuming.')
        before=telemetry()
        check(before['name']==gpu,'Wrong adapter')
        cmd=[EXE,'--bench','--features',c['mask'],'--lights',c['lights'],'--width',3840,'--height',2160,
            '--time',c['time'],'--depth',c['depth'],'--step',c['step'],'--warmup',c['warmup'],'--frames',c['frames'],'--csv',file('csv')]
        if c['image']:cmd+=['--png',file('png')]
        utc=datetime.datetime.now(datetime.timezone.utc).isoformat()
        result=subprocess.run(list(map(str,cmd)),cwd=BIN,capture_output=True,encoding='utf-8',errors='replace',timeout=300)
        after=telemetry()
        file('log').write_text(result.stdout+'\n'+result.stderr,encoding='utf-8')
        check(not result.returncode and 'GPU '+gpu in result.stdout and after['name']==gpu,result.stderr[-500:])
        check('vertices=248222 triangles=496392 shadow_triangles=21080' in result.stdout,'Wrong scene')
        review(file('csv'),c)
        info=dict(case=c,signatures=signatures,before=before,after=after,utc=utc,csv=sha(file('csv')),png=sha(file('png')) if c['image'] else '')
        file('json').write_text(json.dumps(info,indent=2),encoding='utf-8')
        print(base.name,result.stdout.splitlines()[-1],flush=True)
    info=json.loads(file('json').read_text('utf-8'))
    check(info['case']==c and info['signatures']==signatures and info['before']['name']==gpu and info['csv']==sha(file('csv')),'Run changed')
    if c['image']:check(info['png']==sha(file('png')),'Image changed')
    return info,review(file('csv'),c)
def main():
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--gpu',required=True)
    cli.add_argument('--out',required=True,type=Path)
    cli.add_argument('--docs',required=True,type=Path)
    args=cli.parse_args()
    folder=args.out.resolve();folder.mkdir(parents=True,exist_ok=True)
    docs=args.docs.resolve();dest=docs/'data';dest.mkdir(parents=True,exist_ok=True)
    pics=docs/'studio';pics.mkdir(exist_ok=True)
    inputs={p.relative_to(BIN).as_posix():sha(p) for p in BIN.rglob('*') if p.is_file() and (p.suffix in ('.bin','.txt','.cso') or p==EXE)}
    check(telemetry()['name']==args.gpu,'Use the specified GPU')
    batches=defaultdict(list);samples=[];meta=[];raw=[]
    for c in plan():
        info,rows=invoke(folder,c,args.gpu,inputs)
        batches[c['mode'],c['lights']].append((c,rows))
        samples.extend(dict(run=label(c),**r) for r in rows)
        raw.append(dict(run=label(c),trial=c['trial'],**summary(c,[rows])))
        meta.append({k:info[k] for k in ('case','utc','before','after','csv')})
    table=[]
    for k,pair in batches.items():
        check(len(pair)==2,'Missing repeat')
        table.append(summary(pair[0][0],[rows for c,rows in pair]))
    table.sort(key=lambda t:(t['lights'],['standard','detail','cinema'].index(t['mode'])))
    check(len(samples)==4200 and len(table)==15,'Incomplete studio sweep')
    save(dest/'studio.csv',table);save(dest/'studio-runs.csv',raw);save(dest/'studio-samples.csv',samples)
    # Captures have their own process and never appear in the GPU timing table.
    captures={}
    for mask,time,lights in [(4,10,512),(20,10,512),(36,0,4096)]+[(52,t,4096) for t in (0,16,30,46,60)]+[(20,24,4096)]:
        c=case('still','studio',mask,lights,1,t=time,frames=1,warm=2,image=True)
        info,_=invoke(folder,c,args.gpu,inputs)
        file=folder/(label(c)+'.png')
        captures[file.name]=info['png']
        with Image.open(file) as im:
            check(im.size==(3840,2160),'Capture size')
            if mask in [4,20] and time==10:
                im.crop((1050,1550,2610,2108)).save(pics/('floor-'+('before' if mask==4 else 'after')+'.png'))
            if mask in [36,52] and time==0:
                im.crop((1630,1060,2570,1788)).save(pics/('body-'+('before' if mask==36 else 'after')+'.png'))
            if mask==52 and time!=60:
                im.convert('RGB').resize((1280,720),Image.Resampling.LANCZOS).save(pics/f'cinema-{time}.jpg',quality=95,subsampling=0)
            if mask==52 and time==0:first=info['png']
            if mask==52 and time==60:check(info['png']==first,'Animation seam')
    metadata=dict(gpu=args.gpu,signatures=inputs,runs=meta,captures=captures,art={p.name:sha(p) for p in pics.glob('*') if p.is_file()})
    (dest/'studio.json').write_text(json.dumps(metadata,indent=2),encoding='utf-8')
    print('Verified 30 paired batches, 4200 timed frames and identical first/last cycle images.')
if __name__=='__main__':main()
