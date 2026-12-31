# Linux browser prototype

The native GTK4 shell uses the system WebKitGTK 6.0 engine. Blank tabs use GTK controls until navigation. Both address fields submit to the same URL policy. A private window gets its own in-memory network session. There is no custom password store, account sync or saved-login import.

## Build on Linux

For Ubuntu 24.04, install the build and test dependencies.

```sh
sudo apt-get update
sudo apt-get install cmake ninja-build g++ pkg-config libgtk-4-dev libwebkitgtk-6.0-dev python3 dbus-daemon xvfb xauth desktop-file-utils
```

On Arch or CachyOS, use a fully updated system with these packages.

```sh
sudo pacman -Syu --needed base-devel cmake ninja pkgconf gtk4 webkitgtk-6.0 python dbus xorg-server-xvfb xorg-xauth desktop-file-utils
```

Run from the project root as a normal user.

```sh
cmake -S linux -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build/linux --parallel 2
ctest --test-dir build/linux --output-on-failure
./build/linux/dynamic-browser
```

For a per-user desktop install, run `cmake --install build/linux --prefix "$HOME/.local"`. Only the normal binary is installed. A separate test binary runs a local page under Xvfb with its own D-Bus session and temporary profile. To build without test tools use `-DBUILD_TESTING=OFF`.

## Use

Ctrl+L focuses the address field. Ctrl+T creates a tab. Ctrl+W closes one. Ctrl+Tab switches tabs. Ctrl+Shift+N opens a separate private window. Alt+Left and Alt+Right navigate. Ctrl+R reloads. The toolbar stops a pending load. The launcher accepts one HTTPS URL. A submitted plain search goes to Google. No keystroke suggestions are sent.

## Current boundaries

- New windows, including normal windows, use separate ephemeral WebKit sessions. Tabs within one window share that session. Plan to sign in again after closing the window. No disk-backed password vault is included. This does not protect against an already compromised desktop, screenshots or site-side logging.
- The navigation policy permits HTTPS, the blank page and explicit loopback HTTP for development. External HTTP, embedded URL credentials and non-web protocols are refused. It is a navigation policy, not a network firewall. WebKit handles TLS verification. The shell does not offer certificate exceptions.
- Requests for web permissions, pop-up windows and downloads are currently denied. This limits OAuth, camera, microphone and file workflows. It is not a production daily driver. Check [the handoff](../HANDOFF.md) before testing.
- Keep the distro WebKitGTK package current. Never run this browser as root, disable the sandbox, or use a test build for important sign-ins.

See the [WebKit GTK4 migration guide](https://github.com/WebKit/WebKit/blob/main/Source/WebKit/gtk/migrating-to-webkitgtk-6.0.md) and [network session documentation](https://webkitgtk.org/reference/webkitgtk/6.0/class.NetworkSession.html).
