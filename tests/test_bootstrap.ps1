# Breeze 自举验证：stage-1（Breeze 写的编译器处理 Breeze 源码）
#   用法： powershell -ExecutionPolicy Bypass -File .\tests\test_bootstrap.ps1
#         加 -Update 重建 golden
param(
    [string]$Root = (Split-Path -Parent $PSScriptRoot),
    [switch]$Update
)

$ErrorActionPreference = 'Stop'
$exe = Join-Path $Root 'breeze\breeze.exe'
$src = Join-Path $Root 'examples\lang\bootstrap\mini_eval.bz'
$golden = Join-Path $Root 'examples\lang\bootstrap\mini_eval.expected'

if (-not (Test-Path $exe)) { Write-Error "找不到 breeze.exe：$exe"; exit 1 }
if (-not (Test-Path $src)) { Write-Error "找不到 mini_eval.bz：$src"; exit 1 }

function Norm([string]$s) { return (($s -replace "`r`n", "`n") -replace "`r", "`n").TrimEnd("`n") }

$raw = & cmd /c "`"$exe`" eval `"$src`" < nul 2>&1" | Out-String
$code = $LASTEXITCODE
$out = Norm $raw

if ($code -ne 0) {
    Write-Host ("FAIL  mini_eval.bz exit={0}" -f $code)
    Write-Host ("      {0}" -f ($out -replace "`n", ' | '))
    exit 1
}

if (-not (Test-Path $golden)) {
    if ($Update) {
        [System.IO.File]::WriteAllText($golden, ($out + "`n"), (New-Object System.Text.UTF8Encoding($false)))
        Write-Host "NEW   golden written"
        exit 0
    }
    Write-Host "SKIP  no golden (run with -Update to create)"
    exit 0
}

$expect = Norm ([System.IO.File]::ReadAllText($golden))
if ($out -eq $expect) {
    Write-Host "PASS  bootstrap stage-1 (Breeze front-end written in Breeze)"
    exit 0
}

Write-Host "FAIL  bootstrap stage-1"
Write-Host ("      expect: <{0}>" -f ($expect -replace "`n", '\n'))
Write-Host ("      actual: <{0}>" -f ($out -replace "`n", '\n'))
exit 1
