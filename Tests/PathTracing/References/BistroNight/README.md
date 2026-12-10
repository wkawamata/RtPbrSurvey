# Bistro Night path-tracing references

The two reference captures use the Bistro Night startup view at 1920 x 1080.
Both use the captured `scene_config.json`, Native PT, seed 1, one sample per
frame, no denoiser, emissive MIS, and a zero throughput threshold. The
global emissive multiplier is 10.4 and the Procedural Studio fill is zero.
The calibrated globe uses emissive scale 0.29, and the inner bulb emits
zero. The references were generated on December 8, 2026 from main at
`53c98c3` with the viewer fix that preserves glTF material names.

| File | Samples per pixel |
|------|-------------------|
| `bistro-night-4096.exr` | 4096 |
| `bistro-night-8192.exr` | 8192 |

The OpenEXR files store 32-bit floating-point RGB before tone mapping. Git LFS
stores their binary data. Fetch them with
`git lfs pull --include="Tests/PathTracing/References/BistroNight/*.exr"`.

To regenerate, use a build that supports `lighting.emissiveOverrides`.
The included `scene_config.json` is a GT-generation snapshot. It records the camera, lighting, and path-tracing settings used for these references. Put it under `RtPbrSurvey` in a dedicated
`APPDATA` directory, then run the command for each sample count.

```powershell
RtPbrSurvey.exe -AutoSelectGltfAsset "Bistro Night" -WindowSize 1920 1080 -PathTracingReconstruction native -PathTracingSeed 1 -PathTracingSamples 4096 -PathTracingThroughputThreshold 0 -CapturePath bistro-night-4096.exr -ExitAfterCapture
```
