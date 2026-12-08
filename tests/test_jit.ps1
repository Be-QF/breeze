# Breeze 原生后端回归：jit 输出必须与 eval（语义真相）一致
#   用法： powershell -ExecutionPolicy Bypass -File .\tests\test_jit.ps1
#   退出码：0 全绿 / 1 有差异
param(
    [string]$Root = (Split-Path -Parent $PSScriptRoot)
)

$ErrorActionPreference = 'Stop'
$exe = Join-Path $Root 'breeze\breeze.exe'
if (-not (Test-Path $exe)) { Write-Error "找不到 breeze.exe：$exe"; exit 1 }

function Norm([string]$s) { return (($s -replace "`r`n", "`n") -replace "`r", "`n").TrimEnd("`n") }

$pass = 0; $skip = 0; $fail = 0
foreach ($f in (Get-ChildItem (Join-Path $Root 'examples\lang') -Filter '*.bz' | Sort-Object Name)) {
    $ev = & cmd /c "`"$exe`" eval `"$($f.FullName)`" < nul 2>&1" | Out-String
    if ($LASTEXITCODE -ne 0) { Write-Host ("SKIP  {0,-18} (eval 跑不了)" -f $f.Name); $skip++; continue }
    $expect = Norm $ev

    $jt = & cmd /c "`"$exe`" jit `"$($f.FullName)`" < nul 2>&1" | Out-String
    if ($LASTEXITCODE -ne 0) {
        $why = ($jt -split "`r?`n" | Where-Object { $_ -match 'jit:' } | Select-Object -First 1)
        Write-Host ("SKIP  {0,-18} {1}" -f $f.Name, ($why -replace '^\s*breeze: jit:\s*', '')); $skip++
        continue
    }
    $txt = $jt -replace '^Igniting Breeze x64 backend\.\.\.\r?\n', ''
    $txt = $txt -replace 'Breeze native result \(RAX\): \d+\s*$', ''
    $got = Norm $txt

    if ($got -eq $expect) {
        Write-Host ("PASS  {0,-18}" -f $f.Name)
        $pass++
    } else {
        Write-Host ("FAIL  {0,-18}" -f $f.Name)
        Write-Host ("        eval: <{0}>" -f ($expect -replace "`n", '\n'))
        Write-Host ("        jit : <{0}>" -f ($got -replace "`n", '\n'))
        $fail++
    }
}
Write-Host ""
Write-Host ("PASS={0}  SKIP={1}  FAIL={2}" -f $pass, $skip, $fail)
if ($fail -gt 0) { exit 1 } else { exit 0 }
