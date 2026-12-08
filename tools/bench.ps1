# Breeze 基准脚本：启动 / 前端解析 / 原生码运行
#   用法： powershell -ExecutionPolicy Bypass -File .\tools\bench.ps1
#   产出： 控制台表格（最小耗时，取多次最小值为准）
param(
    [string]$Root = (Split-Path -Parent $PSScriptRoot),
    [int]$Runs = 3
)

$ErrorActionPreference = 'Stop'
$exe = Join-Path $Root 'breeze\breeze.exe'
$build = Join-Path $Root 'build'
New-Item -ItemType Directory -Force -Path $build | Out-Null

function Find-Tool([string]$name, [string]$fallback) {
    $c = (Get-Command $name -ErrorAction SilentlyContinue).Source
    if ($c) { return $c }
    if (Test-Path $fallback) { return $fallback }
    return $null
}

$gcc = Find-Tool 'gcc' 'C:\Program Files\RedPanda-Cpp\mingw64\bin\gcc.exe'
$gen = Join-Path $build 'gen_10k.bz'
$loopBz = Join-Path $Root 'examples\bench\bench_loop.bz'
$cSrc = Join-Path $Root 'examples\bench\bench_loop.c'
$cExe = Join-Path $build 'bench_loop.exe'

# ---------- 1) 生成 1 万行源码（前端吞吐基线） ----------
if (-not (Test-Path $gen)) {
    $sb = New-Object System.Text.StringBuilder
    [void]$sb.AppendLine('fn main() {')
    [void]$sb.AppendLine('    let acc = 0;')
    for ($i = 1; $i -le 2500; $i++) {
        [void]$sb.AppendLine("    let v$i = $i * 3 + 1;")
        [void]$sb.AppendLine("    acc = acc + v$i;")
        [void]$sb.AppendLine("    if (v$i % 7 == 0) { acc = acc + 1; }")
        [void]$sb.AppendLine("    while (acc > 100000) { acc = acc - 100000; }")
    }
    [void]$sb.AppendLine('    print(acc);')
    [void]$sb.AppendLine('}')
    [System.IO.File]::WriteAllText($gen, $sb.ToString(), (New-Object System.Text.UTF8Encoding($false)))
}

$genLines = (Get-Content $gen).Count

# ---------- 2) C 版本 ----------
if ($gcc -and (Test-Path $cSrc)) {
    & $gcc -O2 $cSrc -o $cExe 2>&1 | Out-Null
}

function Time-Cmd([string]$file, [string[]]$argList, [int]$runs) {
    $best = [double]::MaxValue
    for ($k = 0; $k -lt $runs; $k++) {
        $sw = [System.Diagnostics.Stopwatch]::StartNew()
        & $file @argList *> $null
        $sw.Stop()
        if ($sw.Elapsed.TotalMilliseconds -lt $best) { $best = $sw.Elapsed.TotalMilliseconds }
    }
    return $best
}

# ---------- 3) 启动开销 ----------
$startup = Time-Cmd $exe @('--version') 20

# ---------- 4) 前端解析（ast 输出丢弃） ----------
$parse = Time-Cmd $exe @('ast', $gen) $Runs

# ---------- 5) 原生码运行 ----------
$flame = Time-Cmd $exe @('flame', $loopBz) $Runs
$cTime = if ($gcc -and (Test-Path $cExe)) { Time-Cmd $cExe @() $Runs } else { $null }

# 解释器参考（慢，只跑一次）
$sw = [System.Diagnostics.Stopwatch]::StartNew()
& $exe eval $gen *> $null
$sw.Stop()
$evalMs = $sw.Elapsed.TotalMilliseconds

Write-Host ""
Write-Host "================ Breeze benchmark ================"
Write-Host ("startup (--version)        : {0,8:N1} ms" -f $startup)
Write-Host ("frontend parse {0,6} lines : {1,8:N1} ms  ({2:N0} lines/s)" -f `
        $genLines, $parse, ($genLines / [Math]::Max($parse / 1000.0, 0.0001)))
Write-Host ("reference interpreter      : {0,8:N1} ms  (same {1} lines)" -f $evalMs, $genLines)
if ($cTime) {
    Write-Host ("flame native loop          : {0,8:N1} ms" -f $flame)
    Write-Host ("gcc -O2 loop               : {0,8:N1} ms" -f $cTime)
    Write-Host ("flame / gcc                : {0,8:N2} x" -f ($flame / $cTime))
} else {
    Write-Host ("flame native loop          : {0,8:N1} ms  (gcc not found, no baseline)" -f $flame)
}
Write-Host "=================================================="
Write-Host ""
Write-Host ("workload: inner 65535 x outer 1000 = {0:N0} iterations, 6 instructions each" -f (65535 * 1000))
