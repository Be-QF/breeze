# Breeze 源码语言回归：eval 输出与 golden 文件逐字节对比
#   用法： powershell -ExecutionPolicy Bypass -File .\tests\test_lang.ps1
#         加 -Update 则用当前输出重写 golden（首次建基线时用，改完要人工 review）
param(
    [string]$Root = (Split-Path -Parent $PSScriptRoot),
    [switch]$Update
)

$ErrorActionPreference = 'Stop'
$exe = Join-Path $Root 'breeze\breeze.exe'
$dir = Join-Path $Root 'examples\lang'
if (-not (Test-Path $exe)) { Write-Error "找不到 breeze.exe：$exe"; exit 1 }

function Norm([string]$s) { return (($s -replace "`r`n", "`n") -replace "`r", "`n").TrimEnd("`n") }

$pass = 0; $fail = 0; $skip = 0
foreach ($f in (Get-ChildItem $dir -Filter '*.bz' | Sort-Object Name)) {
    $golden = [System.IO.Path]::ChangeExtension($f.FullName, '.expected')
    $raw = & cmd /c "`"$exe`" eval `"$($f.FullName)`" < nul 2>&1" | Out-String
    $code = $LASTEXITCODE
    $out = Norm $raw

    if ($code -ne 0) {
        Write-Host ("FAIL  {0,-16} exit={1}" -f $f.Name, $code)
        Write-Host ("        {0}" -f ($out -replace "`n", ' | '))
        $fail++
        continue
    }

    if (-not (Test-Path $golden)) {
        if ($Update) {
            [System.IO.File]::WriteAllText($golden, ($out + "`n"), (New-Object System.Text.UTF8Encoding($false)))
            Write-Host ("NEW   {0,-16} golden written" -f $f.Name)
            $pass++
        } else {
            Write-Host ("SKIP  {0,-16} no golden (run with -Update to create)" -f $f.Name)
            $skip++
        }
        continue
    }

    $expect = Norm ([System.IO.File]::ReadAllText($golden))
    if ($out -eq $expect) {
        Write-Host ("PASS  {0,-16}" -f $f.Name)
        $pass++
    } else {
        Write-Host ("FAIL  {0,-16}" -f $f.Name)
        Write-Host ("        expect: <{0}>" -f ($expect -replace "`n", '\n'))
        Write-Host ("        actual: <{0}>" -f ($out -replace "`n", '\n'))
        $fail++
    }
}

Write-Host ""
Write-Host ("PASS={0}  SKIP={1}  FAIL={2}" -f $pass, $skip, $fail)
if ($fail -gt 0) { exit 1 } else { exit 0 }
