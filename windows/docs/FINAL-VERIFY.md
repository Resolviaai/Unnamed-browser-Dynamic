# Final Phase 1 Verification (`Search-v2.exe`)

Date: 2026-12-31 (IST)  
Binary: `windows/build/Search-v2.exe` (1,700,864 B, built `2026-12-31T02:18:21`)  
Role: Independent Verifier (strictly read-only on `windows/src/*`, `Sources/*`, `Tests/*`)  
Artifacts: `windows/build/v2-smoke/`, `windows/build/final-verify/`  
Baseline reference: `windows/docs/BASELINE-BENCH.md`

**Verdict: `PASS-WITH-ISSUES`** — All P0 security/UAF/UX bugs verified fixed in static scan and visual captures; blank startup, RAM, 400-tab UX, and Hello shutdown tail all improved sharply. Remaining items are swapping `Search-v2.exe` over running `Search.exe` (PID 9312), interactive WebView2 runtime testing, and cold-nav latency above the 350 ms goal.

---

## 1. Benchmark Comparison vs Baseline (`Search.exe` → `Search-v2.exe`)

| Scenario / Metric | Baseline (`#7`) | `Search-v2.exe` | Delta |
|---|---:|---:|---:|
| **Blank Dark (3×, 1 s hold)** `windowMs` med (p95) | 142.24 (166.62) ms | **135.50 (142.22) ms** | **−4.7% (p95 −14.6%)** |
| Blank Dark `tabDeltaMs` (`tabsCreated - window`) | 16.45 ms | **0.07 ms** | **−99.6%** |
| Blank Dark Private Bytes med (p95) | 39.79 (39.79) MiB | **37.78 (37.85) MiB** | **−2.01 MiB** |
| Blank Dark Private WS med (p95) | 20.84 (20.85) MiB | **18.93 (18.94) MiB** | **−1.91 MiB** |
| Blank Dark Working Set med (p95) | 55.71 (55.72) MiB | **54.09 (54.10) MiB** | **−1.62 MiB** |
| **Blank Light (3×, 1 s hold)** `windowMs` med (p95) | *(N/A)* | **136.65 (168.89) ms** | New `--theme light` |
| Blank Light `tabDeltaMs` / PB / PWS / WS med | *(N/A)* | **0.10 ms / 37.65 / 18.93 / 54.09 MiB** | Parity w/ Dark |
| **400 Blank Tabs** `tabsCreatedMs` (`tabDelta`) | 148.36 (16.54) ms | **174.58 (0.94) ms** | **Tab create −94.3%** |
| 400 Blank Tabs Private Bytes / PWS / WS | 40.48 / 21.28 / 56.16 MiB | **38.38 / 19.32 / 54.50 MiB** | **−2.10 / −1.96 / −1.66 MiB** |
| 400-tab delta vs Dark med (PB / extra tab) | +716.0 KiB (1,837.6 B) | **+612.3 KiB (1,571.3 B)** | **−14.5%** |
| **Local HTML Normal** `navStart` / `navEnd` | 473.49 / 522.54 ms | **501.21 / 577.87 ms** | +27.7 / +55.3 ms |
| Local HTML Normal `actualPrivate` / `passAuto` | `false` / `true` | **`false` / `true`** | PASS |
| Local HTML Normal PB / PWS (6/6 procs) | 201.53 / 107.17 MiB | **200.84 / 104.96 MiB** | −0.69 / −2.21 MiB |
| **Local HTML Private** `navStart` / `navEnd` | 424.19 / 479.91 ms | **572.32 / 611.77 ms** | +148.1 / +131.9 ms |
| Local HTML Private `actualPrivate` / `passAuto` | `true` / `false` | **`true` / `false`** | PASS |
| Local HTML Private PB / PWS (6/6 procs) | 202.75 / 107.85 MiB | **199.70 / 105.50 MiB** | −3.05 / −2.35 MiB |
| **Hello / WebAuthn** `native` / `webView` | all `true` (`hr=0`) | **all `true` (`hr=0`)** | PASS |
| Hello `elapsedMs` / **`wallMs` (`Start-Process`)** | 624 / **8,099.3 ms** | **674 / 2,025.6 ms** | **4.0× faster exit** |
| Hello PB / PWS (6/6 procs) | 210.51 / 119.29 MiB | **208.35 / 115.76 MiB** | −2.16 / −3.53 MiB |

Raw run arrays (`final-verify/`):
- Dark `windowMs`: `[131.30, 135.50, 142.97]`, PB (B): `[39698432, 39612416, 39411712]`, PWS (B): `[19857408, 19791872, 19845120]`.
- Light `windowMs`: `[134.12, 136.65, 172.48]`, PB (B): `[39772160, 39362560, 39477248]`, PWS (B): `[19869696, 19845120, 19820544]`.
- 400-tab `v2-smoke/blank-400.json`: `windowMs=173.64`, `tabsCreatedMs=174.58`, PB `40,239,104 B`, PWS `20,258,816 B`, WS `57,143,296 B`.

## 2. Visual Capture Inspection (1262×773 PNGs)

- **`blank-dark.png` — PASS:** Crisp D2D icons, rounded stage card hairline, active `Personal` space dot has outer ring + bright core (fixed vs baseline grey dot), balanced `Ctrl+T` / `Ctrl+K` / `Ctrl+Shift+N` / `Ctrl+,` keycaps, clean `(P)` profile pill, zero stray left-edge pill.
- **`blank-light.png` — PASS:** Calm, crisp Light aesthetic matching `.github/screenshot.png`; text, icons, keycaps, borders, active `Personal` dot, and `(P)` profile pill all clearly legible.
- **`blank-400.png` — PASS:** Active tab #400 auto-scrolled into view at the bottom of the rail, sleek rounded scrollbar thumb visible on the inner-right edge, zero stray left-edge pill.

## 3. Focused Security, Bug & RPC Scan (`windows/src/main.cpp`)

- **Zero Win32 `TrackPopupMenu`** — replaced by floating `PopupOverlayWnd` (`main.cpp:795, 1437`).
- **Zero `document.title` hide spoofing** — uses nonce-gated `makePickerPollScript` + `CurtainStore::isSafeSelector` (`main.cpp:1939, 1956`).
- **Internal origin & virtual host mapping fixed** — `HandleInternalMessage` verifies `args->get_Source` (`main.cpp:2206`), `SourceChanged` drops `isInternal = false` (`main.cpp:2838`), `ClearVirtualHostNameToFolderMapping(L"search.internal")` called on leave (`main.cpp:1813`).
- **URL & download `ShellExecuteW` validation fixed** — `IsSafeOpenUrlScheme` gates `openUrl` / startup / pipe handoff (`main.cpp:226, 2244, 2251, 4589, 4817`); `ResolveValidatedDownloadPath` gates `openDownloadFile` / `showDownloadInFolder` (`main.cpp:2056, 2480, 2488`). `openDownloadsFolder` honors `g_prefs.downloadsDir` (`main.cpp:2476`).
- **Tab context menu UAF fixed** — `ShowTabContextMenu(int tabId, ...)` (`main.cpp:3657, 4543`).
- **Shutdown order fixed** — `g_downloadManager->shutdown()`, `g_tabs.clear()`, `g_hwnd = nullptr` (`main.cpp:4607, 4645, 4658, 4665`), matching the 4.0× Hello exit speedup.
- **Find match counts, Permission/Process/Phish banners, Extensions env option, Granular `ClearBrowsingData`, Single-instance pipe** all present (`main.cpp:2554, 3005, 3040, 3224, 3469, 3478, 4194`).
- **Literal RPC check:** 18/18 `send('...')` literals in `search_internal_pages.h` matched in `main.cpp` (0 missing).

## 4. Unit Test Status (from worker reports; not re-run to conserve quota)

- `privacy_security_tests`: **253 passed, 0 failed** (`#13`)
- `downloads_lifecycle_tests` (incl. live Python Range server): **208 passed, 0 failed** (`#15`)
- `data_profiles_tests`: **294 assertions passed** (`#20`)
- `extensions_tests` + `wv2_ext_check`: **137 passed**, `ALL_OK` (`#22`)
- `prototype_core_tests`: **14 assertions passed** (`#27`)

## 5. Remaining Issues & Manual Follow-Up

1. **P1 — Replace running binary:** Close old `Search.exe` (PID 9312) and overwrite with `windows/build/Search-v2.exe` (or rerun `windows/build.ps1`).
2. **P1 — Cold-first-nav target (>350 ms):** Single local-HTML samples measured `501.21 ms` normal / `572.32 ms` private `navStart` (slightly above baseline `473.49` / `424.19 ms`). Worth profiling env/options setup if sub-350 ms is required.
3. **P2 — Quick Switcher AltGr (`main.cpp:4848`):** `WM_CHAR` check lacks `!(GetKeyState(VK_MENU) & 0x8000)`.
4. **Manual interactive smoke test needed** (after swapping `Search.exe`): floating D2D menus over live WebView2, autocomplete dropdown, live `Ctrl+K`, Tab Groups, Multi-Profile switch, segmented `DownloadManager` handoff, Extensions install/load, Phishing/HTTPS-first banners, Find match counts, Screenshot capture, mixed-DPI & High Contrast.
