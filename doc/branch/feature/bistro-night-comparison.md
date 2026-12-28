# Bistro Night Comparison: Aligning Conditions with ThreeRT

Design memo for measuring Native PT / DLSS RR / NRD in RtPbrSurvey
under the same conditions as ThreeRT's `docs/COMPARE.md`
(Milestone 1: Bistro night), so the image-quality metrics can be
placed side by side. Sources retrieved 2026-12-03: ThreeRT
`docs/COMPARE.md` and `scenes/bistro.ts`.

A Japanese version of this note is kept in
`bistro-night-comparison_j.md`.

## 1. Conditions to align (ThreeRT's definitions)

| Item | ThreeRT | RtPbrSurvey equivalent |
|---|---|---|
| Scene | Bistro at night | A night-lighting variant of Bistro (current work is the daytime RTXGI-aligned sun/sky setup) |
| Resolution | 1280 x 720 | Fix at 1280 x 720 (separate from the 1080p README screenshot) |
| Exposure | EV100 2 | Fix exposure at EV100 2, auto exposure off |
| Camera | The FBX camera's first pose | Define the matching fixed camera (see section 2 for exact values) |
| Still capture | After 64 accumulated frames, still camera | Measure dE / SSIM on the 64-frame accumulated image |
| Reference | Own unbiased offline render, 4096 spp, 278 s/frame, no clamps, no denoiser | Native PT accumulated to high spp (4096 spp class) with no denoiser |
| Noise floor | 1024 spp row against the 4096 spp reference (dE 1.8 / SSIM 0.932) | Add the same low-spp row to mark the metric's floor |
| Frame cost | GPU time; live mode uses dynamic resolution (report the internal scale); full resolution measured separately | WorkMeter GPU time; always report the DLSS internal scale alongside |

## 2. Exact parameters from the ThreeRT repository (scenes/bistro.ts)

The night Bistro parameters are fully numeric in ThreeRT's scene
definition, so no eyeballing is needed; transcribe them:

- Why it is night: ORCA Bistro becomes a night scene when rendered
  without analytical lighting or an environment map. The FBX's sun is
  dropped in conversion; the only light sources are the emitters.
- Environment (urban night sky glow): SkyColor RGB (0.35, 0.45, 0.8),
  intensity 0.04 (about 0.02 nits, blue).
- Emissive scale: EMISSIVE_POWER = 1000 (Falcor's emissive texture
  values taken directly as nits; street lamp globes are ~420 nits,
  ~370 lm each).
- Camera (FBX first pose, glTF coordinates, Y-up, metres):
  - position [24.823, 3.161, -61.648]
  - target [21.639, 2.578, -52.187]
  - vertical FOV 33.97 degrees (note: different from the 45-degree
    RTXGI-matched camera)
  - near 0.05 / far 1000
- Exposure: manual EV100 = 2 (`camera.setManualExposure(2)`).
- Resolution: 1280 x 720.

The RtPbrSurvey work item is therefore an evaluation preset for
Bistro: no sun, the SkyColor-equivalent environment above, emissive
scale 1000, and this camera and exposure.

## 3. Comparison table template (columns identical to ThreeRT)

| renderer | frame cost | dE | SSIM | left facade | shop and lamp | street | square | right | luminance vs reference |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Native PT (live, 1 spp + accumulation) | | | | | | | | | |
| Native PT + NRD (RELAX) | | | | | | | | | |
| Native PT + DLSS RR | | | | | | | | | |
| Native PT offline 1024 spp (reference noise) | — | | | | | | | | |
| (reference) Native PT offline 4096 spp | — | 0 | 1.000 | 0 | 0 | 0 | 0 | 0 | 1.000 |

- dE is the mean dE76 against the reference (lower is closer). The
  five per-region dE columns use ThreeRT's region split (left facade /
  shop and lamp / street / square / right); if the camera pose matches,
  the regions line up directly.
- Luminance vs reference is the mean luminance ratio (1.000 = match),
  separating exposure error from lighting error.
- Camera-move p50 / p95 (ThreeRT reports 6 s, 60 poses) is an optional
  extra row, useful for judging RR temporal stability.

## 4. Reference: ThreeRT's published values (Apple M5, same night Bistro)

| renderer | frame cost | dE | SSIM |
|---|---|---:|---:|
| ThreeRT live | 15.52 ms GPU (scale 0.55) | 3.4 | 0.826 |
| ThreeRT full resolution | 40.28 ms GPU | 3.1 | 0.853 |
| three.js strongest (WebGPU + SSGI + SSR + TRAA) | 34.66 ms | 10.1 | 0.663 |
| ThreeRT offline 1024 spp (reference noise) | 71 s | 1.8 | 0.932 |

Caution: the hardware differs (Apple M5 vs RTX 3090 / 4090), so frame
costs are not directly comparable. dE / SSIM measure closeness to a
reference, so the metrics can be compared if the references are
constructed equivalently (unbiased, high spp).

## 5. What RtPbrSurvey needs before the table can be filled

1. A night-lighting Bistro variant (separate from the daytime RTXGI
   comparison setup), using the section 2 parameters.
2. Fixed EV100 2 exposure and the FBX-first-pose camera as a preset.
3. A reference render: Native PT accumulated with no denoiser to the
   4096 spp class (plus a 1024 spp version for the noise floor).
4. A dE76 / SSIM measurement script (none exists in the repository
   yet): compares two linear HDR images and reports overall dE, SSIM,
   per-region dE, and the luminance ratio. Python (numpy + image I/O)
   is sufficient.
5. Per-configuration stills (64 frames) and GPU times for Native PT,
   +NRD, and +DLSS RR.

## 6. Existing RtPbrSurvey measurements (different conditions, reference only)

- Native PT, Bistro (daytime): RTX 3090, 960 x 540, 17.46 ms average
  (19.18 ms after the specular-glossiness fix). Source:
  doc/branch/feature/bistro-rtxgi-lighting.md.
- No RTX 4090 Bistro PT + DLSS RR frame time is recorded in the docs
  yet, and dE / SSIM measurement itself is new with this work.
