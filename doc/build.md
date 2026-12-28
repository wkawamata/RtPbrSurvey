# Build Notes

Build the standard solution from the repository root:

```powershell
& "C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\amd64\MSBuild.exe" RtPbrSurvey.sln /p:Configuration=Debug /p:Platform=x64 /m
```

## NRD and Ray Reconstruction

Open the repository-root `RtPbrSurvey.sln` and use `Debug | x64` or `Release | x64`. Both configurations build NRD and Ray Reconstruction and write the executable to `build/sln-nrd/<configuration>/RtPbrSurvey.exe`.

The build uses the pinned NRD, MathLib and ShaderMake checkouts from the [denoiser input contract](branch/feature/path-tracing-denoiser-input-contract.md). If they are installed elsewhere, set `RTPBRSURVEY_NRD_SDK_DIR`, `RTPBRSURVEY_NRD_MATHLIB_DIR` and `RTPBRSURVEY_NRD_SHADERMAKE_DIR` before opening Visual Studio. Set `RTPBRSURVEY_VCPKG_PREFIX` when the vcpkg packages are installed outside the repository's `vcpkg_installed` directory.

Install the Streamline 2.12.0 SDK in `third_party/streamline-sdk-2.12.0` in the repository or its parent directory. Set `RTPBRSURVEY_STREAMLINE_SDK_DIR` for a different location. CMake copies the Streamline and DLSS runtime DLLs next to the executable.
