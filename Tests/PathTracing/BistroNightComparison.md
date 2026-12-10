# Bistro Night Comparison Harness

The Windows harness captures 1920 Ã— 1080 linear HDR OpenEXR images and
reports DeltaE76 and SSIM for the Bistro Night startup view.

## Run

```powershell
powershell -File Tests/PathTracing/Invoke-BistroNightComparison.ps1
```

The default executable is `bin\x64\Debug\RtPbrSurvey.exe` and the default
output directory is `bin\BistroNight`. Use `-ExecutablePath` and
`-OutputDirectory` to override them. The Python checks require NumPy.

The harness copies the [GT configuration snapshot](References/BistroNight/README.md)
into an isolated APPDATA directory. Every capture uses **emissive sampling
mode 2 (MIS)**, seed 1, and zero throughput threshold. Bistro Night's
interactive Viewer default remains **mode 0 (BSDF-only)**.

## Captures and checks

1. Capture a 64 spp Native PT smoke EXR. Check the capture log and run a
   broad brightness check on the 99.95th percentile of linear luminance. The calibrated 4096 and
   8192 spp references both measure about 408 at this percentile.
   Use `-Force` to continue past a brightness warning.
2. Capture a 4096 spp Native PT reference and a 1024 spp noise-floor
   image. With `-SkipReference`, supply matching `reference.exr` and
   `noise1024.exr` in the output directory.
3. Capture the Native PT, NRD, and SVGF candidates at 64 PT samples.
   DLSS RR uses 128 warm-up frames and reports its actual completed
   evaluations. The log gate checks the presented backend so a Native
   fallback cannot enter the table as a denoised result. NRD is skipped
   when the build lacks support or the scene inputs are incompatible.
4. Compare the EXRs with `measure_deltae_ssim.py` and write
   `comparison-table.md`. An optional `regions.json` in the output
   directory supplies named rectangles in `[x, y, w, h]` form with a
   top-left origin.

Native PT EXR stores normalized accumulation. A denoiser EXR stores
the presented linear HDR result before display exposure and tone mapping.
