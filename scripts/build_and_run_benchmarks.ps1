param(
    # Which ECS to benchmark: hsecs (ours) or entt
    [ValidateSet("hsecs", "entt")]
    [string]$Ecs = "hsecs",
    # Compiler: gcc (preset bench, the reference one), msvc (preset bench-msvc) or clang (clang-cl, preset bench-clang)
    [ValidateSet("gcc", "msvc", "clang")]
    [string]$Compiler = "gcc",
    # Number of times each benchmark is repeated (mean, median and stddev are reported)
    [int]$Repetitions = 10,
    # Regex to run only some benchmarks, e.g. "CREATE"
    [string]$Filter = ".",
    # Logical CPUs the benchmark may run on (bit mask). 0 = no restriction.
    # By default 0x4 = logical CPU 2: a P-core of the i7-14700KF (logical CPUs 0-15 are the 8 P-cores with
    # Hyper-Threading, 16-27 the E-cores). CPU 0 is avoided because Windows sends it more interrupts.
    # Only the benchmark is pinned: the build uses every core.
    [long]$Affinity = 0x4
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot

# The bench presets inherit from release, so benchmarks are always measured in release:
# debug has asserts, log and no optimizations. Each one has its own folder (build/bench, build/bench-msvc,
# build/bench-clang) and turns on the benchmark targets, so the normal release build does not download
# Google Benchmark or EnTT. The build folder is not deleted, so the dependencies are not downloaded again every time.
$preset = switch ($Compiler) {
    "msvc"  { "bench-msvc" }
    "clang" { "bench-clang" }
    default { "bench" }
}
$buildDir = Join-Path $root "build\$preset"
$target = "${Ecs}_benchmarks"

# MSVC and clang-cl need the environment of a Developer PowerShell (the compiler, the includes and libs
# of the Microsoft standard library and the Windows SDK). vcvars64.bat puts both cl and clang-cl in the PATH.
# If the compiler is not in the PATH, the environment is loaded here from vcvars64.bat, found with vswhere.
$compilerExe = switch ($Compiler) {
    "msvc"  { "cl" }
    "clang" { "clang-cl" }
    default { $null }
}
if ($compilerExe -and -not (Get-Command $compilerExe -ErrorAction SilentlyContinue)) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) {
        Write-Error "No se encontro vswhere.exe: abre una Developer PowerShell de Visual Studio"
        exit 1
    }
    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    # While the Visual Studio Installer is modifying the installation, -latest returns nothing: -all still finds it
    if (-not $vsPath) {
        $vsPath = & $vswhere -all -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
    }
    $vcvars = Join-Path "$vsPath" "VC\Auxiliary\Build\vcvars64.bat"
    if (-not $vsPath -or -not (Test-Path $vcvars)) {
        Write-Error "No se encontro vcvars64.bat de Visual Studio"
        exit 1
    }
    # Runs vcvars64 in cmd and copies its environment variables into this session
    cmd /c "`"$vcvars`" >nul 2>&1 && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
    }
    if (-not (Get-Command $compilerExe -ErrorAction SilentlyContinue)) {
        Write-Error "$compilerExe no esta instalado en Visual Studio (clang-cl: componente 'Compilador de C++ Clang para Windows')"
        exit 1
    }
}

cmake --preset $preset
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

# Only the chosen target, so an error in the other one does not stop this one
cmake --build --preset $preset --target $target
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$exe = Join-Path $buildDir "$target.exe"
if (-not (Test-Path $exe)) {
    Write-Error "No se encontro el ejecutable: $exe"
    exit 1
}

# One json per execution, named like the logs: <dd-mm-YYYY-HHh-MMm-SSs>_[msvc_|clang_]<ecs>_benchmark.json
# The compiler goes before the ECS, so the names still end in _<ecs>_benchmark.json (the comparison script relies on it)
$resultsDir = Join-Path $root "benchmarks\results"
New-Item -ItemType Directory -Force -Path $resultsDir | Out-Null

$date = Get-Date -Format "dd-MM-yyyy-HH'h'-mm'm'-ss's'"
$prefix = if ($Compiler -eq "gcc") { $date } else { "${date}_$Compiler" }
$outFile = Join-Path $resultsDir "${prefix}_${Ecs}_benchmark.json"

Write-Host "`n--- Ejecutando $exe ---"
Write-Host "--- Resultados en $outFile ---`n"

# The CPU is hybrid: the same benchmark takes x1.7-2 longer on an E-core than on a P-core, and Windows
# decides where each process runs. A child process inherits the affinity of its parent, so pinning this
# process (now, after the build) pins the benchmark. The mask is also written to the context of the json.
$affinityText = if ($Affinity -ne 0) { "0x{0:X}" -f $Affinity } else { "none" }
if ($Affinity -ne 0) {
    [System.Diagnostics.Process]::GetCurrentProcess().ProcessorAffinity = [IntPtr]$Affinity
    Write-Host "--- Afinidad: $affinityText ---`n"
}

# Google Benchmark writes its header (date, CPU...) to stderr; it is not an error
$ErrorActionPreference = "Continue"

& $exe `
    --benchmark_out="$outFile" `
    --benchmark_out_format=json `
    --benchmark_repetitions=$Repetitions `
    --benchmark_report_aggregates_only=true `
    --benchmark_filter="$Filter" `
    --benchmark_context=affinity=$affinityText
exit $LASTEXITCODE
