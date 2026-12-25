# Particle Test Procedural Grid

Status: implementation draft; runtime visual validation pending.

## Implementation

- Added a procedural 3D Cartesian grid to the Particle Test scene.
- The vertex shader derives grid segments from `SV_VertexID`; no CPU vertex generation, dynamic vertex upload, or GPU readback is used.
- The shader clips segments against positive `w` and the D3D near plane, projects them, then expands each into a screen-space quad with pixel-configurable width.
- Corrected the interpolation used when the second endpoint crosses the positive-`w` or near-plane boundary. The previous ratios left that endpoint behind the clipping plane and could stretch lines across the viewport, matching the reported fan-shaped grid.
- The pass depth-tests against the scene and does not write depth. The grid is shown in raster rendering; Path Tracing keeps its existing cross-marker fallback.
- The UI controls grid visibility, cell spacing, half extent, pixel width, RGBA, and a configurable line draw limit. When the requested line count exceeds the limit, the shader samples across the complete grid and the UI reports shown/requested counts.
- The UI grid controls do not trigger particle-buffer re-upload.
- Particle marker diameter accepts large world-space values; existing per-particle position, diameter, and RGBA controls remain.

## Files changed

- `App/RtPbrSurveyApp.cpp`, `App/RtPbrSurveyApp.h`
- `Runtime/SceneRenderer.cpp`, `Runtime/SceneRenderer.h`
- `Engine/RtPbrSurveyEngine.cpp`, `Engine/RtPbrSurveyEngine.h`, `Engine/RtPbrSurveyEnginePasses.cpp`
- `Renderer/ProceduralGridPass.cpp`, `Renderer/ProceduralGridPass.h`
- `Shaders/shaders_ProceduralGrid.hlsl`
- `RtPbrSurvey.vcxproj`, `CMakeLists.txt`

## Validation

- `git diff --check`: passed.
- Visual Studio 2022 Debug x64 build: succeeded, 0 errors. The build emitted two existing environment warnings: duplicate vcpkg task import (MSB4011) and output under the Windows temporary directory (MSB8029).
- The HLSL custom build completed successfully as part of MSBuild.
- Rebuilt after the endpoint-clipping correction: succeeded, 0 errors; the procedural grid HLSL was recompiled.
- The application reached a `RtPbrSurvey (D3D12) - 60 FPS` window, but the captured desktop showed the Windows lock screen, so Particle Test rendering, D3D12 debug-layer output, line-density behavior, and GPU timing were not checked.
- The test process was closed with a normal window-close request and verified exited.

## Follow-up

- Open Particle Test and inspect all three grid orientations, near-plane clipping, depth occlusion, RGBA, and widths at several camera distances.
- Verify the displayed/requested count when the configured line limit is below the full grid count.
- Measure GPU time for the pass at representative extents and limits; keep the default limit responsive and allow the user to raise it deliberately.
- Review CMake configuration/build parity separately; the Visual Studio project was the configuration built here.
