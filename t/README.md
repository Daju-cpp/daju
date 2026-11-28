# DajuT — slim stable line

This directory holds the **pet-only** build of Daju. The browser sheet, the AI panel and the password vault are unreachable at runtime. It runs side by side with the main build in the repository root and never replaces it.

## How it differs

| Item | Main build (repo root) | DajuT (this directory) |
| --- | --- | --- |
| Version | `v9.0 · build29.2` | `v9.0 · build29.3T` |
| Binary | `Daju.exe` | `DajuT.exe` |
| Browser / AI / vault | present | unreachable at runtime |
| Registry root | `HKCU\Software\DajuPet` | `HKCU\Software\DajuPetT` |
| Single-instance mutex | `DajuDesktopPet_Singleton` | `DajuDesktopPetT_Singleton` |
| Installer script | `DajuSetup.iss` | `DajuSetupT.iss` |
| Hotkeys | `Ctrl+Alt+D` and friends | `Ctrl+Alt+Shift+D` and friends |

## Hotkeys

Both builds can run at the same time, so they must not compete for the same global hotkeys. DajuT registers the same actions with an extra `Shift`:

| Action | Main build | DajuT |
| --- | --- | --- |
| Menu | `Ctrl+Alt+D` | `Ctrl+Alt+Shift+D` |
| Stop / resume walking | `Ctrl+Alt+Space` | `Ctrl+Alt+Shift+Space` |
| Sticky note | `Ctrl+Alt+N` | `Ctrl+Alt+Shift+N` |
| Todo input | `Ctrl+Alt+T` | `Ctrl+Alt+Shift+T` |

Registration failures are collected and reported in a single dialog listing every combination that was taken, instead of failing silently.

No automatic fallback is implemented on purpose: if DajuT tried `Ctrl+Alt+D` first and only fell back when it failed, the outcome would depend on which build started first — DajuT could steal the hotkey from the main build and the user could never tell which combination is live.

## Approach

The features are cut off at runtime rather than deleted line by line:

- the menu drops the Browser and AI cards, and its sheet height goes from 496 to 460;
- the `IDM_BROWSER` / `IDM_AI` command cases become plain `break`, and `WM_APP_BROWSE` returns immediately;
- `IsAIEntryEnabled()` is hard-wired to `return false`, which covers every indirect entry path;
- `--browse` no longer creates a sheet on cold start;
- `app.rc` drops the embedded `WEBVIEW2LOADER` (194 KB) and its version resource reads 9,0,29,3 / `DajuT.exe`.

`browser.cpp` still compiles and links (341 KB of the binary), but no code path reaches it. A full strip would mean touching 229 browser/AI/vault references in `main.cpp` and forty-odd declarations in `browser.h` — far more risk than benefit.

Data isolation is what makes coexistence possible: registry root, mutex name and browser data directory are all renamed. Without it `DajuT.exe` would see the running `Daju.exe` as "already running" and quit immediately.

## Build

MinGW g++ plus windres. `build_T.ps1` reuses the toolchain from the main project directory (`..\DesktopPet\toolchain`) and writes `dist\DajuT.exe`:

```powershell
powershell -ExecutionPolicy Bypass -File .\build_T.ps1
```

Translation units must be compiled separately on a 4 GB machine (`main.cpp` alone exhausts the linker); the script already splits them into three units.

## Installer

`DajuSetupT.iss` is compiled with Inno Setup 7. It uses a separate AppId, a separate install directory and its own uninstall record, and its uninstaller only removes `HKCU\Software\DajuPetT` plus DajuT data — the main build is untouched. The package is written to `C:\DesktopPetT\大橘附件\安装包\` — never into the
main build's attachment folder; each line keeps its own artefacts.

## Status

Binary and installer have both been smoke-tested on a real machine, including running alongside the main build and checking registry / `%LOCALAPPDATA%` isolation. The full regression suite has not been run for either line yet.

---

中文说明见 [README.zh-CN.md](README.zh-CN.md)。
