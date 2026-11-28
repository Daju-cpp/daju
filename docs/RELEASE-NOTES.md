# Release notes

## v9.0 · build29.3T — 2026-11-22 (slim stable line)

A second, independent line lives in `t/`: the pet only. The browser sheet, the AI panel and the password vault are unreachable at runtime, yet `browser.cpp` still compiles — nothing was deleted line by line.

- **Separate identity.** Registry root `DajuPetT`, mutex `DajuDesktopPetT_Singleton`, browser data directory `DajuPetT`, so `Daju.exe` and `DajuT.exe` can run at the same time.
- **Menu trimmed.** The browser and AI cards are removed; `IsAIEntryEnabled()` returns false; `--browse` and `WM_APP_BROWSE` no longer open a sheet. Menu sheet height 496 → 460, import/exit cards moved up.
- **Smaller binary.** `app.rc` drops the embedded `WEBVIEW2LOADER` (194 KB): `DajuT.exe` is 2,987,520 bytes against 3,183,616 for `Daju.exe`.
- **Own installer.** `DajuSetupT.iss` uses a separate AppId, a separate install directory and its own uninstall record; uninstalling DajuT never touches main-build data.

### Unreleased — global hotkey split (version string not bumped yet)

- DajuT registers the same four actions with an extra `Shift`: `Ctrl+Alt+Shift+{D, Space, N, T}`. Running both builds previously made the second one lose every hotkey, and only `Ctrl+Alt+D` reported it.
- All four registrations are now checked; failures are collected into one dialog listing every combination that was taken.
- Verified with both builds alive: `Ctrl+Alt+D` opens the main menu, `Ctrl+Alt+Shift+D` opens the DajuT menu, no conflict dialog appears. A third process trying to register the eight combinations gets "taken" on all eight, while the control combination `Ctrl+Alt+Shift+Q` stays free.

## v9.0 · build29.2 — 2026-11-21

- **True InPrivate.** Browser tabs in incognito mode now get their own controller created with `IsInPrivateModeEnabled`, so cookies and storage are no longer shared with normal tabs. Previously only the tab label and start page differed.
- **Viewport fixed for high DPI.** WebView2 bounds are set from the physical client rect; the previous division by the rasterization scale produced a 1536x757 control inside a 1920x947 host, leaving a blank band on the right and bottom of the sheet.
- **Sheet opens flush with the work area.** `WS_POPUP` windows that are shown with `SW_SHOWMAXIMIZED` get repositioned by the system at 125% scaling; the sheet now sizes itself to the work area rectangle directly.
- **No more `about:blank` takeover.** While the controller is being rebuilt, `SourceChanged` and `TitleChanged` are suppressed, so the first tab no longer loses its title and URL.
- Version metadata aligned to `9.0.29.2` in source, resources and installer script.

## v9.0 · build29.1 — 2026-11-21

- Incognito tabs became their own tab kind with an independent controller path.
- The vault prompt card was re-anchored to the bottom-right corner of the page.
- Navigation failure retry storms are damped: repeated failures back off instead of hammering the runtime.

## v8.0 · build28.6 — 2026-11-20

- Browser sheet opens instantly; all panels restored to correct DPI-scaled sizes.
- Version metadata corrected in the exe and the installer.
