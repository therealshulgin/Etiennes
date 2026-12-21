"""Interleave 14-frame pairs, with the same rest interval after both methods."""
from pathlib import Path
import csv,os,datetime,time,hashlib,subprocess,sys,statistics,math,io,json
from collections import defaultdict
root=Path(__file__).resolve().parents[1]
folder=root/'measurements/cross'
exe=root/'optStudy/paired/Paired.exe'
plan=[('pt',4096),('studio',4096),('pt',128),('pt',2048),('pt',256),('pt',1024),('pt',1),('pt',512)]
def read(f):
    with f.open('r',encoding='utf-8-sig',newline='') as src:return list(csv.DictReader(src))
def save(f,data):
    with f.open('w',encoding='utf8',newline='') as out:
        r=csv.DictWriter(out,fieldnames=list(data[0]),lineterminator='\n')
        r.writeheader()
        r.writerows(data)
def status():
    raw=subprocess.check_output(['nvidia-smi','--query-gpu=timestamp,temperature.gpu,clocks.current.sm,clocks.current.memory,clocks_event_reasons.sw_thermal_slowdown,utilization.gpu,power.draw,pstate','--format=csv,noheader,nounits'],text=True)
    fields=next(csv.reader(io.StringIO(raw),skipinitialspace=True))
    return dict(zip(('time_local','temperature_C','sm_mhz','memory_mhz','thermal','gpu_pct','watts','pstate'),fields,strict=True))
def run():
    folder.mkdir(exist_ok=True,parents=True)
    env={k:v for k,v in os.environ.items() if not k.startswith(('CHAMP_','STUDY_','PRISM_','DEFILE_'))}
    for control,n in plan:
        name=f'{control}-{n}'
        out=folder/(name+'.csv')
        meta=folder/(name+'.json')
        if meta.exists():
            assert json.loads(meta.read_text('utf8'))['hash']==hashlib.sha256(out.read_bytes()).hexdigest()
            continue
        assert not out.exists()
        cmd=[exe,'--lights',str(n),'--rest-ms','250','--csv',out]
        if control=='studio':cmd+=['--studio']
        elif (root/'EngineStudy/Bench/PT').exists() and not (root.parent/'Bench/PT').exists():cmd+=['--control-dir',root/'EngineStudy/Bench/PT']
        sensors=[]
        for i in range(4):
            point=status()
            sensors.append(point)
            if point['thermal']=='Not Active' and float(point['temperature_C'])<68:break
            time.sleep(2)
        print(name,'starting',sensors[-1],flush=True)
        started=datetime.datetime.now().astimezone().isoformat()
        result=subprocess.run(cmd,cwd=root,env=env,capture_output=True,text=True,timeout=180)
        (folder/(name+'.log')).write_text(result.stdout+'\n'+result.stderr,encoding='utf-8')
        if result.returncode:raise RuntimeError(result.stdout[-300:]+result.stderr[-300:])
        done=status()
        assert len(read(out))==560
        meta.write_text(json.dumps(dict(started=started,before=sensors,after=done,hash=hashlib.sha256(out.read_bytes()).hexdigest()),indent=2),encoding='utf8')
        print(name,'finished',done,flush=True)
def reduce():
    result=[];all_frames=[];sensors=[]
    for control,n in plan:
        name=f'{control}-{n}'
        source=folder/(name+'.csv')
        info=json.loads((folder/(name+'.json')).read_text('utf8'))
        assert hashlib.sha256(source.read_bytes()).hexdigest()==info['hash']
        sensors.extend([dict(control=control,lights=n,when='before',**info['before'][-1]),dict(control=control,lights=n,when='after',**info['after'])])
        records=read(source)
        assert len(records)==560
        spans=defaultdict(list)
        for i,r in enumerate(records):
            who=r['method']
            assert who in ('prism',control)
            assert int(r['width'])==3840 and int(r['height'])==2160 and int(r['lights'])==n
            start=int(r['t0'])
            end=int(r['t3' if who=='pt' else 't4'])
            t=1000*(end-start)/int(r['frequency_hz'])
            assert t>0 and abs(t-float(r['gpu_ms']))<1e-5
            spans[int(r['pair']),who].append(t)
            all_frames.append(dict(control=control,**r))
        medians={}
        for who in ('prism',control):
            batches=[spans[i,who] for i in range(1,21)]
            assert all(len(b)==14 for b in batches)
            medians[who]=list(map(statistics.median,batches))
        gains=[(right/left) for left,right in zip(medians['prism'],medians[control])]
        for who in ('prism',control):
            t=sorted(x for i in range(1,21) for x in spans[i,who])
            ms=statistics.median(t)
            result.append(dict(control=control,lights=n,method=who,frames=len(t),median_ms=ms,p95_ms=t[265],equivalent_fps=1000/ms,
                prism_wins=sum(g>1 for g in gains),median_ratio=statistics.median(gains)))
    save(folder/'cross.csv',result);save(folder/'cross-frames.csv',all_frames);save(folder/'cross-sensors.csv',sensors)
    for r in result:print(r)
if __name__=='__main__':
    if 'run' in sys.argv:run()
    reduce()
