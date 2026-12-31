# Search — Cross-Platform Architecture & Expansion Roadmap

Date: 2026-12-31
Owner: `@cross-platform` (read-only on all `.h`/`.cpp`/`.swift`/build scripts; `Sources/` and `Tests/` untouched)
Companion docs: [IMPLEMENTATION-PLAN.md](IMPLEMENTATION-PLAN.md) · [BASELINE-BENCH.md](BASELINE-BENCH.md) · [WINDOWS11-PLAN.md](../../WINDOWS11-PLAN.md) · [PORT_SYNC.json](../PORT_SYNC.json)

> **Evidence discipline:** Numbers quoted with decimals come directly from repo artifacts (`BASELINE-BENCH.md`, `README.md`, `build.sh`). No Linux, ARM64, mobile, or CEF/Servo benchmarks were executed in this environment; those rows report qualitative architectural characteristics and **must** be measured in each platform's Phase 0 gate.

---

## 1. Executive Summary

- **macOS already exists upstream** (`Sources/Search/`: ~327 Swift files, ~169k LOC, native SwiftUI + AppKit + `WKWebView`, macOS 14+, 10–11 MB download, ~19 MB arm64 / ~21 MB x86_64). **Do not rewrite it in C++.** Keep Swift/AppKit as the canonical shell and share only Tier-0 assets (JS payloads, design tokens, icon paths, JSON schemas, blocker/PSL lists) via `PORT_SYNC.json`—extracting a C++20 `core/` C ABI only if multi-OS rule/data parity drift justifies the maintenance cost.
- **Windows stays C++20 + Direct2D/DirectWrite + WebView2 Evergreen** (already built and measured on Win11 x64). Add ARM64 compilation, runtime version detection, Win10 22H2/LTSC support, and MSIX vs Velopack/winget packaging.
- **Linux should start with WebKitGTK 6.0 (GTK4) + thin C++20 shell adapter** for true Search-grade binary size, idle RAM, and zero bundled Chromium—**with an explicit Phase 0 kill gate** covering Google/DRM/WebRTC/WebAuthn compatibility and MV3 extensions. If Chromium-class site compatibility or real MV3 Chrome extension parity is mandatory on Linux, **Chromium Ozone/CEF** is the only honest alternative (accepting ~150–300 MB disk download and Chromium process-tree RAM).
- **WPE WebKit** is worth evaluating only if GTK4 adds unacceptable chrome overhead; **Servo** is promising (CSS Grid, WebGPU, Google Docs milestone in 2026) but not yet ready as a daily-driver default browser engine.
- **Mobile (iOS/Android), BSD, and ChromeOS Crostini** are documented honestly below as deferred/research tiers; **non-EU iOS mandates `WKWebView`**, making a shared C++20/Swift engine irrelevant for web rendering there.

---

## 2. Linux Expansion (x64 & ARM64)

Target distributions: **Ubuntu/Debian** (LTS + current), **Fedora** (Workstation / Silverblue), **Arch** (rolling), **NixOS** (declarative flakes). Display stacks: **Wayland** (primary: Mutter, KWin, wlroots/Hyprland/Sway) + **X11** (fallback for legacy desktops/i3).

### 2.1 Engine Options

| Criterion | WebKitGTK 6.0 (`webkitgtk-6.0`) | WPE WebKit (+ custom/Cog shell) | CEF (Chromium Embedded) | Chromium (content/Ozone direct) | Servo (Rust embed) |
|---|---|---|---|---|---|
| **Core engine** | WebKit + JavaScriptCore + `libsoup 3` | WebKit + JSC (toolkit-agnostic) | Blink + V8 | Blink + V8 | Servo + SpiderMonkey + Stylo |
| **App disk footprint** *(unmeasured)* | **Tiny** (~10–25 MB app; relies on distro/Flatpak WebKitGTK) | **Tiny** (~5–15 MB app + WPE libs) | **Heavy** (~150–350 MB bundled engine) | **Heavy** (~200–400 MB bundled engine) | Moderate (bundled Rust engine, grows w/ media) |
| **Idle / single-tab RAM** *(unmeasured)* | Low–moderate (shared OS libs; WebKit web process) | Lowest WebKit footprint (no GTK tree) | Chromium-class multi-process floor | Chromium-class multi-process floor | Competitive target; unmeasured here |
| **Site compat (Google Docs, Figma, Discord, LinkedIn)** | Good, lags Blink on Chromium-tuned web apps | Same WebKit core as WebKitGTK | **Best** (exact Blink parity) | **Best** (exact Blink parity) | Improving (0.9 loaded Google Docs, CSS Grid/WebGPU); still lags edge cases |
| **Google OAuth sign-in** | Subject to Google embedded-webview / UA checks; needs testing | Same | Same embedded-webview policy class as WebView2 | Full browser only if treated as Chrome (Google also restricts custom Chromium OAuth tokens) | Unknown / likely blocked on strict sites |
| **DRM / Widevine (Netflix, Spotify)** | **Major gap:** distros do not ship Widevine CDM; experimental ThunderCDM only | Same gap | Supported only with licensed Widevine CDM handling | Supported only with licensed CDM | **None** |
| **WebRTC & screen share (PipeWire)** | **Volatile:** upstream migrated from `GstWebRTC` to LibWebRTC (temporarily disabled around 2.54, targeted back 2.56+); some distros omit it | Same upstream stack | Strong via `xdg-desktop-portal` + PipeWire | Best via `xdg-desktop-portal` + PipeWire | Incomplete |
| **WebAuthn / passkeys (`libfido2`)** | **Build-flag fragile:** stock distro packages (e.g., Arch) often omit `libfido2`, leaving `PublicKeyCredential` undefined | Build-flag fragile | Mature (HID/`libfido2`/portal work) | Mature | Incomplete |
| **Wayland fractional scaling (`wp_fractional_scale_v1`)** | **Native** via GTK4 (`wp_viewport` + fractional scale) | Native via compositor backend | Native in Chromium Ozone; **hard in CEF native child-window embedding** (Wayland forbids X11 reparenting; forces OSR) | Native (`--ozone-platform-hint=auto` default) | Supported via winit/custom backend |
| **MV3 extensions** | `WEBKIT_WEB_EXTENSION_MODE_MANIFESTV3` APIs emerging (upstream moving ObjC++ -> C++), **not Chrome-complete** | Emerging, even less desktop chrome | Partial / Alloy vs Chrome runtime complexity | **Best** (native Chromium extension system) | **None** |
| **Ad blocking** | Native **`WebKitUserContentFilterStore`** (compiled JSON rules, zero runtime JS cost — mirrors macOS `WKContentRuleList`) | Same WebKit content filters | Request-level interception or DNR extension | DNR / request interception | Host-side network interception |
| **Maintenance / security patching** | Distro updates WebKitGTK (except bundled Flatpak/AppImage) | Smaller distro availability; often self-built | **You** must rebuild & ship Chromium security fixes every 2–4 weeks | **You** maintain a Chromium fork/embedder (massive CI cost) | Upstream 500+ PRs/mo; fast-moving API |

**Honest recommendation:**
1. **Default Linux path: WebKitGTK 6.0 (GTK4).** Best match for Search's core ethos (tiny download, native fractional scaling, compiled content filters, OS-managed security updates). Pin a known-good runtime in **Flatpak** (with WebRTC + `libfido2` explicitly compiled!) to avoid distro build-flag roulette.
2. **Escape hatch:** If Phase 0 fails on mandatory sites (Google Meet/Docs, Spotify DRM, 1Password/Bitwarden extensions), evaluate **Chromium Ozone** (standalone browser architecture, **not** raw native-child CEF on Wayland due to embedding/reparenting limits). Do **not** build two Linux engines simultaneously.

### 2.2 UI Toolkit & Rendering Stack (Linux)

| Option | Pros | Cons | Verdict |
|---|---|---|---|
| **GTK4 + Libadwaita** | Native pairing for WebKitGTK 6.0; built-in `wp_fractional_scale_v1`, IME (IBus/Fcitx5), AT-SPI accessibility, `GdkFrameClock` vsync, dark/accent portal (`org.freedesktop.portal.Settings`). | Libadwaita opinionated chrome needs light CSS overrides to match Search's ultra-quiet monochrome tokens (zero heavy rounded chrome). | **Recommended** with WebKitGTK 6.0 (use plain GTK4 or restrained Libadwaita). |
| **Qt6** | Polished cross-DE widgets, good HiDPI & KDE integration. | Awkward mismatch with WebKitGTK (needs QtWebEngine = bundled Blink, which brings Chromium disk/RAM cost + GPL/LGPL care). | **Avoid** unless choosing Blink anyway. |
| **Raw Cairo / Skia / Vulkan / Wayland** | Maximum visual parity with Windows `d2d_chrome.h` and zero toolkit bloat. | Must hand-build IME, AT-SPI screen-reader tree, clipboard/DnD (`wl_data_device`), fractional-scale buffer math, xdg-shell CSD/SSD, and embed webview surfaces across Wayland subsurface restrictions. | **Defer / overkill** unless using WPE WebKit and committing multi-person-months. |

### 2.3 Linux Platform Subsystems

- **Secrets & Vault:** Use **Secret Service D-Bus API (`libsecret`)** — interoperates transparently with **GNOME Keyring**, **KDE Wallet (KWallet)**, and **KeePassXC**. Inside **Flatpak**, use `org.freedesktop.portal.Secret` (sandboxed keyring encryption key stored via portal, protecting our encrypted local vault file without broad D-Bus access). **Honest limit:** no universal Linux biometric prompt equivalent to Windows Hello / Touch ID; unlock relies on session keyring unlock or master password (optional `pam`/polkit prompt is DE-fragmented).
- **Passkeys / FIDO2:** Link **`libfido2`** for USB/NFC security keys + monitor `xdg-credentials-portal` / `credentialsd` evolution. Verify stock distro WebKitGTK builds explicitly — many disable `libfido2`.
- **Screen Sharing & PiP:** Use **`xdg-desktop-portal` + PipeWire** for WebRTC screencasts on Wayland (X11 shm fails on pure Wayland). For Picture-in-Picture, use WebKit's native PiP / detached `GtkWindow` always-on-top hint (note: **Wayland compositors restrict clients from positioning/pinning floating windows arbitrarily** without portal/layer-shell protocols — verify GNOME/KDE/Hyprland behavior).
- **High-Refresh Wayland Frame Pacing:** Drive chrome micro-animations strictly from **`GdkFrameClock`** (or raw `wl_surface.frame` callback) synced to the active monitor's refresh rate (60/120/144/240 Hz), disconnecting the tick callback immediately when `needsMoreFrames() == false` (mirroring Windows `FramePacer` 0-timer idle rule). Watch **hybrid GPU (Intel/AMD + NVIDIA)** DMA-BUF crashes on WebKitGTK; test `WEBKIT_DISABLE_DMABUF_RENDERER` fallback only as a user-facing diagnostic toggle, never hardcoded globally (loses zero-copy perf).
- **Single-Instance IPC:** Unix domain socket in `$XDG_RUNTIME_DIR/search-<uid>.sock` (or `GApplication` / D-Bus activation), matching Windows named-pipe handoff.
- **Chrome MV3 Extensions Reality on Linux:** Unlike macOS `WKWebExtension` (15.4+) or Chromium, **WebKitGTK MV3 parity is immature today**. Chrome Web Store extensions using `sidePanel`, `offscreen`, `chrome.runtime.connectNative` (1Password/Bitwarden desktop bridge), `tabCapture`/`desktopCapture`, or `declarativeNetRequest` edge cases will fail or require massive JS shims. Be explicit: **v1 Linux ships built-in Shield + Curtain + Reader + PiP + Vault**, labeling extensions experimental unless choosing a Chromium engine.
- **Ad Blocking:** Compile `Shield` rules into WebKit's **`WebKitUserContentFilterStore`** JSON format (zero runtime JS/IPC overhead, mirrors macOS) rather than per-request host callbacks. Keep `filters.txt` / EasyList as external attributed assets (GPL/CC licensing hygiene; cap rules at 150k).

### 2.4 Linux Packaging & Update Matrix

| Format | Distro reach | Runtime control | Sandbox / Caveats | Update model |
|---|---|---|---|---|
| **Flatpak (Flathub)** | **Best universal** (Ubuntu, Fedora/Silverblue, Arch, SteamOS, Nix) | **Best** — bundle pinned WebKitGTK 6.0 w/ WebRTC + `libfido2` | Requires portals (Secret, FileChooser, ScreenCast); strict filesystem rules for native messaging | Flathub / OSTree delta |
| **`.deb` / `.rpm`** | Ubuntu/Debian, Fedora | Relies on distro `webkitgtk-6.0` (risks missing WebRTC/`libfido2`, older APIs on Debian Stable / Ubuntu LTS) | Zero sandbox overhead; native desktop integration | APT/DNF repo or OS package manager |
| **AppImage** | Portable across distros | Must bundle WebKitGTK or fail on ABI mismatch (huge size + GStreamer/GL/glibc traps) | FUSE requirement; poor WebKit sandbox/bubblewrap interaction | Manual / AppImageUpdate |
| **Nix flake / nixpkgs** | NixOS & Nix users | Reproducible exact build flags (`libfido2`, WebRTC, GStreamer plugins) | High maintainer expertise; small audience | `nix flake update` / channel |

**Packaging verdict:** **Flatpak primary** (solves WebKitGTK feature-flag drift & works on immutable distros like Silverblue/SteamOS), plus **native Nix flake** (low effort for reproducible builds) and **`.deb`/`.rpm` secondary** once LTS distros carry modern WebKitGTK 6.0 + LibWebRTC. **Skip AppImage** as a primary WebKitGTK target (bubblewrap + glibc + graphics driver breakage). Note: ARM64 (`aarch64`) Linux is straightforward in Flatpak/Nix/Debian CI using native runners or cross-builders (test Asahi Linux / Raspberry Pi 5 / ARM cloud).

---

## 3. macOS Strategy (Existing Upstream Native App)

### 3.1 Current Upstream Reality
Upstream `Sources/Search/` is **already** a mature, shipping native macOS app:
- **Stack:** SwiftUI + AppKit + `WKWebView` (`Package.swift` targets `.macOS(.v14)`).
- **Scale & footprint** (`README.md`, `build.sh`): **327 files** in `Sources/Search/` (~169k LOC Swift), **10–11 MB download**, **~19 MB** on Apple Silicon / **~21 MB** on Intel (compiled with `-Osize`).
- **Separate arch builds (no universal fat binary):** `build.sh` emits `arm64` (`build/`) and `x86_64` (`build/intel/`) with separate `appcast.json` feeds to prevent doubling binary size (10.9 MB vs 5.4 MB executable).
- **Signing & distribution:** Developer ID Application + hardened runtime + `xcrun notarytool` + DMG stapling (`build.sh release ship`), Homebrew cask (`brew install --cask search-browser`), self-updater with signature verification (`Updater.swift`).
- **Extensions:** `WKWebExtension` on **macOS 15.4+** (`Crx.swift`, `Extensions.swift`, `ExtensionShims.swift` ~577 KB, `ExtensionNative.swift`), serving `chrome-extension://<id>/`.
- **Native integrations:** macOS login Keychain (`Vault.swift`), Passkeys (`Passkeys.swift`), Touch ID, Apple Passwords opt-in, Messages OTP (`one-time-code`), iCloud E2EE sync (`ICloudSync.swift`), Handoff (`Handoff.swift`), AppleScript (`Search.sdef`).

### 3.2 macOS OS & Silicon Matrix

| OS / Arch | Status | Key Constraints |
|---|---|---|
| **macOS 13 (Ventura)** | **Unsupported** | `Package.swift` & `build.sh` set `MINIMUM=14.0`; `ROADMAP.md` explicitly confirms reliance on macOS 14 WebKit APIs. |
| **macOS 14 (Sonoma)** | **Supported (base floor)** | Full browser, Keychain, `WKContentRuleList`, Split View, Reader, PiP; **no `WKWebExtension`**. |
| **macOS 15 (Sequoia, 15.4+)** | **Full feature set** | Adds native **`WKWebExtension`** (`WKWebExtensionController`, `WKWebExtensionContext`, tab/window protocols). |
| **macOS 26 (Tahoe)** | **Supported — last Intel macOS** | Expanded Web Apps / Safari extension parity. **Critical cutoff:** macOS 26 is the **final macOS supporting x86_64 Intel Macs**; **Xcode 26.6 / Swift 6.3** is the last native Intel toolchain (subsequent Xcode 27 / macOS 27 require Apple Silicon). |
| **Apple Silicon vs Intel** | Both built today | Keep split `arm64`/`x86_64` feeds. Plan Intel deprecation timeline after macOS 26 Tahoe reaches end of security updates. |

### 3.3 Core Sharing: C++20 C ABI vs `PORT_SYNC.json` Sync

| Dimension | Option A: Keep Swift upstream + `PORT_SYNC.json` *(recommended near-term)* | Option B: Extract shared C++20 `core/` behind thin C ABI |
|---|---|---|
| **Upstream impact** | **Zero** — `Sources/` stays untouched (`WINDOWS11-PLAN.md` §2). | Requires adding a SwiftPM C/C++ target (`SearchCoreC`) + bridging headers to `Sources/` (diverges from pure-Swift upstream). |
| **Modules shareable** | Tier 0 verbatim: Reader JS, Curtain rules/scripts, `Design.swift` tokens, icon paths, JSON schemas, blocker/PSL lists, HTML fixtures. | `Shield` (matching/PSL/phishing), `TabLifecycleManager` math, `DownloadManager` range/sidecar logic, `CurtainStore` selector sanitizer, `Prefs`/`History`/`TabGroup`/`Autocomplete` schemas. |
| **Complexity / risk** | Slight duplicate logic fixes across Swift and C++; caught via `PORT_SYNC.json` SHA drift checks + differential test fixtures. | C ABI boilerplate (`extern "C"`, UTF-8 byte slices, manual lifetime/error structs), Swift-C++ interop friction, dual build debugging on Xcode + MSVC + GCC/Clang. |
| **Binary / RAM impact** | Zero added footprint on macOS (19 MB arm64 stays 19 MB). | Minimal (~200–500 KB compiled C++20 + C++ stdlib; already linked dynamically on macOS via `libc++`). |
| **When to switch** | **Default for Phase 1–2** while Windows/Linux prove PMF and while `driceroland/Search` moves independently. | **Trigger:** if maintaining 3 implementations of `Shield` / phishing / `TabGroup` / `Autocomplete` / `Curtain` causes recurring parity bugs across macOS + Windows + Linux. Note: Swift cannot replace C++ easily on Windows/Linux (Swift runtime disk/RAM gate from `WINDOWS11-PLAN.md` §1 remains unproven). |

---

## 4. Wider Windows, OS Versions & Other Platforms

### 4.1 Windows Version & Architecture Matrix

| Target | WebView2 Evergreen Support | Engineering Notes |
|---|---|---|
| **Windows 11 x64 (23H2–25H2 / Build 26300+)** | Native, pre-installed | Primary measured target (`Search.exe`, WebView2 `159.0.4402.78`, SDK `1.0.4443.33`). |
| **Windows 11 ARM64** | Native ARM64 Evergreen runtime | Build `Search.exe` for `ARM64` via MSVC ARM64 toolchain + ARM64 WebView2 loader (`Microsoft.Web.WebView2` NuGet already includes `arm64/WebView2Loader.dll`). Zero code-logic rewrite needed; test `WebAuthN`, WinHTTP, and DPAPI on ARM64 hardware. |
| **Windows 10 22H2 (x64)** | Evergreen updates **through at least October 2028** (per Microsoft policy, even without ESU) | Test DWM corner-rounding/dark-titlebar fallbacks (`DWMWA_USE_IMMERSIVE_DARK_MODE` differs between Win10 1809/2004/22H2 vs Win11; `DWMWA_WINDOW_CORNER_PREFERENCE` is Win11-only). `ID2D1HwndRenderTarget` works cleanly. |
| **Windows 10 Enterprise / IoT LTSC 2021** | Supported per OS LTSC lifecycle (5–10 yrs) | Often air-gapped or running **older pinned WebView2 runtimes**. Always `QueryInterface` safely for `ICoreWebView2_28` (Find, SDK ≥1.0.3405.78), `Profile7` (Extensions), `Settings7`/`Settings8`, `EnvironmentOptions6` — degrade gracefully instead of crashing! Offer optional **Fixed Version** runtime note for locked-down LTSC. |
| **Missing Evergreen runtime** | Edge-case on stripped Win10/LTSC images | Detect `HRESULT` failure at first env creation; present dialog linking Microsoft's ~2 MB Evergreen Bootstrapper + offline standalone installer option. Test interrupted installs. |

### 4.2 Windows Packaging, Signing & Store Policy

| Channel | Code Signing / Cost | Auto-Update | Critical Policy / Gotcha |
|---|---|---|---|
| **MSIX + Microsoft Store** *(primary candidate)* | **Store signs free** (major win: Azure Artifact Signing public trust excludes India — re-verify eligibility before Phase 5) | Managed by Microsoft Store (custom auto-updaters **prohibited**) | **Store Policy §10.2 (Security):** web browsers must use Chromium or Gecko and stay **within 2 major versions** of upstream + patch promptly. With **Evergreen WebView2**, Edge updates keep engine currency compliant — **get written Store certification confirmation before launch**, and avoid bundling a dynamic external bootstrapper exe inside Store builds. Read-only `WindowsApps` install dir; virtualized `%LOCALAPPDATA%\Packages\...` (test `vault.dpapi` + `ProfileName` paths). |
| **Velopack (direct web installer)** *(fallback)* | Requires **OV/EV cert or SignPath** (else SmartScreen blocks users) | Background delta updates + silent prerequisite hook (`--framework` for WebView2 bootstrapper) | Full control over update timing, portable installs, and Chromium/extension experiments; loses free Store signing. |
| **`winget` manifest** | Points to signed Velopack/MSIX release | `winget upgrade` | Zero extra hosting; submit PR to `microsoft/winget-pkgs` only after signing is solved. |
| **SmartScreen / Defender** | Unsigned binaries trigger severe warnings + false positives | — | Sign **every** public release binary; submit clean builds to Microsoft Defender portal if flagged (`Search` macOS already saw CleanMyMac false positives, `ROADMAP.md`). |

### 4.3 Honest Feasibility Notes: BSD, ChromeOS, iOS & Android

- **FreeBSD / OpenBSD / NetBSD:** WebKitGTK 6.0 / GTK4 ports exist on FreeBSD (no Widevine, limited WebRTC/FIDO2, OpenBSD pledge/unveil sandboxing adds extra work). **Low priority** — accept community patches only if `core/` is cleanly POSIX-portable.
- **ChromeOS (Crostini Linux container):** Runs Debian-based Linux inside a VM with Wayland/Sommelier (`x64`/`arm64`). The Flatpak/WebKitGTK build will run, **but** graphics acceleration overhead, VM RAM duplication, audio/camera/WebAuthn passthrough limits, and Crostini double-buffering defeat an "ultra-low-RAM, ultra-fast" pitch compared to native Chrome. Do **not** optimize specifically for it.
- **iOS / iPadOS:**
  - **Outside EU:** Apple mandates **`WKWebView`**. Every browser (Chrome, Firefox, Edge) is a shell over WebKit. Reusing C++20 `core/` only helps non-engine logic (JSON schemas, `Shield` rule compilation, `Autocomplete` scoring, `Curtain` rules); UI must be native SwiftUI/UIKit.
  - **Inside EU (DMA):** `BrowserEngineKit` permits alternative engines *only* for EU users under strict Apple entitlements and security constraints — impractical for a small indie team (even Mozilla/Vivaldi have criticized feasibility).
  - **Pragmatic path:** Build an iOS companion sharing macOS's Swift models + `WKContentRuleList` + iCloud E2EE sync (note `README.md` already mentions an iPhone beta waitlist!).
- **Android:** **Open engine policy** — allows system **Android WebView** (Blink, tiny APK, auto-updated by Play/OS, but lacks full browser APIs like native extensions/multi-profile chrome) or bundled **GeckoView** (Mozilla Gecko, independent engine + better extension story, ~50–100+ MB APK bloat & separate update duty) or Chromium fork (massive CI burden). **Best low-RAM Android bet:** Kotlin/Jetpack Compose shell + `core/` via NDK (or Kotlin port of Tier-0/1) over Android `WebView` or **GeckoView** (if Firefox-class extensions/adblock matter more than APK size).

---

## 5. Shared Core Portability Architecture

### 5.1 Current Win32 Coupling Audit (`windows/src/`)

Directly audited `#include` dependencies in the current Windows codebase:

| Header | Lines | Direct Win32 / Platform Coupling | Portability Class |
|---|---:|---|---|
| `search_scripts.h` | 650 | **None** (`<string>`, `<string_view>`) | **100% portable (`core/` Tier 0)** |
| `search_internal_pages.h` | 1,056 | **None** (`<string>`) — JS/HTML UI | **100% portable (`core/` Tier 0)** |
| `search_shield.h` | 1,475 | Indirect only (`search_prefs.h`); core matching/PSL/phishing is pure C++20 STL | **~98% portable** (decouple file-read helper) |
| `search_profiles.h` | 344 | Indirect only (`search_prefs.h`); sanitize/DOS-name/JSON pure C++20 | **~95% portable** (abstract path root) |
| `search_prefs.h` | 1,224 | `<windows.h>` (`MultiByteToWideChar`, `CreateFileW`, `MoveFileExW`, `FlushFileBuffers`) | **Split:** UTF-8/JSON/URL/HTTPS-first/Prefs -> `core/`; `WriteFileAtomic`/`ReadFileAll` -> `platform/` |
| `search_data.h` | 1,897 | `<wincrypt.h>`, `<webauthn.h>`, `CoCreateGuid` (legacy `VaultStore` + `NewUuid`) | **Split:** `TabGroup`, `Bookmark`, `History`, `Curtain`, `Session`, `Autocomplete` -> `core/`; legacy vault -> deleted after `search_vault.h` swap |
| `search_lifecycle.h` | 796 | `<windows.h>` (`GlobalMemoryStatusEx`, `EnumDisplaySettingsW`, `SetTimer`, QPC) | **Split:** 5-state eviction math, `AnimatedValue`, `StoragePruner` -> `core/`; RAM/refresh/timer probes -> `platform/` |
| `search_downloads.h` | 2,163 | `<windows.h>`, `<winhttp.h>`, `<shellapi.h>`, `<shlobj.h>` | **Split:** segment planner, `.searchdl` JSON state, `Content-Disposition`/`Content-Range`/filename sanitizer, EWMA speed/ETA -> `core/`; HTTP client + open/reveal -> `platform/` |
| `search_permissions.h` | 430 | `<shlobj_core.h>` + `search_prefs.h` | **~95% portable** (move `defaultPath()` + WebView2 enum adapters to `platform/windows/`) |
| `search_extensions.h` | 1,653 | `<winhttp.h>`, `<wrl/*>`, `tar.exe`, `WebView2.h` guards | **Split:** Store ID parser, `manifest.json` validator, CRX3 header/ZIP central-dir validator, `ExtensionRegistry`, `ExtensionHealth` circuit breaker -> `core/`; HTTP fetch + unpack + engine binding -> `platform/` |
| `search_vault.h` | 1,053 | DPAPI, `bcrypt.lib`, `webauthn.lib`, WinRT `UserConsentVerifierInterop` | **Split:** `PasswordMeta`, host/PSL matching, `httpClearOnly`, RFC 4180 CSV import/export, `passwords.never` -> `core/`; encrypt/CSPRNG/biometrics -> `platform/` |
| `design_tokens.h` | 270 | `<d2d1.h>`, `<windows.h>` | **Split:** hex/sRGB palette, WCAG contrast math, `motion` constants -> `core/`; `D2D1_COLOR_F` -> `platform/windows/` |
| `d2d_chrome.h` | 2,307 | `<d2d1.h>`, `<dwrite.h>`, `<wrl/client.h>` | **`platform/windows/`** (GUI shell) |
| `prototype_core.h` | 56 | `<windows.h>` | **Retire/fold** into `core/` URL/tab tests |
| `native_sidebar.h` | 319 | Dead legacy `<windowsx.h>` | **Delete** |
| `main.cpp` | 2,125 | Full Win32/WebView2 host | **`platform/windows/`** |

> **Key string-encoding rule for `core/`:** Current Windows headers use `std::wstring` (UTF-16) pervasively. **Before sharing `core/` with Linux or macOS, standardize `core/` internally on UTF-8 (`std::string` / `std::string_view`)** and convert at the `platform/windows/` boundary (`Utf8ToWide`/`WideToUtf8`). Keeping `wstring` in `core/` would cause `wchar_t` width mismatches (2 B Windows vs 4 B POSIX).

### 5.2 Target Repository Layout & Adapter Boundary

```mermaid
flowchart TD
    subgraph Core["core/ (100% OS-agnostic C++20, UTF-8, zero OS headers)"]
        C1["json, url_norm, prefs, profiles"]
        C2["shield (domains, Adblock, PSL, phishing, click-ids)"]
        C3["data (history, bookmarks, tab_groups, session, curtain, autocomplete)"]
        C4["lifecycle_policy + animated_value + download_planner (.searchdl)"]
        C5["permissions_model + vault_model (CSV, never-list, matching)"]
        C6["extensions_model (manifest, CRX3, registry, circuit-breaker)"]
        C7["tokens, reader/curtain JS, internal_pages HTML/JS"]
        CABI["c_abi/search_core.h (optional thin extern \"C\" ABI for Swift/Kotlin)"]
    end

    subgraph Win["platform/windows/"]
        W1["Win32 + D2D/DWrite + FramePacer (QPC/SetTimer)"]
        W2["WebView2 Evergreen (x64/ARM64)"]
        W3["DPAPI + BCrypt + UserConsentVerifier + WebAuthN"]
        W4["WinHTTP + Named Pipe + MSIX/Velopack"]
    end

    subgraph Lin["platform/linux/"]
        L1["GTK4 + GdkFrameClock (Wayland/X11)"]
        L2["WebKitGTK 6.0 (content filters) | alt: Chromium Ozone"]
        L3["libsecret / Secret Portal + getrandom + libfido2"]
        L4["libcurl/libsoup3 + Unix socket + PipeWire + Flatpak/Nix"]
    end

    subgraph Mac["macOS (existing Sources/Search/)"]
        M1["SwiftUI + AppKit + WKWebView + WKWebExtension"]
        M2["Keychain + Touch ID + ASAuthorizationController"]
        M3["Tier-0 sync via PORT_SYNC.json (or optional core/ C ABI)"]
    end

    Core --> Win
    Core --> Lin
    Core -. "Tier-0 sync (default)\nor C ABI (if drift grows)" .-> Mac
```

| Adapter Interface (`platform/<os>/`) | Windows | Linux | macOS (upstream Swift) |
|---|---|---|---|
| **Window / GFX / DPI** | Win32 + D2D/DWrite + `PerMonitorV2` | GTK4 + `wp_fractional_scale_v1` / X11 scale | AppKit + SwiftUI + `NSScreen.backingScaleFactor` |
| **Frame Pacing** | `FramePacer` (QPC + `SetTimer`, killed at rest) | `GdkFrameClock` / `wl_surface.frame` (disconnected at rest) | `CVDisplayLink` / `CAMetalDisplayLink` / SwiftUI |
| **WebView Engine** | WebView2 Evergreen (`ICoreWebView2*`) | WebKitGTK 6.0 (`WebKitWebView`) *(alt: Chromium Ozone)* | `WKWebView` + `WKContentRuleList` |
| **Secret Vault / Biometrics** | DPAPI + `BCryptGenRandom` + Hello (`UserConsentVerifier`) | `libsecret` / `org.freedesktop.portal.Secret` + `getrandom()` + `libfido2` | Keychain + `SecRandomCopyBytes` + Touch ID / `ASAuthorizationController` |
| **Downloads / TLS** | WinHTTP (parallel HTTP/HTTPS range) + WebView2 fallback | `libcurl` multi / `libsoup 3` + WebKit fallback | `URLSession` / `WKDownload` |
| **Atomic File I/O & Paths** | `CreateFileW` + `FlushFileBuffers` + `MoveFileExW` (`%LOCALAPPDATA%\Search`) | `open` + `fsync` + `rename` + dir `fsync` (`$XDG_CONFIG_HOME` / `$XDG_DATA_HOME`) | `FileManager` atomic write (`~/Library/Application Support/Search`) |
| **Notifications** | Deferred to MSIX Toasts; web notifications via WebView2 | `org.freedesktop.Notifications` / `GNotification` (portal inside Flatpak) | `UNUserNotificationCenter` |
| **Single-Instance IPC** | `CreateMutexW` + Named Pipe `\\.\pipe\SearchBrowser_*` | Unix socket `$XDG_RUNTIME_DIR/search-*.sock` / `GApplication` | `NSWorkspace` / URL events / `DistributedNotification` |
| **Global/Tab Shortcuts** | Unified `DispatchShortcut` (`Ctrl`/`Alt`) | GTK4 `EventControllerKey` (`Ctrl`/`Alt`, watch Wayland compositor binds) | AppKit `NSMenu` / `NSEvent` (`Cmd`/`Opt`) |
| **Packaging & Updates** | MSIX (Store) / Velopack + `winget` | Flatpak (Flathub) + Nix flake + `.deb`/`.rpm` | DMG + Homebrew cask + notarized `Updater.swift` |

**Concrete C ABI design note (only if triggered for macOS/Android):** expose opaque handles + UTF-8 `(const char*, size_t)` slices + caller-owned output buffers + plain integer status codes; **no STL types, exceptions, or Swift/ObjC objects across the boundary**. Candidate functions: `search_shield_check_url`, `search_shield_should_block`, `search_curtain_is_safe_selector`, `search_dl_plan_segments`, `search_lifecycle_evaluate`.

---

## 6. Prioritized Matrix & Honest Trade-offs

*Measured cells show hardware + source. Unmeasured cells are qualitative/published order-of-magnitude only.*

| Platform / Engine | Idle RAM | App Disk | Cold Startup | Site Compat | MV3 Extensions | DRM | Eng Cost | Verdict |
|---|---|---|---|---|---|---|---|---|
| **macOS — SwiftUI + `WKWebView`** | Low *(unmeasured here)* | **10–11 MB dl / 19–21 MB app** (`README.md`) | Fast (~337 ms noted in `build.sh`) | Very good (Safari parity) | **Good (15.4+ `WKWebExtension` + shims)** | FairPlay native | **Done** (shipping) | **Keep as-is** |
| **Win11 x64 — C++20 + D2D + WebView2** | **39.79 MiB PB blank; 201.53 MiB PB w/ local HTML** (`BASELINE-BENCH.md`)* | **0.86 MB exe** (+ OS Evergreen) | **142.2 ms blank; 473.5 ms local navStart** (`BASELINE-BENCH.md`)* | **Best** (Blink/Edge parity; **no Google OAuth**) | Partial (`Profile7`, no native popup UI; Phase 4) | Widevine via Edge | **Active** | **Primary Windows** |
| **Win11 ARM64 — C++20 + D2D + WebView2** | Expected similar *(unmeasured)* | ~1 MB exe (+ OS ARM64 Evergreen) | Expected fast *(unmeasured)* | Same as x64 | Same as x64 | Widevine via Edge | **Low** (1–2 wks CI + QA) | **Next Windows** |
| **Linux — C++20 + GTK4 + WebKitGTK 6.0** | Low–mod *(unmeasured)* | **Small app** (+ Flatpak runtime) | Fast *(unmeasured)* | Good; lags Blink on complex web apps | **Weak / emerging** | **No Widevine** | **Medium** (6–10 wks MVP) | **Recommended Linux (gated!)** |
| **Linux — C++20 + WPE WebKit** | Lowest Linux *(unmeasured)* | Smallest | Fast | Same as WebKitGTK | Weak | **No Widevine** | **High** (custom toolkit/IME/a11y) | **Research only** |
| **Linux — CEF / Chromium Ozone** | High (Chromium floor, *unmeasured*) | **150–400 MB bundled** | Slower cold disk load | **Best** (Blink parity) | **Best** (if Ozone/full Chrome) | Widevine licensing hurdle | **Very High** (ongoing 2–4 wk Chromium rebuilds!) | **Fallback iff compat/MV3 blocks WebKitGTK** |
| **Linux — Servo** | Promising *(unmeasured)* | Moderate | Fast target | **Not daily-driver complete** | **None** | **None** | **Very High / risky** | **Watch list (2027+)** |
| **iOS — SwiftUI + `WKWebView`** | System WebKit | Small IPA | Fast | Safari parity | Safari-style only | FairPlay | Medium (separate UI) | **Companion app (iPhone beta)** |
| **Android — Kotlin + WebView / GeckoView** | Low (WebView) / Mod (GeckoView) | Small (WebView) / +50–100 MB (Gecko) | Fast–mod | Best (WebView) / Good (Gecko) | None (WebView) / Strong (Gecko) | Widevine native | Medium–High | **Later** |

*\*Baseline numbers are pre-Phase-2-optimization `Search.exe`; GDI `SearchProto` measured `1.80 MiB PB / 29.73 ms` blank. Re-measure after Wave 3 integration.*

### 6.1 Key Engineering Trade-offs & Hard Truths
1. **Google embedded-webview OAuth policy:** Affects Windows WebView2 (and CEF/embedded Linux webviews). Do **not** spoof User-Agents or attempt policy bypasses. Document clearly; support bookmark/password import and standard web logins.
2. **Site compatibility vs binary size/RAM on Linux:** There is **no free lunch**. WebKitGTK gives Search's minimalist 10–25 MB footprint and OS-updated engine, at the cost of missing Widevine DRM, weaker Blink-tuned app perf, fragile WebRTC/`libfido2` distro packaging (mitigated by Flatpak), and incomplete Chrome MV3 extensions.
3. **Distribution & code signing dominate release cost:** Apple Developer ID/notarization is already solved on macOS. Windows needs either written confirmation that Evergreen WebView2 satisfies Microsoft Store Policy §10.2 (free signing) or a paid OV/EV cert / SignPath for Velopack (given Azure Artifact Signing's India exclusion). Linux Flatpak bypasses signing friction while standardizing the runtime.
4. **Cross-platform UI parity vs native feel:** Do **not** force a single custom canvas UI (`d2d_chrome.h` -> Skia/Vulkan) across macOS/Linux/Windows. Keep **one design system** (`design_tokens.h` / `Design.swift` + `search_internal_pages.h`), implemented in each OS's native zero-bloat UI layer (AppKit/SwiftUI, Win32/D2D, GTK4).

---

## 7. Phased Expansion Roadmap & Open Decisions

| Phase | Target | Concrete Scope | Exit Gate |
|---|---|---|---|
| **Phase 1 (now)** | Windows 11 x64 | Ship Wave 3 integrated `Search.exe`; pass `V01–V17` (`IMPLEMENTATION-PLAN.md` §6); solve blank PB regression (`39.79 -> ≤30 MiB`) & exit tail. | Signed preview build + Windows baseline delta report |
| **Phase 2** | Windows 10 22H2 / LTSC + ARM64 + Packaging | Add `ARM64` CI build, runtime `QueryInterface` feature-detection for older Evergreen, DWM Win10 fallback, missing-runtime bootstrapper dialog, MSIX Store submission (or Velopack + `winget`). | Written Store §10.2 clearance (or signed Velopack) + Win10/ARM64 smoke |
| **Phase 3** | Shared UTF-8 `core/` extraction | Move OS-agnostic modules from `windows/src/` into `core/` (`std::string` UTF-8, zero Win32 headers), keeping Windows green via thin boundary adapters and preserving `PORT_SYNC.json`. | CMake/MSVC/Clang dual compile + all existing C++ unit suites passing on Linux CI |
| **Phase 4** | Linux Phase 0 Spike (5–7 days) + MVP | Build minimal GTK4 + WebKitGTK 6.0 prototype in Flatpak (pinned WebRTC + `libfido2`); measure cold launch, idle RAM, 400 lazy tabs, fractional scaling, PipeWire share, `libsecret`, `WebKitUserContentFilterStore`. Test the 13-site compat matrix (`compat.py`). | **Go/No-Go:** decide WebKitGTK 6.0 vs Chromium Ozone before building full Linux chrome |
| **Phase 5** | Linux Beta + macOS sync check | Full Linux shell wired to `core/`, Flatpak (Flathub) + Nix flake + `.deb`/`.rpm` secondary; revisit C ABI sharing with macOS `Sources/Search/` only if sync drift hurts. | Verified x64 + aarch64 Flatpak on Ubuntu, Fedora, Arch, NixOS |
| **Phase 6** | Companion mobile | iOS SwiftUI/`WKWebView` sharing macOS Swift models + optional Android `WebView`/GeckoView study. | User demand & E2EE sync readiness (non-iCloud sync story required for cross-OS!) |

### Open Decisions Requiring Product Owner Sign-off
1. **Linux compat bar:** Is WebKitGTK 6.0 (tiny RAM/disk, no Widevine DRM, limited MV3 extensions) acceptable for Linux v1, or is Chrome MV3 / Widevine / Blink parity mandatory? *(Decides WebKitGTK vs Chromium Ozone in Phase 4.)*
2. **Cross-OS sync:** Upstream macOS syncs via **iCloud E2EE** (`ICloudSync.swift`), which does not work natively on Windows/Linux. Keep **local-only + encrypted export/import** across OSes, or design an optional zero-knowledge bring-your-own-server / WebDAV sync later?
3. **Windows distribution channel:** Confirm Microsoft Store §10.2 Evergreen WebView2 eligibility in writing vs committing budget for OV/EV signing + Velopack.
4. **Windows/Linux brand name:** `README.md` reserves the "Search" name and icon for Office Commun; lock the final cross-platform product name & icon (`WINDOWS11-PLAN.md` §7) before public signing/packaging.
5. **macOS C ABI timing:** Confirm keeping `Sources/Search/` 100% pure Swift (synced via `PORT_SYNC.json`) until at least Windows Phase 2 + Linux Phase 4 complete.
