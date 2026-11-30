# Architecture

Daju is a single-process Windows application. All UI is drawn by the process itself; WebView2 runs in child `msedgewebview2.exe` processes as usual.

## Modules

### `main.cpp` — shell and features

Owns the pet window, the tray icon, the right-click menu, and every panel (settings, calendar, todo, notebook, clipboard, AI, browser sheet, about). Also owns timers for animation frames, reminders and the watchdog that restarts a dead WebView2 runtime.

Panels are plain popup windows with a shared glass look: rounded region, blurred backdrop fallback, DPI-scaled metrics. All geometry is computed in physical pixels from the work area of the monitor the window is on.

A hidden self-test channel exists for automation: `WM_APP + n` messages open panels, drive navigation, or execute a JS payload. It is used by the test harness and never exposed to users.

### `browser.cpp` — browser sheet

Three layers:

1. **Host window** (`DajuSheetWnd`) — frameless popup, tab strip and toolbar painted with GDI, mouse hit-testing done by hand (the min/max/close buttons are drawn areas, not child controls)
2. **Controller layer** — one `ICoreWebView2Controller` per browser sheet, created against `ICoreWebView2Environment10`; `UpdateBounds` sets the control rectangle in physical pixels
3. **Page layer** — navigation, favicon, title, history, built-in pages, and the autofill script injected through `ExecuteScript`

DPI: the process is PerMonitorV2, so the client rect is already physical. Dividing it by the rasterization scale double-scaled the control and left a blank band on the right and bottom of the sheet — the WebView2 output is therefore sized directly from `rc.right` / `rc.bottom`, with `put_RasterizationScale` still set for CSS sizing.

InPrivate: switching a tab to InPrivate tears down the current controller and rebuilds it with `CreateCoreWebView2ControllerWithOptions` and `IsInPrivateModeEnabled = true`. While rebuilding, `SourceChanged` and `TitleChanged` events are suppressed by a `g_switching` guard, otherwise the closing controller writes `about:blank` into the tab title and address bar.

Autofill: on page load the host asks the vault, injects a card into the page, and on confirmation writes the stored username and password into input elements of the top document and same-process iframes. Cross-origin iframes are not reachable from the injected script.

### `ai_engine.cpp` — AI

Two channels: a local HTTP endpoint (OpenAI-compatible) and a cloud API. Keys are stored encrypted with DPAPI, quota and last errors are reported through the panel. Prompt assembly and attachment parsing happen here, not in the browser module.

## Data flow

```
user input -> main.cpp (menu / panel / hotkey)
           -> browser.cpp (navigate, tab, mode switch)
           -> WebView2 controller -> page
page events -> browser.cpp (title, source, favicon) -> main.cpp (tab strip repaint)
AI request  -> ai_engine.cpp -> network -> response -> main.cpp panel
```

## On disk

```
%LOCALAPPDATA%\DajuPet\
  browser.ini, browser.log        browser settings and diagnostics
  vault.dat                       password vault (PBKDF2)
  BrowserData\EBWebView\          WebView2 profile (cache, cookies)
  browser\album.html              screenshot album index
```

Project data (todo, notes, clipboard, timers, logs) is written next to the working copy under `data\`; the released build uses the same relative layout so a portable folder can be moved as a whole.

## Known constraints

- Controller rebuild while a page is loading can race with the page's own events; the switching guard is the only protection and it is per process, not per tab
- The autofill script cannot reach cross-origin iframes or closed shadow roots
- A hard kill of `msedgewebview2.exe` leaves `EBWebView\lockfile` held for a few seconds; deleting it too early makes the next controller creation fail with `0x800700AA`
