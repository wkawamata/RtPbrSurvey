# RtPbrSurvey

RtPbrSurvey is a real-time rendering benchmark and survey tool for studying the
transition from rasterizer-centered pipelines to path tracing-centered
pipelines.

Its goal is to compare raster, ray tracing, hybrid, and eventually path tracing
approaches from practical viewpoints such as image quality, frame time, latency,
memory usage, scene authoring cost, debugability, and hardware requirements. It
also aims to measure how much modern AI-enhanced rendering techniques improve
quality, stability, or performance for a given rendering budget.

The current DirectX 12 implementation explores, compares, and debugs techniques
including deferred/forward PBR, DXR RayQuery shadows, hybrid ray-traced
reflections, image-based lighting, and procedural environment maps.

This repository is still an early foundation for that larger goal. The current
tool is a set of renderer experiments, debug views, scenes, and measurement
hooks that can become a benchmark suite, but the validation coverage,
repeatability, reference comparisons, and report generation are still
incomplete.

![Bistro startup view rendered with path tracing and NVIDIA DLSS Ray Reconstruction](doc/images/bistro-startup-pt-rr.png)

*Bistro from the default startup camera, captured at 1920 × 1080 with path tracing and NVIDIA DLSS Ray Reconstruction.*

## Features

- Deferred rendering with 6 GBuffer targets (Albedo, Normal, Material, MotionVector, PBRParams, Emissive)
- Forward rendering path
- Image-Based Lighting (IBL): HDR environment maps, diffuse irradiance convolution, specular prefiltered environment, BRDF LUT
- GPU-generated procedural environment maps (5 sources: Studio, Sun, ColorPanels, Horizon, AssetHdr)
- DXR RayQuery soft shadows (1-16 samples, configurable bias/radius/jitter)
- DXR RayQuery hybrid reflections (material gating, hit overlays, debug modes)
- Tone mapping (None/Reinhard/ACES) and HDR10 output with ST.2084 PQ
- Optional NVIDIA DLSS Super Resolution through Streamline 2.12.0
- 22 debug visualization modes (GBuffer, light pass, IBL, ray tracing, reflection debug)
- Pixel Pick inspector (Ctrl+Click) with specular debug line visualization
- WorkMeter CPU/GPU per-pass profiling
- Full ImGui-based parameter control
- CLI automation (-LogToFile, -LogFPS, -AutoSelectGltfDamagedHelmet, -warp)

## Scenes

- **glTF Viewer**: DamagedHelmet, Avocado, BoomBox, Lantern, Sponza, Bistro (FlightHelmet, Suzanne, BoxTextured, CesiumMan are stubs pending asset availability)
- **glTF Grid Benchmark**: Supported models (DamagedHelmet, Avocado, BoomBox, Lantern, Sponza, Bistro) rendered in instanced grids (up to 1000 instances)
- **Demo Scenes**: Metallic Roughness Sphere, Shadow Test Ground Cubes, Animated Shadow Grid, Contact Shadow Test, Occluder Wall Test, Cornell Box + Mirror Ball

Bistro opens on startup when available and no scene is selected on the command line. You can also select Bistro from the scene menu or launch with `-AutoSelectGltfAsset Bistro`. Run `git lfs pull --include="Assets/Models/Bistro/glTF/**"` before building to retrieve the bundled geometry and textures. See the [Bistro setup and attribution](Assets/Models/Bistro/README.md) and [license notice](Assets/Models/Bistro/LICENSE.txt).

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

## See Also

- [BUILD.md](BUILD.md) - Detailed build instructions
- [PROJECT_VISION.md](doc/PROJECT_VISION.md) - Long-term project goal and benchmark direction
- [RenderPassAuthoring.md](Renderer/RenderPassAuthoring.md) - Guide for adding/modifying render passes
- [PUBLIC_RELEASE_CHECKLIST.md](doc/PUBLIC_RELEASE_CHECKLIST.md) - Public release readiness checklist
- [streamline-sdk.md](doc/third-party/streamline-sdk.md) - Optional NVIDIA DLSS SR setup and validation
