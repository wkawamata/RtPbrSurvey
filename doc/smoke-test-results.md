# Smoke Test Results

This index collects short on-device checks that confirm a feature builds,
starts, and produces the expected output. A passing entry covers only the
scope recorded in its linked report; it is not a general image-quality or
long-run stability guarantee.

| Date | Target | Environment | Result | Details |
| --- | --- | --- | --- | --- |
| 2026-12-08 | PR #168 built-in SVGF denoiser | Windows Release, GeForce RTX 3090, NRD SDK disabled | Release build and two focused tests passed. The stable-radiance scene and Bistro Night rendered after fixes for a build condition and a descriptor-ring capacity issue. | [Report (Japanese)](pr168-svgf-smoke-test_j.md) |
| 2026-12-07 | Bistro Night viewer | Windows Release, GeForce RTX 3090 | Native PT captured after 60 accumulated samples. DLSS RR captured after 30 evaluations with verified output and zero SDK failures. | [Report](../Assets/Scene/BistroNight/README.md#windows-viewer-smoke-test) |
| 2026-09-19 | Test Scene Editor | Debug CTest | Four focused tests passed. Native UI operation and GPU capture were not completed in the automation environment. | [Report (Japanese)](test-scene-editor-smoke-test_j.md) |
