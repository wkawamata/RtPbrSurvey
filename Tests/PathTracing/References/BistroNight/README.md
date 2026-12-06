# Bistro Night path-tracing references

The two reference captures use the Bistro Night startup view at 1920 x 1080.
Both use the captured `scene_config.json`, Native PT, seed 1, one sample per
frame, no denoiser, emissive MIS, and a zero throughput threshold. The
global emissive multiplier is 10.4 and the Procedural Studio fill is zero.

| File | Samples per pixel |
|------|-------------------|
| `bistro-night-4096.pfm` | 4096 |
| `bistro-night-8192.pfm` | 8192 |

The PFM files contain linear HDR accumulation before tone mapping. Git LFS
stores their binary data. Fetch them with
`git lfs pull --include="Tests/PathTracing/References/BistroNight/*.pfm"`.

To regenerate, use a build that supports `lighting.emissiveMultiplier`.
Put the included `scene_config.json` under `RtPbrSurvey` in a dedicated
`APPDATA` directory, then run the command for each sample count.

```powershell
RtPbrSurvey.exe -AutoSelectGltfAsset "Bistro Night" -WindowSize 1920 1080 -PathTracingReconstruction native -PathTracingSeed 1 -PathTracingSamples 4096 -PathTracingThroughputThreshold 0 -CapturePath bistro-night-4096.pfm -ExitAfterCapture
```
