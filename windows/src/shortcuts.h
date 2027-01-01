#pragma once
#include <windows.h>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

enum {
    CMD_BACK = 2000,
    CMD_FWD = 2001,
    CMD_RELOAD = 2002,
    CMD_NEW_TAB = 2020,
    CMD_NEW_PRIVATE = 2021,
    CMD_CLOSE_TAB = 2022,
    CMD_FOCUS_ADDR = 2023,
    CMD_FIND = 2024,
    CMD_NEXT_TAB = 2025,
    CMD_PREV_TAB = 2026,
    CMD_REOPEN_TAB = 2030,
    CMD_BOOKMARK_PAGE = 2031,
    CMD_TOGGLE_SIDEBAR_FOLD = 2032,
    CMD_TOGGLE_LAYOUT = 2033,
    CMD_READER = 2034,
    CMD_PIP = 2035,
    CMD_HIDE_ELEMENT = 2036,
    CMD_MANAGE_HIDDEN = 2037,
    CMD_SETTINGS = 2038,
    CMD_HISTORY = 2039,
    CMD_BOOKMARKS = 2040,
    CMD_DOWNLOADS = 2041,
    CMD_PASSWORDS = 2042,
    CMD_IMPORT = 2043,
    CMD_ARCHIVE = 2044,
    CMD_DUPLICATE_TAB = 2045,
    CMD_COPY_URL = 2046,
    CMD_PASTE_GO = 2047,
    CMD_SPLIT_TOGGLE = 2048,
    CMD_FULLSCREEN = 2049,
    CMD_DEVTOOLS = 2050,
    CMD_QUICK_SWITCHER = 2051,
    CMD_PIN_ACTIVE = 2054,
    CMD_MUTE_ACTIVE = 2055,
    CMD_TOGGLE_SHIELD_SITE = 2056,
    CMD_ZOOM_IN = 2057,
    CMD_ZOOM_OUT = 2058,
    CMD_ZOOM_RESET = 2059,
    CMD_TOGGLE_DUSK = 2060,
    CMD_TOGGLE_BM_BAR = 2061,
    CMD_CAPTURE_SCREENSHOT = 2062,
    CMD_EXTENSIONS = 2063,
    CMD_PDF_PRINT = 2066,
    CMD_PDF_SAVE = 2067,
    CMD_NEW_GROUP = 2068,
    CMD_PROFILES_SETTINGS = 2069,
    // Popup-only dynamic command ranges
    CMD_POPUP_TAB_PIN = 3100,
    CMD_POPUP_TAB_DUP = 3101,
    CMD_POPUP_TAB_SPLIT = 3102,
    CMD_POPUP_TAB_MUTE = 3103,
    CMD_POPUP_TAB_CLOSE = 3104,
    CMD_POPUP_TAB_CLOSE_OTHERS = 3105,
    CMD_POPUP_TAB_NEW_GROUP = 3106,
    CMD_POPUP_TAB_UNGROUP = 3107,
    CMD_POPUP_TAB_ASSIGN_GROUP_BASE = 3200, // ..3299
    CMD_POPUP_GRP_NEW_TAB = 3300,
    CMD_POPUP_GRP_RENAME = 3301,
    CMD_POPUP_GRP_UNGROUP = 3302,
    CMD_POPUP_GRP_CLOSE = 3303,
    CMD_POPUP_GRP_COLOUR_BASE = 3310, // ..3315
    CMD_POPUP_PROFILE_BASE = 3400,    // ..3499
    // Page context menu (WebView2 ContextMenuRequested)
    CMD_PAGE_BACK = 3500,
    CMD_PAGE_FWD = 3501,
    CMD_PAGE_RELOAD = 3502,
    CMD_PAGE_SAVE = 3503,
    CMD_PAGE_PRINT = 3504,
    CMD_PAGE_SEARCH_SELECTION = 3505,
    CMD_PAGE_COPY_LINK = 3506,
    CMD_PAGE_OPEN_LINK_NEW = 3507,
    CMD_PAGE_OPEN_LINK_PRIVATE = 3508,
    CMD_PAGE_COPY_LINK_TEXT = 3509,
    CMD_PAGE_COPY_IMAGE = 3510,
    CMD_PAGE_OPEN_IMAGE_NEW = 3511,
    CMD_PAGE_COPY_IMAGE_URL = 3512,
    CMD_PAGE_SAVE_IMAGE = 3513,
    CMD_PAGE_COPY_SELECTION = 3514,
    CMD_PAGE_PASTE_GO = 3515,
    CMD_PAGE_INSPECT = 3516,
    CMD_PAGE_FULLSCREEN = 3517,
};

namespace search::keys {
struct Binding { UINT command; const wchar_t* name; const wchar_t* original; };
inline constexpr Binding bindings[] = {
    {CMD_NEW_TAB, L"New tab", L"Ctrl+T"},
    {CMD_NEW_PRIVATE, L"Private tab", L"Ctrl+Shift+N"},
    {CMD_CLOSE_TAB, L"Close tab", L"Ctrl+W"},
    {CMD_REOPEN_TAB, L"Reopen closed tab", L"Ctrl+Shift+T"},
    {CMD_DUPLICATE_TAB, L"Duplicate tab", L"Ctrl+D"},
    {CMD_NEXT_TAB, L"Next tab", L"Ctrl+Tab"},
    {CMD_PREV_TAB, L"Previous tab", L"Ctrl+Shift+Tab"},
    {CMD_FOCUS_ADDR, L"Address bar", L"Ctrl+L"},
    {CMD_QUICK_SWITCHER, L"Quick switcher", L"Ctrl+K"},
    {CMD_FIND, L"Find in page", L"Ctrl+F"},
    {CMD_RELOAD, L"Reload", L"Ctrl+R"},
    {CMD_BACK, L"Go back", L"Alt+Left"},
    {CMD_FWD, L"Go forward", L"Alt+Right"},
    {CMD_SETTINGS, L"Settings", L"Ctrl+,"},
    {CMD_HISTORY, L"History", L"Ctrl+Y"},
    {CMD_HISTORY, L"History (alternate)", L"Ctrl+H"},
    {CMD_DOWNLOADS, L"Downloads", L"Ctrl+Shift+J"},
    {CMD_PASSWORDS, L"Passwords", L"Ctrl+Alt+L"},
    {CMD_BOOKMARK_PAGE, L"Bookmark this page", L"Ctrl+Shift+B"},
    {CMD_TOGGLE_LAYOUT, L"Switch tab layout", L"Ctrl+Shift+S"},
    {CMD_TOGGLE_SIDEBAR_FOLD, L"Fold sidebar", L"Ctrl+B"},
    {CMD_SPLIT_TOGGLE, L"Split view", L"Ctrl+Alt+N"},
    {CMD_MUTE_ACTIVE, L"Mute tab", L"Ctrl+M"},
    {CMD_READER, L"Reading mode", L"Ctrl+Shift+R"},
    {CMD_PIP, L"Picture in picture", L"Ctrl+Shift+P"},
    {CMD_HIDE_ELEMENT, L"Hide element", L"Ctrl+Shift+H"},
    {CMD_MANAGE_HIDDEN, L"Manage hidden elements", L"Ctrl+Shift+U"},
    {CMD_CAPTURE_SCREENSHOT, L"Capture screenshot", L"Ctrl+Shift+X"},
    {CMD_COPY_URL, L"Copy address", L"Ctrl+Shift+C"},
    {CMD_PASTE_GO, L"Paste and go", L"Ctrl+Shift+V"},
    {CMD_ZOOM_IN, L"Zoom in", L"Ctrl++"},
    {CMD_ZOOM_OUT, L"Zoom out", L"Ctrl+-"},
    {CMD_ZOOM_RESET, L"Reset zoom", L"Ctrl+0"},
    {CMD_FULLSCREEN, L"Fullscreen", L"F11"},
    {CMD_DEVTOOLS, L"Developer tools", L"F12"},
};

// Only browser commands can be assigned. Do not trap plain typing, AltGr,
// clipboard/editing keys, Windows shortcuts or the Ctrl+1..9 tab selector.
inline const std::map<UINT, std::wstring>& choices() {
    static const auto options = [] {
        std::map<UINT, std::wstring> result;
        constexpr UINT ctrl = 256, shift = 512, alt = 1024;
        for (UINT k = 'A'; k <= 'Z'; ++k) {
            if (std::wstring_view(L"ACVXSZ").find((wchar_t)k) == std::wstring_view::npos)
                result[ctrl | k] = std::wstring(L"Ctrl+") + (wchar_t)k;
            result[ctrl | shift | k] = std::wstring(L"Ctrl+Shift+") + (wchar_t)k;
        }
        for (unsigned n = 2; n <= 12; ++n) result[VK_F1 + n - 1] = L"F" + std::to_wstring(n);
        result[ctrl | VK_TAB] = L"Ctrl+Tab";
        result[ctrl | shift | VK_TAB] = L"Ctrl+Shift+Tab";
        result[ctrl | VK_OEM_COMMA] = L"Ctrl+,";
        result[ctrl | VK_OEM_PLUS] = L"Ctrl++";
        result[ctrl | VK_OEM_MINUS] = L"Ctrl+-";
        result[ctrl | '0'] = L"Ctrl+0";
        result[ctrl | alt | 'L'] = L"Ctrl+Alt+L";
        result[ctrl | alt | 'N'] = L"Ctrl+Alt+N";
        result[alt | VK_LEFT] = L"Alt+Left";
        result[alt | VK_RIGHT] = L"Alt+Right";
        return result;
    }();
    return options;
}

using Overrides = std::map<std::wstring, std::wstring>;
inline const wchar_t* label(const Overrides& edits, const wchar_t* original) {
    const auto it = edits.find(original);
    return it == edits.end() ? original : it->second.c_str();
}

inline bool valid(const Overrides& edits) {
    std::set<std::wstring> assigned;
    size_t recognized = 0;
    for (const auto& b : bindings) {
        const auto it = edits.find(b.original);
        if (it != edits.end()) {
            ++recognized;
            bool known = false;
            for (const auto& [code, name] : choices()) if (name == it->second) { known = true; break; }
            if (!known) return false;
        }
        if (!assigned.insert(label(edits, b.original)).second) return false;
    }
    return recognized == edits.size();
}

inline UINT command(const Overrides& edits, UINT vk, bool ctrl, bool shift, bool alt) {
    if (vk > 255 || (!ctrl && !alt && (vk < VK_F2 || vk > VK_F12))) return 0;
    if (ctrl && !alt && vk == VK_OEM_PLUS) shift = false;
    if (vk == VK_ADD && ctrl) vk = VK_OEM_PLUS;
    if (vk == VK_SUBTRACT && ctrl) vk = VK_OEM_MINUS;
    const auto it = choices().find(vk | (ctrl ? 256 : 0) | (shift ? 512 : 0) | (alt ? 1024 : 0));
    if (it == choices().end()) return 0;
    for (const auto& b : bindings)
        if (it->second == label(edits, b.original)) return b.command;
    return 0;
}
} // namespace search::keys
