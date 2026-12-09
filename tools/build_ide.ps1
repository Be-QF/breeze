# 构建 Breeze IDE（独立窗口程序，不依赖控制台）
#   用法： powershell -ExecutionPolicy Bypass -File .\tools\build_ide.ps1
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

$candidates = @(
    (Get-Command g++ -ErrorAction SilentlyContinue).Source,
    'C:\Program Files\RedPanda-Cpp\mingw64\bin\g++.exe',
    'C:\mingw64\bin\g++.exe'
)
$gpp = $candidates | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
if (-not $gpp) { throw "找不到 g++" }

$out = Join-Path $root 'breeze\breeze_ide.exe'
& $gpp -std=c++17 -O2 -static -mwindows -municode -I (Join-Path $root 'include') `
    (Join-Path $root 'src\ide_main.cpp') -o $out -lcomdlg32
if ($LASTEXITCODE -ne 0) { throw "编译失败" }

Write-Host ("built : " + $out)
Write-Host "提示：breeze_ide.exe 要和 breeze.exe 放在同一目录（运行时会调用它）"
