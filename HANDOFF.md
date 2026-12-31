# Unnamed browser(Dynamic) · 31 December 2026

## Start here

This is the working copy of the surviving Search project after an unintended scheduled cleanup. It was assembled from the staged macOS tree, remaining Windows work and a new Linux port. The original staged repository had no local commits. Do not reset or clean the original. Retain LICENSE, THIRD_PARTY_NOTICES.md and all source copyright and dependency notices. The upstream base identified by the surviving plan is driceroland/Search at 92ae8dfb771c00b4b7eb3764d0001888b1a53f38. Do not use the upstream release publishing scripts on this fork.

Priority order is speed, low RAM and CPU, stability, upstream reuse, then minimal visual fidelity. Prefer fewer tested features. Preserve original Sources and Tests, isolate personal profiles, never log secrets or automatically enter credentials, and do not weaken sandbox or TLS policies for performance. Use versioned artifacts, verify them and update these notes at every checkpoint.

| Area | Current code and evidence | Next step |
| --- | --- | --- |
| Linux | [Build instructions](linux/README.md), [GTK4 shell](linux/main.cpp), [policy](linux/policy.hpp), [CI](.github/workflows/linux.yml). 48 portable C++ policy checks passed on Windows MSVC. | Require a successful Ubuntu build and isolated WebKit smoke run before treating the shell as tested. Also run on Wayland and X11. |
| Windows | [Recovered source](windows/src/main.cpp), [sign-in changes](windows/docs/SECURE-LOGIN.md). Recreated SelectionAfterClose and 2,879 passing core checks. 13 isolated security checks and built-in JS syntax passed. | Full release requires WebView2 SDK 1.0.4443.33 plus MSVC and Windows SDK. Run against disposable profiles. Do not use R4 for credential testing. |
| macOS | Surviving original Swift sources and tests are preserved. | Build on a Mac. No macOS changes or verification in this recovery pass. |
| Plan | [Cross-platform roadmap](windows/docs/CROSS-PLATFORM-PLAN.md), [v5](windows/docs/opencode-recovered/WINDOWS11-PLAN.md), [upstream issue matrix](windows/docs/opencode-recovered/REGRESSION-MATRIX.md), [mapping](windows/docs/opencode-recovered/PORT_SYNC.json). | Treat files under opencode-recovered as historical evidence only. Compile windows/src, never that archived main.cpp. Some links in old notes point to lost files. |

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

## Suggested next agent instruction

Read this handoff, inspect the latest Linux CI run, repair any build or runtime failure, run isolated acceptance checks and record actual results before expanding features. Restore missing Windows UI fixes from source and specifications. Preserve every working build and update this document and the regression matrix with evidence.
