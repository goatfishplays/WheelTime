param(
    [string]$BuildDir = "build-package",
    [ValidateSet("Debug", "Release", "RelWithDebInfo", "MinSizeRel")]
    [string]$Config = "Release",
    [string]$Target = "WheelTime",
    [string]$QtPrefix = "",
    [switch]$SkipBuild
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$buildPath = Join-Path $repoRoot $BuildDir
$exePath = Join-Path $buildPath "$Config\WheelTime.exe"

function Invoke-Native {
    param(
        [string]$FilePath,
        [string[]]$Arguments
    )

    & $FilePath @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$FilePath failed with exit code $LASTEXITCODE"
    }
}

function Resolve-CMake {
    $fromPath = Get-Command cmake.exe -ErrorAction SilentlyContinue
    if ($fromPath) {
        return $fromPath.Source
    }

    $defaultCMake = "C:\Program Files\CMake\bin\cmake.exe"
    if (Test-Path $defaultCMake) {
        return $defaultCMake
    }

    throw "Could not find cmake.exe. Install CMake or add it to PATH."
}

function Resolve-QtBin {
    param([string]$BuildPath, [string]$ExplicitPrefix)

    $candidates = @()
    if ($ExplicitPrefix) {
        $candidates += $ExplicitPrefix
    }

    $cacheFile = Join-Path $BuildPath "CMakeCache.txt"
    if (Test-Path $cacheFile) {
        $prefixLine = Select-String -Path $cacheFile -Pattern '^CMAKE_PREFIX_PATH:UNINITIALIZED=(.+)$' | Select-Object -First 1
        if ($prefixLine) {
            $candidates += $prefixLine.Matches[0].Groups[1].Value.Trim()
        }
        $qtDirLine = Select-String -Path $cacheFile -Pattern '^Qt6_DIR:PATH=(.+)$' | Select-Object -First 1
        if ($qtDirLine) {
            # Qt6_DIR is .../lib/cmake/Qt6 -> prefix is three parents up.
            $qtDir = $qtDirLine.Matches[0].Groups[1].Value.Trim() -replace '/', '\'
            $candidates += (Resolve-Path (Join-Path $qtDir "..\..\..")).Path
        }
    }

    $candidates += "C:\Qt\6.11.1\msvc2022_64"

    foreach ($prefix in $candidates) {
        if (-not $prefix) { continue }
        $bin = Join-Path $prefix "bin"
        if (Test-Path (Join-Path $bin "Qt6Core.dll")) {
            return $bin
        }
    }

    throw "Could not find Qt bin (Qt6Core.dll). Pass -QtPrefix, e.g. -QtPrefix C:\Qt\6.11.1\msvc2022_64"
}

if (-not (Test-Path $buildPath)) {
    throw "Build directory not found: $buildPath`nConfigure first (see README), or pass -BuildDir."
}

Write-Host "Stopping WheelTime (if running)..."
Get-Process -Name WheelTime -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 300

if (-not $SkipBuild) {
    $cmake = Resolve-CMake
    Write-Host "Building $Target ($Config) in $BuildDir..."
    Invoke-Native $cmake @("--build", $buildPath, "--config", $Config, "--target", $Target)
}

if (-not (Test-Path $exePath)) {
    throw "Executable not found: $exePath"
}

$qtBin = Resolve-QtBin -BuildPath $buildPath -ExplicitPrefix $QtPrefix
# Dev builds live in build-*/Config without windeployqt; Qt must be on PATH.
$env:PATH = "$qtBin;$env:PATH"
Write-Host "Using Qt bin: $qtBin"
Write-Host "Starting $exePath"
Start-Process -FilePath $exePath -WorkingDirectory $repoRoot
