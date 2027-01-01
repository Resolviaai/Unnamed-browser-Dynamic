# [SAPPION](https://sappion.com/)

A desktop browser project based on [Search](https://github.com/driceroland/Search). The Linux shell and recovered Windows port are experimental. Use a test profile without sensitive accounts until the checks in [HANDOFF.md](HANDOFF.md) pass.

| System | Implementation | Start here |
| --- | --- | --- |
| Linux | C++20, GTK4, WebKitGTK 6.0 | [Ubuntu 24.04 amd64 prerelease](https://github.com/Resolviaai/Unnamed-browser-Dynamic/releases/tag/v1.0.32-linux.1) · [Build and test](linux/README.md) |
| Windows 11 | Win32, Direct2D, WebView2 | [Build script](windows/build.ps1) and [sign-in changes](windows/docs/SECURE-LOGIN.md) |
| macOS | Existing Swift and AppKit source | [Upstream instructions](README-macOS.md) |

The [MIT license](LICENSE) and [third-party notices](THIRD_PARTY_NOTICES.md) apply. The macOS release links and publishing scripts refer to the upstream app.
