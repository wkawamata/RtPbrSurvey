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

## Not yet verified

- The scene loads on Windows and resolves the relative Bistro glTF
  path (`../../Models/Bistro/glTF/Bistro.gltf`).
- The render preset's partial overrides apply as intended.
- `iblIntensity` 1.0 / `skyboxEnabled` true (daytime values kept) do
  not affect the PT capture.
- `groundColor` is a guess (set equal to `skyColor`, following the
  daytime pattern); ThreeRT has no equivalent value.
