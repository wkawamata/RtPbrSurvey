"""Checks for the Bistro night comparison harness.

Companion to Tests/PathTracing/measure_deltae_ssim.py and driven by
Tests/PathTracing/Invoke-BistroNightComparison.ps1. Each subcommand
prints a one-line JSON verdict to stdout and uses its exit code as
the gate: 0 = pass, 1 = hard failure, 2 = brightness warning, 3 = unavailable NRD.
The harness requires -Force to continue past a brightness warning.

Subcommands:
  checklog <log> --seed S --backend NAME --emissive-mode N
      Validate capture completion, actual reconstruction output, and sample settings.
  probe <image.exr> [--target 420]
      Check the 99.95th-percentile luminance against a broad emissive sanity range.
  report --metrics <name=path.json>... --output <table.md>
      Assemble the comparison table (Markdown) from the JSON files
      written by measure_deltae_ssim.py --output.

Only numpy + stdlib, matching the existing test scripts.
"""

import argparse
import json
import math
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from measure_deltae_ssim import luminance, read_exr  # noqa: E402


def emit(verdict, **fields):
    print(json.dumps({"verdict": verdict, **fields}))


def cmd_checklog(args):
    text = Path(args.log).read_text(encoding="utf-8", errors="replace")
    problems = []
    if "[ERROR]" in text or "[CORRUPTION]" in text:
        problems.append("log contains [ERROR] or [CORRUPTION]")
    summaries = [line.split(" ", 1)[1] for line in text.splitlines() if line.startswith("[PathTracing] ")]
    summary = json.loads(summaries[-1]) if summaries else {}
    if "[Capture] complete=true" not in text:
        problems.append("capture did not complete")
    if summary.get("scene") != "Bistro Night":
        problems.append("unexpected scene")
    if args.samples is not None and summary.get("accumulatedSamples") != args.samples:
        problems.append(f"accumulatedSamples != {args.samples}")
    if summary.get("randomSeed") != args.seed:
        problems.append(f"randomSeed != {args.seed}")
    if summary.get("emissiveSamplingMode") != args.emissive_mode:
        problems.append(f"emissiveSamplingMode != {args.emissive_mode}")
    if args.throughput_threshold is not None and not math.isclose(
        summary.get("throughputThreshold", math.nan), args.throughput_threshold, abs_tol=1e-7
    ):
        problems.append(f"throughputThreshold != {args.throughput_threshold}")
    output = summary.get("reconstructionOutput")
    status = summary.get("reconstructionStatus")
    if not problems and args.backend == "nrd" and output == "native" and status in {
        "not-built", "incompatible-inputs"
    }:
        emit("unavailable", backend="nrd", status=status, detail=summary.get("nrdPresentation"))
        return 3
    if output != args.backend:
        problems.append(f"expected {args.backend} output, found {output} ({status})")
    rr = summary.get("ptRr", {})
    if args.backend == "rr" and (
        not rr.get("outputVerified") or rr.get("sdkFailures") != 0 or rr.get("completedCount", 0) < 1
    ):
        problems.append("RR output or SDK status failed verification")
    if problems:
        emit("fail", problems=problems)
        return 1
    emit("pass", backend=output, accumulatedSamples=summary.get("accumulatedSamples"),
         emissiveSamplingMode=args.emissive_mode, rrCompleted=rr.get("completedCount", 0))
    return 0


def cmd_probe(args):
    image = read_exr(args.image)
    y = luminance(image)
    bright = float(np.percentile(y, 99.95))
    fields = {
        "mean": float(y.mean()),
        "p99": float(np.percentile(y, 99)),
        "p9995": bright,
        "max": float(y.max()),
        "target": args.target,
    }
    if bright < args.target / 4.0:
        emit("dim", **fields)
        return 2
    if bright > args.target * 4.0:
        emit("bright", **fields)
        return 2
    emit("ok", **fields)
    return 0


def cmd_report(args):
    rows = []
    for item in args.metrics:
        name, _, path = item.partition("=")
        data = json.loads(Path(path).read_text(encoding="utf-8"))
        rows.append((name, data["rows"]["whole"]))
    lines = [
        "| renderer | dE76 mean | dE76 median | dE76 p95 | SSIM | luminance vs reference |",
        "|---|---:|---:|---:|---:|---:|",
    ]
    for name, data in rows:
        lines.append(
            "| {name} | {de:.2f} | {med:.2f} | {p95:.2f} | {ssim:.3f} | {lum:.3f} |".format(
                name=name,
                de=data["deltaE76_mean"],
                med=data["deltaE76_median"],
                p95=data["deltaE76_p95"],
                ssim=data["ssim_mean"],
                lum=data["luminance_vs_reference"],
            )
        )
    lines += [
        "",
        "Reference: Native PT 4096 spp, no denoiser. dE76 is computed in",
        "CIELAB from linear sRGB radiance (see measure_deltae_ssim.py);",
        "ThreeRT's exact colour pipeline is not documented in COMPARE.md,",
        "so parity with their published dE 3.4 is not assumed.",
    ]
    Path(args.output).write_text("\n".join(lines) + "\n", encoding="utf-8")
    emit("written", output=args.output, rows=len(rows))
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)

    p = sub.add_parser("checklog")
    p.add_argument("log")
    p.add_argument("--samples", type=int)
    p.add_argument("--backend", choices=("native", "nrd", "rr", "svgf"), required=True)
    p.add_argument("--emissive-mode", type=int, required=True)
    p.add_argument("--seed", type=int, required=True)
    p.add_argument("--throughput-threshold", type=float)
    p.set_defaults(func=cmd_checklog)

    p = sub.add_parser("probe")
    p.add_argument("image")
    p.add_argument("--target", type=float, default=420.0)
    p.set_defaults(func=cmd_probe)

    p = sub.add_parser("report")
    p.add_argument("--metrics", nargs="+", required=True)
    p.add_argument("--output", required=True)
    p.set_defaults(func=cmd_report)

    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
