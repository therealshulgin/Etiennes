"""Audit this report offline with Python 3.11+ and the standard library.

Run python verify.py from any directory. Studio and follow-up measurements are
checked separately when supplied. No historical timing table is required.
Image checks cover provenance, integrity and metric consistency. They do not
decode RGB pixels or rerun any renderer.
"""
import csv
import hashlib
import json
import math
import re
import statistics
import struct
import zlib
from collections import defaultdict
from datetime import datetime
from pathlib import Path

DOCS = Path(__file__).resolve().parent / "docs"
COUNTS = (1, 128, 256, 512, 1024, 2048, 4096)
MODES = ("dx11", "dx12", "fast")
MASKS = (0, 4, 1, 7, 2, 8, 3, 6, 11, 5)
CONFIG = "mode width height lights depth mask"
METRICS = ("frames rounds median_ms p95_ms mean_ms equivalent_fps fps submit_ms "
           "field_ms lighting_ms models_ms resolve_ms")
COUNTERS = ("frame frequency_hz t0 t1 t2 t3 t4 qpc_hz submit_start submit_end "
            "batch_start batch_end")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def rows(name, columns):
    with (DOCS / "data" / (name + ".csv")).open(encoding="utf-8-sig", newline="") as src:
        table = csv.DictReader(src, strict=True)
        require(sorted(table.fieldnames or []) == sorted(columns.split()), f"Unexpected {name} columns")
        for row in table:
            require(None not in row and None not in row.values(), f"Malformed {name} line {table.line_num}")
            yield row


def plan():
    """Reconstruct both interleaved rounds independently of the collector."""
    sweep = [(3840, 4096, 3), (3840, 128, 1), (3840, 2048, 1), (1920, 128, 3),
             (3840, 256, 1), (3840, 4096, 1), (3840, 1, 1), (3840, 512, 1),
             (1920, 4096, 3), (3840, 1024, 1), (3840, 128, 3)]
    ablation = [("dx12", 3840, 2160, 4096, 1, m) for m in MASKS]
    main = []
    for i, (w, n, depth) in enumerate(sweep):
        for j in range(len(MODES)):
            mode = MODES[(i + j) % len(MODES)]
            main.append((mode, w, w * 9 // 16, n, depth, 4 if mode == "fast" else 0))
    motion = [(m, 3840, 2160, 4096, 3, 4 if m == "fast" else 0) for m in MODES]
    for stage, cases in (("ablation", ablation), ("main", main), ("motion", motion)):
        for trial, sequence in enumerate((cases, reversed(cases)), 1):
            for case in sequence:
                yield stage, trial, *case


def label(stage, trial, mode, width, height, lights, depth, mask):
    time = 0 if stage == "motion" else 24
    return f"{stage}-{mode}-m{mask}-{width}-{lights}-q{depth}-r{trial}-s{time}"


def config(row):
    return (row["mode"], *(int(row[k]) for k in CONFIG.split()[1:]))


def verify_session(meta):
    gpu = meta["gpu"]
    require(re.fullmatch(r"(?:NVIDIA GeForce )?RTX (?:3080 Laptop(?: GPU)?|4090)", gpu),
            f"Unexpected GPU identity {gpu}")
    require(type(meta["winner"]) is int and meta["winner"] == 4, "Expected feature mask 4")
    expected = [label(*case) for case in plan()]
    for key, value in (("timed_frames", 140 * len(expected)), ("warmup", 64), ("order", expected)):
        if key in meta:
            require(meta[key] == value, f"Unexpected session {key}")
    print(f"Checking {gpu} with optimized mask 4.")
    if not (DOCS / "data" / "telemetry.csv").is_file():
        return
    columns = ("run point utc_start name driver_version pstate temperature.gpu "
               "clocks.current.graphics power.draw utilization.gpu memory.used")
    pending = {(key, point) for key in expected for point in ("before", "after")}
    starts = {}
    driver = meta.get("driver")
    for row in rows("telemetry", columns):
        key, point = row["run"], row["point"]
        require((key, point) in pending, f"Unexpected telemetry reading {key} {point}")
        pending.remove((key, point))
        if driver is None:
            driver = row["driver_version"]
        require(driver and row["name"] == gpu and row["driver_version"] == driver,
                f"GPU or driver changed for {key}")
        start = datetime.fromisoformat(row["utc_start"])
        require(start.tzinfo and starts.setdefault(key, start) == start, f"Invalid UTC metadata in {key}")
    require(not pending, f"Missing telemetry readings {sorted(pending)}")
    times = [starts[k] for k in expected]
    require(all(x < y for x, y in zip(times, times[1:])), "Telemetry differs from scheduled order")
    for key, value in (("start_utc", times[0]), ("last_run_utc", times[-1])):
        if key in meta:
            require(datetime.fromisoformat(meta[key]) == value, f"Inconsistent session {key}")
    print(f"Verified the run order and {2 * len(starts)} GPU and driver identity checks.")


def verify_stats(row, samples, durations, key):
    """Pool individual GPU spans. Count the wall-clock window once per batch."""
    n = len(samples)
    require(int(row["frames"]) == n and int(row["rounds"]) == len(durations),
            f"Wrong frame or round count for {key}")
    gpu, submit, field, lighting, models, resolve = map(sorted, zip(*samples))
    median = statistics.median
    expected = dict(median_ms=median(gpu), p95_ms=gpu[(95 * n + 99) // 100 - 1],
                    mean_ms=statistics.mean(gpu), equivalent_fps=1000 / median(gpu),
                    fps=n / math.fsum(durations), submit_ms=median(submit),
                    lighting_ms=median(lighting), models_ms=median(models),
                    resolve_ms=median(resolve))
    if row["mode"] == "dx11":
        require(row["field_ms"] == "", f"DX11 has no separate field timing in {key}")
    else:
        expected["field_ms"] = median(field)
    for name, value in expected.items():
        require(abs(float(row[name]) - value) <= 5.01e-9,
                f"{key} {name} differs, expected {value:.8f}, got {row[name]}")


def verify_timings(studio=None):
    """Audit the common counter layout without pooling across experiments."""
    if studio is None:
        prefix, stage_field, name = "", "stage ", "Main"
        pending = {label(*case): case for case in plan()}
        tables = (("main", "summary"), ("ablation", "ablation"), ("motion", "motion"))
    else:
        prefix, stage_field, name = "studio-", "", "Studio"
        pending = {key: case for key, (case, digest) in studio.items()}
        tables = (("studio", "studio"),)
        # Rebuild the original Windows CSV bytes from the published combined table.
        header = (COUNTERS.replace(" ", ",") + "\r\n").encode("ascii")
        raw = {key: hashlib.sha256(header) for key in studio}
    runs = {}
    for row in rows(prefix + "runs", "run " + stage_field + "trial " + CONFIG + " " + METRICS):
        key = row["run"]
        row.setdefault("stage", "studio")
        case = (row["stage"], int(row["trial"]), *config(row))
        require(pending.pop(key, None) == case, f"Unexpected, duplicate or mislabeled run {key}")
        runs[key] = row
    require(not pending, f"Missing runs {sorted(pending)}")

    frames = defaultdict(list)
    windows, prior_end = {}, {}
    for row in rows(prefix + "samples", "run " + COUNTERS):
        key = row["run"]
        require(key in runs, f"Unknown sample group {key}")
        fields = [row[k] for k in COUNTERS.split()]
        require(all(v.isascii() and v.isdigit() for v in fields), f"Invalid counter in {key}")
        if studio is not None:
            raw[key].update((",".join(fields) + "\r\n").encode("ascii"))
        i, hz, t0, t1, t2, t3, t4, qpc, begin, end, start, stop = map(int, fields)
        where = f"{key} frame {i}"
        require(i == len(frames[key]) < 140 and hz and qpc, f"Frame order or clock error in {where}")
        window = (start, stop, qpc)
        require(windows.setdefault(key, window) == window, f"Changed batch window in {where}")
        require(start <= prior_end.get(key, start) <= begin < end <= stop,
                f"Invalid or overlapping submission in {where}")
        prior_end[key] = end
        require(t0 <= t1 < t2 < t3 < t4 and (t0 == t1) == (runs[key]["mode"] == "dx11"),
                f"Invalid GPU pass boundaries in {where}")
        frames[key].append(((t4 - t0) * 1000 / hz, (end - begin) * 1000 / qpc,
                            (t1 - t0) * 1000 / hz, (t2 - t0) * 1000 / hz,
                            (t3 - t2) * 1000 / hz, (t4 - t3) * 1000 / hz))

    pooled, durations = defaultdict(list), defaultdict(list)
    for key, row in runs.items():
        require(len(frames[key]) == 140, f"Incomplete frame sequence in {key}")
        if studio is not None:
            require(raw[key].hexdigest() == studio[key][1], "Original Studio CSV differs for " + key)
        start, stop, qpc = windows[key]
        seconds = (stop - start) / qpc
        verify_stats(row, frames[key], [seconds], key)
        group = (row["stage"], *config(row))
        pooled[group].extend(frames[key])
        durations[group].append(seconds)
    for stage, table in tables:
        for row in rows(table, CONFIG + " " + METRICS):
            group = (stage, *config(row))
            require(group in pooled, f"Unexpected or duplicate summary {group}")
            verify_stats(row, pooled.pop(group), durations[group], group)
    require(not pooled, f"Missing summaries {sorted(pooled)}")
    print(f"{name} verified {sum(map(len, frames.values())):,} samples across {len(runs)} runs "
          f"and {len(durations)} pooled results.")


def verify_png(data, name, size_px=(3840, 2160)):
    """Check all chunk boundaries and CRCs, including the final IEND."""
    require(data[:8] == b"\x89PNG\r\n\x1a\n", f"Bad PNG signature in {name}")
    buf = memoryview(data)
    offset, has_pixels = 8, False
    while offset + 12 <= len(data):
        size, kind = struct.unpack_from(">I4s", data, offset)
        end = offset + 8 + size
        require(end + 4 <= len(data), f"Truncated chunk in {name}")
        require(zlib.crc32(buf[offset + 4:end]) == struct.unpack_from(">I", data, end)[0],
                f"Bad PNG CRC in {name}")
        if offset == 8 or kind == b"IHDR":
            require(offset == 8 and kind == b"IHDR" and size == 13 and
                    struct.unpack_from(">II", data, 16) == size_px,
                    f"Expected a {size_px[0]} x {size_px[1]} PNG in {name}")
        if kind == b"IDAT" and size:
            has_pixels = True
        if kind == b"IEND":
            require(has_pixels and not size and end + 4 == len(data), f"Bad PNG termination in {name}")
            return
        offset = end + 4
    raise ValueError(f"Missing PNG terminator in {name}")


def verify_images():
    folder = DOCS / "frames"
    required = {mode + ".png" for mode in MODES}
    require({f.name for f in folder.glob("*.png")} == required, "Unexpected 4K capture inventory")
    hashes = {}
    for row in rows("captures", "file sha256 bytes"):
        name = row["file"]
        require(name in required, f"Unexpected or duplicate capture {name}")
        required.remove(name)
        data = (folder / name).read_bytes()
        require(len(data) == int(row["bytes"]) and hashlib.sha256(data).hexdigest() == row["sha256"],
                f"Size or hash mismatch in {name}")
        verify_png(data, name)
        hashes[name[:-4], 4096, 24, ""] = row["sha256"]
    require(not required, f"Missing capture rows {sorted(required)}")

    pending = {(mode, ref, n, 24, "") for mode, ref in (("fast", "dx12"), ("dx12", "dx11"))
               for n in COUNTS}
    pending.update(("fast", "dx12", 4096, t, "") for t in (0, 4, 8, 12, 16, 20, 28, 31.75))
    pending.update(("fast", "dx12", 4096, 24, flag) for flag in ("no-shadows", "no-gi", "individual"))
    for row in rows("images", "mode reference lights time flags rms p99 max_delta changed_pct sha256 reference_sha256"):
        mode, ref = row["mode"], row["reference"]
        flags = row["flags"]
        condition = (int(row["lights"]), float(row["time"]), flags[2:] if flags.startswith("--") else flags)
        key = (mode, ref, *condition)
        require(key in pending, f"Unexpected or duplicate comparison {key}")
        pending.remove(key)
        for method, field in ((mode, "sha256"), (ref, "reference_sha256")):
            digest = row[field]
            require(re.fullmatch(r"[a-f0-9]{64}", digest) and
                    hashes.setdefault((method, *condition), digest) == digest, f"Hash disagreement in {key}")
        rms, p99, peak, changed = (float(row[f]) for f in ("rms", "p99", "max_delta", "changed_pct"))
        require(0 <= p99 <= peak <= 255 and peak.is_integer() and p99.is_integer() and
                0 <= rms <= peak and 0 <= changed <= 100,
                f"Invalid image metrics in {key}")
        # A changed pixel contributes at least one unit of squared error over its three channels.
        require((changed == 0) == (peak == 0) == (rms == 0) and
                (row["sha256"] != row["reference_sha256"] or peak == 0) and
                (changed - 1e-8) / 300 <= (rms + 1e-8)**2 and
                max(0, rms - 1e-8)**2 <= peak**2 * (changed + 1e-8) / 100,
                f"Inconsistent image metrics in {key}")
    require(not pending, f"Missing comparisons {sorted(pending)}")
    print(f"Verified 3 original 4K PNGs and 25 comparison records covering {len(hashes)} captures.")


def supplied(*names):
    """Treat missing optional experiments differently from incomplete releases."""
    present = {name for name in names if (DOCS / "data" / name).is_file()}
    require(not present or present == set(names), f"Missing related files {sorted(set(names) - present)}")
    return bool(present)


def verify_studio(main):
    info = json.loads((DOCS / "data/studio.json").read_text(encoding="utf-8-sig"))
    require(info["gpu"] == main["gpu"], "Studio used a different GPU")
    signatures = info["signatures"]
    sources = {"placement.txt"} | {f"{kind}{i}.bin" for kind in ("pose", "ombre") for i in range(4)}
    for path in sources:
        require(signatures[path] == main["signatures"][path], f"Studio scene differs for {path}")
    shaders = {"Cinema", "DetailDirect", "DetailFilm", "DetailOmbre", "Mask", "Project",
               "Direct", "Ombre", "FastAfficher", "FastRendre", "Integrer", "Porcelaine", "Silhouette"}
    require("ChampStudio.exe" in signatures and all(f"shaders/{s}.cso" in signatures for s in shaders)
            and all(re.fullmatch("[a-f0-9]{64}", s) for s in signatures.values()),
            "Incomplete Studio build identity")
    forward = []
    for i, lights in enumerate((4096, 128, 2048, 256, 512, 1, 1024)):
        modes = [("standard", 4), ("detail", 20)]
        for mode, mask in (reversed(modes) if i % 2 else modes):
            forward.append((mode, lights, mask))
    forward.append(("cinema", 4096, 52))
    runs = {}
    previous = None
    require(len(info["runs"]) == 2 * len(forward), "Wrong Studio run count")
    for i, record in enumerate(info["runs"]):
        trial, offset = divmod(i, len(forward))
        mode, lights, mask = forward[-1-offset if trial else offset]
        start = 0 if mode == "cinema" else 24
        step = 60 / 140 if mode == "cinema" else 0
        case = dict(stage="studio", trial=trial+1, mode=mode, mask=mask, lights=lights, width=3840,
                    height=2160, depth=3, time=start, step=step, warmup=64, frames=140, flags=[], image=False)
        key = f"studio-{mode}-m{mask}-3840-{lights}-q3-r{trial+1}-s{start}"
        require(record["case"] == case, "Wrong Studio schedule or parameters for " + key)
        time = datetime.fromisoformat(record["utc"])
        require(time.tzinfo and (previous is None or previous < time), "Studio run order differs")
        previous = time
        for point in ("before", "after"):
            require(record[point]["name"] == info["gpu"] and record[point]["driver_version"] == main["driver"],
                    "Studio GPU or driver changed for " + key)
        runs[key] = (("studio", trial+1, mode, 3840, 2160, lights, 3, mask), record["csv"])
    verify_timings(runs)

    def still(mask, count, t):
        return f"still-studio-m{mask}-3840-{count}-q1-r1-s{t}.png"

    expected = {still(4, 512, 10), still(20, 512, 10), still(36, 4096, 0), still(20, 4096, 24)}
    expected.update(still(52, 4096, t) for t in (0, 16, 30, 46, 60))
    shots = info["captures"]
    require(set(shots) == expected and all(re.fullmatch("[a-f0-9]{64}", s) for s in shots.values()),
            "Incomplete Studio still inventory")
    require(shots[still(52, 4096, 0)] == shots[still(52, 4096, 60)], "Cinema endpoint hashes differ")
    art = {f"{subject}-{state}.png" for subject in ("floor", "body") for state in ("before", "after")}
    art.update(f"cinema-{t}.jpg" for t in (0, 16, 30, 46))
    require(set(info["art"]) == art, "Unexpected Studio illustration inventory")
    for name in art:
        data = (DOCS / "studio" / name).read_bytes()
        require(hashlib.sha256(data).hexdigest() == info["art"][name], "Studio image differs for " + name)
        if name.endswith(".png"):
            verify_png(data, name, (1560, 558) if name.startswith("floor") else (940, 728))
        else:
            require(data.startswith(b"\xff\xd8") and data.endswith(b"\xff\xd9") and
                    b"\xff\xc0\x00\x11\x08" + struct.pack(">HH", 720, 1280) in data,
                    "Expected a 1280 x 720 JPEG in " + name)
    print("Verified 30 Studio CSV hashes, 8 illustrations and matching cinema endpoint records.")


def verify_context(main):
    """Keep the one-run follow-ups and the independently indexed Unreal scopes separate."""
    notes = (DOCS / "data/context-evidence.txt").read_text(encoding="utf-8-sig").splitlines()
    gpu, driver = main["gpu"], main["driver"]
    require(f"{gpu}  /  driver {driver}" in notes and f'gpu="{gpu}"' in notes and
            f'gpudriver="{driver}"' in notes, "Different follow-up GPU or driver")
    methods = ("pt", "quality", "ue")
    digests = {}
    for line in notes:
        match = re.fullmatch(r"([0-9a-f]{64})  (\S+)", line)
        if match:
            require(match[2] not in digests, "Duplicate evidence digest")
            digests[match[2]] = match[1]
    original = {"DX12Study4096_gpu.csv", "DX12Study4096.csv", "DX12Study4096.log", "DX12Study4096.png"}
    original.update(f"{m}-4096.{ext}" for m in methods[:2] for ext in ("csv", "json", "log", "png"))
    require(set(digests) == original, "Missing source hashes in context evidence")
    for marker in ("NGX module=nvngx_dlssd.dll version=310.9.16.0", "NGX successful_evaluations=204",
                   "Engine Version: 5.8.2-56702186", 'shaderplatform="PCD3D_SM6"',
                   "Begin profile viewport=3840x2160 rayTracing=1 warmup=64 frames=140",
                   "CullLights 60x34x32 NumLights 4096 NumCaptures 0",
                   "GenerateSamples DownsampleFactor:2x2 SamplesPerPixel:2x2",
                   "HardwareRayTraceLightSamples Inline FarField:0 HairVoxel:0",
                   "Finished DX12Study4096 GPU stream samples=140 disjoint=0",
                   "r.MegaLights.DownsampleMode=2", "r.MegaLights.NumSamplesPerPixel=4",
                   "r.MegaLights.HardwareRayTracing.Inline=1", "r.MegaLights.HardwareRayTracing=1",
                   "r.ScreenPercentage=100", "r.SecondaryScreenPercentage.GameViewport=100",
                   "r.DynamicRes.OperationMode=0", "r.DynamicGlobalIlluminationMethod=0",
                   "r.ReflectionMethod=0", "r.AntiAliasingMethod=2"):
        require(marker in notes, f"Missing follow-up evidence for {marker}")
    require(notes.count(f"GPU {gpu} D3D12 DXR 1.1") == 2 and
            notes.count("vertices=248222 triangles=496392 lights=4096") == 2,
            "Missing DXR scene or adapter evidence")

    def equal(value, expected, what):
        require(abs(float(value) - expected) <= 5.01e-10, f"Context mismatch in {what}")

    ticks = "t0_ticks t1_ticks t2_ticks t3_ticks"
    passes = "trace_ms rr_ms film_ms"
    scopes = dict(csv_gpu_ms="GPUTime", csv_megalights_ms="GPU/MegaLights",
                  csv_light_grid_ms="GPU/LightGrid", csv_frame_ms="FrameTime")
    columns = f"method frame frequency_hz {ticks} cycles64 gpu_ms {passes} " + " ".join(scopes)
    samples = {m: defaultdict(list) for m in methods}
    clocks = {}
    raw_header = "frame,trace_ms,rr_ms,film_ms,total_ms,frequency_hz," + ticks.replace(" ", ",")
    raw = {"pt": [raw_header], "quality": [raw_header], "ue": ["sample,cycles64,gpu_ms"]}
    for r in rows("context-frames", columns):
        m, index, hz = r["method"], int(r["frame"]), int(r["frequency_hz"])
        require(m in samples and index == len(samples[m]["gpu_ms"]) < 140 and hz > 0 and
                clocks.setdefault(m, hz) == hz, f"Invalid context frame or frequency in {m} {index}")
        values = samples[m]
        if m == "ue":
            require(all(not r[k] for k in (ticks + " " + passes).split()), "DXR fields on Unreal frame")
            cycles = int(r["cycles64"])
            require(cycles > 0 and hz == 10_000_000, "Invalid Unreal RHI counter")
            elapsed = cycles * 1000 / hz
            raw[m].append(f"{index},{cycles},{elapsed:.8f}")
            for key in scopes:
                scope = float(r[key])
                require(math.isfinite(scope) and scope >= 0, f"Invalid profiler reading in {key}")
                values[key].append(scope)
        else:
            require(not r["cycles64"] and all(not r[k] for k in scopes), "Unreal fields on DXR frame")
            t = [int(r[k]) for k in ticks.split()]
            require(0 < t[0] < t[1] <= t[2] < t[3] and (t[1] < t[2]) == (m == "quality"),
                    f"Wrong DXR or reconstruction interval in {m} {index}")
            elapsed = (t[3] - t[0]) * 1000 / hz
            for key, a, b in zip(passes.split(), t, t[1:]):
                delta = (b-a) * 1000 / hz
                equal(r[key], delta, f"{m} {index} {key}")
                values[key].append(delta)
            raw[m].append(",".join([str(index), *(r[k] for k in passes.split()), r["gpu_ms"], str(hz), *map(str,t)]))
        equal(r["gpu_ms"], elapsed, f"{m} {index} GPU duration")
        values["gpu_ms"].append(elapsed)

    for m in methods:
        require(len(samples[m]["gpu_ms"]) == 140, f"Missing context frames for {m}")
        if m != "ue":
            size = "2560x1440" if m == "quality" else "3840x2160"
            require(f"input={size} output=3840x2160 bounces=1 warmup=64 frames=140 rr={int(m=='quality')} "
                    f"accumulate=0 seed=1729 frequency_hz={clocks[m]}" in notes, f"Wrong {m} settings")
            starts = [line.split("  /  ")[1] for line in notes if line.startswith(m + "  /  ")]
            require(len(starts) == 1 and datetime.fromisoformat(starts[0]) > datetime.fromisoformat(main["last_run_utc"]),
                    f"Wrong follow-up time for {m}")
        filename = "DX12Study4096_gpu.csv" if m == "ue" else m + "-4096.csv"
        newline = "\n" if m == "ue" else "\r\n"
        data = (newline.join(raw[m]) + newline).encode("ascii")
        require(hashlib.sha256(data).hexdigest() == digests[filename], f"Source counters differ for {filename}")

    median = statistics.median
    expected_notes = []
    for key, scope in scopes.items():
        series = samples["ue"][key]
        require(median(series) > 0, "Empty profiler series " + scope)
        zeros = [i for i, v in enumerate(series) if v == 0]
        if zeros:
            require(zeros == [139] and key in ("csv_megalights_ms", "csv_light_grid_ms"),
                    "Unexpected zero in profiler series " + scope)
            expected_notes.append(f"{scope} retained zero readings at zero-based indices {zeros}.")
    require([s for s in notes if "retained zero readings" in s] == expected_notes,
            "Profiler zero disclosures disagree with the samples")
    summary = ("method n median_ms p95_ms fps_at_median_ms lights width height warmup mean_ms "
               "fps_at_p95_ms trace_ms rr_ms film_ms megalights_ms light_grid_ms")
    for r in rows("context", summary):
        m = r["method"]
        require(m in samples and tuple(int(r[k]) for k in ("n", "lights", "width", "height", "warmup"))
                == (140, 4096, 3840, 2160, 64), f"Invalid context summary for {m}")
        values = samples.pop(m)
        times = sorted(values["gpu_ms"])
        p95 = times[(95*len(times)+99)//100 - 1]
        metrics = dict(median_ms=median(times), p95_ms=p95, mean_ms=statistics.mean(times),
                       fps_at_median_ms=1000/median(times), fps_at_p95_ms=1000/p95)
        for field in (passes + " megalights_ms light_grid_ms").split():
            source = "csv_" + field if m == "ue" else field
            if source in values:
                metrics[field] = median(values[source])
            else:
                require(r[field] == "", f"Unexpected {field} in {m}")
        for field, measured in metrics.items():
            equal(r[field], measured, m + " " + field)
    require(not samples, "Missing follow-up summary")
    print("Verified 420 separate context frames, three source timing hashes and all follow-up summaries.")
    for disclosure in expected_notes:
        print(disclosure)


def main():
    metadata = json.loads((DOCS / "data" / "run.json").read_text(encoding="utf-8-sig"))
    verify_session(metadata)
    verify_timings()
    verify_images()
    if supplied("studio.json", "studio.csv", "studio-runs.csv", "studio-samples.csv"):
        verify_studio(metadata)
    if supplied("context.csv", "context-frames.csv", "context-evidence.txt"):
        verify_context(metadata)
    from prism_audit import main as prism_audit
    prism_audit()
    from pair_windows import check as verify_windows
    verify_windows()
    from desktop_audit import audit
    audit()


if __name__ == "__main__":
    try:
        main()
    except (OSError, KeyError, TypeError, ValueError, csv.Error) as error:
        raise SystemExit(f"Verification failed. {error}")
