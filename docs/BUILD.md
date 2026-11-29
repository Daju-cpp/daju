# Build and packaging

## Prerequisites

| Item | What is used here |
| --- | --- |
| Compiler | MinGW-w64 UCRT64, g++ with C++17 |
| SDK | WebView2 SDK headers plus `WebView2Loader` import library |
| Resources | `windres` from the same toolchain, code page 65001 |
| Packaging | Inno Setup 7 (`ISCC.exe`) |

Static linking (`-static`) keeps the exe self-contained; no MSVC runtime is needed on the target machine.

## What this repository does and does not contain

The repository ships **code only**. Two things the build needs are deliberately absent:

- `assets/` — icons, sprite frames and sounds. `src/app.rc` references them, so `windres` fails until you supply them. `LICENSE` (MIT) covers the code; the artwork is not MIT-licensed. See `assets/README.md` for the exact file list, and bring your own placeholders to test the build chain.
- `dist/` and `installer/LICENSE.txt` — build outputs and the EULA text. Generate the first one by compiling, copy the second from the download repository (`EULA.md`).

Because of that, a fresh clone compiles as C++ but cannot produce a runnable installer until you provide both.

## Paths

Both build scripts default to the author's machine (`C:\DesktopPet`, T line `C:\DesktopPetT`) so the local workflow is unchanged. Elsewhere, override without editing files:

```powershell
$env:DAJU_ROOT   = 'D:\work\daju'    # main build root (toolchain\ obj\ dist\ live here)
$env:DAJU_T_ROOT = 'D:\work\dajuT'   # T build root
& .\build_inc.ps1                    # or -root 'D:\work\daju'
& .\t\build_T.ps1
& 'ISCC.exe' /DSrcRoot='D:\work\daju'  DajuSetup.iss
& 'ISCC.exe' /DTSrcRoot='D:\work\dajuT' t\DajuSetupT.iss
```

## Steps

```powershell
# compile each unit separately
$gpp = 'toolchain\root\ucrt64\bin\g++.exe'
$inc = 'toolchain\webview2\pkg\build\native\include'
& $gpp -std=c++17 -O2 -municode -DWIN32_LEAN_AND_MEAN -I $inc -c src\main.cpp    -o obj\main.o
& $gpp -std=c++17 -O2 -municode -DWIN32_LEAN_AND_MEAN -I $inc -c src\browser.cpp -o obj\browser.o
& $gpp -std=c++17 -O2 -municode -DWIN32_LEAN_AND_MEAN -I $inc -c src\ai_engine.cpp -o obj\ai_engine.o

# resources
& 'toolchain\root\ucrt64\bin\windres.exe' src\app.rc -o obj\app_res.o -I src -c 65001

# link
& '.\build_inc.ps1'

# package (~4-5 min, about 230 MB output)
& 'tools\innosetup7\ISCC.exe' 'DajuSetup.iss'
```

## Pitfalls

**Compile separately.** With 4 GB of RAM, compiling all translation units in one g++ invocation makes the linker run out of memory. The script compiles and links per unit and skips unchanged ones by mtime.

**Quit the running instance before linking.** The link step rewrites the exe; if an instance (or its WebView2 child) is alive the write fails. Stop the pet, wait a few seconds, then link.

**`EBWebView\lockfile`.** A hard kill of the WebView2 runtime leaves the lock held briefly. Deleting it immediately and starting again yields `ctl failed hr=0x800700AA`. Wait five to six seconds.

**125% scaling.** Scaling is not a cosmetic issue here: `GetWindowRect` from a DPI-unaware process returns virtualised values, so any geometry check done from plain PowerShell is misleading. Use a DPI-aware process, or `PrintWindow(PW_RENDERFULLCONTENT)`, when verifying window and WebView2 bounds.

**Version metadata.** The installer's file properties do not come from the compiler. Bump `kAppVerStr` in `main.cpp`, the four-part tuple and string values in `app.rc`, and the `MyAppVersion` / `VersionInfoVersion` entries in `DajuSetup.iss`, then rebuild resources before linking.

**Installer size.** The package embeds the WebView2 runtime to make offline installs possible, which is why it is around 230 MB. It is never committed to git.
