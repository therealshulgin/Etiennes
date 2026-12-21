# Champ Studio films

These are offline 60 fps exports from the headless Direct3D 12 renderer. The movie clock, renderer throughput and encoding speed are independent. The exporter streams one tightly packed RGBA8 frame at a time to FFmpeg through a binary pipe. It never writes raw frames to disk.

## Setup

Run the examples from the **Champ12** directory. Build Studio first so that its meshes, placements and compiled shaders are present in `studio/bin/`. Build the exporter with the x64 MSVC toolchain and a Windows SDK. The script links a single translation unit containing the Studio renderer and puts `Film.exe` next to `ChampStudio.exe`. Rebuild it after changing renderer sources.

Use Python 3.11 or newer, FFmpeg and ffprobe on PATH. The FFmpeg build needs H.264 NVENC, AAC and libass. Install the original Windows Segoe UI and Consolas fonts if missing. The original film inputs are `lamps.csv`, `Champ.ass` and `Champ.wav`. Keep them together in `film/assets/`, or pass their folder with `--assets` on every command. The [reproduction guide](../../README.md) includes the command for exporting the optimized build.

```powershell
& .\film\build.ps1
python -B film/make.py check
```

The check reads all 1,800 lamp counts, checks the original subtitle text at every frame, verifies the score format, looks for codec support and checks the exporter arguments without initializing D3D12. It does not test the installed GPU driver.

## One minute at 4,096 lights

```powershell
python -B film/make.py cinematic --out Return-Cinema --decode
```

Each production run needs a fresh output directory and a single NVIDIA GeForce RTX 4090. The launcher checks the NVIDIA device name and the renderer checks its selected D3D12 adapter. Run without other rendering activity. The first pass produces `telemetry.csv` and exits before the video pass or encoder starts.

* **Rendering.** Studio mask 52 combines indexed fixture evaluation (4), detailed shadows (16) and the slow cinematic wave, colour and exposure controls (32). The scene contains 4,096 active lights throughout. Frame i uses simulation time i / 60 seconds. There are 3,600 poses from 0 to 59 + 59/60 s.
* **Timing.** After 64 warm-up frames and a queue drain, the exporter measures the same 3,600 poses with three frames in flight. It records five GPU timestamps and the queue frequency, then CPU submission, completion and batch timestamps in performance-counter ticks. Completion is observed on the CPU when it retires each GPU fence. No colour readback, file writing, caption drawing or encoding occurs inside the measured interval.
* **Counter.** For frames 0 through 59, the display uses the first 60 completed frames divided by elapsed time from the batch start. For frame i ≥ 60 the rate equals 60 × QPC frequency divided by the completion tick difference between frames i and i − 60. The window spans 60 simulated frames. Its elapsed wall time varies. The Python launcher recomputes every rate and verifies the ASS timing. Rates are rounded to one decimal only for display. The counter reports **measured offscreen throughput** for this replay. The delivered film plays at 60 fps. Display presentation and game simulation are outside the measurement.
* **Capture.** A separate process renders one frame at a time, reads it back and sends it to the encoder. The overlay labels the measured rate and the movie cadence separately. The soundtrack joins two copies of the original score with a two-second crossfade, adjusts tempo by 58/60 while preserving pitch and trims to exactly 60 seconds.

For a second, unobstructed edition with the same score, use `python -B film/make.py cinematic --clean --out Return-Cinema-Clean --decode`. It skips the separate counter measurement.

## Original 30-second ramp

Create a matching PNG at 24 seconds on the same GPU before the production retake. Use the same feature mask for both commands. Mask 20 enables detailed shadows. Mask 4 retains the earlier optimized renderer.

```powershell
& .\studio\bin\ChampStudio.exe --bench --features 20 --lights 4096 --time 24 --width 3840 --height 2160 --frames 1 --png reference-20.png
python -B film/make.py both --features 20 --reference reference-20.png --out Return-Ramp --decode
```

The `clean` cut is silent with no overlays. The `showcase` cut uses the original counter, score, lower gradient and ending fade. The `both` command produces both in sequence. Both follow the original CSV exactly. The lamp count reaches 4,096 at 20 seconds and stays there. The exporter compares the uncompressed RGBA bytes at frame 1,440 with the supplied PNG and aborts on any mismatch. The corresponding render log records the changed-pixel count and largest channel difference. Lossy H.264 output will differ from the raw pixels.

## Short local tests

```powershell
python -B film/make.py cinematic --preview --start 42 --seconds 2 --width 960 --cpu-encode --out Preview-Cinema
python -B film/make.py showcase --preview --first 1140 --frames 120 --width 960 --out Preview-Ramp
```

Only `--preview` allows another supported D3D12 adapter, a shortened interval, reduced resolution or software encoding. The defaults are 120 frames at 960 × 540. The requested source interval retains its original animation time, soundtrack position and lamp cue. Use an integer number of frames or seconds on the 60 Hz grid. For an excerpt shorter than 60 frames the counter shows its whole measured interval. Preview rates describe that resolution and interval only.

## Validation and files

The production cuts use H.264 High, NVENC p6, BT.709 limited-range 4:2:0 and MP4 fast start. The silent ramp and the minute use CQ 15 with a 105 Mb/s ceiling. The showcase uses CQ 17 with a 62 Mb/s ceiling. Soundtracks use AAC stereo at 48 kHz and 320 kb/s. The original score level adjustment is −0.75 dB.

The launcher verifies both exit codes, actual lamp records, input hashes, encoded frame and packet counts, duration, resolution, rate, colour conversion and audio format. Add `--decode` for a complete software decode check. Only validated videos lose the `.partial.mp4` suffix. The output folder also contains per-cut logs, FFmpeg progress, the recorded `lamps.csv` and a `film.json` manifest with input and output hashes. For the counter edition keep the corresponding `Counter.ass`, `telemetry.log` and `telemetry.csv` with that manifest. Use a new directory after an interruption.
