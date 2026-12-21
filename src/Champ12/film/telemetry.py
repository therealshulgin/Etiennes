"""Validate the separate renderer-only trial and typeset an ASS counter."""
import csv
import math
import re
import wave


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def timestamp(frame):
    # Round down to centiseconds. At 60 Hz each start is after the
    # preceding frame's presentation timestamp and at or before its own.
    minutes, cs = divmod(frame * 100 // 60, 6000)
    return f'0:{minutes:02}:{cs // 100:02}.{cs % 100:02}'


def check_counters(source, expected):
    """Check that the ASS text at every 60 Hz timestamp matches its cue."""
    def millis(stamp):
        h, m, s = stamp.split(':')
        return (int(h)*3600 + int(m)*60)*1000 + round(float(s)*1000)

    displayed = [None] * len(expected)
    for line in source.splitlines():
        if not line.startswith('Dialogue:'):
            continue
        parts = line.split(',', 9)
        match = re.fullmatch(r'\{[^}]*\}([\d,.]+)', parts[9])
        if not match:
            continue
        start, end = [millis(v) for v in parts[1:3]]
        for i in range(math.ceil(start*60/1000), math.ceil(end*60/1000)):
            require(0 <= i < len(expected) and displayed[i] is None, f'Overlapping or invalid event at frame {i}')
            displayed[i] = match[1]
    for i, (actual, target) in enumerate(zip(displayed, expected)):
        require(actual == target, f'Caption mismatch at frame {i}: {actual} vs {target}')


def read_cue(path):
    with path.open(encoding='utf-8-sig', newline='') as stream:
        rows = list(csv.DictReader(stream))
    require(len(rows) == 1800, 'Expected exactly 1,800 source frames')
    require(all(int(r['frame']) == i for i, r in enumerate(rows)), 'Missing or duplicate frame in cue')
    values = [int(r['lights']) for r in rows]
    require(values == sorted(values) and values[-1] == 4096, 'Invalid lamp ramp')
    require([values[60*s] for s in (0,2,4,6,8,10,12,16,20,24)] ==
            [1,8,64,128,256,512,1024,2048,4096,4096], 'Wrong lamp landmarks')
    return values


def check_audio(path):
    with wave.open(str(path), 'rb') as wav:
        require((wav.getnchannels(), wav.getframerate(), wav.getsampwidth(), wav.getnframes()) ==
                (2, 48000, 2, 1440000), 'Expected original 30 s 48 kHz stereo score')


def check_telemetry(path, first, count, width, height):
    """Recompute every displayed rate from integer wall-clock samples."""
    with path.open(encoding='ascii', newline='') as stream:
        rows = list(csv.DictReader(stream))
    require(len(rows) == count, 'Wrong telemetry length')
    span = min(count, 60)
    qpc = int(rows[0]['qpc_hz'])
    frequency = int(rows[0]['frequency_hz'])
    start = int(rows[0]['batch_start'])
    end = int(rows[0]['batch_end'])
    require(qpc > 0 and frequency > 0 and end > start, 'Invalid clocks')
    completion = [start] + [int(r['completed']) for r in rows]
    rates = []
    for i, row in enumerate(rows):
        def val(key):
            return int(row[key])
        require((val('frame'), val('lights'), val('features'), val('depth'), val('width'), val('height')) ==
                (first+i, 4096, 52, 3, width, height), f'Wrong telemetry case at frame {i}')
        require(abs(float(row['time']) - (first+i)/60) < .00001, f'Wrong simulation time at frame {i}')
        require((val('qpc_hz'), val('frequency_hz'), val('batch_start'), val('batch_end')) ==
                (qpc, frequency, start, end), 'Clock changed during measurement')
        stamps = [val('t'+str(j)) for j in range(5)]
        require(stamps == sorted(stamps) and stamps[-1] > stamps[0], 'Invalid GPU stamps')
        require(start <= val('submit_start') <= val('submit_end') <= completion[i+1] <= end
                and completion[i+1] >= completion[i], 'Invalid completion timestamps')
        stop = max(span, i+1)
        begin = stop-span
        a, b = completion[begin], completion[stop]
        require((val('window_first'), val('window_last'), val('window_start_qpc'), val('window_end_qpc')) ==
                (first+begin, first+stop-1, a, b) and b > a, 'Invalid averaging window')
        rate = span*qpc/(b-a)
        require(math.isclose(float(row['fps']), rate, rel_tol=1e-10), 'Inconsistent measured FPS')
        rates.append(rate)
    return rates, count*qpc/(end-start)


def make_ass(rates, width):
    """One low-contrast bottom-left plaque. All coordinates use 4K units."""
    header = """[Script Info]
Title: Champ Studio | Measured offscreen throughput
ScriptType: v4.00+
PlayResX: 3840
PlayResY: 2160
ScaledBorderAndShadow: yes
YCbCr Matrix: TV.709
WrapStyle: 2

[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Label,Segoe UI Semibold,31,&H00FCFAF5,&H00FFFFFF,&H00101010,&H00000000,0,0,0,0,100,100,2,0,1,0,0,4,0,0,0,1
Style: Value,Consolas,79,&H00FFFFFF,&H00FFFFFF,&H00101010,&H00000000,-1,0,0,0,100,100,0,0,1,0,0,4,0,0,0,1

[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text"""
    lines = [header]
    count = len(rates)

    def event(layer, start, end, style, text):
        lines.append(f'Dialogue: {layer},{timestamp(start)},{timestamp(end)},{style},,0,0,0,,{text}')

    event(0,0,count,'Label',r'{\an7\pos(108,1920)\1c&H201B14&\1a&H48&\p1}m 0 0 l 542 0 542 152 0 152')
    event(1,0,count,'Label',r'{\an7\pos(108,1920)\1c&HE8DB91&\p1}m 0 0 l 5 0 5 152 0 152')
    event(1,0,count,'Label',r'{\an4\pos(140,1958)\1c&HE8DB91&}RENDER FPS · OFFSCREEN')
    event(1,0,count,'Label',r'{\an6\pos(617,2027)\fs28}' + ('4K60 FILM' if width == 3840 else '60 FPS FILM'))
    values = [f'{rate:.1f}' for rate in rates]
    start = 0
    for i in range(1, count+1):
        if i == count or values[i] != values[start]:
            event(2, start, i, 'Value', r'{\an4\pos(137,2027)}' + values[start])
            start = i
    document = '\n'.join(lines)+'\n'
    check_counters(document, values)
    return document
