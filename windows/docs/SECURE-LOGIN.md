# Windows sign-in security checkpoint

These changes apply to the recovered Windows source. The historical R4 executable predates them. Treat the new source as experimental until a full build and isolated WebView2 acceptance pass.

## What changed

- The host no longer opens the legacy DPAPI vault at startup or profile changes. The password page cannot request decrypted entries, send secrets to the clipboard, generate passwords, or import or export plaintext CSV. Existing vault files stay on disk, untouched. The legacy library remains available for source compatibility and its tests. Existing vault entries are unavailable through this UI. There is no migration.
- WebView2 handles credential saving. New preferences default to password autosave and contact autofill off. Existing user choices are preserved. The two controls are distinct. Turning autosave off does not erase previously saved passwords. Normal controllers share profile settings. Private controllers request both settings off. Controller creation checks the runtime's private mode and reads back both settings. An unverified initial policy stops that controller. If live updates fail, the app warns the user to restart.
- The host verifies the internal sender, the current document URL and the WebView identity. It sends structured data instead of constructing executable script from profile data. A nonce-based content policy limits internal page scripts, frames, forms and network resources. Ordinary websites get neither the internal message bridge nor host objects.
- HTTPS upgrades no longer silently retry over HTTP after a certificate or connection error. Old automatic downgrade exceptions are ignored. The setting can still be disabled. Local loopback remains exempt.
- Normal and private shortcut results are separated. Private address suggestions omit normal history. The app skips common credential-bearing callbacks, URL user information and non-web payloads in newly recorded history, session restore and closed-tab records. This is a limited filter. It cannot identify arbitrary secrets in paths or encoded parameters and does not control WebView2's own storage, bookmarks, the OS clipboard or existing records.

## Evidence and remaining checks

An isolated MSVC C++20 optimized probe compiled the current IsInternalDocument and MayRememberPage functions with search_prefs.h. Five origin and eight URL retention cases passed. The assembled internal-page JavaScript passed Node syntax checking. Static checks covered both nonce placeholders, 11 retired credential/downgrade identifiers and eight host controls. No credentials or personal profiles were used. These checks do not demonstrate an end-to-end secure browser.

Before distribution, rebuild with the pinned WebView2 SDK. Use a disposable profile and synthetic local pages to exercise normal/private mode, controller creation failure, switching profiles, clearing cookies, settings hydration, preference readback, stale messages after navigation, blocked external frame access, HTTP upgrade failure and sign-in callback history. Test actual Windows Hello and passkeys manually on a supported site. Report authenticator availability separately from registration and successful sign-in. Review extension privileges, old data and browser updates before real credential use. No authentication protection can guarantee immunity to compromise.

## Microsoft references

- [WebView2 security guidance](https://learn.microsoft.com/en-us/microsoft-edge/webview2/concepts/security)
- [WebView2 profile-wide autofill and password autosave settings](https://learn.microsoft.com/en-us/microsoft-edge/webview2/reference/win32/icorewebview2settings4)
