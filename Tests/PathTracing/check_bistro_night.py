"""Checks for the Bistro night comparison harness.

Companion to Tests/PathTracing/measure_deltae_ssim.py and driven by
Tests/PathTracing/Invoke-BistroNightComparison.ps1. Each subcommand
prints a one-line JSON verdict to stdout and uses its exit code as
the gate: 0 = pass, 1 = hard failure, 2 = warning (the harness stops
before the expensive reference render unless -Force is given).

Subcommands:
  checklog <log> --samples N --seed S
      The capture log must contain no [ERROR] / [CORRUPTION], and its
      [PathTracing] summary must report accumulatedSamples == N and
      randomSeed == S (same confirmation style as compare_hdr.py).
  probe <pfm> [--target 420]
      Emissive sanity probe. ThreeRT's EMISSIVE_POWER 1000 puts the
      street lamp globes at ~420 nits; RtPbrSurvey has no matching
      knob, so before any 4096 spp run, check that the brightest
      pixels (99.9th percentile luminance) are in that order of
      magnitude (within a factor of 4 either way). ThreeRT's exact
      colour pipeline is undocumented, so this is an order-of-
      magnitude check, not a calibration.
  trap <candidate.pfm> <native.pfm>
      Accumulation-buffer trap. .pfm capture writes the raw
      accumulation buffer; if a denoised result is not written back,
      an NRD / RR candidate PFM is nearly identical to the Native
      one and the comparison table would silently record the same
      row three times. Flags the trap when mean dE76 < 0.05 and
      SSIM > 0.999 against the Native capture.
  report --metrics <name=path.json>... --output <table.md>
      Assemble the comparison table (Markdown) from the JSON files
      written by measure_deltae_ssim.py --output.

Only numpy + stdlib, matching the existing test scripts.
"""

import argparse
import json
import re
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from measure_deltae_ssim import luminance, measure, read_pfm  # noqa: E402


def emit(verdict, **fields):
    print(json.dumps({"verdict": verdict, **fields}))


def cmd_checklog(args):
    text = Path(args.log).read_text(encoding="utf-8", errors="replace")
    problems = []
    if "[ERROR]" in text or "[CORRUPTION]" in text:
        problems.append("log contains [ERROR] or [CORRUPTION]")
    samples = re.search(r"accumulatedSamples\D+(\d+)", text)
    seed = re.search(r"randomSeed\D+(\d+)", text)
    if samples is None or int(samples.group(1)) != args.samples:
        problems.append(
            f"accumulatedSamples != {args.samples} "
            f"(found {samples.group(1) if samples else 'none'})"
        )
    if seed is None or int(seed.group(1)) != args.seed:
        problems.append(
            f"randomSeed != {args.seed} "
            f"(found {seed.group(1) if seed else 'none'})"
        )
    if problems:
        emit("fail", problems=problems)
        return 1
    emit("pass", accumulatedSamples=args.samples, randomSeed=args.seed)
    return 0


def cmd_probe(args):
    image = read_pfm(args.pfm)
    y = luminance(image)
    bright = float(np.percentile(y, 99.9))
    fields = {
        "mean": float(y.mean()),
        "p99": float(np.percentile(y, 99)),
        "p999": bright,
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


def cmd_trap(args):
    candidate = read_pfm(args.candidate)
    native = read_pfm(args.native)
    result = measure(candidate, native)["whole"]
    fields = {
        "deltaE76_mean": result["deltaE76_mean"],
        "ssim": result["ssim_mean"],
    }
    if result["deltaE76_mean"] < 0.05 and result["ssim_mean"] > 0.999:
        emit("trap", **fields)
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
    p.add_argument("--samples", type=int, required=True)
    p.add_argument("--seed", type=int, required=True)
    p.set_defaults(func=cmd_checklog)

    p = sub.add_parser("probe")
    p.add_argument("pfm")
    p.add_argument("--target", type=float, default=420.0)
    p.set_defaults(func=cmd_probe)

    p = sub.add_parser("trap")
    p.add_argument("candidate")
    p.add_argument("native")
    p.set_defaults(func=cmd_trap)

    p = sub.add_parser("report")
    p.add_argument("--metrics", nargs="+", required=True)
    p.add_argument("--output", required=True)
    p.set_defaults(func=cmd_report)

    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
