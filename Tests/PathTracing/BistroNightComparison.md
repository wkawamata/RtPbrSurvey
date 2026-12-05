# Bistro Night Comparison Harness

Runs the whole night-Bistro comparison from
`doc/branch/feature/bistro-night-comparison.md` on Windows:
smoke test, emissive check, reference renders, the three candidate
rows, and the DeltaE76 / SSIM table. Status: the Python checks are
verified on synthetic data; the Windows run itself is unverified
until it is executed on a Windows PC with a GPU.

## Entry point

```powershell
powershell -File Tests/PathTracing/Invoke-BistroNightComparison.ps1
```

Defaults: executable `bin\x64\Debug\RtPbrSurvey.exe`, output
`bin\BistroNight\`. Useful switches: `-ExecutablePath`,
`-OutputDirectory`, `-SkipReference` (reuse an existing
`reference.pfm` / `noise1024.pfm`), `-Force` (continue past an
emissive-probe warning).

## Steps and gates

1. **Smoke (64 spp)** — captures `smoke.pfm` and gates on the log:
   no `[ERROR]` / `[CORRUPTION]`, `accumulatedSamples` 64,
   `randomSeed` 1 (`check_bistro_night.py checklog`).
2. **Emissive probe** — ThreeRT's `EMISSIVE_POWER 1000` puts the
   street lamp globes at ~420 nits. RtPbrSurvey has no matching
   knob, so the probe checks the smoke capture's 99.9th-percentile
   luminance is within a factor of 4 of 420 before any long run
   (`probe`). This is an order-of-magnitude check: ThreeRT's exact
   colour pipeline is not documented in COMPARE.md, so treat 420
   nits as a guide, not a calibration target.
3. **Reference** — 4096 spp and the 1024 spp noise floor, seed 1.
4. **Candidates (64 spp each)** — Native PT, +NRD, +DLSS RR.
   The RR row passes `-EnableExperimentalNativeRayReconstruction`,
   `-PathTracingRrThinExperiment`, and
   `-PathTracingRrTransmissionMotionExperiment`: `-PathTracingReconstruction rr`
   alone does not engage RR, and the app's Bistro-specific RR setup
   only fires for a scene named exactly `Bistro`, which the night
   scene (`Bistro Night (ThreeRT-aligned)`) is not.
5. **Trap check** — `.pfm` capture writes the raw accumulation
   buffer. If an NRD / RR capture is nearly identical to Native
   (mean dE76 < 0.05 and SSIM > 0.999), the denoised result never
   reached the capture; the harness stops instead of recording the
   same row three times (`trap`). If this fires, find the denoised
   capture path (scene-colour buffer / final output) first.
6. **Table** — every row is measured against the reference with
   `measure_deltae_ssim.py` and assembled into
   `comparison-table.md` (`report`). If `regions.json`
   (`{name: [x, y, w, h]}`, origin top-left) exists in the output
   directory it is passed through for per-region rows; the five
   ThreeRT region rectangles are decided from the reference framing,
   never guessed.

## Notes

- Exposure (EV100 2) does not affect the metrics: PFM capture is
  pre-tonemap linear radiance. It affects PNG stills and the live
  view only.
- dE76 here is a linear-light distance to the reference; parity
  with ThreeRT's published dE 3.4 is not assumed (their pipeline is
  undocumented).
- Frame times are not part of the table; hardware differs from
  ThreeRT's Apple M5, so only the quality metrics are comparable.
