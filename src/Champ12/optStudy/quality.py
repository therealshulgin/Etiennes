"""Compare two local Studio builds, in reference/candidate order.

python -B quality.py stills old/ChampStudio.exe new/ChampStudio.exe --out new-4k
python -B quality.py film old/Film.exe new/Film.exe --out new-film --width 640

The supplied renderers use the GPU, one at a time. Analysis uses Pillow, NumPy
and Python 3.11+. Exit 0 means every RGB byte matched. Exit 1 means a completed
comparison found differences. Exit 2 means the comparison could not finish.
"""
import argparse
import csv
import hashlib
import json
import math
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import threading

import numpy as np
from PIL import Image, ImageChops


FPS = 60
LENGTH = 3600
ENV = {k: v for k, v in os.environ.items()
       if not k.upper().startswith(("CHAMP_", "DEFILE_", "MARBRE_"))}
TIMEOUT = 600


def require(ok, message):
    if not ok:
        raise ValueError(message)


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def build(exe):
    assets = [*exe.parent.glob("*.bin"), *(exe.parent / "shaders").glob("*.cso")]
    placement = exe.parent / "placement.txt"
    if placement.is_file():
        assets.append(placement)
    return dict(executable=exe.name, sha256=digest(exe),
                assets={f.relative_to(exe.parent).as_posix(): digest(f) for f in sorted(assets)})


def stills(smoke):
    """All sample times are represented as integer indices on the 60 Hz grid."""
    detail = {(1, 0), (512, 600), (4096, 1440)}
    cinema = {0, 960, 1800, 2760, 3600}
    if not smoke:
        # Cover the original seven populations and both sides of rank boundaries.
        detail.update((n, 1440) for n in (1, 8, 128, 256, 512, 1024, 2048, 4096))
        for i, n in enumerate((8, 64, 128, 256, 512, 1024, 2048, 4096)):
            detail.update((n + d, 90 + 218*i + d) for d in (-1, 0, 1) if n+d <= 4096)
        detail.update((4096, f) for f in (*range(0, 1920, 240), 1919, 1920))
        cinema.update(range(0, LENGTH, 120))
        cinema.update((1, LENGTH - 1))
        for f in (960, 1800, 2760):
            cinema.update((f - 1, f + 1))
        # Bracket both crossings of the daylight and room-fill smoothstep edges.
        for threshold in (.02, .07, .985):
            edge = LENGTH * math.acos(1. - 2*threshold) / (2*math.pi)
            for f in (math.floor(edge), math.ceil(edge)):
                cinema.update((f, LENGTH - f))
    return ([(20, n, f) for n, f in sorted(detail)] +
            [(52, 4096, f) for f in sorted(cinema)])


def regions(w, h):
    # Pixel-centre boundaries. The last two crops match the Studio report.
    def row(percent):
        return (percent*h + 49)//100
    def crop(box):
        x0, y0, x1, y1 = box
        return tuple(round(v*w/3840) for v in (x0, y0, x1, y1))
    return {"full": (0, 0, w, h), "ceiling": (0, 0, w, row(50)),
            "mannequins": (0, row(56), w, row(80)), "floor": (0, row(82), w, h),
            "body_crop": crop((1630, 1060, 2570, 1788)),
            "floor_crop": crop((1050, 1550, 2610, 2108))}


def histogram(delta, box):
    x0, y0, x1, y1 = box
    if delta is None:
        counts = np.zeros(256, dtype=np.int64)
        counts[0] = 3 * (x1-x0) * (y1-y0)
        return counts, 0
    a = delta[y0:y1, x0:x1]
    counts = np.zeros(256, dtype=np.int64)
    changed = 0
    for top in range(0, len(a), 128):
        piece = a[top:top+128]
        counts += np.bincount(piece.ravel(), minlength=256)
        changed += int(np.count_nonzero(piece.max(axis=2)))
    return counts, changed


LEVEL = np.arange(256, dtype=np.int64)
SQUARED = LEVEL**2


def metrics(counts, changed):
    cdf = counts.cumsum()
    n = int(cdf[-1])
    require(n > 0 and n % 3 == 0, "Invalid region size")
    def pct(permille):
        return int(np.searchsorted(cdf, (n*permille + 999)//1000))
    return dict(pixels=n//3, changed_pixels=changed, changed_pct=300.*changed/n,
                changed_channels=n-int(counts[0]), max_delta=pct(1000),
                p50=pct(500), p95=pct(950), p99=pct(990), p99_9=pct(999),
                mae=float(counts @ LEVEL)/n, rms=math.sqrt(float(counts @ SQUARED)/n))


class Analysis:
    def __init__(self, path, size, frames, areas):
        self.out, self.size = path, size
        self.boxes = regions(*size)
        self.totals = {name: np.zeros(256, dtype=np.int64) for name in self.boxes}
        self.counts = {name: 0 for name in self.boxes}
        self.seen = self.different = 0
        self.gpu = None
        self.ends = {}
        self.columns = ("sample", "mask", "lights", "frame", "time_seconds", "width", "height")
        stat = tuple(metrics(*histogram(None, (0, 0, 1, 1))))
        self.frames = csv.DictWriter(frames, fieldnames=(*self.columns, "old_rgb_sha256", "new_rgb_sha256",
                                     "equal", "error_map", *stat), lineterminator="\n")
        self.areas = csv.DictWriter(areas, fieldnames=(*self.columns, "region", *stat), lineterminator="\n")
        self.frames.writeheader()
        self.areas.writeheader()

    def adapter(self, log):
        text = log.read_text(encoding="utf-8", errors="replace")
        gpu = re.findall(r"^GPU ([^\r\n]+)", text, re.M)
        require(len(gpu) == 1, "Missing or ambiguous GPU identity in " + log.name)
        if self.gpu is None:
            self.gpu = gpu[0].strip()
        require(self.gpu == gpu[0].strip(), "Renderer selected a different GPU in " + log.name)
        return text

    def compare(self, mask, lights, frame, old, new):
        w, h = self.size
        require(len(old) == len(new) == 3*w*h, "Unexpected RGB byte count")
        name = f"m{mask}-l{lights}-f{frame:04d}"
        common = dict(zip(self.columns, (name, mask, lights, frame, f"{frame/FPS:.9f}", w, h)))
        old_hash, new_hash = (hashlib.sha256(data).hexdigest() for data in (old, new))
        if mask == 52 and frame in (0, LENGTH):
            self.ends[frame] = (old_hash, new_hash)
        equal = old == new
        delta, error_map = None, ""
        if not equal:
            self.different += 1
            diff = ImageChops.difference(Image.frombytes("RGB", self.size, old),
                                         Image.frombytes("RGB", self.size, new))
            delta = np.asarray(diff)
            error_map = f"errors/{name}.png"
            (self.out / "errors").mkdir(exist_ok=True)
            with (self.out / error_map).open("xb") as f:
                diff.save(f, "PNG", compress_level=1)
        for key, box in self.boxes.items():
            counts, changed = histogram(delta, box)
            self.totals[key] += counts
            self.counts[key] += changed
            stats = metrics(counts, changed)
            if key == "full":
                self.frames.writerow(dict(**common, old_rgb_sha256=old_hash, new_rgb_sha256=new_hash,
                                          equal=int(equal), error_map=error_map, **stats))
            else:
                self.areas.writerow(dict(**common, region=key, **stats))
        self.seen += 1
        return equal

    def summary(self):
        result = dict(gpu=self.gpu, samples=self.seen, exact=self.seen-self.different,
                      mismatches=self.different, boxes_xyxy=self.boxes,
                      pooled={k: metrics(hist, self.counts[k]) for k, hist in self.totals.items()})
        if 0 in self.ends and LENGTH in self.ends:
            result["endpoint_match"] = {role: self.ends[0][i] == self.ends[LENGTH][i]
                                        for i, role in enumerate(("old", "new"))}
        return result


def render_still(exe, output, log, size, mask, n, frame, analysis):
    w, h = size
    cmd = [exe, "--bench", "--features", str(mask), "--width", str(w), "--height", str(h),
           "--lights", str(n), "--time", str(frame/FPS), "--frames", "1", "--warmup", "1",
           "--depth", "1", "--step", "0", "--png", output]
    with log.open("xb") as f:
        subprocess.run(cmd, check=True, stdout=f, stderr=subprocess.STDOUT, cwd=exe.parent,
                       env=ENV, timeout=TIMEOUT)
    text = analysis.adapter(log)
    require(f"mask={mask} depth=1 lights={n} individual=0 shadows=1 gi=1 warmup=1 frames=1 " in text,
            "Unexpected Studio configuration in " + log.name)
    with Image.open(output) as im:
        require(im.size == size and im.format == "PNG" and im.mode in ("RGB", "RGBA"),
                "Expected RGB or RGBA 4K PNG " + output.name)
        return im.convert("RGB").tobytes()


def run_stills(args, analysis):
    plan = stills(args.smoke)
    for i, (mask, n, frame) in enumerate(plan, 1):
        name = f"m{mask}-l{n}-f{frame:04d}"
        with tempfile.TemporaryDirectory(dir=args.out) as temp:
            paths, samples = [], []
            for role in ("old", "new"):
                pic = Path(temp) / f"{name}-{role}.png"
                paths.append(pic)
                log = args.out / "logs" / f"{name}-{role}.log"
                samples.append(render_still(getattr(args, role), pic, log, analysis.size, mask, n, frame, analysis))
            equal = analysis.compare(mask, n, frame, *samples)
            if args.keep or not equal:
                dest = args.out / "captures"
                dest.mkdir(exist_ok=True)
                for pic in paths:
                    pic.rename(dest / pic.name)
        print(f"{i}/{len(plan)}  {name}  {'identical' if equal else 'different'}", flush=True)
    require(len(plan) == analysis.seen, "Incomplete 4K samples")


def read_frame(pipe, buffer, size):
    view = memoryview(buffer)
    while view:
        got = pipe.readinto(view)
        require(got, "Incomplete RGBA frame from Film.exe")
        view = view[got:]
    # The fourth source byte is alpha. Treat it as padding for RGB comparison.
    return Image.frombytes("RGB", size, bytes(buffer), "raw", "RGBX").tobytes()


def film_block(exe, role, start, count, analysis, consume):
    size = analysis.size
    w, h = size
    log = analysis.out / "logs" / f"block-{start:04d}-{role}.log"
    record = log.with_suffix(".csv")
    cmd = [exe, "--features", "52", "--width", str(w), "--height", str(h),
           "--first", str(start), "--frames", str(count), "--preview", "--record", record]
    buffer = bytearray(w*h*4)
    with log.open("xb") as err, subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=err, bufsize=0,
                                                cwd=exe.parent, env=ENV) as process:
        # Keep a stalled producer from blocking readinto indefinitely.
        timer = threading.Timer(TIMEOUT, process.kill)
        timer.start()
        try:
            for frame in range(start, start+count):
                consume(frame, read_frame(process.stdout, buffer, size))
            require(process.stdout.read(1) == b"", "Film.exe sent extra frame data")
            require(process.wait() == 0, "Film.exe failed, inspect " + log.name)
        finally:
            timer.cancel()
            if process.poll() is None:
                process.kill()
                process.wait()
    text = analysis.adapter(log)
    require(f"RGBA8 {w}x{h} mask=52 first={start} frames={count} fps=60" in text
            and f"Complete: {count} frames" in text, "Unexpected Film configuration in " + log.name)
    with record.open(encoding="ascii", newline="") as src:
        cue = [(int(r["frame"]), int(r["lights"])) for r in csv.DictReader(src)]
    require(cue == [(i, 4096) for i in range(start, start+count)], "Unexpected lamp sequence")


def run_film(args, analysis):
    w, h = analysis.size
    # Film.exe rounds each trim's starting time to float32. Whole-second
    # boundaries preserve the original pose clock across the entire minute.
    for start in range(0, LENGTH, args.block):
        count = min(LENGTH - start, args.block)
        with tempfile.SpooledTemporaryFile(max_size=128*1024**2, dir=args.out) as old:
            film_block(args.old, "old", start, count, analysis, lambda i, rgb: old.write(rgb))
            old.seek(0)
            def compare(frame, rgb):
                analysis.compare(52, 4096, frame, old.read(w*h*3), rgb)
            film_block(args.new, "new", start, count, analysis, compare)
        print(f"{analysis.seen}/{LENGTH} poses, {analysis.different} different", flush=True)
    require(analysis.seen == LENGTH, "Incomplete full sequence")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="mode", required=True)
    still = sub.add_parser("stills", help="4K Studio samples, masks 20 and 52")
    film = sub.add_parser("film", help="Every Film.exe pose at reduced or full size, mask 52")
    for cmd in (still, film):
        cmd.add_argument("old", type=Path, help="Reference executable")
        cmd.add_argument("new", type=Path, help="Candidate executable")
        cmd.add_argument("--out", type=Path, required=True, help="New output directory")
    still.add_argument("--smoke", action="store_true", help="Only eight matched 4K pairs")
    still.add_argument("--keep", action="store_true", help="Retain matching PNG pairs too")
    film.add_argument("--width", type=int, default=640, help="Multiple of 32 through 3840 (default 640)")
    film.add_argument("--block", type=int, default=120, help="Whole seconds in frames, multiple of 60")
    args = parser.parse_args()
    args.old, args.new = args.old.resolve(strict=True), args.new.resolve(strict=True)
    require(args.old.is_file() and args.new.is_file() and not args.old.samefile(args.new),
            "Supply two distinct executable paths")
    w = getattr(args, "width", 3840)
    require(32 <= w <= 3840 and w % 32 == 0, "Width must be a multiple of 32 through 3840")
    if args.mode == "film":
        require(60 <= args.block <= LENGTH and args.block % 60 == 0,
                "Block size must be a multiple of 60 through 3600")
    args.out = args.out.resolve()
    args.out.mkdir(parents=True, exist_ok=False)
    (args.out / "logs").mkdir()
    size = (w, 9*w//16)
    def inputs():
        return {key: build(getattr(args, key)) for key in ("old", "new")}
    before = inputs()
    with (args.out / "frames.csv").open("x", encoding="utf-8", newline="") as frames, \
         (args.out / "regions.csv").open("x", encoding="utf-8", newline="") as areas:
        analysis = Analysis(args.out, size, frames, areas)
        if args.mode == "film":
            run_film(args, analysis)
        else:
            run_stills(args, analysis)
    require(before == inputs(), "Renderer binaries or assets changed during the comparison")
    report = dict(mode=args.mode, smoke=getattr(args, "smoke", False), block=getattr(args, "block", None),
                  width=w, height=size[1], fps_clock=FPS, inputs=before, **analysis.summary())
    report["interpretation"] = [
        "SHA-256 of tightly packed RGB8 bytes in row-major order. Alpha and file encoding are excluded.",
        "Pixel counts include any RGB change. Percentiles use nearest rank over absolute channel errors in 0..255.",
        "Each map stores the exact absolute RGB channel deltas without scaling. Boxes exclude the right and lower edge.",
        "Film comparisons cover frames 0..3599 at the reported dimensions. Only 4K stills test the 60 s endpoint."
    ]
    report["tables"] = {p.name: digest(p) for p in (args.out/"frames.csv", args.out/"regions.csv")}
    with (args.out / "summary.json").open("x", encoding="utf-8") as f:
        json.dump(report, f, indent=2, allow_nan=False)
        f.write("\n")
    print(f"{report['exact']}/{analysis.seen} byte-identical RGB pairs at {w}x{size[1]}. Results in {args.out}")
    return int(analysis.different > 0)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, OSError, subprocess.SubprocessError, KeyError) as error:
        print(f"Comparison failed. {error}", file=sys.stderr)
        sys.exit(2)
