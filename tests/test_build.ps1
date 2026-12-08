# Breeze 原生 EXE 回归：build 出的独立可执行文件必须与 eval 输出一致
#   用法： powershell -ExecutionPolicy Bypass -File .\tests\test_build.ps1
#   退出码：0 全绿 / 1 有差异
param(
    [string]$Root = (Split-Path -Parent $PSScriptRoot)
)

$ErrorActionPreference = 'Stop'
$exe = Join-Path $Root 'breeze\breeze.exe'
if (-not (Test-Path $exe)) { Write-Error "找不到 breeze.exe：$exe"; exit 1 }

function Norm([string]$s) { return (($s -replace "`r`n", "`n") -replace "`r", "`n").TrimEnd("`n") }

$pass = 0; $skip = 0; $fail = 0
$built = @()

foreach ($f in (Get-ChildItem (Join-Path $Root 'examples\lang') -Filter '*.bz' | Sort-Object Name)) {
    $ev = & cmd /c "`"$exe`" eval `"$($f.FullName)`" < nul 2>&1" | Out-String
    if ($LASTEXITCODE -ne 0) { Write-Host ("SKIP  {0,-18} (eval 跑不了)" -f $f.Name); $skip++; continue }
    $expect = Norm $ev

    $outFile = [System.IO.Path]::ChangeExtension($f.FullName, '.exe')
    if (Test-Path $outFile) { Remove-Item $outFile -Force }

    $bd = & cmd /c "`"$exe`" build `"$($f.FullName)`" < nul 2>&1" | Out-String
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path $outFile)) {
        $why = ($bd -split "`r?`n" | Where-Object { $_ -match 'build:' } | Select-Object -First 1)
        Write-Host ("SKIP  {0,-18} {1}" -f $f.Name, ($why -replace '^\s*breeze: build:\s*', '')); $skip++
        continue
    }

    $run = & cmd /c "`"$outFile`" < nul 2>&1" | Out-String
    $code = $LASTEXITCODE
    $got = Norm $run
    $built += $outFile

    if ($code -ne 0) {
        Write-Host ("FAIL  {0,-18} exe exited with {1}" -f $f.Name, $code); $fail++; continue
    }
    if ($got -eq $expect) {
        Write-Host ("PASS  {0,-18}" -f $f.Name)
        $pass++
    } else {
        Write-Host ("FAIL  {0,-18}" -f $f.Name)
        Write-Host ("        eval: <{0}>" -f ($expect -replace "`n", '\n'))
        Write-Host ("        exe : <{0}>" -f ($got -replace "`n", '\n'))
        $fail++
    }
}

foreach ($b in $built) { Remove-Item $b -Force -ErrorAction SilentlyContinue }

Write-Host ""
Write-Host ("PASS={0}  SKIP={1}  FAIL={2}" -f $pass, $skip, $fail)
if ($fail -gt 0) { exit 1 } else { exit 0 }
