# Search for Windows — prototype

Phase 0 implementation per `../WINDOWS11-PLAN.md` (v5). The macOS app in
`../Sources` is untouched; everything Windows lives here.

## Build

Prereq: VS2022 Build Tools with `VC.Tools.x86.x64` + a Windows 11 SDK.

```powershell
.\build.ps1        # downloads pinned WebView2 SDK 1.0.4443.33 once, builds Release x64
```

## Run

```powershell
.\build\SearchProto.exe            # interactive prototype (tabs, private tabs, find)
.\build\SearchProto.exe --bench https://example.com .\build\out.json   # headless-ish probe + PNG
```

Bench mode navigates, extracts `{href,title,ua,readyState,body text,video,WebGL renderer}`
as JSON, captures a PNG preview, logs ms timings to stderr, and exits.
`--private` runs the bench tab InPrivate.

## Measure

```powershell
.\tools\measure.ps1 -Seconds 10                                  # idle owned-tree Private Bytes / Working Set
.\tools\measure.ps1 -Seconds 10 -Url https://example.com         # with a loaded page (bench mode)
python .\bench\compat.py                                        # S1 compatibility matrix (13 sites)
```

Private measurements never leave this machine except as numbers in reports;
no credentials are entered, captured, or logged by the harness — auth pages
are classified from page text only.
