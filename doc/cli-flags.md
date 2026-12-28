# CLI Flags for Automation

Flags are parsed in `RtPbrSurveyApp::ParseCommandLineArgs()`. All flags are optional; paths are relative to the repository root unless specified otherwise.

## Core Flags

| Flag | Argument | Description |
|------|----------|-------------|
| `-LogToFile` | Log file path, e.g. `d3d12_debug.log` | On startup, dump accumulated D3D12 Debug Layer messages via `ID3D12InfoQueue` to the specified file. Also append new messages as they arrive when polled each frame. |
| `-LogFPS` | Frame interval, e.g. `60` | Log CPU FPS to the same log file every N frames. Only active when `-LogToFile` is also specified. Value is `1000.0f / cpuFrameTimeMs`. |
| `-AutoSelectGltfDamagedHelmet` | None | On startup, automatically select the `glTF Viewer > DamagedHelmet` scene and switch to Running mode without user interaction. |
| `-EnableDlssSr` | None | Enable DLSS Super Resolution at startup. Forces Deferred rendering and the final Light Pass view. |
| `-DlssQuality` | `dlaa`, `quality`, `balanced`, `performance`, or `ultra-performance` | Enable DLSS SR and select the quality mode. |
| `-CapturePath` | PNG path, e.g. `Screenshots\\validation.png` | Queue one PNG capture through the existing renderer screenshot path. |
| `-CaptureAfterFrames` | Frame count, e.g. `60` | Render this many warm-up frames before queuing the CLI screenshot. Used with `-CapturePath`. |
| `-ExitAfterCapture` | None | Close the application after the CLI screenshot succeeds or fails. Used with `-CapturePath`. |
| `-EnableDlssRayReconstruction` | None | Enable the experimental DLSS Ray Reconstruction render-graph path for automation. Native RR evaluate still requires the separate native flag. |
| `-EnableExperimentalNativeRayReconstruction` | None | Opt into the guarded native DLSS Ray Reconstruction evaluate call. Implies `-EnableDlssRayReconstruction`; specify both flags in validation commands for clarity. |
| `-EnableVSync` | None | Start with vertical sync enabled. The default is off. |
| `-DisableVSync` | None | Start with vertical sync disabled. |

## Path Tracing Experiments

| Flag | Argument | Description |
|------|----------|-------------|
| `-PathTracingThroughputThreshold` | Number in [0, 1], e.g. `0.003` | Override the scene's PT throughput threshold at startup. Stops BSDF continuation below the specified luminance. `0` disables the cutoff. The effective value is recorded in PT capture diagnostics. |
| `-PathTracingClassifiedShadows` | None | Enable opaque/alpha-masked BLAS geometry classification for binary and thin-transmission PT shadow rays. Enabled by default. |
| `-DisablePathTracingClassifiedShadows` | None | Disable classified PT shadow rays for A/B comparisons. |
| `-PathTracingClassifiedPathRays` | None | Enable opaque/alpha-masked geometry classification for primary and continuation PT rays. Enabled by default. Rays inside volumes use the standard traversal. |
| `-DisablePathTracingClassifiedPathRays` | None | Disable classified primary and continuation PT rays for A/B comparisons. |

## Fluid Velocity Transfer

| Flag | Argument | Description |
|------|----------|-------------|
| `-FluidTransfer` | `pic`, `flip`, or `apic` | Open Dam Break with the selected velocity transfer in a fluid-enabled build. Defaults to PIC. |
| `-FluidFlipRatio` | 0..1 | Blend PIC with FLIP when FLIP is selected. Default 0.95. Zero uses the PIC simulation path and one uses pure FLIP. |

Combine `-CheckFluidWaterApply -CheckFluidDebugCounts` with `-FluidTransfer pic`, `flip`, or `apic` to exercise PIC → FLIP → PIC, FLIP → APIC → PIC, or APIC → FLIP → PIC through the normal Apply path.


## Solid Boundary Debug Fields

Use `-FluidObstacle sphere` or `-FluidObstacle box` to place a fixed Dam Break obstacle. `-FluidField 9` selects solid cells, `-FluidField 10` selects signed distance, and `-FluidField 11` selects boundary speed. Their `-FluidDebugMask` bits are 512, 1024, and 2048 respectively. These flags require a fluid-enabled build.

## Fluid Water Mesh Validation

| Flag | Argument | Description |
|------|----------|-------------|
| `-CheckFluidWaterMesh` | None | Select the fluid scene and PT. At automation frames 4, 40 and 100, inspect all triangle slots and chunk counters by blocking GPU readback. Errors fail the automated capture. Use `-CaptureAfterFrames 120` and `-LogToFile` to record all three checks. |
| `-FluidMeshBudget` | 80..65536 | Reduce the PT triangle capacity per BLAS chunk for overflow tests (default 65536). Use with `-CheckFluidWaterMesh` to confirm the GPU fallback. |

## Hybrid Reflection Validation

The reflection capture flags are documented separately in [hybrid-reflection-validation.md](hybrid-reflection-validation.md).
