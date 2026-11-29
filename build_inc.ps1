# Incremental compile and link for the main build: one g++ invocation per translation
# unit (4 GB machines run out of memory otherwise), windres for resources, then link to
# dist\Daju.exe. Units whose mtime did not change are skipped.

# 增量构建：每个 cpp 单独编译成 .o（只有源码变了才重编），最后链接一次。
# 目的：这台机器只有 4GB 内存，一次性把 main.cpp+browser.cpp 同时丢给 g++ 会 cc1plus OOM。
param(
    [string]$root = ""
)
if (-not $root) { $root = if ($env:DAJU_ROOT) { $env:DAJU_ROOT } else { "C:\DesktopPet" } }
$gpp = Join-Path $root "toolchain\root\ucrt64\bin\g++.exe"
$gcc = Join-Path $root "toolchain\root\ucrt64\bin"
$env:PATH = "$gcc;$env:PATH"     # 少了这行 g++ 找不到 cc1plus，会静默 exit 1
$objDir = Join-Path $root "obj"
if (-not (Test-Path -LiteralPath $objDir)) { New-Item -ItemType Directory -Path $objDir -Force | Out-Null }
Write-Output "使用工具链: $($gpp)"
$inc = Join-Path $root "toolchain\webview2\pkg\build\native\include"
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

Write-Output "链接 ..."
& $gpp -municode -mwindows -s -static -static-libgcc -static-libstdc++ `
    (Join-Path $objDir "main.o") (Join-Path $objDir "ai_engine.o") (Join-Path $objDir "browser.o") `
    (Join-Path $root "src\app_res.o") `
    -lgdiplus -lgdi32 -luser32 -lole32 -loleaut32 -lcomctl32 -lwinmm -lshell32 `
    -lwininet -lwinhttp -lcrypt32 -lsetupapi -lwbemuuid -liphlpapi -lz -lcomdlg32 -lwtsapi32 -limm32 `
    "-Wl,-Map=$(Join-Path $root 'dist\Daju.map')" `
    -o (Join-Path $root "dist\Daju.exe")
if ($LASTEXITCODE -ne 0) { throw "链接失败" }
Write-Output "编译成功: $root\dist\Daju.exe"
Get-Item -LiteralPath (Join-Path $root "dist\Daju.exe") | Select-Object FullName, @{N='MB';E={[math]::Round($_.Length/1MB,2)}}, LastWriteTime
