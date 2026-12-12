param(
    [ValidateSet("debug", "release")]
    [string]$Preset = "release"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $root "build\$Preset"

if (Test-Path $buildDir) {
    Write-Host "Deleting $buildDir..."
    Remove-Item -Recurse -Force $buildDir
}

cmake --preset $Preset
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

cmake --build --preset $Preset
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$exe = Join-Path $buildDir "hsecs_sandbox.exe"
if (-not (Test-Path $exe)) {
    Write-Error "Executable not found: $exe"
    exit 1
}

Write-Host "`n--- Running $exe ---`n"
& $exe
exit $LASTEXITCODE
