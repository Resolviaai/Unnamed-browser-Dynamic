# Linux browser prototype

The native GTK4 shell uses the system WebKitGTK 6.0 engine. Blank tabs use GTK controls until navigation. Both address fields submit to the same URL policy. A private window gets its own in-memory network session. There is no custom password store, account sync or saved-login import.

## Ubuntu 24.04 x86-64 prerelease

Download the matching Debian package and checksum from [GitHub Releases](https://github.com/Resolviaai/Unnamed-browser-Dynamic/releases/tag/v1.0.32-linux.1). From the download folder, verify the checksum before installing.

```sh
sha256sum -c sappion-1.0.32-linux.1-x86_64.deb.sha256 &&
sudo apt install ./sappion-1.0.32-linux.1-x86_64.deb
```

Start **SAPPION** from the app menu or run `dynamic-browser` as your normal desktop user. Ubuntu supplies the WebKit engine. The package does not include the Windows features listed in the project changelog. On other distributions use the source build.

## Build on Linux

For Ubuntu 24.04, install the build and test dependencies.

```sh
sudo apt-get update
sudo apt-get install git cmake ninja-build g++ pkg-config libgtk-4-dev libwebkitgtk-6.0-dev python3 dbus-daemon xvfb xauth desktop-file-utils
```

On Arch or CachyOS, use a fully updated system with these packages.

```sh
sudo pacman -Syu --needed git base-devel cmake ninja pkgconf gtk4 webkitgtk-6.0 python dbus xorg-server-xvfb xorg-xauth desktop-file-utils
```

## Get the source and update it

Clone the public repository once if needed. The folder with both `linux/` and `windows/` is the repository root.

```sh
git clone https://github.com/Resolviaai/Unnamed-browser-Dynamic.git "$HOME/Dynamic"
cd "$HOME/Dynamic"
bash linux/update.sh --run
```

For later updates, close the running app, then run the following from that same clone.

```sh
cd "$HOME/Dynamic"
bash linux/update.sh --pull --install --run
```

The helper pulls only with `--pull` on a clean `main` branch. It stops on a failed build or test. Omit `--install` to skip updating the desktop copy in `~/.local`. Omit `--run` to skip launching the local build. A GitHub push triggers the configured CI workflows. Each machine still needs to pull and rebuild. Shared tokens update both shells when rebuilt. Engine-specific changes need a separate implementation.

### Manual build

Run from the project root as a normal user. These commands use the existing checkout.

```sh
cmake -S linux -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build/linux --parallel 2
ctest --test-dir build/linux --output-on-failure
./build/linux/dynamic-browser
```

For a per-user desktop install, run `cmake --install build/linux --prefix "$HOME/.local"`. Only the normal binary is installed. A separate test binary runs a local page under Xvfb with its own D-Bus session and temporary profile. To build without test tools use `-DBUILD_TESTING=OFF`.

## Use

Ctrl+L focuses the address field. Ctrl+T creates a tab. Ctrl+W closes one. Ctrl+Tab switches tabs. Ctrl+Shift+N opens a separate private window. Alt+Left and Alt+Right navigate. Ctrl+R reloads. The toolbar stops a pending load. The launcher accepts one HTTPS URL. A submitted plain search goes to Google. No keystroke suggestions are sent.

### Memory

Measure the full process tree, including WebKit renderers and network helpers. The window process alone understates memory use. An empty tab starts without a WebView. Once a minute the browser checks for background tabs that have been idle for at least ten minutes. It terminates the idle view’s renderer and releases the view while retaining navigation history in memory. Returning to a sleeping tab reloads its page.

The sweep skips the foreground page, loading pages, audible pages, failed loads, tabs with detected editing keys and tabs that submitted non-GET requests. These checks cannot detect every change made inside a site. Save important drafts before leaving a tab. Pages can lose transient state or need a connection to resume.

#### Measure one running browser

Run `python3 linux/memory_report.py` from this checkout while SAPPION is open. If there are multiple instances, select the current shell with `--pid <dynamic-browser PID>`. The PID changes when the browser restarts. The reporter also works against the installed Ubuntu package. It is a standalone script in the repository.

The final line sums [proportional set size (PSS)](https://docs.kernel.org/filesystems/proc.html) for that shell and its descendants, including sandbox helpers. PSS divides shared pages among the processes that use them. Adding the displayed RSS values can count shared memory more than once. Unrelated WebKit instances, Python, Brave and the test display are outside the tree. An unreadable or exited process produces a partial result. Use the normal desktop user and retry if necessary.

For comparable snapshots, record the number of tabs and repeat with the same pages open, after at least eleven minutes with one eligible background tab, and after returning to that tab. A single reading cannot show a leak.

### Content filters

Open **Content filters** in the toolbar. Paste up to 64 comma-separated exact ASCII hostnames, for example `ads.example.org, metrics.example.org`, then choose **Apply**. Reload existing pages. Apply an empty list and reload to turn filtering off. Each window has an independent list.

WebKit compiles a bounded set of third-party HTTP(S) blocking rules locally. Wildcards, URLs, scripts and raw JSON are rejected. A failed update leaves the last valid rules active. The compiler uses a private temporary folder in `XDG_RUNTIME_DIR` and unlinks the files when compilation finishes. A forced exit during compilation can leave temporary files until the desktop session ends. The filter is optional. It does not load Chrome MV3 packages.

### Test coverage

The portable policy test covers navigation, unsafe search input and rule generation. The separate GTK smoke test checks blank windows defer network session creation, sessions remain ephemeral, filter compilation and removal complete, and a loopback fixture loads. It also fast-forwards the idle timestamp, checks foreground and draft protection, and verifies sleep, restore, history and close. Two pages on the same loopback origin exercise the foreground and sleeping paths. Use `SAPPION_MEMORY_SAMPLE=1 ctest -V --test-dir build/linux` to compare the browser process tree’s PSS and renderer count before and after sleep. The measurement excludes the test launcher, Xvfb and unrelated processes. Results depend on the pages and graphics stack.

To generate the Debian package after passing tests on Ubuntu, install `dpkg-dev` and run `(cd build/linux && cpack -G DEB)`. The package includes only the production binary, desktop files, license and documentation.

## Current boundaries

- New windows, including normal windows, use separate ephemeral WebKit sessions. Tabs within one window share that session. Plan to sign in again after closing the window. No disk-backed password vault is included. This does not protect against an already compromised desktop, screenshots or site-side logging.
- The navigation policy permits HTTPS, the blank page and explicit loopback HTTP for development. External HTTP, embedded URL credentials and non-web protocols are refused. It is a navigation policy, not a network firewall. WebKit handles TLS verification. The shell does not offer certificate exceptions.
- Requests for web permissions, pop-up windows and downloads are currently denied. This limits OAuth, camera, microphone and file workflows. It is not a production daily driver. Check [the handoff](../HANDOFF.md) before testing.
- Keep the distro WebKitGTK package current. Never run this browser as root, disable the sandbox, or use a test build for important sign-ins.

See the [WebKit GTK4 migration guide](https://github.com/WebKit/WebKit/blob/main/Source/WebKit/gtk/migrating-to-webkitgtk-6.0.md) and [network session documentation](https://webkitgtk.org/reference/webkitgtk/6.0/class.NetworkSession.html).
