# Built-in SVGF Denoiser Backend for Native PT

Status: design note (no code yet). Written in the style of the
`doc/branch/feature/` notes so it can be moved into the repository as-is.

## Scope

Add a self-owned reconstruction backend to Native PT: an edge-preserving
temporal accumulation + a-trous wavelet filter in the SVGF family
(Schied et al. 2017), registered as a new value of
`PathTracingReconstructionBackend` alongside `Legacy`, `Native`, `Nrd`,
and `Rr`.

Goals:

- A denoiser that is fully owned by this repository: no external SDK,
  no GPU-vendor restriction, usable as the fallback when DLSS RR and NRD
  are unavailable or unsuitable (the role the `builtin` reconstruction
  plays in ThreeRT).
- A controlled baseline for reconstruction comparisons. RR and NRD are
  black boxes; a built-in filter makes the Bistro comparison table able
  to separate "path tracer quality" from "reconstruction quality", and
  gives the planned Bistro night table (ThreeRT-aligned conditions) a
  `builtin` row of our own.
- Reuse, do not rebuild: the PT pass already produces the guide signals
  the filter needs, and the reconstruction policy/history machinery
  already exists.

Non-goals:

- Replacing NRD or DLSS RR. The built-in filter is expected to lose to
  both on glossy reflections and fast disocclusion; it wins on
  ownership, portability, and inspectability.
- Upscaling. Phase 1 denoises at render resolution. A dynamic-resolution
  mode (ThreeRT's live mode lowers internal scale) is a later question.
- Beating the offline accumulated reference. The accumulated Native PT
  output stays the quality reference for validation.

## Background

ThreeRT's standard reconstruction is a built-in pipeline of reprojection,
temporal accumulation, and an edge-preserving a-trous denoiser; DLSS RR
and MetalFX are optional replacements behind the same
`--reconstruction` switch. RtPbrSurvey already has the same switch shape
(`PathTracingReconstructionBackend` + `PathTracingReconstructionPlan`),
so a built-in backend is an addition to an existing design, not a new
one.

The producer side is also ready. `PathTracingInputSignal` already
includes everything SVGF consumes:

- `FrameRadiance` (and demodulated `PhysicalDiffuse` /
  `PhysicalSpecular` lobes, as NRD already uses)
- `NormalRoughness`, `ViewZ` (depth guide)
- `MotionVectors` (temporal reprojection)
- Diffuse/specular hit distances (NRD-style disocclusion and
  lobe weighting)

`PathTracingPass` already maintains an accumulation UAV for progressive
stills, and `PathTracingReconstructionHistoryState` already implements
per-backend history invalidation, reset requests, and epochs. The new
backend must plug into that state machine instead of inventing its own.

## Design

### Pass 1: Temporal accumulation

- Reproject the previous frame's accumulated radiance using
  `MotionVectors`; sample history with a 3x3 neighborhood clamp in a
  perceptual space (YCoCg or luminance-bounded RGB) to suppress
  fireflies and stale color.
- Reject history where the reprojected `ViewZ` or normal disagrees with
  the current frame (disocclusion), or where the reconstruction history
  state reports a reset for this backend (scene change, backend switch,
  camera cut, resolution change).
- Blend factor from accumulated sample count: alpha = 1 / (n + 1),
  clamped so the effective history length stays bounded (e.g. <= 32
  frames) for responsiveness in motion.
- Output, per pixel: accumulated radiance and the first two luminance
  moments (mean, mean of squares), from which Pass 2 derives variance.

### Pass 2: Variance estimation

- Variance = E[x^2] - E[x]^2 over the temporal window.
- For pixels with short history (< 4 frames), fall back to a spatial
  7x7 luminance variance so newly exposed areas are filtered as if
  noisy instead of trusted.
- Variance drives the luminance edge-stopping weight of every a-trous
  iteration (sigma_l proportional to sqrt(variance)).

### Pass 3: A-trous spatial filter (iterated)

- 5 iterations, step sizes 1, 2, 4, 8, 16; 5x5 B-spline kernel
  (1, 4, 6, 4, 1 separable weights, as in the original a-trous wavelet
  formulation), ping-ponging between two HDR buffers.
- Edge-stopping weights per tap:
  - Depth: relative `ViewZ` difference (normal-aware plane distance,
    as in SVGF, so slanted surfaces are not treated as edges).
  - Normal: dot product raised to a fixed power (e.g. 128).
  - Luminance: Gaussian on the luminance difference with the
    variance-scaled sigma from Pass 2.
- The first iteration also consumes the variance buffer; later
  iterations filter variance alongside radiance (variance is blurred
  with the same weights, excluding the luminance term).

### Demodulation (Phase 2)

Phase 1 filters combined `FrameRadiance`. Phase 2 filters the
demodulated `PhysicalDiffuse` and `PhysicalSpecular` signals separately
(the same split NRD consumes) and remodulates with albedo / BRDF terms.
This is expected to be the single largest quality step for textured and
glossy surfaces, and it reuses the existing NRD input assembly.

### Integration

- New backend value `Svgf` in `PathTracingReconstructionBackend`,
  name string "SVGF (built-in)"; `PlanPathTracingReconstruction` gains
  a `runSvgf` flag mirroring `runNrd` / `runRrConversion`.
- History lifecycle goes through
  `PathTracingReconstructionHistoryState` (Invalidate / RequestReset /
  AcknowledgeReset / Epoch) so switching between Native / NRD / RR /
  SVGF never leaks stale history across backends.
- Parameters (iteration count, history length cap, sigma scales,
  firefly clamp on/off) exposed in the existing PT reconstruction UI
  and CLI, with per-pass WorkMeter timings (temporal, variance,
  per-iteration) shown like other passes.
- Debug/inspect views: accumulated history length, variance heatmap,
  and per-iteration output, matching the diagnostics available for NRD.

## Policy

- Fallback: if the SVGF passes cannot run (missing input signals), the
  plan falls back to `Native` output, following the existing
  "fallback to the native path-traced output" behavior already
  documented for NRD.
- The backend is selectable anywhere NRD/RR are; no scene may require
  it. Validation scenes must record which backend produced an image,
  as RR/NRD scenes already do.
- Still-image validation uses the accumulated reference (no denoiser);
  the filter is judged against it, never the reverse.

## Validation and Limits

Planned validation, mirroring the existing NRD scene set
(13-nrd-stable-radiance, 14-nrd-disocclusion, 15-nrd-material-matrix,
16-nrd-glossy-reflections):

1. Still convergence: fixed camera, 64 frames, compare against the
   accumulated 4096-spp-class reference with mean dE76 and SSIM once
   the measurement script from the Bistro night comparison work exists.
2. Disocclusion: camera move revealing occluded surfaces; check for
   ghosting duration (target: no visible stale color after a few
   frames; ThreeRT reports 0.25-1 s settling for indirect light in the
   worst case, which is the honest scale to compare against).
3. Glossy stress: mirror/glossy scene equivalent to
   16-nrd-glossy-reflections. Expected result: SVGF visibly behind NRD
   and RR. Recorded, not hidden.
4. Bistro night row: under the ThreeRT-aligned conditions (night
   lighting, 1280x720, EV100 2, fixed camera), add Native PT + SVGF to
   the comparison table next to +NRD and +DLSS RR.
5. Performance: record WorkMeter GPU time per pass at 1280x720 and
   1920x1080 on RTX 4090 and RTX 3090.

Expected limits, stated up front:

- Glossy reflections will smear or sparkle more than NRD/RR; the
  variance-guided filter has no learned prior.
- Thin geometry and high-frequency normals can over-blur at large
  step sizes.
- Temporal stability in motion is bounded by the history cap;
  aggressive caps trade noise for responsiveness.

Performance budget (to verify, not a promise): the temporal and
variance passes are bandwidth-bound and cheap; the a-trous iterations
dominate. The working target is <= 3 ms total at 1280x720 on an
RTX 4090 for 5 iterations, scaling roughly linearly with pixel count
and iteration count.

## Phased Plan

- Phase 1: Temporal accumulation + variance + a-trous on combined
  radiance; stills-first validation; backend registration and UI.
- Phase 2: Demodulated diffuse/specular filtering and remodulation.
- Phase 3: Motion quality pass (camera-move p50/p95 timings, ghosting
  measurements), parameter tuning, Bistro night table row.

## Next

Decisions needed before Phase 1 code:

- Confirm the backend name and UI placement (`Svgf`).
- Confirm the history-length cap default (responsiveness vs stability).
- Decide whether Phase 1 ships behind the existing diagnostics flag
  until Phase 2 lands.
