# RtPbrSurvey

RtPbrSurvey is a real-time rendering benchmark and survey tool for studying the
transition from rasterizer-centered pipelines to path tracing-centered
pipelines.

Its goal is to compare raster, ray tracing, hybrid, and path tracing
approaches from practical viewpoints such as image quality, frame time, latency,
memory usage, scene authoring cost, debugability, and hardware requirements. It
also aims to measure how much modern AI-enhanced rendering techniques improve
quality, stability, or performance for a given rendering budget.

The current DirectX 12 implementation explores, compares, and debugs techniques
including deferred/forward PBR, DXR RayQuery shadows, hybrid ray-traced
reflections, a native path tracer, image-based lighting, and procedural
environment maps.

This repository is still an early foundation for that larger goal. The current
tool is a set of renderer experiments, debug views, scenes, and measurement
hooks that can become a benchmark suite, but the validation coverage,
repeatability, reference comparisons, and report generation are still
incomplete.

![Bistro startup view rendered with path tracing and NVIDIA DLSS Ray Reconstruction](doc/images/bistro-startup-pt-rr.png)

*Bistro from the default startup camera, captured at 1920 × 1080 with path tracing and NVIDIA DLSS Ray Reconstruction.*

![Bistro Night rendered with path tracing and NVIDIA DLSS Ray Reconstruction](doc/images/bistro-night-pt-rr.png)

*Bistro Night, lit only by its street lamps and signs, captured at 1920 × 1080 with path tracing and NVIDIA DLSS Ray Reconstruction.*

![Bistro Night rendered with native path tracing](doc/images/bistro-night-native-pt.png)

*Bistro Night with native path tracing only, captured at 1920 × 1080.*

**Bistro Day and Night: four-way noise reduction comparison.** We compare Native PT accumulation, NRD RELAX, SVGF, and DLSS Ray Reconstruction using HDR10 PQ PSNR at frames 1 through 8 and at selected frames up to 256, with a 4096 spp reference for each scene. Both reports include convergence curves and frame 256 error heatmaps. [Bistro Night quality evaluation results (Japanese)](doc/bistro-night-pq-psnr-results_j.md) · [Bistro Day quality evaluation results (Japanese)](doc/bistro-day-pq-psnr-results_j.md)

## Features

- Deferred rendering with 6 GBuffer targets (Albedo, Normal, Material, MotionVector, PBRParams, Emissive)
- Forward rendering path
- Image-Based Lighting (IBL): HDR environment maps, diffuse irradiance convolution, specular prefiltered environment, BRDF LUT
- GPU-generated procedural environment maps (5 sources: Studio, Sun, ColorPanels, Horizon, AssetHdr)
- DXR RayQuery soft shadows (1-16 samples, configurable bias/radius/jitter)
- DXR RayQuery hybrid reflections (material gating, hit overlays, debug modes)
- Tone mapping (None/Reinhard/ACES) and HDR10 output with ST.2084 PQ
- Native path tracing (DXR) for glTF scenes, including thin and volume transmission (KHR_materials_transmission), alpha MASK cutout, double-sided materials, and specular-glossiness
- Optional NVIDIA DLSS Super Resolution and DLSS Ray Reconstruction (for the path tracing backend) through Streamline 2.12.0
- NRD (RELAX) denoising/reconstruction for ray-traced passes, with fallback to the native path-traced output for scenes reconstruction does not support
- RTXGI comparison in progress: Bistro lighting, materials, camera, and exposure are aligned with the NVIDIA RTXGI v2.9.0 path tracer, so Native PT and PT + DLSS RR output can be compared from identical viewpoints
- 22 debug visualization modes (GBuffer, light pass, IBL, ray tracing, reflection debug)
- Pixel Pick inspector (Ctrl+Click) with specular debug line visualization
- WorkMeter CPU/GPU per-pass profiling
- Full ImGui-based parameter control
- CLI automation (-LogToFile, -LogFPS, -AutoSelectGltfDamagedHelmet, -warp)

## Scenes

- **glTF Viewer**: DamagedHelmet, Avocado, BoomBox, Lantern, Sponza, Bistro (FlightHelmet, Suzanne, BoxTextured, CesiumMan are stubs pending asset availability)
- **glTF Grid Benchmark**: Supported models (DamagedHelmet, Avocado, BoomBox, Lantern, Sponza, Bistro) rendered in instanced grids (up to 1000 instances)
- **Demo Scenes**: Metallic Roughness Sphere, Shadow Test Ground Cubes, Animated Shadow Grid, Contact Shadow Test, Occluder Wall Test, Cornell Box + Mirror Ball
- **Path Tracing Validation**: 41 saved scenes under `Assets/Scene/PathTracingValidation/` covering thin/volume transmission, alpha MASK, and material energy validation for the native path tracer

Select Bistro from the scene menu or launch with `-AutoSelectGltfAsset Bistro`. Run `git lfs pull --include="Assets/Models/Bistro/glTF/**"` before building to retrieve the bundled geometry and textures. See the [Bistro setup and attribution](Assets/Models/Bistro/README.md) and [license notice](Assets/Models/Bistro/LICENSE.txt).

## Controls

| Action | Input |
|--------|-------|
| Orbit (Arcball) / Look (FreeLook) | Left mouse drag |
| Pan | Middle mouse drag |
| Dolly | Mouse wheel |
| Zoom (FOV) | Ctrl + Mouse wheel |
| Move (FreeLook) | W/A/S/D; Shift+W/S also moves up/down |
| Vertical pan | E (up) / Q (down) |
| Toggle camera mode | Tab |
| Toggle ImGui (running scene) | Left + right mouse buttons, in either order |
| Pixel inspect (deferred) | Ctrl + Left Click |
| Pause animation | Space |
| Return to scene select | Escape |

## Build

Prerequisites: Visual Studio 2022, Windows 10 SDK, vcpkg, nuget.exe.

See [BUILD.md](BUILD.md) for full instructions.

Quick start:

```powershell
.\Restore-NuGet.ps1
msbuild RtPbrSurvey.sln /p:Configuration=Debug /p:Platform=x64
```

## Project Structure

| Directory | Purpose |
|-----------|---------|
| `App/` | Application lifecycle, scene selection, debug UI |
| `Engine/` | Core engine orchestration, render pass graph, frame execution |
| `Renderer/` | Individual render passes, pipeline/root signature helpers, GPU resource management |
| `Scene/` | Scene data, sample scenes, glTF/procedural scene definitions |
| `Shaders/` | HLSL shader sources and shared include files |
| `Shared/` | Cross-cutting data types shared by CPU/GPU |
| `Platform/` | OS abstraction (window, command line, file I/O) |
| `Ui/` | ImGui system integration |
| `Assets/` | Runtime assets (glTF models, HDR environment maps) |
| `doc/` | Design notes, render pass authoring guide, test procedures |

## Dependencies

- [imgui](https://github.com/ocornut/imgui) (vcpkg, with dx12-binding and win32-binding)
- [tinygltf](https://github.com/syoyo/tinygltf) (vcpkg)
- DirectXMath (Windows SDK)
- DirectX headers (NuGet)

## Architecture

The engine is built on a declarative render pass graph that automatically manages resource lifetimes, transitions, and transient resource creation. Each render pass declares its pipeline state, inputs, outputs, and recording operation. The graph framework resolves dependencies, analyzes lifetimes, and executes passes in order each frame.

## License

Application source is licensed under the MIT License. See [LICENSE](LICENSE).

This repository also includes third-party sample assets and Microsoft
sample-derived code. Asset licenses are separate from the application source
license. Bundled assets are included as free-use validation and demonstration
data, and should be reviewed separately before paid application distribution.
See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for download sources,
license notes, and acknowledgements.

## Development History

The project's development and validation history is recorded in the repository itself:

- [Bistro RTXGI lighting comparison](doc/branch/feature/bistro-rtxgi-lighting.md) - Ongoing comparison against the NVIDIA RTXGI path tracer (sun, sky, exposure, emissive sampling, and materials)
- [Feature notes and work logs](doc/branch/feature/) - Per-feature design notes, implementation records, and review reports (hybrid reflections, DLSS, path tracing transmission, Bistro, and more)
- [DLSS Ray Reconstruction RTX 4090 validation result](doc/branch/feature/dlss-rr-rtx4090-validation-result.md) - On-device Ray Reconstruction validation on an RTX 4090
- [Cross-PC PT + DLSS RR stability test guide](doc/rr-cross-pc-test.md) and [cross-PC stability report (2026-11-26)](doc/rr-cross-pc-report-20261126.md) - Reproducible stability testing of path tracing with Ray Reconstruction on a second PC
- [Smoke test results](doc/smoke-test-results.md) - Index of recent on-device smoke checks, including the PR #168 SVGF and Bistro Night viewer results
- [Merged pull requests](https://github.com/wkawamata/RtPbrSurvey/pulls?q=is%3Apr+is%3Amerged) - Full change history on GitHub

## See Also

- [BUILD.md](BUILD.md) - Detailed build instructions
- [PROJECT_VISION.md](doc/PROJECT_VISION.md) - Long-term project goal and benchmark direction
- [RenderPassAuthoring.md](Renderer/RenderPassAuthoring.md) - Guide for adding/modifying render passes
- [PUBLIC_RELEASE_CHECKLIST.md](doc/PUBLIC_RELEASE_CHECKLIST.md) - Public release readiness checklist
- [streamline-sdk.md](doc/third-party/streamline-sdk.md) - Optional NVIDIA DLSS SR setup and validation
