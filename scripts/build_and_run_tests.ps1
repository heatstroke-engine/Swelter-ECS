param(
    [ValidateSet("debug", "release")]
    [string]$Preset = "debug",
    # Only the tests whose "Suite.Name" contains this text, e.g. "Query" or "CommandBuffer.Move"
    [string]$Filter = ""
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $root "build\$Preset"
$target = "hsecs_tests"

# The build folder is not deleted: only what changed is compiled again
cmake --preset $Preset
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

# Only the tests target, so an error in the sandbox or the benchmarks does not stop it
cmake --build --preset $Preset --target $target
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$exe = Join-Path $buildDir "$target.exe"
if (-not (Test-Path $exe)) {
    Write-Error "No se encontro el ejecutable: $exe"
    exit 1
}

Write-Host "`n--- Ejecutando $exe $Filter ---`n"
if ($Filter -ne "") {
    & $exe $Filter
} else {
    & $exe
}
exit $LASTEXITCODE
