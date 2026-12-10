# SVGF Stable Radiance

Fixed-camera smoke fixture for the built-in SVGF denoiser, mirroring
13-nrd-stable-radiance with the same panels:

- Left: lit dielectric with emission (0.8, 0.3, 0.1).
- Center: KHR_materials_unlit with base color (0.2, 0.4, 0.6).
- Right: ordinary lit dielectric.
- Gaps: primary misses with nonzero background radiance.

Load scene.json in Scene Editor. The preset selects the SVGF reconstruction
backend (`"reconstructionBackend": "svgf"`), one sample per frame, and
pixel-center primary rays. Unlike NRD, SVGF is always built in; no SDK or
diagnostics build flag is required.

Expected behavior:

- The first frame may show the Native PT image; denoised output appears
  from the second frame once SVGF output is valid.
- The right panel and background gaps denoise over a few frames while the
  emissive and unlit colors stay put and panel edges stay sharp.
- Switching Reconstruction to Native PT in the GUI shows the raw noisy
  1 spp accumulation for comparison; switching back resumes SVGF.
- Moving the camera should not smear panel colors across edges
  (disocclusion rejection), though some temporal lag is expected.

This fixture does not qualify animation, temporal stability metrics,
general denoising quality, or final ToneMap appearance. Quantitative
checks (still convergence against a high-spp reference, disocclusion,
glossy stress, Bistro Night row) follow the validation plan in
doc/branch/feature/builtin-svgf-denoiser.md.
