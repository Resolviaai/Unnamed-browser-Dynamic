# Open-Source Launch Checklist

The repository remains **PRIVATE** at `https://github.com/Resolviaai/Unnamed-browser-Dynamic` until you explicitly switch it to public.

## Before making the repo public

1. **Git history & secret audit**
   - Re-run a full secret scan (e.g. `gitleaks detect` using `.gitleaks.toml`) across all commits.
   - Verify no personal profiles, cookies, vault files, local paths, or API keys ever entered history.
2. **Licensing & notices**
   - Keep `LICENSE` (MIT) and `THIRD_PARTY_NOTICES.md` intact.
   - Ensure product-owned UI strings, icons, and bundle/app IDs use `Unnamed browser(Dynamic)` rather than upstream trademarks before public distribution.
3. **Security readiness**
   - Complete the Windows WebView2 SDK `1.0.4443.33` rebuild and test every item in `windows/docs/SECURE-LOGIN.md`.
   - Confirm Linux Wayland/X11 live testing beyond headless CI.
   - Keep branch protection on `main` requiring the `Linux GTK browser` check.
4. **GitHub Pages download site (`docs/` + `.github/workflows/pages.yml`)**
   - On GitHub **Free**, Pages requires a **public** repository (Pro/Team/Enterprise supports private Pages).
   - Once ready: enable **Settings → Pages → Source: GitHub Actions**, add repository variable **`ENABLE_PAGES=true`**, and push to `main` (or trigger the **GitHub Pages** workflow manually).
   - Tag a GitHub Release (`v1.0.32`, etc.) with signed Windows (`.exe`/`.zip`) and Linux (`.AppImage`/`.deb`/`.tar.gz`) assets; `pages.yml` automatically updates `docs/releases.json` with download links and SHA-256 checksums.
5. **Reproducible releases**
   - Document checksum verification on the download page and sign release binaries before recommending them for daily browsing.
