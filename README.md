# Daju — a Windows desktop pet with a built-in browser

A small orange tabby that lives on your desktop. The shell is plain Win32 drawn in C++17 with GDI double buffering; the browser panel is a real WebView2 sheet, and the AI panel talks either to a local model endpoint or to a cloud API.

**Current version:** `Daju_1` · build 30 · seq `261204-1` (Build 30 is the first release under the `Daju_N` scheme, so N = 1). The Build number is internal only — it lives in the source and the boot log, never on screen or in the installer.

## Highlights

- **Native shell, no runtime to install** — statically linked MinGW build, single exe, per-monitor DPI v2 aware (`app.manifest`)
- **Browser sheet** — frameless window that snaps to the work area, tab strip, editable address bar, favicon, built-in start page, per-tab mode
- **Scene modes (情景模式)** — five skins for the whole browser shell and its built-in pages: Standard / Deep browsing / GitHub / Night / Follow-system; switching repaints the shell *and* already-open built-in pages in place, without reloading and without losing scroll position or input
- **Genuine InPrivate mode** — a separate WebView2 controller created with `put_IsInPrivateModeEnabled`, so cookies, storage and session are isolated from normal tabs instead of merely relabelled
- **Password vault and in-page autofill** — PBKDF2-protected store, fills login forms in top-level pages and same-process iframes, including six-digit one-time-code fields
- **AI panel** — local model or cloud channel, API key protected with DPAPI, two-state UI with attachments
- **Everyday tools** — pomodoro, todo reminders, sticky notes, clipboard history, weather strip, resource watch, anniversary reminders, lunar calendar
- **Build-by-build history** — every iteration is documented (Chinese) in the Word / HTML / Feishu notes kept outside this repository

## Repository scope

This repository holds the **source layer only**. Installers (about 230 MB), the compiler toolchain, the bundled WebView2 runtime and all runtime user data stay out of git: GitHub rejects single files over 100 MB, and binaries would bloat history permanently. Installers are distributed through Releases.

| Tracked | Not tracked |
| --- | --- |
| `src/` sources and resources | `toolchain/` compiler and SDK |
| `DajuSetup.iss` packaging script | `obj/`, `dist/` (exe, runtime, installer) |
| `test/` harness sources | `test/*.exe`, `test/obj/`, `test/reports/` |
| build scripts, docs | `%LOCALAPPDATA%\DajuPet` (config, vault, browser profile) |

## Downloads: four packages, one result

| Package | Size | Behaviour |
| --- | --- | --- |
| `DajuSetup_Daju_1.exe` | 241 MB | **Full build, recommended.** The bundled fixed-version WebView2 runtime ships *inside* the installer, so the browser works right after setup — no download during installation and none afterwards. |
| `DajuSetup_Lite_Daju_1.exe` | 4.8 MB | **Lite build.** No bundled runtime — it uses the WebView2 that is already on the machine; the browser is unavailable if there is none. |
| `DajuSetupT_DajuT_1.exe` | 4.0 MB | **T line installer.** Pet only: browser, AI and vault are cut at runtime, with its own registry root and hotkeys. |
| `DajuSetup_Net_Daju_1.exe` | 0.32 MB | **Online stub.** A small launcher that fetches the full package from Releases (mirror channel first, then direct, then the release API) and starts the same installer once it has landed. |

The first two and the online stub end in exactly the same installation; only the moment the big download happens differs. Get them from the `daju1-build30` release page. Get them from [Daju-download releases](https://github.com/Daju-cpp/Daju-download/releases); check `SHA256SUMS.txt` there.

## Two builds (main line / T line)

The repository carries two lines that are meant to run side by side:

- **Main line** (repository root) — `Daju.exe`, `Daju_1`, browser / AI / vault included
- **T line** (`t/`) — `DajuT.exe`, `DajuT_1`, pet only: browser, AI and vault are unreachable at runtime, with its own registry root (`DajuPetT`), its own mutex and its own hotkeys (`Ctrl+Alt+Shift+…`)

Neither replaces the other. Details, build steps and the reason each feature is cut at runtime rather than deleted: [`t/README.md`](t/README.md).

## Layout

```
src/
  main.cpp          shell, menus and panels, tray, DPI handling, self-test channel
  browser.cpp       WebView2 controllers, tabs, address bar, autofill, InPrivate switching
  ai_engine.cpp     local / cloud AI, key and quota handling
  app.rc            VERSIONINFO and icon resources
  app.manifest      PerMonitorV2 DPI declaration
  resource.h        control and menu IDs
  UninstallDaju.cpp uninstall helper
test/
  daju_test.cpp     test harness (27 cases, CLI + report)
  test.rc           resources, embedded WebView2Loader
  test.manifest     comctl32 v6 + dpiAware
  build_test.ps1    harness build script
  README.md         harness manual (English; Chinese in README.zh-CN.md)
t/
  README.md         slim stable line manual (English; Chinese in README.zh-CN.md)
  src/              pet-only sources: same modules, browser/AI/vault unreachable
  build_T.ps1       build script for DajuT.exe
  DajuSetupT.iss    separate Inno Setup script (own AppId, own registry keys)
DajuSetup.iss       Inno Setup 7 packaging script
build_inc.ps1        incremental compile and link
docs/
  ARCHITECTURE.md   module boundaries and data flow
  BUILD.md          detailed build steps and pitfalls
  RELEASE-NOTES.md  release notes for recent builds
```

## Build

Toolchain: MinGW-w64 UCRT64 (`-std=c++17 -O2 -municode -mwindows -s -static`) plus the WebView2 SDK headers and `WebView2Loader`.

**Code only.** The repository ships sources, build scripts and docs. `assets/` icons, sprite frames and sounds are not included — `src/app.rc` references them, so bring your own (see `assets/README.md`) or the resource step fails. MIT covers the code; the artwork is licensed separately and is not MIT. Details in `docs/BUILD.md`.

```powershell
# 1. Compile translation units one by one
#    On a 4 GB machine they must be compiled separately, otherwise the linker runs out of memory.
$gpp = 'toolchain\root\ucrt64\bin\g++.exe'
$inc = 'toolchain\webview2\pkg\build\native\include'
& $gpp -std=c++17 -O2 -municode -DWIN32_LEAN_AND_MEAN -I $inc -c src\main.cpp    -o obj\main.o
& $gpp -std=c++17 -O2 -municode -DWIN32_LEAN_AND_MEAN -I $inc -c src\browser.cpp -o obj\browser.o

# 2. Resources
& 'toolchain\root\ucrt64\bin\windres.exe' src\app.rc -o obj\app_res.o -I src -c 65001

# 3. Link (quit the running instance first, otherwise the exe cannot be written)
& '.\build_inc.ps1'

# 4. Package (~4-5 minutes, output around 230 MB)
& 'tools\innosetup7\ISCC.exe' 'DajuSetup.iss'
```

## Versioning

A version bump has to touch three places, or the about box and the exe file properties will disagree:

1. `src/main.cpp` — `kAppVerStr` (for example `v9.0 · build29.9`) and the file header comment
2. `src/app.rc` — the four-part VERSIONINFO tuple (`9,0,29,2`), `FileVersion`, `ProductVersion`
3. `DajuSetup.iss` — `MyAppVersion`, `AppVersion`, `OutputBaseFilename`, `VersionInfoVersion`

## Runtime data

Configuration, the password vault and the browser profile live under `%LOCALAPPDATA%\DajuPet\`. `vault.dat` and `browser.ini` contain private data (saved credentials, API keys) and must never be committed.

## Status

Active development. The full regression harness in `test/` was last green on build 28.6; the v9.0 line still needs a complete pass. Installers are not published yet.

## License

MIT.






