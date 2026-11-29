# T 版（build29.3T）独立构建脚本
# 与主线 build_inc.ps1 的区别：
#   1. 工程根是 C:\DesktopPetT，工具链仍借用 C:\DesktopPet\toolchain（不复制，省 1.2 GB）
#   2. 资源用本工程改过的 src\app.rc（无 WebView2Loader 内嵌），windres 单独出 app_res_t.o
#   3. 产物是 dist\DajuT.exe，绝不覆盖主线 dist\Daju.exe
# 4GB 内存机器：必须每个 cpp 单独编译，不能一次丢给 g++（cc1plus 会 OOM）
param(
    [string]$root = "",
    [string]$toolRoot = ""
)
if (-not $root) { $root = if ($env:DAJU_T_ROOT) { $env:DAJU_T_ROOT } else { "C:\DesktopPetT" } }
if (-not $toolRoot) { $toolRoot = if ($env:DAJU_ROOT) { $env:DAJU_ROOT } else { "C:\DesktopPet" } }

$gpp = Join-Path $toolRoot "toolchain\root\ucrt64\bin\g++.exe"
$wr  = Join-Path $toolRoot "toolchain\root\ucrt64\bin\windres.exe"
$gcc = Join-Path $toolRoot "toolchain\root\ucrt64\bin"
$env:PATH = "$gcc;$env:PATH"
if (-not (Test-Path -LiteralPath $gpp)) { throw "找不到 g++: $gpp" }

$objDir = Join-Path $root "obj"
if (-not (Test-Path -LiteralPath $objDir)) { New-Item -ItemType Directory -Path $objDir -Force | Out-Null }
$distDir = Join-Path $root "dist"
if (-not (Test-Path -LiteralPath $distDir)) { New-Item -ItemType Directory -Path $distDir -Force | Out-Null }

$inc = Join-Path $toolRoot "toolchain\webview2\pkg\build\native\include"
$flags = @("-std=c++17", "-O2", "-municode", "-DWIN32_LEAN_AND_MEAN", "-I", $inc)

$units = @("main.cpp", "ai_engine.cpp", "browser.cpp")
foreach ($u in $units) {
    $src = Join-Path $root "src\$u"
    $obj = Join-Path $objDir ($u -replace '\.cpp$', '.o')
    $need = $true
    if (Test-Path -LiteralPath $obj) {
        $need = (Get-Item -LiteralPath $src).LastWriteTime -gt (Get-Item -LiteralPath $obj).LastWriteTime
    }
    if ($need) {
        Write-Output "编译 $u ..."
        Push-Location (Join-Path $root "src")
        & $gpp @flags -c $u -o $obj
        $code = $LASTEXITCODE
        Pop-Location
        if ($code -ne 0) { throw "$u 编译失败" }
    } else {
        Write-Output "跳过 $u（未改动）"
    }
}

$resObj = Join-Path $objDir "app_res_t.o"
$resSrc = Join-Path $root "src\app.rc"
if (-not (Test-Path -LiteralPath $resObj) -or ((Get-Item $resSrc).LastWriteTime -gt (Get-Item $resObj).LastWriteTime)) {
    Write-Output "编译资源 app.rc ..."
    & $wr $resSrc -o $resObj -I (Join-Path $root "src") -c 65001
    if ($LASTEXITCODE -ne 0) { throw "windres 失败" }
}

Write-Output "链接 ..."
& $gpp -municode -mwindows -s -static -static-libgcc -static-libstdc++ `
    (Join-Path $objDir "main.o") (Join-Path $objDir "ai_engine.o") (Join-Path $objDir "browser.o") `
    $resObj `
    -lgdiplus -lgdi32 -luser32 -lole32 -loleaut32 -lcomctl32 -lwinmm -lshell32 `
    -lwininet -lwinhttp -lcrypt32 -lsetupapi -lwbemuuid -liphlpapi -lz -lcomdlg32 -lwtsapi32 -limm32 `
    "-Wl,-Map=$(Join-Path $distDir 'DajuT.map')" `
    -o (Join-Path $distDir "DajuT.exe")
if ($LASTEXITCODE -ne 0) { throw "链接失败" }

Write-Output "编译成功: $distDir\DajuT.exe"
Get-Item -LiteralPath (Join-Path $distDir "DajuT.exe") | Select-Object FullName, @{N='MB';E={[math]::Round($_.Length/1MB,2)}}, LastWriteTime
