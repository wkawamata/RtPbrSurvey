# Built-in SVGF Denoiser: Background and References

Companion reference note to `builtin-svgf-denoiser.md`. It records the
background that motivated the design: what the a-trous filter is, where
the technique comes from, how it sits between plain accumulation and
production denoisers, and how ThreeRT organizes its reconstruction
backends (the model the design note follows).

## What the a-trous filter is

"A trous" is French for "with holes". The a-trous wavelet transform
applies a filter kernel whose taps are spread apart by holes that grow
at each scale (step sizes 1, 2, 4, 8, 16, ...). Unlike a pyramid /
mip-based blur, the image is never downsampled: multi-scale filtering
happens at full resolution, so guide data (depth, normals) stays in
one-to-one correspondence with the color being filtered.

For denoising, each tap of a small kernel (typically 5x5 B-spline
weights 1, 4, 6, 4, 1) is weighted by edge-stopping functions:

- Depth: taps across a depth discontinuity get ~zero weight.
- Normal: taps whose normals disagree get ~zero weight.
- Luminance: taps whose brightness differs beyond the local noise
  level (variance) get reduced weight.

Early iterations (small steps) remove fine grain; later iterations
(large steps) remove large-scale blotches, while edges survive because
the stopping functions block averaging across them.

## Lineage

- 2010: Dammertz et al., "Edge-Avoiding A-Trous Wavelet Transform for
  Fast Global Illumination Filtering" (HPG 2010). Brings the a-trous
  transform to real-time GI filtering with edge preservation.
- 2017: Schied et al., "Spatiotemporal Variance-Guided Filtering"
  (SVGF, HPG 2017, NVIDIA). Combines temporal accumulation with
  luminance moments (variance), a spatial variance fallback for
  low-history pixels, and iterated variance-guided a-trous filtering.
  This became the canonical architecture for non-learned real-time
  path-tracing denoisers.
- Adoption: Quake II RTX shipped SVGF; Falcor includes an SVGF
  implementation; many open-source reimplementations exist. Production
  denoisers such as NVIDIA NRD are conceptually downstream of this
  line (demodulated lobes, edge-aware multi-scale filtering), with
  specialized kernels and heavy optimization.

## Positioning: accumulation, SVGF, NRD, DLSS RR

The useful axis is capability, not raw cost (SVGF and NRD overlap in
cost, both in the few-ms range at 720p-1080p):

- Plain accumulation: cheapest, but effectively stills-only. Moving
  the camera invalidates history and leaves noise.
- SVGF / a-trous: adds spatial filtering guided by variance, so the
  image holds up in motion. No learned prior; glossy reflections and
  fresh disocclusions are its weak points (ghosting, smearing).
- NRD: similar cost class, but production-tuned: demodulated diffuse /
  specular lobes, specialized kernels (RELAX / ReBLUR), extensive
  validation. Wins on quality per millisecond.
- DLSS Ray Reconstruction: learned reconstruction with the best
  temporal stability, at the price of a vendor lock (NVIDIA RTX +
  DLSS SDK only).

This is why the design note positions the built-in SVGF backend as the
baseline and fallback: fully owned, portable, inspectable, and good
enough to separate "path tracer quality" from "reconstruction quality"
in comparisons, while NRD and RR remain the quality leaders.

## ThreeRT's reconstruction design (the reference model)

ThreeRT (Meshy, Rust + wgpu, MIT) organizes reconstruction as a
preference-ordered switch (`--reconstruction`), which the design note
mirrors with `PathTracingReconstructionBackend`:

- `builtin`: its own reprojection + temporal accumulation +
  edge-preserving a-trous denoiser. Available everywhere; this is the
  configuration behind its published Bistro numbers.
- Upscalers: `fsr`, `metalfx`, `dlss`.
- Joint denoiser/reconstruction: `metalfx-denoised`, `dlss-rr`.
- The engine takes a preference list and uses the first backend the
  current build and hardware support.

Platform facts that bound any direct comparison:

- DLSS and DLSS RR require an opt-in NVIDIA SDK build and an NVIDIA
  RTX GPU. They cannot run on Apple Silicon; on Apple hardware the
  joint-denoiser slot is MetalFX instead. ThreeRT's published results
  (Apple M5) therefore use the `builtin` pipeline, not RR.
- ThreeRT's distributed clients are macOS / iOS; its CI covers macOS
  and Ubuntu. Windows is not a verified platform, so running ThreeRT
  with DLSS RR on an RTX 4090 under Windows would be unverified
  porting work, not a supported configuration.
- Performance is not directly comparable across the two projects:
  different GPUs (Apple M5 vs RTX 3090 / 4090) and different graphics
  stacks (Metal / wgpu vs D3D12). Image-quality metrics against an
  unbiased reference (mean dE76, SSIM) are comparable when the
  reference construction is equivalent; frame times are reference
  values only. See the Bistro night comparison design for the aligned
  conditions.

## Sources

- ThreeRT repository and docs: github.com/meshy-dev/ThreeRT
  (`README.md`, `docs/COMPARE.md`, `docs/RENDERING-METHODS.md`),
  retrieved 2026-12-03.
- Dammertz et al. 2010; Schied et al. 2017 (SVGF) - see the design
  note and NRD component references for the wider denoiser
  bibliography (`nrd-component-references.md`).
