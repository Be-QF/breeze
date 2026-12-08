# Breeze 全量测试：一条命令跑完五套
#   用法： powershell -ExecutionPolicy Bypass -File .\tests\run_all.ps1
#   退出码：0 全部通过 / 1 有失败
param(
    [string]$Root = (Split-Path -Parent $PSScriptRoot)
)

$ErrorActionPreference = 'Stop'
$exe = Join-Path $Root 'breeze\breeze.exe'
if (-not (Test-Path $exe)) { Write-Error "找不到 breeze.exe，请先运行 .\build.ps1"; exit 1 }

Write-Host ("breeze : " + (& $exe --version))
Write-Host ""

$failed = 0
$suites = @('test_lang', 'test_jit', 'test_build', 'test_flame', 'test_bootstrap')
foreach ($t in $suites) {
    $script = Join-Path $Root "tests\$t.ps1"
    $out = & powershell -ExecutionPolicy Bypass -File $script 2>&1
    $last = ($out | Select-Object -Last 1)
    $ok = ($last -match 'FAIL=0') -or ($last -match '^\s*PASS')
    Write-Host ("{0,-16} {1}" -f $t, $last)
    if (-not $ok) { $failed++ }
}

Write-Host ""
if ($failed -eq 0) {
    Write-Host "ALL GREEN" -ForegroundColor Green
    exit 0
}
Write-Host ("FAILED SUITES: " + $failed) -ForegroundColor Red
exit 1
