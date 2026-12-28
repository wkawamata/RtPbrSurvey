# HDR EXR Capture

## Contract

`ScreenshotRequest` keeps the existing PNG defaults:

```cpp
renderer.RequestScreenshot({L"Screenshots/final.png"});
```

The HDR path is explicit. It copies the active pre-tone-map scene color and writes an OpenEXR file whose channel precision matches the source:

```cpp
RtPbrSurvey::ScreenshotRequest request = {};
request.path = L"Captures/lighting_000042.exr";
request.region = RtPbrSurvey::ScreenshotRegion{128, 64, 1024, 512};
request.outputFormat = RtPbrSurvey::ScreenshotOutputFormat::Exr;
request.source = RtPbrSurvey::ScreenshotCaptureSource::PreToneMapSceneColor;
renderer.RequestScreenshot(std::move(request));
```

`Png` is valid only with `FinalOutput`; it captures the composed final back buffer after ImGui. `Exr` is valid only with `PreToneMapSceneColor` and excludes ImGui by construction. A `.exr` output path must use that explicit request contract; the command-line `-CapturePath frame.exr` route sets it automatically. Capture Session EXR output uses the same source. The existing `.pfm` path remains a backward-compatible exception: in Path Tracing it captures the normalized accumulation buffer through its existing final-output request shape. Unsupported combinations, invalid ROI bounds, and unavailable scene color return a failed `ScreenshotResult` rather than changing the active rendering path.

## Color and Resolution

The capture applies no tone mapping, display transfer, HDR10 conversion, paper-white scaling, or exposure compensation. Values above 1.0 remain above 1.0. The source depends on the active rendering path and, for Path Tracing, on the reconstruction output actually presented:

| Rendering path / presented output | Source | EXR channels |
| --- | --- | --- |
| Forward or Deferred | `LightPass.RenderTarget` (`R16G16B16A16_FLOAT`) | Half |
| Path Tracing, Native/Legacy or reconstruction fallback | `PathTracing.Accumulation` (`R32G32B32A32_FLOAT`), RGB normalized by the alpha sample count and alpha written as 1 | Float |
| Path Tracing, NRD | `PathTracing.NrdSceneColor` (`R32G32B32A32_FLOAT`) | Float |
| Path Tracing, SVGF | `PathTracing.SceneColor` (`R16G16B16A16_FLOAT`), the denoised presentation surface | Half |
| Path Tracing, Ray Reconstruction | The published `PathTracing.RrOutput` slot (`R32G32B32A32_FLOAT`) | Float |

Raster and Path Tracing Native/NRD captures are at render resolution. Ray Reconstruction capture follows its output resource resolution. Direct float sources preserve their alpha; Native accumulation alpha is a sample count, so it is converted to alpha 1 after normalization. A zero or non-finite accumulation sample count, or non-finite normalized radiance, fails the capture instead of writing an invalid ground-truth image.

Native Path Tracing deliberately reads the float32 accumulation rather than the half-float `PathTracing.SceneColor` presentation copy. The normalized RGB values are the same radiance the presentation copy carries, but ground-truth EXR files avoid half-float quantization (roughly three decimal digits and a finite maximum near 65504) before encoding. The tradeoff is larger files than half-float EXR. This Native capture is normalized radiance, not a Path Tracing debug visualization. If NRD or Ray Reconstruction is requested but presentation falls back to Native, EXR capture follows that fallback and reads the accumulation.

## Sequence Naming

Capture requests remain independent; this change does not introduce a recording session or frame scheduler. A caller that submits one request per frame owns numbering. Use a zero-padded, monotonically increasing frame index such as `lighting_000042.exr`, with paths constructed before calling `RequestScreenshot`. A single request is valid and does not require a sequence.

## Dependency and Deployment

The encoder is [TinyEXR](https://github.com/syoyo/tinyexr), version `1.0.13` through the `tinyexr` vcpkg manifest port. Its declared license is BSD-3-Clause. The port is static-only and also restores its `miniz` dependency. No encoder DLL is copied or required at runtime.

CMake locates it with `find_package(tinyexr CONFIG REQUIRED)` and links `unofficial::tinyexr::tinyexr`. The Visual Studio project has `VcpkgEnableManifest` enabled, so restoring the manifest supplies headers and static libraries to MSBuild as well. Re-run `vcpkg install --x-manifest-root=. --triplet x64-windows` after a clean checkout before building either route.

This phase deliberately excludes animated GIF, MP4, capture-session scheduling, and FPS policy. Those need separate output-duration and codec contracts.
