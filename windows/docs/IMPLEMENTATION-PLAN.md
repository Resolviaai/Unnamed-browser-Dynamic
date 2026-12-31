# Search for Windows — Production Implementation Plan

Date: 2026-12-31
Owner: `@architect`
Scope: `windows/` only (`Sources/` and `Tests/` remain an immutable upstream mirror).
Companion runtime audit: `windows/docs/BASELINE-BENCH.md` (owned by `@verifier`).
Installed toolchain verified on disk: MSVC 19.44.35230 x64, Windows SDK 10.0.26100.0, WebView2 SDK `1.0.4443.33` (`windows/.sdk/webview2-1.0.4443.33`), Evergreen runtime `159.0.4402.78`.

---

## 1. Priorities, Scope & Design North Star

### 1.1 Priority Order
1. **Ultra-fast startup & navigation** — deferred WebView2 environment creation (never at blank launch; pre-warm on first omnibox keydown), single-instance named-pipe handoff, zero synchronous disk I/O on the UI thread or request callbacks.
2. **Zero-stutter smooth UI + micro-animations + high refresh rate** — Direct2D/DirectWrite chrome paced by `FramePacer` at display refresh rate while animating, **0 shell timers / ~0% CPU at rest**, exact `Motion` constants ported from `Sources/Search/Design.swift` (`glide` 0.34/0.82, `settle` 0.30/0.86, `quick` 0.14 s, `turn` 0.14 s, `give` 0.97, `fold` out 0.14/0.86 & in 0.13/1.0, respecting `SPI_GETCLIENTAREAANIMATION` / Reduce Motion).
3. **Minimal Search-grade UI/UX** — visual parity with `.github/screenshot.png` and `Sources/Search/Design.swift`: quiet neutral frame (`#f4f4f4` light / `#131313` dark), 4-column pinned letter/icon tiles (`tile` fill), compact 28 px rows with subtle `wash` active pill, hairline vertical divider or 8 px rounded card edge, pure canvas (`#ffffff` / `#1c1c1c`), bottom utility foot, zero decorative emojis, zero Win32 dotted focus rectangles.
4. **Ultra-low RAM / CPU / GPU / storage** — shared WebView2 environment across all profiles, 5-state RAM-aware tab lifecycle (`Unloaded` / `Active` / `Background` / `Suspended` / `Discarded`), >2 GB inactive renderer watchdog, compact history/download storage, bounded LRU caches, zero idle polling.
5. **Multi-tab reliability** — space-scoped navigation, collapsible colored tab groups, 2–4 pane split view, safe close/reopen/drag/capture cancellation, single `AttachPolicies` factory.
6. **Privacy & security** — strictly isolated `TabPrivacy::Private` (immutable constructor flag, never persisted), expanded zero-alloc `Shield`, local-only phishing/homograph checks, click-ID stripping, GPC header, HTTPS-first with HTTP fallback, third-party cookie controls, per-site `permissions.json`, hardened DPAPI vault + Windows Hello verification, zero XSS / zero Curtain-spoof in `search.internal`.
7. **Website compatibility** — public WebView2 settings APIs only (no production Chromium flags), native PDF, HTML5 PiP, WebAuthn/passkeys, honest handling of Google embedded-webview OAuth policy.
8. **Native Windows integration** — PerMonitorV2 DPI, DWM dark mode + rounded corners, single-instance named pipe, `FOLDERID_Downloads`, placement restore, native Win32 context menus, `CapturePreview` PNG save/clipboard, `WM_ENDSESSION` flush.
9. **Session & crash recovery** — PID-unique temp files + `FlushFileBuffers` + `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)` debounced atomic saves, full `COREWEBVIEW2_PROCESS_FAILED_KIND` handling with in-tab recovery banner.
10. **Keyboard navigation** — single unified shortcut table covering blank tab, `EDIT` controls, Quick Switcher, and WebView2 `AcceleratorKeyPressed`, no dead commands, no unexpected webpage shortcut hijacks.

### 1.2 Scope Decision (Include vs. Skip / Defer)

| Item | Decision | Rationale |
|---|---|---|
| Shared WebView2 env + `put_ProfileName` profiles | **INCLUDE (P0)** | Avoids extra browser-process collections per profile (`WINDOWS11-PLAN.md` §4.3). |
| 5-state adaptive lifecycle (`Low` + `TrySuspend` + Discard) | **INCLUDE (P0)** | RAM budget scaling + audio/download/form/keep-awake protection + >2 GB watchdog. |
| Async init & deferred env pre-warm | **INCLUDE (P0)** | Keeps blank launch shell-only (~20–30 ms window, ~1.7 MiB Private Bytes per S1 notes). |
| Crash recovery UI (`ProcessFailed` kinds) | **INCLUDE (P0)** | Current toast-only handler leaves crashed tabs and dead browser processes unrecoverable. |
| Native Direct2D/DirectWrite UI + micro-animations | **INCLUDE (P0)** | Matches `Design.swift`, zero extra renderer, crisp HiDPI icons. |
| PerMonitorV2 DPI + window mgmt (single-instance pipe, DWM, fullscreen, placement restore) | **INCLUDE (P0)** | Prevents two instances corrupting `session.json` / WebView2 UDF. |
| High-refresh `FramePacer` (zero idle timers) | **INCLUDE (P0)** | Smooth 60/120/144/240 Hz motion with 0% shell CPU at rest. |
| Navigation handling (HTTPS-first + error pages + phishing interstitial) | **INCLUDE (P0)** | Real error recovery + local anti-phishing without network leak. |
| Memory monitoring (on-demand Settings + bench) | **INCLUDE (P1)** | Zero idle polling; exact owned-PID sampling when requested. |
| Unthrottled parallel WinHTTP range downloader + WebView2 fallback | **INCLUDE (P1)** | Pause/resume via `.searchdl` sidecar, adaptive 1–16 connections, zero RAM bloat. |
| Permission delegation (`permissions.json`) | **INCLUDE (P1)** | Real `PermissionRequested` handler covering all WebView2 kinds + HTTP downgrade allowlist. |
| Minimal internal CDP only | **INCLUDE (P1)** | Built-in F12 DevTools window only; **no** exposed remote-debugging port. |
| Native context menus | **INCLUDE (P1)** | Fast, theme-consistent, accessible, zero HTML overlay cost. |
| Crash-safe atomic session persistence | **INCLUDE (P1)** | `FlushFileBuffers` + unique `.tmp` + `MOVEFILE_WRITE_THROUGH` + `WM_ENDSESSION`. |
| **Composition rendering** (`DirectComposition` / visual hosting) | **DEFER** | Avoids HWND airspace/IME/accessibility complexity in v1; revisit only if MPO 4-pane resize bench shows frame drops. |
| **Native Windows Toast notifications** | **DEFER** | Unpackaged Win32 apps need Start-menu shortcut + AUMID + COM activator; defer to MSIX packaging phase (Phase 5). WebView2 continues handling web notifications in-page. |
| **WebView2 browser extensions (MV3)** | **DEFER (Phase 4)** | `ICoreWebView2Profile7::AddBrowserExtension` lacks built-in popup/toolbar UI and carries MV3 worker RAM/write risks (`#2592`, `#2858`, `#2932`). |
| **Native AI integration** | **SKIP** | Conflicts with minimalism, ultra-low RAM, and zero-telemetry guarantees. |

---

## 2. Current State Audit & Measured Baseline

Source files inspected (read-only): `windows/src/{main.cpp, d2d_chrome.h, design_tokens.h, native_sidebar.h, prototype_core.h, search_data.h, search_prefs.h, search_internal_pages.h, search_shield.h, search_scripts.h, app.manifest, search.rc}`, `windows/build.ps1`, `windows/tools/{extract_scripts.py, chunk_literals.py, measure.ps1}`, `windows/tests/{prototype_core_tests.cpp, hello/index.html}`, `windows/bench/{compat.py, local_bench.py, phase0_shell_bench.py}`, `windows/docs/{PHASE0-S1.md, REGRESSION-MATRIX.md, BASELINE-BENCH.md}`, `WINDOWS11-PLAN.md`, `.github/screenshot.png`, `Sources/Search/{Design.swift, TabGroup.swift}`.

### 2.0 Measured Baseline (`windows/docs/BASELINE-BENCH.md`)

Host: Windows 11 Build 26300 x64, Ryzen 5 5600H (12 logical CPUs), 23.35 GiB RAM, 1920×1080 @ 60 Hz (125% scaling), `AppsUseLightTheme=0`, WebView2 `159.0.4402.78`, `Search.exe` (864,768 B).

| Scenario | Key Baseline Metrics | Gap vs Target / Regression |
|---|---|---|
| Blank idle (3 runs, 1 s hold) | `windowMs` **142.24 ms** (p95 166.62 ms); PB **39.79 MiB**; PWS **20.84 MiB**; WS 55.71 MiB; `envMs=0` (1/1 proc) | **4.8× slower & 22× more PB** than GDI `SearchProto` (29.73 ms / 1.80 MiB); exceeds ≤30 MiB blank PB target. |
| 400 blank tabs (`--tabs 400`) | `tabsCreatedMs` **148.36 ms** (+16.54 ms delta); PB **40.48 MiB** (+716 KiB, **1,837.6 B/tab**); PWS 21.28 MiB (+448 KiB) | Lazy RAM/time budget passes easily; **UX fail**: active tab #400 scrolled off-screen, no scrollbar/fade (`blank-400.png`). |
| Local HTML — Normal (`amazon-search.html`) | `windowMs` 151.17 ms, `envMs` 157.25 ms, `ctrlMs` 465.40 ms, `navStartMs` **473.49 ms**, `navEndMs` 522.54 ms; PB **201.53 MiB**, PWS 107.17 MiB, WS 387.03 MiB (6/6 procs); `actualPrivate=false`, `passwordAutosave=true` | `navStartMs` misses ≤350 ms cold-first-nav target; D2D baseline adds +~43.7 MiB PB vs `SearchProto`. |
| Local HTML — Private (`amazon-search.html`) | `windowMs` 112.55 ms, `envMs` 117.56 ms, `ctrlMs` 416.16 ms, `navStartMs` **424.19 ms**, `navEndMs` 479.91 ms; PB **202.75 MiB**, PWS 107.85 MiB, WS 387.88 MiB (6/6 procs); `actualPrivate=true`, `passwordAutosave=false` | Mode flags verified; simultaneous isolation still untested (`V09`). |
| Hello / WebAuthn (`search-hello.test`) | `nativeAvailable=true` (`hr=0`), WebView `secure/webAuthn/platform/conditional` all `true`; `elapsedMs` **624 ms**, **`wallMs` 8,099.3 ms**; PB 210.51 MiB | **~7.48 s post-`BenchFinish` shutdown tail** when closing immediately after `Runtime.evaluate`. |
| Visual / WCAG static audit | `blank-1.png`: active `Personal` dot neutral grey vs saturated blue inactive `Work` dot; Light capture blocked (bench skips `prefs.json`, no `--theme` flag) | Light WCAG AA **fails**: `muted/frame` **4.31:1**, internal `--muted/--frame` **4.31:1**, `unsafe/frame` **4.48:1** (<4.5:1). |

### 2.1 Existing Working Features
- Release C++20 Win32 + Direct2D/DirectWrite + WebView2 build (`windows/build.ps1:1-51`) with embedded `PerMonitorV2` + `longPathAware` manifest (`windows/src/app.manifest:19-20`) and icon resource (`windows/src/search.rc:1`).
- Deferred WebView2 environment creation triggered by non-blank navigation or first character typed in address bar (`windows/src/main.cpp:1214-1215`, `main.cpp:1605-1610`).
- Immutable `bool isPrivate` on `Tab` (`main.cpp:94`) with pre-navigation `get_IsInPrivateModeEnabled` verification that rejects mismatches instead of silently falling back to Normal (`main.cpp:1182-1192`).
- Design token port matching `Design.swift` light/dark/high-contrast + space tint washes (`windows/src/design_tokens.h:1-203`).
- Core D2D chrome: sidebar, top strip toggle, foldable sidebar, pinned squares grid, spaces dots strip, bookmarks bar, rounded card stage, blank-tab omnibox + 4 themes, find bar shell, Quick Switcher overlay (`windows/src/d2d_chrome.h:1-868`).
- `search.internal` virtual-host settings/tools UI (`windows/src/search_internal_pages.h:1-646`) with 12 settings sections, bookmarks, history, downloads, passwords, archive, import.
- Basic domain blocker (`windows/src/search_shield.h`, 149 lines, ~130 domains) + click-ID stripper + `Sec-GPC: 1` header (`main.cpp:866-875`).
- Basic DPAPI `CryptProtectData` / `CryptUnprotectData` password vault with `WebAuthNIsUserVerifyingPlatformAuthenticatorAvailable` probe and Chrome/Edge/Brave/Firefox CSV import (`windows/src/search_data.h:380-554`).
- Basic `MemoryUsageTargetLevel=LOW` on inactive tab switch (`main.cpp:1311-1314`).
- User-initiated popup deferral reusing opener's `isPrivate` flag (`main.cpp:1022-1030`).
- Verbatim `Reader.swift` extraction (with CSS dark-mode bug noted below) and basic PiP / Dusk / element picker scripts (`windows/src/search_scripts.h`).
- Existing Phase 0 S1 core assertions (`windows/tests/prototype_core_tests.cpp`, 14 assertions) and benchmark harness (`windows/bench/phase0_shell_bench.py`).

### 2.2 Bugs, Security Vulnerabilities, Races, Leaks & UI-Thread Blocks

#### P0 — Security / Crashes / Data Corruption / Broken Core
| ID | Location | Issue | Fix Owner |
|---|---|---|---|
| **BUG-01** | `windows/src/search_internal_pages.h:412,493-495,527-528,542-543,552-553,561-562` | **Stored XSS / JS breakout & broken Windows Download buttons in `search.internal`.** `esc()` escapes HTML entities (`&<>"'`), which the HTML parser decodes *before* evaluating `onclick="send('openUrl',{url:'${esc(b.url)}'})"`. Windows `\` paths (`C:\Users\...`) corrupt every Downloads `Open`/`Show` button; `'`, `\`, or newlines break out of JS string literals with `chrome.webview.postMessage` privileges (`openDownloadFile`, `deletePassword`, etc.). | `search_internal_pages.h` (use `data-*` attributes + delegated `addEventListener`, never inline JS interpolation). |
| **BUG-02** | `windows/src/main.cpp:995-1003`, `search_scripts.h:529-531` | **Element-picker spoof / arbitrary CSS injection.** Any website can set `document.title = "__SEARCH_HIDE__:* { display:none!important }"` (or `body`) and `main.cpp:995` blindly writes it to `hidden.json` and injects it without checking whether the picker was active on that tab or sanitizing the selector. | `main.cpp` (require `tab->pickerActive` token + validate/escape selector; move picker return to explicit nonce-gated channel / validated script result). |
| **BUG-03** | `windows/src/main.cpp:695-741,826-828,978` | **Internal-to-web privilege leak & unvalidated RPCs.** (a) `openUrl` (`newTab:false`) skips `NormalizeAddress`/`MapSpecialHosts`/`SyncChromeAndLayout`/`ScheduleSessionSave`, allows `javascript:`/`file:`/`data:`/`search://`, and **never clears** `search.internal` virtual-host mapping (`main.cpp:1154`). (b) `SourceChanged` (`main.cpp:978`) returns early when `tab->isInternal` is `true`, leaving `IsWebMessageEnabled(TRUE)` active if navigated out! (c) `HandleInternalMessage` checks `webview->get_Source` (`main.cpp:697`) instead of sender frame `args->get_Source`. (d) `openDownloadFile` / `showDownloadInFolder` (`main.cpp:826-828`) pass arbitrary strings directly to `ShellExecuteW` without checking membership in `g_downloads`. | `main.cpp` (scheme allowlist `http/https`, unmap `search.internal` or use fresh WebView, stop early return in `SourceChanged`, verify `args->get_Source`, validate download IDs against `DownloadManager`). |
| **BUG-04** | `windows/src/main.cpp:1084-1089` | **No real crash recovery.** `add_ProcessFailed` ignores `get_ProcessFailedKind()`. `BROWSER_PROCESS_EXITED` leaves `g_env` permanently dead; `RENDER_PROCESS_EXITED` shows only a 3.2 s toast with no reload banner; `RENDER_PROCESS_UNRESPONSIVE` offers no Wait/Kill control. | `main.cpp` + `d2d_chrome.h` |
| **BUG-05** | `windows/src/main.cpp:1078-1082` | **No real permission handler.** Outside `g_bench`, `add_PermissionRequested` returns `S_OK` untouched with no policy store, no prompt, no persistence, no per-site override. | `privacy-sec` (`search_permissions.h`) + `main.cpp` + `d2d_chrome.h` |
| **BUG-06** | `windows/src/main.cpp:931-932` | **Synchronous UI-thread disk write on every page load.** `SaveHistory()` serializes and writes up to 5,000 JSON entries with `MOVEFILE_WRITE_THROUGH` on the main UI thread inside every `NavigationCompleted`. | `search_data.h` + `main.cpp` (debounced async/compact append store, flush on idle/exit). |
| **BUG-07** | `windows/src/search_data.h:389-500`, `main.cpp:85,754`, `search_internal_pages.h:624-627` | **Password Vault security & UX bugs.** `matchingHost()` (`L482`) ignores scheme (HTTPS-to-HTTP credential leak) and fails to lowercase bare hostnames without `://`; no optional DPAPI entropy; plaintext `std::wstring password` buffers are never `SecureZeroMemory`'d on erase/destruction; `SaveVault()` return value ignored (`main.cpp:85`); `importCsv` (`L500`) splits on `\n` (breaks quoted multiline & UTF-8 BOM); clicking **Hide** on an already-revealed password re-prompts Windows Hello! | `privacy-sec` (`search_vault.h`) + `search_internal_pages.h` + `main.cpp` |
| **BUG-08** | `windows/src/search_shield.h:67-146` | **Shield PSL bypass, case bypass & hot-path heap alloc.** Naive `lastTwo()` treats `evil.co.uk` and `bank.co.uk` (`.com.au`, `.co.jp`, `.org.in`) as same-site; `hostSpan` does not lowercase (`DOUBLECLICK.NET` bypasses); `blockedDomains_.contains(std::wstring(cur))` allocates per suffix; `stripClickIds` is case-sensitive (`UTM_SOURCE` passes). | `privacy-sec` (`search_shield.h`) |
| **BUG-09** | `windows/src/search_prefs.h:293-305` | **Non-durable / racy `WriteFileAtomic`.** Uses `std::ofstream::flush()` (no OS `FlushFileBuffers`!) and a fixed `path + ".tmp"` name that races if two writers touch the same file; leaves orphan `.tmp` on failure. | `search_prefs.h` (Win32 `CreateFileW` + `WriteFile` + `FlushFileBuffers` + PID/tid/counter `.tmp` + cleanup on error). |
| **BUG-33** | `windows/src/main.cpp:1461-1485` | **UAF dangling reference in `ShowTabContextMenu`.** Holds raw `auto& t = g_tabs[tabIdx];` across `TrackPopupMenu(...)` modal message loop; any tab close/insert/reorder via IPC, timer, popup, or `ProcessFailed` invalidates `t` before `cmd == 1..4` executes. Also `cmd == 3` (`Split with active pane`) sets `g_splitTabId` without calling `EnsureTabWebView(t.get())`. | `main.cpp` (capture `int tabId = g_tabs[tabIdx]->id;` and re-resolve with `FindTab(tabId)` after `TrackPopupMenu`, calling `EnsureTabWebView` on split). |
| **BUG-34** | `windows/src/search_internal_pages.h:307` | **Broken Settings "Tab layout" segmented control.** `segRow(..., [['true','Sidebar'],['false','Top strip']], ...).replace("'true'",'true').replace("'false'",'false')` leaves `STATE.prefs.sidebar` boolean vs string option values `'true'`/`'false'`, so neither button ever highlights active. | `search_internal_pages.h` (match typed boolean or use `'sidebar'`/`'top'` mapped cleanly). |

#### P1 — Functional Bugs, Races, Leaks & Visual Glitches
| ID | Location | Issue | Fix Owner |
|---|---|---|---|
| **BUG-10** | `windows/src/search_scripts.h:8` | **Reader dark mode broken on light OS.** `:root[data-office-look=dark]{}` is empty because `windows/tools/extract_scripts.py:13-19` failed to substitute the Swift `dark` CSS variable into the `[data-office-look=dark]` selector. | `search_scripts.h` / `extract_scripts.py` |
| **BUG-11** | `windows/src/search_scripts.h:388-468` | **`kCurtainMarks` and `kCurtainPattern` double-escaped and unused.** Literal `\\s`, `\\n`, `\\/`, `\\*` inside raw string literals produce invalid JS regexes (`extract_scripts.py:32` only unescaped `script_js`). | `extract_scripts.py` / `search_scripts.h` |
| **BUG-12** | `windows/src/main.cpp:856` | **Unfiltered `WebResourceRequested` IPC overhead.** `AddWebResourceRequestedFilter(L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL)` sends cross-process IPC for every `data:`, `blob:`, and `search.internal` request (domain/case/alloc fixes tracked under `BUG-08`). | `main.cpp` (filter `http://*`, `https://*` only; skip internal tabs). |
| **BUG-13** | `windows/src/main.cpp:865` | **Stale `pageHost` + unbatched `blockedCount++`.** `HostOfUrl(tab->url)` can lag redirects during top-level navigation; `blockedCount` never refreshes live chrome badge. Also registers `AddWebResourceRequestedFilter(L"*", ...)` on internal tabs unnecessarily. | `main.cpp` |
| **BUG-14** | `windows/src/main.cpp:1686-1691` | **Split View silent failure with 1 tab.** When `tabsNewPlace == "top"`, `CreateTab` inserts at index 0 and selects it, then `g_splitTabId = g_tabs.front()->id` selects the *active* tab itself, so `sec == at` and split stays off. | `main.cpp` |
| **BUG-15** | `windows/src/main.cpp:1384-1399` | **Find bar missing match count, incremental find, and cleanup.** Never hooks `ICoreWebView2Find::add_MatchCountChanged` / `add_ActiveMatchIndexChanged`, never calls `find->Stop()` on close (`main.cpp:1580,1891`), never updates on typing. | `main.cpp` + `d2d_chrome.h` |
| **BUG-16** | `windows/src/main.cpp:453,1782` | **Redundant synchronous D2D renders.** `SyncChromeAndLayout()` calls `g_renderer.render()` directly outside `WM_PAINT`, and `WM_PAINT` calls it again with zero dirty-rect or resize throttling (`BeginDeferWindowPos`). | `main.cpp` + `d2d_chrome.h` |
| **BUG-17** | `windows/src/main.cpp:1601,1849-1895` | **`WM_KILLFOCUS` layout-shift race on toolbar click.** Clicking `AddrSiteCard` or `AddrBookmark` while `g_addrEdit` is focused triggers `WM_KILLFOCUS` -> hides edit + re-lays out hit rects before `WM_LBUTTONDOWN` resolves. | `main.cpp` |
| **BUG-18** | `windows/src/main.cpp:1798-1812,1908-1912` | **Sticky drag capture.** Missing `WM_CAPTURECHANGED` / `WM_CANCELMODE` leaves `g_draggingSide` or `g_draggingSplit` stuck `true` if Alt+Tab or a popup steals capture. | `main.cpp` |
| **BUG-19** | `windows/src/main.cpp:1645-1646,2097-2100` | **Cross-space tab jumping.** `Ctrl+1..9`, `Ctrl+Tab`, and `Ctrl+Shift+Tab` iterate `g_tabs` instead of visible tabs in the active space. | `main.cpp` |
| **BUG-20** | `windows/src/main.cpp:1100-1125,1575-1591,2076-2106` | **Triplicated shortcut tables & AltGr bug.** `Ctrl+1..9` dead when page has focus; `Ctrl+Shift+C/V`, zoom, and `Alt+Left/Right` missing on blank tab; `EditProc` checks `GetKeyState(VK_CONTROL) < 0` without `!alt` (breaks European `AltGr` typing); `Ctrl+H` missing in `EditProc`; `CMD_MUTE_ACTIVE` (`main.cpp:222`) never handled; `Ctrl+S` hijacks webpage Save. | `main.cpp` (single `DispatchShortcut(vk, ctrl, shift, alt, ctx)` function). |
| **BUG-21** | `windows/src/main.cpp:1222` | **Hardcoded single profile (`L"Default"`).** Zero multi-profile UI, creation, switching, deletion, or per-profile store scoping. | `search_prefs.h` + `search_data.h` + `main.cpp` + `d2d_chrome.h` |
| **BUG-22** | `windows/src/main.cpp:825,1036-1075` | **Downloads bugs.** Ignores `g_prefs.downloadsDir` and `downloadsAsk`; uses `CSIDL_PROFILE/Downloads` instead of `FOLDERID_Downloads`; unpersisted across restarts; no pause/resume/cancel/retry; no WinHTTP range engine. | `downloads-perf` (`search_downloads.h`) + `main.cpp` |
| **BUG-23** | `windows/src/main.cpp:2002` | **No single-instance mutex or named-pipe URL handoff.** Second process races on `prefs.json`, `session.json`, and WebView2 UDF. | `main.cpp` |
| **BUG-24** | `windows/src/main.cpp:838` | **Destructive all-or-nothing Clear Data.** Calls `ClearBrowsingDataAll()` (wipes saved passwords, autofill, history, cookies, site settings at once) instead of granular `ClearBrowsingData(COREWEBVIEW2_BROWSING_DATA_KINDS, ...)`. | `main.cpp` + `search_internal_pages.h` |
| **BUG-25** | `windows/src/main.cpp:537-554` | **Hello verification doesn't distinguish outcomes or check availability.** Calls `CredUIPromptForWindowsCredentialsW` blindly without calling `isHelloAvailable()` first or surfacing `Verified / Cancelled / Unavailable / Error`. | `privacy-sec` (`search_vault.h`) + `main.cpp` |
| **BUG-26** | `windows/src/d2d_chrome.h:595` | **Stale brush color on loading spinner.** Calls `target_->DrawEllipse(..., brush_.Get(), 1.4f)` without setting `brush_->SetColor(...)`, painting spinner with whatever color the previous draw used. | `d2d_chrome.h` |
| **BUG-27** | `windows/src/main.cpp:444,1581,1695,1893,2065-2075`, `d2d_chrome.h:842-863` | **Quick Switcher keyboard trap, no filter, 8-row cap & stale index.** Opening via `Ctrl+K` while `g_addrEdit` is focused fails to blur/hide `g_addrEdit` (traps `Up/Down/Esc/Enter`); no text filter; hard-capped at 8 rows (tabs >8 & commands unreachable); raw `g_tabs[idx]` can drift; subtitle overlaps long titles on narrow windows. | `d2d_chrome.h` + `main.cpp` |
| **BUG-28** | `windows/src/search_internal_pages.h:241-244,516,538,633` | **Search inputs lose focus on input/toggle.** `setPref()` calls `render()` -> `renderRail()`, recreating `#railSearch`; Bookmarks/History `onSearchInput` calls `renderView()`, recreating the `<input>` on every keystroke! Also `All 14 Settings Sections` (`L277`) inaccurately states 14 when `SETTINGS_PAGES` (`L180`) has 12. | `search_internal_pages.h` |
| **BUG-29** | `windows/src/search_internal_pages.h:624-627` | **Missing `STATE.revealed` auto-clear.** Plaintext revealed passwords remain in JS memory indefinitely until manually hidden (and clicking Hide re-prompts Hello per `BUG-07`). | `search_internal_pages.h` |
| **BUG-30** | `windows/src/main.cpp:117,629-644,1055-1069,1789,1937-1949,2121-2122` | **Shutdown hazards, 7.48 s exit tail & dead `g_findBrush`.** `WM_DESTROY` never nulls `g_hwnd` or clears `g_tabs` immediately; `op->add_BytesReceivedChanged`/`StateChanged` never check `g_closing`; `WM_ENDSESSION` doesn't flush stores; `WM_CTLCOLOREDIT` returns `g_editBrush` for both controls; `hello-probe` blocked `8,099.3 ms` wall vs `624 ms` internal (~7.48 s teardown tail). | `main.cpp` |
| **BUG-31** | `windows/src/search_prefs.h:19,283,419,648` | **Unvalidated JSON/URL parsing & lossy UTF-8.** `Json::parse` never verifies EOF and `std::stod` accepts `1-2-3`; `NormalizeAddress` (`L419`) turns `javascript:a.b()` into `https://javascript:a.b()`; `ReadFileAll` has no max-size guard; no `MB_ERR_INVALID_CHARS` / `WC_ERR_INVALID_CHARS`; `getBool/getStr/getNum` conflate `Null` with missing (`#2920`); `applyKey` omits enum validation. | `search_prefs.h` |
| **BUG-32** | `windows/src/main.cpp:903-911` | **Click-ID redirect cancels & re-navigates without checking method/loop.** Could drop POST/referrer state or loop if normalization diverges; HTTPS-first (`g_prefs.privacyHttpsFirst`) is declared (`search_prefs.h:498`) and **never referenced** in `main.cpp`. | `main.cpp` |
| **BUG-35** | `windows/src/main.cpp:1310-1325`, `d2d_chrome.h:576-577` | **No active-tab auto-scroll or scrollbar thumb (`blank-400.png`).** `SelectTab` never scrolls `g_chrome.scrollY` into view; 384 off-screen tabs have zero scrollbar thumb or overflow fade indicator. | `d2d_chrome.h` + `main.cpp` |
| **BUG-36** | `windows/src/design_tokens.h`, `search_internal_pages.h` | **Light theme WCAG AA contrast failures & active Space dot prominence.** Static audit shows Light `muted/frame` **4.31:1**, internal `--muted/--frame` **4.31:1**, `unsafe/frame` **4.48:1** (all <4.5:1 AA); in `blank-1.png` neutral grey active `Personal` dot looks dimmer than blue inactive `Work` dot. | `design_tokens.h` + `search_internal_pages.h` + `d2d_chrome.h` |
| **BUG-37** | `windows/src/main.cpp:151-169,2038` | **Startup/RAM regression vs GDI baseline.** Blank `windowMs` jumped `29.73 ms -> 142.24 ms` (4.8×) and Private Bytes `1.80 MiB -> 39.79 MiB` (22×) from eager D2D/DXGI render target init; local first `navigationStartMs` (`473.49 ms` normal) exceeds ≤350 ms goal. | `d2d_chrome.h` + `main.cpp` (profile D2D/font/DXGI init, warm lazily, consider software/WARP or deferred DXGI swapchain check). |

#### P2 — UX Polish / Missing Capabilities / Dead Code
- `windows/src/d2d_chrome.h:95` — `ChromeState::pressed` declared, never populated or rendered.
- `windows/src/d2d_chrome.h:506` — empty `else if (st.addrEmpty)` stub.
- `windows/src/d2d_chrome.h:651-707` — `drawTopStrip` lacks bookmark icon, insecure lock, spaces indicator, pinned tabs, tab groups, horizontal scroll overflow, downloads/history/bookmarks triggers, profile switcher.
- `windows/src/d2d_chrome.h:709-720` — `drawBookmarksBar` estimates width by `22 + title.size() * 6.5f` instead of DirectWrite measurement, drops overflow silently with no `>>` menu, no folder dropdowns.
- `windows/src/d2d_chrome.h:820` — fragile `hi.key[0] == L'C' && hi.key[5] == L'S'` check for keycap width.
- `windows/src/d2d_chrome.h:197` — dead ternary `(m.cards ? 0.0f : 0.0f)`.
- `windows/src/design_tokens.h:14,19` — `kSideWidthMin` is `176` vs `Design.swift:283` `120` (narrow icon strip); `kCardRadius` hardcoded `10.0f` instead of nesting against window corner radius; missing `Motion` spring constants.
- `windows/src/native_sidebar.h` — dead legacy `ListView` header referencing deleted globals (`g_tabList`, `g_listCount`). Move to archive or remove.
- `windows/src/main.cpp:128,1129` — single reused `EventRegistrationToken token{}`; tokens never stored/unregistered. `EnsureInternalHostFiles()` rewrites `index.html` with `MOVEFILE_WRITE_THROUGH` on every internal tab instead of once per version.
- `windows/src/main.cpp:1753,1814-1820` — `WM_SIZE` lacks `wp == SIZE_MINIMIZED` guard (resizes D2D target to `0×0`); cursor set in `WM_MOUSEMOVE` instead of `WM_SETCURSOR` (flicker); `layout_.addrEditRect` only computed during `render()` (stale before first paint).
- `windows/src/search_data.h:16` — `NewUuid()` ignores `CoCreateGuid` `HRESULT`.
- `windows/src/main.cpp:1985` — 16+ persisted prefs have **zero runtime effect** (`quit.confirm`, `downloads`, `downloads.ask`, `downloads.open`, `tabs.closeGoesBack`, `tabs.keepWindow`, `tabs.dropOnto`, `search.suggest`, `search.customSuggest`, `hiding.shapes`, `wheel.zoom`, `keys.backspaceBack`, `links.peek`, `privacy.httpsFirst`, `notifications.ask`, `sidebar.icons`, `tabs.memory`, `update.install`).
- `windows/src/main.cpp:1503` — `bench` memory sampler misses Crashpad/helper processes not returned by `GetProcessInfos`.
- `windows/build.ps1:2,31,33,35` — missing `winhttp.lib` and `bcrypt.lib`; no `/guard:cf` hardening; `version.lib` unused; hardcoded SDK/VS `[17.0,18.0)`; no `-Tests` suite runner; no `-Prod` switch to compile out `--bench` (`WINDOWS11-PLAN.md` §4.10); unused `$SdkPackage` parameter.

### 2.3 Complete Feature Gap Matrix

| Requirement | Current Status | Gap to Production |
|---|---|---|
| Multi-tab | Working | Space-filtered cycling, pinned reorder, drag reorder, tab audio badge & mute command. |
| Tab groups | **Missing** | Collapsible colored headers + group bars (`TabGroup.swift` model), group create/rename/recolor/collapse/close-group, persistence per space/profile. |
| Vertical tabs + top strip + fold | Partial | Add narrow icon-strip mode (`120 px`), top-strip parity (pins, groups, scroll, bookmark icon, insecure lock, profile pill), animated fold. |
| Pinned tabs | Partial | Letter monogram fallback uses `title[0]` instead of host; add color dot/favicon cache, drag pin/unpin, middle-click close, retention priority. |
| Tab search / Quick Switcher | Stub | Add real typing filter input (`EDIT` / DirectWrite), fuzzy match across tabs + closed + bookmarks + history + commands, live keyboard nav. |
| Split view (2–4 panes) | 2-pane buggy | Fix 1-tab bug (`BUG-14`); generalize to 2/3/4-pane layouts (vertical, horizontal, 2x2 grid) with draggable dividers and active-pane focus ring. |
| Bookmarks (folders + bar + import/export) | Partial | Add hierarchical folder objects, bar folder dropdowns, `>>` overflow, Netscape HTML import/export + Chromium JSON export. |
| Browsing history (compact + search + clear) | Partial | Compact append/WAL or binary-framed NDJSON + in-memory host index, debounced bg save, prefix/substring search, TTL/size pruning, time-range clear. |
| Download manager | WebView2-only stub | Segmented parallel WinHTTP engine + WebView2 fallback, `.searchdl` resume, pause/resume/cancel/retry/open/show-in-folder, speed/ETA, toolbar popover. |
| Session restoration | Partial | Durable `FlushFileBuffers` atomic write, crash marker (`session.lock`), per-profile sessions, save split layout + tab groups + scroll metadata. |
| Recently closed tabs | Partial | Persist archive per profile (cap 50), preserve group/space/pinned metadata, restore at `Ctrl+Shift+T` & UI. |
| Private browsing | Verified isolated | Add private-window accent strip, test simultaneous normal+private cookie isolation & zero persistence across crash/restart/last-tab close. |
| Multiple profiles | **Missing** | Shared env + `put_ProfileName`, `ProfileStore` (create/rename/color/switch/delete via `ICoreWebView2Profile8::Delete`), per-profile stores & switcher UI. |
| Address bar + autocomplete dropdown | **Missing** | Scored local autocomplete (tabs, bookmarks, history, commands, bangs/keywords) + optional off-by-default engine suggest (never in Private). |
| Custom search engines | Single slot | Multi-engine list with name, keyword (`!gh`, `!w`), URL template, optional suggest template; CRUD in Settings. |
| Keyboard shortcuts | Fragmented | Unified table across Win32 + `EDIT` + WebView2; fix `Ctrl+1..9`, `CMD_MUTE_ACTIVE`, `Ctrl+S` conflict, `Backspace` back, `Ctrl+Wheel` zoom. |
| Find in page | Partial | `ICoreWebView2Find` match count (`1 / 7`) + `MatchCountChanged` + `ActiveMatchIndexChanged` + incremental find + `Stop()` on close + case toggle. |
| Reader mode | Buggy dark CSS | Fix `kReaderSheet` `[data-office-look=dark]` empty block (`BUG-10`), add font-size/theme bar or toggle toast. |
| PDF viewing | Default only | Explicit toolbar policy (`ICoreWebView2Settings7::put_HiddenPdfToolbarItems`), Print (`ShowPrintUI`), Save As / Print-to-PDF triggers in SiteCard/menu. |
| Picture-in-Picture | Basic script | Keep HTML5 PiP; verify YouTube/video controls, add fallback notification if blocked by site. |
| Screenshot capture | **Missing** | `ICoreWebView2::CapturePreview(PNG)` -> Save dialog (`ComDlg`) or Copy PNG to clipboard (`CF_PNG` / `CF_DIBV5`). |
| Per-site permissions | **Missing** | Real `PermissionRequested` handler backed by `permissions.json` + inline prompt bar + Settings editor + HTTP downgrade list. |
| Clear browsing data | All-or-nothing | Granular checkboxes mapping to `COREWEBVIEW2_BROWSING_DATA_KINDS` + Search history/downloads/archive/vault options + time range. |
| Ad & tracker blocking | Basic | 300+ curated domains, zero-alloc lookup, PSL-aware `isSameSite`, Adblock `||domain^` & `@@||domain^` rules, `%LOCALAPPDATA%\Search\filters.txt`. |
| HTTPS-first w/ HTTP fallback | **Missing** | Upgrade `http://` top-level navs when `privacyHttpsFirst` on; detect cert/connection failure; offer one-click fallback recorded in `permissions.json`. |
| Third-party cookie controls | **Missing** | `ICoreWebView2Profile3::put_PreferredTrackingPreventionLevel` + `WebResourceRequested` `Cookie` header stripping on third-party requests (see §5 limits). |
| Secure password storage | Partial | Hardened DPAPI + entropy + `SecureZeroMemory`, `PasswordMeta` split, scheme-safe matching, `BCryptGenRandom` generator, CSV export, `passwords.never`, `HelloStatus`. |
| Phishing / malicious-site protection | **Missing** | 100% local `Shield::checkUrl` (punycode/IDN homographs, brand lookalikes, IP-literal creds, `@` confusion, subdomain spoofing, blocklist) + full-stage warning interstitial. |
| Renderer crash recovery UI | Toast-only | Distinct `BROWSER_PROCESS_EXITED` env recovery, `RENDER_PROCESS_EXITED` in-tab banner + Reload, `RENDER_PROCESS_UNRESPONSIVE` Wait/Terminate. |
| High-refresh animation pacing | **Missing** | `FramePacer` + spring/ease interpolation in `d2d_chrome.h`; 0 timers / 0 CPU at rest; Reduce Motion instant mode. |

---

## 3. Phase 2 Clean Module Architecture & File Ownership

Every Phase 2 worker owns a **strictly disjoint** set of files. No two agents edit the same file. `Sources/` and `Tests/` are never modified.

### 3.1 File Ownership Map

| Agent / Role | Owned Files (Exclusive Write) | Must Not Touch |
|---|---|---|
| `@architect` | `windows/docs/IMPLEMENTATION-PLAN.md` | All `.h`/`.cpp`/`.ps1`/`Sources/`/`Tests/` |
| `@verifier` | `windows/docs/BASELINE-BENCH.md`, `windows/build/baseline-verify/*` | `windows/src/*`, `Sources/`, `Tests/` |
| `@downloads-perf` | `windows/src/search_downloads.h`, `windows/src/search_lifecycle.h`, `windows/tests/downloads_lifecycle_tests.cpp` | All other `windows/src/*`, `Sources/`, `Tests/` |
| `@privacy-sec` | `windows/src/search_shield.h`, `windows/src/search_permissions.h`, `windows/src/search_vault.h`, `windows/tests/privacy_security_tests.cpp` | All other `windows/src/*`, `Sources/`, `Tests/` |
| `@prefs-data` (Phase 2) | `windows/src/search_prefs.h`, `windows/src/search_data.h`, `windows/src/design_tokens.h`, `windows/tests/prefs_data_tests.cpp` | `main.cpp`, `d2d_chrome.h`, `search_internal_pages.h`, `@downloads-perf` & `@privacy-sec` headers |
| `@chrome-ui` (Phase 2) | `windows/src/d2d_chrome.h`, `windows/src/search_internal_pages.h`, `windows/src/search_scripts.h`, `windows/tools/extract_scripts.py` | `main.cpp`, `search_prefs.h`, `search_data.h`, `@downloads-perf` & `@privacy-sec` headers |
| `@shell-integrator` (Phase 2) | `windows/src/main.cpp`, `windows/build.ps1`, `windows/PORT_SYNC.json` (plus archive/delete dead `windows/src/native_sidebar.h`) | All other headers once frozen |

### 3.2 Header Include DAG (Zero Circular Dependencies)

```mermaid
flowchart TD
    tokens["design_tokens.h"]
    proto["prototype_core.h"]
    prefs["search_prefs.h"]
    data["search_data.h"]
    shield["search_shield.h"]
    perms["search_permissions.h"]
    vault["search_vault.h"]
    dl["search_downloads.h"]
    lc["search_lifecycle.h"]
    scripts["search_scripts.h"]
    pages["search_internal_pages.h"]
    chrome["d2d_chrome.h"]
    main["main.cpp"]

    prefs --> data
    prefs --> shield
    prefs --> perms
    prefs --> vault
    tokens --> chrome
    prefs --> chrome
    data --> chrome
    lc --> chrome
    dl --> chrome
    shield --> main
    perms --> main
    vault --> main
    dl --> main
    lc --> main
    proto --> main
    scripts --> main
    pages --> main
    chrome --> main
```

**Integration rule:** Header-only C++20 modules compile cleanly standalone with:
`cl.exe /nologo /std:c++20 /O2 /EHsc /W4 /utf-8 /DNOMINMAX /DUNICODE /D_UNICODE`
Zero `#define WIN32_LEAN_AND_MEAN` conflicts; every header `#pragma once`, includes its own Windows/STL dependencies, uses `namespace search` (or `search_ui`, `search_chrome`, `search_js`, `search_pages`).

---

## 4. Exact C++20 Struct & Class Interface Contracts

> **Reconciliation note:** `@downloads-perf` and `@privacy-sec` are authoring their headers concurrently with this plan. Exact minor member names must be matched verbatim during `@shell-integrator` wiring (Phase 2); the contracts below lock the required semantics, thread-safety guarantees, and boundaries.

### 4.1 `windows/src/search_downloads.h` (`@downloads-perf`, `winhttp.lib`)

Required namespace: `search`. Links `#pragma comment(lib, "winhttp.lib")`.

```cpp
enum class DownloadState {
    Queued, Probing, Downloading, Paused, Merging, Completed, Failed, Cancelled
};

enum class DownloadEngine {
    WinHttpSegmented, WinHttpSingle, WebView2Fallback
};

struct SegmentProgress {
    int64_t start = 0;       // inclusive byte offset
    int64_t end = 0;         // inclusive byte offset
    int64_t downloaded = 0;  // bytes written for this segment
    bool done = false;
};

struct DownloadRequest {
    std::wstring url;
    std::wstring destDir;         // empty -> FOLDERID_Downloads
    std::wstring suggestedName;   // sanitized against path traversal / reserved DOS names
    std::wstring cookieHeader;    // optional; NEVER persisted to .searchdl sidecar!
    std::wstring userAgent;
    std::wstring referer;
    bool isPrivate = false;       // if true: do NOT persist entry to global history/list after close
};

struct DownloadSnapshot {
    uint64_t id = 0;
    std::wstring url;
    std::wstring fileName;
    std::wstring fullPath;
    std::wstring partPath;
    DownloadState state = DownloadState::Queued;
    DownloadEngine engine = DownloadEngine::WinHttpSegmented;
    int64_t totalBytes = -1;      // -1 if chunked / unknown
    int64_t receivedBytes = 0;
    double speedBps = 0.0;        // EWMA rolling bytes/sec
    double etaSeconds = -1.0;     // -1 if unknown
    int activeConnections = 0;
    int plannedConnections = 1;
    bool supportsRange = false;
    bool isPrivate = false;
    std::wstring error;
    int64_t startedEpoch = 0;
    int64_t finishedEpoch = 0;
};

class DownloadManager {
public:
    using ProgressCallback = std::function<void(uint64_t id)>; // marshalled via PostMessage to UI HWND

    explicit DownloadManager(size_t maxConnections = 8);
    ~DownloadManager(); // MUST set cancel flags and join all worker threads cleanly

    DownloadManager(const DownloadManager&) = delete;
    DownloadManager& operator=(const DownloadManager&) = delete;

    static bool canHandleUrl(std::wstring_view url) noexcept; // true for http/https; false for blob/data/file/ftp
    void setMaxConnections(int n);                            // clamped 1..16
    void setProgressCallback(ProgressCallback cb);
    void setMetadataPath(const std::filesystem::path& downloadsJson);

    // Enqueues background WinHTTP probe + adaptive download (split if Accept-Ranges: bytes && size >= 2 MiB).
    // Returns non-zero download ID on acceptance, 0 if invalid URL or shutdown.
    uint64_t enqueue(const std::wstring& url,
                     const std::wstring& destDir,
                     const std::wstring& suggestedName = {},
                     const std::wstring& cookieHeader = {},
                     const std::wstring& userAgent = {},
                     const std::wstring& referer = {},
                     bool isPrivate = false);

    // Registers a WebView2 fallback download so UI/popover shows one unified list.
    uint64_t registerExternal(const std::wstring& url, const std::wstring& fullPath, int64_t totalBytes, bool isPrivate = false);
    void updateExternal(uint64_t id, int64_t receivedBytes, DownloadState state, const std::wstring& error = {});

    bool pause(uint64_t id);     // writes .searchdl sidecar (NO cookies/auth headers!) atomically
    bool resume(uint64_t id);    // restores segments from .searchdl using Range headers
    bool cancel(uint64_t id);    // deletes partial temp/sidecar files safely
    bool retry(uint64_t id);
    bool remove(uint64_t id, bool deleteFile = false);
    void clearCompleted();
    void loadState();            // restores non-private entries & paused .searchdl jobs
    void saveState() const;

    bool openFile(uint64_t id) const;      // ShellExecuteW "open"
    bool showInFolder(uint64_t id) const;  // explorer.exe /select,"<path>"
    std::vector<DownloadSnapshot> snapshot() const;
    bool hasActiveDownloads() const noexcept;
};
```

**Integration contract:**
- **Zero UI blocking:** `enqueue()` returns immediately; workers never touch `HWND` directly — call `ProgressCallback` which posts throttled `WM_APP_DOWNLOAD_TICK` (max ~8 Hz while active, **0 timers when idle**).
- **WebView2 handoff rule:** In `DownloadStarting`, cancel WebView2's download *only* if `DownloadManager::canHandleUrl(url)` AND request is a GET (no POST body / auth-challenge / `blob:` / `data:`) AND `enqueue()` returns non-zero. If `enqueue()` returns 0 or server responds 401/403 requiring browser auth cookies, fall back to WebView2 native download and mirror via `registerExternal`.
- **Disk safety:** Pre-allocate/offset-write via `SetFilePointerEx` or per-segment temp files merged atomically; **zero** whole-file RAM buffering; strip `..`, `/`, `\`, `:`, control chars, and DOS device names (`CON`, `NUL`, etc.).
- **Privacy rule:** `.searchdl` sidecar never persists `Cookie` / `Authorization` headers; `isPrivate == true` downloads never enter `downloads.json`.

### 4.2 `windows/src/search_lifecycle.h` (`@downloads-perf`)

Required namespace: `search`.

```cpp
enum class TabLifeState {
    Unloaded,    // model-only metadata, zero controller, zero favicon fetch
    Active,      // foreground visible tab (or active split pane) -> MemoryTarget NORMAL
    Background,  // live controller, scripts/audio/downloads allowed -> MemoryTarget LOW
    Suspended,   // ICoreWebView2_3::TrySuspend called (freezes JS/network; best-effort)
    Discarded    // controller closed & destroyed, URL/title/scroll metadata kept
};

enum class LifecycleActionKind {
    None, RestoreNormal, SetMemoryLow, TrySuspend, DiscardController
};

struct LifecycleAction {
    int tabId = 0;
    TabLifeState from = TabLifeState::Unloaded;
    TabLifeState to = TabLifeState::Unloaded;
    LifecycleActionKind kind = LifecycleActionKind::None;
    const wchar_t* reason = L""; // e.g., "budget", "idle-suspend", "watchdog-2gb", "restore"
};

struct TabLifecycleInput {
    int tabId = 0;
    TabLifeState state = TabLifeState::Unloaded;
    uint64_t lastActiveMs = 0;       // GetTickCount64()
    bool isActive = false;           // foreground or visible split pane
    bool isPinned = false;           // higher retention priority (NOT blind exemption!)
    bool isPlayingAudio = false;     // ICoreWebView2_8::get_IsDocumentPlayingAudio
    bool hasActiveDownload = false;  // linked to DownloadManager
    bool hasUnsavedForm = false;     // dirty-input JS probe on unload/before-suspend
    bool isScreenSharing = false;    // WebView2 screen/camera/mic capture active
    bool isKeepAwake = false;        // WakeLock / active RTC call
    bool isPrivate = false;          // discard keeps URL in memory only, never disk
    uint64_t estimatedPrivateBytes = 0;
};

struct SleepPaceConfig {
    uint64_t lowMemDelayMs = 60'000;      // Background -> LOW
    uint64_t suspendDelayMs = 1'800'000;  // 30 min normal ("sooner": 10m, "later": 2h)
    uint64_t discardDelayMs = 7'200'000;  // 2 h normal
    uint64_t watchdogBytes = 2ULL * 1024 * 1024 * 1024; // 2 GB inactive renderer discard (#2826)
};

class TabLifecycleManager {
public:
    static uint64_t detectPhysicalRamBytes();
    static int adaptiveLiveBudget(uint64_t ramBytes); // <=4GB:4, <=8GB:7, <=16GB:10, <=32GB:16, >32GB:20

    void setBudgetOverride(int maxLive); // 0 = auto
    int liveBudget() const noexcept;
    void setSleepEnabled(bool enabled);
    void setPace(const SleepPaceConfig& cfg);
    static SleepPaceConfig paceFromPref(std::wstring_view pace); // "sooner", "normal", "later"

    void registerOrUpdate(const TabLifecycleInput& info);
    void remove(int tabId);
    std::vector<LifecycleAction> evaluate(uint64_t nowMs) const;
    // Note: strictly protects isActive, isPlayingAudio, hasActiveDownload, hasUnsavedForm,
    // isScreenSharing, isKeepAwake. Pinned tabs receive a retention bonus (e.g. 2x age divisor).
};

// Compact storage pruner (history count/TTL, favicon/disk cache byte cap).
struct StoragePruner {
    static size_t pruneDirectoryByAgeAndSize(const std::filesystem::path& dir,
                                             uint64_t maxBytes,
                                             int64_t maxAgeSeconds);
};

// High-refresh-rate animation pacer: ZERO timers when settled (0% shell CPU at rest).
class FramePacer {
public:
    struct SpringValue {
        float value = 0.0f;
        float target = 0.0f;
        float velocity = 0.0f;
        void setTarget(float t, bool instant = false) noexcept;
        bool step(float dtSec, float response, float damping, float eps = 0.001f) noexcept; // returns true if moving
    };
    struct EaseValue {
        float value = 0.0f;
        float from = 0.0f;
        float target = 0.0f;
        float elapsed = 0.0f;
        float duration = 0.14f;
        bool active = false;
        void setTarget(float t, float durSec, bool instant = false) noexcept;
        bool step(float dtSec) noexcept;
    };

    static float queryRefreshHz(HWND hwnd) noexcept; // EnumDisplaySettingsW / DwmGetCompositionTimingInfo; fallback 60.0f
    static uint32_t frameIntervalMs(HWND hwnd) noexcept; // clamp(round(1000/Hz), 4..16)
    static bool reducedMotionEnabled() noexcept;     // SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION)
    void markDirty() noexcept;
    void tick(uint64_t nowMs) noexcept;
    bool needsMoreFrames() const noexcept;           // false => caller MUST KillTimer(kTimerAnim) immediately!
};
```

**Integration contract:** `main.cpp` arms `kTimerAnim` (period = `FramePacer::frameIntervalMs(hwnd)`) **only** when a hover/fold/tab-slide/overlay transition starts; the instant `needsMoreFrames()` returns `false`, `KillTimer(kTimerAnim)` executes so idle timer wakeups = **0**. `evaluate(nowMs)` runs only on tab switch, tab close, or a low-frequency 60 s idle timer that is killed if `tabsSleep == false` or `g_tabs.size() <= liveBudget()`.

### 4.3 `windows/src/search_shield.h`, `windows/src/search_permissions.h`, `windows/src/search_vault.h` (`@privacy-sec`)

Required namespace: `search`. Links `crypt32.lib`, `webauthn.lib`, `bcrypt.lib`.

#### `search_shield.h` (upgrade in place, preserving existing API)
```cpp
enum class ThreatKind {
    None,
    IdnHomograph,        // xn-- mixed-script or brand lookalike (pаypal, g00gle, micros0ft)
    CredentialConfusion, // userinfo '@' authority confusion (https://google.com@evil.com)
    SubdomainSpoof,      // paypal.com.evil.xyz
    IpLiteralLogin,      // raw IPv4/IPv6 with login/bank/verify path
    SuspiciousScheme,    // executable/script data: URI navigation
    KnownMalicious       // local blocklist (incl. malware.testing.google.test, testsafebrowsing.appspot.com)
};

struct ThreatCheckResult {
    ThreatKind kind = ThreatKind::None;
    std::wstring reason;
    std::wstring matchedDomain;
    bool isDangerous() const noexcept { return kind != ThreatKind::None; }
};

class Shield {
public:
    Shield(); // 300+ curated ad/tracker/miner/telemetry/fingerprinting domains
    size_t ruleCount() const noexcept;

    // Zero-allocation hot path (transparent string_view hash / sorted suffix lookup).
    bool shouldBlock(std::wstring_view requestUrl, std::wstring_view pageHost) const noexcept;
    bool isThirdPartyRequest(std::wstring_view requestUrl, std::wstring_view pageUrl) const noexcept;

    // 100% local phishing/malicious check (zero network leak).
    ThreatCheckResult checkUrl(std::wstring_view url) const;

    // Loads Adblock ||domain^, @@||domain^ allowlists, and plain domains from %LOCALAPPDATA%\Search\filters.txt.
    // Enforces 150,000 rule cap (#2934). Rejects malformed lines once without throwing.
    size_t loadCustomRulesFile(const std::filesystem::path& path);
    bool addCustomRule(std::wstring_view line);
    void clearCustomRules();

    // Case-insensitive expanded click-ID stripper (fbclid, gclid, dclid, msclkid, ttclid, igshid, utm_*, mc_*, _hs*).
    static std::wstring stripClickIds(const std::wstring& url);

    // Public-suffix-aware registrable domain helper (handles co.uk, com.au, org.in, co.jp, etc. — fixes BUG-08).
    static std::wstring_view registrableDomain(std::wstring_view host) noexcept;
};
```

#### `search_permissions.h` (new standalone header)
```cpp
enum class PermKind {
    Camera, Microphone, Geolocation, Notifications,
    ClipboardRead, Autoplay, Midi, Popups,
    ThirdPartyCookies, Shield,
    // Extended WebView2 kinds mapped cleanly:
    OtherSensors, FileReadWrite, LocalFonts, WindowManagement,
    PersistentStorage, LocalNetwork, LoopbackNetwork, MultipleDownloads
};

enum class PermDecision { Ask, Allow, Deny };

struct SitePermissionEntry {
    std::wstring host;
    PermKind kind = PermKind::Camera;
    PermDecision decision = PermDecision::Ask;
    int64_t updatedEpoch = 0;
};

class PermissionStore {
public:
    PermDecision get(std::wstring_view host, PermKind kind, PermDecision defaultVal = PermDecision::Ask) const;
    void set(std::wstring_view host, PermKind kind, PermDecision decision);
    void removeHost(std::wstring_view host);
    std::vector<SitePermissionEntry> listAll() const;
    void clearAll();

    // HTTPS-first downgrade exceptions
    void allowHttpForHost(std::wstring_view host, bool allow = true);
    bool isHttpAllowed(std::wstring_view host) const;
    std::vector<std::wstring> listHttpExceptions() const;

    bool load(const std::filesystem::path& file);
    bool save(const std::filesystem::path& file) const; // atomic write
    std::wstring toJson() const; // for search.internal permissions editor

    static PermKind fromWebView2Kind(int coreWebView2PermKind) noexcept;
    static const wchar_t* kindName(PermKind kind) noexcept;
};
```

#### `search_vault.h` (new standalone header; replaces `VaultEntry`/`VaultStore` in `search_data.h` during Phase 2)
```cpp
enum class HelloStatus { Verified, Cancelled, Unavailable, Error };

struct PasswordMeta {
    std::wstring id;
    std::wstring host;
    std::wstring username;
    int64_t used = 0;
    bool httpClearOnly = false; // upstream Vault.swift rule: NEVER leak HTTPS creds to HTTP!
};

struct PasswordGenOptions {
    size_t length = 20;      // clamped 8..128
    bool upper = true;
    bool lower = true;
    bool digits = true;
    bool symbols = true;
};

struct VaultSecret {
    std::wstring id;
    std::wstring host;
    std::wstring username;
    std::wstring password;
    int64_t used = 0;
    bool httpClearOnly = false;
    ~VaultSecret(); // MUST SecureZeroMemory(password.data(), password.size() * sizeof(wchar_t))!
};

class HardenedVaultStore { // Phase 2 aliases/replaces search::VaultStore
public:
    static bool isHelloAvailable();
    static HelloStatus verifyUserWithHello(HWND hwnd, const std::wstring& reason);
    static std::wstring generatePassword(const PasswordGenOptions& opts = {}); // BCryptGenRandom

    bool load(const std::filesystem::path& vaultPath, const std::filesystem::path& neverPath = {});
    bool save(const std::filesystem::path& vaultPath, const std::filesystem::path& neverPath = {}) const;

    bool upsert(const std::wstring& urlOrHost, const std::wstring& user, const std::wstring& pass);
    bool remove(const std::wstring& id);
    std::vector<PasswordMeta> listMeta() const; // NEVER exposes plaintext passwords to UI!
    std::vector<PasswordMeta> matchingMeta(const std::wstring& fullUrl) const; // enforces scheme rule (BUG-07)
    std::optional<VaultSecret> getSecret(const std::wstring& id) const;

    void addNeverSave(const std::wstring& host);
    void removeNeverSave(const std::wstring& host);
    bool isNeverSave(const std::wstring& host) const;
    std::vector<std::wstring> listNeverSave() const;

    int importCsv(std::string_view csv); // Chrome/Edge/Brave/Firefox header auto-detect; zeroes temp buffers
    std::string exportCsv() const;       // Caller displays plaintext export warning + zeroizes after write
    void clearAll();
};
```

**Integration contract:**
- **Zero plaintext in `HYDRATE`:** `search.internal` receives `listMeta()` only; `getSecret(id)` is called only after `verifyUserWithHello(...) == HelloStatus::Verified` (when `passwordsHelloPrompt == true`), returns a self-zeroing `VaultSecret`, and auto-clears revealed DOM strings on timer/blur/tab-switch.
- **No silent save failure:** `main.cpp` must check `bool` return from `save()` and surface an error toast if DPAPI encryption or atomic write fails.
- **No duplicate `VaultStore` conflict:** Keep `search_data.h`'s legacy `VaultStore` untouched until `@shell-integrator` swaps `#include "search_vault.h"` in `main.cpp` (or aliases `using VaultStore = HardenedVaultStore;`).

### 4.4 `windows/src/search_prefs.h` & `windows/src/search_data.h` (`@prefs-data`, Phase 2)

Additions preserving all existing keys:

1. **Durable atomic writes (`search_prefs.h`, fixes `BUG-09`):**
   - Replace `std::ofstream` atomic helper with Win32 `CreateFileW` -> `WriteFile` -> `FlushFileBuffers` -> `CloseHandle` -> `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)` using unique temp filename `path.PID.TID.seq.tmp`, deleting `.tmp` on any failure.
   - Add `MB_ERR_INVALID_CHARS` / `WC_ERR_INVALID_CHARS` in `Utf8ToWide` / `WideToUtf8`, strict JSON number parser (fixes `BUG-31`), and `Json::isMissingOrNull(k)` vs `Json::hasNonNull(k)` (`#2920`).
2. **Profiles & custom search engines (`search_prefs.h`, fixes `BUG-21`):**
   ```cpp
   struct ProfileInfo {
       std::wstring id;          // sanitized [A-Za-z0-9_-], e.g. "Default", "Work" (passed to put_ProfileName)
       std::wstring name;        // display name
       int colour = 0;           // 0..5 kSpaceColours
       int64_t createdEpoch = 0;
   };
   struct CustomEngineDef {
       std::wstring id;
       std::wstring name;
       std::wstring keyword;     // optional shortcut, e.g. "gh", "w", "yt"
       std::wstring urlTemplate; // must contain %s or {searchTerms}
       std::wstring suggestTemplate;
   };
   // New Preferences fields:
   //   std::vector<CustomEngineDef> customEngines;
   //   std::wstring activeProfileId = L"Default";
   //   std::wstring trackingPrevention = L"balanced"; // "none","basic","balanced","strict"
   //   bool blockThirdPartyCookies = true;
   //   bool phishingProtection = true;
   //   bool reduceMotion = false;
   //   std::wstring splitLayout = L"vertical"; // "vertical","horizontal","grid3","grid4"
   //   bool windowMaximized = false; RECT windowBounds{};
   //   int liveTabBudgetOverride = 0;
   //   bool pdfShowToolbar = true;
   //   bool smartScreenEnabled = false; // default OFF for zero-telemetry; explicit opt-in toggle
   //   bool sidebarCollapseShortcutsConflictSafe = true; // Ctrl+B / Ctrl+Shift+E option (avoids hijacking Ctrl+S)
   ```
   - `ProfileStore` persisted to `%LOCALAPPDATA%\Search\profiles.json`; per-profile user data lives in `%LOCALAPPDATA%\Search\profiles\<id>\{prefs.json, bookmarks.json, history.log, spaces.json, tab_groups.json, session.json, hidden.json, permissions.json, vault.dpapi}` (keeping `"Default"` backwards-compatible by reading root files if `profiles/Default` does not exist yet!).
3. **Tab groups (`search_data.h`, matches `Sources/Search/TabGroup.swift`):**
   ```cpp
   struct TabGroup {
       std::wstring id;
       std::wstring spaceId;
       std::wstring name;
       int colour = 1;       // 0..5 kSpaceColours
       bool collapsed = false;
       int64_t order = 0;
   };
   struct TabGroupStore {
       std::vector<TabGroup> groups;
       void load(const std::filesystem::path& file);
       void save(const std::filesystem::path& file) const;
       TabGroup& create(const std::wstring& spaceId, const std::wstring& name, int colour);
       void toggleCollapsed(const std::wstring& id);
       void remove(const std::wstring& id);
   };
   ```
4. **Bookmark folders + HTML import/export (`search_data.h`):**
   - `BookmarkFolder { id, parentId, name, order }`, Netscape `bookmarks.html` `importHtml(path)` / `exportHtml(path)` and Chromium JSON `exportChromiumJson(path)`.
5. **Compact history storage + search (`search_data.h`, fixes `BUG-06`):**
   - Replace full-array `history.json` rewrite-on-every-nav with **compact append-only NDJSON journal** (`history.log`, line = `ts\tcount\turl\ttitle`) + background/shutdown compaction + `std::unordered_map<std::wstring, size_t> urlIndex_` for **O(1)** `record()`.
   - Provide `HistoryStore::search(std::wstring_view query, size_t limit = 12)` (frecency-scored: visit count × recency decay) and `clearSince(int64_t cutoffEpoch)` for granular time-range Clear Data.
   - Auto-migrate existing `history.json` on first load.
6. **Omnibox autocomplete engine (`search_data.h`):**
   ```cpp
   enum class SuggestKind { OpenTab, Bookmark, History, Command, SearchQuery, DirectUrl };
   struct SuggestItem {
       SuggestKind kind = SuggestKind::SearchQuery;
       std::wstring title;
       std::wstring subtitle;
       std::wstring target;   // URL, command id, or tab id string
       int score = 0;
   };
   struct AutocompleteEngine {
       static std::vector<SuggestItem> query(
           std::wstring_view input,
           const std::vector<std::pair<int, std::pair<std::wstring, std::wstring>>>& openTabs,
           const BookmarkStore& bookmarks,
           const HistoryStore& history,
           const std::vector<CustomEngineDef>& engines,
           const std::wstring& activeEngineId,
           bool isPrivate);
   };
   ```
   - Supports `!keyword query` custom-engine dispatch and zero network calls unless `prefs.searchSuggest && !isPrivate` (optional async WinHTTP suggest fetch inside `main.cpp`, strictly debounced 120 ms, cancelled on keystroke, **never** executed in Private mode).

### 4.5 `windows/src/d2d_chrome.h` & `windows/src/search_internal_pages.h` (`@chrome-ui`, Phase 2)

#### `d2d_chrome.h` upgrades
- **New `HitKind` values:** `GroupHeader`, `GroupMenu`, `GroupNewTab`, `ProfilePill`, `DownloadBell`, `DownloadRow`, `DownloadPause`, `DownloadResume`, `DownloadCancel`, `DownloadOpen`, `DownloadShow`, `CrashReload`, `CrashCloseTab`, `PhishBack`, `PhishProceed`, `PermAllow`, `PermDeny`, `PermDismiss`, `AutocompleteItem`, `SplitDivider2`, `SplitClosePane`, `BmFolder`, `BmOverflow`, `ScreenshotBtn`, `PdfPrintBtn`, `PdfSaveBtn`, `TabAudioMute`, `AddrLock` (HTTPS / warning / cert icon).
- **Extended `TabView`:** `groupId`, `isPlayingAudio`, `muted`, `crashed`, `unresponsive`, `phishingWarning`, `isPdf`, `splitPaneIndex` (`-1` or `0..3`), `faviconLetter`, `accentColor`.
- **Extended `ChromeState`:**
  - `groups` (`std::vector<GroupView>`), `profiles` (`std::vector<ProfileView>`), `activeProfileId`
  - `splitPaneIds[4]`, `splitCount` (1..4), `splitLayout` (`Vertical2`, `Horizontal2`, `ThreePane`, `Grid4`), `splitRatioX`, `splitRatioY`, `focusedSplitPane`
  - `findMatchIndex`, `findMatchCount` (drawn as `"2 / 7"` inside `drawFindBar`)
  - `autocompleteItems` (`std::vector<SuggestItem>`), `autocompleteSelected`, `showAutocomplete`
  - `quickFilterText`, `quickFilteredItems`, `showQuick` (real live typing filter!)
  - `downloads` (`std::vector<DownloadSnapshot>`), `showDownloadPopover`, `activeDownloadCount`, `overallDownloadProgress`
  - `showProfilePopover`
  - `permPrompt` (host, kind label, visible) — minimal inline non-blocking bar under stage top edge
  - `crashBanner` (kind, message) — full clean inline card when active tab crashed/unresponsive
  - `phishBanner` (threat kind, reason, domain) — high-contrast safety card with "Go back" primary & "Proceed anyway" secondary
  - `pressed` wired up on `WM_LBUTTONDOWN` / `WM_LBUTTONUP` for subtle `Motion::give` (`0.97`) scale feedback
  - `animFoldProgress`, `animHoverAlphas`, `animScrollY`, `animOverlayAlpha` driven by `search::FramePacer` (0 timers at rest!)
- **Fixes:** `BUG-26` (explicit `brush_->SetColor(th.muted.d2d())` before loading spinner ellipse), `BUG-27` (Quick Switcher live filter + dynamic height), `BUG-35` (auto-scroll `scrollY` to active tab on selection + thin subtle scrollbar thumb/overflow fade), `BUG-36` (active Space dot gets clear ring/label prominence even for neutral color 0 + Light theme `muted/frame` and `unsafe/frame` ≥4.5:1 AA), `top_strip` parity (pins, overflow scroll, bookmark star, insecure lock, profile pill, download bell), `drawBookmarksBar` `IDWriteTextLayout` measurement + `>>` overflow, `kSideWidthMin = 120` narrow icon-strip mode, `Motion` constants from `Design.swift`.
- **Render discipline & startup (`BUG-16`, `BUG-37`):** `render()` runs strictly inside `WM_PAINT`; `computeLayout()` stays pure and pre-computes `addrEditRect`/`findEditRect` without waiting for paint; avoid mutating shared `IDWriteTextFormat` alignment; investigate lazy font/target init to pull blank `windowMs` (142.2 ms) and Private Bytes (39.79 MiB) back down toward the ≤30 MiB budget.

#### `search_internal_pages.h` upgrades
- **Fix `BUG-01`, `BUG-28`, `BUG-29`, `BUG-34` & `BUG-36`:** Eliminate **100%** of inline `onclick` JS interpolation (use `data-*` + delegated listener); preserve focus in `#railSearch`, Bookmarks, and History search inputs during live typing/toggles; fix boolean-vs-string `"Tab layout"` `segRow` (`BUG-34`); handle Hide purely client-side without re-prompting Hello (`BUG-07`); auto-clear `STATE.revealed` after 30 s / `visibilitychange`; fix Light theme `--muted`/`--frame` contrast ≥4.5:1 AA; make Settings section count accurate (12 -> 14 with **Profiles** + **Permissions**).
- **New pages / controls:**
  - **Profiles** (`search://settings/profiles`): create/rename/recolor/switch/delete profiles.
  - **Site Permissions** (`search://settings/permissions`): table of `permissions.json` rules (`Ask` / `Allow` / `Deny`), HTTPS-first HTTP exceptions list, remove/reset controls.
  - **Granular Clear Browsing Data** (`search://settings/privacy`): checkboxes for History, Cookies, Disk Cache, DOM Storage / IndexedDB / Service Workers, Download History, Autofill, Saved Passwords (WebView2), Search Vault (separate warning), Hidden Elements; time range selector (Last hour / 24h / 7d / 4w / All time).
  - **Custom Search Engines** (`search://settings/browsing`): CRUD table for engines (`name`, `keyword`, `urlTemplate`, `suggestTemplate`).
  - **Privacy controls**: Tracking prevention (`None` / `Basic` / `Balanced` / `Strict`), Third-party cookie stripping toggle, Local phishing/homograph protection toggle, Custom `filters.txt` reload/open button, SmartScreen opt-in toggle (default OFF, with clear privacy note).
  - **Downloads** (`search://downloads`): live speed, ETA, progress bar, connection count badge (`8 conn` / `WebView2`), **Pause / Resume / Cancel / Retry / Open / Show / Remove**.
  - **Memory & Diagnostics** (`search://settings/tabs` or `about`): **on-demand** "Refresh memory snapshot" button (zero background polling!), showing process count, shell vs. engine Private Bytes, Private Working Set, active live-tab budget vs. RAM tier.
  - **Passwords** (`search://passwords`): password generator button, `passwords.never` list editor, CSV Export (with warning), `HelloStatus` feedback, zero plaintext held in initial hydration payload.
  - **Bookmarks** (`search://bookmarks`): folder tree filter, Netscape HTML import/export + Chromium JSON export.
  - **Security & UX polish**: replace blocking `confirm()` dialogs with minimal inline confirmation states; strict light/dark/high-contrast CSS tokens matching `design_tokens.h`.

#### `search_scripts.h` & `windows/tools/extract_scripts.py` upgrades
- Fix `BUG-10`: populate `:root[data-office-look=dark]{color-scheme:dark;--r-ground:#1c1c1c;...}` so Reader dark mode works even on Light Windows themes.
- Fix `BUG-11`: unescape `\\` consistently for `kCurtainMarks` and `kCurtainPattern` (verify valid JS syntax via Node or regex check if Node available).
- Replace `document.title = '__SEARCH_HIDE__:'` in `kCurtainPicker` with a safe nonce-checked result returned via `ExecuteScript` / promise polling (fixes `BUG-02` at the root without exposing `WebMessage` to arbitrary websites!).

### 4.6 `windows/src/main.cpp` & `windows/build.ps1` (`@shell-integrator`, Phase 2)

- **Single-instance named pipe (`BUG-23`):** At top of `wWinMain` (bypassed when `SEARCH_ENABLE_BENCH` + `--bench`), acquire `Local\SearchBrowser_<userHash>_SingleInstance` mutex; if already running, connect to `\\.\pipe\SearchBrowser_<userHash>`, forward CLI URLs/flags (`<10 ms`), bring existing window forward, and exit `0`.
- **Unified shortcut dispatcher (`BUG-20`):** Single `DispatchShortcut(UINT vk, bool ctrl, bool shift, bool alt, ShortcutCtx ctx)` invoked by `WM_KEYDOWN`, `EditProc`, and `AcceleratorKeyPressed`. Fixes `Ctrl+1..9`, wires `CMD_MUTE_ACTIVE`, adds `Ctrl+Shift+P` (PiP), `Ctrl+Shift+G` (Group tab), `Ctrl+Shift+I` / `Alt+Shift+S` (Screenshot capture), `Ctrl+P` (Print/PDF), `Ctrl+Shift+Delete` (Clear browsing data), `Alt+Left/Right` (Back/Fwd), `Ctrl+Wheel` zoom, optional `Backspace` back, and remaps sidebar fold away from webpage `Ctrl+S` (default `Ctrl+B` or `Ctrl+Shift+E`, keeping `Ctrl+Shift+S` layout toggle).
- **Single `AttachPolicies(Tab*)` factory:** Applied uniformly to main tabs, split panes, and popups (`#2660`). Configures:
  - `AreHostObjectsAllowed(FALSE)`, `IsWebMessageEnabled(t->isInternal)`, `AreDevToolsEnabled(g_prefs.devToolsEnabled)`
  - `ICoreWebView2Profile3::put_PreferredTrackingPreventionLevel`
  - `ICoreWebView2Profile6::put_IsPasswordAutosaveEnabled` / `put_IsGeneralAutofillEnabled` (plus `Settings4`)
  - `ICoreWebView2Settings7::put_HiddenPdfToolbarItems`
  - `ICoreWebView2Settings8::put_IsReputationCheckingRequired` (opt-in only!)
  - `ICoreWebView2_8::add_IsDocumentPlayingAudioChanged` & `add_IsMutedChanged`
  - `ICoreWebView2_28::get_Find` + `add_MatchCountChanged` + `add_ActiveMatchIndexChanged`
  - `ICoreWebView2::add_WebResourceRequested` (shield + third-party `Cookie` strip + `Sec-GPC: 1`; **never** attached to `isInternal` tabs; uses authoritative `request->GetUri` + tracked navigation host)
  - `add_PermissionRequested` backed by `PermissionStore` + inline prompt bar
  - `add_ProcessFailed` handling all `COREWEBVIEW2_PROCESS_FAILED_KIND` values (env rebuild on `BROWSER_PROCESS_EXITED`, in-tab crash banner on `RENDER_PROCESS_EXITED`, Wait/Kill on `RENDER_PROCESS_UNRESPONSIVE`)
  - `add_NavigationStarting`: HTTPS-first upgrade (with `PermissionStore::isHttpAllowed` fallback + error-triggered downgrade offer), `Shield::checkUrl` local phishing interstitial, click-ID stripping on safe GET navigations
  - `add_DownloadStarting`: handoff to `DownloadManager` (or `registerExternal` fallback), using `g_prefs.downloadsDir` / `FOLDERID_Downloads` / `downloadsAsk`
  - `ICoreWebView2::CapturePreview(PNG)` -> `IStream` -> Save PNG dialog or Clipboard (`CF_PNG` / `CF_DIBV5`)
  - `PrintToPdf` / `ShowPrintUI` for PDF & page printing
  - Stores all `EventRegistrationToken`s on `Tab` and unregisters on `Close()` / discard.
- **`search.internal` hardening (`BUG-01`, `BUG-03`):** Check `args->get_Source` starts with `https://search.internal/`, validate `openUrl` scheme (`http://`/`https://` only), never reuse an `isInternal` WebView for external sites (or call `ClearVirtualHostNameToFolderMapping`), write `internal/index.html` once per build version rather than per tab.
- **Window, shutdown & render discipline (`BUG-16`, `BUG-17`, `BUG-18`, `BUG-30`, `BUG-33`, `BUG-37`):** Handle `WM_CAPTURECHANGED`/`WM_CANCELMODE`, `WM_SETCURSOR`, and `WM_SIZE` `SIZE_MINIMIZED`; store `int tabId` (never raw `Tab&`) across `TrackPopupMenu` and call `EnsureTabWebView` on split (`BUG-33`); suppress `WM_KILLFOCUS` collapse when clicking `AddrSiteCard`/`AddrBookmark`; call `g_renderer.render()` **only** in `WM_PAINT` (throttle resize via `BeginDeferWindowPos`); compute `layout_` without waiting for paint; null `g_hwnd` and clear `g_tabs` promptly in `WM_DESTROY` while checking `g_closing` in download handlers; profile/trim D2D startup cost & investigate the 7.48 s `hello-probe` exit tail; save/restore `WINDOWPLACEMENT`; flush dirty stores on `WM_ENDSESSION`; arm `kTimerAnim` solely from `FramePacer::needsMoreFrames()`. Also add `--theme light|dark` flag in non-prod `--bench` builds so Light theme screenshots capture cleanly without touching `HKCU`.
- **`windows/build.ps1` updates:**
  - Link `winhttp.lib` and `bcrypt.lib`; remove unused `version.lib` and `$SdkPackage`; consider `/guard:cf`.
  - Add `-Prod` switch defining `/DSEARCH_PROD_BUILD` so `--bench` / automation seam is **compiled out** of production binaries (`WINDOWS11-PLAN.md` §4.10).
  - Add `-AllTests` switch compiling & running `prototype_core_tests.cpp`, `downloads_lifecycle_tests.cpp`, `privacy_security_tests.cpp`, `prefs_data_tests.cpp`.

---

## 5. WebView2 Technical Limitations & Honest Alternatives

1. **Third-party cookie blocking:** WebView2's public SDK (`1.0.4443.33`) does **not** expose a dedicated `BlockAllThirdPartyCookies` boolean or full Chromium `chrome://settings/cookies` API. **Honest mitigation:** Combine (a) `ICoreWebView2Profile3::put_PreferredTrackingPreventionLevel(STRICT/BALANCED)` (built-in Edge tracking prevention) with (b) stripping `Cookie` request headers in `WebResourceRequested` when `Shield::isThirdPartyRequest(req, page)` is true (and optionally blocking `Set-Cookie` on third-party responses). **Caveat:** `WebResourceRequested` does not intercept `document.cookie` JS access inside third-party iframes or service-worker cache partitioning; document this honestly in Privacy settings and test OAuth/SSO breakage (provide per-site exception toggle via `PermKind::ThirdPartyCookies`).
2. **Google embedded-webview OAuth policy:** Google intentionally blocks Google Accounts sign-in inside embedded webviews including WebView2 (`WINDOWS11-PLAN.md` §10). **Do not bypass or spoof User-Agent.** Honest options: document the limitation, keep standard Chromium/Edge import for bookmarks/passwords, and let users sign in to sites that allow Evergreen WebView2 (Microsoft, GitHub, etc.); system-browser OAuth does not transfer session cookies back into WebView2.
3. **Production Chromium flags prohibited:** Microsoft explicitly states *"For production apps, do not use these flags"* (`WINDOWS11-PLAN.md` §3, §10). No `--disable-features`, no `--single-process`, no `--disable-gpu`, no `--remote-debugging-port` in production builds. Tune solely via public settings APIs (`MemoryUsageTargetLevel`, `TrySuspend`, `TrackingPreventionLevel`, `HiddenPdfToolbarItems`, etc.).
4. **SmartScreen / `IsReputationCheckingRequired` privacy tradeoff:** `ICoreWebView2Settings8::put_IsReputationCheckingRequired(TRUE)` sends URLs/hashes to Microsoft Defender SmartScreen. To honor zero-telemetry defaults, **local** `Shield::checkUrl` is always ON (zero network leak) while SmartScreen stays **opt-in OFF** with a plain disclosure.
5. **`TrySuspend` is best-effort:** `ICoreWebView2_3::TrySuspend` can return `isSuccessful == FALSE` (e.g., audio, active MediaStream, WebRTC, or pending downloads). Always fall back cleanly to `MemoryUsageTargetLevel=LOW` or keep alive when protected; never assume suspension succeeded.
6. **Shared-renderer RAM attribution:** Chromium shares renderer/GPU/utility processes across tabs/profiles, so exact per-tab RAM is fundamentally approximate. Report total owned-process-tree Private Bytes + Private Working Set honestly, noting Crashpad/helper PIDs may be absent from `GetProcessInfos`.
7. **Unpacked MV3 extensions & popups:** `ICoreWebView2Profile7::AddBrowserExtension` has no built-in popup toolbar UI, and MV3 background-worker stability/writes remain unverified for 1Password/Bitwarden. Deferred to Phase 4 behind circuit breaker.
8. **Native Windows Toasts:** Unpackaged Win32 executables require Start-menu shortcut + AUMID + COM activator for Windows Action Center toasts. Deferred to MSIX phase (Phase 5); in-window D2D download popover + web notifications handle v1 cleanly.
9. **Passkeys / Document PiP:** WebView2 vs. Edge divergences exist on conditional UI and cross-origin popup RP IDs (`WebView2Feedback#5663`, `#2924`). Test matrix explicitly with real hardware before claiming full parity; never proxy pages through custom schemes.
10. **Authenticated/POST/Blob downloads:** WinHTTP does not share Chromium's live TLS/cookie-jar state automatically for `blob:`, `data:`, POST form downloads, or NTLM/Kerberos challenges. Handing those cleanly to WebView2 fallback (`registerExternal`) guarantees 100% compatibility while unthrottling direct HTTP/HTTPS GET downloads via WinHTTP.
11. **Single-machine local storage only:** Microsoft warns against placing WebView2 User Data Folders on network/synced drives (corruption + latency). All profiles, `vault.dpapi`, and `session.json` stay strictly in `%LOCALAPPDATA%\Search`; provide versioned export/import instead of live folder sync.
12. **Ctrl+S & D2D vs. DirectComposition:** Avoid hijacking webpage `Ctrl+S` (Save). Keep `ID2D1HwndRenderTarget` in v1 unless 4-pane MPO resize testing demonstrates tearing/stutter that justifies DirectComposition.

---

## 6. Verification Matrix & Benchmark Suite

All benchmarks run on **Release x64** builds (`-Prod` separate from bench build), hardware/OS/runtime recorded, sequential runs using `Start-Process -Wait -PassThru` or `phase0_shell_bench.py`, reporting **median + p95**, **Private Bytes *and* Private Working Set**.

| # | Test / Benchmark | Procedure | Pass Gate / Budget |
|---|---|---|---|
| **V01** | Cold launch → interactive | Fresh process, deferred env, 20 runs (`--blank-bench`) | Window shown **≤250 ms** median (improve vs **142.24 ms** baseline; track D2D startup cost vs 29.73 ms GDI); `envMs == 0`, `apiProcessCount == 1`; investigate **7.48 s** `hello-probe` exit tail (`wallMs ≤ 2 s`). |
| **V02** | Blank idle RAM & CPU | Hold blank shell 30 s (3+ repeats); measure CPU & timers | **≤30 MiB** Private Bytes target (beat **39.79 MiB** baseline; stretch ≤15 MiB); **0 shell timers**, **~0% CPU**, 0 shell MB/min writes. |
| **V03** | 400 unvisited tabs | `--tabs 400 --blank-bench`, hold 30 s vs `blank-1` | **≤60 MiB** delta (baseline **+716 KiB / 1,837.6 B/tab**); active tab auto-scrolled into view + scrollbar thumb visible; tab switch p95 **≤50 ms**. |
| **V04** | Cold/warm navigation latency | Local `Tests/FieldFixtures/amazon-search.html` (normal + private) | Cold first nav **≤350 ms** target (improve vs **473.49 / 424.19 ms** baseline); warm nav-start **≤50 ms**; loaded single page **≤300 MiB** (baseline 201.53 / 202.75 MiB). |
| **V05** | WinHTTP segmented download throughput | Local Python `ThreadingHTTPServer` supporting `Accept-Ranges: bytes` + 100 MB random payload + non-Range endpoint + dropped-socket resume | 8-conn throughput ≥ single-stream & near loopback limit; zero UI stutter; Pause -> kill/restart -> Resume via `.searchdl` matches SHA-256 exactly; non-Range falls back cleanly; `blob:`/`data:`/`POST` handed to WebView2. |
| **V06** | 5-state lifecycle & protections | Unit tests + multi-tab load with audio/download/form/pin flags + synthetic >2 GB watchdog | Budget scales per RAM tier (4/7/10/16/20); active/audio/download/form/screen-share/keep-awake **never** discarded; pinned prioritized over loose; >2 GB inactive discarded cleanly. |
| **V07** | Crash recovery | Trigger `edge://crash` / kill renderer PID; terminate browser process PID | Renderer crash displays in-tab banner + Reload restores page cleanly; unresponsive shows Wait/Kill; browser process exit recreates env without app crash. |
| **V08** | Atomic session restore | Populate 2 spaces, groups, pinned tabs, 2/4-pane split; graceful close + `TerminateProcess` mid-idle | Restores exact tabs/groups/spaces/pins/split; zero private tabs restored; zero corrupt JSON; `.tmp` cleaned. |
| **V09** | Private isolation | Simultaneous Normal + Private tabs setting cookies/localStorage/history/downloads; restart & close last private tab | `privateVerified && actualPrivate`; zero cookie bleed; zero URLs/titles/downloads/`.searchdl` persisted from Private; `Ctrl+T`→Normal / `Ctrl+Shift+N`→Private (`#2881`, `#2925`). |
| **V10** | Multi-profile isolation | Create `Default` + `Work` profiles on shared env; set distinct cookies/bookmarks/prefs; delete `Work` | Shared browser process collection (no duplicate env bloat); cookies & stores completely isolated; delete removes profile cleanly. |
| **V11** | Security regressions | Unit + interactive: XSS payload in bookmark/download/hidden host (`'\"\\<script>`); malicious page sets `document.title='__SEARCH_HIDE__:...'`; HTTPS password vs `http://` page; `evil.co.uk` vs `bank.co.uk`; IDN `xn--` / `@` / subdomain spoof; `filters.txt` 200k-line cap | **Zero** script execution on `search.internal`; **zero** Curtain injection; **zero** HTTP password leak; `evil.co.uk` blocked; phishing interstitial triggers; cap enforced at 150k rules. |
| **V12** | Find, Reader, PDF, Screenshot, PiP | Local fixture tests | `ICoreWebView2Find` shows exact `active / total` & clears on close; Reader dark mode renders dark on Light OS (`BUG-10`); PDF toolbar/print/save works; `CapturePreview` saves valid PNG & copies clipboard; HTML5 PiP enters/exits. |
| **V13** | Permissions & granular Clear Data | Local test page requesting geo/mic/cam/notifications + Clear Cookies-only vs History-only | Prompt appears, Allow/Deny persists to `permissions.json` & applies next visit; clearing cookies leaves history/passwords intact. |
| **V14** | High-refresh animation, DPI & resize | 100%, 125%, 150%, 200% DPI + live 2-pane & 4-pane drag resize + sidebar fold/hover under high-Hz display | Zero frame spikes >50 ms shell long-task; p95 frame ≤16.7 ms @60 Hz (≤8.3 ms @120 Hz); zero stuck drag capture after Alt+Tab; `KillTimer` verified when idle. |
| **V15** | Visual & screenshot parity | Capture Blank Dark, Blank Light (`--theme light`), Active Sidebar (pinned + groups + tabs + active #400 scrolled), Top Strip, Quick Switcher, Download Popover, High Contrast | Visual parity with `.github/screenshot.png` & `Design.swift`: zero emojis, crisp 1.5 px vector strokes, no clipped labels, WCAG AA ≥4.5:1 for `muted/frame` & `unsafe/frame` (fix 4.31:1 / 4.48:1 baseline), active Space dot visually prominent, loading spinner correct color (`BUG-26`). |
| **V16** | Unit suites (`-AllTests`) | `prototype_core_tests`, `downloads_lifecycle_tests`, `privacy_security_tests`, `prefs_data_tests` | 100% pass under `/W4 /O2 /std:c++20 /utf-8`, zero warnings. |
| **V17** | Upstream 43-issue matrix | Update `windows/docs/REGRESSION-MATRIX.md` after each slice | Never mark resolved by engine change alone; every item links explicit Windows test + result. |

---

## 7. Phase Execution Sequence

1. **Phase 1 (in progress):**
   - `@architect`: plan complete (`windows/docs/IMPLEMENTATION-PLAN.md`).
   - `@verifier`: baseline measurements & audit (`windows/docs/BASELINE-BENCH.md`).
   - `@downloads-perf`: `search_downloads.h` + `search_lifecycle.h` + tests.
   - `@privacy-sec`: `search_shield.h` + `search_permissions.h` + `search_vault.h` + tests.
2. **Phase 2 (parallel, non-overlapping):**
   - `@prefs-data`: upgrade `search_prefs.h`, `search_data.h`, `design_tokens.h` + tests.
   - `@chrome-ui`: upgrade `d2d_chrome.h`, `search_internal_pages.h`, `search_scripts.h`, `extract_scripts.py`.
3. **Phase 3 (single owner integration):**
   - `@shell-integrator`: wire all modules into `main.cpp`, update `build.ps1` (`winhttp.lib`, `bcrypt.lib`, `-Prod`, `-AllTests`), archive/remove dead `native_sidebar.h`, update `PORT_SYNC.json`.
4. **Phase 4 (independent verification):**
   - `@verifier`: run `V01–V16` against Release & `-Prod` builds, compare before/after vs `BASELINE-BENCH.md`, inspect screenshots, update `REGRESSION-MATRIX.md`.
