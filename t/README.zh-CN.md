# 大橘 T 版（DajuT）· 精简稳定线

这里放的是「只保留宠物本体」的精简稳定线，与仓库根目录的主线（完整版，含浏览器 / AI / 保险箱）并行维护，互不替换。

英文说明见 [README.md](README.md)。

## 与主线的差别

| 项目 | 主线（根目录） | T 版（本目录） |
| --- | --- | --- |
| 版本串 | v9.0 · build29.9 | v9.0 · build29.9T |
| 产物 | `Daju.exe` | `DajuT.exe` |
| 浏览器 / AI / 保险箱 | 有 | 运行期不可达 |
| 注册表根键 | `HKCU\Software\DajuPet` | `HKCU\Software\DajuPetT` |
| 单实例互斥 | `DajuDesktopPet_Singleton` | `DajuDesktopPetT_Singleton` |
| 安装包 | `DajuSetup.iss` | `DajuSetupT.iss` |
| 全局热键 | `Ctrl+Alt+D` 等 | `Ctrl+Alt+Shift+D` 等 |

## 全局热键

两只大橘可以同时跑，所以不能抢同一组热键。T 版在同样的动作上多按一个 Shift：

| 功能 | 主线 | T 版 |
| --- | --- | --- |
| 呼出菜单 | `Ctrl+Alt+D` | `Ctrl+Alt+Shift+D` |
| 停止 / 继续走动 | `Ctrl+Alt+Space` | `Ctrl+Alt+Shift+Space` |
| 直达便签 | `Ctrl+Alt+N` | `Ctrl+Alt+Shift+N` |
| 直达待办 | `Ctrl+Alt+T` | `Ctrl+Alt+Shift+T` |

注册失败不再静默：四条逐个尝试，失败项合并成一条提示，一次列出全部被占的组合。

不做「先试老键、失败再退回 Shift」的自动回退是有意的：那样结果取决于谁先启动，T 版可能先占住 `Ctrl+Alt+D` 把冲突甩给主线，用户永远不知道当前该按哪个。

## 做法说明

不是逐行删除代码，而是「功能裁剪到运行时不可达」：

- 菜单里去掉「大橘浏览器」与「AI 对话」两格，`CreateMenuSheet` 高度 496 → 460；
- 命令分发里 `IDM_BROWSER` / `IDM_AI` 的 case 改为直接 `break`，`WM_APP_BROWSE` 只返回；
- `IsAIEntryEnabled()` 固定 `return false`，兜住任何间接唤起路径；
- `--browse` 冷启动不再建面板；
- `app.rc` 去掉内嵌的 `WEBVIEW2LOADER`（194 KB），版本资源改为 9,0,29,3 / `DajuT.exe`。

`browser.cpp` 仍参与编译与链接（341 KB 留在包里），只是没有任何路径能到达它——彻底剥离要改 `main.cpp` 里 229 处 browser / AI / vault 引用与 `browser.h` 四十多个接口，风险远高于收益。

数据隔离是并存的前提：根键、互斥名、浏览器数据目录全部换名，否则 `Daju.exe` 开着时 `DajuT.exe` 会判定「已在运行」直接退出。

## 构建

需要 MinGW g++ 与 windres。`build_T.ps1` 默认引用主线目录下的工具链（`..\DesktopPet\toolchain`），输出 `dist\DajuT.exe`：

```powershell
powershell -ExecutionPolicy Bypass -File .\build_T.ps1
```

内存 4 GB 的机器必须分单元编译（`main.cpp` 单单元会 OOM），脚本已按三单元拆开。

## 安装包

`DajuSetupT.iss` 用 Inno Setup 7 编译，独立 AppId、独立安装目录、独立卸载记录，卸载只清 `HKCU\Software\DajuPetT` 与 T 版自己的数据，不影响主线。产物固定输出到 `C:\DesktopPetT\大橘附件\安装包\`，不写进主线的安装包目录——两条线各管自己的产物。

## 状态

主程序与安装包均已实测可用（含与主线同时运行、注册表与 `%LOCALAPPDATA%` 隔离核对、双开热键分流实测）；T 版与主线的全量回归都还没跑。
