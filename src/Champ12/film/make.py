"""Offline Studio retakes. Run python -B make.py --help for the available cuts."""
from argparse import ArgumentParser
import csv
import datetime
from fractions import Fraction
import hashlib
import json
import os
from pathlib import Path
import subprocess as sp
import sys

from telemetry import check_audio, check_counters, check_telemetry, make_ass, read_cue, require

HERE = Path(__file__).resolve().parent
GPU = 'NVIDIA GeForce RTX 4090'
RGB = 'scale=iw:ih:out_color_matrix=bt709:in_range=pc:out_range=tv:flags=accurate_rnd+full_chroma_int,format=yuv420p'


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def seconds(value):
    frames = Fraction(value) * 60
    require(frames.denominator == 1, 'Choose a time on the 60 fps grid, or use frame numbers')
    return int(frames)


def options():
    p = ArgumentParser(description=__doc__)
    p.add_argument('cut', choices=['check','cinematic','clean','showcase','both'],
                   help='cinematic is the 60 s full ceiling. clean, showcase and both use the original 30 s ramp.')
    p.add_argument('--assets', type=Path, default=HERE/'assets', help='lamps.csv, Champ.ass and Champ.wav')
    p.add_argument('--exe', type=Path, default=HERE.parent/'studio'/'bin'/'Film.exe')
    p.add_argument('--out', type=Path, help='Fresh output directory')
    p.add_argument('--reference', type=Path, help='Matching 4K PNG at t=24, mandatory for 30 s production')
    p.add_argument('--features', type=int, choices=[4,20], default=20, help='30 s ramp only. 20 uses HD shadows.')
    p.add_argument('--clean', action='store_true', help='60 s cinematic with score and no FPS overlay')
    p.add_argument('--preview', action='store_true', help='Permit a short local trial on another GPU. Default 960x540, 2 s.')
    p.add_argument('--width', type=int, help='Preview width. Must give an even 16:9 height.')
    start = p.add_mutually_exclusive_group()
    start.add_argument('--first', type=int, help='Zero-based start frame in a preview')
    start.add_argument('--start', type=seconds, dest='first', help='Start in seconds, preserving the original time')
    length = p.add_mutually_exclusive_group()
    length.add_argument('--frames', type=int, help='Preview frame count')
    length.add_argument('--seconds', type=seconds, dest='frames', help='Preview duration in seconds')
    p.add_argument('--cpu-encode', action='store_true', help='Use libx264 for a preview. Rendering still requires D3D12.')
    p.add_argument('--decode', action='store_true', help='Also verify every packet by software decoding')
    args = p.parse_args()
    args.assets = args.assets.resolve()
    args.exe = args.exe.resolve()
    if args.reference:
        args.reference = args.reference.resolve(strict=True)
    if not args.preview:
        require(args.first is None and args.width is None and args.frames is None and not args.cpu_encode,
                'Use --preview for trims, reduced resolution or software encoding')
    require(not args.clean or args.cut=='cinematic','--clean is a cinematic option. For a silent ramp use the clean subcommand.')
    if args.cut=='cinematic':
        require(args.features==20,'Cinematic always uses mask 52')
        args.features=52
    length = 3600 if args.cut=='cinematic' else 1800
    args.first = 0 if args.first is None else args.first
    if args.frames is None:
        args.frames = min(120, length-args.first) if args.preview else length
    if args.width is None:
        args.width = 960 if args.preview else 3840
    require(32 <= args.width <= 3840 and args.width%32==0, 'Width must be a multiple of 32 up to 3840')
    args.height = 9*args.width//16
    require(0 <= args.first and args.frames > 0 and args.first+args.frames <= length, 'Invalid trim for this film')
    if args.reference:
        require(args.first<=1440<args.first+args.frames,'Reference comparison needs source frame 1440')
    require(args.cut in ('check','cinematic') or args.preview or args.reference,
            'Supply a matching Studio PNG with --reference for a production ramp')
    if args.out is None:
        args.out = Path('Champ-' + args.cut + '-' + datetime.datetime.now().strftime('%Y%m%d-%H%M%S'))
    args.out = args.out.resolve()
    return args


def source(a, mask):
    frames = 3600 if a.cut=='check' and mask==52 and not a.preview else a.frames
    cmd = [str(a.exe),'--features',str(mask),'--width',str(a.width),'--height',str(a.height),
           '--first',str(a.first),'--frames',str(frames),'--preview' if a.preview else '--require-4090']
    if mask!=52:
        cmd += ['--lamps', str(a.assets/'lamps.csv')]
    return cmd


def audit(a):
    require(a.exe.is_file(),'Build Film.exe first')
    files = [a.exe]
    cue = [4096]*3600
    if a.cut!='cinematic':
        files.append(a.assets/'lamps.csv')
        cue = read_cue(files[-1])
    if a.cut in ('showcase','both','check'):
        files.append(a.assets/'Champ.ass')
        check_counters(files[-1].read_text(encoding='utf-8-sig'), [f'{n:,}' for n in cue])
    if a.cut!='clean':
        files.append(a.assets/'Champ.wav')
        check_audio(files[-1])
    for mask in ([4,20,52] if a.cut=='check' else [a.features]):
        cmd = source(a, mask)
        if a.reference:
            cmd += ['--reference', str(a.reference)]
        sp.run(cmd+['--check'],check=True)
    if a.reference:
        files.append(a.reference)
    encoders = sp.check_output(['ffmpeg','-hide_banner','-encoders'],encoding='utf-8',errors='replace')
    filters = sp.check_output(['ffmpeg','-hide_banner','-filters'],encoding='utf-8',errors='replace')
    require(('libx264' if a.cpu_encode else 'h264_nvenc') in encoders, 'Missing H.264 encoder')
    if a.cut!='clean':
        require(' aac ' in encoders and ' ass ' in filters, 'FFmpeg needs AAC and libass')
    sp.run(['ffprobe','-version'],stdout=sp.DEVNULL,check=True)
    files.extend(sorted((a.exe.parent/'shaders').glob('*.cso')))
    return cue, {f:digest(f) for f in files}


def counter(a,env):
    path = a.out/'telemetry.csv'
    # Finish and validate the instrumented run before starting either
    # the video stream or the encoder. No media work competes with it.
    with (a.out/'telemetry.log').open('xb') as log:
        sp.run(source(a,52)+['--measure',str(path)],stdout=log,stderr=log,env=env,check=True)
    rates, mean = check_telemetry(path,a.first,a.frames,a.width,a.height)
    with (a.out/'Counter.ass').open('x',encoding='utf-8-sig',newline='\n') as f:
        f.write(make_ass(rates,a.width))
    print(f'Measured batch throughput: {mean:.2f} offscreen FPS',flush=True)
    return dict(batch_fps=mean,depth=3,warmup=64,window_frames=min(60,a.frames),
                telemetry_sha256=digest(path),counter_sha256=digest(a.out/'Counter.ass'))


def soundtrack(a):
    # Fade through the ending of the 30 s score into its opening. A
    # pitch-preserving 58/60 tempo factor brings the overlap back to 60 s.
    lo,hi = a.first*800,(a.first+a.frames)*800
    return ('[1:a]asplit=2[a][b];[a][b]acrossfade=d=2:c1=tri:c2=tri,atempo=0.966666666667,'
            'volume=-0.75dB,apad=whole_dur=60,afade=t=out:st=59.5:d=0.5,'
            f'atrim=start_sample={lo}:end_sample={hi},asetpts=N/SR/TB[audio]')


def encoder(a,cut,output):
    clean = cut=='clean'
    showcase = cut=='showcase'
    folder = a.assets if showcase else a.out
    cmd = ['ffmpeg','-hide_banner','-nostdin','-n','-loglevel','warning','-progress',str(a.out/(cut+'-progress.txt')),
           '-stats_period','3','-f','rawvideo','-pix_fmt','rgba','-video_size',f'{a.width}x{a.height}',
           '-framerate','60','-i','pipe:0']
    if clean:
        cmd += ['-vf',RGB,'-an']
    else:
        cmd += ['-i',str(a.assets/'Champ.wav')]
        if showcase:
            # Keep the original bottom shade, ASS, level and 29.25 s fade.
            h=max(2,round(340*a.width/3840/2)*2)
            graph = (f'color=black:s={a.width}x{h}:r=60:d=0.017,format=yuva420p,'
                     "geq=lum=16:cb=128:cr=128:a='184*pow(Y/H,1.3)'[shade];"
                     f'[0:v]{RGB}[main];[main][shade]overlay=x=0:y=H-h:eval=init:repeatlast=1,')
            if a.first:
                graph += f'settb=expr=1/60,setpts=PTS+{a.first},'
            graph += 'ass=Champ.ass,fade=t=out:st=29.25:d=0.75'
            if a.first:
                graph += ',setpts=PTS-STARTPTS'
            audio = 'volume=-0.75dB'
            if a.preview:
                audio += f',atrim=start_sample={a.first*800}:end_sample={(a.first+a.frames)*800},asetpts=N/SR/TB'
            cmd += ['-filter_complex',graph+'[v]','-map','[v]','-map','1:a:0','-af',audio]
        else:
            graph = '[0:v]'+RGB+('' if a.clean else ',ass=Counter.ass')+'[v];'+soundtrack(a)
            cmd += ['-filter_complex',graph,'-map','[v]','-map','[audio]']
        cmd += ['-c:a','aac','-b:a','320k','-t',f'{a.frames/60:.9f}']
    if a.cpu_encode:
        cmd += ['-c:v','libx264','-preset','veryfast','-crf','17','-profile:v','high']
    else:
        cmd += ['-c:v','h264_nvenc','-gpu','0','-preset','p6','-tune','hq','-profile:v','high',
                '-level:v','5.2','-rc','vbr','-cq','17' if showcase else '15','-b:v','0',
                '-maxrate','62M' if showcase else '105M','-bufsize','105M' if showcase else '180M',
                '-rc-lookahead','24','-g','120','-bf','3','-spatial-aq','1','-aq-strength','6']
    title = {'clean':'Champ | Défilé • 1 to 4,096 lights • 4K60',
             'showcase':'Défilé | Champ • 1 to 4,096 lights',
             'cinematic':'Champ Studio | Défilé • 4,096 lights • 4K60'}[cut]
    if a.preview:
        title = 'Preview | Champ Studio • Défilé'
    cmd += ['-color_primaries','bt709','-color_trc','bt709','-colorspace','bt709','-movflags','+faststart',
            '-metadata','title='+title,str(output)]
    return cmd,folder


def verify(a,path,sound):
    probe = json.loads(sp.check_output(['ffprobe','-v','error','-count_packets','-show_streams',
                                        '-show_format','-of','json',str(path)]))
    streams = probe['streams']
    require(len(streams)==1+int(sound), 'Unexpected stream count')
    video = next(s for s in streams if s['codec_type']=='video')
    require((video['width'],video['height'])==(a.width,a.height), 'Wrong dimensions')
    require(video['codec_name']=='h264' and video['pix_fmt']=='yuv420p', 'Wrong video encoding')
    require(video['color_space']=='bt709' and video['color_range']=='tv', 'Wrong colour conversion')
    require(Fraction(video['avg_frame_rate'])==60 and Fraction(video['r_frame_rate'])==60,'Wrong frame rate')
    require(int(video['nb_frames'])==a.frames and int(video['nb_read_packets'])==a.frames,'Wrong video frame count')
    require(abs(float(video['duration'])-a.frames/60)<.001,'Wrong video duration')
    if sound:
        audio = next(s for s in streams if s['codec_type']=='audio')
        require(audio['codec_name']=='aac' and int(audio['sample_rate'])==48000 and audio['channels']==2,'Wrong audio')
        require(abs(float(audio['duration'])-a.frames/60)<.025,'Wrong audio duration')
    if a.decode:
        sp.run(['ffmpeg','-nostdin','-v','error','-xerror','-i',str(path),'-f','null','-'],check=True)
    return {k:video.get(k) for k in ('codec_name','profile','width','height','pix_fmt','color_space',
                                    'color_range','nb_frames','avg_frame_rate','duration','bit_rate')}


def export(a,cut,env,cue):
    name = {'clean':'Champ-4K60','showcase':'Champ-Showcase-4K60',
            'cinematic':'Champ-Cinematic-Clean-4K60' if a.clean else 'Champ-Cinematic-4K60'}[cut]
    if a.preview:
        name = f'Preview-{cut}-{a.width}x{a.height}-{a.first}'
    output = a.out/(name+'.mp4')
    pending = a.out/(name+'.partial.mp4')
    record = a.out/(cut+'-lamps.csv')
    render = source(a,a.features)+['--record',str(record)]
    if a.reference:
        render += ['--reference',str(a.reference)]
    cmd,folder = encoder(a,cut,pending)
    print(f'Encoding {name}, {a.frames} frames',flush=True)
    with (a.out/(cut+'.log')).open('xb') as log:
        with sp.Popen(render,stdout=sp.PIPE,stderr=log,env=env) as renderer:
            try:
                codec = sp.Popen(cmd,stdin=renderer.stdout,cwd=folder,env=env)
            finally:
                renderer.stdout.close()
            try:
                result = codec.wait()
            except BaseException:
                codec.terminate()
                codec.wait()
                raise
            status = renderer.wait()
    require(not status and not result, f'Film returned {status}, FFmpeg returned {result}. Inspect {cut}.log')
    with record.open(encoding='ascii',newline='') as f:
        counts = [(int(r['frame']),int(r['lights'])) for r in csv.DictReader(f)]
    require(counts==[(i,cue[i]) for i in range(a.first,a.first+a.frames)], 'Actual lamp counts differ from the cue')
    data = verify(a,pending,cut!='clean')
    data.update(sha256=digest(pending),lamp_record_sha256=digest(record),reference_checked=bool(a.reference))
    require(not output.exists(), 'Refusing to overwrite an existing video')
    pending.rename(output)
    return output.name,data


def main():
    a = options()
    cue, original = audit(a)
    if a.cut=='check':
        print('Inputs, 1,800 caption timestamps, film clocks and codec availability checked. No GPU work.')
        return
    if not a.preview:
        names = sp.check_output(['nvidia-smi','--query-gpu=name','--format=csv,noheader'],text=True).strip()
        require(names == GPU, 'Production requires a single NVIDIA GeForce RTX 4090')
    a.out.mkdir(parents=True,exist_ok=False)
    env = {k:v for k,v in os.environ.items() if not k.upper().startswith(('CHAMP_','DEFILE_','MARBRE_'))}
    report = dict(cut=a.cut,preview=a.preview,width=a.width,height=a.height,first=a.first,frames=a.frames,
                  features=a.features,cadence=60,inputs={f.name:h for f,h in original.items()},files={},
                  encoder='libx264' if a.cpu_encode else 'h264_nvenc',
                  counter=a.cut=='cinematic' and not a.clean)
    if a.cut=='cinematic' and not a.clean:
        report['trial'] = counter(a,env)
    for cut in (['clean','showcase'] if a.cut=='both' else [a.cut]):
        name,data = export(a,cut,env,cue)
        report['files'][name]=data
        if not (a.out/'lamps.csv').exists():
            with (a.out/'lamps.csv').open('xb') as f:
                f.write((a.out/(cut+'-lamps.csv')).read_bytes())
    require(all(digest(f)==sha for f,sha in original.items()),'Source files changed during the retake')
    with (a.out/'film.json').open('x',encoding='utf-8') as f:
        json.dump(report,f,indent=2,ensure_ascii=False)
    print('Verified',a.out)


if __name__ == '__main__':
    try:
        main()
    except (ValueError,OSError,sp.SubprocessError) as error:
        print(f'Film export failed: {error}',file=sys.stderr)
        sys.exit(1)
