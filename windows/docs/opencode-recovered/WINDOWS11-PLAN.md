# Windows 11 port of "Search" — FINAL RECONCILED PLAN (v5)

Status: **decided 2026-12-31 by reconciling three independent reviews**
(v3 handoff brief → AI-2 adjudication → verification pass → AI-3 review,
whose new claims were re-verified in §10). Next gate: Phase 0 as
re-sequenced in §8. Nothing built/installed yet.

Priorities: **(1) very fast, (2) very low RAM, (3) fix all reported bugs,
(4) no rewrite from scratch — maximal reuse, (5) any language allowed if
it verifiably serves 1+2.** Target: Windows 11.

---

## 1. The decision (all three reviews converge here)

**Approach H (hybrid incremental) → C++20 native shell + WebView2
Evergreen**, with empirical gates instead of blind commitment:

- **Shell: B2 (raw Win32 + Direct2D/DirectWrite + native Edit controls)
  is the presumptive winner** (AI-2 and AI-3 agree). B1 (C++20 + WinUI 3)
  gets a 1-day comparison prototype and wins *only* if it meets AI-2's
  gates (cold ≤250 ms, shell-only idle ≤65 MB, 400-tab switch ≤33 ms) —
  i.e. near-identical measured performance, per AI-3's condition. Rust
  (`windows-rs` + `webview2-com`) is the fallback if B2's hand-built
  UI cost (UIA/IME/virtualization) proves too high and safety is prized.
- **Swift core (A): not pre-cut, not pre-adopted — measured.** Timeboxed
  **2-day** compile experiment (§8-S2) with dual criteria from both
  reviews: retain only if ≥70% of the 40 candidate files compile with
  minor changes (AI-3) **and** shipped runtime ≤15 MB disk / ≤8 MB added
  private bytes (AI-2 kill gate). Pass → Tier-1 logic stays Swift behind
  a narrow C ABI (`@c`/`@_cdecl` byte-buffer functions, no Swift objects
  across the boundary); fail → translate Tier 1 to C++ with differential
  tests. Either way `Sources/` is untouched (§2).
- **Blood (D): research only**, off the critical path (AI-2/AI-3 agree):
  pre-alpha v0.0.28, unverified Windows `pkg/ui`, zero WebView2 binding,
  unaudited crypto. Optional ≤4-day isolated experiment *after* Phase 0
  with AI-3's conditions (pinned compiler+checksum, native UI + WebView2
  nav demo, ≥30% over the winning shell); even passing = further
  evaluation, not adoption. Steal its ideas now: typed service seams and
  property/state-machine tests (RapidCheck/`proptest`) for the privacy,
  drag-geometry, LRU-discard, and extension-breaker machines.
- **Rejected:** C# (AI-3 notes WinUI 3 NativeAOT arrived with Windows App
  SDK 1.6 — likely correct, blog unreachable today, §10; immaterial:
  CLR+WinUI floor still loses), Tauri (second renderer for chrome),
  WebKit-on-Windows (fallback only if §8-S1 proves fatal).

## 2. Reuse plan (requirement 4)

`Sources/` + `Tests/` immutable upstream mirror (clean `git fetch
upstream`); all new code in `windows/` (`core/ platform/ ui/ engine/
tests/ resources/`), file-mirrored 1:1 with a `PORT_SYNC.json` manifest
(destination ↔ Swift source ↔ last-synced SHA ↔ intentional differences)
+ drift script per upstream release.

- **Tier 0 copy verbatim:** ~400 KB JS in `ExtensionShims.swift`, 21 KB
  Reader JS, 265 KB `DevToolsScripts.swift` payloads; `Design.swift`
  tokens; `Icons.swift`/`SideIcons.swift` path data (MIT/Octicons
  attribution); blocker data; PSL data; 64 HTML fixtures; bench worlds;
  JSON schemas + all 247 pref-key semantics; shortcut tables (⌘→Ctrl).
- **Tier 1 pure logic:** 40 files (~7.3k lines) → Swift-compiled (if §1
  gate passes) or translated 1:1, differential-tested vs originals;
  plus extracted pure logic (Shield compiler, Curtain store, layout
  arithmetic behind #2892/#2903/#2911).
- **Tier 2 views:** 502 SwiftUI views rebuilt view-by-view in the winning
  shell against the Swift sources + ported tests as spec (535 Python
  tests → named-pipe seam acceptance suite, slice by slice).
- **Tier 3 cut:** CloudKit/Handoff/AppleScript/Messages/ApplePasswords.
- **Regression matrix (mandatory):** every §6 issue gets issue# → repro →
  Windows applicability → status → test name → result. *Never* mark an
  issue resolved merely because the engine changed (AI-3 rule).

## 3. Performance budgets (amended v4, with AI-3 definitions)

Reference machine documented; **Private Bytes *and* Private Working Set**
recorded (AI-3), owned-process tree via WebView2 process APIs (shared
renderers must not be double-attributed to tabs), medians + p95, release
builds, 1/10/50/100/400-tab workloads.

| Metric | Budget |
|---|---|
| Cold launch → interactive (WebView2 deferred) | ≤250 ms |
| Cold first navigation / warm navigation-start | ≤350 ms / ≤50 ms |
| Idle blank (deferred env ⇒ shell-only) | ≤30 MB target, ≤15 MB stretch (B2 class) |
| 400 unvisited tabs added | ≤60 MB total (≈150 KB/tab) |
| Tab / space switch p95 | ≤50 ms / ≤80 ms |
| Idle CPU blank / 20 background tabs | ~0% / <0.5% (workload-dependent) |
| Idle writes | shell 0 MB/min; Chromium total measured, minimized (cannot guarantee 0) |
| One simple loaded page (all processes) | ≤300 MB |
| Scroll | zero shell long-tasks >50 ms; p95 frame ≤16.7 ms @60 Hz |
| Blocker | 30k-rule compile ≤500 ms cached; match ≤0.1 ms median |

Deferred-env mechanics (unchanged): create the environment on first
omnibox keystroke (typing hides the 250–600 ms cold boot), never at
launch — upstream `warmBlank` lesson. **No production browser flags**
(verified §10: Microsoft — "For production apps, do not use these
flags"); surface-trimming via public settings APIs only. I.e., v4's
`--disable-features` lever is **deleted**; Chromium idle writes are
accepted and measured under the budget above.

## 4. Architecture levers (final)

1. Lazy everything; env pre-warm on first keydown (§3).
2. Model-only unvisited tabs; no favicon fetches for them.
3. **One shared WebView2 environment + multiple native profiles**
   (`CreateProfile`, AI-3 correction — separate user-data folders spawn
   extra browser-process collections). Verify profile-sharing cost in
   Phase 0; per-profile env only if measurement demands it.
4. **Five-state tab lifecycle** — Unloaded / Active / Background /
   Suspended / Discarded — with **adaptive live-tab limits by installed
   RAM** (starting values: 4 GB→3–4, 8 GB→5–8, 16 GB→8–12, 32 GB→12–20;
   tune by pressure). Discard protections: active calls, audio,
   downloads, unsaved forms, screen-share. Pinned = higher retention
   *priority*, not exemption (exempting all pins defeats the design).
   Per-state memory tool (verified §10): Background-live (scripts must
   run) → `MemoryUsageTargetLevel=Low`; Suspended → `TrySuspend`
   (freezes scripts/network; best-effort); Discarded → destroy
   controller, keep recoverable metadata (`KeptScroll` pattern).
5. Virtualized tab rail O(viewport) — `LVS_OWNERDATA` or hand-rolled band
   painting on B2, `ItemsRepeater` on B1; resize = frame re-layout only
   (closed #2255); recycled rows reset all state (#2454 class).
6. Single-instance + named-pipe URL handoff at top of `wWinMain`
   (<10 ms to open an external link in the existing instance).
7. Blocker: native C++ matcher on `WebResourceRequested` — domain-indexed,
   suffix/pattern compiled once to immutable disk-cached binary (hash-
   keyed), **no disk/compilation/allocation in callbacks**, 150k cap,
   reject-once (#2934); *or* bundled-extension `declarativeNetRequest`
   **iff** S6 proves it in WebView2 — never both (double processing).
   Register worker interception on **one WebView per profile** only
   (Microsoft guidance, avoids duplicates); single `AttachPolicies`
   factory for main/split/popup surfaces (#2660); popups gated on
   `IsUserInitiated`, sharing opener's env+profile (#2606).
8. Idle = idle: zero shell timers/writes at rest (1.2 s debounced atomic
   session writes); bounded caches (icons ~5 MB LRU); no retained
   snapshots; renderer watchdog >2 GB inactive → discard (#2826).
9. Hybrid-GPU guard (never wake dGPU at idle — Windows #2154) and
   MPO-safe split-resize (`BeginDeferWindowPos` throttling; PresentMon
   frame capture in Phase 0).
10. Security boundary: no host-object access by default; validate every
    JS↔host message origin/schema (typed, `null`≠missing — #2920);
    bench/automation seam compiled **out** of production builds;
    dedicated vault security review (Hello consent ≠ encryption).

## 5. Subsystem decisions (consolidated)

- **Private:** `IsInPrivateModeEnabled` controller option (verified) on
  the shared env; privacy an **immutable, non-defaulted** `TabPrivacy`
  constructor parameter; ⌃T→Normal / ⌃⇧N→Private at the accelerator
  layer; never silently fall back to Normal on init failure; private
  URLs/titles/history/thumbs/form-data excluded from *all* persistence;
  test isolation across simultaneous sessions, crashes, restarts, and
  last-private-tab close. (#2881/#2925 designed out.)
- **Find:** native `ICoreWebView2Find` via `ICoreWebView2_28` (verified:
  since SDK 1.0.3405.78; installed SDK is 1.0.4443.33, runtime 159) with
  custom minimal UI over `FindNext/Previous` + match-count events.
  Never `window.find()` (breaks Vimium #2910).
- **Shield** §4.7; **Curtain** via document-created CSS injection;
  **Reader** = Tier-0 JS verbatim.
- **Vault:** user-scoped DPAPI + Hello verification for sensitive ops,
  dedicated crypto review; CSV import via browsers' official export
  (plaintext warning + secure-delete temp file). **No ABE decryption.**
- **Extensions v1: cut** (verified surface: unpacked MV3 load/list/
  enable/remove/persist; no built-in toolbar/popup UI; MV3 completeness
  + native messaging unverified — exactly what 1Password/Bitwarden need,
  #2592/#2932). Phase-4 entry rules stand: circuit breaker (3 fails/60 s
  → 2→8→30 s backoff → TRIPPED + manual restart), storage-write
  coalescing + >5 MB/min idle watchdog, 150k rule cap. *Host cannot
  control arbitrary extension internals — promise only what's ours.*
- **Passkeys/PiP:** test WebAuthn matrix first (Hello PIN/biometric,
  YubiKey, registration, popups, private mode, password-manager exts;
  note WebView2-vs-Edge divergences, WebView2Feedback#5663) — Chromium→
  `webauthn.dll` *should* carry it, verify. HTML5 PiP first; Document
  PiP native-host only if built-in fails; never proxy pages via custom
  schemes (#2924).
- **Import:** Edge → Chrome → Firefox → macOS Search folder (copy SQLite
  to `%TEMP%` first); bookmarks/history first, passwords via CSV (§5).
- **Data:** `%LOCALAPPDATA%\<App>\`: prefs/sessions/bookmarks/spaces/
  pins/curtain/filters/engines JSON (schemas macOS-compatible) +
  history SQLite w/ JSON export-import; WebView2 profile storage,
  `vault.dpapi`, session.json, caches **local-only, never synced**.
  **No live-syncing the working directory** (Microsoft: network user-
  data folders risk corruption/perf; user-data folder always local) —
  provide versioned export/import instead of folder-sync (v4 amended).
  macOS-folder import wizard (⌘→Ctrl remap, validation).
- **IA:** Profile = identity/cookies (many profiles, one env §4.3);
  Space = workspace within a profile (switching preserves logins);
  Folder = pinned-zone collection (persistent, folder glyph); Tab group
  = ephemeral below-divider collection (colored bar+pill, closes as
  unit) — #2907/#2908 resolved without env-per-space cost.
- **DevTools:** built-in window v1. **Telemetry honesty:** promise only
  "our app adds no analytics" — disclose WebView2 required diagnostics
  and SmartScreen notice duties (AI-3).

## 6. Bugs (all 43 — disposition summary; matrix per §2)

FIX-by-design+test: #2154 #2437 #2822 #2845 (budgets/levers) · #2826
(cap/suspend/watchdog) · #2858 #2592 #2932 #2934 (Phase-4 entry rules +
blocker cap) · #2881 #2925 (TabPrivacy) · #2936 (host accelerators) ·
#2771 #2888 (shortcut spec) · #2824 #2874 #2893 (suites) ·
#2892 #2903 #2911 (layout/drag arithmetic) · #2930 #2919 #2920 (audits/
contract tests) · #2894 (unwrap-before-match) · #2844 #2870 (blocker
corpus) · #2926 (Slice-2 toggle). GONE-with-Blink (still gated by the
relevant suite, never auto-closed): #2851 #2527 #2454 #2898 #2498.
CUT/backlog: #2891 #2648 #2884 #2906 #2927 #2922 (Phase 3) #2910
(find-native + ext suite) #2917 (seam principle adopted) #2924 (passkey
matrix). Closed-lesson CI gates: #2660 #2606 #2620 #2391 #2794 #2209
#2255 #2878 #2862 (perf CI implemented Phase 0).

## 7. Distribution & name

**MSIX primary** (AI-3): Store signing is free — decisive because Azure
Artifact Signing's public-trust eligibility excludes India — *provided*
the Store browser policy is satisfied: Chromium-based browsers must stay
within two major versions of upstream + patch promptly. With an
Evergreen-runtime dependency (AppInstaller-declared), engine currency is
Edge's — **verify eligibility in writing during Phase 5 prep**; fallback
is Velopack + OV/SignPath for direct distribution. Either way: detect
missing Evergreen at startup → dialog with ~2 MB bootstrapper + offline
option; test interrupted installs. Sign *something* before any public
binary (SmartScreen). **No production browser flags** (§3).

**Name: undecided.** Shortlist now: **Aevra** (AI-3's favourite), Veylo,
Eluno, Orynt, Virel, Nuvra (AI-3) + Sift, Keel, Skim, Glint (AI-2).
Clearance: Indian TM Registry + WIPO + USPTO Cl.9/EUIPO + Store/GitHub/
winget/domains. Fresh Fluent `.ico` (readable at 16 px); MIT/Octicons
attribution preserved; never the Office Commun name/icon.

## 8. Phase 0 re-sequenced (killers first, ≈5–10 days)

- **S1 — Compatibility/auth spike FIRST (Days 1–2).** Minimal WebView2
  host; test Google sign-in (expect policy block — verified §10),
  YouTube/Gmail/Drive, ChatGPT, Claude, GitHub, Microsoft, Discord,
  LinkedIn, third-party OAuth; WebAuthn; clipboard; downloads;
  popups; media. **Decision tree:** Google flows work → proceed.
  Blocked-by-policy → choose explicitly: (a) ship with documented
  no-Google-login limit, (b) system-browser auth handoff (session does
  *not* transfer — poor), or (c) engine re-think (CEF presents the same
  embedded-webview problem class; Gecko-based embed is the only
  different-UA contingency — research only). *Do not build the shell
  before this answer.*
- **S2 — Harness + Swift experiment (Days 2–4, parallelizable).** Bench
  harness (named pipe, private-bytes+working-set sampler, 400-tab
  world, YouTube rAF probe). Swift compile test of the 40 files →
  classify failures → minimal C++ host → measure (criteria §1).
- **S3 — Shell bake-off (Days 3–5).** B2 prototype (presumed winner) +
  B1 1-day check, identical harness: cold launch, idle, 400-tab switch,
  private-mode isolation, TrySuspend vs LOW per state, shared-env/
  multi-profile cost, 4-pane MPO resize, hybrid-GPU check.
- **S4 — Blocker/extensions spike (1 day).** SDK 1.0.4443.33 vs runtime
  159 feature-detect; DNR-extension vs `WebResourceRequested` A/B on a
  heavy ad page + YouTube rAF; MV3 matrix (uBlock Lite, Bitwarden,
  Proton, 1Password, Vimium, Dark Reader).
- **Day 5–10 buffer:** lock stack (shell + Tier-1 language + Shield
  path), wire CI perf gate, license audit (EasyList GPL/CC, PSL MPL —
  ship lists as external attributed assets), regression matrix seeded.

Slices after Phase 0 (AI-3 estimates, AI-2 scope-cut discipline):
Phase 1 daily browser 3–5 wks → Phase 2 signature features 4–8 wks →
Phase 3 vault/passkeys/import/PiP/settings/a11y 4–8 wks → Phase 4
extensions (gated) → Phase 5 release prep 2–4 wks. Solo-total to Beta
≈12–18 wks; re-baseline after Week 1 measured velocity.

## 9. Risks (ranked)

1. **Google/auth embedded-webview restrictions** (§8-S1) — potential
   project-killer; retired first, cheaply.
2. **WebView2 site compatibility** generally (same spike).
3. Host security boundary (JS↔host bridge, bench seam) — review in
   Phase 1, seam compiled out of prod.
4. Chromium RAM on real workloads (YouTube/Photos #2826 class) —
   lifecycle §4.4 + watchdog; shared-renderer attribution limits
   per-tab accounting (honest reporting).
5. Swift-reuse overestimate — S2 decides with data, 2-day cap.
6. Blocker overhead accidentally recreating #2437-class jank — S4 A/B.
7. Discard losing unsaved work — §4.4 protections + lifecycle tests.
8. A11y/IME cost of B2 — S3 keyboard/IME/screen-reader checks; B1/Rust
   fallbacks priced.
9. Distribution/licensing/Defender (§7, list licenses) — Phase 5 gates,
   audit Week 1.
10. Timeline optimism — re-baseline Week 1 (§8).

## 10. Verification appendix (2026-12-31, this machine + Microsoft Learn)

**Confirmed by reading Microsoft docs today:** Google has disabled
Google Authentication in embedded webviews incl. WebView2 (policy) ·
`ICoreWebView2Find` since SDK 1.0.3405.78 via `ICoreWebView2_28` ·
`ICoreWebView2_3::TrySuspend` exists (1.0.774.44+) · `MemoryUsageTargetLevel`
is the alternative when scripts/network must keep running (best-effort;
use per-state, §4.4) · `IsInPrivateModeEnabled` controller option ·
`ICoreWebView2Profile7::AddBrowserExtension` (unpacked) · "For
production apps, do not use these flags" (browser flags) · user-data
folder must be local (network folders warned against).
**Not re-verified today:** WinUI 3 NativeAOT/WAS 1.6 (Microsoft blog
403s from here; likely correct — immaterial, C++ stands either way) ·
multi-profile-per-environment process sharing (S3 measures) ·
DNR-in-WebView2-extension (S4) · Azure-signing India exclusion
(trust AI-3's citation; re-confirm at Phase 5) · Swift 6.4.4 Windows
toolchain details (S2 installs latest stable). Environment facts
(§3.4 of v3) unchanged: Win11 Home x64, .NET 10 SDK, WebView2 runtime
159.0.4402.78, no clang/VS2022/Rust/Swift yet, Developer Mode off;
standard MSVC Win32 dev needs **no** separate LLVM (AI-3 correction —
LLVM only enters via Blood, which is off-path).

## 11. Open items

Name clearance · MSIX-vs-Velopack final (Phase 5 policy check) · Rust
1-day check trigger (only if B2 cost/ B1 failure forces it) · Blood
post-Phase-0 curiosity spike (optional) · history storage final
(SQLite adopted §5). **Immediate next action on your go:** Phase 0 S1 —
install VS2022 Build Tools + Developer Mode, minimal WebView2 host,
auth/compat matrix. Nothing else proceeds until S1 answers.
