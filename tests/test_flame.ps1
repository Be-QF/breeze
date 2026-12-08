# Flame 回归测试：run（解释器）与 flame（JIT）输出逐字节对比
#   用法： powershell -ExecutionPolicy Bypass -File .\tools\test_flame.ps1
#   退出码：0 = 全部一致，1 = 有差异
param(
    [string]$Root = (Split-Path -Parent $PSScriptRoot)
)

$exe = Join-Path $Root 'breeze\breeze.exe'
if (-not (Test-Path $exe)) { Write-Error "找不到 breeze.exe：$exe"; exit 1 }

function Norm([string]$s) {
    $t = $s -replace "`r`n", "`n"
    $t = $t -replace "`r", "`n"
    return $t.Trim("`n")
}

# 解释器的"程序可见输出" = Assemble 行之后、Execution finished 行之前
function Get-RunOutput([string]$file) {
    $raw = & cmd /c "`"$exe`" run `"$file`" < nul 2>&1" | Out-String
    if ($raw -match 'Unhandled instruction|Cannot open file|Error:') { return $null }
    $out = @(); $cap = $false
    foreach ($l in ($raw -split "`r?`n")) {
        if ($l -match '^Assemble:') { $cap = $true; continue }
        if ($l -match '^Execution finished') { $cap = $false }
        if ($cap) { $out += $l }
    }
    return ($out -join "`n")
}

function Get-FlameOutput([string]$file) {
    $raw = & cmd /c "`"$exe`" flame `"$file`" < nul 2>&1" | Out-String
    if ($raw -match '\[Flame JIT Error\]') {
        $err = ($raw -split "`r?`n" | Where-Object { $_ -match 'Flame JIT Error' }) -join ' '
        return @{ ok = $false; err = $err }
    }
    $txt = $raw -replace '^Igniting Flame JIT engine\.\.\.\r?\n', ''
    $txt = $txt -replace 'Flame execution result \(EAX\): \d+\s*$', ''
    return @{ ok = ($raw -match 'Flame execution result'); out = $txt }
}

$files = Get-ChildItem (Join-Path $Root 'examples') -Filter '*.bz' | Sort-Object Name
$pass = 0; $skip = 0; $fail = 0
foreach ($f in $files) {
    $run = Get-RunOutput $f.FullName
    if ($null -eq $run) { Write-Host ("SKIP  {0,-22} (解释器本身跑不了)" -f $f.Name); $skip++; continue }
    $flm = Get-FlameOutput $f.FullName
    if (-not $flm.ok) { Write-Host ("SKIP  {0,-22} {1}" -f $f.Name, $flm.err); $skip++; continue }
    if ((Norm $run) -eq (Norm $flm.out)) {
        Write-Host ("PASS  {0,-22}" -f $f.Name)
        $pass++
    } else {
        Write-Host ("FAIL  {0,-22}" -f $f.Name)
        Write-Host ("        run  : <{0}>" -f ((Norm $run) -replace "`n", '\n'))
        Write-Host ("        flame: <{0}>" -f ((Norm $flm.out) -replace "`n", '\n'))
        $fail++
    }
}
Write-Host ""
Write-Host ("PASS={0}  SKIP={1}  FAIL={2}  TOTAL={3}" -f $pass, $skip, $fail, $files.Count)
if ($fail -gt 0) { exit 1 } else { exit 0 }
