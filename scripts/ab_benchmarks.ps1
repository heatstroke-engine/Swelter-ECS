param(
    # Benchmark executables to compare. The first one is the reference: the ratios are against it.
    # By default, the three chunk sizes of the bench preset (16, 32 and 64 KB).
    [string[]]$Executables = @(
        "build\bench\hsecs_benchmarks.exe",
        "build\bench\hsecs_benchmarks_32.exe",
        "build\bench\hsecs_benchmarks_64.exe"
    ),
    # Name of each executable in the table, in the same order
    [string[]]$Labels = @("16KB", "32KB", "64KB"),
    # Exact benchmark names (test/size)
    [string[]]$Tests = @(
        "BM_ITERATETWOCMPS/1000", "BM_ITERATETWOCMPS/1000000",
        "BM_ITERATETWOCMPSHALF/1000", "BM_ITERATETWOCMPSHALF/1000000",
        "BM_GAMESCENARIO/1000", "BM_GAMESCENARIO/1000000",
        "BM_CREATEWITH5CMPS/1000000", "BM_DESTROYENTITIES/1000000", "BM_ADDREMOVECMP/1000000"
    ),
    # Rounds: in each one, every test runs once with every executable, one after the other
    [int]$Rounds = 3,
    # Repetitions of each run (Google Benchmark); the median of them is taken
    [int]$Repetitions = 3,
    # Optional: CSV with the median of each test and executable
    [string]$Out = "",
    # Logical CPUs the benchmarks may run on (bit mask). 0 = no restriction.
    # By default 0x4 = logical CPU 2: a P-core of the i7-14700KF (logical CPUs 0-15 are the 8 P-cores with
    # Hyper-Threading, 16-27 the E-cores). CPU 0 is avoided because Windows sends it more interrupts.
    [long]$Affinity = 0x4
)

<#
    Interleaved A/B (or A/B/C...) comparison of benchmark executables.

    Why not just compare two full runs: in the structural tests, the result depends on the state that
    the previous tests leave in the same process (ChunkPool, heap), and two full runs of the same
    binary can differ up to x2, while the cv inside a run is < 2 % (D-01). Here:
    - each test runs in its own process, so no test depends on the ones before it;
    - the executables alternate inside each round, so a slow moment of the machine hits all of them
      and not only one;
    - each run gives the median of its repetitions, and the result is the median of the rounds;
    - every run is pinned to the same core (-Affinity). The i7-14700KF is hybrid: the same benchmark
      takes x1.7-2 longer on an E-core than on a P-core, and Windows decides where each process runs.
#>

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$inv = [System.Globalization.CultureInfo]::InvariantCulture

if ($Labels.Count -ne $Executables.Count) {
    Write-Error "Hace falta una etiqueta por ejecutable ($($Executables.Count))"
    exit 1
}
$exes = foreach ($e in $Executables) {
    $p = if ([System.IO.Path]::IsPathRooted($e)) { $e } else { Join-Path $root $e }
    if (-not (Test-Path $p)) {
        Write-Error "No se encontro el ejecutable: $p"
        exit 1
    }
    $p
}

# Time in ns of a run: median aggregate of the json written by Google Benchmark
$toNs = @{ "ns" = 1.0; "us" = 1e3; "ms" = 1e6; "s" = 1e9 }
$tmp = Join-Path ([System.IO.Path]::GetTempPath()) "ab_benchmarks_$PID.json"

function Invoke-Run([string]$exe, [string]$test) {
    # The / of the name is literal; the anchors stop BM_X/1000 from also matching BM_X/1000000
    $filter = "^" + [regex]::Escape($test) + "$"
    # Google Benchmark writes its header (date, CPU...) to stderr: with "Stop", PowerShell 5.1 would take it as an error
    $ErrorActionPreference = "Continue"
    & $exe "--benchmark_filter=$filter" "--benchmark_repetitions=$Repetitions" `
        "--benchmark_report_aggregates_only=true" "--benchmark_out=$tmp" "--benchmark_out_format=json" 2>$null | Out-Null
    $ErrorActionPreference = "Stop"
    if (-not (Test-Path $tmp)) { return $null }
    # Google Benchmark can write NaN/Infinity, which is not valid json
    $text = (Get-Content $tmp -Raw) -replace '\bNaN\b', 'null' -replace '-?Infinity', 'null'
    Remove-Item $tmp
    $runs = @(($text | ConvertFrom-Json).benchmarks)
    # With 1 repetition there are no aggregates: the only run is the result
    $median = $runs | Where-Object { $_.aggregate_name -eq "median" } | Select-Object -First 1
    if (-not $median) { $median = $runs | Where-Object { $_.run_type -eq "iteration" } | Select-Object -First 1 }
    if (-not $median) { return $null }
    return [double]$median.real_time * $toNs[$median.time_unit]
}

function Get-Median([double[]]$values) {
    $s = @($values | Sort-Object)
    if ($s.Count -eq 0) { return [double]::NaN }
    $m = [int][Math]::Floor($s.Count / 2)
    if ($s.Count % 2 -eq 1) { return $s[$m] }
    return ($s[$m - 1] + $s[$m]) / 2
}

function Format-Time([double]$ns) {
    if ([double]::IsNaN($ns)) { return "---" }
    if ($ns -ge 1e6) { return ($ns / 1e6).ToString("0.00", $inv) + " ms" }
    if ($ns -ge 1e3) { return ($ns / 1e3).ToString("0.00", $inv) + " us" }
    return $ns.ToString("0.0", $inv) + " ns"
}

# A child process inherits the affinity of its parent: pinning this process pins every benchmark
$self = [System.Diagnostics.Process]::GetCurrentProcess()
$oldAffinity = $self.ProcessorAffinity
if ($Affinity -ne 0) { $self.ProcessorAffinity = [IntPtr]$Affinity }

# results[test][executable index] = list of the time of each round
$results = @{}
foreach ($t in $Tests) { $results[$t] = @(foreach ($i in 0..($exes.Count - 1)) { , [System.Collections.Generic.List[double]]::new() }) }

$total = $Rounds * $Tests.Count * $exes.Count
$done = 0
foreach ($round in 1..$Rounds) {
    foreach ($t in $Tests) {
        for ($i = 0; $i -lt $exes.Count; $i++) {
            $done++
            Write-Progress -Activity "A/B de benchmarks" -Status "Ronda $round/$Rounds - $t - $($Labels[$i])" -PercentComplete (100 * $done / $total)
            $ns = Invoke-Run $exes[$i] $t
            if ($null -ne $ns) { $results[$t][$i].Add($ns) }
        }
    }
}
Write-Progress -Activity "A/B de benchmarks" -Completed
$self.ProcessorAffinity = $oldAffinity

# Table: median of the rounds of each executable, and its ratio against the first one
$pinned = if ($Affinity -ne 0) { "afinidad 0x{0:X}" -f $Affinity } else { "sin afinidad" }
"`nA/B intercalado: $Rounds rondas x $Repetitions repeticiones, mediana de las rondas, $pinned. Razon frente a $($Labels[0]).`n"
$header = "{0,-32}" -f "Test"
foreach ($l in $Labels) { $header += "{0,12}" -f $l }
for ($i = 1; $i -lt $Labels.Count; $i++) { $header += "{0,12}" -f "$($Labels[$i])/$($Labels[0])" }
$header
"-" * $header.Length

$csv = @()
foreach ($t in $Tests) {
    $medians = @(for ($i = 0; $i -lt $exes.Count; $i++) { Get-Median $results[$t][$i].ToArray() })
    $line = "{0,-32}" -f $t
    foreach ($m in $medians) { $line += "{0,12}" -f (Format-Time $m) }
    for ($i = 1; $i -lt $medians.Count; $i++) { $line += "{0,12}" -f ($medians[$i] / $medians[0]).ToString("0.00", $inv) }
    $line

    $row = [ordered]@{ test = $t }
    for ($i = 0; $i -lt $exes.Count; $i++) {
        $row[$Labels[$i]] = $medians[$i].ToString("R", $inv)
        $row["$($Labels[$i])_rounds"] = ($results[$t][$i] | ForEach-Object { $_.ToString("R", $inv) }) -join " "
    }
    $csv += [pscustomobject]$row
}

if ($Out -ne "") {
    $csv | Export-Csv -Path $Out -NoTypeInformation -Encoding UTF8
    "`nCSV en $Out"
}
