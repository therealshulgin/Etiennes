# Check the benchmarks

[Moving gallery · Study 04](../MOTION.md) · [Fixed gallery · Study 03](../REPORT.md) · [Recorded data](../docs/data/)

From the repository root, run the [full verifier](../verify.py) with Python 3.11 or later. It works offline with the standard library and needs no GPU.

```sh
python -B verify.py
```

For just the latest RTX 4090 results, run `python -B benchmarks/motion_audit.py`. It checks 60,480 GPU intervals across 84 trials. The 6.11% spread at 256 lights in RR Quality is a recorded finding. All three trials remain in the calculation. A failed check exits with a nonzero status.

## Find a measurement

| Study | Script | Evidence |
| --- | --- | --- |
| 04 · Moving figures | [motion_audit.py](motion_audit.py) | [Frame times](../docs/data/motion4090/frames.csv), [trial clocks](../docs/data/motion4090/trials.csv) and [28 summary rows](../docs/data/motion4090/summary.csv). Recomputes medians, P95, offscreen rates, frame budgets and comparisons at matching poses. |
| 03 · Prism and Studio | [prism_audit.py](prism_audit.py) | [RTX 4090](../docs/data/prism4090/) and [RTX 3080 Laptop](../docs/data/prism/). Checks the timing sweeps, replay counters, paired runs and recorded RGB comparisons on each GPU. |
| 03 · Paired RTX 4090 runs | [pair_windows.py](pair_windows.py) | Rebuilds the [GPU and host comparisons](../docs/data/pairs4090.csv) from [per-frame counters](../docs/data/prism4090/cross-frames.csv) and checks [camera setup](../docs/data/setup4090.csv). |
| 02 · Desktop Studio | [desktop_audit.py](desktop_audit.py) | Recalculates the [desktop tables](../docs/data/desktop/) and checks the [22-file inventory](../docs/data/desktop/sha256.txt). |

The full verifier also checks earlier [Direct3D results](../docs/data/summary.csv), [Studio measurements](../docs/data/studio.csv), [renderer comparisons](../docs/data/context.csv) and [image records](../docs/data/images.csv).

## Repeat a render

The scripts above check recorded measurements. They cannot establish hardware identity, assess flicker or certify visual parity across renderers.

To collect fresh measurements, follow the [Windows build and test guide](../src/README.md#build-the-gallery-and-repeat-the-controls) for the fixed gallery. The moving study includes numerical evidence for independent analysis. Repeating that render requires the experimental build and engine integrations described in [Study 04](../MOTION.md).
