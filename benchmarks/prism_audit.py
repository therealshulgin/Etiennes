"""Independent counter audit. Input hashes attest to the recorded files, not hardware identity."""
from pathlib import Path
from datetime import datetime
import math,statistics,collections,json,csv,hashlib

if __package__:
    from .desktop_audit import replay_metrics
else:
    from desktop_audit import replay_metrics

DATA=Path(__file__).resolve().parents[1]/'docs/data'
LAPTOP='NVIDIA GeForce RTX 3080 Laptop GPU'
DESKTOP='NVIDIA GeForce RTX 4090'
COUNTS=(1,128,256,512,1024,2048,4096)
CROSS=(('pt',4096),('studio',4096),('pt',128),('pt',2048),('pt',256),('pt',1024),('pt',1),('pt',512))
def check(test,msg):
    if not test:raise ValueError(msg)
def read(folder,name):
    with (folder/(name+'.csv')).open(encoding='utf-8-sig',newline='') as f:
        reader=csv.DictReader(f,strict=True,skipinitialspace=True)
        rows=list(reader)
        check(reader.fieldnames and len(set(reader.fieldnames))==len(reader.fieldnames),name+' header')
        check(all(None not in row and None not in row.values() for row in rows),name+' CSV width')
        return rows
def near(record,key,value):
    num=float(record[key])
    check(math.isfinite(num) and math.isclose(num,value,rel_tol=1e-8,abs_tol=1e-8),key+' does not match the clocks')
def matrix_plan():
    """Reconstruct the 93 stills and 52 first frames after state changes."""
    def pose(label,mask,n,frame,shadows=1,gi=1,individual=0,group=0,power=0,warmup=0):
        eligible=int(bool(mask&16) and shadows and not group and not individual)
        return (label,mask,n,frame,shadows,gi,individual,group,power,eligible,warmup)
    classic={(1,0),(512,600),(4096,1919),(4096,1920)}
    classic.update((n,1440) for n in (1,8,*COUNTS[1:]))
    classic.update((4096,i) for i in range(0,1920,240))
    for i,n in enumerate((8,64,*COUNTS[1:])):
        classic.update((n+d,90+218*i+d) for d in (-1,0,1) if n+d<=4096)
    cinema={*range(0,3601,120),1,3599}
    for frame in (960,1800,2760):
        cinema.update((frame-1,frame+1))
    for threshold in (.02,.07,.985):
        edge=3600*math.acos(1-2*threshold)/(2*math.pi)
        for i in (math.floor(edge),math.ceil(edge)):cinema.update((i,3600-i))
    for mask,poses in ((20,sorted(classic)),(52,[(4096,i) for i in sorted(cinema)])):
        for n,i in poses:
            yield pose(f'sample-m{mask}-l{n}-f{i}',mask,n,i,warmup=1)
    for prefix,m,f in (('classic-',20,1440),('cinema-',52,1800)):
        yield pose(prefix+'baseline',m,4096,f)
        yield pose(prefix+'gi-off',m,4096,f,gi=0)
        yield pose(prefix+'shadows-off',m,4096,f,shadows=0)
        yield pose(prefix+'gi-shadows-off',m,4096,f,shadows=0,gi=0)
        yield pose(prefix+'restore-shadows',m,4096,f)
        yield pose(prefix+'solo',m,1,f,group=2)
        yield pose(prefix+'eight',m,8,f,group=1)
        yield pose(prefix+'individual-128',m,128,f,individual=1)
        yield pose(prefix+'individual-4096',m,4096,f,individual=1)
        yield pose(prefix+'individual-shadows-off',m,4096,f,shadows=0,individual=1)
        for power,label in enumerate(('accents-off','normalized','normalized-accents-off'),1):
            yield pose(prefix+label,m,4096,f,power=power)
        yield pose(prefix+'detail-off',m-16,4096,f)
        yield pose(prefix+'restore-detail',m,4096,f)
        yield pose(prefix+'reflected-light',m,4096,480 if m==20 else 0)
        for frame,n in enumerate((4096,1,7,8,9,127,128,129,2048,4096),f-5):
            yield pose(prefix+f'transition-f{frame}',m,n,frame)

def pictures(folder,proof):
    plan=list(matrix_plan())
    check(len(plan)==145,'Incorrect configuration plan')
    for name,kind,count in (('exact','cinema',3600),('classic','classic',1920),('matrix','matrix',145)):
        table=read(folder,name)
        check(len(table)==proof[kind+'_frames']==count,'Image count for '+kind)
        for i,r in enumerate(table):
            check((r['width'],r['height'])==('3840','2160'),'Wrong dimensions')
            if name!='matrix':
                check(int(r['frame'])==i and int(r['lights'])==4096 and int(r['features'])==(52 if name=='exact' else 20) and
                      abs(float(r['shader_time'])-i/60)<.000005,'Animation clock')
            if name!='exact':
                check(int(r['case_index'])==i and int(r['lower_band_changed_pixels'])==0,'Matrix order or lower band')
            if name=='classic':
                check(r['label']==f'dense-classic-f{i}' and abs(float(r['requested_time'])-i/60)<.000005,
                      'Classic pose or requested time')
                check(tuple(int(r[k]) for k in ('shadows','gi','individual','group','power','compact_eligible','warmup'))
                      ==(1,1,0,0,0,1,0),'Classic rendering flags')
            if name=='matrix':
                keys='features lights frame shadows gi individual group power compact_eligible warmup'.split()
                check((r['label'],*(int(r[k]) for k in keys))==plan[i],f'Wrong matrix case {i}')
                requested=int(r['frame'])/60
                phase=requested%(60 if int(r['features'])&32 else 32)
                check(abs(float(r['requested_time'])-requested)<.000005 and
                      abs(float(r['shader_time'])-phase)<.000005,f'Wrong matrix time {i}')
            for key in ('changed_pixels','changed_channels','max_delta','changed_r','changed_g','changed_b','max_r','max_g','max_b'):
                check(int(r[key])==0,'RGB mismatch in '+name+' '+str(i))
            check(all(int(r[key])==-1 for key in ('x_min','x_max','y_min','y_max','first_x','first_y','old_r','old_g','old_b','new_r','new_g','new_b')),'Mismatch sentinel')
        prefix='' if name=='exact' else name+'_'
        check(proof[kind+'_mismatches']==proof[prefix+'changed_pixels']==proof[prefix+'max_delta']==0,'Proof summary')
    check(set(COUNTS)<={int(r['lights']) for r in table if r['features']=='20' and float(r['requested_time'])==24},'Missing quality sweep')
    check(len(set(r['label'] for r in table))==145,'Repeated matrix case')
    check({r['features'] for r in table}=={'4','20','36','52'},'Missing detail toggle')
    print('Verified 3,600 Cinema, 1,920 Classic and 145 configuration RGB comparison records at 4K.')

def sensor_reading(r,thermal_run=False):
    """Keep the separate thermal series distinct from the before/after pair snapshots."""
    keys=('timestamp','temperature.gpu','clocks.current.sm [MHz]','clocks.current.memory [MHz]',
          'clocks_event_reasons.sw_thermal_slowdown','utilization.gpu [%]','power.draw [W]') if thermal_run else (
          'time_local','temperature_C','sm_mhz','memory_mhz','thermal','gpu_pct','watts')
    stamp,temp,sm,memory,slow,load,watts=(r[k] for k in keys)
    check(math.isfinite(float(temp)) and int(sm)>0 and int(memory)>0 and 0<=int(load)<=100 and
          math.isfinite(float(watts)) and float(watts)>=0,'Invalid hardware snapshot')
    check(r['pstate'].startswith('P') and r['pstate'][1:].isdigit(),'Invalid performance state')
    flags=[slow]
    if thermal_run:
        flags.extend(r['clocks_event_reasons.'+k] for k in ('sw_power_cap','hw_slowdown'))
    check(set(flags)<={'Active','Not Active'},'Invalid clock event state')
    return datetime.strptime(stamp,'%Y/%m/%d %H:%M:%S.%f'),int(slow=='Active')

def cross_audit(folder,laptop,previous_qpc):
    raw=read(folder,'cross-frames')
    summary=read(folder,'cross')
    sensors=read(folder,'cross-sensors')
    check((len(raw),len(summary),len(sensors))==(4480,16,16),'Missing paired evidence')
    snapshots=0
    last_sensor=None
    if laptop:
        thermal=read(folder,'thermal-race')
        check(len(thermal)==82,'Incomplete separate thermal series')
        readings=[sensor_reading(r,True) for r in thermal]
        check(all(a[0]<b[0] for a,b in zip(readings,readings[1:])),'Thermal snapshot order')
        last_sensor=readings[-1][0]
        active=sum(v for _,v in readings)
        check(active==82,'Laptop thermal flags changed in separate series')
        print(f'Thermal slowdown was active in {active}/82 separate laptop readings.')
    wins=collections.Counter()
    for ix,(control,n) in enumerate(CROSS):
        desc=f'Paired {control}, {n} lights'
        times=[]
        for s,point in zip(sensors[2*ix:2*ix+2],('before','after')):
            check((s['control'],int(s['lights']),s['when'])==(control,n,point),desc+' sensor identity')
            observed,slow=sensor_reading(s)
            check(last_sensor is None or observed>last_sensor,desc+' sensor order')
            times.append(observed)
            last_sensor=observed
            snapshots+=slow
        # A is always Prism. Reconstruct the run in chronological order, without
        # using any of the published group labels to choose the frame intervals.
        values={'prism':[],control:[]}
        medians={'prism':[],control:[]}
        frequencies={}
        gpu_end={}
        first_qpc=0
        last_qpc=previous_qpc
        qpc_hz=int(raw[560*ix]['qpc_hz'])
        check(qpc_hz==10_000_000,desc+' QPC frequency')
        for block,code in enumerate('ABBABAAB'*5):
            pair,pos=divmod(block,2)
            order=('AB','BA','BA','AB')[pair%4]
            method='prism' if code=='A' else control
            pt=method=='pt'
            offset=560*ix+14*block
            group=raw[offset:offset+14]
            start,end,hz=(int(group[0][k]) for k in ('batch_start','batch_end','frequency_hz'))
            check(hz==1_000_000_000 and hz==frequencies.setdefault(method,hz),desc+' unstable queue frequency')
            check(0<start<end and start>=last_qpc,desc+' overlapping QPC blocks')
            if block==0:first_qpc=start
            elif pos==0:
                # Windows Sleep can wake up to one scheduler tick early.
                check((start-last_qpc)/qpc_hz>=.250-.016,desc+' missing inter-pair pause')
            last_qpc=end
            span=[]
            for i,r in enumerate(group):
                tag=f'{desc}, block {block+1}, frame {i}'
                check((r['control'],int(r['lights']),r['method'],r['order'])==
                      (control,n,method,order),tag+' wrong comparison or method order')
                check(tuple(int(r[k]) for k in ('pair','position','block','frame','block_frame'))==
                      (pair+1,pos+1,block+1,14*pair+i,i),tag+' wrong frame index')
                check(tuple(int(r[k]) for k in ('width','height','time','depth','rest_ms'))==
                      (3840,2160,24,1,250),tag+' rendering conditions')
                check((r['mask'],r['seed'])==(('','1729') if pt else ('20','')),tag+' mask or seed')
                check(tuple(int(r[k]) for k in ('batch_start','batch_end','qpc_hz','frequency_hz'))==
                      (start,end,qpc_hz,hz),tag+' clocks or batch bounds')
                t=[int(r[f't{k}']) for k in range(4 if pt else 5)]
                check(0<t[0] and t[0]>=gpu_end.get(method,0) and t[-1]<2**64,tag+' queue overlap')
                gpu_end[method]=t[-1]
                if pt:
                    check(t[0]<t[1]==t[2]<t[3] and r['t4']=='',tag+' raw DXR pass order')
                    segments={'trace_ms':(0,1),'rr_ms':(1,2),'film_ms':(2,3)}
                    absent=('field_ms','lighting_ms','models_ms','resolve_ms')
                else:
                    check(all(a<b for a,b in zip(t,t[1:])),tag+' Studio pass order')
                    segments={'field_ms':(0,1),'lighting_ms':(0,2),'models_ms':(2,3),'resolve_ms':(3,4)}
                    absent=('trace_ms','rr_ms','film_ms')
                check(all(r[k]=='' for k in absent),tag+' unsupported timing segment')
                for k,(a,b) in segments.items():near(r,k,1000*(t[b]-t[a])/hz)
                total=1000*(t[-1]-t[0])/hz
                near(r,'gpu_ms',total)
                span.append(total)
            check((gpu_end[method]-int(group[0]['t0']))/hz<=1.005*(end-start)/qpc_hz+.001,
                  desc+' GPU block longer than QPC window')
            values[method].extend(span)
            medians[method].append(statistics.median(span))
        check((last_qpc-first_qpc)/qpc_hz<=(times[1]-times[0]).total_seconds()+.001,
              desc+' timings exceed sensor window')
        previous_qpc=last_qpc
        # Each pair contributes one ratio of two 14-frame medians. A tie is
        # not a win. The p95 and FPS instead use all 280 timings per method.
        ratios=[b/a for a,b in zip(medians['prism'],medians[control])]
        pair_wins=sum(ratio>1 for ratio in ratios)
        wins[control]+=pair_wins
        for method,r in zip(('prism',control),summary[2*ix:2*ix+2]):
            ordered=sorted(values[method])
            check((r['control'],int(r['lights']),r['method'])==(control,n,method),desc+' summary key')
            check(len(medians[method])==20 and len(ordered)==int(r['frames'])==280,desc+' method coverage')
            median=statistics.median(ordered)
            near(r,'median_ms',median)
            near(r,'p95_ms',ordered[math.ceil(.95*len(ordered))-1])
            near(r,'equivalent_fps',1000/median)
            near(r,'median_ratio',statistics.median(ratios))
            check(int(r['prism_wins'])==pair_wins,desc+' incorrect paired wins')
    print(f"Verified 4,480 paired timings and 16 summaries. Prism led {wins['pt']}/140 pairs against raw DXR "
          f"and {wins['studio']}/20 against Studio.")
    if laptop:check(snapshots==16,'Laptop thermal flags changed in paired snapshots')
    print(f'Thermal slowdown was active in {snapshots}/16 paired snapshots.')
    return previous_qpc

def digest(value):
    return isinstance(value,str) and len(value)==64 and all(c in '0123456789abcdef' for c in value)

def inventory(folder,gpu):
    proof=json.loads((folder/'proof.json').read_text('utf-8'))
    names={'summary','runs','telemetry','samples','exact','matrix','classic',
           'cross','cross-frames','cross-sensors','replay'}
    if gpu==LAPTOP:names.add('thermal-race')
    check(proof['gpu']==gpu and proof['driver'],'Unexpected platform')
    check(set(proof['sha256'])=={n+'.csv' for n in names},'Prism inputs')
    for n,h in proof['sha256'].items():check(hashlib.sha256((folder/n).read_bytes()).hexdigest()==h,n+' changed')
    check((proof['width'],proof['height'],proof['frames_per_second'])==(3840,2160,60),'Image proof format')
    check(set(proof['tools'])=={'exact','matrix','paired'} and all(map(digest,proof['tools'].values())),
          'Comparison tool digest list')
    inputs=proof['inputs']
    models={'placement.txt',*(f'{label}{i}.bin' for i in range(4) for label in ('pose','ombre'))}
    shaders=('Afficher Cinema DetailDirect DetailFilm DetailOmbre Direct FastAfficher FastDirect '
             'FastIntegrer FastRendre Integrer LeanRendre Mask Ombre Porcelaine Project Rendre Silhouette')
    base={'ChampStudio.exe',*models,*(f'shaders/{s}.cso' for s in shaders.split())}
    expected={'studio':base,'prism':base|{'shaders/CameraID.cso','shaders/CompactDirect.cso'},
              'pt':{'PT/PT-RR.exe','PT/Trace.cso','PT/Film.cso','scene/defile.obj','scene/lights.csv'}}
    check(set(inputs)==set(expected),'Renderer inventory')
    for mode,names in expected.items():
        check(set(inputs[mode])==names and all(map(digest,inputs[mode].values())),mode+' runtime hashes')
    check(all(inputs['studio'][key]==inputs['prism'][key] for key in models),'Scene geometry mismatch')
    check(inputs['studio']['ChampStudio.exe']!=inputs['prism']['ChampStudio.exe'],'Duplicate renderer')
    return proof

HOST=('qpc_hz','submit_start','submit_end','batch_start','batch_end')
PASSES=('submit_ms','field_ms','lighting_ms','models_ms','resolve_ms','trace_ms','rr_ms','film_ms')
IDENTITY=('run','order','trial','stage','mode','lights','depth')

def raw_digest(rows,pt):
    """Rebuild the original per-launch Windows CSV bytes from the archived counters."""
    if pt:
        lines=['frame,trace_ms,rr_ms,film_ms,total_ms,frequency_hz,t0_ticks,t1_ticks,t2_ticks,t3_ticks']
        for r in rows:
            t=[int(r[f't{i}']) for i in range(4)]
            ms=[f"{(t[b]-t[a])*1000/int(r['frequency_hz']):.9f}" for a,b in ((0,1),(1,2),(2,3),(0,3))]
            lines.append(','.join([r['frame'],*ms,r['frequency_hz'],*map(str,t)]))
    else:
        keys=('frame','frequency_hz','t0','t1','t2','t3','t4',*HOST)
        lines=[','.join(keys),*(','.join(r[k] for k in keys) for r in rows)]
    return hashlib.sha256(('\r\n'.join(lines)+'\r\n').encode('ascii')).hexdigest()

def validate_stats(r,key,groups):
    stage,mode,n=key
    moving=stage=='cinema'
    check((r['stage'],r['mode'],int(r['lights']))==key,'Wrong summary condition')
    check((int(r['width']),int(r['height']),int(r['warmup']))==(3840,2160,64),'Geometry or warmup')
    check((int(r['time']),int(r['depth']))==((0,3) if moving else (24,1)),'Capture conditions')
    check(r['mask']==('' if mode=='pt' else '52' if moving else '20'),'Pipeline')
    near(r,'step',60/140 if moving else 0)
    values=sorted(x for times,_,_ in groups for x in times['gpu_ms'])
    size=len(values)
    check(size==int(r['frames'])==140*len(groups) and int(r['rounds'])==len(groups),'Wrong repeat count')
    med=statistics.median(values)
    near(r,'median_ms',med)
    near(r,'equivalent_fps',1000/med)
    near(r,'mean_ms',statistics.mean(values))
    near(r,'stddev_ms',statistics.pstdev(values))
    near(r,'mad_ms',statistics.median(abs(x-med) for x in values))
    for p in (5,95,99):near(r,f'p{p:02d}_ms',values[(p*size+99)//100-1])
    near(r,'queue_fps',size/sum(queue for _,queue,_ in groups))
    if mode=='pt':check(r['fps']=='','No host counter in DXR')
    else:near(r,'fps',size/sum(wall for _,_,wall in groups))
    medians=[statistics.median(times['gpu_ms']) for times,_,_ in groups]
    if len(groups)>1:near(r,'round_spread_ms',max(medians)-min(medians))
    else:check(r['round_spread_ms']=='','Run should not advertise repeat spread')
    for k in PASSES:
        durations=[v for times,_,_ in groups for v in times.get(k,())]
        if durations:near(r,k,statistics.median(durations))
        else:check(not r[k],k+' unavailable for '+mode)

def race_audit(folder,proof):
    samples=read(folder,'samples')
    runs=read(folder,'runs')
    summary=read(folder,'summary')
    telemetry=read(folder,'telemetry')
    check((len(samples),len(runs),len(summary),len(telemetry))==(6440,46,23,92),'Incomplete timing records')
    adapter=telemetry[0]['adapter_sha256']
    check(digest(adapter),'Missing adapter digest')
    sweep=[]
    for i,n in enumerate(COUNTS):
        labels=['studio','prism','pt']
        j=i%3
        sweep.extend(('fixed',m,n) for m in labels[j:]+labels[:j])
    sweep.extend(('cinema',m,4096) for m in ('studio','prism'))
    results=collections.defaultdict(list)
    previous_time=None
    last_qpc=0
    for ix,(r,key) in enumerate(zip(runs,sweep+sweep[::-1])):
        stage,m,n=key
        name=r['run']
        moving=stage=='cinema'
        expected=1+int(ix>=23)
        pt=m=='pt'
        check(name==f'{ix+1:02d}-{stage}-{m}-{n}-r{expected}' and int(r['order'])==ix+1,'Run order')
        check(int(r['trial'])==expected,'Round identity')
        start,finish=(datetime.fromisoformat(r[k]) for k in ('started','ended'))
        check(start.tzinfo and finish.tzinfo and start<finish and
              (previous_time is None or start>=previous_time),'Batch chronology')
        previous_time=finish
        for sensor,when in zip(telemetry[2*ix:2*ix+2],['before','after']):
            check(all(sensor[k]==r[k] for k in (*IDENTITY,'started','ended')),'Sensor condition')
            check((sensor['point'],sensor['name'],sensor['driver_version'],sensor['adapter_sha256'])==
                  (when,proof['gpu'],proof['driver'],adapter),'Mismatched sensor')
            check(sensor['pstate'].startswith('P') and sensor['pstate'][1:].isdigit() and
                  math.isfinite(float(sensor['temperature.gpu'])) and 0<=int(sensor['utilization.gpu'])<=100 and
                  math.isfinite(float(sensor['power.draw'])) and float(sensor['power.draw'])>=0 and
                  all(int(sensor[k])>0 for k in ('clocks.current.graphics','clocks.current.memory','memory.used')),
                  'Invalid race telemetry')
        batch=samples[140*ix:140*(ix+1)]
        check(raw_digest(batch,pt)==r['csv_sha256'],name+' raw CSV checksum mismatch')
        hz=int(r['frequency_hz'])
        check(hz==1_000_000_000,'Invalid timestamp frequency')
        wall=0
        if pt:
            check(all(r[k]=='' for k in ('payload_bytes','default_heap_bytes','batch_seconds',
                                          'batch_start','batch_end','qpc_hz')),'Unexpected PT metadata')
        else:
            check(0<int(r['payload_bytes'])==proof[m+'_bytes']<=int(r['default_heap_bytes']),'Allocation')
            a,b,qpc=(int(r[k]) for k in ('batch_start','batch_end','qpc_hz'))
            check(last_qpc<a<b and qpc==10_000_000,'Overlapping QPC windows or invalid frequency')
            prior=a
            last_qpc=b
            wall=(b-a)/qpc
            near(r,'batch_seconds',wall)
        end=0
        metrics=collections.defaultdict(list)
        for i,s in enumerate(batch):
            check(int(s['frame'])==i and int(s['frequency_hz'])==hz,'Frame order')
            check(all(s[k]==r[k] for k in IDENTITY),'Wrong sample')
            near(s,'time_seconds',i*60/140 if moving else 24)
            t=[int(s['t'+str(j)]) for j in range(4 if pt else 5)]
            check(0<t[0] and t[0]>=end and t[-1]<2**64,'GPU frame order')
            end=t[-1]
            durations={'gpu_ms':1000*(end-t[0])/hz}
            if pt:
                check(t[0]<t[1]==t[2]<t[3] and all(not s[k] for k in (*HOST,'t4')),'Raw DXR pass order')
                durations.update(trace_ms=1000*(t[1]-t[0])/hz,rr_ms=0.,film_ms=1000*(t[3]-t[2])/hz)
            else:
                check(all(x<y for x,y in zip(t,t[1:])),'Studio pass order')
                check(all(s[k]==r[k] for k in ('batch_start','batch_end','qpc_hz')),'Batch drift')
                submit,done=int(s['submit_start']),int(s['submit_end'])
                check(prior<=submit<done<=b,'Submission order')
                prior=done
                durations.update(submit_ms=1000*(done-submit)/qpc,field_ms=1000*(t[1]-t[0])/hz,
                                 lighting_ms=1000*(t[2]-t[0])/hz,models_ms=1000*(t[3]-t[2])/hz,
                                 resolve_ms=1000*(t[4]-t[3])/hz)
            for k,v in durations.items():
                near(s,k,v)
                metrics[k].append(v)
            check(all(not s[k] for k in PASSES if k not in durations),'Unexpected sample metric')
        first=int(batch[0]['t0'])
        queue=(end-first)/hz
        near(r,'queue_seconds',queue)
        check((int(r['first_tick']),int(r['last_tick']))==(first,end),'Incorrect queue limits')
        check(pt or queue<=1.005*wall+.001,'GPU span exceeds host batch')
        check(max(queue,wall)<=(finish-start).total_seconds()+.001,'Batch longer than process lifetime')
        group=metrics,queue,wall
        results[key].append(group)
        validate_stats(r,key,[group])
    for r in summary:
        k=r['stage'],r['mode'],int(r['lights'])
        check(k in results and len(results[k])==2,'Duplicate or unknown condition')
        validate_stats(r,k,results.pop(k))
    check(not results,'Unreported results')
    print('Verified 6,440 timings, 46 raw CSV hashes, 23 pooled results and 92 hardware records.')
    return adapter,last_qpc

def audit(folder,gpu):
    proof=inventory(folder,gpu)
    print(f"{gpu}, driver {proof['driver']}")
    pictures(folder,proof)
    adapter,previous=race_audit(folder,proof)
    previous=cross_audit(folder,gpu==LAPTOP,previous)
    replay=read(folder,'replay')
    metrics,duration=replay_metrics(replay)
    check(previous<int(replay[0]['batch_start']),'Replay precedes paired runs in the same session')
    check(abs(3600/duration-proof['replay_fps'])<1e-8,'Prism replay throughput')
    print(f'Verified 3,600 replay windows at {3600/duration:.2f} offscreen FPS, '
          f'{statistics.median(metrics["gpu"]):.6f} ms GPU median.')
    return proof,adapter

def main():
    laptop,first=audit(DATA/'prism',LAPTOP)
    desktop,second=audit(DATA/'prism4090',DESKTOP)
    check(first!=second,'Both campaigns use the same reported adapter identity')
    for key in ('tools','inputs','studio_bytes','prism_bytes'):
        check(laptop[key]==desktop[key],'Campaigns disagree on '+key)
    # The RGB records describe the same pose schedule and zero errors. The
    # timing and hardware tables must remain independent for each workstation.
    for name,value in desktop['sha256'].items():
        images=name in ('exact.csv','classic.csv','matrix.csv')
        check((laptop['sha256'][name]==value)==images,'Unexpected evidence overlap or image divergence in '+name)
    print('Matching tool and renderer input hashes. Separate laptop and desktop timing records verified.')

if __name__=='__main__':main()
