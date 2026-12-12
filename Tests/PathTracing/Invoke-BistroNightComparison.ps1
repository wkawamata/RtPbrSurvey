[CmdletBinding()]
param(
    [string]$ExecutablePath,
    [string]$OutputDirectory,
    [string]$PythonPath = "python",
    [switch]$SkipReference,
    [switch]$Force
)

$ErrorActionPreference = "Stop"

# Captures linear HDR OpenEXR frames for the Bistro Night comparison.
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

$referenceDirectory = Join-Path $PSScriptRoot "References/BistroNight"
$configPath = Join-Path $referenceDirectory "scene_config.json"
$config = Get-Content -LiteralPath $configPath -Raw | ConvertFrom-Json
if ($config.scenes.'Bistro Night'.pathTracing.emissiveSamplingMode -ne 2)
{
    throw "Bistro Night GT config must use emissiveSamplingMode 2"
}
if ($config.scenes.'Bistro Night'.pathTracing.throughputThreshold -ne 0.01)
{
    throw "Bistro Night GT config must use throughputThreshold 0.01"
}
$appData = Join-Path $OutputDirectory "appdata"
$configDirectory = Join-Path $appData "RtPbrSurvey"
[IO.Directory]::CreateDirectory($configDirectory) | Out-Null
Copy-Item -LiteralPath $configPath -Destination (Join-Path $configDirectory "scene_config.json")

$checkScript = Join-Path $PSScriptRoot "check_bistro_night.py"
$measureScript = Join-Path $PSScriptRoot "measure_deltae_ssim.py"

function Invoke-Capture([string]$Name, [uint32]$Samples, [string]$Backend)
{
    $exr = Join-Path $OutputDirectory "$Name.exr"
    $log = Join-Path $OutputDirectory "$Name.log"
    $arguments = @(
        "-AutoSelectGltfAsset", "`"Bistro Night`"",
        "-WindowSize", "1920", "1080",
        "-PathTracingReconstruction", $Backend,
        "-PathTracingSeed", "1",
        "-PathTracingThroughputThreshold", "0.01",
        "-CapturePath", "`"$exr`"",
        "-LogToFile", "`"$log`"",
        "-ExitAfterCapture"
    )
    $checks = @("checklog", $log, "--seed", "1", "--backend", $Backend, "--emissive-mode", "2", "--throughput-threshold", "0.01")
    if ($Backend -eq "rr")
    {
        $arguments += @(
            "-CaptureAfterFrames", (2 * $Samples),
            "-EnableExperimentalNativeRayReconstruction",
            "-PathTracingRrContinuous",
            "-PathTracingRrTransmissionMotionExperiment",
            "-PathTracingRrSchedule", "chained",
            "-PathTracingRrSeparateCompletionFence",
            "-PathTracingRrVerifiedPresent"
        )
    }
    else
    {
        $arguments += @("-PathTracingSamples", $Samples)
        $checks += @("--samples", $Samples)
    }

    Write-Host "== capture $Name ($Backend)"
    $previousAppData = $env:APPDATA
    try
    {
        $env:APPDATA = $appData
        $process = Start-Process -FilePath $ExecutablePath -WorkingDirectory (Split-Path $ExecutablePath) -ArgumentList $arguments -WindowStyle Hidden -PassThru -Wait
    }
    finally
    {
        $env:APPDATA = $previousAppData
    }
    if ($process.ExitCode -ne 0)
    {
        throw "capture $Name failed with exit code $($process.ExitCode)"
    }

    & $PythonPath $checkScript @checks | Out-Host
    if ($LASTEXITCODE -eq 3 -and $Backend -eq "nrd")
    {
        Write-Warning "Skipping $Name because this scene or build cannot present NRD output."
        return
    }
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $exr -PathType Leaf))
    {
        throw "EXR capture or log check failed for $Name"
    }
    return $exr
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

$smoke = Invoke-Capture "smoke" 64 "native"
& $PythonPath $checkScript probe $smoke
if ($LASTEXITCODE -ne 0 -and -not ($LASTEXITCODE -eq 2 -and $Force))
{
    throw "emissive probe failed; use -Force to continue past a luminance warning"
}

if ($SkipReference)
{
    $reference = Join-Path $OutputDirectory "reference.exr"
    $noise = Join-Path $OutputDirectory "noise1024.exr"
    foreach ($path in @($reference, $noise))
    {
        if (-not (Test-Path -LiteralPath $path -PathType Leaf))
        {
            throw "-SkipReference requires $path"
        }
    }
}
else
{
    $reference = Invoke-Capture "reference" 4096 "native"
    $noise = Invoke-Capture "noise1024" 1024 "native"
}

$captures = [ordered]@{
    noise1024 = $noise
    native64 = (Invoke-Capture "native64" 64 "native")
    nrd64 = (Invoke-Capture "nrd64" 64 "nrd")
    rr64 = (Invoke-Capture "rr64" 64 "rr")
    svgf64 = (Invoke-Capture "svgf64" 64 "svgf")
}
$regionsFile = Join-Path $OutputDirectory "regions.json"
$regions = if (Test-Path -LiteralPath $regionsFile -PathType Leaf) { $regionsFile } else { "" }
$metrics = foreach ($entry in $captures.GetEnumerator())
{
    if ($entry.Value)
    {
        $entry.Key + "=" + (Invoke-Measure $entry.Key $entry.Value $reference $regions)
    }
}
$tablePath = Join-Path $OutputDirectory "comparison-table.md"
& $PythonPath $checkScript report --metrics @metrics --output $tablePath
if ($LASTEXITCODE -ne 0)
{
    throw "table generation failed"
}
Write-Host "== done: $tablePath"
