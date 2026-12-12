param(
    # Google Benchmark json of Swelter (run with --benchmark_repetitions and aggregates)
    [Parameter(Mandatory = $true)]
    [Alias("HsJson")]
    [string]$SwelterJson,
    # Google Benchmark json of EnTT, same tests and sizes
    [Parameter(Mandatory = $true)]
    [string]$EnttJson,
    # Optional: Google Benchmark json of the dummy ECS (phase 1). With it, the report has three columns
    [string]$DummyJson = "",
    # Output .tex. By default, benchmarks/results/<date of the EnTT json>_comparison.tex
    [string]$Out = ""
)

$ErrorActionPreference = "Stop"
$inv = [System.Globalization.CultureInfo]::InvariantCulture

if ($Out -eq "") {
    $name = (Split-Path -Leaf $EnttJson) -replace '_entt_benchmark\.json$', '_comparison.tex'
    $Out = Join-Path (Split-Path -Parent $EnttJson) $name
}

# Description of each test in the three ECS.
# Dummy: a registered system keeps a cache of entities. Swelter: a system is a query that caches archetypes.
# EnTT: a system is an owning group. A tag is an empty component in the three.
$descriptions = @{
    "BM_CREATEENTITES"         = "Crear N entidades vacías en un mundo vacío. La construcción del mundo no se mide."
    "BM_CREATE1CMP"            = "Añadir 1 componente (\texttt{CPhysics}) a N entidades vacías."
    "BM_CREATE3CMPS"           = "Añadir 3 componentes (\texttt{CPhysics}, \texttt{CRender}, \texttt{CTransform}) a N entidades vacías. En Swelter es un solo \texttt{add}: una sola mudanza de arquetipo."
    "BM_CREATE5CMPS"           = "Añadir 5 componentes (\texttt{CPhysics}, \texttt{CRender}, \texttt{CTransform}, \texttt{CGeneric<0>}, \texttt{CGeneric<1>}) a N entidades vacías. En Swelter es un solo \texttt{add}."
    "BM_ERASEENTITYW1CMP"      = "Destruir N entidades con 1 componente. Sin sistemas registrados."
    "BM_ERASEENTITYW3CMPS"     = "Destruir N entidades con 3 componentes. Sin sistemas registrados."
    "BM_ERASEENTITYW5CMPS"     = "Destruir N entidades con 5 componentes. Sin sistemas registrados."
    "BM_ERASECMP"              = "Quitar 1 componente (\texttt{CPhysics}) a N entidades. Sin sistemas registrados."
    "BM_ERASECMPS"             = "Quitar 2 componentes (\texttt{CPhysics}, \texttt{CTransform}) a N entidades. Sin sistemas registrados. En Swelter es un solo \texttt{remove}."
    "BM_DESTROYENTITIES"       = "Destruir N entidades vacías. Sin sistemas registrados."
    "BM_GETCMP"                = "Acceder y escribir \texttt{CPhysics} de N entidades por su identificador, en orden de creación."
    "BM_ITERATESINGLECMP"      = "\texttt{RenderSystem} (1 componente) sobre N entidades que cumplen su firma."
    "BM_ITERATETWOCMPS"        = "\texttt{PhysicsSystem} (2 componentes) sobre N entidades que cumplen su firma."
    "BM_ITERATETWOCMPSHALF"    = "\texttt{PhysicsSystem} sobre N entidades de las que solo la mitad cumple su firma. En Swelter las que la cumplen están en su propio arquetipo, así que la iteración sigue siendo contigua."
    "BM_ADDREMOVECMP"          = "Añadir y quitar \texttt{CHealth} a N entidades con sistemas registrados, sin que cambie ninguna caché del dummy ni ningún group."
    "BM_ADDREMOVECMPCACHED"    = "Añadir y quitar \texttt{CHealth} a N entidades: cada una entra y sale de la caché del dummy y del group de EnTT de \texttt{HealthSystem}. Las queries de Swelter guardan arquetipos, así que no se tocan."
    "BM_REGISTERSYSTEM"        = "Registrar \texttt{PhysicsSystem} con N entidades ya creadas que cumplen su firma. En el dummy, llenar su caché; en EnTT, crear su group; en Swelter, crear su query, que cuesta O(arquetipos) y no depende de N."
    "BM_DESTROYENTITIESCACHED" = "Destruir N entidades que están en las cachés del dummy y en los groups de EnTT de \texttt{PhysicsSystem} y \texttt{HealthSystem}. Las queries de Swelter no se tocan."
    "BM_GAMESCENARIO"          = "Un frame con \texttt{PhysicsSystem}, \texttt{HealthSystem} y \texttt{RenderSystem} sobre un mundo heterogéneo: 50\,\% unidades, 30\,\% decorado y 20\,\% proyectiles."
    "BM_CREATEWITH3CMPS"       = "Crear N entidades con 3 componentes (\texttt{CPhysics}, \texttt{CRender}, \texttt{CTransform}). En Swelter, una sola llamada que crea la entidad directamente en su arquetipo final; en EnTT, \texttt{create} y un \texttt{emplace} por componente."
    "BM_CREATEWITH5CMPS"       = "Igual que \texttt{CREATEWITH3CMPS} con 5 componentes (añade \texttt{CGeneric<0>} y \texttt{CGeneric<1>})."
}

# Description of each Swelter-only variant, compared with its base test (the name without the suffix)
$variantSuffixes = @("_CHUNK", "_SCHEDULE")
$variantDescriptions = @{
    "_CHUNK"    = "El mismo test con \texttt{eachChunk} y un bucle escrito a mano sobre los spans de cada chunk, en lugar de \texttt{each}. La diferencia es el coste de \texttt{each}."
    "_SCHEDULE" = "El mismo frame ejecutado por un \texttt{Schedule}: una llamada virtual por sistema y la aplicación de su command buffer (vacío). La diferencia es el coste del \texttt{Schedule}."
}

function Escape-Latex([string]$s) { return $s.Replace('\', '\textbackslash{}').Replace('_', '\_').Replace('%', '\%').Replace('&', '\&').Replace('#', '\#') }

# Time in ns -> the most readable unit
function Format-Time([double]$ns) {
    if ($ns -ge 1e9) { return ($ns / 1e9).ToString("0.000", $inv) + " s" }
    if ($ns -ge 1e6) { return ($ns / 1e6).ToString("0.000", $inv) + " ms" }
    if ($ns -ge 1e3) { return ($ns / 1e3).ToString("0.000", $inv) + " \textmu s" }
    return $ns.ToString("0.0", $inv) + " ns"
}

function Format-Cv([double]$cv) { return ($cv * 100).ToString("0.0", $inv) + "\,\%" }

# Ratio t_Swelter / t_other -> "x2.35" (greater than 1: Swelter is slower)
function Format-Ratio([double]$r) {
    if ($r -lt 0.01) { return '$\times$' + $r.ToString("0.0e0", $inv) }
    if ($r -ge 100) { return '$\times$' + $r.ToString("0", $inv) }
    if ($r -ge 10) { return '$\times$' + $r.ToString("0.0", $inv) }
    return '$\times$' + $r.ToString("0.00", $inv)
}

function Bold-If([string]$s, [bool]$cond) { if ($cond) { return '\textbf{' + $s + '}' } return $s }

function Num([double]$x) { return $x.ToString("G6", $inv) }

$unitToNs = @{ "ns" = 1.0; "us" = 1e3; "ms" = 1e6; "s" = 1e9 }

# json -> @{ "test/entities" = run } with the aggregates in ns
function Load-Runs([string]$path) {
    # Google Benchmark writes NaN and Infinity (e.g. items_per_second when cpu_time is 0), which are not valid json
    $raw = (Get-Content $path -Raw -Encoding UTF8) -replace ':\s*-?(NaN|Infinity)\b', ': null'
    $data = $raw | ConvertFrom-Json
    $runs = @{}
    foreach ($b in $data.benchmarks) {
        if ($b.run_type -ne "aggregate") { continue }
        if (-not $runs.ContainsKey($b.run_name)) {
            $parts = $b.run_name.Split('/')
            $runs[$b.run_name] = [ordered]@{
                family   = [int]$b.family_index
                test     = $parts[0]
                entities = [long]$parts[1]
                reps     = $b.repetitions
            }
        }
        $k = $unitToNs[$b.time_unit]
        switch ($b.aggregate_name) {
            "mean"   { $runs[$b.run_name].mean = [double]$b.real_time * $k; $runs[$b.run_name].ips = [double]$b.items_per_second }
            "median" { $runs[$b.run_name].median = [double]$b.real_time * $k }
            "stddev" { $runs[$b.run_name].stddev = [double]$b.real_time * $k }
            "cv"     { $runs[$b.run_name].cv = [double]$b.real_time }
        }
    }
    return @{ context = $data.context; runs = $runs }
}

$sw = Load-Runs $SwelterJson
$en = Load-Runs $EnttJson
$hasDummy = $DummyJson -ne ""
$du = if ($hasDummy) { Load-Runs $DummyJson } else { $null }

function Get-Rows($runs, [string]$test) { return @($runs.Values | Where-Object { $_.test -eq $test } | Sort-Object { $_.entities }) }
function Get-Run($runs, [string]$test, [long]$n) { return $runs["$test/$n"] }
function Has-Test($runs, [string]$test) { return @($runs.Values | Where-Object { $_.test -eq $test }).Count -gt 0 }

# Tests in the order of the Swelter executable
$swTests = @($sw.runs.Values | Sort-Object { $_.family } | ForEach-Object { $_.test } | Select-Object -Unique)

# Compared tests: the ones that exist in Swelter and EnTT
$tests = @($swTests | Where-Object { Has-Test $en.runs $_ })

# Swelter-only variants whose base test exists: @{ test; base; suffix }
$variants = foreach ($t in $swTests) {
    foreach ($s in $variantSuffixes) {
        if ($t.EndsWith($s)) {
            $base = $t.Substring(0, $t.Length - $s.Length)
            if (Has-Test $sw.runs $base) { [pscustomobject]@{ test = $t; base = $base; suffix = $s } }
        }
    }
}
$variants = @($variants)

# Largest size measured by Swelter and EnTT for each test, used in the summary.
# The dummy is shown at that same size, or as missing: a missing dummy result is a result too.
$summary = foreach ($t in $tests) {
    $common = @(Get-Rows $sw.runs $t | Where-Object { $en.runs.ContainsKey("$t/$($_.entities)") })
    if ($common.Count -eq 0) { continue }
    $n = $common[-1].entities
    $s = Get-Run $sw.runs $t $n
    $e = Get-Run $en.runs $t $n
    $d = if ($hasDummy) { Get-Run $du.runs $t $n } else { $null }
    [pscustomobject]@{
        test       = $t
        n          = $n
        sw         = $s.mean
        entt       = $e.mean
        dummy      = $(if ($d) { $d.mean } else { $null })
        dummyTest  = $(if ($hasDummy) { Has-Test $du.runs $t } else { $false })
        ratio      = $s.mean / $e.mean
        ratioDummy = $(if ($d) { $s.mean / $d.mean } else { $null })
    }
}
$summary = @($summary)
$swWins = @($summary | Where-Object { $_.ratio -lt 1 }).Count
$enWins = @($summary | Where-Object { $_.ratio -ge 1 }).Count
$withDummy = @($summary | Where-Object { $null -ne $_.ratioDummy })
$swWinsDummy = @($withDummy | Where-Object { $_.ratioDummy -lt 1 }).Count
$missingDummy = @($summary | Where-Object { $_.dummyTest -and $null -eq $_.dummy })

function Format-Entities([long]$n) { return $n.ToString("N0", $inv).Replace(",", "\,") }
function Short-Name([string]$t) { return $t -replace '^BM_', '' }

function Context-Compiler($ctx) { if ($ctx.compiler) { return Escape-Latex $ctx.compiler } return 'no registrado' }
function Context-Date($ctx) { return ([datetime]$ctx.date).ToString("dd/MM/yyyy HH:mm", $inv) }
function Context-Reps($data) { return ($data.runs.Values | Select-Object -First 1).reps }

$sb = New-Object System.Text.StringBuilder
function L([string]$s = "") { [void]$sb.AppendLine($s) }

L '\documentclass[11pt,a4paper]{article}'
L '\usepackage[utf8]{inputenc}'
L '\usepackage[T1]{fontenc}'
L '\usepackage[spanish,es-nodecimaldot]{babel}'
L '\usepackage[margin=2.2cm]{geometry}'
L '\usepackage{booktabs}'
L '\usepackage{adjustbox}'
L '\usepackage{textcomp}'
L '\usepackage{float}'
L '\usepackage{pgfplots}'
L '\usepgfplotslibrary{groupplots}'
L '\pgfplotsset{compat=1.18}'
L ''
L '% Same color for each ECS in every chart'
L '\definecolor{swcolor}{RGB}{214,96,26}'
L '\definecolor{enttcolor}{RGB}{38,110,180}'
L '\definecolor{dummycolor}{RGB}{120,120,120}'
L ''
if ($hasDummy) {
    L '\title{Swelter frente al ECS dummy y EnTT\\Comparativa de los benchmarks}'
} else {
    L '\title{Swelter frente a EnTT\\Comparativa de los benchmarks}'
}
L ('\date{' + (Get-Date).ToString("dd/MM/yyyy", $inv) + '}')
L '\author{}'
L ''
L '\begin{document}'
L '\maketitle'
L '\sloppy % long \texttt{} names can break lines'
L ''

# --- Environment
$ctx = $sw.context
$cpuGHz = ([double]$ctx.mhz_per_cpu / 1000).ToString("0.00", $inv)
$cacheLines = ($ctx.caches | ForEach-Object {
    $size = if ($_.size -ge 1MB) { "{0} MiB" -f ($_.size / 1MB) } else { "{0} KiB" -f ($_.size / 1KB) }
    "L$($_.level) $($_.type): $size"
}) -join ", "

L '\section*{Entorno}'
L '\begin{itemize}'
L "  \item CPU: $($ctx.num_cpus) hilos lógicos a $cpuGHz~GHz."
L "  \item Cachés: $cacheLines."
L "  \item Google Benchmark $($ctx.library_version), compilado en $($ctx.library_build_type). Los ejecutables se compilan en release con las mismas opciones y el runtime de C++ enlazado de forma estática."
if ($hasDummy) {
    L "  \item ECS dummy: ejecución del $(Context-Date $du.context), $(Context-Reps $du) repeticiones por test, compilador $(Context-Compiler $du.context)."
}
L "  \item Swelter: ejecución del $(Context-Date $sw.context), $(Context-Reps $sw) repeticiones por test, compilador $(Context-Compiler $sw.context)."
L "  \item EnTT v4.0.0: ejecución del $(Context-Date $en.context), $(Context-Reps $en) repeticiones por test, compilador $(Context-Compiler $en.context)."
L '  \item Todos los tiempos son la media del tiempo real de las repeticiones. El CV es el coeficiente de variación (desviación típica / media).'
L '\end{itemize}'
L ''

# --- Methodology
L '\section*{Cómo se comparan}'
L 'Los ejecutables tienen los mismos tests, con los mismos nombres, componentes, tamaños y preparación del mundo. Las equivalencias son:'
L '\begin{itemize}'
L '  \item Un \emph{tag} es un componente vacío. En Swelter forma parte del arquetipo, pero no ocupa columna.'
if ($hasDummy) {
    L '  \item En el ECS dummy, un sistema registrado guarda una caché con las \emph{entidades} que cumplen su firma y la actualiza en cada cambio estructural.'
}
L '  \item En Swelter, registrar un sistema es crear su query, que guarda los \emph{arquetipos} que cumplen su firma. Los cambios estructurales no la tocan: se entera de los arquetipos nuevos la siguiente vez que itera.'
L '  \item En EnTT, lo equivalente a un sistema registrado es un \emph{owning group}: registrar un sistema es crear su group, y su \texttt{update} recorre ese group. Además, los tests de iteración se miden también con \emph{views} (sufijo \texttt{\_VIEW}), que no guardan nada y son la forma habitual de iterar en EnTT.'
L '  \item El pool de chunks de Swelter es global: cuando un test reconstruye el mundo, sus chunks vuelven al pool y el siguiente mundo los reutiliza. EnTT libera y vuelve a pedir su memoria con cada registro.'
L '\end{itemize}'
if ($hasDummy) {
    L 'Las columnas \textbf{Sw/Dummy} y \textbf{Sw/EnTT} son el tiempo de Swelter dividido entre el del otro ECS: menor que 1 significa que Swelter es más rápido, y mayor que 1 que es más lento ese número de veces. En cada fila aparece en negrita el tiempo del más rápido.'
} else {
    L 'La columna \textbf{Sw/EnTT} es el tiempo de Swelter dividido entre el de EnTT: menor que 1 significa que Swelter es más rápido, y mayor que 1 que es más lento ese número de veces. En cada fila aparece en negrita el tiempo del más rápido.'
}
L ''

# --- Summary
L '\section*{Resumen}'
$sentence = "Comparación con el mayor tamaño medido por Swelter y EnTT. Frente a EnTT, Swelter es más rápido en $swWins de $($summary.Count) tests y EnTT en $enWins."
if ($hasDummy) { $sentence += " Frente al dummy, Swelter es más rápido en $swWinsDummy de los $($withDummy.Count) tests que el dummy tiene con ese tamaño." }
L $sentence
L '\begin{table}[H]'
L '\centering'
L '\small'
if ($hasDummy) {
    L '\begin{tabular}{lrrrrrr}'
    L '\toprule'
    L 'Test & Entidades & Dummy & Swelter & EnTT & Sw/Dummy & Sw/EnTT \\'
} else {
    L '\begin{tabular}{lrrrr}'
    L '\toprule'
    L 'Test & Entidades & Swelter & EnTT & Sw/EnTT \\'
}
L '\midrule'
foreach ($s in $summary) {
    $times = @($s.sw, $s.entt, $s.dummy) | Where-Object { $null -ne $_ }
    $best = ($times | Measure-Object -Minimum).Minimum
    # Parentheses around each cell: in PowerShell the comma binds tighter than +
    $cells = @(('\texttt{' + (Escape-Latex (Short-Name $s.test)) + '}'), (Format-Entities $s.n))
    if ($hasDummy) {
        if ($null -ne $s.dummy) { $cells += Bold-If (Format-Time $s.dummy) ($s.dummy -eq $best) }
        elseif ($s.dummyTest) { $cells += '---$^{*}$' }
        else { $cells += '---' }
    }
    $cells += Bold-If (Format-Time $s.sw) ($s.sw -eq $best)
    $cells += Bold-If (Format-Time $s.entt) ($s.entt -eq $best)
    if ($hasDummy) { $cells += $(if ($null -ne $s.ratioDummy) { Format-Ratio $s.ratioDummy } else { '---' }) }
    $cells += Format-Ratio $s.ratio
    L (($cells -join ' & ') + ' \\')
}
L '\bottomrule'
L '\end{tabular}'
L '\end{table}'
if ($missingDummy.Count -gt 0) {
    L '\noindent{\small $^{*}$ El dummy no tiene resultado con ese tamaño: el test tiene coste cuadrático y no termina en un tiempo razonable.}'
}
L ''

# --- Charts
L '\section*{Gráficos}'
L '\subsection*{Relación de tiempos}'
if ($hasDummy) {
    L 'Cada barra es el tiempo de Swelter dividido entre el del dummy (gris) o el de EnTT (azul), con el mayor tamaño común, en escala logarítmica. Las barras a la derecha de la línea son tests en los que Swelter es más lento; las de la izquierda, tests en los que es más rápido.'
} else {
    L 'Cada barra es Sw/EnTT con el mayor tamaño común, en escala logarítmica. Las barras a la derecha de la línea son tests en los que Swelter es más lento; las de la izquierda, tests en los que es más rápido.'
}
$barsPerTest = if ($hasDummy) { 2 } else { 1 }
L '\begin{figure}[H]'
L '\centering'
L '\begin{tikzpicture}'
L '\begin{axis}['
L '  xbar, xmode=log, log origin=0, log basis x=10,'
L "  width=0.85\textwidth, height=$((0.45 + 0.3 * $barsPerTest) * $summary.Count + 1.5)cm,"
L "  bar width=$(if ($hasDummy) { '5pt' } else { '7pt' }), y dir=reverse,"
L "  ytick={0,...,$($summary.Count - 1)},"
L ('  yticklabels={' + (($summary | ForEach-Object { '\texttt{' + (Escape-Latex (Short-Name $_.test)) + '}' }) -join ',') + '},')
L '  yticklabel style={font=\scriptsize},'
L '  xlabel={Tiempo de Swelter / tiempo del otro ECS (escala logarítmica)},'
L '  xmajorgrids, grid style={gray!25},'
L '  enlarge y limits=0.03,'
L '  nodes near coords={\pgfmathprintnumber[fixed,precision=2]{\pgfplotspointmeta}},'
L '  point meta=rawx, nodes near coords style={font=\tiny},'
if ($hasDummy) { L '  legend style={font=\small, at={(0.98,0.02)}, anchor=south east},' }
L ']'
if ($hasDummy) {
    L '\addplot[fill=dummycolor!60, draw=dummycolor] coordinates {'
    $i = 0
    foreach ($s in $summary) { if ($null -ne $s.ratioDummy) { L "  ($(Num $s.ratioDummy),$i)" }; $i++ }
    L '};'
    L '\addlegendentry{Sw/Dummy}'
}
L '\addplot[fill=enttcolor!60, draw=enttcolor] coordinates {'
$i = 0
foreach ($s in $summary) { L "  ($(Num $s.ratio),$i)"; $i++ }
L '};'
if ($hasDummy) { L '\addlegendentry{Sw/EnTT}' }
L ('\draw[black, thick] (axis cs:1,-1) -- (axis cs:1,' + $summary.Count + ');')
L '\end{axis}'
L '\end{tikzpicture}'
L '\end{figure}'
L ''

L '\subsection*{Tiempo por test}'
L 'Un gráfico por test, con el mayor tamaño medido por Swelter y EnTT (el mismo que en el resumen). Cada barra es el tiempo medio de un ECS, en escala lineal y en la unidad más legible para ese test; encima de cada barra aparece su valor. Si el dummy no tiene resultado con ese tamaño, su barra no aparece.'
L ''

# Unit for a chart: the most readable one for its largest time
function Time-Unit([double]$maxNs) {
    if ($maxNs -ge 1e9) { return @{ div = 1e9; name = 's' } }
    if ($maxNs -ge 1e6) { return @{ div = 1e6; name = 'ms' } }
    if ($maxNs -ge 1e3) { return @{ div = 1e3; name = '\textmu s' } }
    return @{ div = 1.0; name = 'ns' }
}

# One bar per ECS, each with its own color: one \addplot per ECS on its own x coordinate
function Add-Bar([string]$x, [string]$color, $ns, $unit) {
    if ($null -eq $ns) { return }
    # The label is the time in its own unit: a bar far below the unit of the chart would read "0"
    $y = ($ns / $unit.div).ToString("0.##########", $inv)
    L "\addplot[fill=$color!70, draw=$color] coordinates {($x,$y) [$(Format-Time $ns)]};"
}

$ecsNames = if ($hasDummy) { 'EnTT,Swelter,Dummy' } else { 'EnTT,Swelter' }

# Two charts per row
for ($i = 0; $i -lt $summary.Count; $i += 2) {
    $pair = @($summary[$i..([Math]::Min($i + 1, $summary.Count - 1))])
    L '\begin{figure}[H]'
    L '\centering'
    L '\begin{tikzpicture}'
    L '\begin{groupplot}['
    L "  group style={group size=$($pair.Count) by 1, horizontal sep=1.8cm},"
    L '  width=0.45\textwidth, height=5.2cm,'
    L "  ybar, /pgf/bar shift=0pt, /pgf/bar width=18pt, symbolic x coords={$ecsNames}, xtick={$ecsNames},"
    L '  ymin=0, enlarge x limits=0.3, enlarge y limits={upper, value=0.18},'
    L '  point meta=explicit symbolic, nodes near coords, nodes near coords style={font=\tiny},'
    L '  scaled y ticks=false, yticklabel style={/pgf/number format/fixed},'
    L '  title style={font=\small}, tick label style={font=\scriptsize}, label style={font=\scriptsize},'
    L '  ymajorgrids, grid style={gray!25},'
    L ']'
    foreach ($s in $pair) {
        $unit = Time-Unit (@($s.entt, $s.sw, $s.dummy) | Where-Object { $null -ne $_ } | Measure-Object -Maximum).Maximum
        L "\nextgroupplot[title={\texttt{$(Escape-Latex (Short-Name $s.test))} ($(Format-Entities $s.n) entidades)}, ylabel={Tiempo ($($unit.name))}]"
        Add-Bar 'EnTT' 'enttcolor' $s.entt $unit
        Add-Bar 'Swelter' 'swcolor' $s.sw $unit
        if ($hasDummy) {
            Add-Bar 'Dummy' 'dummycolor' $s.dummy $unit
            if ($null -eq $s.dummy) { L '\node[font=\tiny, anchor=south] at (axis cs:Dummy,0) {sin dato};' }
        }
    }
    L '\end{groupplot}'
    L '\end{tikzpicture}'
    L '\end{figure}'
}
L ''

# --- Detailed tables
# Each block of columns: an ECS (and suffix of the test name) with its mean and CV, and Sw/ECS for the others
L '\section*{Resultados detallados}'
foreach ($t in $tests) {
    $blocks = @()
    if ($hasDummy -and (Has-Test $du.runs $t)) { $blocks += [pscustomobject]@{ name = 'Dummy'; runs = $du.runs; test = $t; ratio = 'Sw/Dummy' } }
    $blocks += [pscustomobject]@{ name = 'Swelter'; runs = $sw.runs; test = $t; ratio = $null }
    $blocks += [pscustomobject]@{ name = $(if (Has-Test $en.runs "${t}_VIEW") { 'EnTT (group)' } else { 'EnTT' }); runs = $en.runs; test = $t; ratio = 'Sw/EnTT' }
    if (Has-Test $en.runs "${t}_VIEW") { $blocks += [pscustomobject]@{ name = 'EnTT (view)'; runs = $en.runs; test = "${t}_VIEW"; ratio = 'Sw/view' } }

    $widths = @($blocks | ForEach-Object { if ($_.ratio) { 3 } else { 2 } })
    $total = ($widths | Measure-Object -Sum).Sum

    L ''
    L ('\subsection*{\texttt{' + (Escape-Latex $t) + '}}')
    if ($descriptions.ContainsKey($t)) { L $descriptions[$t] }
    L '\begin{table}[H]'
    L '\centering'
    L $(if ($blocks.Count -ge 4) { '\footnotesize' } else { '\small' })
    L ('\begin{tabular}{' + ('r' * ($total + 1)) + '}')
    L '\toprule'
    $header = ''
    $rules = ''
    $col = 2
    for ($b = 0; $b -lt $blocks.Count; $b++) {
        $header += ' & \multicolumn{' + $widths[$b] + '}{c}{' + $blocks[$b].name + '}'
        $rules += '\cmidrule(lr){' + $col + '-' + ($col + $widths[$b] - 1) + '}'
        $col += $widths[$b]
    }
    L ($header + ' \\')
    L $rules
    $sub = 'Entidades'
    foreach ($bl in $blocks) { $sub += ' & Media & CV'; if ($bl.ratio) { $sub += ' & ' + $bl.ratio } }
    L ($sub + ' \\')
    L '\midrule'
    # All sizes measured by any of them; "---" where one has no result
    $sizes = @($blocks | ForEach-Object { Get-Rows $_.runs $_.test } | ForEach-Object { $_.entities } | Sort-Object -Unique)
    foreach ($n in $sizes) {
        $s = Get-Run $sw.runs $t $n
        $rs = @($blocks | ForEach-Object { Get-Run $_.runs $_.test $n })
        $times = @($rs | Where-Object { $_ } | ForEach-Object { $_.mean })
        $best = ($times | Measure-Object -Minimum).Minimum

        $cells = @(Format-Entities $n)
        for ($b = 0; $b -lt $blocks.Count; $b++) {
            $r = $rs[$b]
            if ($r) {
                $cells += Bold-If (Format-Time $r.mean) ($r.mean -eq $best -and $times.Count -gt 1)
                $cells += Format-Cv $r.cv
                if ($blocks[$b].ratio) { $cells += $(if ($s) { Format-Ratio ($s.mean / $r.mean) } else { '---' }) }
            } else {
                $cells += '---', '---'
                if ($blocks[$b].ratio) { $cells += '---' }
            }
        }
        L (($cells -join ' & ') + ' \\')
    }
    L '\bottomrule'
    L '\end{tabular}'
    L '\end{table}'
}

# --- Swelter-only variants, compared with their base test
if ($variants.Count -gt 0) {
    L ''
    L '\section*{Variantes de Swelter}'
    L 'Tests que solo existen en Swelter. Cada uno se compara con su test base, el mismo nombre sin el sufijo: mismo mundo y mismo trabajo por entidad. La columna \textbf{Var/Base} es el tiempo de la variante dividido entre el del test base.'
    foreach ($v in $variants) {
        L ''
        L ('\subsection*{\texttt{' + (Escape-Latex $v.test) + '}}')
        L $variantDescriptions[$v.suffix]
        L '\begin{table}[H]'
        L '\centering'
        L '\small'
        L '\begin{tabular}{rrrrrr}'
        L '\toprule'
        L (' & \multicolumn{2}{c}{\texttt{' + (Escape-Latex (Short-Name $v.base)) + '}} & \multicolumn{3}{c}{\texttt{' + (Escape-Latex (Short-Name $v.test)) + '}} \\')
        L '\cmidrule(lr){2-3}\cmidrule(lr){4-6}'
        L 'Entidades & Media & CV & Media & CV & Var/Base \\'
        L '\midrule'
        foreach ($r in (Get-Rows $sw.runs $v.test)) {
            $b = Get-Run $sw.runs $v.base $r.entities
            $cells = @(Format-Entities $r.entities)
            if ($b) {
                $cells += Bold-If (Format-Time $b.mean) ($b.mean -le $r.mean)
                $cells += Format-Cv $b.cv
            } else {
                $cells += '---', '---'
            }
            $cells += Bold-If (Format-Time $r.mean) ($b -and $r.mean -lt $b.mean)
            $cells += Format-Cv $r.cv
            $cells += $(if ($b) { Format-Ratio ($r.mean / $b.mean) } else { '---' })
            L (($cells -join ' & ') + ' \\')
        }
        L '\bottomrule'
        L '\end{tabular}'
        L '\end{table}'
    }
}

L ''
L '\end{document}'

# Every table is shrunk to the width of the page only if it does not fit (the ones with many blocks of columns)
$tex = $sb.ToString().Replace('\begin{tabular}', "\begin{adjustbox}{max width=\textwidth}`r`n\begin{tabular}").Replace('\end{tabular}', "\end{tabular}`r`n\end{adjustbox}")

[System.IO.File]::WriteAllText((Resolve-Path -LiteralPath (Split-Path -Parent $Out)).Path + "\" + (Split-Path -Leaf $Out), $tex, (New-Object System.Text.UTF8Encoding($false)))
Write-Host "LaTeX generado en $Out"
