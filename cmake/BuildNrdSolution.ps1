param(
    [ValidateSet('Build', 'Rebuild', 'Clean')]
    [string]$Action = 'Build',
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',
    [string]$VisualStudioDirectory
)

$ErrorActionPreference = 'Stop'
$repository = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$buildDirectory = Join-Path $repository 'build/sln-nrd'
$cmakeCommand = Get-Command cmake.exe -ErrorAction SilentlyContinue
if ($cmakeCommand) {
    $cmake = $cmakeCommand.Source
} else {
    $cmake = Join-Path $VisualStudioDirectory 'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe'
}
if (!(Test-Path -LiteralPath $cmake -PathType Leaf)) {
    throw 'Install the Visual Studio C++ CMake tools or put cmake.exe on PATH.'
}
if ($Action -in 'Clean', 'Rebuild' -and (Test-Path "$buildDirectory/CMakeCache.txt")) {
    & $cmake --build $buildDirectory --config $Configuration --target clean
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
if ($Action -eq 'Clean') { exit 0 }

function Find-Dependency($Override, $Candidates, $Marker, $Variable) {
    if ($Override) { $Candidates = @($Override) }
    foreach ($directory in $Candidates) {
        if (Test-Path -LiteralPath (Join-Path $directory $Marker) -PathType Leaf) {
            return (Resolve-Path -LiteralPath $directory).Path
        }
    }
    throw "Cannot find $Marker. Set $Variable to its dependency directory."
}

$nrd = Find-Dependency $env:RTPBRSURVEY_NRD_SDK_DIR @(
    "$repository/third_party/nrd-sdk-4.17.3", "$repository/build/bistro-night-nrd-deps/nrd-sdk-4.17.3"
) 'Include/NRD.h' 'RTPBRSURVEY_NRD_SDK_DIR'
$shaderMake = Find-Dependency $env:RTPBRSURVEY_NRD_SHADERMAKE_DIR @(
    "$repository/third_party/nrd-shadermake-src", "$repository/build/bistro-night-nrd-deps/nrd-shadermake-src"
) 'ShaderMake/ShaderBlob.h' 'RTPBRSURVEY_NRD_SHADERMAKE_DIR'
$prefix = Find-Dependency $env:RTPBRSURVEY_VCPKG_PREFIX @(
    "$repository/vcpkg_installed/x64-windows/x64-windows", "$repository/vcpkg_installed/x64-windows"
) 'share/imgui/imgui-config.cmake' 'RTPBRSURVEY_VCPKG_PREFIX'
$streamline = Find-Dependency $env:RTPBRSURVEY_STREAMLINE_SDK_DIR @(
    "$repository/third_party/streamline-sdk-2.12.0", "$repository/../third_party/streamline-sdk-2.12.0"
) 'include/sl.h' 'RTPBRSURVEY_STREAMLINE_SDK_DIR'
foreach ($file in @(
    'lib/x64/sl.interposer.lib', 'bin/x64/sl.interposer.dll', 'bin/x64/sl.common.dll',
    'bin/x64/sl.dlss.dll', 'bin/x64/sl.dlss_d.dll', 'bin/x64/nvngx_dlss.dll', 'bin/x64/nvngx_dlssd.dll'
)) {
    if (!(Test-Path -LiteralPath (Join-Path $streamline $file) -PathType Leaf)) {
        throw "Cannot find $file in the Streamline SDK at $streamline."
    }
}
$options = @(
    '-DRTPBRSURVEY_BUILD_APP=ON',
    '-DRTPBRSURVEY_BUILD_TESTS=ON',
    '-DRTPBRSURVEY_TEST_NRD_PACKING=ON',
    '-DRTPBRSURVEY_TEST_NRD_RECONSTRUCTION=ON',
    '-DRTPBRSURVEY_NRD_CONVERSION_DIAGNOSTICS=ON',
    '-DRTPBRSURVEY_NRD_RECONSTRUCTION_DIAGNOSTICS=ON',
    '-DRTPBRSURVEY_NRD_SDK_DIAGNOSTICS=ON',
    '-DRTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS=ON',
    "-DRTPBRSURVEY_NRD_SDK_DIR=$nrd",
    "-DRTPBRSURVEY_NRD_SHADERMAKE_DIR=$shaderMake",
    "-DRTPBRSURVEY_STREAMLINE_SDK_DIR=$streamline",
    "-DCMAKE_PREFIX_PATH=$prefix"
)
if ($env:RTPBRSURVEY_NRD_MATHLIB_DIR) {
    $options += "-DRTPBRSURVEY_NRD_MATHLIB_DIR=$env:RTPBRSURVEY_NRD_MATHLIB_DIR"
}
& $cmake -S $repository -B $buildDirectory -G 'Visual Studio 17 2022' -A x64 @options
if ($LASTEXITCODE) { exit $LASTEXITCODE }
& $cmake --build $buildDirectory --config $Configuration --target RtPbrSurvey --parallel 4
exit $LASTEXITCODE
