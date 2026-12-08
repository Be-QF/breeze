# Breeze dev 工具：DeepSeek 余额哨兵
#   用法： powershell -ExecutionPolicy Bypass -File .\tools\balance.ps1 [-WarnBelow 3]
#   密钥来源（按顺序）：
#     1) 环境变量 DEEPSEEK_API_KEY
#     2) <repo>\.secrets\deepseek.key   （已在 .gitignore 中排除，不会进仓库）
#   退出码：0 正常 / 1 余额低于阈值 / 2 没有密钥或请求失败
param(
    [double]$WarnBelow = 3.0
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

$key = $env:DEEPSEEK_API_KEY
if (-not $key) {
    $f = Join-Path $root '.secrets\deepseek.key'
    if (Test-Path $f) { $key = (Get-Content $f -Raw).Trim() }
}
if (-not $key) {
    Write-Host "balance: no API key (set DEEPSEEK_API_KEY or .secrets\deepseek.key)" -ForegroundColor Yellow
    exit 2
}

try {
    $r = Invoke-RestMethod -Uri 'https://api.deepseek.com/user/balance' `
        -Headers @{ Authorization = "Bearer $key" } -TimeoutSec 20
} catch {
    Write-Host ("balance: request failed: " + $_.Exception.Message) -ForegroundColor Red
    exit 2
}

$b = $r.balance_infos | Select-Object -First 1
$total = [double]$b.total_balance
$color = if ($total -lt $WarnBelow) { 'Red' } elseif ($total -lt ($WarnBelow * 3)) { 'Yellow' } else { 'Green' }
Write-Host ("balance: {0:N2} {1}   available={2}   (warn below {3:N2})" -f $total, $b.currency, $r.is_available, $WarnBelow) -ForegroundColor $color

if ($total -lt $WarnBelow) { exit 1 }
exit 0
