// Search for Windows — Phase 0 S1 prototype (C++20 / Win32 / WebView2).
// Minimal browser shell: tabs (normal + private), address bar, navigation,
// downloads, popups, permissions, native find, error reporting, and a
// --bench automation mode used by the Phase 0 compatibility harness.
// Deliberately one file for the spike; production code splits per module.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj_core.h>
#include <wrl/client.h>
#include <WebView2.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shlwapi.lib")

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

static std::chrono::steady_clock::time_point g_t0;
static double MsSinceStart() {
    return std::chrono::duration<double, std::milli>(
               std::chrono::steady_clock::now() - g_t0)
        .count();
}
static void Log(const char* tag, const std::string& msg) {
    std::fprintf(stderr, "[%8.1f ms] %-12s %s\n", MsSinceStart(), tag,
                 msg.c_str());
    std::fflush(stderr);
}
static std::wstring ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n);
    return out;
}
static std::string ToUtf8(const std::wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n, nullptr, nullptr);
    return out;
}

// ------------------------------------------------------------------ Tab
struct Tab {
    int id = 0;
    bool isPrivate = false;
    bool started = false;       // controller created
    bool loading = false;
    std::wstring url;
    std::wstring title;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> webview;
};

static HWND g_hwnd = nullptr;
static HWND g_addrEdit = nullptr;
static HWND g_btnBack = nullptr, g_btnFwd = nullptr, g_btnReload = nullptr;
static HWND g_status = nullptr;
static HWND g_findBar = nullptr, g_findEdit = nullptr, g_findStatus = nullptr;
static std::vector<std::unique_ptr<Tab>> g_tabs;
static std::vector<HWND> g_tabBtns;
static int g_active = -1;
static int g_nextId = 1;
static ComPtr<ICoreWebView2Environment> g_env;
static bool g_envReady = false;

// Bench mode state
static bool g_bench = false;
static std::wstring g_benchUrl;
static std::string g_benchOutPrefix;  // out.json path; png = prefix.png
static bool g_benchPrivate = false;
static bool g_benchDone = false;
static std::string g_benchScriptResult;
static ULONGLONG g_benchDeadlineTick = 0;

static const int kToolbarH = 36;
static const int kTabH = 32;
static const int kStatusH = 22;
static const int kFindH = 32;

static void SetStatus(const std::wstring& s) {
    if (g_status) SetWindowTextW(g_status, s.c_str());
}
static RECT WebBounds() {
    RECT rc{};
    GetClientRect(g_hwnd, &rc);
    int top = kTabH + kToolbarH + (g_findBar && IsWindowVisible(g_findBar) ? kFindH : 0);
    RECT out{0, top, rc.right, rc.bottom - kStatusH};
    return out;
}
static void Layout() {
    if (!g_hwnd) return;
    RECT rc{};
    GetClientRect(g_hwnd, &rc);
    // Tab strip buttons
    int stripW = rc.right - 190;
    int n = (int)g_tabBtns.size();
    int tw = n > 0 ? (stripW / n) : 120;
    if (tw < 80) tw = 80;
    if (tw > 200) tw = 200;
    for (int i = 0; i < n; ++i) {
        SetWindowPos(g_tabBtns[i], nullptr, i * tw, 0, tw - 2, kTabH - 2,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
    SetWindowPos(g_addrEdit, nullptr, 150, kTabH + 4, rc.right - 200, 26,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(g_btnBack, nullptr, 8, kTabH + 4, 34, 28, SWP_NOZORDER);
    SetWindowPos(g_btnFwd, nullptr, 46, kTabH + 4, 34, 28, SWP_NOZORDER);
    SetWindowPos(g_btnReload, nullptr, 84, kTabH + 4, 34, 28, SWP_NOZORDER);
    SetWindowPos(g_btnReload, nullptr, 84, kTabH + 4, 34, 28, SWP_NOZORDER);
    if (HWND plus = GetDlgItem(g_hwnd, 2020))
        SetWindowPos(plus, nullptr, rc.right - 196, 2, 30, 28, SWP_NOZORDER);
    if (HWND priv = GetDlgItem(g_hwnd, 2021))
        SetWindowPos(priv, nullptr, rc.right - 162, 2, 70, 28, SWP_NOZORDER);
    if (g_status) SetWindowPos(g_status, nullptr, 0, rc.bottom - kStatusH, rc.right, kStatusH, SWP_NOZORDER);
    if (g_findBar && IsWindowVisible(g_findBar)) {
        SetWindowPos(g_findBar, nullptr, 0, kTabH + kToolbarH, rc.right, kFindH, SWP_NOZORDER);
    }
    if (g_active >= 0 && g_tabs[g_active] && g_tabs[g_active]->controller) {
        RECT b = WebBounds();
        g_tabs[g_active]->controller->put_Bounds(b);
    }
}

static void RefreshTabStrip();
static void SelectTab(int idx);
static void NavigateActive(const std::wstring& url);
static int CreateTab(bool isPrivate, const std::wstring& url);
static void CloseTab(int idx);
static void DoFind(bool next);

static std::wstring NormalizeUrl(std::wstring s) {
    // Trim whitespace.
    while (!s.empty() && (s.front() == L' ' || s.front() == L'\t')) s.erase(s.begin());
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t' || s.back() == L'\r')) s.pop_back();
    if (s.empty()) return L"about:blank";
    auto hasScheme = s.rfind(L"://", std::string::npos) != std::wstring::npos;
    bool looksHost = s.find(L'.') != std::wstring::npos && s.find(L' ') == std::wstring::npos &&
                     s.find(L'\t') == std::wstring::npos;
    if (!hasScheme && looksHost) return L"https://" + s;
    if (!hasScheme) {
        // Search query.
        std::wstring q;
        for (wchar_t c : s) {
            if (c == L' ') q += L"+";
            else q += c;
        }
        return L"https://www.google.com/search?q=" + q;
    }
    return s;
}

static void UpdateNavButtons(Tab* t) {
    BOOL back = FALSE, fwd = FALSE;
    if (t && t->webview) {
        t->webview->get_CanGoBack(&back);
        t->webview->get_CanGoForward(&fwd);
    }
    EnableWindow(g_btnBack, back);
    EnableWindow(g_btnFwd, fwd);
    SetWindowTextW(g_btnReload, t && t->loading ? L"Stop" : L"Load");
}

static void BenchFinish(int exitCode);

static void OnNavCompleted(Tab* t, ICoreWebView2NavigationCompletedEventArgs* args) {
    BOOL ok = FALSE;
    args->get_IsSuccess(&ok);
    COREWEBVIEW2_WEB_ERROR_STATUS err = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
    if (!ok) args->get_WebErrorStatus(&err);
    t->loading = false;
    PWSTR uri = nullptr;
    args->get_Uri(&uri);
    if (uri) { t->url = uri; CoTaskMemFree(uri); }
    Log("nav", std::string(ok ? "complete OK " : "complete FAIL err=") +
                   std::to_string((int)err) + " url=" + ToUtf8(t->url));
    if (t == g_tabs[g_active].get()) {
        if (g_addrEdit && !g_bench) SetWindowTextW(g_addrEdit, t->url.c_str());
        UpdateNavButtons(t);
        SetStatus(ok ? t->url : (L"Failed to load (error " + std::to_wstring((int)err) + L")"));
    }
    // Title via script (portable across SDK surface variations).
    if (t->webview) {
        t->webview->ExecuteScript(L"document.title",
            Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
                [t](HRESULT, LPCWSTR result) -> HRESULT {
                    if (result && t == g_tabs[g_active].get()) {
                        // result is a JSON string; strip quotes naively.
                        std::wstring r = result;
                        if (r.size() >= 2 && r.front() == L'"' && r.back() == L'"')
                            r = r.substr(1, r.size() - 2);
                        t->title = r;
                        RefreshTabStrip();
                    }
                    return S_OK;
                }).Get());
    }
    if (g_bench && t == g_tabs[g_active].get()) {
        // Gather compatibility snapshot, then screenshot, then exit.
        static const wchar_t* kProbe =
            L"(()=>{const o={href:location.href,title:document.title,"
            L"ua:navigator.userAgent,ready:document.readyState,"
            L"text:(document.body?document.body.innerText.slice(0,6000):''),"
            L"hasVideo:!!document.querySelector('video'),"
            L"gl:(()=>{try{const c=document.createElement('canvas');const g=c.getContext('webgl2')||c.getContext('webgl');if(!g)return 'none';"
            L"const d=g.getExtension('WEBGL_debug_renderer_info');return d?g.getParameter(d.UNMASKED_RENDERER_WEBGL):'no-debug-ext'}catch(e){return 'err:'+e.message}})(),"
            L"win:(()=>{try{return !!window.chrome}catch(e){return false}})()};return JSON.stringify(o)})()";
        if (t->webview) {
            t->webview->ExecuteScript(kProbe,
                Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
                    [ok](HRESULT hr, LPCWSTR result) -> HRESULT {
                        g_benchScriptResult = result ? ToUtf8(result) : "";
                        Log("bench", std::string("probe hr=") + std::to_string((long)hr) +
                                         " bytes=" + std::to_string(g_benchScriptResult.size()));
                        // Screenshot next.
                        Tab* at = g_active >= 0 ? g_tabs[g_active].get() : nullptr;
                        if (at && at->controller) {
                            ComPtr<IStream> stream;
                            CreateStreamOnHGlobal(nullptr, TRUE, stream.GetAddressOf());
                            at->controller->CapturePreviewAsync(
                                COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, stream.Get(),
                                Callback<ICoreWebView2CapturePreviewCompletedHandler>(
                                    [stream](HRESULT) -> HRESULT {
                                        std::string png = g_benchOutPrefix;
                                        auto pos = png.rfind(".json");
                                        if (pos != std::string::npos) png.replace(pos, 5, ".png");
                                        if (stream) {
                                            LARGE_INTEGER zero{};
                                            stream->Seek(zero, STREAM_SEEK_SET, nullptr);
                                            std::FILE* f = std::fopen(png.c_str(), "wb");
                                            if (f) {
                                                char buf[16384];
                                                ULONG read = 0;
                                                while (stream->Read(buf, sizeof(buf), &read) == S_OK && read > 0)
                                                    std::fwrite(buf, 1, read, f);
                                                std::fclose(f);
                                            }
                                        }
                                        BenchFinish(ok ? 0 : 2);
                                        return S_OK;
                                    }).Get());
                        } else {
                            BenchFinish(3);
                        }
                        return S_OK;
                    }).Get());
        } else {
            BenchFinish(3);
        }
    }
}

static void AttachHandlers(Tab* t) {
    auto* wv = t->webview.Get();
    wv->add_NavigationStarting(
        Callback<ICoreWebView2NavigationStartingEventHandler>(
            [t](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                PWSTR uri = nullptr;
                args->get_Uri(&uri);
                if (uri) { t->url = uri; CoTaskMemFree(uri); }
                t->loading = true;
                Log("nav", "starting url=" + ToUtf8(t->url));
                if (t == g_tabs[g_active].get()) UpdateNavButtons(t);
                return S_OK;
            }).Get());
    wv->add_NavigationCompleted(
        Callback<ICoreWebView2NavigationCompletedEventHandler>(
            [t](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
                OnNavCompleted(t, args);
                return S_OK;
            }).Get());
    wv->add_SourceChanged(
        Callback<ICoreWebView2SourceChangedEventHandler>(
            [t](ICoreWebView2*, ICoreWebView2SourceChangedEventArgs*) -> HRESULT {
                PWSTR src = nullptr;
                t->webview->get_Source(&src);
                if (src) {
                    t->url = src;
                    CoTaskMemFree(src);
                    if (t == g_tabs[g_active].get() && g_addrEdit && !g_bench)
                        SetWindowTextW(g_addrEdit, t->url.c_str());
                }
                return S_OK;
            }).Get());
    wv->add_NewWindowRequested(
        Callback<ICoreWebView2NewWindowRequestedEventHandler>(
            [t](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
                BOOL userInit = FALSE;
                args->get_IsUserInitiated(&userInit);
                PWSTR uri = nullptr;
                args->get_Uri(&uri);
                std::wstring target = uri ? uri : L"about:blank";
                if (uri) CoTaskMemFree(uri);
                Log("popup", std::string("userInitiated=") + (userInit ? "1" : "0") +
                                 " uri=" + ToUtf8(target));
                args->put_Handled(TRUE);
                if (!target.empty()) CreateTab(t->isPrivate, target);
                return S_OK;
            }).Get());
    wv->add_DownloadStarting(
        Callback<ICoreWebView2DownloadStartingEventHandler>(
            [](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* args) -> HRESULT {
                ComPtr<ICoreWebView2DownloadOperation> op;
                args->get_DownloadOperation(&op);
                PWSTR suggested = nullptr;
                if (op) op->get_ResultFilePath(&suggested);
                PWSTR path = nullptr;
                SHGetKnownFolderPath(FOLDERID_Downloads, KF_FLAG_CREATE, nullptr, &path);
                std::wstring dir = path ? path : L".";
                if (path) CoTaskMemFree(path);
                std::wstring name = suggested ? suggested : L"download";
                if (suggested) CoTaskMemFree(suggested);
                std::wstring full = dir + L"\\" + name;
                if (op) op->put_ResultFilePath(full.c_str());
                args->put_Handled(FALSE);
                SetStatus(L"Downloading " + name);
                Log("download", ToUtf8(full));
                return S_OK;
            }).Get());
    wv->add_PermissionRequested(
        Callback<ICoreWebView2PermissionRequestedEventHandler>(
            [](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* args) -> HRESULT {
                COREWEBVIEW2_PERMISSION_KIND kind = COREWEBVIEW2_PERMISSION_KIND_UNKNOWN_PERMISSION;
                args->get_PermissionKind(&kind);
                // Allow clipboard (needed by web apps); deny sensitive sensors.
                bool deny = kind == COREWEBVIEW2_PERMISSION_KIND_MICROPHONE ||
                            kind == COREWEBVIEW2_PERMISSION_KIND_CAMERA ||
                            kind == COREWEBVIEW2_PERMISSION_KIND_GEOLOCATION ||
                            kind == COREWEBVIEW2_PERMISSION_KIND_NOTIFICATIONS;
                args->put_State(deny ? COREWEBVIEW2_PERMISSION_STATE_DENY
                                     : COREWEBVIEW2_PERMISSION_STATE_ALLOW);
                args->put_Handled(TRUE);
                Log("permission", "kind=" + std::to_string((int)kind) +
                                      (deny ? " DENY" : " ALLOW"));
                return S_OK;
            }).Get());
    // Host accelerators (before page JS): Ctrl+T/W/L/R/F, Ctrl+Shift+N, Alt+arrows.
    t->controller->add_AcceleratorKeyPressed(
        Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(
            [](ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* args) -> HRESULT {
                UINT vk = 0;
                args->get_VirtualKey(&vk);
                COREWEBVIEW2_KEY_EVENT_KIND kind = COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN;
                args->get_KeyEventKind(&kind);
                if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN) return S_OK;
                bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
                bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
                bool handled = true;
                if (ctrl && vk == 'T' && shift) CreateTab(true, L"about:blank");
                else if (ctrl && vk == 'T') CreateTab(false, L"about:blank");
                else if (ctrl && vk == 'W') {
                    if (g_active >= 0) CloseTab(g_active);
                } else if (ctrl && vk == 'L') { SetFocus(g_addrEdit); SendMessageW(g_addrEdit, EM_SETSEL, 0, -1); }
                else if (ctrl && vk == 'R') NavigateActive(L"reload:");
                else if (ctrl && vk == 'F') {
                    if (g_findBar) { ShowWindow(g_findBar, SW_SHOW); SetFocus(g_findEdit); Layout(); }
                } else if (vk == VK_LEFT && (GetAsyncKeyState(VK_MENU) & 0x8000)) NavigateActive(L"back:");
                else if (vk == VK_RIGHT && (GetAsyncKeyState(VK_MENU) & 0x8000)) NavigateActive(L"fwd:");
                else handled = false;
                if (handled) args->put_Handled(TRUE);
                return S_OK;
            }).Get());
}

static void EnsureTabWebView(Tab* t) {
    if (!g_envReady || !t || t->started) return;
    t->started = true;
    auto created = [t](HRESULT hr, ICoreWebView2Controller* controller) -> HRESULT {
        if (FAILED(hr) || !controller) {
            Log("env", std::string("controller create failed hr=") + std::to_string((long)hr));
            return hr;
        }
        t->controller = controller;
        controller->get_CoreWebView2(&t->webview);
        AttachHandlers(t);
        RECT b = WebBounds();
        controller->put_Bounds(b);
        controller->put_IsVisible(t == g_tabs[g_active].get());
        Log("env", std::string("controller ready private=") + (t->isPrivate ? "1" : "0") +
                       " tab=" + std::to_string(t->id));
        if (!t->url.empty() && t->url != L"about:blank")
            t->webview->Navigate(t->url.c_str());
        return S_OK;
    };
    if (t->isPrivate) {
        ComPtr<ICoreWebView2ControllerOptions> opts;
        HRESULT hr = g_env->CreateCoreWebView2ControllerOptions(&opts);
        if (SUCCEEDED(hr) && opts) {
            opts->put_IsInPrivateModeEnabled(TRUE);
            g_env->CreateCoreWebView2ControllerWithOptions(
                g_hwnd, opts.Get(),
                Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(created).Get());
        } else {
            Log("env", "private options failed, falling back to normal controller");
            g_env->CreateCoreWebView2Controller(
                g_hwnd,
                Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(created).Get());
        }
    } else {
        g_env->CreateCoreWebView2Controller(
            g_hwnd,
            Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(created).Get());
    }
}

static int CreateTab(bool isPrivate, const std::wstring& url) {
    auto t = std::make_unique<Tab>();
    t->id = g_nextId++;
    t->isPrivate = isPrivate;
    t->url = url.empty() ? L"about:blank" : url;
    t->title = isPrivate ? L"Private tab" : L"New tab";
    g_tabs.push_back(std::move(t));
    int idx = (int)g_tabs.size() - 1;
    HWND btn = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                               0, 0, 100, kTabH, g_hwnd, (HMENU)(INT_PTR)(1000 + idx),
                               GetModuleHandleW(nullptr), nullptr);
    g_tabBtns.push_back(btn);
    EnsureTabWebView(g_tabs[idx].get());
    SelectTab(idx);
    RefreshTabStrip();
    return idx;
}

static void CloseTab(int idx) {
    if (idx < 0 || idx >= (int)g_tabs.size()) return;
    if (g_tabs[idx]->controller) g_tabs[idx]->controller->Close();
    DestroyWindow(g_tabBtns[idx]);
    g_tabs.erase(g_tabs.begin() + idx);
    g_tabBtns.erase(g_tabBtns.begin() + idx);
    if (g_tabs.empty()) {
        CreateTab(false, L"about:blank");
        return;
    }
    if (g_active >= (int)g_tabs.size()) g_active = (int)g_tabs.size() - 1;
    SelectTab(g_active);
    RefreshTabStrip();
}

static void SelectTab(int idx) {
    if (idx < 0 || idx >= (int)g_tabs.size()) return;
    if (g_active >= 0 && g_tabs[g_active] && g_tabs[g_active]->controller &&
        g_active != idx)
        g_tabs[g_active]->controller->put_IsVisible(FALSE);
    g_active = idx;
    Tab* t = g_tabs[idx].get();
    EnsureTabWebView(t);
    if (t->controller) {
        t->controller->put_IsVisible(TRUE);
        t->controller->put_Bounds(WebBounds());
    }
    if (g_addrEdit && !g_bench) SetWindowTextW(g_addrEdit, t->url.c_str());
    UpdateNavButtons(t);
    SetStatus(t->url);
    RefreshTabStrip();
}

static void NavigateActive(const std::wstring& raw) {
    if (g_active < 0) return;
    Tab* t = g_tabs[g_active].get();
    EnsureTabWebView(t);
    if (!t->webview) return;
    if (raw == L"reload:") { t->webview->Reload(); return; }
    if (raw == L"back:") { t->webview->GoBack(); return; }
    if (raw == L"fwd:") { t->webview->GoForward(); return; }
    std::wstring url = NormalizeUrl(raw);
    t->url = url;
    t->webview->Navigate(url.c_str());
}

static void RefreshTabStrip() {
    for (size_t i = 0; i < g_tabBtns.size(); ++i) {
        std::wstring label;
        if (i < g_tabs.size()) {
            label = g_tabs[i]->title.empty() ? g_tabs[i]->url : g_tabs[i]->title;
            if (g_tabs[i]->isPrivate) label = L"[Private] " + label;
        }
        SetWindowTextW(g_tabBtns[i], label.c_str());
    }
    InvalidateRect(g_hwnd, nullptr, TRUE);
    Layout();
}

static void DoFind(bool next) {
    if (g_active < 0 || !g_tabs[g_active]->webview || !g_findEdit) return;
    wchar_t buf[512]{};
    GetWindowTextW(g_findEdit, buf, 512);
    Tab* t = g_tabs[g_active].get();
    ComPtr<ICoreWebView2_28> findHost;
    if (SUCCEEDED(t->webview.As(&findHost)) && findHost) {
        ComPtr<ICoreWebView2Find> find;
        if (SUCCEEDED(findHost->get_Find(&find)) && find) {
            if ((int)buf[0] == 0) { find->Stop(); return; }
            HRESULT hr = next ? find->FindNext(buf, nullptr) : find->Start(buf, nullptr);
            SetStatus(SUCCEEDED(hr) ? L"Find: native API" : L"Find: native Start failed");
            return;
        }
    }
    // Fallback: window.find (prototype only; production uses native API).
    std::wstring js = L"window.find('" + std::wstring(buf) + L"')";
    t->webview->ExecuteScript(js.c_str(), nullptr);
}

static void BenchFinish(int code) {
    if (g_benchDone) return;
    g_benchDone = true;
    if (!g_benchOutPrefix.empty()) {
        std::FILE* f = std::fopen(g_benchOutPrefix.c_str(), "wb");
        if (f) {
            std::string js = g_benchScriptResult;
            // ExecuteScript result is a JSON string literal; embed as-is.
            std::string doc = "{\"exit\":" + std::to_string(code) +
                              ",\"elapsedMs\":" + std::to_string((long long)MsSinceStart()) +
                              ",\"probe\":" + (js.empty() ? std::string("null") : js) + "}";
            std::fwrite(doc.data(), 1, doc.size(), f);
            std::fclose(f);
        }
    }
    Log("bench", "finish code=" + std::to_string(code));
    PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    (void)code;
}

// Owner-draw tab buttons.
static void DrawTabButton(DRAWITEMSTRUCT* dis) {
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;
    int idx = (int)dis->CtlID - 1000;
    bool active = idx == g_active;
    HBRUSH bg = CreateSolidBrush(active ? RGB(255, 255, 255) : RGB(226, 228, 232));
    FillRect(hdc, &rc, bg);
    DeleteObject(bg);
    wchar_t buf[256]{};
    GetWindowTextW(dis->hwndItem, buf, 256);
    SetBkMode(hdc, TRANSPARENT);
    HFONT f = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    HFONT old = (HFONT)SelectObject(hdc, f);
    RECT tr = rc;
    tr.left += 8; tr.right -= 8;
    DrawTextW(hdc, buf, -1, &tr, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    SelectObject(hdc, old);
    if (active) {
        HPEN pen = CreatePen(PS_SOLID, 2, RGB(0, 95, 184));
        HGDIOBJ o = SelectObject(hdc, pen);
        MoveToEx(hdc, rc.left, rc.bottom - 2, nullptr);
        LineTo(hdc, rc.right, rc.bottom - 2);
        SelectObject(hdc, o);
        DeleteObject(pen);
    }
}

static WNDPROC g_origAddrProc = nullptr;
static WNDPROC g_origFindProc = nullptr;
static LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    WNDPROC orig = (hwnd == g_addrEdit) ? g_origAddrProc : g_origFindProc;
    if (msg == WM_CHAR && wp == VK_RETURN) {
        if (hwnd == g_addrEdit) {
            wchar_t buf[4096]{};
            GetWindowTextW(g_addrEdit, buf, 4096);
            NavigateActive(buf);
        } else {
            DoFind(true);
        }
        return 0;
    }
    return CallWindowProcW(orig, hwnd, msg, wp, lp);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES};
        InitCommonControlsEx(&icc);
        for (int i = 0; i < 3; ++i) {
            HWND b = CreateWindowExW(0, L"BUTTON", i == 0 ? L"Back" : i == 1 ? L"Fwd" : L"Load",
                                     WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                     0, 0, 40, 28, hwnd, (HMENU)(INT_PTR)(2000 + i),
                                     GetModuleHandleW(nullptr), nullptr);
            if (i == 0) g_btnBack = b; else if (i == 1) g_btnFwd = b; else g_btnReload = b;
        }
        g_addrEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                     0, 0, 400, 26, hwnd, (HMENU)(INT_PTR)2010,
                                     GetModuleHandleW(nullptr), nullptr);
        HWND plus = CreateWindowExW(0, L"BUTTON", L"+", WS_CHILD | WS_VISIBLE,
                                    0, 0, 30, 28, hwnd, (HMENU)(INT_PTR)2020,
                                    GetModuleHandleW(nullptr), nullptr);
        (void)plus;
        HWND priv = CreateWindowExW(0, L"BUTTON", L"Private", WS_CHILD | WS_VISIBLE,
                                    0, 0, 70, 28, hwnd, (HMENU)(INT_PTR)2021,
                                    GetModuleHandleW(nullptr), nullptr);
        (void)priv;
        g_status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT,
                                   0, 0, 800, kStatusH, hwnd, (HMENU)(INT_PTR)2030,
                                   GetModuleHandleW(nullptr), nullptr);
        g_findBar = CreateWindowExW(0, L"STATIC", L"", WS_CHILD,
                                    0, 0, 800, kFindH, hwnd, (HMENU)(INT_PTR)2040,
                                    GetModuleHandleW(nullptr), nullptr);
        g_findEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                     WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                     8, 4, 260, 24, g_findBar, (HMENU)(INT_PTR)2041,
                                     GetModuleHandleW(nullptr), nullptr);
        HWND fNext = CreateWindowExW(0, L"BUTTON", L"Next", WS_CHILD | WS_VISIBLE,
                                     276, 3, 60, 26, g_findBar, (HMENU)(INT_PTR)2042,
                                     GetModuleHandleW(nullptr), nullptr);
        (void)fNext;
        HWND fPrev = CreateWindowExW(0, L"BUTTON", L"Prev", WS_CHILD | WS_VISIBLE,
                                     340, 3, 60, 26, g_findBar, (HMENU)(INT_PTR)2043,
                                     GetModuleHandleW(nullptr), nullptr);
        (void)fPrev;
        HWND fClose = CreateWindowExW(0, L"BUTTON", L"Close", WS_CHILD | WS_VISIBLE,
                                      404, 3, 60, 26, g_findBar, (HMENU)(INT_PTR)2044,
                                      GetModuleHandleW(nullptr), nullptr);
        (void)fClose;
        g_findStatus = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
                                       472, 6, 300, 20, g_findBar, (HMENU)(INT_PTR)2045,
                                       GetModuleHandleW(nullptr), nullptr);
        (void)g_findStatus;
        g_origAddrProc = (WNDPROC)SetWindowLongPtrW(g_addrEdit, GWLP_WNDPROC, (LONG_PTR)EditProc);
        g_origFindProc = (WNDPROC)SetWindowLongPtrW(g_findEdit, GWLP_WNDPROC, (LONG_PTR)EditProc);
        Log("app", "window created");
        return 0;
    }
    case WM_SIZE:
        Layout();
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id >= 1000 && id < 2000) { SelectTab(id - 1000); return 0; }
        switch (id) {
        case 2000: NavigateActive(L"back:"); return 0;
        case 2001: NavigateActive(L"fwd:"); return 0;
        case 2002: {
            if (g_active >= 0 && g_tabs[g_active]->loading) g_tabs[g_active]->webview->Stop();
            else NavigateActive(L"reload:");
            return 0;
        }
        case 2010: {  // address edit: EN_CHANGE not used; Enter handled in WM_CHAR below via subclass-less check
            return 0;
        }
        case 2020: CreateTab(false, L"about:blank"); return 0;
        case 2021: CreateTab(true, L"about:blank"); return 0;
        case 2042: DoFind(true); return 0;
        case 2043: DoFind(false); return 0;
        case 2044:
            if (g_findBar) ShowWindow(g_findBar, SW_HIDE);
            Layout();
            if (g_active >= 0 && g_tabs[g_active]->webview) g_tabs[g_active]->webview->Stop();
            return 0;
        }
        break;
    }
    case WM_CHAR:
        if (GetFocus() == g_addrEdit && wp == VK_RETURN) {
            wchar_t buf[4096]{};
            GetWindowTextW(g_addrEdit, buf, 4096);
            NavigateActive(buf);
            return 0;
        }
        if (GetFocus() == g_findEdit && wp == VK_RETURN) { DoFind(true); return 0; }
        break;
    case WM_DRAWITEM:
        DrawTabButton((DRAWITEMSTRUCT*)lp);
        return TRUE;
    case WM_DESTROY: {
        for (auto& t : g_tabs) if (t->controller) t->controller->Close();
        PostQuitMessage(0);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static std::wstring UserDataDir() {
    wchar_t buf[MAX_PATH]{};
    if (SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, buf) == S_OK) {
        return std::wstring(buf) + L"\\SearchProto\\WebView2";
    }
    return L".\\UserData";
}

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, PWSTR cmdLine, int showCmd) {
    g_t0 = std::chrono::steady_clock::now();
    // Parse bench args: --bench <url> <out.json> [--private]
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        for (int i = 1; argv && i < argc; ++i) {
            if (wcscmp(argv[i], L"--bench") == 0 && i + 2 < argc) {
                g_bench = true;
                g_benchUrl = argv[i + 1];
                g_benchOutPrefix = ToUtf8(argv[i + 2]);
            } else if (wcscmp(argv[i], L"--private") == 0) {
                g_benchPrivate = true;
            }
        }
        if (argv) LocalFree(argv);
    }
    (void)cmdLine; (void)showCmd;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hinst;
    wc.lpszClassName = L"SearchProtoWindow";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassW(&wc);
    g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"Search (Windows prototype)",
                             WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                             1280, 820, nullptr, nullptr, hinst, nullptr);
    ShowWindow(g_hwnd, g_bench ? SW_SHOWNOACTIVATE : SW_SHOW);
    UpdateWindow(g_hwnd);
    Log("app", "window shown");

    std::wstring udf = UserDataDir();
    fs::create_directories(ToWide(ToUtf8(udf)));
    HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
        udf.c_str(), nullptr, nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
                if (FAILED(hr) || !env) {
                    Log("env", std::string("create env failed hr=") + std::to_string((long)hr));
                    if (g_bench) BenchFinish(4);
                    return hr;
                }
                g_env = env;
                g_envReady = true;
                Log("env", "environment ready");
                if (g_bench) {
                    CreateTab(g_benchPrivate, g_benchUrl);
                    g_benchDeadlineTick = GetTickCount64() + 30000;
                } else {
                    CreateTab(false, L"about:blank");
                }
                return S_OK;
            }).Get());
    if (FAILED(hr)) Log("env", std::string("CreateCoreWebView2Environment call failed hr=") + std::to_string((long)hr));

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (g_bench && !g_benchDone && g_benchDeadlineTick &&
            GetTickCount64() > g_benchDeadlineTick) {
            Log("bench", "timeout");
            BenchFinish(5);
        }
        if (!IsDialogMessageW(g_hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    CoUninitialize();
    return 0;
}
