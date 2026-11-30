# Build script for the test harness: incremental by default, -Full for a clean rebuild,
# -OutExe to write elsewhere. Links the real src\browser.cpp and src\ai_engine.cpp;
# the product sources are never modified.

# ============================================================================
#  大橘 · 独立测试台 编译脚本（不打包、不碰 dist\Daju.exe）
#  用法:  & .\test\build_test.ps1
#        & .\test\build_test.ps1 -Full     # 强制全量重编（obj 全删）
#
#  为什么逐个 .o 编：本机只有 4GB 内存，browser.cpp 一次丢给 cc1plus 容易 OOM
#  （与 build_inc.ps1 同一套理由，这里额外多编一个本测试台自己的 daju_test.cpp）
# ============================================================================
param(
    [string]$root = "C:\DesktopPet",
    [switch]$Full,
    [string]$OutExe = ""        # 可选：产物另存（本程序正在运行时无法覆盖自己）
)
$ErrorActionPreference = 'Stop'

$srcDir  = Join-Path $root "src"
$testDir = Join-Path $root "test"
$gccDir  = Join-Path $root "toolchain\root\ucrt64\bin"
$gpp     = Join-Path $gccDir "g++.exe"
$wr      = Join-Path $gccDir "windres.exe"
$wvInc   = Join-Path $root "toolchain\webview2\pkg\build\native\include"
$objDir  = Join-Path $testDir "obj"
$outExe  = if ($OutExe) { $OutExe } else { Join-Path $testDir "DajuTest.exe" }

if (-not (Test-Path -LiteralPath $gpp)) { Write-Error "未找到 g++：$gpp"; exit 1 }
$env:PATH = "$gccDir;$env:PATH"     # 少了这行 g++ 找不到 cc1plus，会静默 exit 1
if (-not (Test-Path -LiteralPath $objDir)) { New-Item -ItemType Directory -Path $objDir -Force | Out-Null }
if ($Full) { Get-ChildItem -LiteralPath $objDir -Filter *.o | Remove-Item -Force }

Write-Output "使用工具链: $gpp"

# ---- 资源：manifest + 图标 + 内嵌 WebView2Loader（浏览器模块运行时要用）----
$resObj = Join-Path $objDir "test_res.o"
$resSrc = Join-Path $testDir "test.rc"
$needRes = $true
if (Test-Path -LiteralPath $resObj) {
    $needRes = (Get-Item -LiteralPath $resSrc).LastWriteTime -gt (Get-Item -LiteralPath $resObj).LastWriteTime
}
if ($needRes) {
    Write-Output "编译 test.rc ..."
    Push-Location $testDir
    try {
        & $wr "test.rc" -o $resObj -I $testDir -c 65001
        if ($LASTEXITCODE -ne 0) { throw "windres 失败" }
    } finally { Pop-Location }
} else { Write-Output "跳过 test.rc（未改动）" }

# ---- 逐个编译 .cpp ----
$flags = @("-std=c++17", "-O2", "-municode", "-DWIN32_LEAN_AND_MEAN", "-Wall", "-Wextra",
           "-Wno-unused-parameter", "-I", $wvInc, "-I", $srcDir, "-I", $testDir)
$units = @(
    @{ name = "ai_engine.cpp"; dir = $srcDir },
    @{ name = "browser.cpp";   dir = $srcDir },
    @{ name = "daju_test.cpp"; dir = $testDir }
)
foreach ($u in $units) {
    $srcPath = Join-Path $u.dir $u.name
    $objPath = Join-Path $objDir (($u.name -replace '\.cpp$', '') + ".o")
    $need = $true
    if (Test-Path -LiteralPath $objPath) {
        $need = (Get-Item -LiteralPath $srcPath).LastWriteTime -gt (Get-Item -LiteralPath $objPath).LastWriteTime
    }
    if ($need) {
        Write-Output "编译 $($u.name) ..."
        Push-Location $u.dir
        try {
            & $gpp @flags -c $srcPath -o $objPath
            if ($LASTEXITCODE -ne 0) { throw "$($u.name) 编译失败" }
        } finally { Pop-Location }
    } else {
        Write-Output "跳过 $($u.name)（未改动）"
    }
}

# ---- 链接 ----
Write-Output "链接 ..."
& $gpp -municode -mwindows -s -static -static-libgcc -static-libstdc++ `
    (Join-Path $objDir "ai_engine.o") `
    (Join-Path $objDir "browser.o") `
    (Join-Path $objDir "daju_test.o") `
    $resObj `
    -lgdiplus -lgdi32 -luser32 -lole32 -loleaut32 -lole32 -lcomctl32 -lwinmm -lshell32 `
    -lwininet -lwinhttp -lcrypt32 -lsetupapi -lwbemuuid -liphlpapi -lz -lcomdlg32 `
    -lwtsapi32 -limm32 -lws2_32 -lpsapi -lversion -luxtheme `
    -o $outExe
if ($LASTEXITCODE -ne 0) { throw "链接失败" }

Write-Output "编译成功: $outExe"
Get-Item -LiteralPath $outExe |
    Select-Object FullName, @{N='MB';E={[math]::Round($_.Length/1MB,2)}}, LastWriteTime
Write-Output ""
Write-Output "运行方式："
Write-Output "  双击 $outExe                      （图形界面，勾选用例）"
Write-Output "  & $outExe --cli                   （只跑安全用例，写报告）"
Write-Output "  & $outExe --cli --all             （连写测试一起跑，自动备份还原）"
