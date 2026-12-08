# Breeze 构建脚本（MinGW-w64 / g++）
#   .\build.ps1              普通构建
#   .\build.ps1 -Test        构建后跑 run/flame 回归
#   .\build.ps1 -Debug       关闭优化并保留符号
#   .\build.ps1 -Clean       先清理产物
param(
    [switch]$Test,
    [switch]$Debug,
    [switch]$Clean,
    [string]$Out = 'breeze\breeze.exe'
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path

function Find-Gpp {
    $candidates = @(
        (Get-Command g++ -ErrorAction SilentlyContinue).Source,
        'C:\Program Files\RedPanda-Cpp\mingw64\bin\g++.exe',
        'C:\mingw64\bin\g++.exe'
    )
    foreach ($c in $candidates) { if ($c -and (Test-Path $c)) { return $c } }
    throw "找不到 g++：请把 MinGW/bin 加入 PATH，或安装 RedPanda-CPP"
}

$gpp = Find-Gpp
$exe = Join-Path $Root $Out
$objDir = Join-Path $Root 'build'
New-Item -ItemType Directory -Force -Path (Split-Path $exe) | Out-Null
New-Item -ItemType Directory -Force -Path $objDir | Out-Null

if ($Clean) {
    Remove-Item (Join-Path $objDir '*.o') -Force -ErrorAction SilentlyContinue
    Remove-Item $exe -Force -ErrorAction SilentlyContinue
    Write-Host "cleaned"
}

$sources = Get-ChildItem (Join-Path $Root 'src\*.cpp') |
    Where-Object { $_.Name -ne 'flame_stub.cpp' } |
    ForEach-Object { $_.FullName }

$opt = if ($Debug) { @('-O0', '-g') } else { @('-O2', '-static') }
$common = @('-std=c++17', '-Wall', '-I' + (Join-Path $Root 'include')) + $opt

Write-Host "g++   : $gpp"
Write-Host "sources: $($sources.Count) files"
Write-Host "output: $exe"

& $gpp @common @sources -o $exe
if ($LASTEXITCODE -ne 0) { throw "编译失败（exit $LASTEXITCODE）" }

$v = & $exe --version
Write-Host "built : $v"

if ($Test) {
    & (Join-Path $Root 'tests\test_flame.ps1')
    exit $LASTEXITCODE
}
