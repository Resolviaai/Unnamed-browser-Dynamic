# Baseline Benchmark & Code Audit (`Search.exe`)

Date: 2026-12-31 (IST)  
Role: Independent Verifier & Performance Auditor (read-only on `windows/src/*`, `Sources/*`, `Tests/*`)  
Artifacts: `windows/build/baseline-verify/` (`blank-{1,2,3}.json`, `blank-400.json`, `local-normal.json`, `local-private.json`, `hello-probe.json`, `blank-1.png`, `blank-400.png`)

---

## 1. Hardware, OS & Binary Specs

| Property | Value |
|---|---|
| OS | Microsoft Windows 11 Home Single Language, Build 26300 (`10.0.26300`, 64-bit) |
| CPU | AMD Ryzen 5 5600H with Radeon Graphics (6 cores / 12 logical CPUs) |
| RAM | 23.35 GiB physical (8.96 GiB free during run) |
| GPU | AMD Radeon(TM) Graphics (integrated active display), Radeon RX 5500M |
| Primary Display | 1920×1080 @ 60 Hz (`MaxRefreshRate: 60`), logical `1536×864` (125% scaling; PowerShell `Graphics.DpiX` returned `96x96` because the shell host is DPI-unaware, while `Search.exe` declares `PerMonitorV2` in `app.manifest` and captured `1262×773` client pixels for the `1280×820` outer window) |
| Windows Theme | `AppsUseLightTheme = 0`, `SystemUsesLightTheme = 0` (Dark mode active) |
| WebView2 Runtime | Evergreen `159.0.4402.78` |
| WebView2 SDK | `1.0.4443.33` |
| Binary Under Test | `windows/build/Search.exe` — 864,768 bytes, built `2026-12-31T01:55:38.8292176+05:30` |
| Local HTML Fixture | `file:///project/Tests/FieldFixtures/amazon-search.html` (984 bytes) |

> **Reproducibility note:** All runs used PowerShell `Start-Process -FilePath ... -ArgumentList <quoted> -Wait -PassThru`. Paths containing spaces (`search browser`) **must** be explicitly double-quoted inside `-ArgumentList` when passed to `Start-Process`. (An initial unquoted invocation created stray files/folders in `c:\Users\<user>\Downloads\`; those were verified by timestamp/name and removed.)

---

## 2. Measured Baseline Benchmarks

### 2.1 Blank Idle (3 repeats, `--blank-bench ... --hold-ms 1000`)

| Metric | Run 1 | Run 2 | Run 3 | Median | p95 | Prior GDI `SearchProto` (`blank.json`) |
|---|---:|---:|---:|---:|---:|---:|
| `windowMs` (from `wWinMain`) | 169.33 ms | 142.24 ms | 127.83 ms | **142.24 ms** | **166.62 ms** | 29.73 ms |
| `tabsCreatedMs` | 185.74 ms | 158.77 ms | 144.28 ms | **158.77 ms** | **183.05 ms** | N/A |
| Tab-create delta (`tabsCreatedMs - windowMs`) | 16.42 ms | 16.54 ms | 16.45 ms | **16.45 ms** | **16.53 ms** | N/A |
| `elapsedMs` (internal) | 1,175 ms | 1,146 ms | 1,130 ms | **1,146 ms** | **1,172.10 ms** | 1,040 ms |
| `wallMs` (`Start-Process`) | 2,097.3 ms | 2,033.9 ms | 2,041.0 ms | **2,041.0 ms** | **2,091.7 ms** | N/A |
| Private Bytes | 41,574,400 B (39.65 MiB) | 41,725,952 B (39.79 MiB) | 41,717,760 B (39.79 MiB) | **41,717,760 B (39.79 MiB)** | **41,725,132.8 B (39.79 MiB)** | 1,884,160 B (1.80 MiB) |
| Private Working Set | 21,856,256 B (20.84 MiB) | 21,815,296 B (20.80 MiB) | 21,868,544 B (20.86 MiB) | **21,856,256 B (20.84 MiB)** | **21,867,315.2 B (20.85 MiB)** | 1,298,432 B (1.24 MiB) |
| Working Set | 58,417,152 B (55.71 MiB) | 58,388,480 B (55.68 MiB) | 58,429,440 B (55.72 MiB) | **58,417,152 B (55.71 MiB)** | **58,428,211.2 B (55.72 MiB)** | 10,670,080 B (10.18 MiB) |
| Process count (sampled/API) | 1/1 | 1/1 | 1/1 | 1/1 | 1/1 | 1/1 |

**Key takeaway:** Switching from GDI `SearchProto` to Direct2D/DirectWrite + DXGI hardware target in `Search.exe` increased blank idle startup (`windowMs`) by **~4.8×** (29.7 ms → 142.2 ms median) and blank idle Private Bytes by **~22×** (1.80 MiB → 39.79 MiB), Private Working Set by **~16.8×** (1.24 MiB → 20.84 MiB). WebView2 was **not** launched (`environmentMs: 0`). There is also a ~0.9 s exit tail between `elapsedMs` (~1,146 ms) and `wallMs` (~2,041 ms).

### 2.2 400 Blank Tabs (`--blank-bench ... --tabs 400 --hold-ms 1000 --capture-shell`)

| Metric | Value | Delta vs 1-Tab Median | Per Extra Tab (`/ 399`) | Per Tab (`/ 400`) |
|---|---:|---:|---:|---:|
| `windowMs` | 131.81 ms | −10.43 ms | — | — |
| `tabsCreatedMs` | **148.36 ms** | −10.41 ms | — | — |
| Tab-create only (`tabsCreatedMs - windowMs`) | **16.54 ms** | **+0.09 ms** | ~0.23 µs | ~41.4 µs |
| Private Bytes | **42,450,944 B (40.48 MiB)** | **+733,184 B (+716.0 KiB)** | **1,837.6 B/tab** | 1,833.0 B/tab |
| Private Working Set | **22,315,008 B (21.28 MiB)** | **+458,752 B (+448.0 KiB)** | **1,149.8 B/tab** | 1,146.9 B/tab |
| Working Set | **58,892,288 B (56.16 MiB)** | **+475,136 B (+464.0 KiB)** | **1,190.8 B/tab** | 1,187.8 B/tab |
| `elapsedMs` / `wallMs` | 1,147 ms / 2,027.1 ms | — | — | — |
| WebView2 processes | 0 (`apiProcessCount: 1`) | — | — | — |

**Key takeaway:** Lazy blank-tab creation works well for RAM/CPU (**~1.84 KB Private Bytes/tab** and virtually flat 16.5 ms creation time for 400 unloaded tabs). However, `blank-400.png` revealed critical tab-column UX bugs (see Section 2.5).

### 2.3 Local HTML Fixture — Normal vs Private (`amazon-search.html`, `--hold-ms 1000`)

| Metric | Normal (`local-normal.json`) | Private (`local-private.json`) | Prior GDI Normal (`local-normal.json`) | Prior GDI Private (`local-private.json`) |
|---|---:|---:|---:|---:|
| `exit` / `navigationError` | `0` / `0` | `0` / `0` | `0` / `0` | `0` / `0` |
| `privateVerified` / **`actualPrivate`** | `true` / **`false`** | `true` / **`true`** | `true` / `false` | `true` / `true` |
| **`passwordAutosave`** | **`true`** | **`false`** | *(not recorded)* | *(not recorded)* |
| `windowMs` | 151.17 ms | 112.55 ms | 23.65 ms | 26.27 ms |
| `environmentMs` | 157.25 ms | 117.56 ms | 33.88 ms | 36.48 ms |
| `controllerMs` | **465.40 ms** | **416.16 ms** | 435.33 ms | 426.90 ms |
| `navigationStartMs` | **473.49 ms** | **424.19 ms** | 439.94 ms | 432.42 ms |
| `navigationEndMs` | **522.54 ms** | **479.91 ms** | 553.87 ms | 500.80 ms |
| Nav duration (`end - start`) | 49.05 ms | 55.72 ms | 113.93 ms | 68.38 ms |
| `elapsedMs` / `wallMs` | 1,522 ms / 2,036.4 ms | 1,484 ms / 2,022.9 ms | 556 ms | 508 ms |
| Process count (sampled/API) | 6/6 (`allReportedPidsSampled: true`) | 6/6 (`allReportedPidsSampled: true`) | 6/6 | 6/6 |
| Private Bytes | **211,320,832 B (201.53 MiB)** | **212,598,784 B (202.75 MiB)** | 165,474,304 B (157.81 MiB) | 126,738,432 B (120.87 MiB) |
| Private Working Set | **112,373,760 B (107.17 MiB)** | **113,090,560 B (107.85 MiB)** | 99,110,912 B (94.52 MiB) | 79,036,416 B (75.38 MiB) |
| Working Set | **405,831,680 B (387.03 MiB)** | **406,716,416 B (387.88 MiB)** | 358,387,712 B (341.79 MiB) | 324,091,904 B (309.08 MiB) |
| Probe | `origin:file://, pip:true, ready:complete, webAuthn:true` | same | same | same |

**Key takeaway:**
- `actualPrivate` and `passwordAutosave` both pass verification (`true`/`false` separation works on single-tab fresh profiles).
- First navigation start (`473.49 ms` normal / `424.19 ms` private) still exceeds the **350 ms** cold-first-navigation goal — dominated by synchronous D2D init (`~113–151 ms`) plus WebView2 controller creation (`~300–310 ms`).
- Total Private Bytes jumped **+43.7 MiB** (normal) and **+81.9 MiB** (private) vs `SearchProto`, driven largely by the D2D/DXGI shell baseline (+~38 MiB).

### 2.4 Windows Hello / WebAuthn Probe (`https://search-hello.test/index.html`)

| Metric | Value |
|---|---|
| `exit` / `navigationError` | `0` / `0` |
| `windowMs` / `environmentMs` / `controllerMs` | 119.54 ms / 124.11 ms / 439.72 ms |
| `navigationStartMs` / `navigationEndMs` (dur) | 449.18 ms / 575.34 ms (126.16 ms) |
| `elapsedMs` (internal) / **`wallMs` (`Start-Process`)** | **624 ms** / **8,099.3 ms** *(~7.48 s post-`BenchFinish` exit tail!)* |
| `privateVerified` / `actualPrivate` / `passwordAutosave` | `true` / `false` / `true` |
| Process count (sampled/API) | 6/6 (`allReportedPidsSampled: true`) |
| Private Bytes / Private WS / Working Set | **220,733,440 B (210.51 MiB)** / **125,079,552 B (119.29 MiB)** / **420,466,688 B (400.99 MiB)** |
| `nativeAvailable` / `nativeHresult` | **`true`** / **`0` (`S_OK`)** |
| WebView2 `secure` / `webAuthn` / `platform` / `conditional` | **`true`** / **`true`** / **`true`** / **`true`** |

**Notable observation:** `hello-probe` exited cleanly (`exit=0`) in `624 ms` internally, yet `Start-Process -Wait` blocked for **8,099.3 ms** (~7.5 s after `BenchFinish` posted `WM_CLOSE`). Worth investigating in Phase 2 (likely WebView2 child-process graceful teardown / flush timeout when closing immediately after `Runtime.evaluate` without `--hold-ms`).

### 2.5 Visual Capture Review & Light Theme Audit

- **Captured Blank Dark (`blank-1.png`, 1262×773):** Overall minimal aesthetic matches `.github/screenshot.png` well — crisp anti-aliased sidebar icons, 10 px rounded stage card with hairline edge, clean centered `"Search"` wordmark, omnibox pill, and bottom utility row. Issues visible:
  - In `Personal` / `Work` space dots, active `Personal` uses neutral grey (`kSpaceColours[0]`) while inactive `Work` shows saturated blue (`kSpaceColours[1]`), making the inactive dot look more prominent than the active dot.
  - `Ctrl+Shift+N` hint chip relies on fragile index sniffing (`d2d_chrome.h:820`: `hi.key[0] == L'C' && hi.key[5] == L'S'`), leaving slightly tight padding relative to other chips.
  - No profile chip, tab group header, downloads badge, shield counter, zoom pill, or screenshot button.
- **Captured 400 Blank Tabs (`blank-400.png`, 1262×773):**
  - **Active tab #400 is completely off-screen** — `SelectTab` never scrolls `g_chrome.scrollY` to bring the active tab into view.
  - **Zero scrollbar thumb or overflow fade indicator** in the sidebar tab list; 384 off-screen tabs have no visual affordance.
- **Windows Light Theme:** Could **not** be visually captured without mutating user `HKCU\...\AppsUseLightTheme` (currently `0`), because `--bench` skips loading `prefs.json` (`main.cpp:2038-2046`) and exposes no `--theme light` flag. Static WCAG 2.1 contrast audit of `design_tokens.h` and `search_internal_pages.h`:

| Pair | Light Ratio | Dark Ratio | WCAG AA (4.5:1) |
|---|---:|---:|---|
| `ink` / `ground` | 17.94:1 | 14.57:1 | Pass |
| `ink` / `frame` | 16.24:1 | 15.88:1 | Pass |
| `muted` / `ground` | 4.76:1 | 5.61:1 | Pass |
| **`muted` / `frame`** (inactive tabs, foot labels) | **4.31:1** | 6.11:1 | **FAIL (Light < 4.5:1)** |
| `internal --muted` / `--card` (`#737373` / `#f9f9f9`) | 4.50:1 | 5.18:1 | Borderline (Light) |
| **`internal --muted` / `--frame`** (`#737373` / `#f4f4f4`) | **4.31:1** | — | **FAIL (Light < 4.5:1)** |
| `safe` / `frame` | 4.57:1 | 10.63:1 | Pass |
| **`unsafe` / `frame`** | **4.48:1** | 11.10:1 | **FAIL (Light < 4.5:1)** |
| `faint` / `frame` (disabled icons / switch off-track) | 1.62:1 | 2.36:1 | Low (check switch track visibility) |

---

## 3. Prioritized Bug, Security, UI/UX & Gap Audit

### P0 — Critical Bugs, Security, UAF & Broken Core Functionality

1. **Dangling reference / Use-After-Free in `ShowTabContextMenu`** — `windows/src/main.cpp:1461-1485`  
   Holds raw reference `auto& t = g_tabs[tabIdx];` across `TrackPopupMenu(...)` (nested modal message loop). Any tab close/insert/reorder triggered by IPC, timer, popup, or `ProcessFailed` while the menu is open invalidates `t`, causing UAF on `t->pinned`, `t->id`, `t->muted`, `t->isPrivate`. Also `cmd == 3` (`Split with active pane`) sets `g_splitTabId` without calling `EnsureTabWebView(t.get())`.
2. **Stored persistent CSS injection via spoofable `document.title` signal** — `windows/src/search_scripts.h:529-531`, `windows/src/main.cpp:995-1003`  
   Element picker sends its selector via `document.title = '__SEARCH_HIDE__:' + sel`. Any untrusted webpage can execute `document.title = '__SEARCH_HIDE__:body'` to inject permanent `display:none !important` rules into `hidden.json`. Replace with a host-armed one-shot flag/nonce or `ExecuteScript` completion result.
3. **Broken `onclick` JS string escaping breaks every Downloads Open/Show button & permits attribute JS injection** — `windows/src/search_internal_pages.h:527-528, 542-543, 552-553, 561-562, 493-495`  
   `esc()` converts `'` to `&#39;`, which HTML decodes *before* JS parses inline `onclick="... '${esc(x)}'"`. Windows paths containing `\` (e.g., `C:\Users\...\Downloads\file.pdf`) corrupt JS string escapes (`\U`, `\r`, `\n`, `\t`), breaking Download `Open`/`Show`. Titles/URLs containing `'` or `\` break out of strings and execute arbitrary JS inside privileged `https://search.internal/` (which has WebMessage access to `openDownloadFile`, `deletePassword`, etc.!). Replace inline `onclick` string interpolation with `data-*` attributes + delegated event listeners.
4. **`Tab` stays `isInternal = true` if navigated externally** — `windows/src/main.cpp:978`  
   `SourceChanged` returns early when `tab->isInternal` is `true`, so if a navigation leaves `https://search.internal/`, `isInternal` remains `true` (leaving `IsWebMessageEnabled(TRUE)` active and permanently breaking URL display, History, Shield, Curtain, Dusk, Password Autosave, and Bookmarking on that tab).
5. **Unvalidated `openUrl` & `openDownloadFile` / `showDownloadInFolder` RPCs** — `windows/src/main.cpp:737-740, 826-828`  
   - `openUrl` (`newTab: false`) skips `NormalizeAddress`, `MapSpecialHosts`, `SyncChromeAndLayout`, `ScheduleSessionSave`, and allows arbitrary schemes (`javascript:`, `file:`, `data:`) or `search://` (which fails in WebView2 with `isInternal=false`).
   - `openDownloadFile` / `showDownloadInFolder` pass arbitrary strings directly to `ShellExecuteW` without verifying the path exists in `g_downloads` (arbitrary local executable launch risk if internal page JS is injected).
6. **`CMD_SPLIT_TOGGLE` fails silently when `g_tabs.size() == 1` and `tabsNewPlace == "top"`** — `windows/src/main.cpp:1680-1691`  
   `CreateTab` inserts at index `0` and activates it, then `g_splitTabId = g_tabs.front()->id` assigns the *active* tab as its own split partner, failing `sec != at`.
7. **Broken "Tab layout" segmented control in Settings** — `windows/src/search_internal_pages.h:307`  
   `segRow(..., [['true','Sidebar'],['false','Top strip']], ...).replace("'true'",'true').replace("'false'",'false')` leaves `STATE.prefs.sidebar` as boolean `true`/`false` while option values are strings `'true'`/`'false'`, so `cur === val` is always `false` — neither button ever highlights as active.
8. **Missing `ProcessFailed` crash recovery UI & kind dispatch** — `windows/src/main.cpp:1084-1088`  
   Ignores `COREWEBVIEW2_PROCESS_FAILED_KIND` (`BROWSER_PROCESS_EXITED` requires environment/process recreate, not reload; `RENDER_PROCESS_EXITED` / `FRAME_RENDER_PROCESS_EXITED` need inline recovery card with Reload/Restore button instead of a 3.2 s toast over a dead surface).
9. **Password Vault security gaps (plaintext in RAM, no HTTP-vs-HTTPS guard, re-prompts Hello to hide)** — `windows/src/search_data.h:389-490`, `windows/src/main.cpp:754`, `windows/src/search_internal_pages.h:624-627`  
   - Plaintext passwords persist indefinitely in `VaultEntry::password` (`std::wstring`) with no `SecureZeroMemory` on entry removal/destruction.
   - `matchingHost` (`search_data.h:482`) ignores scheme (would leak HTTPS credentials to `http://` pages if autofilled) and fails to lowercase bare hostnames without `://`.
   - `protectBlob`/`unprotectBlob` use no optional entropy; `importCsv` (`search_data.h:500`) splits strictly on `\n` (breaks quoted multiline entries) and fails on UTF-8 BOM.
   - Clicking **Hide** on an already-revealed password calls `revealPassword` on the host, prompting **Windows Hello again just to hide it**.

### P1 — High-Impact Performance, Stability, Security & UI/UX Bugs

10. **Synchronous full-file JSON rewrite of up to 5,000 history entries on every navigation** — `windows/src/main.cpp:932`, `windows/src/search_data.h:202-244`  
    UI-thread stall on every `NavigationCompleted` (`WriteFileAtomic` uses `MOVEFILE_WRITE_THROUGH`). Move to batched/debounced background write or compact append/SQLite-style storage.
11. **`WriteFileAtomic` collides on concurrent `.tmp` and skips `FlushFileBuffers`** — `windows/src/search_prefs.h:293-305`  
    Fixed `path + L".tmp"` races across threads/instances; `std::ofstream::flush()` only flushes stdio buffers, not OS kernel cache, risking zero-byte files on power loss.
12. **`Shield` blocker allocates heap `std::wstring` on every suffix, ignores case, and has a `.co.uk` PSL bug** — `windows/src/search_shield.h:67-146`, `windows/src/main.cpp:856`  
    - `blockedDomains_.contains(std::wstring(cur))` allocates on every domain label of every HTTP request despite claiming "Zero allocations".
    - `hostSpan` does not lowercase hosts (`DOUBLECLICK.NET` bypasses blocking).
    - `isSameSite` compares only the last two labels — treats `evil.co.uk` and `bank.co.uk` as same-site, bypassing blocking on `.co.uk`/`.com.au`/`.co.jp`.
    - `stripClickIds` (`search_shield.h:84-118`) is case-sensitive (`UTM_SOURCE` passes) and cancelling+`Navigate()` in `NavigationStarting` (`main.cpp:908`) drops referrer/POST/redirect context.
    - `AddWebResourceRequestedFilter(L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL)` sends cross-process IPC for every `data:`, `blob:`, and `search.internal` request.
13. **Shutdown hazards & late async callbacks hitting dead `g_hwnd` / un-cancelled `g_downloads`** — `windows/src/main.cpp:117, 629-644, 1055-1069, 1937-1949, 2121-2122`  
    - `WM_DESTROY` never nulls `g_hwnd` and never calls `g_tabs.clear()` (deferred until after message loop exit at line 2121).
    - `op->add_BytesReceivedChanged` / `add_StateChanged` never check `g_closing` or persist/unregister tokens.
    - `hello-probe` showed a **~7.48 s exit delay** (`elapsedMs: 624` vs `wallMs: 8,099.3`).
14. **Dead / unenforced Settings toggles (dishonest UI)** — `windows/src/search_prefs.h:460-496`, `windows/src/main.cpp`  
    At least 16 settings render and save to `prefs.json` with **zero runtime effect**: `quit.confirm`, `downloads` (`downloadsDir` ignored in `openDownloadsFolder` at `main.cpp:822`), `downloads.ask`, `downloads.open`, `tabs.closeGoesBack`, `tabs.keepWindow`, `tabs.dropOnto`, `search.suggest`, `search.customSuggest`, `hiding.shapes`, `wheel.zoom`, `keys.backspaceBack`, `links.peek`, `privacy.httpsFirst`, `notifications.ask`, `sidebar.icons`, `tabs.memory`, `update.install`.
15. **Per-site `PermissionRequested` handler is a no-op outside bench mode** — `windows/src/main.cpp:1078-1082`  
    Zero persistence, zero prompt/decision UI, ignores `notifications.ask`.
16. **Quick Switcher keyboard trap + no live filter + unreachable items** — `windows/src/main.cpp:1581-1595, 1695, 2065-2075`, `windows/src/d2d_chrome.h:842-863`  
    - Pressing `Ctrl+K` while `g_addrEdit` is focused does not blur/hide `g_addrEdit`, so `g_addrEdit` captures `Up/Down/Esc/Enter`.
    - No text input / live filtering; hard-capped at 8 rows (`d2d_chrome.h:846`), making tabs > 8 and Settings/Passwords/Bookmarks/History unreachable.
    - Subtitle column fixed at `right - 120` overlaps long titles on narrow windows.
17. **Bookmarks/History search input loses focus on every keystroke** — `windows/src/search_internal_pages.h:516, 538`  
    `onSearchInput` calls `renderView()`, recreating the entire DOM `<input>` element on each character.
18. **Tab list scroll bugs (verified in `blank-400.png`)** — `windows/src/main.cpp:1310-1325`, `windows/src/d2d_chrome.h:576-577`  
    `SelectTab` never scrolls `g_chrome.scrollY` into view; no scrollbar thumb or overflow fade indicator.
19. **Top-strip layout parity gaps** — `windows/src/d2d_chrome.h:651-707`  
    Missing bookmark button, insecure lock icon, sidebar fold toggle, Spaces dots, pinned tab compact styling, `tabsHighContrast`, `tabsDimSleeping`, loading spinner, private badge, overflow scroll/menu, and compact-height sizing.
20. **Missing/conflicting keyboard shortcuts & AltGr bug** — `windows/src/main.cpp:222, 1581, 2065-2105`  
    - `EditProc` checks `GetKeyState(VK_CONTROL) < 0` without `!alt` — breaks European `AltGr` typing.
    - `CMD_MUTE_ACTIVE` (`main.cpp:222`) declared, never handled.
    - `Ctrl+1..9` absent from `AcceleratorKeyPressed` (dead inside webpages) and indexes unfiltered `g_tabs` rather than space-filtered `g_chrome.tabs`.
    - `Ctrl+Shift+C`, `Ctrl+Shift+V`, `Ctrl++`, `Ctrl+-`, `Ctrl+0`, `Alt+Left`, `Alt+Right` absent from `wWinMain` loop (dead on blank tab / chrome focus).
    - `Ctrl+H` absent from `EditProc`.
21. **Download manager missing pause/resume/cancel, persistence, live UI updates, and speed** — `windows/src/main.cpp:1052-1075`, `windows/src/search_data.h:325-345`  
    Uses unthrottled? No — uses WebView2 default single-stream download; never pushes progress updates to `search://downloads`; never persists across restarts; no Pause/Resume/Cancel/Retry/speed/ETA.
22. **Uninitialized brush color on loading spinner & dead `g_findBrush` / `pressed` state** — `windows/src/d2d_chrome.h:95, 594`, `windows/src/main.cpp:271-273, 1946`  
    - `d2d_chrome.h:594` calls `target_->DrawEllipse(...)` without calling `brush_->SetColor(...)`, inheriting whatever color was last used.
    - `ChromeState::pressed` is never set or drawn (no tactile press feedback).
    - `g_findBrush` is allocated/destroyed on every theme refresh and never returned by `WM_CTLCOLOREDIT`.
23. **Light theme WCAG contrast failures** — `windows/src/design_tokens.h`, `windows/src/search_internal_pages.h`  
    `muted/frame` = **4.31:1**, `internal --muted/--frame` = **4.31:1**, `unsafe/frame` = **4.48:1** (all below 4.5:1 AA).
24. **Startup latency regression vs GDI baseline** — Section 2.1 & 2.3  
    `Search.exe` blank `windowMs` = 142.2 ms (vs 29.7 ms in `SearchProto`), Private Bytes = 39.79 MiB (vs 1.80 MiB), local HTML first `navigationStartMs` = 473.5 ms (target: ≤ 350 ms).
25. **`NormalizeAddress` edge cases & `Json::parse` trailing-garbage bug** — `windows/src/search_prefs.h:283, 419`  
    - `Json::parse` never verifies end-of-input and `std::stod` accepts prefixes (`1-2-3` parses as `1`).
    - `NormalizeAddress` line 419 lets `javascript:a.b()` pass the `:` check into `https://javascript:a.b()` instead of searching; `ReadFileAll` has no max-size guard and copies via `ostringstream`.
26. **Virtual host mapping leaks across navigation** — `windows/src/main.cpp:1209, 1363`  
    Navigating an internal tab away from `search://` sets `isInternal=false` without calling `ClearVirtualHostNameToFolderMapping(L"search.internal")`.

### P2 — Missing User Requirements, Polish & Build Hygiene

27. **Missing core requested features (not yet implemented):**
    - **Tab groups** (collapsible colored headers + group bars)
    - **Multiple profiles** (`main.cpp:1222` hardcodes `put_ProfileName(L"Default")`)
    - **Address-bar autocomplete dropdown** (history / bookmarks / open tabs / commands / optional engine suggest)
    - **4-pane split view** (currently 2-pane only)
    - **Segmented high-speed WinHTTP download manager + `.searchdl` resume**
    - **PDF toolbar / print / save controls** (relies on bare WebView2 defaults, no print/save shortcut wired)
    - **Screenshot capture** (`CapturePreview` PNG → save / clipboard)
    - **Granular Clear Browsing Data** (currently `ClearBrowsingDataAll` only; cannot select cookies / cache / history / downloads / storage separately)
    - **Third-party cookie controls** (no classifier/header stripping or UI setting)
    - **Phishing / homograph / malicious-site protection** (no punycode, `@` authority, IP-literal, or blocklist check)
    - **Find match count (`activeMatchIndex / matchCount`)** (`main.cpp:1376-1396` never subscribes to `MatchCountChanged` / `ActiveMatchIndexChanged`)
    - **Micro-animations / high-refresh `FramePacer`** (0 CPU at rest; smooth hover, fold, find bar, quick switcher, spinner)
    - **Compact storage / TTL pruning / disk budget**
    - **Bookmarks bar overflow `>>` menu & folders dropdown** (`d2d_chrome.h:709-721` silently clips overflowing bookmarks and guesses width with `bm.title.size() * 6.5f` instead of `IDWriteTextLayout`)
    - **Bookmarks export** (import only) & **password generator / CSV export / never-save list**
    - **Non-destructive Reader mode exit** (currently wipes `document.body` and forces full `Reload()`)
28. **Window / DPI / cursor / shutdown hygiene:**
    - `main.cpp:1753`: `WM_SIZE` does not guard `wp == SIZE_MINIMIZED` (resizes D2D target to `0×0`).
    - `main.cpp:1814-1820`: Sets cursor in `WM_MOUSEMOVE` instead of `WM_SETCURSOR` (causes cursor flicker).
    - `d2d_chrome.h:314-317`: `drawText` mutates `SetTextAlignment` on shared `IDWriteTextFormat`.
    - `d2d_chrome.h:820`: Fragile `hi.key[0] == L'C' && hi.key[5] == L'S'` width check for `Ctrl+Shift+N`.
    - `d2d_chrome.h:501`: `layout_.addrEditRect` only computed during `render()`, stale if `BeginAddressEdit` precedes paint.
    - `search_data.h:16`: `NewUuid()` ignores `CoCreateGuid` `HRESULT`.
    - `build.ps1:2, 31, 33`: Unused `$SdkPackage` param; hardcoded SDK `1.0.4443.33` and VS `[17.0,18.0)`; missing `winhttp.lib` / `bcrypt.lib` (needed in Phase 2); no `/guard:cf` hardening; `version.lib` unused; fragile mid-string raw-literal splits in `search_internal_pages.h:284, 492-493, 631`.
    - `main.cpp:1763` (`WM_DPICHANGED`): `g_dpi` updates cleanly, though secondary monitors at mixed DPI (100% / 125% / 150%) and High Contrast live toggling still need interactive verification once Phase 2 lands.

---

## 4. Recommended Phase 2 Priority Gate

1. Fix **P0 #1–#9** before merging feature work (especially `ShowTabContextMenu` UAF, `document.title` CSS injection, `onclick` JS escaping, `isInternal` escape hatch, `openUrl`/`openDownloadFile` validation, `CMD_SPLIT_TOGGLE`, `sidebar` segRow bug, `ProcessFailed` UI, Vault security).
2. Wire Phase 2 modules (`search_downloads.h`, `search_lifecycle.h`, `search_shield.h`, `search_permissions.h`, `search_vault.h`) and kill dead prefs (either implement or remove).
3. Optimize startup (`windowMs` & `navigationStartMs` toward ≤ 350 ms; investigate the 7.48 s `hello-probe` exit tail) and async-debounce `SaveHistory`.
4. Fix Quick Switcher live filter / focus trap, active-tab auto-scroll + scrollbar thumb, top-strip parity, Light theme WCAG AA contrast (`muted/frame`, `unsafe/frame`), and `blank-400` / Light visual re-captures.
