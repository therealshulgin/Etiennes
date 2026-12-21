"""Build Champ 02 from published CSVs, original 4K frames and Studio stills.

Run with Python, Pillow and ReportLab. No downloads or render jobs.
"""
import csv
import hashlib
import json
import math
import os
from io import BytesIO
from pathlib import Path

from PIL import Image
import reportlab
from reportlab import rl_config
from reportlab.lib.colors import HexColor
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont
from reportlab.pdfgen.canvas import Canvas


DOCS = Path(__file__).resolve().parents[1] / 'Report' / 'docs'
COUNTS = (1, 128, 256, 512, 1024, 2048, 4096)
MODES = ('dx11', 'dx12', 'fast')
NAMES = ('DX11', 'DX12 baseline', 'DX12 optimized')
W, H, L, R, S = 612, 840, 42, 570, 528
INK, MUTED, PAPER, LINE, TINT, TEAL, ORANGE, RUST = map(HexColor, (
    '#19211F', '#505D59', '#F8F7F2', '#CDD2CD', '#E7EFEA', '#006C71', '#E74720', '#AD411C'))
COLORS = (INK, RUST, TEAL)
SECTIONS = ('Défilé on Direct3D 12', 'Comparison', 'Light counts', 'GPU and CPU',
            'Ablation', 'Image checks', 'Studio shadows', 'Cinema')
PHASES = (0, 16, 30, 46)


def load(docs=DOCS):
    def rows(name):
        with (docs / 'data' / (name + '.csv')).open(encoding='utf-8-sig', newline='') as f:
            return list(csv.DictReader(f))
    run = json.loads((docs / 'data' / 'run.json').read_text(encoding='utf-8-sig'))
    photos, files = {}, {}
    for mode in MODES:
        path = docs / 'frames' / (mode + '.png')
        with Image.open(path) as image:
            if image.size != (3840, 2160):
                raise ValueError(f'Expected a 4K source in {path.name}')
            image.verify()
        # ReportLab identifies image objects by filename. Share one lossless
        # object only for byte-identical originals. Keep every input file intact.
        digest = hashlib.sha256(path.read_bytes()).digest()
        photos[mode] = files.setdefault(digest, path)
    stills = {f'{area}-{step}.png': size for step in ('before','after')
              for area, size in [('body',(940,728)), ('floor',(1560,558))]}
    stills.update({f'cinema-{t}.jpg': (1280,720) for t in PHASES})
    for name, dimensions in stills.items():
        path = docs / 'studio' / name
        with Image.open(path) as image:
            if image.size != dimensions:
                raise ValueError(f'Unexpected dimensions for {name}')
            image.verify()
        photos[name] = path
    return (run, photos, rows('summary'), rows('context'), rows('ablation'), rows('images'),
            rows('motion'), rows('studio'))


def fonts():
    system = Path(os.environ.get('WINDIR', '.')) / 'Fonts'
    fallback = Path(reportlab.__file__).parent / 'fonts'
    for face, filename, alt in (('S', 'arial', 'Vera'), ('B', 'arialbd', 'VeraBd'),
                                ('I', 'georgiai', 'VeraIt'), ('M', 'consola', 'Vera')):
        file = system / (filename + '.ttf')
        pdfmetrics.registerFont(TTFont(face, str(file if file.is_file() else fallback / (alt + '.ttf'))))


def num(n, digits=2):
    return f'{float(n):,.{digits}f}' if n not in (None, '') else 'n/a'


def small(n, digits):
    return f'<{10**(-digits):.{digits}f}' if 0 < float(n) < 10**(-digits) else num(n, digits)


def change(a, b):
    d = 100 * (float(b) / float(a) - 1)
    if abs(d) < .05:
        return 'within 0.1% of'
    return f'{abs(d):.1f}% ' + ('above' if d > 0 else 'below')


class Report:
    def __init__(self, dest, run, photos, summary, context, ablation, images, motion, studio):
        fonts()
        self.c = Canvas(dest, pagesize=(W, H), pageCompression=1, invariant=1)
        self.c.setTitle('Champ 02   /   Défilé on Direct3D 12')
        self.c.setAuthor('Champ')
        self.c.setSubject('GPU time, offscreen throughput and image differences in a 4K lighting study')
        self.c.setCreator('Champ Field Notes')
        self.run = run
        self.gpu = str(run['gpu']).removeprefix('NVIDIA GeForce ')
        self.winner, self.photos = int(run['winner']), photos
        self.summary = {(r['mode'], int(r['lights']), int(r['width']), int(r['depth'])): r
                        for r in summary}
        self.context = {r['method']: r for r in context}
        if (len(context) != 3 or set(self.context) != {'pt', 'quality', 'ue'} or
                any(tuple(int(r[k]) for k in ('lights','width','height','warmup','n')) !=
                    (4096,3840,2160,64,140) for r in context)):
            raise ValueError('Expected three 4K follow-up runs at 4,096 lights')
        self.masks = {int(r['mask']): r for r in ablation}
        self.motion = {r['mode']: r for r in motion}
        self.images = {(r['mode'], r['reference'], int(r['lights']), float(r['time']), r.get('flags','')): r
                       for r in images}
        if len(self.summary) != len(summary) or len(self.masks) != len(ablation):
            raise ValueError('Expected a unique summary row per measurement and one row per mask')
        if len(self.images) != len(images):
            raise ValueError('Duplicate frame comparisons')
        for m, n, w, d in self.summary:
            r = self.row(m, n, w, d)
            if int(r['height']) * 16 != w * 9 or min(float(r[k]) for k in ('fps', 'median_ms')) <= 0:
                raise ValueError('Invalid frame dimensions or durations')
            if m == 'fast' and int(r['mask']) != self.winner:
                raise ValueError('Selected shader combination and timing table disagree')
        self.main = [self.row(m) for m in MODES]
        self.studio = {(r['mode'], int(r['lights'])): r for r in studio}
        expected = {(m,n) for m in ('standard','detail') for n in COUNTS} | {('cinema',4096)}
        if set(self.studio) != expected or len(studio) != len(expected):
            raise ValueError('Expected seven matched Studio pairs and one Cinema run')
        for r in studio:
            if tuple(int(r[k]) for k in ('width','height','depth','rounds','frames')) != (3840,2160,3,2,280):
                raise ValueError('Studio requires two 140-frame 4K rounds at depth 3')
            for key in ('median_ms','p95_ms','fps','equivalent_fps'):
                if not 0 < float(r[key]) < math.inf:
                    raise ValueError('Invalid Studio timing')

    def row(self, mode, lights=4096, width=3840, depth=1):
        return self.summary[mode, lights, width, depth]

    def rect(self, x, y, w, h, color):
        self.c.setFillColor(color)
        self.c.rect(x, H-y-h, w, h, stroke=0, fill=1)

    def rule(self, y, x=L, end=R, color=LINE, weight=.6):
        self.c.setLineWidth(weight)
        self.c.setStrokeColor(color)
        self.c.line(x, H-y, end, H-y)

    def dot(self, x, y, r, color):
        self.c.setFillColor(color)
        self.c.circle(x, H-y, r, stroke=0, fill=1)

    def text(self, x, y, s, size=11, face='S', color=INK, align='l', track=0, fit=None):
        s = str(s)
        spacing = track * (len(s)-1)
        width = pdfmetrics.stringWidth(s, face, size)
        if fit and width + spacing > fit:
            size *= (fit-spacing)/width
            width = fit-spacing
        x -= (width+spacing)*{'l': 0, 'r': 1, 'c': .5}[align]
        if not (size >= 7 and 0 <= x and x+width+spacing <= W and size <= y < H):
            raise ValueError(f'Check type placement for {s!r} at {x}, {y} ({size} pt)')
        t = self.c.beginText(x, H-y)
        t.setFont(face, size)
        t.setFillColor(color)
        t.setCharSpace(track)
        t.textOut(s)
        self.c.drawText(t)
        return x + width + spacing

    def mono(self, x, y, s, align='l', color=MUTED, size=8.6, fit=None):
        return self.text(x, y, s, size, 'M', color, align, .12, fit)

    def prose(self, y, words, end, x=L, w=S, size=11.2, dy=15.3, color=MUTED):
        row = ''
        for word in words.split() + ['']:
            more = (row+' '+word).strip()
            if row and (not word or pdfmetrics.stringWidth(more, 'S', size) > w):
                if y > end+.1:
                    raise ValueError(f'Paragraph exceeds {end} at {y} on page {self.c.getPageNumber()}: {row}')
                self.text(x, y, row, size, 'S', color)
                y += dy
                row = word
            else:
                row = more
        return y

    def subsection(self, y, title, note=''):
        self.rect(L, y-6, 6, 6, ORANGE)
        a = self.mono(L+13, y, title.upper(), color=INK, size=9.2)
        if note:
            self.mono(R, y, note.upper(), 'r', fit=R-a-8)

    def page(self, index, source, heading=''):
        self.rect(0, 0, W, H, PAPER)
        self.c.bookmarkPage(f'p{index}')
        self.c.addOutlineEntry(SECTIONS[index-1], f'p{index}')
        for i in range(8):
            u, v = 10*math.cos(i*math.pi/4), 10*math.sin(i*math.pi/4)
            self.c.setStrokeColor(ORANGE)
            self.c.setLineWidth(2.4)
            self.c.line(L+10+.31*u, H-34+.31*v, L+10+u, H-34+v)
        self.text(L+26, 40, 'Champ', 18, 'B', track=-.9)
        self.mono(L+92, 38, '02', color=RUST, size=10.4)
        self.mono(R, 38, SECTIONS[index-1].upper(), 'r')
        self.rule(57)
        self.rule(795)
        self.mono(L, 815, source, fit=363, size=8.2)
        self.mono(R, 815, f'FIELD NOTES    /    {index:02} OF {len(SECTIONS):02}', 'r', INK, 8.2)
        if heading:
            self.text(L, 113, heading, 42, 'B', track=-1.85, fit=S)
        if index > 1:
            self.c.linkRect('Contents', 'p1', (L, H-50, 154, H-17), thickness=0)

    def table(self, y, headers, ends, rows, pitch=26, size=11.1, highlight=-1):
        self.mono(L+7, y, headers[0], size=8.45)
        for x, name in zip(ends, headers[1:]):
            self.mono(x, y, name, 'r', size=8.45)
        self.rule(y+8, color=INK, weight=.8)
        for i, row in enumerate(rows):
            if i == highlight:
                self.rect(L, y+8.5, S, pitch-1, TINT)
                self.rect(L, y+8.5, 2.3, pitch-1, TEAL)
            y += pitch
            col = TEAL if i == highlight else INK
            self.text(L+7, y, row[0], size, 'B' if i == highlight else 'S', col, track=-.17)
            for x, value in zip(ends, row[1:]):
                self.text(x, y, value, size, 'M', col, 'r')
            self.rule(y+8)
        return y+8

    def draw(self):
        for page in [self.cover, self.comparison, self.sweep, self.pipeline, self.ablation, self.checks,
                     self.shadows, self.cinema]:
            page()
            self.c.showPage()
        self.c.save()

    def cover(self):
        self.page(1, '01   /   frames/fast.png    +    summary.csv')
        self.subsection(89, '4,096 lights    /    rendering study', self.gpu)
        self.text(L-3, 164, 'One room.', 80, 'B', track=-3.9)
        end = self.text(L, 224, 'Two APIs', 65, 'I', track=-2.5, fit=S-19)
        self.dot(end+11, 220, 4.7, ORANGE)
        self.c.drawImage(str(self.photos['fast']), 0, H-247-W*9/16, W, W*9/16)
        self.mono(L, 610, '01    /    OPTIMIZED DX12    ·    DÉFILÉ AT 24 SECONDS')
        self.mono(R, 610, '3,840 × 2,160', 'r')
        measured = num(self.row('fast', depth=3)['fps'])
        self.text(L, 683, measured, 55, 'B', TEAL, track=-2.1, fit=176)
        self.mono(L+1, 707, 'MEASURED OFFSCREEN FPS', color=INK, size=9)
        self.prose(652, 'We ran the same gallery on Direct3D 11 and 12, '
                   'then changed the shaders and checked the pixels. '
                   'The rate at left is the optimized DX12 result with up to three frames in flight.',
                   731, 236, 334, 13.2, 18.1, INK)
        self.rule(742)
        links = ['RESULTS', 'LIGHTS', 'GPU / CPU', 'ABLATION', 'IMAGES', 'STUDIO', 'CINEMA']
        used = sum(16 + pdfmetrics.stringWidth(s, 'M', 8.2) + .12*(len(s)-1) for s in links)
        gap = (S-used)/(len(links)-1)
        x = L
        for i, label in enumerate(links, 2):
            self.mono(x, 768, f'{i:02}', color=TEAL, size=8.2)
            end = self.mono(x+16, 768, label, color=INK, size=8.2)
            self.c.linkRect(label, f'p{i}', (x, H-777, end+2, H-755), thickness=0)
            x = end+gap

    def comparison(self):
        self.page(2, '02   /   summary.csv    +    context.csv', '4K at 4,096 lights.')
        self.subsection(151, 'Champ    /    same session', self.gpu)
        rows = [[name, *(num(r[k]) for k in ['median_ms', 'p95_ms', 'equivalent_fps', 'fps']),
                 num(self.row(m, depth=3)['fps'])] for m, name, r in zip(MODES, NAMES, self.main)]
        self.table(184, ['RENDERER', 'GPU MS', 'P95 MS', 'EQ. FPS', 'FPS (1)', 'FPS (3)'],
                   [239, 319, 400, 480, R-8], rows, 34, 13.2, 2)
        dx11, base, fast = self.main
        a, b = [change(r['median_ms'], fast['median_ms']) for r in (dx11, base)]
        self.prose(331, f'The optimized DX12 frame took {num(fast["median_ms"])} ms on the GPU at the '
                   f'median, {a} DX11 and {b} the DX12 baseline.', 382, size=15.4, dy=20, color=INK)
        self.prose(394, 'GPU columns show the median and 95th percentile with one frame in flight. '
                   'Equivalent FPS divides 1,000 by the median GPU time in milliseconds. FPS (1) and FPS (3) '
                   'count completed offscreen frames per second with one or three frames allowed in flight. '
                   'Both include CPU work and waiting.', 453)
        self.rule(474, color=MUTED)
        self.subsection(502, 'New runs    /    different timing scopes', '4K output    ·    4,096 lights')
        labels = [('pt', 'DXR path tracing'), ('quality', 'DXR + RR Quality'), ('ue', 'UE 5.8.2 MegaLights')]
        context = [[label, num(self.context[m]['n'], 0), *(num(self.context[m][k]) for k in
                  ('median_ms', 'p95_ms', 'fps_at_median_ms'))] for m, label in labels]
        self.table(535, ['RENDERER', 'FRAMES', 'GPU MS', 'P95 MS', 'EQ. FPS'],
                   [287, 378, 472, R-8], context, 27, 11.6)
        self.prose(654, 'Each follow-up run used 64 warm-up frames on the same laptop. Our DXR tracer '
                   'took one sample per pixel at 4K. Ray Reconstruction (RR) Quality used a 1440p input. '
                   f'The RR pass alone took {num(self.context["quality"]["rr_ms"])} ms at the median.', 700)
        self.prose(718, 'Unreal reports the full engine GPU frame. Its separate MegaLights counter had a '
                   f'median of {num(self.context["ue"]["megalights_ms"])} ms. Timing boundaries, materials '
                   'and light transport differ across renderers. These observations cannot establish a '
                   'cross-renderer speedup.', 773, color=INK)

    def groups(self, y, start, labels, fields, count=3):
        """A common two-level heading with aligned numeric columns beneath each band."""
        span = (R-start)/count
        columns = []
        for i, (name, color) in enumerate(labels):
            x = start + i*span
            width = span/len(fields)
            self.text(x+span/2, y, name, 11.4, 'B', color, 'c', -.14)
            self.rule(y+7, x+3, x+span-3, color, 1)
            for j, field in enumerate(fields):
                end = x+(j+1)*width-6
                self.mono(end, y+23, field, 'r', size=8.05, fit=width-5)
                columns.append(end)
        self.rule(y+30, color=INK, weight=.8)
        return columns

    def sweep(self):
        self.page(3, '03   /   summary.csv    ·    3,840 × 2,160    ·    depth 1', 'One to 4,096 lights.')
        self.subsection(150, 'Median GPU time in milliseconds', 'Lower is faster')
        for i, (name, col) in enumerate(zip(NAMES, COLORS)):
            x = [L+7, L+112, L+272][i]
            self.rect(x, 171, 10, 7, col)
            self.text(x+16, 178, name, 10.1, 'S', INK)
        left, top, bottom = 78, 201, 358
        vals = [[float(self.row(m, n)['median_ms']) for m in MODES] for n in COUNTS]
        step = max(1, math.ceil(max(map(max, vals))/4))
        for i in range(5):
            y = bottom-(bottom-top)*i/4
            self.mono(left-9, y+3, str(i*step), 'r')
            self.rule(y, left, R, MUTED if not i else LINE)
        for i, (n, values) in enumerate(zip(COUNTS, vals)):
            x = left+(i+.5)*(R-left)/len(COUNTS)
            for j, v in enumerate(values):
                h = v*(bottom-top)/(4*step)
                self.rect(x-18+13*j, bottom-h, 10, h, COLORS[j])
            self.mono(x, bottom+16, num(n, 0), 'c', INK, 9.1)
        self.subsection(418, '4K    /    one frame in flight', 'GPU MS    ·    Eq. FPS    ·    measured FPS')
        self.mono(L+6, 472, 'LIGHTS')
        edges = self.groups(449, 103, zip(NAMES, COLORS), ['MS', 'EQ. FPS', 'FPS'])
        for i, n in enumerate(COUNTS):
            y = 479+25*i
            if i % 2 == 0:
                self.rect(L, y+.5, S, 24, TINT)
            self.text(L+6, y+17, num(n, 0), 10.5, 'B')
            for j, m in enumerate(MODES):
                row = self.row(m, n)
                for k, field in enumerate(('median_ms', 'equivalent_fps', 'fps')):
                    self.text(edges[j*3+k], y+17, num(row[field]), 10.3, 'M', COLORS[j], 'r', fit=44)
            self.rule(y+25)
        frames, rounds = int(self.main[0]['frames']), int(self.main[0]['rounds'])
        self.prose(686, f'At each light count, the renderer used 136 shadow projections. The eight '
                   'accent slots kept individual projections. Each remaining projection represented '
                   'one group of up to 32 lamps. This approximation can merge distinct shadows.', 729)
        self.prose(749, f'We held the scene at 24 seconds. Each of the {rounds} rounds included '
                   f'{self.run["warmup"]} warm-up frames and {frames//rounds} timed frames per configuration. '
                   'The second round reversed the order to limit the effect of drift.', 786, size=10.6, dy=14.5)

    def pipeline(self):
        self.page(4, '04   /   summary.csv    +    motion.csv    +    run.json', 'Inside one frame.')
        self.subsection(150, 'GPU pass times    /    4K    /    4,096 lights', 'Median ms    ·    depth 1')
        keys = ['field_ms', 'lighting_ms', 'models_ms', 'resolve_ms', 'median_ms']
        rows = [[name, *(num(r[k], 3) for k in keys)] for r, name in zip(self.main, NAMES)]
        self.table(184, ['RENDERER', 'FIELD', 'LIGHTING', 'MODELS', 'RESOLVE', 'FRAME'],
                   [237, 321, 399, 481, R-8], rows, 26, 11.3, 2)
        self.prose(294, 'Lighting includes field construction and shadows. DX11 has no field timestamp. '
                   'Models draws the figures and reflections. Resolve shades the room and lamps. '
                   'Pass medians need not sum to the frame median.', 328, size=10.55, dy=14.1)
        self.prose(344, f'The 4K resource payload was {num(166762432/2**20)} MiB on DX11 and '
                   f'{num(self.run["payload_bytes"]/2**20)} MiB on DX12. The DX12 default heap required '
                   f'{num(self.run["default_heap_bytes"]/2**20)} MiB. These counts exclude driver overhead.',
                   361, size=10.3, dy=13.7, color=INK)
        self.subsection(385, 'CPU submission and completed frames', 'Depth 3    ·    offscreen')
        labels = list(zip(NAMES, COLORS))
        edges = self.groups(418, 169, labels, ['CPU MS', 'FPS'])
        self.mono(L+6, 441, 'OUTPUT')
        self.mono(160, 441, 'LIGHTS', 'r')
        for i, (w, n) in enumerate([(1920,128), (1920,4096), (3840,128), (3840,4096)]):
            y = 448+27*i
            if w == 3840:
                self.rect(L, y+.5, S, 26, TINT)
            self.text(L+6, y+18, '1080p' if w == 1920 else '4K', 10.5, 'B')
            self.text(160, y+18, num(n, 0), 11, 'M', INK, 'r')
            for j, m in enumerate(MODES):
                r = self.row(m, n, w, 3)
                for k, field in enumerate(('submit_ms','fps')):
                    self.text(edges[j*2+k], y+18, num(r[field], 3-k), 11.1, 'M', COLORS[j], 'r')
            self.rule(y+27)
        self.prose(581, 'CPU ms measures median recording and submission time. DX11 flushes the immediate '
                   'context. DX12 submits a command list. The FPS clock includes waiting for the last frame '
                   'to finish. Startup, presentation and PNG export fall outside the interval.', 626,
                   size=10.6, dy=14.5)
        self.subsection(655, 'Moving lights    /    4K    /    4,096 lights', 'Depth 3    ·    measured FPS')
        self.table(683, ['SCENE', 'DX11', 'DX12 BASELINE', 'DX12 OPTIMIZED'], [287, 416, R-8],
                   [['32-second cycle', *[num(self.motion[m]['fps']) for m in MODES]]], 24, 11.6)
        self.prose(742, 'Each round sampled 140 equally spaced moments across the wave of lamps. '
                   'The renderer advanced scene time by 32/140 seconds per frame, independently of '
                   'real time. The table above measures how quickly it finished the sequence.', 780,
                   size=10.6, dy=14.5)

    def ablation(self):
        self.page(5, '05   /   ablation.csv    +    run.json', 'Which changes helped?')
        chosen = self.masks[self.winner]
        self.prose(144, f'A 45-frame pilot led us to choose mask {self.winner} for the optimized build. '
                   f'We then timed {len(self.masks)} combinations at 4K with 4,096 lights. '
                   'The main study measured the selected build again.', 184, size=11.9, dy=16)
        self.subsection(212, 'DX12    /    one frame in flight', 'Median GPU ms    ·    lower is faster')
        xs = (80, 368, 433, 494, R-6)
        for x, name in zip(xs, ['MASK', 'GPU MS', 'P95 MS', 'EQ. FPS', 'FPS']):
            self.mono(x, 239, name, 'r')
        self.mono(96, 239, 'ACTIVE CHANGES')
        self.rule(247, color=INK)
        biggest = max(float(r['median_ms']) for r in self.masks.values())
        pitch = min(27, 269 / len(self.masks))
        for i, (mask, r) in enumerate(sorted(self.masks.items())):
            y = 247+pitch*i
            active = [name for bit, name in [(1,'Wave'),(2,'Direct'),(4,'Index'),(8,'Lean')] if mask & bit]
            col = TEAL if mask == self.winner else INK
            if mask == self.winner:
                self.rect(L, y+.4, S, pitch-.8, TINT)
                self.rect(L, y+.4, 2.4, pitch-.8, TEAL)
            base = y+pitch/2+3.4
            self.text(xs[0], base, mask, 10.5, 'M', col, 'r')
            self.text(96, base, ' + '.join(active) or 'Baseline', 10.3, 'S', col, fit=123)
            self.rect(225, y+pitch/2-3, 84*float(r['median_ms'])/biggest, 6, col)
            for x, k in zip(xs[1:], ['median_ms','p95_ms','equivalent_fps','fps']):
                self.text(x, base, num(r[k], 3 if k == 'median_ms' else 2), 10.7, 'M', col, 'r')
            self.rule(y+pitch)
        diff = change(self.masks[0]['median_ms'], chosen['median_ms'])
        best = min(self.masks, key=lambda k: float(self.masks[k]['median_ms']))
        gap = float(chosen['median_ms'])-float(self.masks[best]['median_ms'])
        finding = ('It had the lowest median.' if best == self.winner else
                   f'Mask {best} was {num(gap,3)} ms lower, a small gap in two runs.' if gap < .01 else
                   f'Mask {best} had the lowest median at {num(self.masks[best]["median_ms"],3)} ms.')
        self.prose(545, f'Mask {self.winner} took {num(chosen["median_ms"],3)} ms at the median, '
                   f'{diff} mask 0. {finding} Index and Lean are alternative resolve methods.',
                   584, color=INK)
        for x, y, label, body in [
                (L,610,'1    Wave', 'WaveActiveSum combines lamp powers and position weights within '
                 'a shader wave during field construction.'),
                (319,610,'2    Direct', 'The lighting shader skips empty groups of lamps and avoids '
                 'work in unused regions of the receiver grid.'),
                (L,704,'4    Index', 'Each frame rebuilds 512 KiB of angular bitsets for the current lamps. '
                 'Camera and reflected rays use them to skip rows.'),
                (319,704,'8    Lean', 'This resolve path tests a geometric bound before evaluating '
                 'a fixture. It reads no angular index.')]:
            self.text(x, y, label, 13.4, 'B', TEAL, track=-.26)
            self.prose(y+20, body, y+77, x, 249, 10.55, 13.9)

    def checks(self):
        self.page(6, '06   /   images.csv    +    frames/*.png', 'What changed on screen?')
        self.subsection(148, 'Matching crops    /    4,096 lights    /    24 seconds', '4K originals')
        # Clip the same 1,440 x 1,152 source pixels out of each full-resolution PDF image.
        width = 171
        scale = width/1440
        for i, m in enumerate(MODES):
            x = L + i*(S-width)/2
            self.c.saveState()
            path = self.c.beginPath()
            path.rect(x, H-165-1152*scale, width, 1152*scale)
            self.c.clipPath(path, stroke=0)
            self.c.drawImage(str(self.photos[m]), x-1200*scale, H-165-(2160-510)*scale,
                             3840*scale, 2160*scale)
            self.c.restoreState()
            self.mono(x, 318, NAMES[i].upper(), color=COLORS[i], size=9)
        self.subsection(355, 'Whole image    /    24 seconds', 'Absolute RGB differences    ·    0 to 255')
        labels = [('DX12 baseline vs DX11', INK), ('Optimized vs DX12 baseline', TEAL)]
        edges = self.groups(385, 106, labels, ['RMS', 'P99', 'MAX', 'PIXEL %'], 2)
        self.mono(L+6, 408, 'LIGHTS')
        for i, n in enumerate(COUNTS):
            y = 415+22*i
            if i % 2 == 0:
                self.rect(L, y+.5, S, 21, TINT)
            self.text(L+6, y+14.9, num(n, 0), 10.3, 'B')
            for j, (a, b) in enumerate([('dx12','dx11'), ('fast','dx12')]):
                r = self.images[a, b, n, 24., '']
                values = (small(r['rms'], 4), num(r['p99'], 0),
                          num(r['max_delta'], 0), small(r['changed_pct'], 3))
                for k, value in enumerate(values):
                    self.text(edges[j*4+k], y+14.9, value, 10.3, 'M', labels[j][1], 'r', fit=49)
            self.rule(y+22)
        self.prose(593, 'RMS is the root mean square over displayed 8-bit RGB channels. P99 uses the '
                   'nearest rank across absolute channel differences. Pixel % counts pixels where at '
                   'least one channel changed.', 630, size=10.45, dy=14.3)
        extra = [(t, r) for (a, b, n, t, flags), r in self.images.items()
                 if a == 'fast' and b == 'dx12' and n == 4096 and not flags]
        peak = max(float(r['max_delta']) for t, r in extra)
        rms = max(float(r['rms']) for t, r in extra)
        unit = 'level' if peak == 1 else 'levels'
        finding = (f'The largest channel difference was {num(peak,0)} {unit}. The highest frame RMS '
                   f'was {small(rms,4)}.' if peak else
                   'Every compared RGB value matched between the baseline and optimized DX12 captures.')
        switches = [r for (a,b,n,t,flags),r in self.images.items() if a == 'fast' and b == 'dx12'
                    and n == 4096 and t == 24 and flags in ('--no-shadows','--no-gi','--individual')]
        appendix = ''
        if len(switches) == 3:
            maximum = max(float(r['max_delta']) for r in switches)
            appendix = (' We also tested shadows off, bounce off and individual lamp projections separately. '
                        f'The maximum channel difference across those checks was {num(maximum,0)}.')
        self.text(L, 658, 'Across the cycle', 15.1, 'B', track=-.34)
        self.prose(680, f'We compared both DX12 paths at {len(extra)} moments with 4,096 lights. '
                   f'{finding}{appendix}', 732, size=10.9, dy=14.9)
        self.rule(749)
        self.prose(768, 'Two renders can agree and still share the same shadow error. These still frames '
                   'test the port and shader changes. They cannot establish physical accuracy or stability '
                   'in motion.', 785, size=10.1, dy=13.4, color=INK)

    def still(self, name, x, y, width, ratio):
        height = width*ratio
        self.c.drawImage(str(self.photos[name]), x, H-y-height, width, height)

    def shadows(self):
        self.page(7, '07   /   studio/*.png    +    studio.csv', 'Shadows in close-up.')
        self.subsection(144, 'Studio    /    self-shadowing', 'Cinema    ·    4,096 lights    ·    0 seconds')
        for i, (state, label, color) in enumerate([
                ('before', 'BEFORE    /    DETAIL OFF', INK), ('after', 'AFTER    /    DETAIL ON', TEAL)]):
            x = L + 269*i
            self.mono(x, 169, label, color=color, size=9.4)
            self.still(f'body-{state}.png', x, 179, 259, 728/940)
            self.still(f'floor-{state}.png', x, 413, 259, 558/1560)
        self.subsection(402, 'Floor shadows', 'Classic    ·    512 lights    ·    10 seconds')
        self.prose(528, 'The stripes on the rear figure recede. For eight accents, Detail uses 496,392 triangles '
                   'in two sets of four 1,024 × 1,024 stereographic views. The 128 grouped maps stay at 256 × 256.',
                   546, color=INK)
        self.prose(570, 'A separate pass projects the full mesh onto the floor and a simplified mesh onto '
                   'the walls. One byte per output pixel stores eight shadow bits. A 5 × 5 filter softens '
                   'the edges. A second byte holds eight silhouette samples for this fixed camera and mesh.',
                   604, size=10.8, dy=14.6)
        self.subsection(630, 'Studio    /    4K at 24 seconds', 'Median GPU ms    ·    measured FPS')
        edges = [214 + i*(R-8-214)/6 for i in range(7)]
        rows = [[label, *[num(self.studio[m,n][field]) for n in COUNTS]]
                for label,m,field in [('Standard  /  ms','standard','median_ms'),
                                     ('Detail  /  ms','detail','median_ms'),
                                     ('Standard  /  FPS','standard','fps'),
                                     ('Detail  /  FPS','detail','fps')]]
        self.table(657, ['ACTIVE LIGHTS', *[num(n,0) for n in COUNTS]], edges, rows, 21, 10.1, 3)
        self.prose(777, 'Each Studio mode reserves the same 172.68 MiB of scene resources at 4K. '
                   'Page 2 uses the standard build.', 781, size=10.05)

    def cinema(self):
        self.page(8, '08   /   studio/cinema-*.jpg    +    studio.csv', 'A minute of light.')
        self.subsection(144, 'Studio    /    Cinema', '4,096 lights    ·    60-second cycle')
        for i, phase in enumerate(PHASES):
            x, y = L+269*(i%2), 161+172*(i//2)
            self.still(f'cinema-{phase}.jpg', x, y, 259, 9/16)
            self.mono(x, y+160, f'{phase:02} S', color=TEAL, size=9.2)
        self.prose(520, 'Studio opens on a warm key light. Cyan and gold spread across the room, reach '
                   'the classic 24-second pose at 30 seconds, then fade back. Cinema keeps Detail enabled.',
                   552, size=11.15, dy=15.1, color=INK)
        self.subsection(574, '4K    /    three frames in flight', 'GPU time and offscreen throughput')
        classic, detail, moving = [self.studio[m,4096] for m in ('standard','detail','cinema')]
        labels = ['Standard, 24 s', 'Detail, 24 s', 'Cinema, moving']
        rows = [[label, *[num(r[k], 3 if k == 'median_ms' else 2) for k in
                          ('median_ms','p95_ms','equivalent_fps','fps')]]
                for label,r in zip(labels,(classic,detail,moving))]
        self.table(598, ['STUDIO MODE','GPU MS','P95 MS','EQ. FPS','MEASURED FPS'],
                   [280,365,446,R-8], rows, 22.5, 11.2, 2)
        delta = float(detail['median_ms'])-float(classic['median_ms'])
        direction = 'more' if delta >= 0 else 'less'
        self.prose(696, f'At 24 seconds, Detail took {num(abs(delta),3)} ms {direction} GPU time than Standard. '
                   'Each mode ran twice with 64 warm-ups and 140 timed frames per round. '
                   'Cinema sampled one full cycle per round, advancing 60/140 seconds per frame.', 738,
                   size=10.85, dy=14.6)
        self.rule(752)
        self.mono(L, 775, 'F2   FPS COUNTER      L   CINEMA / CLASSIC      H   DETAIL      F   FULLSCREEN',
                  color=INK, size=9.4, fit=S)


def build():
    stream = BytesIO()
    # Store binary Flate streams directly. ASCII85 adds 25% to lossless images.
    before = rl_config.useA85
    try:
        rl_config.useA85 = False
        Report(stream, *load()).draw()
    finally:
        rl_config.useA85 = before
    target = DOCS / 'field-notes.pdf'
    target.write_bytes(stream.getvalue())
    print(target.name, len(stream.getvalue()), 'bytes,', len(SECTIONS), 'pages')


if __name__ == '__main__':
    build()
