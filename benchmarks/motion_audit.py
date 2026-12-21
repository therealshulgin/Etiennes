"""Recalculate the RTX 4090 moving-gallery study from the portable timing tables."""
import csv
import hashlib
import math
from pathlib import Path
from statistics import median

DATA = Path(__file__).resolve().parents[1] / "docs" / "data" / "motion4090"
HASHES = {
    "frames": "64f588f45743ab50ed182b8e97ec52948a859751666e4dd07b6c19093947d8c7",
    "trials": "57878dbd79cca66fd1aed76165da1e636e6073e208de17e0c97afa6a063e2e1f",
    "summary": "d01caa153eea5f31e13ccfc75ec24ad30634948032ef33bbff329f38bd2731d3",
}
MODES = ("etiennes", "native", "quality", "ue")
CASES = [("minute", 4096)] + [("sweep", 128 << k) for k in range(6)]


def require(ok, message):
    if not ok:
        raise ValueError(message)


def read(name, folder):
    path = folder / (name + ".csv")
    require(hashlib.sha256(path.read_bytes()).hexdigest() == HASHES[name], f"Changed file {path}")
    with path.open(encoding="ascii", newline="") as src:
        return list(csv.DictReader(src, strict=True))


def trial_id(row):
    return row["phase"], int(row["lights"]), int(row["trial"])


def check_captures():
    folder = DATA.parents[1] / "motion"
    manifest = folder / "captures.csv"
    expected = "1bd92c53f3fb0854fb82d75e099992981446aa21610251466d47241507ad730f"
    require(hashlib.sha256(manifest.read_bytes()).hexdigest() == expected, "Changed crop manifest")
    with manifest.open(encoding="ascii", newline="") as src:
        rows = list(csv.DictReader(src, strict=True))
    require(len(rows) == 15, "Incomplete crop set")
    for row in rows:
        path = folder / row["file"]
        require(hashlib.sha256(path.read_bytes()).hexdigest() == row["png_sha256"], f"Changed crop {path}")
    print("Verified 15 PNG crops. The original 4K files are outside this checkout.")


def check_minute(samples, diagnostic, trials):
    poses = {}
    for mode in MODES:
        repeats = samples[mode]
        times = [t for run in repeats for t in run]
        poses[mode] = list(map(median, zip(*repeats)))
        fit = [sum(t * hz <= 10**9 for t in times) for hz in (144, 240)]
        print(f"  {mode:9} max {max(times)/1e6:.6f} ms, {fit[0]}/{len(times)} within 1/144 s, "
              f"{fit[1]}/{len(times)} within 1/240 s")
    for mode in ("native", "quality"):
        wins = sum(a < b for a, b in zip(poses["etiennes"], poses[mode]))
        rr = median(map(median, diagnostic[mode])) / 1e6
        print(f"  Lower Etienne's GPU time vs {mode} at {wins}/3600 poses. RR interval {rr:.6f} ms.")
    for col in ("megalights_ms", "lightgrid_ms"):
        print(f"  UE diagnostic {col} {median(float(t[col]) for t in trials):.6f}")


def audit(folder=DATA):
    frames = read("frames", folder)
    trials = read("trials", folder)
    summaries = read("summary", folder)
    require((len(frames), len(trials), len(summaries)) == (15120, 21, 28), "Unexpected table size")
    index = {trial_id(t): t for t in trials}
    summary = {(r["phase"], int(r["lights"]), r["renderer"]): r for r in summaries}
    groups = {k: [] for k in index}
    for row in frames:
        groups[trial_id(row)].append(row)
    for phase, lights in CASES:
        start, n = (0, 3600) if phase == "minute" else (1440, 240)
        keys = [(phase, lights, i) for i in (1, 2, 3)]
        loops = [index[k] for k in keys]
        runs = [groups[k] for k in keys]
        for key, run in zip(keys, runs):
            require([int(r["scene_frame"]) for r in run] == list(range(start, start + n)), key)
        samples, diagnostic = {}, {}
        for mode in MODES:
            col = "ue_rhi_ns" if mode == "ue" else mode + "_ns"
            samples[mode] = [[int(r[col]) for r in run] for run in runs]
            require(all(min(ts) > 0 for ts in samples[mode]), f"Invalid duration for {mode}")
            if mode in ("native", "quality"):
                diagnostic[mode] = [[int(r[mode + "_rr_ns"]) for r in run] for run in runs]
                for total, rr in zip(samples[mode], diagnostic[mode]):
                    require(all(0 < a < b for a, b in zip(rr, total)), f"Invalid RR interval for {mode}")
            medians = [median(ts) / 1e6 for ts in samples[mode]]
            ms = median(medians)
            p95 = median(sorted(ts)[math.ceil(n * 0.95) - 1] for ts in samples[mode]) / 1e6
            spread = (max(medians) - min(medians)) * 100 / ms
            fps = mega = None
            if mode == "ue":
                mega = median(float(r["megalights_ms"]) for r in loops)
            else:
                fps = median(n * int(r[mode + "_hz"]) / int(r[mode + "_ticks"]) for r in loops)
            key = phase, lights, mode
            expected = summary[key]
            values = dict(median_gpu_ms=ms, gpu_equivalent_fps=1000/ms, p95_ms=p95,
                          offscreen_fps=fps, min_median_ms=min(medians), max_median_ms=max(medians),
                          spread_pct=spread, megalights_ms=mega)
            for field, measured in values.items():
                v = expected[field]
                ok = v == "" if measured is None else math.isclose(float(v), measured, abs_tol=1e-9, rel_tol=0)
                require(ok, f"Summary mismatch {key} {field}")
            if spread > 5:
                print(f"  Review spread of {spread:.2f}% for {mode} {phase} {lights} lights")
            if phase == "minute":
                rate = f"{fps:.1f} offscreen FPS" if fps else "engine frame"
                print(f"{mode:9} {ms:.6f} ms, P95 {p95:.6f} ms, {1000/ms:.1f} equiv. FPS, {rate}")
        if phase == "minute":
            check_minute(samples, diagnostic, loops)
    print("Verified 60,480 GPU intervals across 84 trials and 28 summaries in Study 04.")
    check_captures()


if __name__ == "__main__":
    audit()
