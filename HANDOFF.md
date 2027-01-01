# SAPPION · 1 January 2027

## Linux memory measurement follow-up · 1 January 2027

The screenshot identifies dynamic-browser as the native shell at 35.4 MB. Brave accounts for the 823.8 MB row. The grouped 556.9 MB WebKit entry does not establish parentage. Python is a build/test helper here. Use `python3 linux/memory_report.py` from an updated checkout while the browser runs to count only its descendants. The script also works with the existing release and reads process statistics only. The release binary is unchanged.

The latest optional test sampler uses browser-tree PSS instead of the older whole test process group. With an isolated 4 GiB systemd MemoryMax limit under WSL2/Xvfb, two loopback tabs fell from 499.2 to 458.8, 506.2 to 466.6 and 502.6 to 466.6 MiB as one renderer slept. A simultaneous unrelated instance stayed outside the measured tree. A separate one-page run of the released binary measured 435.3 MiB. These are local observations. The cap does not emulate an entire 4 GB laptop or its graphics driver. Obtain before/after snapshots on the actual machine and original pages to diagnose any remaining growth.

## Linux prerelease and Windows follow-up · 1 January 2027

The older installed hashes, private repository assumptions and native Password Manager dialog notes below are historical. The public [Linux prerelease](https://github.com/Resolviaai/Unnamed-browser-Dynamic/releases/tag/v1.0.32-linux.1) targets commit 439bddb. Read [the combined changelog](CHANGELOG.md) for the platform split. The macOS upstream VERSION file is unchanged.

### Linux

- OpenCode stopped after 76ce12e. [That CI run](https://github.com/Resolviaai/Unnamed-browser-Dynamic/actions/runs/53108453268) failed due to an undeclared Page type and a nonexistent WebKit method. Commits 7775ed6 and c31f255 replace the stale current-page pointer with notebook selection, use monotonic idle timestamps and restore WebKit session history. Releasing the widget alone left a cached renderer alive in the first local trial. The current code disconnects the idle view’s signals, terminates its renderer and drops the view. Independently created same-site tabs are covered by the smoke test.
- The sweep runs once per minute after ten minutes of inactivity. It skips active, audible, loading, errored, potentially edited and non-GET submission tabs. Keystrokes are never stored. This is a conservative heuristic. Verify long-running web apps, pointer-only editing, form state, media and resumption on the reporter’s actual machine before claiming the original 800 MB case is resolved.
- Ubuntu 24.04 WSL2 with GTK 4.14.5 and WebKitGTK 2.52.6 passed 84 navigation and filter checks plus the isolated GTK smoke test. Three repeated same-site tests dropped from two renderers to one. Process group PSS in MiB went from 539.6 to 500.7, 548.3 to 510.1, and 551.1 to 509.2. The sample includes Xvfb and helper processes. It advances the idle clock on a loopback fixture. A separate clean archive build also passed. Hardware acceleration and a physical Linux desktop were not tested.
- Reproduce with the commands in [linux/README.md](linux/README.md), then run `SAPPION_MEMORY_SAMPLE=1 ctest -V --test-dir build/linux` and `(cd build/linux && cpack -G DEB)`. Windows-hosted builds used a Linux-native temporary build tree. The WSL prerequisite installation completed configuration of an interrupted man-db package before installing the build dependencies.
- [Release commit CI](https://github.com/Resolviaai/Unnamed-browser-Dynamic/actions/runs/53149134096) passed. Tested the extracted production binary against loopback on Xvfb, compared it to the tested build, validated the desktop file, checked apt dependency resolution with a simulated install, and downloaded both assets back from GitHub. No system install was performed. Package `sappion-1.0.32-linux.1-x86_64.deb` has SHA-256 `3de34d85e0b3940e22d97150c87f5bbc2bdbbbd3344f6acb94de9ecc4a4c3429`. Local artifacts live in `build/sappion-release`. GitHub Pages serves main at the repository root. The download card lives under docs/. Keep docs/releases.json in sync with prereleases.

### Windows

- Commit 3a6b196 adds a JPEG/PNG picker in Settings → Themes. WIC bounds the source, strips metadata and writes a resized new-tab.jpg in the app data directory. All normal profiles share the theme. Private tabs omit the image. The decoded brush is released off the new-tab screen. The lower-memory request now has a separate five-second timer, while renderer sampling remains on a one-minute timer. Visible bookmark icons use at most three simultaneous requests. The origin bitmap cache is bounded.
- Commit 6ce7e29 opens the password store only after Windows verification. Changing tabs or leaving the Passwords panel relocks it. A failed decrypt blocks access and failed writes leave the previous in-memory store intact. CSV export requires a new filename and explicit plaintext confirmation. WebView2 autofill remains separate. Do not collect real passwords or automate Windows authentication.
- Production `windows/build/SAPPION.exe` and `windows/build/Search.exe` match SHA-256 `09C0CEFFEA92156339DF165ECDB95F2AEBBD726E4E354D2296861C841360B3E2`. Previous files have suffix `.3887ed66fcc243c8bd031fcfedfd3c96.before` in the same ignored folder. The open SAPPION-check.exe test instance was left alone. The final benchmark executable was linked as SAPPION-verify.exe.
- Run `windows/build.ps1 -AllTests`. Core 2885, data 416, privacy 282, lifecycle/downloads 129 and extensions 154 passed (3866 total). With a free output name, run `windows/build.ps1 -Bench -OutputName SAPPION-verify.exe`, then `python windows/tests/check_settings.py windows/build/SAPPION-verify.exe` and repeat with check_window.py and check_renderer.py. All passed, including layout, panel relocking, independent input drafts, toolbar previews and both window layouts. The native tests exercise image conversion and invalid files. The actual picker, Windows Hello interaction, voice dictation and comparative multi-tab Windows memory on a live browsing workload still need hands-on verification.
- The installed build also includes OpenCode’s earlier 4fdf015, 52aef08 and 1384f04 for the in-page password manager, history bulk actions, sidebar/window fixes and the themed context menu.

## Earlier checkpoint · Favicons, history, notifications, password manager, dictation (1 Jan evening)

Start in C:\CODE\Dynamic. Commits `3341abf`, `c4c5ac5`, `ddbccce` are pushed to `origin/main`. This section supersedes the installed-build hashes below.

### Installed build

- `windows/build/SAPPION.exe` (1,820,160 B, 01-01-2027 12:11) and identical `windows/build/Search.exe` copy: SHA-256 `0CEDC986A3DEFB64849F0D92E500BCE40A7AE3F98E94EC04FAAC3535E03FC9E5`. Relaunched and left running (responding, title SAPPION). Refresh the `Search.exe` copy after every production build.

### What changed

- **Real favicons everywhere** (`c4c5ac5`): tabs, pinned tabs and the bookmarks bar draw the site's actual favicon. Tabs use WebView2 `ICoreWebView2_15.GetFavicon` PNG via `FaviconChanged` + post-navigation fetch, decoded through WIC into a renderer bitmap cache (`d2d_chrome.h`); private tabs cache by tab id only, never by origin. Bookmark-bar origins fetch their own `/favicon.ico` once (WinHTTP, detached thread, result posted back). Fallbacks are host-derived letters — blank tabs draw a plus, never the page title's first letter. Verified live: a Google "G" favicon rendered in both the sidebar tab mark and the bookmark bar.
- **History dates + export** (`c4c5ac5`): each row shows visit date · time; late `DocumentTitleChanged` titles now update stored entries (`HistoryStore::updateTitle`); Export writes the full history (not the 500-row page cap) as CSV with `Title,URL,Visits,Last visited` local timestamps.
- **Notifications settings** (`3341abf`): dedicated settings page with pause-all, ask toggle, Windows-settings shortcut and per-site rules. Delivery is suppressed in `NotificationReceived` as well as at prompt time (including prior WebView2 grants); private grants are per-tab in memory. The old combined permissions switch moved here.
- **SAPPION Password Manager** (`ddbccce`): per-profile `logins.dpapi` (`windows/src/login_store.h`) — every password DPAPI-sealed with profile+origin+user-bound entropy inside a sealed file; no connection to page scripts, WebView2's autosave store (labelled separately in Settings) or the legacy vault. Settings → Passwords offers Unlock manager / Import CSV / Export CSV / Delete all, each Hello-gated via `UserConsentVerifier` (no Hello = manager stays locked). Native dialog lists/adds/edits/deletes logins and reveals the selected password masked for the verified session. Import is all-or-nothing browser CSV; export warns plainly and deletes partial files.
- **Dictation fixes**: SAPI emits no audio-level events in silence (proven with a standalone probe: full chain HRESULT 0, zero events in 6 s of silence), so the waveform now pulses a baseline while listening; false recognitions/empty phrases no longer kill the session; real audio extends the 20 s timeout; starting from a non-blank tab explains itself via toast instead of failing silently.
- **Layout consistency**: settings rows/actions aligned at three widths (checked), themes gained Amber + inline color editor, and in sidebar layout the bookmarks bar now shares the 32 DIP caption row instead of floating as a second strip above the page (the marked screenshot gap). Top layout unchanged (single 40 DIP strip).

### Verification

- Native suites: core 2885, data/profiles **397** (24 new Password Manager store checks), privacy 282, downloads 129, extensions 154 — 3,847 total, zero `/W4` warnings. `check_settings.py`, `check_window.py`, `check_renderer.py` pass on the bench build.
- Live: favicon rendering (tab + bookmark bar), graceful close/relaunch, production build hash-checked. Not live-verified: the Hello prompt itself and speech recognition with a real voice (probe proved the SAPI chain and event interests; the dialog gate needs the user's Windows authentication). Use a disposable profile for a first manager test: Settings → Passwords → Unlock manager.

## Previous local checkpoint · Windows new tab and Settings

Start in C:\CODE\Dynamic. This work follows local commit 5e06cd7. Use this section before the older notes. Changes are local. No GitHub push, public release, deployment or domain change was made.

### Installed build

- windows/build/SAPPION.exe is the production build. windows/build/Search.exe is an identical copy for the existing pinned shortcut. Both have SHA-256 40E161671D87B4C56095B1763AE3F745E31729EEAA848705908C4985BF87884D. The previous binary, windows/build/Search.before-SAPPION-20270101.exe, matches Search-release-20270101.exe. These are local ignored files. An older instance stayed open at installation. Exit normally and reopen once. The single-instance pipe forwards new launches to the running version.
- windows/launch-search.cmd and the default production build use SAPPION.exe. Future builds need a separate refresh of the pinned Search.exe copy after verification. Preserve the historical profile paths, mutex and pipe. Internal addresses display sappion://settings/... and accept legacy search:// links. About points to https://sappion.com/. Website source and Linux display strings changed. The original macOS source, license, icon and repository identifiers remain intact.

### Key changes

- The latest issue was independent typing. In windows/src/main.cpp one native EDIT moves between the new-tab field and address bar. Tab::centerDraft and addressDraft are separate, memory-only strings. BeginAddressEdit resets completion and undo state and reanchors suggestions. Escape cancels only the active draft. New-tab typing starts in the center. Ctrl+L defaults to address focus. Keep both click targets distinct. Layout comes from windows/src/d2d_chrome.h. A pageContainer child HWND clips WebView2 at rounded corners. The sidebar retains titles at minimum width. Fold animation updates child bounds.
- windows/src/shortcuts.h defines the command catalog. Internal HTML gets a static list of shortcuts at generation time. User overrides arrive via structured preferences. Settings → Keyboard & Mouse offers 35 assignments, conflict detection and reset. Settings → Themes offers 11 choices including custom gradients, hints, branding and six local HTTPS shortcuts hidden on private new tabs. The microphone starts Windows SAPI in-process recognition on demand. It shows audio levels, times out after 20 seconds and leaves the transcript editable.
- One Passwords destination now serves the menu, sidebar and old links. Password saving applies to normal tabs. Contact autofill is under Browsing. The page never receives individual logins. Windows Hello opens Windows sign-in settings. Removal requires native confirmation with No selected by default, and targets only the selected normal profile's WebView2 password data. The legacy vault remains untouched. See windows/docs/SECURE-LOGIN.md. Motion is in Appearance, sleep controls in Performance, and PDF and download options in General.
- The main menu uses Segoe MDL2 Assets. Hover hints are owned nonactivating popups above WebView2. Recent downloads include up to five normal transfers begun by this profile in this process. Private tabs suppress the preview.

### Verification

Run sequentially with MSVC x64, Python and the pinned WebView2 SDK. Use a different executable name if a previous build is open.

~~~powershell
& .\windows\build.ps1 -AllTests
& .\windows\build.ps1 -Bench -OutputName SAPPION-check.exe
python windows/tests/check_settings.py windows/build/SAPPION-check.exe
python windows/tests/check_renderer.py windows/build/SAPPION-check.exe
python windows/tests/check_window.py windows/build/SAPPION-check.exe
& .\windows\build.ps1 -Prod -OutputName SAPPION-candidate.exe
node --check docs/app.js
~~~

- All 3,823 native checks passed (2,885 core, 373 data and profiles, 282 privacy, 129 downloads and lifecycle, 154 extensions). The three Python scripts passed. Bundled pages showed one Passwords entry, 11 theme swatches, 35 shortcut selectors and the extension opt-in. The HTML fixture checked 30 page and theme combinations, duplicate preference ownership, link editing, colors, password controls and key conflicts. The benchmark disables the production WebView message bridge. The static command list renders before the first preference message.
- windows/tests/chrome_checks.h is benchmark-only. Use --blank-bench result.json --check-chrome --capture-shell to exercise Win32 clicks, character messages, independent drafts, suggestions, hover popups, private exclusion with synthetic transfers, and menu icons. Add --top-layout for the camera button. Both layouts passed and filled the 1920 × 1020 work area after maximize, restore and maximize. Local captures under windows/build include side-check.png, top-check.png, menu-check.png, keyboard-ui.png, passwords-ui.png and themes-ui.png. Normal and private isolated renderer checks passed with password saving disabled.
- Live microphone recognition, actual password saving or removal, Windows Hello enrollment and real downloads were not exercised. Use a disposable profile for future integration checks. Linux and macOS builds were not run. The public website was not changed.

## Previous local checkpoint · Windows frame, Settings, permissions and rendering

Start in `C:\CODE\Dynamic`. The starting revision was `2599f1d`. The older notes below describe earlier snapshots. Use the current Git state and this section for the Windows build. No remote publication or repository visibility change was made here.

- The installed production build is `windows/build/Search.exe`. The taskbar shortcut points here. The same release is saved as `Search-release-20270101.exe` with SHA-256 `7DAD4C0DE1D17F6926B183E436820C6B8F9CC41A3BB2F84472D2F12F51BD374D`. The verified previous build is `Search.before-20270101-frame.exe` in that directory. These are local, ignored binaries. Preserve them. The release build excludes benchmark switches.
- The reported gap reproduced with the old executable. The outer window occupied the full 1920 × 1020 work area, but the client rectangle was (8, 8, 1912, 1012). In `windows/src/main.cpp`, WM_NCCALCSIZE now skips the extra resize inset while maximized or fullscreen. WM_GETMINMAXINFO still uses the monitor work area outside fullscreen. Restored windows retain resize borders. The updated test measures both client and outer rectangles. Both were (0, 0, 1920, 1020) on a 1920 × 1080 display after maximize, restore and maximize again, in both tab layouts. The optional rounded page card is an independent appearance preference.
- The first screenshot matched an older generated Settings file. The starting revision already had magnifier padding and opt-in MV3 support. Internal URLs now use a fresh per-process version, independent of the CSP nonce. The test now loads the actual compiled `search://settings/extensions` page as well as a fixture. Test-generated files stay under disposable output directories. Minimum icon gap measured 9.8 CSS pixels across 30 page/theme combinations. To load a trusted unpacked Manifest V3 extension, enable support in Settings → Extensions, reopen Search and select the manifest. This checkpoint adds cancellation and global opt-out after restart. No extension was installed in the user's profile. Chrome Web Store installation and native extension toolbar popups remain unsupported.
- Permissions v2 uses the exact requesting HTTP(S) origin, including effective port and subdomain. Old host-only allows require fresh consent. Legacy blocks apply to the exact HTTPS host. HTTP upgrade exceptions remain host based. Private decisions are per request. The application asks WebView2 to avoid independent persistence on new requests. Pre-existing WebView2 grants were not erased. Popup rules use the originating frame. External destinations from Settings open in a web tab with Shield filters attached.
- Direct2D resources initialize on first paint. Hover and animation frames reuse the tab model, pinned indices and row offsets. Structural changes still rebuild the model. Use `MarkChromeDirty()` for new paint-only model changes or `SyncChromeAndLayout()` for layout changes. The lifecycle sweep reads private commit only when one reported frame matches a known main frame. Shared and unknown samples remain zero. Failed suspension retries back off for two minutes. The browser preserves page state by suspending instead of discarding. Form edits and live screen sharing still lack dedicated signals.

### Reproduce from the repository root in PowerShell

Use MSVC x64, Python and the pinned WebView2 SDK `1.0.4443.33` under `windows/.sdk`. Build to alternate names when verifying a change. Run each command sequentially because the build script shares temporary compiler files.

```powershell
& .\windows\build.ps1 -AllTests
& .\windows\build.ps1 -ExtensionSmoke
& .\windows\build.ps1 -Bench -OutputName Search-check.exe
$bench = (Resolve-Path .\windows\build\Search-check.exe).Path
python windows/tests/check_window.py $bench
python windows/tests/check_settings.py $bench
python windows/tests/check_renderer.py $bench
& .\windows\build.ps1 -Prod -OutputName Search-candidate.exe
```

Windows checks passed in this session. Core 2,885, data and profiles 314, privacy and security 282, downloads and lifecycle 129, extensions 154, total 3,764. The WebView2 extension smoke test installed, disabled, enabled and removed a synthetic extension and checked separate Settings and private profiles. The renderer test measured 19,304,448 bytes for the normal test renderer and 19,636,224 bytes for the private test renderer. Neither enabled autosave. Tests used isolated profiles. The production executable was compiled and hash checked. It was not opened against the user's personal profile.

The short alternating comparison in `windows/build/frame-compare.json` used the baseline and an intermediate rendering build before the final telemetry change. Median blank window time was 134.32 → 122.39 ms (five runs each). Time after window creation for 400 unloaded tabs was 0.99 → 0.71 ms. Normal local navigation completion was 614.56 → 595.49 ms (three runs), private was 577.22 → 636.71 ms (two runs). These small samples do not establish a general speedup. Repeat with `python windows/tools/measure.py windows/build/Search-baseline-2599f1d.exe $bench --runs 20 --output windows/build/recheck.json` when the local baseline exists.

Next checks include multiple monitors and DPI changes, grouped tab scrolling, real permissions after reset on existing WebView2 profiles, shared renderers, active captures and crash recovery. No 100× performance, zero-leak or complete security claim. Linux source was unchanged. Its portable policy suite passed 84/84 under MSVC. WSL lacked pkg-config, so GTK/WebKit runtime verification remains outstanding. Use `linux/README.md` on a configured Linux machine.

## Start here

This is the working copy of the surviving Search project after an unintended scheduled cleanup. It was assembled from the staged macOS tree, remaining Windows work and a new Linux port. The original staged repository had no local commits. Do not reset or clean the original. Retain LICENSE, THIRD_PARTY_NOTICES.md and all source copyright and dependency notices. The upstream base identified by the surviving plan is driceroland/Search at 92ae8dfb771c00b4b7eb3764d0001888b1a53f38. Do not use the upstream release publishing scripts on this fork.

Priority order is speed, low RAM and CPU, stability, upstream reuse, then minimal visual fidelity. Prefer fewer tested features. Preserve original Sources and Tests, isolate personal profiles, never log secrets or automatically enter credentials, and do not weaken sandbox or TLS policies for performance. Use versioned artifacts, verify them and update these notes at every checkpoint.

| Area | Current code and evidence | Next step |
| --- | --- | --- |
| Linux | [Build instructions](linux/README.md), [GTK4 shell](linux/main.cpp), [policy](linux/policy.hpp), [shared privacy filter](shared/privacy.hpp), [CI](.github/workflows/linux.yml). Commit `858cdae` passed GitHub Actions run [`52961282695`](https://github.com/Resolviaai/Unnamed-browser-Dynamic/actions/runs/52961282695) in 44s on `ubuntu-24.04` (GCC `-Wall -Wextra -Wpedantic`, `navigation-policy`, `isolated-browser` with `bwrap` sandbox enabled, and staged install + desktop-file validation). | Test manually on Wayland and X11 with real hardware GPU; add S1 site/WebRTC/passkey matrix before promoting past prototype. |
| Windows | [Recovered source](windows/src/main.cpp), [sign-in changes](windows/docs/SECURE-LOGIN.md). `MayRememberPage` now delegates directly to `shared/privacy.hpp` (`dynamic_browser::sensitive_url`) so Windows and Linux share one privacy filter. Recreated `SelectionAfterClose` and 2,879 passing core checks (prior checkpoint). | Full release requires WebView2 SDK `1.0.4443.33` plus MSVC and Windows SDK (not rebuilt in this pass; `C:` had ~4.05 GB free). Run against disposable profiles. Do not use R4 for credential testing. |
| Shared Core | [shared/privacy.hpp](shared/privacy.hpp) is now included by both `linux/policy.hpp` (plus `linux/main.cpp` credential-block UX) and `windows/src/main.cpp` (`MayRememberPage`). | Gradually move more pure C++20 logic (bookmark/history schemas, URL normalization, search providers, filter rules, prefs schema) into `shared/` so Windows and Linux update together automatically. |
| macOS | Surviving original Swift sources and tests are preserved. | Build on a Mac. No macOS changes or verification in this recovery pass. |
| Plan | [Cross-platform roadmap](windows/docs/CROSS-PLATFORM-PLAN.md), [v5](windows/docs/opencode-recovered/WINDOWS11-PLAN.md), [upstream issue matrix](windows/docs/opencode-recovered/REGRESSION-MATRIX.md), [mapping](windows/docs/opencode-recovered/PORT_SYNC.json). | Treat files under opencode-recovered as historical evidence only. Compile windows/src, never that archived main.cpp. Some links in old notes point to lost files. |

## Verification checkpoint (31 December 2026)

- **GitHub repo:** `https://github.com/Resolviaai/Unnamed-browser-Dynamic` verified **PRIVATE** via `gh repo view`, authenticated as `Resolviaai`.
- **Commit `8420117` (prior):** 1,816 tracked files already pushed. CI run `52958550824` failed because Ubuntu 24.04 AppArmor (`kernel.apparmor_restrict_unprivileged_userns=1`) blocked `/usr/bin/bwrap` inside WebKitGTK's sandbox.
- **Commit `858cdae` (CI GREEN):** Fixed `linux/tests/isolated.py` teardown (`MESA_SHADER_CACHE_DISABLE=1`, `start_new_session` process-group cleanup, `shutil.rmtree(..., ignore_errors=True)`). GitHub Actions run [`52961282695`](https://github.com/Resolviaai/Unnamed-browser-Dynamic/actions/runs/52961282695) **PASSED** in 44s across build, `navigation-policy`, `isolated-browser`, and staged install.
- **Secret scan:** Scanned `Dynamic` text files (`<=2 MB`); 1 match in upstream `Tests/SearchTests/EngineSuggestTests.swift` (`AKIAIOSFOD...` AWS documentation dummy fixture). Zero real secrets detected.
- **License & notices:** `LICENSE` (1,091 B) and `THIRD_PARTY_NOTICES.md` (20,129 B) are **retained** intact as required by upstream MIT license. Do **not** strip third-party copyright or license notices; rebrand only product-owned UI strings/assets.
- **Disk space warning:** `C:` had **4.05 GB free** at inspection time. Avoid downloading large SDKs/toolchains onto `C:` before freeing space.
- **Local safe backups (do not delete):** `C:\CODE\search-browser\` (recovered baseline), `C:\RecoveredDownloads\` (25 personal items, 295.16 MB), `C:\CODE\search-browser\backup\Search-quality-r4.exe`.
- **Windows Hello note:** `windows/src/main.cpp` still includes `search_vault.h` only for `PasswordVault::isHelloAvailable()` (line ~2107) and exposes `CMD_HELLO_TEST` (`https://search-hello.test/index.html`). It no longer opens the legacy DPAPI vault. Verify actual WebAuthn/passkey registration and sign-in manually on a supported site once rebuilt with WebView2 SDK `1.0.4443.33`.

## Checkpoint update (31 December 2026, evening)

All 26 markdown files in the repo were read in full and reconciled against the Windows source. Most plan items were already implemented in the current source (deferred blank-launch environment, async/debounced history, PSL-aware registrable domains, `ProcessFailed` dispatch, `TrySuspend` lifecycle, single-instance handoff, write-once internal page, http/https-only request filters, FramePacer kill-on-settle, single reused Dusk/curtain stylesheet) — verified in code, not redone. Changes made and verified this session:

- **Built `windows/build/Search.exe`** (1,617,920 B) with the pinned WebView2 SDK 1.0.4443.33 downloaded to the gitignored `windows/.sdk/`; `build.ps1` hello-page copy guarded against the missing `tests/hello/index.html`.
- **Spaces now switch for real**: `SwitchToSpace()` validates the id (`SpaceStore::activate`), activates a tab in the new space (or a visible pinned/private tab, else a blank tab), drops a stale split partner, and deleting the active space reassigns its tabs to the new active space. Previously only `activeSpaceId` changed, so the old space's page stayed visible.
- **#671 HTTP exceptions wired**: `g_permissions.listHttpAllowedHosts()` now honored in navigation HTTPS-first upgrades and in all `NormalizeAddress` paths (typed `http://` and bare hosts), via shared `IsHttpExceptionHost` (www-insensitive, subdomain-aware). They were collected and displayed but ignored.
- **Top space compacted**: `kStripHeight` 52→44 DIP, sidebar nav y 13→11, top-strip address pill ±14→±13, bookmarks-bar card offset 4→2, quick-switcher offset tied to the token. Before/after `--capture-shell` images: `windows/build/before-top.png`, `after-top.png` (gitignored build artifacts).
- **Frameless window (Comet-style, top layout focus)**: `WS_POPUP|WS_THICKFRAME` with 1px DWM frame extension (shadow, Win11 rounded corners, no border), custom caption buttons (min/max-restore/close, standard 46×32 DIP, red close hover) drawn in the strip, `WM_NCHITTEST` resize borders + caption drag zones over dead strip space, double-click caption toggles zoom, maximized frameless windows stop at the monitor work area. Tabs-across-top strip is now a single 40 DIP row (`kTopStripHeight`; `--top-layout` bench capture: `windows/build/top-top.png`) — the page starts ~46px higher than the old caption+52 strip at 125% scaling. Sidebar mode gains a 32 DIP caption strip above the stage (net position unchanged). Verified live: hit-tests (caption gap→HTCAPTION, buttons→HTCLIENT, edges→HTLEFT/TOPLEFT) and bench captures in both layouts. Known limits: no Win11 snap-layouts hover on the custom maximize button; no drag-out-of-maximized restore.
- **Smooth mouse-wheel scrolling**: sidebar wheel now eases `scrollY` toward an animated target per frame (resyncs to programmatic scrolls when idle; instant under reduced motion).
- **PDF downloads in a tab (#672)** behind off-by-default `pdf.openInTab` (Settings → General → Downloads): cancels the download and opens http(s) PDFs in a tab. **Duplicate-download warning (#829)**: if the target file already exists (and ask-mode is off), prompts before saving a second copy.
- **Roadmap "Now" triage for Windows**: bookmarks-dropdown cut-off does not apply (overflow opens the full internal page); favicon-per-port #413 does not apply (no favicon cache); Eagle/NordPass extension windows and Arc import remain platform-sized work, deferred.
- **AltGr guard**: quick-switcher typing now also excludes `VK_MENU` (AltGr) characters.
- **Build hygiene**: `/guard:cf` (compile + link) added; unused `version.lib` dropped.
- **GitHub Pages site remade** (`docs/index.html`, `styles.css`, `app.js`; `releases.json` schema untouched): static, no external requests, OS detection, copyable build commands, zero fake download links until a release publishes real assets. Not committed.
- **Tests**: data_profiles 314 assertions (20 new: HTTP exceptions + SpaceStore + pdf.openInTab roundtrip), privacy_security 253, downloads_lifecycle 129, extensions 137, prototype_core 2879 — all pass, zero warnings at `/W4`. Blank-bench single samples before/after compaction: windowMs 154.5→158.0 (noise), `environmentMs=0` both, clean exit. Normal launch smoke: window titled "Search", responding, closes cleanly.

Deliberately not done: lazy D2D/DXGI init refactor (needs measurement-led work, not a surgical patch); favicon-per-port #413 (Windows has no favicon cache — tabs draw title letters, so it does not apply); macOS-only roadmap items; hand-editing `ROADMAP.md` (it is generated by `./ideas md` from the live list).

## Keep Windows and Linux in sync (agent workflow)

1. Put platform-independent C++20 logic under `shared/` (header-only or pure CMake targets with zero Win32/GTK/WebKit includes).
2. Include it directly from `windows/src/` and `linux/` (`linux/CMakeLists.txt` already includes `${CMAKE_CURRENT_SOURCE_DIR}/..`).
3. Put regression tests in `linux/tests/` (and Windows unit tests) covering every `shared/` header so CI catches regressions on every push.
4. Keep OS-specific UI/engine adapters thin (`windows/src/main.cpp` + `d2d_chrome.h` for Win32/Direct2D/WebView2; `linux/main.cpp` for GTK4/WebKitGTK 6.0).

## Security state

The current Linux prototype keeps logins in separate in-memory WebKit sessions per window, including normal windows. A private window never inherits another window's session. Closing a window ends access to that session. There is no persistent Linux password vault. WebKit handles credentials, site TLS trust and renderer isolation. Permission prompts, downloads and pop-ups are blocked for now. Verify sign-in, cookie separation and cross-origin behavior before changing those defaults. The WebKit engine and OS must stay patched. No security guarantee has been made.

The Windows source no longer opens the legacy vault or exposes secrets through the internal-page UI. Saved vault files are untouched and there is no migration yet. New profiles default password autosave and general autofill to off. Verify on actual WebView2 that the host rejects stale or off-origin messages, the internal HTML boots with CSP, and blocked TLS loads cannot silently fall back. Review all profile storage, site grants, extensions, downloads, updates and cookie clearing. Keep browser data, keys and test profiles out of Git. Use test accounts only, with user-entered authentication.

## What was lost and what to recheck

There was a newer Windows R4 release before cleanup. Its historical SHA-256 is `09EEA284A1DB9DD7605F057FCA804341EAF6EADB6DB552C0A5510F4B457FA776`. A backup executable is not source. The historical UI suite had 1,308 passing assertions, 61 WebView2 picker checks and 36 favicon integration checks. The corresponding full project and evidence were not in the surviving source copy. Those results **do not certify this checkout**. Do not ship that executable as a hardened build.

1. Recheck all ten Windows user reports. Center field typing must stay where clicked. Fix themed internal scrollbars, Settings magnifier padding and Forest choice persistence. Center the actual field and shortcut group within its pane. Restore WebView2 favicon updates with stale navigation guards. Keep native editors, suggestions and hints on their own side in split view. Keep tooltips clear of WebView child windows. Separate top tabs from the address bar and show a named workspace selector only when useful. Align dropdown typography, spacing and keyboard behavior. R4 used 30 DIP rows, 6 DIP padding and radius, 10 DIP content insets, 12.5 DIP labels and 11 DIP shortcut text. Include focus retention after keyboard selection and scrolling in small windows. Test both themes and 100/125/150/200% scales.
2. Finish S1 with a matrix for Google Search and account login, YouTube, Gmail, Drive, Photos, ChatGPT, Claude, GitHub, Microsoft, Discord, LinkedIn and OAuth. Test WebAuthn registration and sign-in separately from availability, 4K video, hardware decode, fullscreen, PiP, uploads/downloads, clipboard, pop-ups, scrolling and private isolation. The user previously reported successful Google sign-in and Windows Hello trouble. A capability check does not verify an actual sign-in.
3. Measure the entire OS process tree. Historical R4 medians from two short samples were 162.8 ms window timestamp, 41.8 MiB blank private commit and 623.7 ms through a first local normal load. The OS saw seven processes where the old WebView2 API reported six. Those figures need new baselines. Reproduce 400 unloaded tabs, tab and workspace latency, idle CPU and disk, dropped frames and protected background work. Verify actual suspend success before evicting tabs. No 100× claim.
4. Do not mark v5 complete. S2 must still test 40 Swift candidates, S3 compare Win32 and WinUI, and S4 evaluate blocking and MV3. The Linux engine decision requires site, WebRTC, DRM and passkey checks. Keep ad-blocking and extension work separate from the thin Linux prototype.

## Reference context

Earlier review sampled all eight public YouTube references, without exhaustive frame extraction. Video IDs were JoIGne3SQkw, DfiDkDNOo5A, Noo53DT3g1s, hCbfJfKT8vg, MC3QF0idoHM, AsNGsUZAew8, 4ORksUeiNnU and 4IHx0_6QDoA. Use the source for measurements and exclude other browsers in comparison footage. Favor synthetic mail, calendar, documents, search, video and developer workloads. Earlier history analysis was partial. Do not upload real profile data.

## Pending uncommitted additions (31 December 2026)

Created on disk in `C:\CODE\search-browser\Dynamic` (not yet committed/pushed because the previous chat's terminal CWD `Downloads\search browser` was removed):

- **GitHub Pages download site (`docs/`):** `index.html`, `styles.css`, `app.js`, `releases.json`, `.nojekyll`. Dark/light neutral UI, OS detection, copyable build commands, zero fake download links (shows build instructions until a tagged release publishes binaries).
- **Auto-updating Pages workflow (`.github/workflows/pages.yml`):** Refreshes `docs/releases.json` from `VERSION`, `GITHUB_SHA`, and the latest GitHub Release (with SHA-256 digests) on every push to `main` or published release. Guarded by `vars.ENABLE_PAGES == 'true'` so private repos on GitHub Free do not fail pushes; see [OPEN-SOURCE-CHECKLIST.md](OPEN-SOURCE-CHECKLIST.md).
- **Open-source readiness kit (repo stays PRIVATE):** `.github/ISSUE_TEMPLATE/bug_report.yml`, `.github/ISSUE_TEMPLATE/feature_request.yml`, `.github/pull_request_template.md`, and [OPEN-SOURCE-CHECKLIST.md](OPEN-SOURCE-CHECKLIST.md).
- **Shared layout tokens (`shared/tokens.hpp`):** Pure C++20 metrics and motion constants extracted from `windows/src/design_tokens.h` (zero OS includes). Not yet `#include`d in `windows/src/design_tokens.h` or `linux/main.cpp` — wire and compile-verify on the next session with a live terminal/CI.

## Suggested next agent instruction

Read this handoff, inspect the latest Linux CI run, repair any build or runtime failure, run isolated acceptance checks and record actual results before expanding features. Restore missing Windows UI fixes from source and specifications. Preserve every working build and update this document and the regression matrix with evidence.
