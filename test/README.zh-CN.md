# 大橘 · 开发者平台（DajuPlatform v2.0 · 离线版）

一个**独立**的开发/测试程序：测大橘的各个模块、编译大橘、看日志、查数据、出报告、做诊断。
它直接链接真实的 `src\browser.cpp`、`src\ai_engine.cpp`，**不改一行产品源码**，不进 `dist\`、不进安装包。
默认**不联网**：需要外网的用例（云端余额、云端对话、联网搜索）在离线模式下直接记 SKIP，不发起任何请求。

## 1. 目录

```
C:\DesktopPet\test\
├─ daju_test.cpp       平台主体（用例、六页 UI、编译调用、CLI、报告）
├─ test.rc             资源：清单 + 图标 + 内嵌 WebView2Loader.dll + 版本信息
├─ test.manifest       comctl32 v6 + dpiAware
├─ build_test.ps1      独立编译脚本（增量 / -Full / -OutExe）
├─ obj\                中间 .o
├─ reports\            测试报告 + trace.log
└─ README.md           本文件
```

**只保留一个 exe**：`test\DajuTest.exe`。平台**不编译自身**；构建页只编两条产品线（主线 `Daju.exe`、精简 T 线 `DajuT.exe`）。
要重编平台本身，在命令行跑 `build_test.ps1`。

## 2. 编译

```powershell
& C:\DesktopPet\test\build_test.ps1          # 增量
& C:\DesktopPet\test\build_test.ps1 -Full    # 全量
& C:\DesktopPet\test\build_test.ps1 -OutExe <path>   # 另存
```

工具链沿用主工程 `toolchain\root\ucrt64\bin\g++.exe`，`-std=c++17 -O2 -municode -mwindows -s -static`，静态自包含。
**平台里也能编译**：构建页可编主线或 T 精简版，不用切到命令行。

## 3. 六个页面

| 页 | 内容 |
|---|---|
| **测试** | 28 条用例列表（状态/用例/耗时/说明）+ 运行勾选项 / 运行全部 / 保存报告 / 打开报告目录 / 离线模式开关 |
| **构建** | 全量重编（-Full）开关、**编译完整版**、**编译 T 精简版**、打开源码目录；两版产物都会被识别并显示体积 / 文件版本 |
| **日志** | 看 `browser.log` / `boot.log` 等尾部若干行，一键刷新 |
| **数据** | 注册表 `HKCU\Software\DajuPet\AI` 键值（DWORD/SZ 都显示）、数据目录清单 |
| **报告** | `reports\` 历史报告列表，双击/打开查看 |
| **诊断** | 一键汇总：工具链、源码、数据目录、WebView2 运行时、进程状态 |

窗口支持**最大化 / 最小化 / 拖拽缩放**（最小 940×560），列表最后一列随窗口宽度自适应。

## 4. 运行

| 方式 | 命令 | 说明 |
|---|---|---|
| 图形界面 | 双击 `DajuTest.exe` | 勾选用例 → 运行勾选项；看状态/耗时/说明 |
| 命令行（安全项） | `DajuTest.exe --cli` | 只跑不写数据的用例 |
| 命令行（全量） | `DajuTest.exe --cli --all` | 连写测试一起跑，约 60–90 秒 |
| 联网 | 加 `--online` | 关闭离线门禁（云端余额/对话/联网搜索才会真跑） |
| 只跑几条 | `--only=br-nav,br-capture` | 逗号分隔；选浏览器用例会自动补 `br-create` 前置 |
| 跳过几条 | `--skip=br-capture` | 逗号分隔 |
| 关闭自动重跑 | 加 `--no-retry` | 默认 FAIL 会重跑一次（首次耗时 <32 秒才重跑，避免把长挂放大） |
| 保留孤儿内核 | 加 `--keep-wv2` | 默认跑浏览器用例前先清理父进程已死的 `msedgewebview2.exe` |

- 退出码：全通过 = 0；有 FAIL = 1；**已有实例在跑 = 2**（单实例互斥，避免两个进程抢同一份 `BrowserData`）。
- 参数解析是**逐项精确匹配**（`CommandLineToArgvW`），不是子串匹配 —— 以前 `--cli --all` 会被误判成只跑安全项。
- 报告：`reports\dajutest_<时间戳>.txt`；`reports\trace.log` 逐条 `START/END <id> [状态] <耗时>`，卡死能定位。
  另外会记 `CLEAN 清理孤儿 WebView2 内核 N 个`、`RETRY 重跑 <id>`、`DATA RESTORE 还原 N 项`。

## 5. 数据保护（重要）

跑测试前后会对 `%LOCALAPPDATA%\DajuPet` **顶层文件**做快照（跳过 `*.log`），跑完发现少了/变了就自动还原，
结果写进状态栏和 trace（`DATA RESTORE 还原 N 项`）。`BrowserData` 子目录（WebView2 配置，几十 MB）不纳入。

> 教训：曾经有一次跑完，`%LOCALAPPDATA%\DajuPet` 整个目录消失（测试台本身没有删目录的代码）。
> 所以别只依赖"用例内部单文件还原"，整目录快照是兜底。

## 6. 用例清单（28 条）

**环境（4）** `env-toolchain`、`env-sources`、`env-datadir`、`env-webview2`

**AI 引擎（6，链接 `ai_engine.cpp`）** `ai-load`、`ai-roundtrip`✍、`ai-chat-empty`、`ai-chat-refused`、
`ai-detect-local`、`ai-balance`（需外网）/ `ai-chat-live`（需外网，耗额度）

**浏览器（12，链接 `browser.cpp`，自建离屏窗口真跑 WebView2）** `br-version`、`br-create`、`br-nav`、
`br-urlonly`、`br-hostport`、`br-state`✍、`br-session`✍、`br-fav`✍、`br-capture`、`br-vault`✍、
`br-search`（需外网）、`br-destroy`

**本体（5）** `pet-exe`、`pet-edition`（识别完整版与 T 版两个产物）、`pet-state`、`pet-smoke`✍、`pet-selftest`

✍ = 写测试：会改大橘配置/数据，内部先备份、结束还原；GUI 里默认不勾，`--all` 才跑。
需外网的用例标 `needsNet`，离线模式下记 SKIP（列表第 4 列会标注）。

## 7. 什么时候会 SKIP

| 场景 | 结果 |
|---|---|
| 离线模式（默认） | 需外网用例 SKIP，不发起任何请求 |
| 大橘本体正在运行 | 浏览器类整体 SKIP —— `BrowserData` 被本体占用，内核起不来 |
| 没配 API Key / 没装本地模型服务 | 对应用例 SKIP |

想跑完整浏览器用例：先退出大橘 → `DajuTest.exe --cli --all` → 再启动大橘。

## 8. 已知 FAIL（真实产品 bug，用于盯梢）

`br-hostport`：地址栏输入不带协议的 `127.0.0.1:8080`，被 `browser.cpp` 的 `NormalizeUrl`
当成 `scheme:rest` 判成非法 → 退回搜索引擎。结果：**内网设备用 IP:端口 打不开，会变成一次搜索**。
产品端修好 `NormalizeUrl` / `ResolveUrlInput` 后，这条用例自动转 PASS。（build27 已修，现为 PASS 盯梢）

⚠ 测试台自己的导航用例一律用带协议的 `http://127.0.0.1:<port>/`，否则会触发失败重试风暴，把消息泵塞爆。

## 9. 怎么加一条用例

1. 写个 `static Outcome tc_xxx()`，返回 `OK(说明)` / `BAD(说明)` / `SKIP(说明)`；
2. 在 `kCases[]` 加一行 `{L"id", L"分类 · 名称", risky, needsBrowser, needsNet, tc_xxx}`；
3. 会改配置/数据的 `risky=true`，函数里先 `BackupFile` / `RegSnapKey`，结束还原；
4. 依赖浏览器内核的 `needsBrowser=true`，开头调 `BrowserPrecheck(skip)`。

GUI 列表、CLI、报告会自动带上新用例。

## 10. 踩过的坑（改代码前先看）

- **格式化**：MinGW/UCRT 的 `vswprintf` 里 `%s` 是窄字符，宽串会被截成一个字母。统一走 `Fmt()`（内部 `PatchFmt` 把 `%s→%ls`）。
- **编码**：pwsh 输出重定向是 GBK 且夹 ANSI 色码 → `BytesToW()` + `StripAnsi()`；每 900ms 按最后换行增量刷编辑框，别切碎多字节。
- **只读 EDIT 发灰** → `WM_CTLCOLORSTATIC` 里按类名 `Edit` 给白底深字。
- **消息泵**：`Pump()` 单批 Dispatch 超 4000 条就 break 让出，防风暴卡死。
- **MiniHttp**：自建临时网页服务。**每条连接一个线程**（串行 accept 会被 WebView2 的"预连接"
  堵死 3 秒，真正的页面请求排队超时 → 内核报 `CONNECTION_ABORTED` + 50ms 重试风暴，日志刷到几 MB）；
  收包超时 1 秒；`recv<=0`（预连接/超时）**不发任何响应**直接关（硬塞 200 会被内核判成非法数据）；
  响应发完先 `shutdown(SD_SEND)` 再把残留读干净才 `closesocket`（带未读数据 close 会发 RST）；
  析构里 `Stop()` 并 join 所有连接线程（否则进程退出 `terminate called without an active exception`）。
- **br-nav 抖动**：冷启动给 30 秒；30 秒不落地就**用例内重导一次**，还不行就 `about:blank` 复位再导；
  仍失败则调 `HttpSelfTest()` 自检临时服务，把"服务挂了"和"内核没落地"分开写进失败说明。
- **窗口**：125% 缩放，尺寸按 `GetDpiForSystem` + `SPI_GETWORKAREA` 收敛；校验布局用 `PrintWindow(PW_RENDERFULLCONTENT)`，屏幕截图会漏超屏部分。
- **两条产品线**：主线在 `C:\DesktopPet`（`dist\Daju.exe`），精简 T 线在 `C:\DesktopPetT`（`dist\DajuT.exe`）。
  构建页和 `pet-edition` 用例都会识别两版；缺产物标"未构建"，不会让平台报错。T 线在运行时摘掉浏览器、AI 面板和保险箱（见 `t/README.md`）。
- **底部按钮**：从右往左排布并记录最左 x，状态栏取剩余宽度，否则压住按钮。
