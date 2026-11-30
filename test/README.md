# Daju · developer platform (DajuPlatform v2.0 · offline build)

An **independent** developer and test program: it exercises Daju's modules, compiles the app, tails logs, inspects on-disk data, produces reports and runs diagnostics.

It links the real `src\browser.cpp` and `src\ai_engine.cpp` and **never modifies a single line of product source**. It is not part of `dist\` and is not shipped in the installer.

It is **offline by default**: cases that need the network (cloud balance, cloud chat, web search) are recorded as SKIP in offline mode and make no requests at all.

## 1. Layout

```
C:\DesktopPet\test\
├─ daju_test.cpp       platform core (cases, six-page UI, build calls, CLI, reports)
├─ test.rc             resources: manifest + icon + embedded WebView2Loader.dll + version info
├─ test.manifest       comctl32 v6 + dpiAware
├─ build_test.ps1      standalone build script (incremental / -Full / -OutExe)
├─ obj\                intermediate .o files
├─ reports\            test reports + trace.log
└─ README.md           this file
```

**One exe only**: `test\DajuTest.exe`. The platform does **not** compile itself; the Build page only builds the two product lines (main `Daju.exe` and slim `DajuT.exe`). To rebuild the harness itself, run `build_test.ps1` from a shell.

## 2. Build

```powershell
& C:\DesktopPet\test\build_test.ps1          # incremental
& C:\DesktopPet\test\build_test.ps1 -Full    # full rebuild
& C:\DesktopPet\test\build_test.ps1 -OutExe <path>   # save to another path
```

The toolchain is the main project's `toolchain\root\ucrt64\bin\g++.exe` with `-std=c++17 -O2 -municode -mwindows -s -static`, statically self-contained.
**You can also build from inside the platform**: the Build page compiles the main app or the DajuT slim line, no shell needed.

## 3. Six pages

| Page | Contents |
|---|---|
| **Tests** | list of 28 cases (status / case / duration / note) + run-selected, run-all, save report, open report folder, offline-mode toggle |
| **Build** | full rebuild (-Full) toggle, **build main app**, **build DajuT slim line**, open source folder; both product editions are detected and shown with size / file version |
| **Logs** | tail of `browser.log`, `boot.log` and others, one-click refresh |
| **Data** | registry values under `HKCU\Software\DajuPet\AI` (DWORD and SZ both shown), data directory listing |
| **Reports** | history of `reports\`, double-click or open to read |
| **Diagnostics** | one-click summary: toolchain, sources, data directory, WebView2 runtime, process state |

The window supports **maximize / minimize / drag-resize** (minimum 940×560); the last column of the list adapts to window width.

## 4. Running

| Mode | Command | Notes |
|---|---|---|
| GUI | double-click `DajuTest.exe` | tick cases, then run selected; status / duration / note shown |
| CLI (safe cases) | `DajuTest.exe --cli` | only cases that do not write data |
| CLI (all) | `DajuTest.exe --cli --all` | includes write tests, roughly 60–90 seconds |
| Network | add `--online` | lifts the offline gate (cloud balance / chat / web search really run) |
| Selected only | `--only=br-nav,br-capture` | comma separated; browser cases automatically pull in the `br-create` prerequisite |
| Skip some | `--skip=br-capture` | comma separated |
| No auto-retry | add `--no-retry` | a FAIL is retried once by default (only when the first run took under 32 s, so long hangs are not doubled) |
| Keep orphan core | add `--keep-wv2` | by default, browser cases first clean up `msedgewebview2.exe` whose parent is dead |

- Exit codes: 0 = all passed, 1 = some FAIL, **2 = another instance is already running** (single-instance mutex, so two processes never fight over the same `BrowserData`).
- Argument parsing is **exact per token** (`CommandLineToArgvW`), not substring matching — previously `--cli --all` was misread as safe-cases-only.
- Reports: `reports\dajutest_<timestamp>.txt`; `reports\trace.log` records `START/END <id> [status] <duration>` per case, enough to locate a hang.
  It also logs `CLEAN` (orphan WebView2 cores removed), `RETRY` (case re-run) and `DATA RESTORE` (files restored).

## 5. Data protection (important)

Before and after a run the harness snapshots the **top-level files** of `%LOCALAPPDATA%\DajuPet` (skipping `*.log`). If anything is missing or changed afterwards it is restored automatically and the count is written to the status bar and the trace (`DATA RESTORE restored N items`). The `BrowserData` subdirectory (WebView2 profile, tens of MB) is excluded.

> Lesson learned: one run once left `%LOCALAPPDATA%\DajuPet` gone entirely (the harness itself has no directory-delete code).
> So per-case single-file restore is not enough; a whole-directory snapshot is the backstop.

## 6. Case list (28)

**Environment (4)** `env-toolchain`, `env-sources`, `env-datadir`, `env-webview2`

**AI engine (6, links `ai_engine.cpp`)** `ai-load`, `ai-roundtrip`✍, `ai-chat-empty`, `ai-chat-refused`,
`ai-detect-local`, `ai-balance` (needs network) / `ai-chat-live` (needs network, burns quota)

**Browser (12, links `browser.cpp`, real WebView2 in an offscreen window)** `br-version`, `br-create`, `br-nav`,
`br-urlonly`, `br-hostport`, `br-state`✍, `br-session`✍, `br-fav`✍, `br-capture`, `br-vault`✍,
`br-search` (needs network), `br-destroy`

**Pet itself (5)** `pet-exe`, `pet-edition` (detects both `Daju.exe` and `DajuT.exe`), `pet-state`, `pet-smoke`✍, `pet-selftest`

✍ = write case: it changes Daju config or data, backs it up first and restores afterwards; unticked in the GUI unless `--all` is used.
Cases that need the network are flagged `needsNet` and recorded as SKIP in offline mode (marked in the fourth column).

## 7. When does a case SKIP

| Situation | Result |
|---|---|
| Offline mode (default) | network cases SKIP, no request is made |
| The pet itself is running | all browser cases SKIP — `BrowserData` is held by the app and the core cannot start |
| No API key configured / no local model service installed | the corresponding cases SKIP |

To run the full browser set: quit Daju → `DajuTest.exe --cli --all` → start Daju again.

## 8. Known FAIL (a real product bug, kept as a sentinel)

`br-hostport`: typing `127.0.0.1:8080` without a scheme made `NormalizeUrl` in `browser.cpp`
treat it as `scheme:rest` and reject it, falling back to the search engine. Result: **an intranet device addressed as IP:port could not be opened, it turned into a search instead.**
Once `NormalizeUrl` / `ResolveUrlInput` was fixed on the product side (build27) this case flipped to PASS and stays as a sentinel.

⚠ The harness's own navigation cases always use a scheme (`http://127.0.0.1:<port>/`), otherwise they trigger the retry storm and choke the message pump.

## 9. Adding a case

1. Write a `static Outcome tc_xxx()` returning `OK(note)` / `BAD(note)` / `SKIP(note)`;
2. Add one line to `kCases[]`: `{L"id", L"category · name", risky, needsBrowser, needsNet, tc_xxx}`;
3. If it changes config or data set `risky=true`, call `BackupFile` / `RegSnapKey` at the start and restore at the end;
4. If it needs the browser core set `needsBrowser=true` and call `BrowserPrecheck(skip)` first.

The GUI list, the CLI and the reports pick up the new case automatically.

## 10. Pitfalls (read before touching the code)

- **Formatting**: in MinGW/UCRT `vswprintf`, `%s` is narrow and a wide string gets truncated to one letter. Always go through `Fmt()` (internally `PatchFmt` rewrites `%s` to `%ls`).
- **Encoding**: pwsh redirects output as GBK with ANSI colour codes → use `BytesToW()` + `StripAnsi()`; refresh the edit box incrementally at the last newline every 900 ms, never split a multi-byte character.
- **Read-only EDIT renders grey** → handle `WM_CTLCOLORSTATIC` and give class `Edit` a white background with dark text.
- **Message pump**: `Pump()` breaks out and yields after 4000 dispatched messages in one batch, so a storm cannot freeze the UI.
- **MiniHttp**: a self-built temporary web server. **One thread per connection** (serial accept gets stuck for 3 s on WebView2's "pre-connect", real page requests queue and time out → the core reports `CONNECTION_ABORTED` and a 50 ms retry storm floods megabytes of log);
  receive timeout 1 s; on `recv<=0` (pre-connect / timeout) **send no response at all** and close (forcing a 200 makes the core treat it as invalid data);
  after the response is sent, `shutdown(SD_SEND)` first, drain the rest, then `closesocket` (closing with unread data sends RST);
  the destructor calls `Stop()` and joins every connection thread (otherwise exit aborts with `terminate called without an active exception`).
- **br-nav flakiness**: 30 s for a cold start; if it does not land, re-navigate once inside the case, then reset to `about:blank` and try again;
  if it still fails, call `HttpSelfTest()` and record separately whether the temp server is dead or the core never came up.
- **Windows**: at 125% scaling compute sizes from `GetDpiForSystem` + `SPI_GETWORKAREA`; verify layout with `PrintWindow(PW_RENDERFULLCONTENT)`, a screen capture misses off-screen parts.
- **Two product lines**: the main build lives in `C:\DesktopPet` (`dist\Daju.exe`), the slim DajuT line in `C:\DesktopPetT` (`dist\DajuT.exe`). The Build page and the `pet-edition` case detect both; missing products are reported as "未构建" rather than failing the harness. The T line drops the browser, AI panel and vault at runtime (see `t/README.md`).
- **Bottom buttons**: lay them out right-to-left and remember the leftmost x, then give the status bar the remaining width, otherwise it overlaps the buttons.

---

中文说明见 [README.zh-CN.md](README.zh-CN.md)。
