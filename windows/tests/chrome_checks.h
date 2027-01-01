// Linked only into the isolated --blank-bench build. No OS input injection,
// microphone access, browser navigation or personal profile reads.
static void RunChromeChecks() {
    using H = search_chrome::HitKind;
    g_testInput = true;
    auto result = search::Json::makeObj();
    auto check = [&](const char* name, bool ok) {
        result.obj[name] = search::Json::makeBool(ok);
    };
    auto point = [](D2D1_RECT_F r) {
        return MAKELPARAM(Px((r.left+r.right)/2), Px((r.top+r.bottom)/2));
    };
    auto click = [&](bool center) {
        UpdateWindow(g_hwnd);
        auto l = g_renderer.lastLayout();
        auto p = point(center ? l.homeBox : l.addrPillRect);
        SendMessageW(g_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, p);
        SendMessageW(g_hwnd, WM_LBUTTONUP, 0, p);
        UpdateWindow(g_hwnd);
        RECT actual{};
        GetWindowRect(g_addrEdit, &actual);
        MapWindowPoints(nullptr,g_hwnd,(POINT*)&actual,2);
        RECT expected = DipToPxRect(center ? l.homeEdit : l.addrEditRect);
        return g_addrEditing && center == g_centerEditing && IsWindowVisible(g_addrEdit) && EqualRect(&expected,&actual);
    };
    auto type = [&](const std::wstring& text) {
        for (auto c : text) SendMessageW(g_addrEdit,WM_CHAR,c,0);
        UpdateSuggestionsFromEdit();
        RECT r{};
        GetWindowRect(overlay::g_sug.d2d.hwnd,&r);
        MapWindowPoints(nullptr,g_hwnd,(POINT*)&r,2);
        return overlay::g_sug.visible && r.left == Px(g_suggestionAnchor.left) &&
               (r.top >= Px(g_suggestionAnchor.bottom) || r.bottom <= Px(g_suggestionAnchor.top));
    };
    auto text = [] {
        wchar_t val[128]{};
        GetWindowTextW(g_addrEdit,val,128);
        return std::wstring(val);
    };
    auto hover = [&](H kind, const wchar_t* expected) {
        UpdateWindow(g_hwnd);
        for (const auto& hit : g_renderer.hits()) if (hit.kind == kind) {
            auto p = point(hit.rc);
            SendMessageW(g_hwnd,WM_MOUSEMOVE,0,p);
            UpdateWindow(g_hwnd);
            SendMessageW(g_hwnd,WM_TIMER,kTimerHover,0);
            UpdateWindow(overlay::hint.hwnd);
            bool shown = IsWindowVisible(overlay::hint.hwnd) && !overlay::hintRows.empty() &&
                         overlay::hintRows.front().starts_with(expected);
            SendMessageW(g_hwnd,WM_MOUSELEAVE,0,0);
            return shown && !IsWindowVisible(overlay::hint.hwnd);
        }
        return false;
    };
    g_prefs.columnWidth = 120;
    g_prefs.homeTheme = L"ocean";
    g_prefs.homeLinks = {{L"Example",L"https://example.com/"}};
    SyncChromeAndLayout();
    check("center",click(true));
    check("centerSuggestions",type(L"center draft"));
    check("address",click(false) && text().empty() && !overlay::g_sug.visible);
    check("addressSuggestions",type(L"other draft"));
    check("centerRestored",click(true) && text()==L"center draft");
    check("addressRestored",click(false) && text()==L"other draft");
    SendMessageW(g_addrEdit,WM_KEYDOWN,VK_ESCAPE,0);
    check("escape",ActiveTab()->addressDraft.empty() && ActiveTab()->centerDraft==L"center draft");
    check("downloads",hover(H::FootDownloads,L"Recent downloads"));
    if (!g_prefs.sidebar) check("camera",hover(H::ScreenshotBtn,L"Capture screenshot"));
    search::DownloadEntry entry;
    entry.fileName = L"example.txt"; entry.id = 12; entry.state = L"completed";
    g_fallbackDownloads.push_back(entry);
    TrackRecent(12,true);
    check("privateExcluded",overlay::RecentRows().back().find(L"example.txt")==std::wstring::npos);
    TrackRecent(12,false);
    check("recent",overlay::RecentRows().back().ends_with(L"example.txt"));
    g_fallbackDownloads.clear();
    g_recentOwners.clear();
    POINT menu{Px(340), Px(36)};
    ClientToScreen(g_hwnd,&menu);
    ShowBrowserMenu(menu);
    UpdateWindow(overlay::g_pop.d2d.hwnd);
    bool icons = overlay::g_pop.visible && overlay::g_pop.d2d.iconFont && !overlay::g_pop.items.empty();
    for (const auto& row : overlay::g_pop.items)
        if (!row.separator && !overlay::MenuGlyph(row.cmdId)) icons = false;
    check("menuIcons",icons);
    if (icons) CaptureBlankShell(overlay::g_pop.d2d.hwnd, L".menu.bmp");
    HidePopupOverlay();
    check("editAfterBlur",click(true) && text()==L"center draft");
    HideSuggestOverlay();
    g_testInput = false;
    g_benchScriptResult = result.dump();
}
