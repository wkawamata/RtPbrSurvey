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

- `LMBR_0000189_glass` (the globe) gains emission, borrowing the
  bulb's emissive texture and its factor of 100 at scale 1.0, so the
  existing 10.4 multiplier drives it exactly as it drove the
  calibrated bulb: expected luminance near 420 nits, now over the
  globe's full area, i.e. roughly 370 lm per lamp.
- `LMBR_000018b_bulb` has its emission set to zero, so the lamp is
  not counted twice.

The globe has no emissive texture of its own, and in this renderer a
material without one emits nothing (the fallback emissive texture is
black, and the path tracing emissive triangle table also requires a
texture), so borrowing is the only way to light the globe. The
globe's UVs differ from the bulb's, so the borrowed texture is
sampled at different coordinates: the drive (texture x factor x
scale x multiplier) is identical, but the globe's mean luminance can
drift from the bulb's if the texture's bright texels land
differently. Verify with an HDR probe of the globe pixels (expect
about 420 nits area-weighted, with the bulb pixels dark) and trim
the override factor if needed.

Daytime Bistro and every other scene declare no overrides and are
unchanged; the shared glTF asset is not modified. Note that the PT
reference renders under `Tests/PathTracing/References/BistroNight/`
(and the `scene_config.json` snapshot beside them) predate this
change - they were rendered with bulb-only emission - and must be
re-rendered before DeltaE/SSIM numbers are compared again.

## Windows viewer smoke test

The Windows CLI smoke test passed on December 6, 2026 against checkout
`6fe5067`, which included main through `a432ce9` and the local scene-config
compatibility change `c444cc5`. The Release run used an NVIDIA GeForce
RTX 3090, the bundled Bistro Night viewer defaults, and a 1920 × 1080
capture after 60 warm-up frames.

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

## Not yet verified

- The scene loads on Windows and resolves the relative Bistro glTF
  path (`../../Models/Bistro/glTF/Bistro.gltf`).
- The render preset's partial overrides apply as intended.
- `iblIntensity` 1.0 / `skyboxEnabled` true (daytime values kept) do
  not affect the PT capture.
- `groundColor` is a guess (set equal to `skyColor`, following the
  daytime pattern); ThreeRT has no equivalent value.
