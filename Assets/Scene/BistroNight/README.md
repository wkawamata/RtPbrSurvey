# Bistro Night (ThreeRT-aligned)

Evaluation scene for the Bistro night comparison in
`doc/branch/feature/bistro-night-comparison.md`: measure Native PT,
+NRD, and +DLSS RR with DeltaE76 / SSIM under the same conditions as
ThreeRT's `docs/COMPARE.md` milestone 1. Status: DRAFT, not yet run
on Windows.

## Conditions (transcribed from ThreeRT `scenes/bistro.ts`)

- Night comes from ORCA Bistro itself: no sun, no analytical lights;
  the only light sources are the scene's emitters.
- Environment: SkyColor (0.35, 0.45, 0.8) at intensity 0.04
  (urban night sky glow, ~0.02 nits).
- Camera (FBX first pose, glTF Y-up, metres): position
  [24.823, 3.161, -61.648], target [21.639, 2.578, -52.187],
  vertical FOV 33.97 degrees, near 0.05 / far 1000.
- Exposure: EV100 2, i.e. `toneMap.exposure` 0.25, auto exposure off.
- Resolution 1280 x 720 is a command line flag, not a JSON field:
  `-WindowSize 1280 720`.

## Two traps found while drafting

1. A scene document forces the ProceduralStudio environment branch
   (not ProceduralSun), where `fillIntensity` contributes
   `skyColor * fillIntensity`. The daytime 0.12 would roughly triple
   the night zenith, so `fillIntensity` is 0 here (validation scene
   13 does the same).
2. PFM capture writes the pre-tonemap accumulation buffer, so
   `toneMap.exposure` and auto exposure do not affect DeltaE/SSIM
   values. EV100 2 matters for PNG stills, the live view, and the
   DLSS RR row's appearance. As long as the reference and candidates
   are captured through the same PFM path, exposure cannot skew the
   metrics.

## Capture (Windows, not yet run)

```powershell
RtPbrSurvey.exe -SceneFile Assets/Scene/BistroNight/scene.json -RenderPreset Assets/Scene/BistroNight/render-preset.json -WindowSize 1280 720 -EnablePathTracing -PathTracingSamples 4096 -PathTracingSeed 1 -CapturePath reference.pfm -LogToFile reference.log -ExitAfterCapture
python Tests/PathTracing/measure_deltae_ssim.py candidate.pfm reference.pfm
```

- Reference: `-PathTracingSamples 4096`; noise-floor row: 1024.
- Candidate rows use the same scene and preset, changing only the
  reconstruction settings, stills after 64 accumulated frames.
- Per-region DeltaE rectangles are decided from the reference framing
  once it exists; ThreeRT names five regions but publishes no
  rectangle coordinates.

## Emissive calibration

ThreeRT applies `EMISSIVE_POWER = 1000` and reports roughly 420 nits
and 370 lm per streetlamp globe. This preset uses
`lighting.emissiveMultiplier = 10.4`, also the Bistro Night viewer
default. The multiplier is applied to the material emission before
lighting and tone mapping.

A Native PT probe at 640 x 360 and 256 spp sampled the projected bulb
of `paris_streetlight_01d` through its glass. The mean linear
luminance in the silhouette, inset by two pixels, was 40.2 at the
original scale and 418.2 after calibration. This matches the
reference luminance when interpreting linear luminance in nits. Total
luminous flux has not been calibrated.

## Lighting: which surfaces emit

The calibration above matched luminance, but luminance is only half of
what a lamp contributes; the scene is lit by flux. The two Bistro
conversions assign emission to different surfaces:

- ThreeRT converts the original ORCA FBX with Blender, preserving the
  FBX material assignment, in which the streetlamp globe itself is the
  emitter.
- The glTF used here comes from a different conversion, which splits
  the lamp into a non-emissive transmission glass globe
  (`LMBR_0000189_glass`) around small inner bulb meshes
  (`LMBR_000018b_bulb`, emissive factor 100 with an emissive texture).

Neither decomposition is a bug; they are different conversion styles
for the same lamp. But they emit from very different areas. Measured
on this asset, the bulb's area-weighted mean linear luminance is
about 60.7 at the original scale over about 0.0212 m2 of emissive
area per lamp, roughly 4 lm per lamp as a Lambert emitter. Raising
the bulb to the reference 420 nits lifts its flux only to about
28 lm, because the area stays small. ThreeRT's roughly 370 lm at
420 nits implies about 0.280 m2 of emissive area per lamp
(420 x 0.280 x pi is about 370), i.e. the whole globe. Matching the
reference therefore requires matching which surfaces emit, not just
the intensity scale.

This scene now does that with `lighting.emissiveOverrides`, declared
in this preset and in the Bistro Night viewer defaults:

- `LMBR_0000189_glass` (the globe) uses the bulb's emissive texture
  and factor of 100, with a material emissive scale of **0.29** and the
  scene emissive multiplier of **10.4**.
- `LMBR_000018b_bulb` has zero emission.

The globe's UVs sample the borrowed texture differently from the bulb.
A 256 spp HDR probe of one globe measured an average linear luminance
of 1,451.91 at scale 1.0 and **421.06** at scale 0.29 in the same
projected region, inset two pixels from the edge. The 370 lm target
still needs flux validation. See the [lighting calibration report](../../../doc/bistro-night-lighting-calibration.md).

Daytime Bistro and every other scene declare no overrides and are
unchanged; the shared glTF asset is not modified. Note that the PT
reference renders under `Tests/PathTracing/References/BistroNight/`
(and the `scene_config.json` snapshot beside them) predate this
change - they were rendered with bulb-only emission - and must be
re-rendered before DeltaE/SSIM numbers are compared again.

## Windows viewer smoke test

The Windows Release CLI smoke test passed on December 7, 2026 using main
through `e4f1c6c` and the calibrated viewer settings in this change.
On an NVIDIA GeForce RTX 3090, both backends captured 1920 × 1080 after
60 warm-up frames with Reinhard tone mapping and exposure 1.0 (EV +0).

| Mode | Result |
| --- | --- |
| Native PT | Capture completed with 60 accumulated samples. |
| DLSS RR | Capture completed after 30 RR evaluations, with verified RR output and zero SDK failures. |

For CMake builds, point `RTPBRSURVEY_STREAMLINE_SDK_DIR` at the local
Streamline SDK and set `RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS=ON`.
A successful screenshot alone is insufficient to verify RR. Check that
the capture log reports `reconstructionOutput: rr` and
`ptRr.outputVerified: true`.

From the directory containing the built executable and its assets:

```powershell
.\RtPbrSurvey.exe -AutoSelectGltfAsset "Bistro Night" -UseSceneDefaults -WindowSize 1920 1080 -PathTracingReconstruction native -CaptureAfterFrames 60 -CapturePath bistro-night-native.png -LogToFile bistro-night-native.log -ExitAfterCapture
.\RtPbrSurvey.exe -AutoSelectGltfAsset "Bistro Night" -UseSceneDefaults -WindowSize 1920 1080 -PathTracingReconstruction rr -EnableExperimentalNativeRayReconstruction -PathTracingRrContinuous -PathTracingRrTransmissionMotionExperiment -PathTracingRrSchedule chained -PathTracingRrSeparateCompletionFence -PathTracingRrVerifiedPresent -CaptureAfterFrames 60 -CapturePath bistro-night-rr.png -LogToFile bistro-night-rr.log -ExitAfterCapture
```

The glTF Viewer menu order and the GUI PT + RR button still require a
manual check.

## Calibrated startup captures

Both captures use the bundled startup camera at 1920 × 1080, Reinhard
tone mapping, exposure 1.0 (EV +0), and 1024 warm-up frames. Native PT
accumulated 1024 samples. DLSS RR completed 512 verified evaluations
with zero SDK failures.

![Bistro Night with Native PT](../../../doc/images/bistro-night-native-pt.png)

![Bistro Night with DLSS RR](../../../doc/images/bistro-night-pt-rr.png)

## Not yet verified

- `iblIntensity` 1.0 / `skyboxEnabled` true (daytime values kept) do
  not affect the PT capture.
- `groundColor` is a guess (set equal to `skyColor`, following the
  daytime pattern); ThreeRT has no equivalent value.
