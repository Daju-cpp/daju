# 编译「大橘桌面宠物 · 联网版」引导器
# 产物: C:\DesktopPet\installer\netboot\DajuNetBoot.exe（约 1MB）
$ErrorActionPreference = 'Stop'
$root = "C:\DesktopPet"
$gcc  = Join-Path $root "toolchain\root\ucrt64\bin"
if (-not (Test-Path (Join-Path $gcc "g++.exe"))) {
    $alt = Get-ChildItem -Path (Join-Path $root "toolchain") -Recurse -Filter "g++.exe" -EA SilentlyContinue | Select-Object -First 1
    if ($alt) { $gcc = $alt.DirectoryName }
}
$env:PATH = "$gcc;$env:PATH"
$dir = Join-Path $root "installer\netboot"
Push-Location $dir
try {
    & (Join-Path $gcc "windres.exe") "netboot.rc" -o "netboot_res.o" -c 65001
    if ($LASTEXITCODE -ne 0) { throw "windres 失败" }
    & (Join-Path $gcc "g++.exe") -std=c++17 -O2 -municode -mwindows -s `
        -static -static-libgcc -static-libstdc++ `
        "netboot.cpp" "netboot_res.o" `
        -lwininet -lcomctl32 -lshell32 -luser32 -lgdi32 -lcomdlg32 -lole32 `
        -o "DajuNetBoot.exe"
    if ($LASTEXITCODE -ne 0) { throw "g++ 失败" }
    $f = Get-Item "DajuNetBoot.exe"
    "OK: {0}  {1} bytes" -f $f.FullName, $f.Length
} finally { Pop-Location }
