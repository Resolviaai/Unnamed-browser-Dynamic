#pragma once
#include <windows.h>

namespace search::window {
// WM_GETMINMAXINFO can precede WS_MAXIMIZE on the very first maximize.
// The position is monitor-relative, even on monitors left of the primary.
inline void SetMaxBounds(MINMAXINFO& sizes, const MONITORINFO& monitor, bool fullscreen) noexcept {
    const RECT& bounds = fullscreen ? monitor.rcMonitor : monitor.rcWork;
    if (bounds.right <= bounds.left || bounds.bottom <= bounds.top) return;
    sizes.ptMaxPosition = {bounds.left - monitor.rcMonitor.left, bounds.top - monitor.rcMonitor.top};
    sizes.ptMaxSize = {bounds.right - bounds.left, bounds.bottom - bounds.top};
}

// DPI suggestions name the destination display. Never snap a restored window
// to the full work area or pull it back onto its previous display.
inline void RefreshBounds(HWND hwnd, bool fullscreen, const RECT* suggested = nullptr) {
    RECT bounds{};
    if (fullscreen || IsZoomed(hwnd)) {
        MONITORINFO monitor{sizeof(MONITORINFO)};
        auto target = suggested ? MonitorFromRect(suggested, MONITOR_DEFAULTTONEAREST)
                                : MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        if (!GetMonitorInfoW(target, &monitor)) return;
        bounds = fullscreen ? monitor.rcMonitor : monitor.rcWork;
    } else if (suggested) bounds = *suggested;
    else return;
    RECT old{};
    if (IsIconic(hwnd) || (GetWindowRect(hwnd, &old) && EqualRect(&old, &bounds))) return;
    SetWindowPos(hwnd, nullptr, bounds.left, bounds.top, bounds.right - bounds.left,
                 bounds.bottom - bounds.top, SWP_NOZORDER | SWP_NOACTIVATE);
}
} // namespace search::window
