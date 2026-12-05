[CmdletBinding()]
param(
    [string]$ExecutablePath,
    [string]$OutputDirectory,
    [string]$PythonPath = "python",
    [switch]$SkipReference,
    [switch]$Force
)

$ErrorActionPreference = "Stop"

# Bistro night comparison harness (see BistroNightComparison.md).
# Runs, in order: 64 spp smoke test + log gate, emissive probe,
# 4096 spp reference + 1024 spp noise floor, the three candidate
# rows at 64 spp, the accumulation-buffer trap check, and the
# DeltaE/SSIM table. Stops before the reference render when the
# smoke gate or the emissive probe fails, unless -Force is given.
# Windows behaviour is unverified until first run on a Windows PC.

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
if ([string]::IsNullOrWhiteSpace($ExecutablePath))
{
    $ExecutablePath = Join-Path $repoRoot "bin\x64\Debug\RtPbrSurvey.exe"
}
if ([string]::IsNullOrWhiteSpace($OutputDirectory))
{
    $OutputDirectory = Join-Path $repoRoot "bin\BistroNight"
}
$ExecutablePath = [IO.Path]::GetFullPath($ExecutablePath)
$OutputDirectory = [IO.Path]::GetFullPath($OutputDirectory)
if (-not (Test-Path -LiteralPath $ExecutablePath -PathType Leaf))
{
    throw "RtPbrSurvey executable not found: $ExecutablePath"
}
[IO.Directory]::CreateDirectory($OutputDirectory) | Out-Null

$sceneFile = Join-Path $repoRoot "Assets\Scene\BistroNight\scene.json"
$presetFile = Join-Path $repoRoot "Assets\Scene\BistroNight\render-preset.json"
$checkScript = Join-Path $PSScriptRoot "check_bistro_night.py"
$measureScript = Join-Path $PSScriptRoot "measure_deltae_ssim.py"

function Invoke-Capture([string]$Name, [uint32]$Samples, [string[]]$ExtraArgs)
{
    $pfm = Join-Path $OutputDirectory "$Name.pfm"
    $log = Join-Path $OutputDirectory "$Name.log"
    $arguments = @(
        "-SceneFile", $sceneFile,
        "-RenderPreset", $presetFile,
        "-WindowSize", "1280", "720",
        "-EnablePathTracing",
        "-PathTracingSamples", $Samples,
        "-PathTracingSeed", "1",
        "-CapturePath", $pfm,
        "-LogToFile", $log,
        "-ExitAfterCapture"
    ) + $ExtraArgs
    Write-Host "== capture $Name ($Samples spp)"
    & $ExecutablePath @arguments
    if ($LASTEXITCODE -ne 0)
    {
        throw "capture $Name failed with exit code $LASTEXITCODE"
    }
    & $PythonPath $checkScript checklog $log --samples $Samples --seed 1
    if ($LASTEXITCODE -ne 0)
    {
        throw "log check failed for $Name"
    }
    return $pfm
}

function Invoke-Measure([string]$Name, [string]$Candidate, [string]$Reference, [string]$Regions)
{
    $json = Join-Path $OutputDirectory "$Name.json"
    $arguments = @($measureScript, $Candidate, $Reference, "--output", $json)
    if (-not [string]::IsNullOrWhiteSpace($Regions))
    {
        $arguments += @("--regions", $Regions)
    }
    & $PythonPath @arguments | Out-Null
    if ($LASTEXITCODE -ne 0)
    {
        throw "measurement failed for $Name"
    }
    return $json
}

# 1. Smoke test (64 spp) and log gate.
$smokePfm = Invoke-Capture "smoke" 64 @()

# 2. Emissive probe on the smoke capture (street lamps ~420 nits).
& $PythonPath $checkScript probe $smokePfm
if ($LASTEXITCODE -eq 2 -and -not $Force)
{
    throw "emissive probe did not pass; check lamp brightness before the 4096 spp reference (use -Force to continue anyway)"
}
if ($LASTEXITCODE -eq 1)
{
    throw "emissive probe failed to run"
}

# 3. Reference (4096 spp) and noise floor (1024 spp), same seed.
if (-not $SkipReference)
{
    $referencePfm = Invoke-Capture "reference" 4096 @()
    $noisePfm = Invoke-Capture "noise1024" 1024 @()
}
else
{
    $referencePfm = Join-Path $OutputDirectory "reference.pfm"
    $noisePfm = Join-Path $OutputDirectory "noise1024.pfm"
    if (-not (Test-Path -LiteralPath $referencePfm -PathType Leaf))
    {
        throw "-SkipReference given but reference.pfm is missing in $OutputDirectory"
    }
}

# 4. Candidate rows at 64 spp. Reconstruction is chosen on the
# command line; the RR row needs the experimental flags or RR does
# not engage at all, and the Bistro-specific RR setup in the app
# only fires for a scene named exactly "Bistro", which this scene
# is not (see BistroNightComparison.md).
$nativePfm = Invoke-Capture "native64" 64 @("-PathTracingReconstruction", "native")
$nrdPfm = Invoke-Capture "nrd64" 64 @("-PathTracingReconstruction", "nrd")
$rrPfm = Invoke-Capture "rr64" 64 @(
    "-PathTracingReconstruction", "rr",
    "-EnableExperimentalNativeRayReconstruction",
    "-PathTracingRrThinExperiment",
    "-PathTracingRrTransmissionMotionExperiment"
)

# 5. Accumulation-buffer trap: an NRD / RR PFM that is nearly
# identical to Native means the denoised result never reached the
# capture, and the table must not be filled from it.
foreach ($pair in @(@("nrd64", $nrdPfm), @("rr64", $rrPfm)))
{
    & $PythonPath $checkScript trap $pair[1] $nativePfm
    if ($LASTEXITCODE -eq 2)
    {
        throw "trap detected for $($pair[0]): capture matches Native, so it is the raw accumulation buffer, not denoised output. Find the denoised capture path before filling the table."
    }
    if ($LASTEXITCODE -eq 1)
    {
        throw "trap check failed to run for $($pair[0])"
    }
}

# 6. Measure every row against the reference and write the table.
$regionsFile = Join-Path $OutputDirectory "regions.json"
$regionsArg = if (Test-Path -LiteralPath $regionsFile -PathType Leaf) { $regionsFile } else { "" }
$metrics = @()
$metrics += "noise1024=" + (Invoke-Measure "noise1024" $noisePfm $referencePfm $regionsArg)
$metrics += "native64=" + (Invoke-Measure "native64" $nativePfm $referencePfm $regionsArg)
$metrics += "nrd64=" + (Invoke-Measure "nrd64" $nrdPfm $referencePfm $regionsArg)
$metrics += "rr64=" + (Invoke-Measure "rr64" $rrPfm $referencePfm $regionsArg)
$tablePath = Join-Path $OutputDirectory "comparison-table.md"
& $PythonPath $checkScript report --metrics @metrics --output $tablePath
if ($LASTEXITCODE -ne 0)
{
    throw "table generation failed"
}
Write-Host "== done: $tablePath"
