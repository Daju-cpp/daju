# 大橘 — 带内置浏览器的 Windows 桌面宠物

一只住在桌面上的小橘猫。外壳是纯 Win32 + C++17 + GDI 双缓冲自绘，浏览器面板是真 WebView2 窗口，AI 面板可接本地模型或云端接口。

当前版本 **v9.0 · build29.9**（FileVersion `9.0.29.9`）。

英文说明见 [README.md](README.md)。

## 仓库范围

只放**源码层**。安装包（约 230 MB）、编译工具链、随包 WebView2 内核与运行期用户数据都不进仓库：GitHub 拒收超过 100 MB 的单文件，二进制也会让历史无限膨胀。安装包走 Releases。

| 进仓库 | 不进仓库 |
| --- | --- |
| `src/` 源码 | `toolchain/` 编译器与 SDK |
| `DajuSetup.iss` 打包脚本 | `obj/`、`dist/`（exe、内核、安装包） |
| `test/` 测试台源码 | `test/*.exe`、`test/obj/`、`test/reports/` |
| 构建脚本与文档 | `assets/` 图标、角色帧、音效（美术素材，不属于 MIT） |
|  | `%LOCALAPPDATA%\DajuPet`（配置、保险箱、浏览器 profile） |

`src/app.rc` 会引用 `assets/` 里的图标、角色帧与音效，这些文件**没有随仓库发布**：缺了 `windres` 直接报找不到文件，编不出 exe。自己验证编译链路可以用占位图，正式发布只能用作者授权的素材；需要哪些文件、什么格式见 [assets/README.md](assets/README.md)。`LICENSE`（MIT）只覆盖代码。

## 两条线

仓库里是两条可以同时运行的线：

- **主线**（仓库根目录）：`Daju.exe`，`v9.0 · build29.9`，含浏览器 / AI / 保险箱
- **T 版**（`t/`）：`DajuT.exe`，`v9.0 · build29.9T`，只留宠物本体——浏览器、AI、保险箱运行期不可达，注册表根键换成 `DajuPetT`、独立互斥名、独立热键（`Ctrl+Alt+Shift+…`）

两条线互不替换。做法说明、构建步骤、为什么「裁剪到运行时不可达」而不是逐行删代码，见 [`t/README.zh-CN.md`](t/README.zh-CN.md)。

## 目录

```
src/
  main.cpp          外壳、菜单与各面板、托盘、DPI 适配、自检通道
  browser.cpp       WebView2 控制器、标签、地址栏、自动填充、无痕切换
  ai_engine.cpp     本地 / 云端 AI、Key 与额度
  app.rc            VERSIONINFO 与图标资源
  app.manifest      PerMonitorV2 DPI 声明
  resource.h        控件与菜单 ID
  UninstallDaju.cpp 卸载辅助
test/
  daju_test.cpp     测试台（27 条用例、CLI、报告）
  test.rc           资源、内嵌 WebView2Loader
  test.manifest     comctl32 v6 + dpiAware
  build_test.ps1    测试台编译脚本
  README.md         测试台说明书（英文版；中文为 README.zh-CN.md）
t/
  README.md         精简稳定线说明（英文版；中文为 README.zh-CN.md）
  src/              只留本体的源码：同一批模块，浏览器 / AI / 保险箱不可达
  build_T.ps1       DajuT.exe 的编译脚本
  DajuSetupT.iss    独立安装脚本（独立 AppId、独立注册表键）
DajuSetup.iss       Inno Setup 7 打包脚本
build_inc.ps1       增量编译链接
docs/
  ARCHITECTURE.md   模块边界与数据流（英文）
  BUILD.md          详细构建步骤与坑（英文）
  RELEASE-NOTES.md  各 build 的变更说明（英文）
```

## 构建

工具链 MinGW-w64 UCRT64（`-std=c++17 -O2 -municode -mwindows -s -static`）+ WebView2 SDK 头文件与 `WebView2Loader`。

```powershell
# 1. 分单元编译（4GB 内存的机器必须分开，否则链接器 OOM）
$gpp = 'toolchain\root\ucrt64\bin\g++.exe'
$inc = 'toolchain\webview2\pkg\build\native\include'
& $gpp -std=c++17 -O2 -municode -DWIN32_LEAN_AND_MEAN -I $inc -c src\main.cpp    -o obj\main.o
& $gpp -std=c++17 -O2 -municode -DWIN32_LEAN_AND_MEAN -I $inc -c src\browser.cpp -o obj\browser.o

# 2. 资源
& 'toolchain\root\ucrt64\bin\windres.exe' src\app.rc -o obj\app_res.o -I src -c 65001

# 3. 链接（先退出正在运行的实例，否则写不进 exe）
& '.\build_inc.ps1'

# 4. 打包（约 4-5 分钟，产物约 230 MB）
& 'tools\innosetup7\ISCC.exe' 'DajuSetup.iss'
```

## 版本号口径

升级版本必须同步三处，否则程序里写着新版本、exe 属性里还是旧的：

1. `src/main.cpp`：`kAppVerStr`（如 `v9.0 · build29.9`）与文件头注释
2. `src/app.rc`：VERSIONINFO 四段数字（`9,0,29,2`）、`FileVersion`、`ProductVersion`
3. `DajuSetup.iss`：`MyAppVersion`、`AppVersion`、`OutputBaseFilename`、`VersionInfoVersion`

## 运行数据

配置、密码保险箱、浏览器 profile 写在 `%LOCALAPPDATA%\DajuPet\`。其中 `vault.dat` 与 `browser.ini` 含用户隐私（已存密码、API Key），切勿提交。
