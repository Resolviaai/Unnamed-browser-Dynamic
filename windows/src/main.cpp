// SAPPION for Windows — Production native C++20 / Direct2D / DirectWrite / WebView2 browser.
// Integrates: multi-profile shared WebView2 env, collapsible Tab Groups, fast segmented WinHTTP
// DownloadManager, adaptive 5-state TabLifecycleManager, profile-managed sign-in preferences,
// PSL-aware Shield + offline phishing/homograph guard, HTTPS-first without automatic downgrade,
// per-site PermissionStore, Chrome/MV3 ExtensionRegistry, nonce-gated element picker, smart
// autocomplete, live Quick Switcher, high-refresh FramePacer (0 idle timers), and floating D2D menus.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj_core.h>
#include <shlwapi.h>
#include <webauthn.h>
#include <psapi.h>
#include <sapi.h>
#include <winhttp.h>
#pragma comment(lib, "sapi.lib")
#include <tlhelp32.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <wrl/event.h>
#include <wrl/implements.h>
#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>

#include "design_tokens.h"
#include "window_bounds.h"
#include "prototype_core.h"
#include "../../shared/privacy.hpp"
#include "search_prefs.h"
#include "search_profiles.h"
#include "search_data.h"
#include "search_shield.h"
#include "search_permissions.h"
#include "search_vault.h"
#include "login_store.h"
#include "search_downloads.h"
#include "search_lifecycle.h"
#include "search_scripts.h"
#include "search_internal_pages.h"
#include "search_extensions.h"
#include "d2d_chrome.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "webauthn.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "runtimeobject.lib")

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

static std::chrono::steady_clock::time_point g_t0;
static double MsSinceStart() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - g_t0).count();
}

// ------------------------------------------------------------------ Constants
static constexpr wchar_t kHelloUrl[] = L"https://search-hello.test/index.html";
static constexpr wchar_t kInternalHostUrl[] = L"https://search.internal/index.html";
static constexpr wchar_t kAppVersion[] = L"2.0.0-win";
static constexpr wchar_t kSingleInstanceMutex[] = L"Local\\SearchBrowser.SingleInstance.v1";
static constexpr wchar_t kSingleInstancePipe[] = L"\\\\.\\pipe\\SearchBrowser.SingleInstance.v1";
static constexpr int64_t kFallbackDownloadIdBase = 1'000'000;

enum {
    kTimerBenchDeadline = 1,
    kTimerBenchHold = 2,
    kTimerToastClear = 3,
    kTimerSessionSave = 4,
    kTimerHover = 7,
    kTimerVoice = 8,
    kTimerLowerMemory = 9,
    kTimerPickerPoll = 5,
    kTimerLifecycleSweep = 6,
    kTimerAnim = 0x5E4C,
};

enum {
    WM_APP_BROWSER_CMD = WM_APP + 1,
    WM_APP_DOWNLOAD_TICK = WM_APP + 2,
    WM_APP_PIPE_URL = WM_APP + 3,
    WM_APP_INTERNAL_REFRESH = WM_APP + 4,
    WM_APP_EXT_LOADED = WM_APP + 5,
    WM_APP_CLEAR_PASSWORDS = WM_APP + 6,
    WM_APP_VOICE = WM_APP + 7,
    WM_APP_FAVICON = WM_APP + 8,
    WM_APP_BACKGROUND = WM_APP + 9,
};



// ------------------------------------------------------------------ Helpers
static fs::path AppDataDir() {
    PWSTR buf = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &buf)) && buf) {
        fs::path p = fs::path(buf) / L"Search";
        CoTaskMemFree(buf);
        return p;
    }
    return fs::current_path() / L"SearchData";
}

static fs::path DefaultDownloadsDir() {
    PWSTR buf = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &buf)) && buf) {
        fs::path p(buf);
        CoTaskMemFree(buf);
        return p;
    }
    wchar_t prof[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PROFILE, nullptr, 0, prof)))
        return fs::path(prof) / L"Downloads";
    return fs::current_path();
}

static fs::path DefaultScreenshotsDir() {
    PWSTR buf = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &buf)) && buf) {
        fs::path p = fs::path(buf) / L"SAPPION Screenshots";
        CoTaskMemFree(buf);
        return p;
    }
    return DefaultDownloadsDir() / L"SAPPION Screenshots";
}

static std::wstring TakeCoMemStr(PWSTR p) {
    if (!p) return {};
    std::wstring s(p);
    CoTaskMemFree(p);
    return s;
}

static bool IsPdfUrl(std::wstring_view url) {
    if (url.empty()) return false;
    auto end = url.find_first_of(L"?#");
    auto path = (end == std::wstring_view::npos) ? url : url.substr(0, end);
    if (path.size() < 4) return false;
    return search::EqualsIgnoreCaseAscii(path.substr(path.size() - 4), L".pdf");
}

static bool IsSafeOpenUrlScheme(std::wstring_view url) {
    return search::StartsWithIgnoreCaseAscii(url, L"http://") ||
           search::StartsWithIgnoreCaseAscii(url, L"https://") ||
           search::IsInternalUrl(url);
}

static std::wstring GenerateNonce() {
    uint8_t bytes[16]{};
    if (!BCRYPT_SUCCESS(BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG))) {
        return search::NewUuid();
    }
    static constexpr wchar_t kHex[] = L"0123456789abcdef";
    std::wstring out;
    out.reserve(32);
    for (uint8_t b : bytes) {
        out.push_back(kHex[b >> 4]);
        out.push_back(kHex[b & 15]);
    }
    return out;
}

static std::wstring FormatBytesSimple(uint64_t bytes) {
    wchar_t buf[64]{};
    if (bytes >= 1024ULL * 1024 * 1024)
        swprintf_s(buf, L"%.2f GB", (double)bytes / (1024.0 * 1024.0 * 1024.0));
    else if (bytes >= 1024ULL * 1024)
        swprintf_s(buf, L"%.1f MB", (double)bytes / (1024.0 * 1024.0));
    else if (bytes >= 1024ULL)
        swprintf_s(buf, L"%.0f KB", (double)bytes / 1024.0);
    else
        swprintf_s(buf, L"%llu B", (unsigned long long)bytes);
    return buf;
}

static bool ContainsIgnoreCase(std::wstring_view hay, std::wstring_view needle) noexcept {
    if (needle.empty()) return true;
    if (needle.size() > hay.size()) return false;
    for (size_t i = 0; i + needle.size() <= hay.size(); ++i) {
        bool ok = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (std::towlower(hay[i + j]) != std::towlower(needle[j])) { ok = false; break; }
        }
        if (ok) return true;
    }
    return false;
}

// ------------------------------------------------------------------ Stores & globals
static fs::path g_dataDir;
static search::Preferences g_prefs;
static search::ProfileStore g_profiles;
static search::ProfilePaths g_profilePaths;
static search::SpaceStore g_spaces;
static search::TabGroupStore g_tabGroups;
static search::BookmarkStore g_bookmarks;
static search::HistoryStore g_history;
static search::CurtainStore g_curtain;
static search::PermissionStore g_permissions;
static search::Shield g_shield;
static bool g_extensionsEnabled = false;
static search::TabLifecycleManager g_lifecycle;
static std::unique_ptr<search::AsyncWriter> g_asyncWriter;
static std::unique_ptr<search::DownloadManager> g_downloadManager;
static std::vector<search::DownloadEntry> g_fallbackDownloads;
// The preview only includes normal transfers begun in the current profile.
struct RecentOwner { std::wstring profile; int64_t created; };
static std::map<int64_t, RecentOwner> g_recentOwners;
static void TrackRecent(int64_t id, bool isPrivate) {
    if (id > 0 && !isPrivate) g_recentOwners[id] = {g_profiles.activeProfileId, search::NowEpoch()};
}
static int64_t g_nextFallbackDownloadId = kFallbackDownloadIdBase;
static std::vector<search::ArchiveEntry> g_archive;

// Cache one document per process, never reuse a previous build's URL.
static std::wstring g_internalPageVersion;
static std::wstring g_customFiltersCache;

// Single-instance pipe
static HANDLE g_instanceMutex = nullptr;
static std::atomic<bool> g_pipeStop{false};
static std::thread g_pipeThread;

// Pending permission prompt state
struct PendingPermission {
    int tabId = -1;
    std::wstring host;
    search::PermissionKind kind = search::PermissionKind::Notifications;
    ComPtr<ICoreWebView2PermissionRequestedEventArgs> args;
    ComPtr<ICoreWebView2Deferral> deferral;
};
static std::optional<PendingPermission> g_pendingPerm;

static void CancelPermissionPrompt() {
    if (!g_pendingPerm) return;
    auto pending = std::move(*g_pendingPerm);
    g_pendingPerm.reset();
    pending.args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
    pending.deferral->Complete();
}

// Quick Switcher targets aligned 1:1 with g_chrome.quickItems
struct QuickTarget {
    enum class Kind { Tab, Internal, Url, Command };
    Kind kind = Kind::Tab;
    int tabId = -1;
    UINT cmdId = 0;
    std::wstring url;
    std::wstring route;
    std::wstring page;
};
static std::vector<QuickTarget> g_quickTargets;

// Autocomplete items aligned 1:1 with g_chrome.suggestions
static std::vector<search::SuggestionItem> g_suggestItems;

// ------------------------------------------------------------------ Tab model
struct Tab {
    int id = 0;
    explicit Tab(bool isPrivate) : isPrivate(isPrivate), lastActiveTickMs(GetTickCount64()) {}
    const bool isPrivate;
    bool pinned = false;
    bool started = false;
    bool loading = false;
    bool prepareRequested = false;
    bool isInternal = false;
    bool asleep = false;
    bool memoryLow = false;
    bool lowTargetTried = false;
    bool suspendPending = false;
    bool cancelSuspend = false;
    uint64_t retrySuspendAt = 0;
    uint64_t viewGeneration = 0;
    unsigned webDownloads = 0;
    std::optional<bool> visible;
    std::optional<RECT> lastBounds;
    HWND pageContainer = nullptr;
    int clipRadius = -1;
    ~Tab() { if (pageContainer) DestroyWindow(pageContainer); }
    bool discarded = false;
    bool muted = false;
    bool playingAudio = false;
    bool crashed = false;
    bool unresponsive = false;
    bool readerActive = false;
    bool isPdf = false;
    // Reuse the parsed host across resource requests and chrome updates.
    std::wstring cachedUrl, cachedHost;
    const std::wstring& pageHost() {
        if (cachedUrl != url) {
            cachedUrl = url;
            cachedHost = search::HostOfUrl(url);
        }
        return cachedHost;
    }
    bool findEventsHooked = false;
    int findMatchIndex = 0;
    int findMatchCount = 0;
    int blockedCount = 0;
    uint64_t lastActiveTickMs = 0;

    // Nonce-gated element picker (BUG-02 fix)
    bool pickerActive = false;
    std::wstring pickerNonce;

    // Phishing / homograph guard state
    bool phishVisible = false;
    bool phishDismissed = false;
    std::wstring phishAllowedUrl;
    std::wstring phishPendingUrl;
    search::ThreatCheckResult phishInfo{};

    std::wstring lastStrippedUrl;
    std::wstring spaceId = L"00000000-0000-0000-0000-000000000001";
    std::wstring groupId;
    std::wstring url = L"about:blank";
    std::wstring title;
    // Per-tab, in-memory drafts. Never serialize typed but unsubmitted text.
    std::wstring centerDraft, addressDraft;
    std::set<std::wstring> privateNotices;
    std::unique_ptr<search::logins::Store> manager; // loaded only after Windows verification
    int managerRevealIndex = -1;  // one-shot: entry whose password the next hydrate may show
    std::wstring managerRevealText;
    void lockManager() {
        manager.reset();
        managerRevealIndex = -1;
        search::vault_detail::SecureZeroWStr(managerRevealText);
        managerRevealText.clear();
    }
    std::wstring findTerm;
    std::wstring internalRoute = L"settings";
    std::wstring internalPage = L"general";

    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> webview;
    ComPtr<ICoreWebView2Find> find;
    ComPtr<ICoreWebView2NewWindowRequestedEventArgs> popup;
    ComPtr<ICoreWebView2Deferral> popupDeferral;
};

// ------------------------------------------------------------------ Window & chrome globals
static HWND g_hwnd = nullptr;
static HWND g_addrEdit = nullptr;
static HWND g_findEdit = nullptr;
static WNDPROC g_origAddrProc = nullptr;
static WNDPROC g_origFindProc = nullptr;
static HBRUSH g_editBrush = nullptr;
static HBRUSH g_findBrush = nullptr;
static HFONT g_editFont = nullptr;
static UINT g_dpi = 96;
static int Px(float dip) { return (int)std::lround(dip * (float)g_dpi / 96.0f); }
static float ToDip(int px) { return (float)px * 96.0f / (float)g_dpi; }

static search_ui::Theme g_theme;
static search_chrome::Renderer g_renderer;
static search_chrome::ChromeState g_chrome;
static search::FramePacer g_framePacer;

static std::vector<std::unique_ptr<Tab>> g_tabs;
static int g_active = -1;
static int g_prevActiveTabId = -1;
static int g_splitTabId = -1;
static int g_nextId = 1;
static bool g_closing = false;
static bool g_fullscreen = false;
static WINDOWPLACEMENT g_beforeFs{sizeof(WINDOWPLACEMENT)};
static LONG_PTR g_beforeFsStyle = 0;
static bool g_mouseTracked = false;
static bool g_draggingSide = false;
static bool g_draggingSplit = false;
static bool g_draggingThumb = false;
static float g_dragThumbOffset = 0.0f;
static bool g_sessionSavePending = false;
static bool g_addrEditing = false;
static bool g_centerEditing = false;
static bool g_settingEditorText = false;
static D2D1_RECT_F g_suggestionAnchor{};
static bool g_suppressAddrKillFocus = false;
static bool g_lifecycleSweepArmed = false;
static bool g_lowMemoryArmed = false;

static ComPtr<ICoreWebView2Environment> g_env;
static bool g_envReady = false;
static bool g_envStarting = false;
static bool g_envExtensionsActive = false;

// Bench state
static bool g_bench = false;
#if defined(SEARCH_BENCH)
static bool g_checkChrome = false;
static bool g_testInput = false;
#else
static constexpr bool g_testInput = false;
#endif
static std::wstring g_benchUrl;
static std::string g_benchOutPrefix;
static bool g_benchPrivate = false;
static bool g_benchDone = false;
static bool g_blankBench = false;
static unsigned g_blankCount = 1;
static bool g_captureShell = false;
static bool g_benchTopLayout = false; // --top-layout: bench captures in tabs-across-top mode
static std::wstring g_themeOverride; // --theme light|dark
static int g_benchPasswordAutosave = -1;
static double g_tabsCreatedMs = 0;
static bool g_probeStarted = false;
static unsigned g_holdMs = 0;
static int g_benchExit = 0;
static int g_pendingExit = 0;
static int g_navError = -1;
static bool g_privateVerified = false;
static bool g_actualPrivate = false;
static double g_windowMs = 0, g_envMs = 0, g_controllerMs = 0, g_navStartMs = 0, g_navEndMs = 0;
static std::string g_benchScriptResult;
static ULONGLONG g_benchDeadlineTick = 0;

// ------------------------------------------------------------------ Forward declarations
static void EnsureEnvironment();
static void RestoreSessionIfEnabled();
static void UpdateLifecycleSweepTimer();
static void SampleRendererMemory();
static void RestoreTabMemory(Tab* t);
static void EnsureTabWebView(Tab* t);
static bool ApplyWebViewSettings(Tab* t);
static void SyncChromeAndLayout();
static void RebuildChromeState();
static void MarkChromeDirty();
static void KickAnimation();
static void SelectTab(int idx);
static void SwitchToSpace(const std::wstring& spaceId, bool force = false);
static int CreateTab(bool isPrivate, const std::wstring& url,
                     ICoreWebView2NewWindowRequestedEventArgs* popup = nullptr,
                     ICoreWebView2Deferral* deferral = nullptr,
                     bool pinned = false, const std::wstring& title = L"",
                     const std::wstring& groupId = L"");
static void CloseTab(int idx);
static void NavigateActive(const std::wstring& raw);
static void OpenInternalPage(const std::wstring& route, const std::wstring& page = L"general");
static void HydrateInternalTab(Tab* t, const std::wstring& toastMsg = L"");
static void BenchFinish(int exitCode);
static void HandleCommand(UINT id);
static void OnPopupCommand(int cmdId, int ctxTabId, const std::wstring& ctxGroupId);
static void UpdateSuggestionsFromEdit();
static void ExecuteSuggestion(int index);
static void HidePopupOverlay();
static void HideSuggestOverlay();
static void DoFind(bool next, bool restartIfChanged = false);

// ------------------------------------------------------------------ Tab lookup helpers
static Tab* ActiveTab() {
    return !g_closing && g_active >= 0 && g_active < (int)g_tabs.size() ? g_tabs[g_active].get() : nullptr;
}
static Tab* FindTab(int id) {
    if (g_closing) return nullptr;
    for (const auto& t : g_tabs) if (t->id == id) return t.get();
    return nullptr;
}
static int FindTabIndex(int id) {
    for (int i = 0; i < (int)g_tabs.size(); ++i) if (g_tabs[i]->id == id) return i;
    return -1;
}

static bool IsTabInVisibleSpace(const Tab* t) {
    if (!t) return false;
    if (!g_prefs.spacesEnabled || t->pinned || t->isPrivate || g_spaces.spaces.size() <= 1) return true;
    return t->spaceId == g_spaces.activeSpaceId || t->id == g_splitTabId ||
           (ActiveTab() && ActiveTab()->id == t->id);
}

static std::vector<int> VisibleTabIndices() {
    std::vector<int> out;
    out.reserve(g_tabs.size());
    for (int i = 0; i < (int)g_tabs.size(); ++i) {
        if (IsTabInVisibleSpace(g_tabs[i].get())) out.push_back(i);
    }
    return out;
}

// ------------------------------------------------------------------ Persistence helpers
static void EnsureAsyncWriter() {
    if (!g_bench && !g_asyncWriter) g_asyncWriter = std::make_unique<search::AsyncWriter>();
}

static void SavePrefs() {
    if (g_bench) return;
    g_prefs.save(g_dataDir / L"prefs.json");
}
static void SaveProfiles() {
    if (g_bench) return;
    g_profiles.save(g_dataDir / L"profiles.json");
}
static void SaveSpaces() {
    if (g_bench) return;
    g_profilePaths.ensureDirectories();
    g_spaces.save(g_profilePaths.spacesFile());
}
static void SaveBookmarks() {
    if (g_bench) return;
    g_profilePaths.ensureDirectories();
    g_bookmarks.save(g_profilePaths.bookmarksFile());
    MarkChromeDirty();
}
static bool CommitLogins(Tab* tab, search::logins::Store& updated) {
    if (g_bench || !tab->manager || tab != ActiveTab()) return false;
    g_profilePaths.ensureDirectories();
    if (!updated.save(g_profilePaths.loginsFile())) return false;
    *tab->manager=std::move(updated);
    return true;
}
static void SaveHistoryAsync(bool immediate = false) {
    if (g_bench) return;
    g_profilePaths.ensureDirectories();
    if (immediate || !g_asyncWriter) {
        g_history.saveCompact(g_profilePaths.historyLogFile());
    } else {
        g_history.saveCompactAsync(*g_asyncWriter, g_profilePaths.historyLogFile(), 600);
    }
}
static void SaveCurtain() {
    if (g_bench) return;
    g_profilePaths.ensureDirectories();
    g_curtain.save(g_profilePaths.curtainFile());
}
static void SavePermissions() {
    if (g_bench) return;
    g_profilePaths.ensureDirectories();
    g_permissions.save(g_profilePaths.permissionsFile());
}
static void SaveArchive() {
    if (g_bench) return;
    g_profilePaths.ensureDirectories();
    search::Json arr = search::Json::makeArr();
    for (const auto& a : g_archive) arr.arr.push_back(a.toJson());
    if (g_asyncWriter) g_asyncWriter->schedule(g_profilePaths.archiveFile(), arr.dump(), 400);
    else search::WriteFileAtomic(g_profilePaths.archiveFile(), arr.dump());
}
static void LoadArchive() {
    g_archive.clear();
    std::string txt;
    if (!search::ReadFileAll(g_profilePaths.archiveFile(), txt)) return;
    search::Json j;
    if (!search::Json::parse(txt, j) || j.type != search::Json::Arr) return;
    for (const auto& x : j.arr) {
        if (x.type != search::Json::Obj) continue;
        g_archive.push_back({x.getWStr("title"), x.getWStr("url"), x.getWStr("groupId"), x.getWStr("spaceId"), x.getInt64("closedAt", 0)});
        if (g_archive.size() >= 50) break;
    }
}

// Avoid duplicating common sign-in artifacts into app-owned history, session
// restore, or recently closed tabs. This never alters the live navigation.
static bool MayRememberPage(std::wstring_view url) {
    if (!url.starts_with(L"https://") && !url.starts_with(L"http://"))
        return url == L"about:blank" || search::IsInternalUrl(url);
    const std::string utf8 = search::WideToUtf8(url);
    if (utf8.empty()) return false;
    return !dynamic_browser::sensitive_url(utf8);
}

static search::SessionSnapshot BuildSessionSnapshot() {
    search::SessionSnapshot snap;
    snap.groups = g_tabGroups;
    snap.splitLayout = g_prefs.splitLayout;
    snap.splitRatioX = g_chrome.splitRatio;
    int savedActive = 0, idx = 0;
    for (size_t i = 0; i < g_tabs.size(); ++i) {
        const auto& t = g_tabs[i];
        if (t->isPrivate || !MayRememberPage(t->url)) continue;
        snap.tabs.push_back({t->url, t->title, t->pinned, t->spaceId, t->groupId, (int64_t)std::time(nullptr)});
        if ((int)i == g_active) savedActive = idx;
        if (t->id == g_splitTabId) snap.splitTabIndices.push_back(idx);
        ++idx;
    }
    snap.activeIndex = savedActive;
    return snap;
}

static void ScheduleSessionSave() {
    if (g_bench || !g_hwnd || g_closing) return;
    g_sessionSavePending = true;
    SetTimer(g_hwnd, kTimerSessionSave, 900, nullptr);
}

static void SaveSessionNow(bool sync = false) {
    if (g_bench) return;
    g_sessionSavePending = false;
    g_profilePaths.ensureDirectories();
    auto snap = BuildSessionSnapshot();
    if (sync || !g_asyncWriter) snap.save(g_profilePaths.sessionFile());
    else snap.saveAsync(*g_asyncWriter, g_profilePaths.sessionFile(), 250);
}

static void LoadCustomFiltersFile() {
    g_customFiltersCache.clear();
    g_shield.clearCustomRules();
    auto p = g_profilePaths.filtersFile();
    std::error_code ec;
    if (!fs::exists(p, ec)) return;
    std::string txt;
    if (search::ReadFileAll(p, txt, 8ULL * 1024 * 1024)) {
        g_customFiltersCache = search::Utf8ToWide(txt);
        g_shield.loadCustomRules(g_customFiltersCache);
    }
}

static void LoadActiveProfileStores() {
    g_profilePaths = g_profiles.activePaths(g_dataDir);
    g_profilePaths.ensureDirectories();

    g_spaces.spaces.clear();
    g_spaces.load(g_profilePaths.readSpacesFile());
    g_bookmarks.items.clear();
    g_bookmarks.folders.clear();
    g_bookmarks.load(g_profilePaths.readBookmarksFile());
    g_history.clear();
    g_history.setCap((size_t)g_prefs.historyCap);
    // Prefer compact history.log if present; otherwise migrate/load legacy history.json.
    std::error_code ec;
    if (fs::exists(g_profilePaths.historyLogFile(), ec)) g_history.load(g_profilePaths.historyLogFile());
    else g_history.load(g_profilePaths.readHistoryFile());
    g_curtain.byHost.clear();
    g_curtain.load(g_profilePaths.readCurtainFile());
    g_permissions.clearAll();
    g_permissions.load(g_profilePaths.readPermissionsFile());
    for (auto& t : g_tabs) if (t) t->lockManager();
    g_tabGroups.groups.clear();
    LoadArchive();
    LoadCustomFiltersFile();
}

static void RefreshExtensionsFlag() {
    if (g_bench) { g_extensionsEnabled = false; return; }
    std::string enabled;
    g_extensionsEnabled = search::ReadFileAll(g_dataDir / L"extensions.enabled", enabled) && enabled == "1";
}

// ------------------------------------------------------------------ Theme & window placement
static bool IsDarkMode() {
    if (!g_themeOverride.empty()) {
        if (g_themeOverride == L"dark") return true;
        if (g_themeOverride == L"light") return false;
    }
    if (g_prefs.look == L"dark") return true;
    if (g_prefs.look == L"light") return false;
    DWORD light = 1, sz = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &sz);
    return light == 0;
}

static bool IsHighContrast() {
    if (!g_themeOverride.empty()) return false;
    HIGHCONTRASTW hc{sizeof(hc)};
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON);
}

static void RefreshTheme() {
    int spCol = 0;
    if (g_prefs.spacesEnabled) {
        if (auto* sp = g_spaces.active()) spCol = sp->colour;
    }
    bool dark = IsDarkMode() && !IsHighContrast();
    g_theme = search_ui::makeTheme(dark, IsHighContrast(), spCol);
    if (g_hwnd) {
        BOOL dwmDark = dark;
        DwmSetWindowAttribute(g_hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dwmDark, sizeof(dwmDark));
        DWORD cornerPref = IsZoomed(g_hwnd) ? 1 : 2;
        DwmSetWindowAttribute(g_hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &cornerPref, sizeof(cornerPref));
    }
    if (g_editBrush) DeleteObject(g_editBrush);
    if (g_findBrush) DeleteObject(g_findBrush);
    g_editBrush = CreateSolidBrush(g_theme.groundRgb);
    g_findBrush = CreateSolidBrush(g_theme.groundRgb);
    if (g_editFont) DeleteObject(g_editFont);
    g_editFont = CreateFontW(-Px(12.5f), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI Variable Text");
    if (!g_editFont) {
        g_editFont = CreateFontW(-Px(12.5f), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    }
    if (g_addrEdit) SendMessageW(g_addrEdit, WM_SETFONT, (WPARAM)g_editFont, TRUE);
    if (g_findEdit) SendMessageW(g_findEdit, WM_SETFONT, (WPARAM)g_editFont, TRUE);
}

static void SaveWindowPlacementToPrefs() {
    if (g_bench || !g_hwnd || g_fullscreen) return;
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!GetWindowPlacement(g_hwnd, &wp)) return;
    g_prefs.windowMaximized = (wp.showCmd == SW_SHOWMAXIMIZED);
    g_prefs.windowX = wp.rcNormalPosition.left;
    g_prefs.windowY = wp.rcNormalPosition.top;
    g_prefs.windowW = wp.rcNormalPosition.right - wp.rcNormalPosition.left;
    g_prefs.windowH = wp.rcNormalPosition.bottom - wp.rcNormalPosition.top;
}

static void ApplyWindowPlacementFromPrefs(int& outX, int& outY, int& outW, int& outH, bool& outMax) {
    outX = CW_USEDEFAULT; outY = CW_USEDEFAULT; outW = 1280; outH = 820; outMax = false;
    if (g_bench || g_prefs.windowW < 520 || g_prefs.windowH < 360) return;
    RECT rc{g_prefs.windowX, g_prefs.windowY, g_prefs.windowX + g_prefs.windowW, g_prefs.windowY + g_prefs.windowH};
    HMONITOR mon = MonitorFromRect(&rc, MONITOR_DEFAULTTONULL);
    if (mon) {
        outX = g_prefs.windowX;
        outY = g_prefs.windowY;
        outW = g_prefs.windowW;
        outH = g_prefs.windowH;
        outMax = g_prefs.windowMaximized;
    }
}

static void SetToast(const std::wstring& msg) {
    g_chrome.statusToast = msg;
    if (!msg.empty() && g_hwnd && !g_closing) {
        SetTimer(g_hwnd, kTimerToastClear, 3200, nullptr);
    }
    if (g_hwnd && !g_closing) {
        KickAnimation();
        InvalidateRect(g_hwnd, nullptr, FALSE);
    }
}

static void CopyTextToClipboard(const std::wstring& text) {
    if (!OpenClipboard(g_hwnd)) return;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (hg) {
        void* p = GlobalLock(hg);
        if (p) { memcpy(p, text.c_str(), bytes); GlobalUnlock(hg); SetClipboardData(CF_UNICODETEXT, hg); }
        else GlobalFree(hg);
    }
    CloseClipboard();
}

static void CopyPngToClipboard(const std::vector<uint8_t>& png) {
    if (png.empty() || !OpenClipboard(g_hwnd)) return;
    EmptyClipboard();
    UINT fmt = RegisterClipboardFormatW(L"PNG");
    if (fmt) {
        HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, png.size());
        if (hg) {
            void* p = GlobalLock(hg);
            if (p) { memcpy(p, png.data(), png.size()); GlobalUnlock(hg); SetClipboardData(fmt, hg); }
            else GlobalFree(hg);
        }
    }
    CloseClipboard();
}

// ------------------------------------------------------------------ Floating D2D Popup & Suggest Overlays
// Floats cleanly above WebView2 child HWNDs (zero airspace clipping, zero Win32 white TrackPopupMenu!)
static RECT DipToPxRect(D2D1_RECT_F r);
namespace overlay {

static constexpr wchar_t kPopupClass[] = L"SearchD2DPopupWnd";
static constexpr wchar_t kSuggestClass[] = L"SearchD2DSuggestWnd";

struct FloatingD2D {
    HWND hwnd = nullptr;
    ComPtr<ID2D1Factory> d2d;
    ComPtr<IDWriteFactory> dw;
    ComPtr<ID2D1HwndRenderTarget> rt;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<IDWriteTextFormat> fontTitle;
    ComPtr<IDWriteTextFormat> fontSmall;
    ComPtr<IDWriteTextFormat> fontSmallRight, iconFont;

    bool ensureFactories() {
        if (!d2d && FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.GetAddressOf()))) return false;
        if (!dw && FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                              reinterpret_cast<IUnknown**>(dw.GetAddressOf())))) return false;
        if (!fontTitle) {
            dw->CreateTextFormat(L"Segoe UI Variable Text", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                 DWRITE_FONT_STRETCH_NORMAL, 12.5f, L"en-us", fontTitle.GetAddressOf());
            if (!fontTitle)
                dw->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 12.5f, L"en-us", fontTitle.GetAddressOf());
            if (fontTitle) {
                fontTitle->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                fontTitle->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                DWRITE_TRIMMING tr{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
                fontTitle->SetTrimming(&tr, nullptr);
            }
        }
        if (!fontSmall) {
            dw->CreateTextFormat(L"Segoe UI Variable Text", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                 DWRITE_FONT_STRETCH_NORMAL, 11.0f, L"en-us", fontSmall.GetAddressOf());
            if (!fontSmall)
                dw->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 11.0f, L"en-us", fontSmall.GetAddressOf());
            if (fontSmall) {
                fontSmall->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                fontSmall->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                DWRITE_TRIMMING tr{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
                fontSmall->SetTrimming(&tr, nullptr);
            }
        }
        if (!iconFont && SUCCEEDED(dw->CreateTextFormat(L"Segoe MDL2 Assets", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 14, L"en-us", iconFont.GetAddressOf()))) {
            iconFont->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            iconFont->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
        if (!fontSmallRight) {
            dw->CreateTextFormat(L"Segoe UI Variable Text", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                 DWRITE_FONT_STRETCH_NORMAL, 11.0f, L"en-us", fontSmallRight.GetAddressOf());
            if (!fontSmallRight)
                dw->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 11.0f, L"en-us", fontSmallRight.GetAddressOf());
            if (fontSmallRight) {
                fontSmallRight->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                fontSmallRight->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
                fontSmallRight->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            }
        }
        return true;
    }

    bool ensureTarget() {
        if (!hwnd || !ensureFactories()) return false;
        if (rt) return true;
        RECT rc{};
        if (!GetClientRect(hwnd, &rc) || rc.right <= 0 || rc.bottom <= 0) return false;
        auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                                  D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96, 96);
        if (FAILED(d2d->CreateHwndRenderTarget(props, D2D1::HwndRenderTargetProperties(hwnd, D2D1::SizeU((UINT32)rc.right, (UINT32)rc.bottom)),
                                               rt.GetAddressOf())))
            return false;
        rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
        rt->SetDpi((float)g_dpi, (float)g_dpi);
        rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), brush.GetAddressOf());
        return true;
    }

    void resize(UINT w, UINT h) {
        if (rt && w > 0 && h > 0) {
            rt->SetDpi((float)g_dpi, (float)g_dpi);
            rt->Resize(D2D1::SizeU(w, h));
        }
    }

    void releaseTarget() {
        brush.Reset();
        rt.Reset();
    }

    float measure(const std::wstring& s, IDWriteTextFormat* fmt) {
        if (s.empty() || !dw || !fmt) return 0.0f;
        ComPtr<IDWriteTextLayout> lay;
        if (FAILED(dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), fmt, 1000.0f, 32.0f, lay.GetAddressOf())))
            return (float)s.size() * 6.5f;
        DWRITE_TEXT_METRICS tm{};
        lay->GetMetrics(&tm);
        return tm.widthIncludingTrailingWhitespace;
    }
};

struct PopupState {
    FloatingD2D d2d;
    std::vector<search_chrome::PopupMenuItem> items;
    std::vector<D2D1_RECT_F> itemRects;
    int hover = -1;
    bool pressed = false;
    int ctxTabId = -1;
    std::wstring ctxGroupId;
    bool visible = false;
    DWORD lastHideTick = 0;
};
static PopupState g_pop;

struct SuggestState {
    FloatingD2D d2d;
    int selected = 0;
    int hover = -1;
    bool visible = false;
};
static SuggestState g_sug;

static void ApplyPopupDwm(HWND hwnd) {
    BOOL dark = g_theme.dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &corner, sizeof(corner));
    COLORREF border = search_ui::blend(g_theme.ground, g_theme.hairline).rgb();
    DwmSetWindowAttribute(hwnd, 34 /*DWMWA_BORDER_COLOR*/, &border, sizeof(border));
}

// The page has its own child HWND. A nonactivating owned popup keeps
// hints above that window, without changing keyboard or pointer focus.
static FloatingD2D hint;
static std::vector<std::wstring> hintRows;
static search_chrome::HitRect hintHit;

static bool hintRefreshPending = false;
static bool DownloadsHint() {
    using H = search_chrome::HitKind;
    return hintHit.kind == H::FootDownloads || hintHit.kind == H::DownloadBadge;
}

static void HideHint() {
    hintRefreshPending = false;
    if (g_hwnd) KillTimer(g_hwnd, kTimerHover);
    if (hint.hwnd) ShowWindow(hint.hwnd, SW_HIDE);
    hintRows.clear();
    hintHit = {};
}

static LRESULT CALLBACK HintProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg == WM_SIZE) { hint.resize(LOWORD(lp), HIWORD(lp)); return 0; }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_DESTROY) { hint.releaseTarget(); hint.hwnd = nullptr; }
    if (msg != WM_PAINT) return DefWindowProcW(hwnd,msg,wp,lp);
    PAINTSTRUCT ps{};
    BeginPaint(hwnd, &ps);
    if (hint.ensureTarget()) {
        auto* rt = hint.rt.Get();
        rt->BeginDraw();
        rt->Clear(g_theme.ground.d2d());
        float y = 5;
        for (size_t i=0; i<hintRows.size(); ++i) {
            const auto& row = hintRows[i];
            hint.brush->SetColor((i ? g_theme.muted : g_theme.ink).d2d());
            rt->DrawTextW(row.c_str(), (UINT32)row.size(), i ? hint.fontSmall.Get() : hint.fontTitle.Get(),
                          D2D1::RectF(12,y,rt->GetSize().width-12,y+23), hint.brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            y += 23;
        }
        if (rt->EndDraw() == D2DERR_RECREATE_TARGET) hint.releaseTarget();
    }
    EndPaint(hwnd, &ps);
    return 0;
}

static std::vector<std::wstring> RecentRows() {
    std::vector<std::wstring> rows{L"Recent downloads"};
    if (g_chrome.activePrivate) { rows.push_back(L"Preview hidden in private tabs"); return rows; }
    std::map<std::pair<int64_t,int64_t>,std::wstring> sorted;
    auto add = [&](int64_t id, std::wstring name, std::wstring state, int64_t got, int64_t total) {
        auto it = g_recentOwners.find(id);
        if (it == g_recentOwners.end() || it->second.profile != g_profiles.activeProfileId) return;
        if (name.size() > 36) name = name.substr(0,24) + L"\u2026" + name.substr(name.size()-10);
        if (state == L"downloading" && total > 0) state = std::to_wstring((int)(100.0*got/total)) + L"%";
        sorted[{it->second.created,id}] = state + L"   \u00b7   " + name;
    };
    if (g_downloadManager) for (const auto& d : g_downloadManager->snapshot()) {
        if (!d.isPrivate) add(d.id, d.fileName, search::DownloadSnapshot::stateToString(d.state), d.receivedBytes, d.totalBytes);
    }
    for (const auto& d : g_fallbackDownloads) add(d.id,d.fileName,d.state,d.received,d.total);
    for (auto it=sorted.rbegin(); it!=sorted.rend() && rows.size()<6; ++it) rows.push_back(it->second);
    if (rows.size()==1) rows.push_back(L"No downloads this session");
    return rows;
}

static void ShowHint() {
    hintRefreshPending = false;
    KillTimer(g_hwnd, kTimerHover);
    if (hintHit.kind == search_chrome::HitKind::None || hintHit.kind != g_chrome.hoverKind ||
        g_chrome.pressed || g_chrome.showQuick || g_pop.visible || g_closing) return;
    if (DownloadsHint()) hintRows = RecentRows();
    else {
        std::wstring title = g_chrome.hoveredTooltip;
        if (hintHit.kind == search_chrome::HitKind::ScreenshotBtn)
            title = std::wstring(L"Capture screenshot (") + g_prefs.shortcut(L"Ctrl+Shift+X") + L")";
        if (title.empty()) return;
        hintRows = {title};
    }
    if (!hint.hwnd) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = HintProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"SappionHover";
        RegisterClassW(&wc);
        hint.hwnd = CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW|WS_EX_TRANSPARENT,
            wc.lpszClassName, L"", WS_POPUP, 0,0,1,1, g_hwnd,nullptr,wc.hInstance,nullptr);
    }
    if (!hint.hwnd || !hint.ensureFactories()) return;
    float width = DownloadsHint() ? 300.f : 0.f;
    for (auto& row : hintRows) width = (std::max)(width, hint.measure(row, hint.fontTitle.Get())+26);
    RECT anchor = DipToPxRect(hintHit.rc);
    MapWindowPoints(g_hwnd, nullptr, (POINT*)&anchor, 2);
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromRect(&anchor,MONITOR_DEFAULTTONEAREST),&mi)) return;
    int w = Px((std::min)(width,400.f)), h = Px(10.f + 23.f*(float)hintRows.size());
    w = (std::min)(w,(int)(mi.rcWork.right-mi.rcWork.left-10));
    int x = std::clamp<int>((anchor.left+anchor.right-w)/2, mi.rcWork.left+5, mi.rcWork.right-w-5);
    int y = anchor.bottom+Px(6);
    if (y+h>mi.rcWork.bottom-5) y = anchor.top-h-Px(6);
    ApplyPopupDwm(hint.hwnd);
    SetWindowPos(hint.hwnd, HWND_TOP, x,y,w,h, SWP_NOACTIVATE|SWP_SHOWWINDOW);
    InvalidateRect(hint.hwnd, nullptr, FALSE);
}

static void DrawCheckMark(ID2D1HwndRenderTarget* rt, ID2D1SolidColorBrush* br, float cx, float cy, search_ui::RGBA col) {
    br->SetColor(col.d2d());
    rt->DrawLine(D2D1::Point2F(cx - 4.0f, cy + 0.2f), D2D1::Point2F(cx - 1.2f, cy + 3.0f), br, 1.5f);
    rt->DrawLine(D2D1::Point2F(cx - 1.2f, cy + 3.0f), D2D1::Point2F(cx + 4.2f, cy - 3.0f), br, 1.5f);
}

// Segoe MDL2 Assets ships with Windows 10 and 11.
static wchar_t MenuGlyph(int id) {
    switch (id) {
    case CMD_NEW_TAB: case CMD_POPUP_GRP_NEW_TAB: return 0xE710;
    case CMD_NEW_PRIVATE: return 0xE72E;
    case CMD_REOPEN_TAB: return 0xE7A7;
    case CMD_TOGGLE_LAYOUT: return 0xE700;
    case CMD_TOGGLE_BM_BAR: return 0xE735;
    case CMD_TOGGLE_DUSK: return 0xE708;
    case CMD_POPUP_TAB_SPLIT: case CMD_SPLIT_TOGGLE: return 0xE89F;
    case CMD_CAPTURE_SCREENSHOT: return 0xE722;
    case CMD_BOOKMARKS: case CMD_BOOKMARK_PAGE: return 0xE8A4;
    case CMD_HISTORY: return 0xE81C;
    case CMD_DOWNLOADS: return 0xE896;
    case CMD_PASSWORDS: return 0xE8D7;
    case CMD_EXTENSIONS: return 0xECA5;
    case CMD_IMPORT: return 0xE8B5;
    case CMD_SETTINGS: case CMD_PROFILES_SETTINGS: return 0xE713;
    case CMD_POPUP_TAB_PIN: return 0xE718;
    case CMD_COPY_URL: case CMD_POPUP_TAB_DUP: return 0xE8C8;
    case CMD_POPUP_TAB_CLOSE: case CMD_POPUP_GRP_CLOSE: return 0xE711;
    case CMD_POPUP_TAB_MUTE: return 0xE74F;
    case CMD_PAGE_BACK: return 0xE72B;
    case CMD_PAGE_FWD: return 0xE72A;
    case CMD_PAGE_RELOAD: return 0xE72C;
    case CMD_PAGE_SAVE: return 0xE792;
    case CMD_PAGE_PRINT: return 0xE749;
    case CMD_PAGE_SEARCH_SELECTION: return 0xE721;
    case CMD_PAGE_COPY_LINK: case CMD_PAGE_COPY_LINK_TEXT: case CMD_PAGE_COPY_SELECTION: return 0xE8C8;
    case CMD_PAGE_OPEN_LINK_NEW: case CMD_PAGE_OPEN_IMAGE_NEW: return 0xE8A7;
    case CMD_PAGE_OPEN_LINK_PRIVATE: return 0xE72E;
    case CMD_PAGE_COPY_IMAGE: return 0xE8B9;
    case CMD_PAGE_COPY_IMAGE_URL: return 0xE8C8;
    case CMD_PAGE_SAVE_IMAGE: return 0xE896;
    case CMD_PAGE_PASTE_GO: return 0xE77B;
    case CMD_PAGE_INSPECT: return 0xE756;
    case CMD_PAGE_FULLSCREEN: return 0xE740;
    default: return 0;
    }
}

static LRESULT CALLBACK PopupWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_SIZE:
        g_pop.d2d.resize(LOWORD(lp), HIWORD(lp));
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd, &ps);
        if (g_pop.d2d.ensureTarget()) {
            auto* rt = g_pop.d2d.rt.Get();
            auto* br = g_pop.d2d.brush.Get();
            auto sz = rt->GetSize();
            rt->BeginDraw();
            rt->Clear(g_theme.ground.d2d());
            g_pop.itemRects.assign(g_pop.items.size(), {});
            float y = 5.0f;
            for (size_t i = 0; i < g_pop.items.size(); ++i) {
                const auto& it = g_pop.items[i];
                if (it.separator) {
                    float sy = y + 4.5f;
                    br->SetColor(g_theme.hairline.d2d());
                    rt->DrawLine(D2D1::Point2F(10.0f, sy), D2D1::Point2F(sz.width - 10.0f, sy), br, 1.0f);
                    y += 9.0f;
                    continue;
                }
                D2D1_RECT_F rr = D2D1::RectF(5.0f, y, sz.width - 5.0f, y + 29.0f);
                g_pop.itemRects[i] = rr;
                if (it.enabled && (int)i == g_pop.hover) {
                    br->SetColor((g_pop.pressed ? g_theme.press : g_theme.hover).d2d());
                    rt->FillRoundedRectangle(D2D1::RoundedRect(rr, 7.0f, 7.0f), br);
                }
                auto inkCol = !it.enabled ? g_theme.faint : (it.danger ? g_theme.danger : g_theme.ink);
                if (wchar_t glyph = MenuGlyph(it.cmdId); glyph && g_pop.d2d.iconFont) {
                    br->SetColor(inkCol.d2d());
                    rt->DrawTextW(&glyph, 1, g_pop.d2d.iconFont.Get(),
                                  D2D1::RectF(rr.left+5, rr.top, rr.left+27, rr.bottom), br);
                }
                float rightEdge = rr.right - 10.0f;
                if (!it.shortcut.empty()) {
                    float sw = g_pop.d2d.measure(it.shortcut, g_pop.d2d.fontSmall.Get()) + 6.0f;
                    br->SetColor(g_theme.muted.d2d());
                    rt->DrawTextW(it.shortcut.c_str(), (UINT32)it.shortcut.size(), g_pop.d2d.fontSmallRight.Get(),
                                  D2D1::RectF(rr.right - 10.0f - sw, rr.top, rr.right - 10.0f, rr.bottom), br);
                    rightEdge -= sw + 14.0f;
                }
                if (it.checked) {
                    DrawCheckMark(rt, br, rightEdge - 5, (rr.top+rr.bottom)*.5f, inkCol);
                    rightEdge -= 18;
                }
                br->SetColor(inkCol.d2d());
                rt->DrawTextW(it.label.c_str(), (UINT32)it.label.size(), g_pop.d2d.fontTitle.Get(),
                              D2D1::RectF(rr.left + 34.0f, rr.top, (std::max)(rr.left + 36.0f, rightEdge), rr.bottom), br);
                y += 29.0f;
            }
            if (rt->EndDraw() == D2DERR_RECREATE_TARGET) g_pop.d2d.releaseTarget();
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tme);
        float mx = ToDip(GET_X_LPARAM(lp)), my = ToDip(GET_Y_LPARAM(lp));
        int nh = -1;
        for (size_t i = 0; i < g_pop.itemRects.size(); ++i) {
            if (!g_pop.items[i].enabled || g_pop.items[i].separator) continue;
            const auto& r = g_pop.itemRects[i];
            if (mx >= r.left && mx <= r.right && my >= r.top && my <= r.bottom) { nh = (int)i; break; }
        }
        if (nh != g_pop.hover) { g_pop.hover = nh; InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    }
    case WM_MOUSELEAVE:
        g_pop.hover = -1; g_pop.pressed = false;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        g_pop.pressed = true;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_LBUTTONUP: {
        g_pop.pressed = false;
        float mx = ToDip(GET_X_LPARAM(lp)), my = ToDip(GET_Y_LPARAM(lp));
        int hit = -1;
        for (size_t i = 0; i < g_pop.itemRects.size(); ++i) {
            if (!g_pop.items[i].enabled || g_pop.items[i].separator) continue;
            const auto& r = g_pop.itemRects[i];
            if (mx >= r.left && mx <= r.right && my >= r.top && my <= r.bottom) { hit = (int)i; break; }
        }
        if (hit >= 0) {
            int cmdId = g_pop.items[hit].cmdId;
            int tabId = g_pop.ctxTabId;
            std::wstring grpId = g_pop.ctxGroupId;
            HidePopupOverlay();
            OnPopupCommand(cmdId, tabId, grpId);
        } else {
            HidePopupOverlay();
        }
        return 0;
    }
    case WM_KEYDOWN: {
        if (wp == VK_ESCAPE) { HidePopupOverlay(); return 0; }
        if (wp == VK_DOWN || wp == VK_UP) {
            int dir = (wp == VK_DOWN) ? 1 : -1;
            int n = (int)g_pop.items.size();
            if (n > 0) {
                int idx = g_pop.hover < 0 ? (dir > 0 ? -1 : 0) : g_pop.hover;
                for (int tries = 0; tries < n; ++tries) {
                    idx = (idx + dir + n) % n;
                    if (!g_pop.items[idx].separator && g_pop.items[idx].enabled) { g_pop.hover = idx; break; }
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        if (wp == VK_RETURN && g_pop.hover >= 0 && g_pop.hover < (int)g_pop.items.size()) {
            const auto& it = g_pop.items[g_pop.hover];
            if (it.enabled && !it.separator) {
                int cmdId = it.cmdId, tabId = g_pop.ctxTabId;
                std::wstring grpId = g_pop.ctxGroupId;
                HidePopupOverlay();
                OnPopupCommand(cmdId, tabId, grpId);
            }
            return 0;
        }
        return 0;
    }
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && g_pop.visible) {
            HidePopupOverlay();
        }
        return 0;
    case WM_DESTROY:
        g_pop.d2d.releaseTarget();
        g_pop.d2d.hwnd = nullptr;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void EnsurePopupWindow() {
    if (g_pop.d2d.hwnd) return;
    WNDCLASSW wc{};
    wc.lpfnWndProc = PopupWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kPopupClass;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    g_pop.d2d.hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kPopupClass, L"", WS_POPUP,
        0, 0, 200, 100, g_hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
}

static void ShowPopupMenuAt(POINT screenPt, bool alignRight,
                            std::vector<search_chrome::PopupMenuItem> items,
                            int ctxTabId = -1, const std::wstring& ctxGroupId = L"") {
    if ((g_bench && !g_testInput) || g_closing || items.empty()) return;
    HideHint();
    HideSuggestOverlay();
    EnsurePopupWindow();
    if (!g_pop.d2d.hwnd) return;
    g_pop.d2d.ensureFactories();
    for (auto& item : items) {
        if (auto it = g_prefs.keyEdits.find(item.shortcut); it != g_prefs.keyEdits.end()) item.shortcut = it->second;
    }
    g_pop.items = std::move(items);
    g_pop.hover = -1;
    g_pop.pressed = false;
    g_pop.ctxTabId = ctxTabId;
    g_pop.ctxGroupId = ctxGroupId;

    float maxLabel = 150.0f, maxShort = 0.0f, totalH = 10.0f;
    for (const auto& it : g_pop.items) {
        if (it.separator) { totalH += 9.0f; continue; }
        maxLabel = (std::max)(maxLabel, g_pop.d2d.measure(it.label, g_pop.d2d.fontTitle.Get()));
        if (!it.shortcut.empty())
            maxShort = (std::max)(maxShort, g_pop.d2d.measure(it.shortcut, g_pop.d2d.fontSmall.Get()));
        totalH += 29.0f;
    }
    float dipW = std::clamp(10.0f + 34.0f + 18.0f + maxLabel + (maxShort > 0 ? 20.0f + maxShort : 0.0f) + 14.0f, 192.0f, 440.0f);
    int pw = Px(dipW), ph = Px(totalH);

    HMONITOR mon = MonitorFromPoint(screenPt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    int x = alignRight ? (screenPt.x - pw) : screenPt.x;
    int y = screenPt.y;
    if (x + pw > mi.rcWork.right - 6) x = mi.rcWork.right - pw - 6;
    if (x < mi.rcWork.left + 6) x = mi.rcWork.left + 6;
    if (y + ph > mi.rcWork.bottom - 6) y = screenPt.y - ph;
    if (y < mi.rcWork.top + 6) y = mi.rcWork.top + 6;

    ApplyPopupDwm(g_pop.d2d.hwnd);
    g_pop.visible = true;
    SetWindowPos(g_pop.d2d.hwnd, HWND_TOPMOST, x, y, pw, ph, SWP_SHOWWINDOW | (g_testInput ? SWP_NOACTIVATE : 0));
    InvalidateRect(g_pop.d2d.hwnd, nullptr, FALSE);
    if (!g_testInput) SetFocus(g_pop.d2d.hwnd);
}

static LRESULT CALLBACK SuggestWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_SIZE:
        g_sug.d2d.resize(LOWORD(lp), HIWORD(lp));
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd, &ps);
        if (g_sug.d2d.ensureTarget()) {
            auto* rt = g_sug.d2d.rt.Get();
            auto* br = g_sug.d2d.brush.Get();
            auto sz = rt->GetSize();
            rt->BeginDraw();
            rt->Clear(g_theme.ground.d2d());
            float y = 5.0f;
            for (size_t i = 0; i < g_suggestItems.size(); ++i) {
                const auto& it = g_suggestItems[i];
                D2D1_RECT_F rr = D2D1::RectF(5.0f, y, sz.width - 5.0f, y + 32.0f);
                bool sel = ((int)i == g_sug.selected);
                bool hov = ((int)i == g_sug.hover);
                if (sel || hov) {
                    br->SetColor((sel ? g_theme.wash : g_theme.hover).d2d());
                    rt->FillRoundedRectangle(D2D1::RoundedRect(rr, 7.0f, 7.0f), br);
                }
                std::wstring badge;
                switch (it.kind) {
                case search::SuggestionKind::OpenTab: badge = L"Switch"; break;
                case search::SuggestionKind::Bookmark: badge = L"Bookmark"; break;
                case search::SuggestionKind::History: badge = L"History"; break;
                case search::SuggestionKind::Command: badge = L"Command"; break;
                case search::SuggestionKind::DirectUrl: badge = L"Open"; break;
                case search::SuggestionKind::SearchQuery: badge = L"Search"; break;
                }
                float badgeW = 58.0f;
                br->SetColor(g_theme.muted.d2d());
                rt->DrawTextW(badge.c_str(), (UINT32)badge.size(), g_sug.d2d.fontSmallRight.Get(),
                              D2D1::RectF(rr.right - badgeW - 8.0f, rr.top, rr.right - 8.0f, rr.bottom), br);
                br->SetColor((sel ? g_theme.ink : g_theme.muted).d2d());
                rt->DrawTextW(it.title.c_str(), (UINT32)it.title.size(), g_sug.d2d.fontTitle.Get(),
                              D2D1::RectF(rr.left + 10.0f, rr.top, (std::max)(rr.left + 12.0f, rr.right - badgeW - 14.0f), rr.bottom), br);
                y += 34.0f;
            }
            if (rt->EndDraw() == D2DERR_RECREATE_TARGET) g_sug.d2d.releaseTarget();
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_MOUSEMOVE: {
        float my = ToDip(GET_Y_LPARAM(lp));
        int nh = (int)((my - 5.0f) / 34.0f);
        if (nh < 0 || nh >= (int)g_suggestItems.size()) nh = -1;
        if (nh != g_sug.hover) { g_sug.hover = nh; InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        float my = ToDip(GET_Y_LPARAM(lp));
        int hit = (int)((my - 5.0f) / 34.0f);
        if (hit >= 0 && hit < (int)g_suggestItems.size()) {
            ExecuteSuggestion(hit);
        }
        return 0;
    }
    case WM_DESTROY:
        g_sug.d2d.releaseTarget();
        g_sug.d2d.hwnd = nullptr;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void EnsureSuggestWindow() {
    if (g_sug.d2d.hwnd) return;
    WNDCLASSW wc{};
    wc.lpfnWndProc = SuggestWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kSuggestClass;
    wc.hCursor = LoadCursor(nullptr, IDC_HAND);
    RegisterClassW(&wc);
    g_sug.d2d.hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST, kSuggestClass, L"", WS_POPUP,
        0, 0, 200, 100, g_hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
}

} // namespace overlay

static void HidePopupOverlay() {
    if (overlay::g_pop.visible) {
        overlay::g_pop.visible = false;
        overlay::g_pop.lastHideTick = GetTickCount();
        if (overlay::g_pop.d2d.hwnd) ShowWindow(overlay::g_pop.d2d.hwnd, SW_HIDE);
    }
    g_chrome.showPopup = false;
}

static void HideSuggestOverlay() {
    overlay::g_sug.visible = false;
    g_chrome.showSuggestions = false;
    if (overlay::g_sug.d2d.hwnd) ShowWindow(overlay::g_sug.d2d.hwnd, SW_HIDE);
}

static void PositionSuggestOverlay() {
    if (!g_addrEditing || g_suggestItems.empty() || (g_bench && !g_testInput) || g_closing) {
        HideSuggestOverlay();
        return;
    }
    overlay::EnsureSuggestWindow();
    if (!overlay::g_sug.d2d.hwnd) return;
    const auto& ap = g_suggestionAnchor;
    POINT pt{Px(ap.left), Px(ap.bottom + 4.0f)};
    ClientToScreen(g_hwnd, &pt);
    float dipW = (std::max)(ap.right - ap.left, g_centerEditing ? 150.0f : 340.0f);
    float dipH = 10.0f + (float)g_suggestItems.size() * 34.0f;
    int pw = Px(dipW), ph = Px(dipH);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    if (pt.y + ph > mi.rcWork.bottom - 6) {
        POINT above{0, Px(ap.top - 4)};
        ClientToScreen(g_hwnd, &above);
        if (above.y - ph >= mi.rcWork.top) pt.y = above.y - ph;
        else ph = (std::max)(1L, mi.rcWork.bottom - pt.y - 6);
    }
    if (pt.x + pw > mi.rcWork.right - 6) pt.x = mi.rcWork.right - pw - 6;
    if (pt.x < mi.rcWork.left + 6) pt.x = mi.rcWork.left + 6;
    overlay::ApplyPopupDwm(overlay::g_sug.d2d.hwnd);
    overlay::g_sug.visible = true;
    SetWindowPos(overlay::g_sug.d2d.hwnd, HWND_TOPMOST, pt.x, pt.y, pw, ph, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(overlay::g_sug.d2d.hwnd, nullptr, FALSE);
}

// ------------------------------------------------------------------ Crisp theme-matched Group Rename dialog
struct PromptDialogState {
    HWND hwnd = nullptr;
    HWND edit = nullptr;
    std::wstring result;
    bool accepted = false;
    bool done = false;
};

static LRESULT CALLBACK PromptWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<PromptDialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        st = reinterpret_cast<PromptDialogState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
        SetTextColor((HDC)wp, g_theme.editInk);
        SetBkColor((HDC)wp, g_theme.frameRgb);
        return (LRESULT)(GetStockObject(NULL_BRUSH));
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, g_theme.editInk);
        SetBkColor((HDC)wp, g_theme.groundRgb);
        return (LRESULT)g_editBrush;
    case WM_ERASEBKGND: {
        RECT rc{}; GetClientRect(hwnd, &rc);
        HBRUSH br = CreateSolidBrush(g_theme.frameRgb);
        FillRect((HDC)wp, &rc, br);
        DeleteObject(br);
        return 1;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK && st) {
            wchar_t buf[128]{};
            GetWindowTextW(st->edit, buf, 128);
            st->result = buf;
            st->accepted = true;
            st->done = true;
            DestroyWindow(hwnd);
        } else if (LOWORD(wp) == IDCANCEL && st) {
            st->done = true;
            DestroyWindow(hwnd);
        }
        return 0;
    case WM_CLOSE:
        if (st) st->done = true;
        DestroyWindow(hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static bool PromptTextDialog(const std::wstring& title, const std::wstring& initial, std::wstring& outText) {
    static bool s_reg = false;
    if (!s_reg) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = PromptWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"SearchPromptDlg";
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        RegisterClassW(&wc);
        s_reg = true;
    }
    PromptDialogState st;
    RECT pr{}; GetWindowRect(g_hwnd, &pr);
    int w = Px(320), h = Px(132);
    int x = (pr.left + pr.right - w) / 2, y = (pr.top + pr.bottom - h) / 2;
    st.hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME, L"SearchPromptDlg", title.c_str(),
                              WS_POPUP | WS_CAPTION | WS_SYSMENU, x, y, w, h, g_hwnd, nullptr, GetModuleHandleW(nullptr), &st);
    if (!st.hwnd) return false;
    BOOL dark = g_theme.dark ? TRUE : FALSE;
    DwmSetWindowAttribute(st.hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    DWORD corner = 2;
    DwmSetWindowAttribute(st.hwnd, 33, &corner, sizeof(corner));
    st.edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", initial.c_str(), WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                              Px(14), Px(16), w - Px(42), Px(26), st.hwnd, (HMENU)100, GetModuleHandleW(nullptr), nullptr);
    HWND okBtn = CreateWindowExW(0, L"BUTTON", L"Save", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                                 w - Px(168), Px(54), Px(72), Px(28), st.hwnd, (HMENU)IDOK, GetModuleHandleW(nullptr), nullptr);
    HWND cancelBtn = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE,
                                     w - Px(90), Px(54), Px(72), Px(28), st.hwnd, (HMENU)IDCANCEL, GetModuleHandleW(nullptr), nullptr);
    if (g_editFont) {
        SendMessageW(st.edit, WM_SETFONT, (WPARAM)g_editFont, TRUE);
        SendMessageW(okBtn, WM_SETFONT, (WPARAM)g_editFont, TRUE);
        SendMessageW(cancelBtn, WM_SETFONT, (WPARAM)g_editFont, TRUE);
    }
    EnableWindow(g_hwnd, FALSE);
    ShowWindow(st.hwnd, SW_SHOW);
    SetFocus(st.edit);
    SendMessageW(st.edit, EM_SETSEL, 0, -1);
    MSG msg{};
    while (!st.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            SendMessageW(st.hwnd, WM_COMMAND, IDCANCEL, 0);
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            SendMessageW(st.hwnd, WM_COMMAND, IDOK, 0);
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    EnableWindow(g_hwnd, TRUE);
    SetForegroundWindow(g_hwnd);
    if (st.accepted) outText = st.result;
    return st.accepted;
}

// ------------------------------------------------------------------ SAPPION Password Manager
// Native dialog, reachable only after Windows Hello verification. Passwords
// stay DPAPI-sealed in the per-profile store; the dialog reveals a selection
// into a masked edit only for this verified session and wipes it on close.
static bool VerifyHelloGate(std::wstring& failToast) {
    switch (search::PasswordVault::verifyUserWithHello(
                g_hwnd, L"Verify your identity to use SAPPION Password Manager.")) {
        case search::HelloStatus::Verified: return true;
        case search::HelloStatus::Cancelled:
            failToast = L"Verification cancelled."; return false;
        case search::HelloStatus::Unavailable:
            failToast = L"Windows Hello is not available. Set up a PIN, fingerprint or face in Windows Settings, then try again.";
            return false;
        default:
            failToast = L"Windows verification failed. Try again."; return false;
    }
}

// ------------------------------------------------------------------ Animation pacer helpers
static void KickAnimation() {
    if (!g_hwnd || g_closing || g_bench) return;
    if (!g_prefs.shouldAnimate() || search_chrome::Renderer::osReducedMotion()) return;
    g_framePacer.requestFrame();
}

// ------------------------------------------------------------------ Chrome state & layout
static RECT DipToPxRect(D2D1_RECT_F r) {
    return {Px(r.left), Px(r.top), (std::max)(Px(r.left) + 1, Px(r.right)), (std::max)(Px(r.top) + 1, Px(r.bottom))};
}

static void RebuildQuickItems() {
    g_chrome.quickItems.clear();
    g_quickTargets.clear();
    std::wstring q = g_chrome.quickQuery;

    auto push = [&](const std::wstring& title, const std::wstring& sub, QuickTarget tgt) {
        if (!q.empty() && !ContainsIgnoreCase(title, q) && !ContainsIgnoreCase(sub, q)) return;
        g_chrome.quickItems.push_back({title, sub});
        g_quickTargets.push_back(std::move(tgt));
    };

    const bool privateMode = ActiveTab() && ActiveTab()->isPrivate;
    for (const auto& t : g_tabs) {
        if (privateMode != t->isPrivate) continue;
        std::wstring title = t->title.empty() ? L"New tab" : t->title;
        std::wstring sub = t->isPrivate ? (L"Private · " + search::PrettyUrl(t->url)) : search::PrettyUrl(t->url);
        QuickTarget qt; qt.kind = QuickTarget::Kind::Tab; qt.tabId = t->id;
        push(title, sub, std::move(qt));
    }
    for (const auto& b : g_bookmarks.items) {
        QuickTarget qt; qt.kind = QuickTarget::Kind::Url; qt.url = b.url;
        push(b.title.empty() ? search::PrettyUrl(b.url) : b.title, L"Bookmark · " + search::PrettyUrl(b.url), std::move(qt));
    }
    for (size_t i = 0; !privateMode && i < g_history.entries.size() && i < 40; ++i) {
        const auto& h = g_history.entries[i];
        QuickTarget qt; qt.kind = QuickTarget::Kind::Url; qt.url = h.url;
        push(h.title.empty() ? search::PrettyUrl(h.url) : h.title, L"History · " + search::PrettyUrl(h.url), std::move(qt));
    }
    struct CmdSpec { const wchar_t* title; const wchar_t* sub; UINT cmd; };
    static constexpr CmdSpec kCmds[] = {
        {L"Settings", L"sappion://settings", CMD_SETTINGS},
        {L"Passwords", L"sappion://settings/passwords", CMD_PASSWORDS},
        {L"Bookmarks", L"sappion://bookmarks", CMD_BOOKMARKS},
        {L"History", L"sappion://history", CMD_HISTORY},
        {L"Downloads", L"sappion://downloads", CMD_DOWNLOADS},
        {L"Extensions", L"sappion://settings/extensions", CMD_EXTENSIONS},
        {L"New private tab", L"Ctrl+Shift+N", CMD_NEW_PRIVATE},
        {L"Toggle Split View", L"Ctrl+Alt+N", CMD_SPLIT_TOGGLE},
        {L"Capture screenshot", L"Ctrl+Shift+X", CMD_CAPTURE_SCREENSHOT},
        {L"Toggle Sidebar / Top tabs", L"Ctrl+Shift+S", CMD_TOGGLE_LAYOUT},
        {L"Reading mode", L"Ctrl+Shift+R", CMD_READER},
        {L"Picture-in-Picture", L"Ctrl+Shift+P", CMD_PIP},
    };
    for (const auto& c : kCmds) {
        QuickTarget qt; qt.kind = QuickTarget::Kind::Command; qt.cmdId = c.cmd;
        push(c.title, g_prefs.shortcut(c.sub), std::move(qt));
    }
    if (g_chrome.quickSelected >= (int)g_chrome.quickItems.size())
        g_chrome.quickSelected = (std::max)(0, (int)g_chrome.quickItems.size() - 1);
}

// SyncChromeAndLayout refreshes snapshots on structural changes. Paint-only
// events (hover, scrolling and animations) reuse them until a model event.
static bool g_chromeDirty = true;
static void MarkChromeDirty() {
    g_chromeDirty = true;
    if (g_hwnd && !g_closing) InvalidateRect(g_hwnd, nullptr, FALSE);
}

static std::wstring InternalAddress(const Tab& t) {
    return L"sappion://" + t.internalRoute +
        (t.internalRoute == L"settings" && !t.internalPage.empty() ? L"/" + t.internalPage : L"");
}

// Bookmark-bar favicons: fetched once per origin from the site's own
// /favicon.ico on a detached thread, then handed to the renderer bitmap
// cache on the UI thread. Failures are not retried (no request storms).
struct FaviconFetchResult {
    std::wstring profile, origin;
    std::vector<uint8_t> bytes;
};
static std::set<std::wstring> g_faviconRequested; // UI thread only
static unsigned g_faviconInFlight = 0;

static std::vector<uint8_t> FetchOriginFavicon(const std::wstring& origin) {
    std::vector<uint8_t> out;
    const bool https = search::StartsWithIgnoreCaseAscii(origin, L"https://");
    std::wstring hostport = origin.substr(origin.find(L"://") + 3);
    const auto colon = hostport.rfind(L':');
    INTERNET_PORT port = https ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT;
    if (colon != std::wstring::npos) {
        port = (INTERNET_PORT)std::clamp(wcstoul(hostport.substr(colon + 1).c_str(), nullptr, 10), 1UL, 65535UL);
        hostport = hostport.substr(0, colon);
    }
    if (hostport.empty()) return out;
    HINTERNET session = WinHttpOpen(L"SAPPION/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return out;
    WinHttpSetTimeouts(session, 3000, 3000, 3000, 3000);
    HINTERNET conn = WinHttpConnect(session, hostport.c_str(), port, 0);
    HINTERNET req = conn ? WinHttpOpenRequest(conn, L"GET", L"/favicon.ico", nullptr, WINHTTP_NO_REFERER,
                                              WINHTTP_DEFAULT_ACCEPT_TYPES,
                                              https ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    if (req && WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(req, nullptr)) {
        DWORD status = 0, size = sizeof(status);
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) &&
            status == 200) {
            for (;;) {
                DWORD avail = 0;
                if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) break;
                if (avail > 512*1024 - out.size()) { out.clear(); break; }
                std::vector<uint8_t> chunk(avail);
                DWORD read = 0;
                if (!WinHttpReadData(req, chunk.data(), avail, &read) || read == 0) break;
                chunk.resize(read);
                out.insert(out.end(), chunk.begin(), chunk.end());
                if (out.size() > 512 * 1024) { out.clear(); break; }
            }
        }
    }
    if (req) WinHttpCloseHandle(req);
    if (conn) WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session);
    return out;
}

static void RequestBookmarkFavicons() {
    if (g_bench || !g_prefs.bookmarksBar || !g_hwnd || g_closing || g_chrome.activePrivate) return;
    // Imported lists may contain thousands of URLs. Only fetch the items
    // actually painted, with a small fixed upper bound on concurrent work.
    const size_t count=(std::min)(g_chrome.visibleBookmarks,g_chrome.barBookmarks.size());
    for (size_t i=0; i<count && g_faviconInFlight<3; ++i) {
        const auto origin=search::perm_detail::NormalizeOrigin(g_chrome.barBookmarks[i].url);
        if (origin.empty() || g_renderer.hasOriginFavicon(origin) || !g_faviconRequested.insert(origin).second) continue;
        ++g_faviconInFlight;
        try {
            std::thread([origin,hwnd=g_hwnd,profile=g_profiles.activeProfileId]() {
                auto result = std::make_unique<FaviconFetchResult>(FaviconFetchResult{profile,origin,FetchOriginFavicon(origin)});
                if (PostMessageW(hwnd,WM_APP_FAVICON,0,reinterpret_cast<LPARAM>(result.get()))) result.release();
            }).detach();
        } catch (const std::system_error&) {
            --g_faviconInFlight;
            break;
        }
    }
}

static void RebuildChromeState() {
    g_chromeDirty = false;
    auto* at = ActiveTab();
    g_chrome.fullscreen = g_fullscreen;
    g_chrome.windowZoomed = g_hwnd ? (IsZoomed(g_hwnd) != FALSE) : false;
    g_chrome.activeLoading = at && at->loading;
    g_chrome.activePrivate = at && at->isPrivate;
    g_chrome.activeInternal = at && at->isInternal;
    g_chrome.activeIsBlank = !at || at->url.empty() || at->url == L"about:blank";
    g_chrome.activeIsPdf = at && at->isPdf;
    g_chrome.activeInsecure = at && at->url.starts_with(L"http://") && !search::IsLoopbackHost(search::HostOfUrl(at->url));
    g_chrome.activeBookmarked = at && !at->url.empty() && g_bookmarks.contains(at->url);
    g_chrome.activeBlockedCount = at ? at->blockedCount : 0;
    g_chrome.centerEditing = g_addrEditing && g_centerEditing;
    g_chrome.addrEditing = g_addrEditing && !g_centerEditing;
    g_chrome.centerText = at && g_chrome.activeIsBlank ? at->centerDraft : L"";
    g_chrome.addrEmpty = !g_addrEdit || GetWindowTextLengthW(g_addrEdit) == 0;
    g_chrome.findEditing = at && !at->findTerm.empty();
    g_chrome.findMatchIndex = at ? at->findMatchIndex : 0;
    g_chrome.findMatchCount = at ? at->findMatchCount : 0;
    g_chrome.animationsEnabled = g_prefs.animationsEnabled;
    g_chrome.reduceMotion = g_prefs.reduceMotion;
    g_chrome.showSuggestions = false; // Rendered in floating SuggestOverlayWnd above WebView2
    g_chrome.showPopup = false;       // Rendered in floating PopupOverlayWnd above WebView2

    if (at) {
        if (at->url == L"about:blank" || at->url.empty()) g_chrome.displayAddress = at->addressDraft;
        else if (at->isInternal) g_chrome.displayAddress = InternalAddress(*at);
        else g_chrome.displayAddress = search::PrettyUrl(at->url);
    } else g_chrome.displayAddress.clear();

    BOOL canBack = FALSE, canFwd = FALSE;
    if (at && at->webview && !at->crashed && !at->phishVisible) {
        at->webview->get_CanGoBack(&canBack);
        at->webview->get_CanGoForward(&canFwd);
    }
    g_chrome.canBack = canBack != FALSE;
    g_chrome.canFwd = canFwd != FALSE;

    // Spaces
    g_chrome.spaces.clear();
    for (const auto& s : g_spaces.spaces) {
        g_chrome.spaces.push_back({s.id, s.name, s.colour, s.id == g_spaces.activeSpaceId});
    }

    // Profiles
    g_chrome.profiles.clear();
    if (auto* ap = g_profiles.active()) {
        g_chrome.activeProfileName = ap->name;
        g_chrome.activeProfileColour = ap->colour;
    }
    for (const auto& p : g_profiles.profiles) {
        g_chrome.profiles.push_back({p.id, p.name, p.colour, p.id == g_profiles.activeProfileId});
    }

    // Tab groups (for active space when spaces enabled)
    g_chrome.groups.clear();
    std::map<std::wstring, int> groupCounts;
    for (const auto& t : g_tabs) {
        if (!t->groupId.empty()) groupCounts[t->groupId]++;
    }
    for (const auto& g : g_tabGroups.groups) {
        if (g_prefs.spacesEnabled && g_spaces.spaces.size() > 1 && g.spaceId != g_spaces.activeSpaceId) continue;
        g_chrome.groups.push_back({g.id, g.name, g.spaceId, g.colour, g.collapsed, groupCounts[g.id]});
    }

    // Visible tabs (space-filtered, respects group collapsed state unless active)
    ++g_chrome.tabRevision;
    g_chrome.anyTabLoading = false;
    g_chrome.tabs.clear();
    for (int i = 0; i < (int)g_tabs.size(); ++i) {
        const auto& t = g_tabs[i];
        if (!IsTabInVisibleSpace(t.get())) continue;
        if (!t->groupId.empty() && i != g_active && t->id != g_splitTabId) {
            if (auto* grp = g_tabGroups.findById(t->groupId); grp && grp->collapsed) continue;
        }
        g_chrome.anyTabLoading |= t->loading;
        g_chrome.tabs.push_back({
            t->id, t->title, t->pageHost(), t->groupId,
            t->isPrivate, t->pinned, t->loading, i == g_active,
            t->id == g_splitTabId, t->asleep || t->discarded, t->playingAudio,
            t->muted, t->crashed, t->isPdf,
            (i == g_active ? 0 : (t->id == g_splitTabId ? 1 : -1)), t->blockedCount,
            search::perm_detail::NormalizeOrigin(t->url)
        });
    }

    // Downloads badge aggregate
    g_chrome.downloads = {};
    if (g_downloadManager) {
        auto snaps = g_downloadManager->snapshot();
        int64_t rx = 0, tot = 0;
        bool allKnown = true;
        for (const auto& d : snaps) {
            if (d.state == search::DownloadState::Downloading || d.state == search::DownloadState::Probing || d.state == search::DownloadState::Queued) {
                g_chrome.downloads.activeCount++;
                rx += d.receivedBytes;
                g_chrome.downloads.speedBps += d.speedBytesPerSec;
                if (d.totalBytes > 0) tot += d.totalBytes;
                else allKnown = false;
            }
        }
        g_chrome.downloads.receivedBytes = rx;
        g_chrome.downloads.totalBytes = (allKnown && tot > 0) ? tot : -1;
        g_chrome.downloads.progress = (allKnown && tot > 0) ? std::clamp((float)rx / (float)tot, 0.0f, 1.0f) : -1.0f;
    }
    for (const auto& d : g_fallbackDownloads) {
        if (d.state == L"downloading") {
            g_chrome.downloads.activeCount++;
            g_chrome.downloads.receivedBytes += d.received;
            if (d.total > 0 && g_chrome.downloads.totalBytes >= 0) g_chrome.downloads.totalBytes += d.total;
        }
    }

    // Crash banner / Phishing interstitial / Permission prompt
    g_chrome.crashBanner = {};
    if (at && at->crashed) {
        g_chrome.crashBanner.visible = true;
        g_chrome.crashBanner.unresponsive = at->unresponsive;
        g_chrome.crashBanner.title = at->unresponsive ? L"This page isn't responding" : L"This tab stopped unexpectedly";
        g_chrome.crashBanner.message = at->unresponsive ? L"You can wait for it to finish, or reload it now." : L"Reload the tab to try again, or close it.";
        g_chrome.crashBanner.primaryLabel = L"Reload tab";
        g_chrome.crashBanner.secondaryLabel = at->unresponsive ? L"Wait" : L"Close tab";
    }

    g_chrome.phishBanner = {};
    if (at && at->phishVisible) {
        g_chrome.phishBanner.visible = true;
        g_chrome.phishBanner.title = L"Deceptive site warning";
        g_chrome.phishBanner.domain = search::HostOfUrl(at->phishPendingUrl);
        g_chrome.phishBanner.reason = at->phishInfo.reason;
    }

    g_chrome.permPrompt = {};
    if (at && g_pendingPerm && g_pendingPerm->tabId == at->id) {
        g_chrome.permPrompt.visible = true;
        g_chrome.permPrompt.host = g_pendingPerm->host;
        g_chrome.permPrompt.permissionLabel = search::PermissionKindLabel(g_pendingPerm->kind);
    }

    if (g_prefs.bookmarksBar) {
        // Minimum chip width is 56 DIPs. Keep one extra item to draw overflow.
        RECT bounds{};
        GetClientRect(g_hwnd,&bounds);
        const auto count=(std::min)(g_bookmarks.items.size(),size_t(ToDip(bounds.right)/56.f)+1);
        g_chrome.barBookmarks.assign(g_bookmarks.items.begin(),g_bookmarks.items.begin()+count);
    } else g_chrome.barBookmarks.clear();

    Tab* sec = g_splitTabId >= 0 ? FindTab(g_splitTabId) : nullptr;
    g_chrome.splitActive = (sec != nullptr && sec != at);

    if (g_chrome.showQuick) RebuildQuickItems();
}

static void SyncChromeAndLayout() {
    if (!g_hwnd || g_closing) return;
    RebuildChromeState();
    RECT rc{};
    if (!GetClientRect(g_hwnd, &rc) || rc.right <= 0 || rc.bottom <= 0) return;

    // Pure layout calculation — NO double D2D render (BUG-16 fix)!
    const auto lay = g_renderer.computeLayout(ToDip(rc.right), ToDip(rc.bottom), g_prefs, g_chrome);

    if (g_addrEdit) {
        if (g_addrEditing && (!g_fullscreen || (g_centerEditing && g_chrome.activeIsBlank))) {
            const bool center = g_centerEditing && lay.homeBox.right > lay.homeBox.left;
            g_suggestionAnchor = center ? lay.homeBox : lay.addrPillRect;
            auto field = center ? lay.homeEdit : lay.addrEditRect;
            RECT er = DipToPxRect(field);
            SetWindowPos(g_addrEdit, HWND_TOP, er.left, er.top, er.right - er.left, er.bottom - er.top, SWP_SHOWWINDOW | SWP_NOACTIVATE);
        } else {
            ShowWindow(g_addrEdit, SW_HIDE);
            HideSuggestOverlay();
        }
    }
    if (g_findEdit) {
        if (g_chrome.findVisible && !g_fullscreen) {
            RECT fr = DipToPxRect(lay.findEditRect);
            SetWindowPos(g_findEdit, HWND_TOP, fr.left, fr.top, fr.right - fr.left, fr.bottom - fr.top, SWP_SHOWWINDOW | SWP_NOACTIVATE);
        } else {
            ShowWindow(g_findEdit, SW_HIDE);
        }
    }

    Tab* at = ActiveTab();
    Tab* sec = (g_chrome.splitActive && g_splitTabId >= 0) ? FindTab(g_splitTabId) : nullptr;
    RECT pRect = DipToPxRect(lay.primaryWebRect);
    RECT sRect = DipToPxRect(lay.secondaryWebRect);

    // Reserve top strip inside stage so D2D Find Bar never hides behind WebView2 HWND airspace.
    if (g_chrome.findVisible && !g_fullscreen) {
        int shift = Px(search_ui::kFindBarHeight + 16.0f);
        pRect.top = (std::min)(pRect.bottom - 1, pRect.top + shift);
        if (sec) sRect.top = (std::min)(sRect.bottom - 1, sRect.top + shift);
    }

    const bool hideForOverlay = g_chrome.showQuick || (at && (at->crashed || at->phishVisible));
    for (auto& t : g_tabs) {
        if (!t->controller) {
            if (t->pageContainer && IsWindowVisible(t->pageContainer)) ShowWindow(t->pageContainer, SW_HIDE);
            continue;
        }
        // Layout also runs on chrome-only changes. Avoid sending duplicate
        // visibility and sizing calls to every WebView2 controller.
        if (t.get() == at || t.get() == sec || t->pinned) RestoreTabMemory(t.get());
        const bool primary = t.get() == at && !g_chrome.activeIsBlank && !hideForOverlay;
        const bool visible = primary || (sec && t.get() == sec && !g_chrome.showQuick &&
                                          !sec->crashed && !sec->phishVisible);
        if (visible) {
            const RECT& bounds = primary ? pRect : sRect;
            int radius = lay.cards && !sec && !g_fullscreen ? Px(search_ui::kCardRadius - 1) : 0;
            if (!t->lastBounds || !EqualRect(&*t->lastBounds, &bounds) || t->clipRadius != radius) {
                RECT local{0, 0, (std::max)(1L, bounds.right-bounds.left), (std::max)(1L, bounds.bottom-bounds.top)};
                SetWindowPos(t->pageContainer, HWND_BOTTOM, bounds.left, bounds.top, local.right, local.bottom, SWP_NOACTIVATE);
                HRGN clip = radius ? CreateRoundRectRgn(0, 0, local.right+1, local.bottom+1, 2*radius, 2*radius) : nullptr;
                if (!SetWindowRgn(t->pageContainer, clip, TRUE) && clip) DeleteObject(clip);
                t->clipRadius = radius;
                if (SUCCEEDED(t->controller->put_Bounds(local))) t->lastBounds = bounds;
            }
        }
        if (t->visible != visible && SUCCEEDED(t->controller->put_IsVisible(visible))) {
            ShowWindow(t->pageContainer, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
            if (!visible && t->visible.value_or(false) && t.get() != at && t.get() != sec) {
                // Idle time starts at hide, even for long foreground sessions.
                search::TabLifecycleEntry entry;
                if (g_lifecycle.getTab(t->id, entry)) {
                    entry.lastActiveTickMs = t->lastActiveTickMs = GetTickCount64();
                    g_lifecycle.upsertTab(entry);
                }
            }
            t->visible = visible;
        } else if (visible && t->pageContainer && !IsWindowVisible(t->pageContainer)) {
            // Containers are hidden for the duration of a sidebar/split drag;
            // the release sync lands here and puts the page back exactly once.
            ShowWindow(t->pageContainer, SW_SHOWNOACTIVATE);
        }
    }
    UpdateLifecycleSweepTimer();

    if (g_addrEditing) PositionSuggestOverlay();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void StopVoice();
static void BeginAddressEdit(bool selectAll = true, bool center = false) {
    StopVoice();
    overlay::HideHint();
    if ((g_fullscreen && !(center && g_chrome.activeIsBlank)) || !g_addrEdit) return;
    HidePopupOverlay();
    HideSuggestOverlay();
    g_suggestItems.clear();
    g_chrome.showQuick = false;
    auto* t = ActiveTab();
    const bool blank = t && (t->url.empty() || t->url == L"about:blank");
    g_centerEditing = center && blank;
    g_addrEditing = true;
    std::wstring val = !t ? L"" : g_centerEditing ? t->centerDraft :
        (blank || !t->addressDraft.empty()) ? t->addressDraft : t->isInternal ? InternalAddress(*t) : t->url;
    g_settingEditorText = true;
    SetWindowTextW(g_addrEdit, val.c_str());
    SendMessageW(g_addrEdit, EM_EMPTYUNDOBUFFER, 0, 0);
    g_settingEditorText = false;
    SyncChromeAndLayout();
    SetFocus(g_addrEdit);
    if (selectAll) SendMessageW(g_addrEdit, EM_SETSEL, 0, -1);
    else SendMessageW(g_addrEdit, EM_SETSEL, (WPARAM)val.size(), (LPARAM)val.size());
    if (!val.empty() && (blank || !t->addressDraft.empty())) UpdateSuggestionsFromEdit();
    KickAnimation();
}

static void EndAddressEdit() {
    if (!g_addrEditing) return;
    g_addrEditing = false;
    HideSuggestOverlay();
    SyncChromeAndLayout();
    KickAnimation();
}

// Windows in-process speech recognition is created only on a mic click.
// No recording or transcript is stored. Recognized text remains editable.
static ComPtr<ISpRecognizer> g_voice;
static ComPtr<ISpRecoContext> g_speech;
static ComPtr<ISpRecoGrammar> g_dictation;
static int g_voiceTab = -1;

static void StopVoice() {
    if (g_voiceTab < 0) return;
    KillTimer(g_hwnd, kTimerVoice);
    g_voiceTab = -1;
    g_chrome.listening = false;
    g_chrome.voiceLevel = 0;
    if (g_dictation) g_dictation->SetDictationState(SPRS_INACTIVE);
    if (g_voice) g_voice->SetRecoState(SPRST_INACTIVE_WITH_PURGE);
    g_dictation.Reset();
    g_speech.Reset();
    g_voice.Reset();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void StartVoice() {
    auto* t = ActiveTab();
    if (!t || g_bench || g_chrome.listening) return;
    if (!g_chrome.activeIsBlank) {
        SetToast(L"Dictation works on a new tab — open one, then tap the microphone.");
        return;
    }
    EndAddressEdit();
    SetFocus(g_hwnd);
    g_voiceTab = t->id;
    ComPtr<ISpObjectTokenCategory> inputs;
    ComPtr<ISpObjectToken> mic;
    PWSTR tokenId = nullptr;
    const ULONGLONG events = SPFEI(SPEI_RECOGNITION) | SPFEI(SPEI_SR_AUDIO_LEVEL) | SPFEI(SPEI_FALSE_RECOGNITION);
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_SpInprocRecognizer,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&g_voice))) &&
        SUCCEEDED(CoCreateInstance(CLSID_SpObjectTokenCategory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&inputs))) &&
        SUCCEEDED(inputs->SetId(SPCAT_AUDIOIN, FALSE)) && SUCCEEDED(inputs->GetDefaultTokenId(&tokenId)) &&
        SUCCEEDED(CoCreateInstance(CLSID_SpObjectToken,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&mic))) && SUCCEEDED(mic->SetId(nullptr,tokenId,FALSE)) &&
        SUCCEEDED(g_voice->SetInput(mic.Get(),TRUE)) && SUCCEEDED(g_voice->CreateRecoContext(&g_speech)) &&
        SUCCEEDED(g_speech->SetNotifyWindowMessage(g_hwnd, WM_APP_VOICE, 0, 0)) &&
        SUCCEEDED(g_speech->SetInterest(events,events)) && SUCCEEDED(g_speech->CreateGrammar(1,&g_dictation)) &&
        SUCCEEDED(g_dictation->LoadDictation(nullptr,SPLO_STATIC)) &&
        SUCCEEDED(g_dictation->SetDictationState(SPRS_ACTIVE)) &&
        SUCCEEDED(g_voice->SetRecoState(SPRST_ACTIVE));
    CoTaskMemFree(tokenId);
    if (!ok || g_voiceTab < 0 || !SetTimer(g_hwnd,kTimerVoice,20000,nullptr)) {
        StopVoice();
        SetToast(L"Check your microphone and installed Windows speech language.");
        return;
    }
    g_chrome.listening = true;
    SetToast(L"Listening — speak now, or tap the microphone to stop.");
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void VoiceEvent() {
    SPEVENT ev{};
    ULONG count = 0;
    while (g_speech && g_speech->GetEvents(1,&ev,&count)==S_OK && count) {
        const bool result = ev.eEventId == SPEI_RECOGNITION || ev.eEventId == SPEI_FALSE_RECOGNITION;
        std::wstring phrase;
        if (ev.eEventId == SPEI_SR_AUDIO_LEVEL) {
            g_chrome.voiceLevel = std::clamp((float)ev.wParam/100.f,0.f,1.f);
            if (ev.wParam > 3 && g_hwnd) SetTimer(g_hwnd, kTimerVoice, 20000, nullptr); // real audio extends the session
            InvalidateRect(g_hwnd, nullptr, FALSE);
        } else if (ev.eEventId == SPEI_RECOGNITION && ev.lParam) {
            PWSTR words = nullptr;
            auto* recognition = reinterpret_cast<ISpRecoResult*>(ev.lParam);
            if (SUCCEEDED(recognition->GetText((ULONG)SP_GETWHOLEPHRASE,(ULONG)SP_GETWHOLEPHRASE,TRUE,&words,nullptr)) && words)
                phrase = words;
            CoTaskMemFree(words);
        }
        if (ev.elParamType == SPET_LPARAM_IS_OBJECT && ev.lParam) reinterpret_cast<IUnknown*>(ev.lParam)->Release();
        if (!result) continue;
        // False recognitions and empty phrases are noise endpoints, not the
        // end of dictation: keep listening until the user stops or times out.
        if (phrase.empty()) continue;
        auto* t = ActiveTab();
        const bool current = t && t->id == g_voiceTab && g_chrome.activeIsBlank;
        StopVoice();
        if (!current) return;
        if (!t->centerDraft.empty()) phrase.insert(0,1,L' ');
        BeginAddressEdit(false,true);
        SendMessageW(g_addrEdit,EM_REPLACESEL,TRUE,(LPARAM)phrase.c_str());
        UpdateSuggestionsFromEdit();
        return;
    }
}

// ------------------------------------------------------------------ Fullscreen
static void SetFullscreen(bool full) {
    if (g_bench || full == g_fullscreen || !g_hwnd) return;
    HidePopupOverlay();
    HideSuggestOverlay();
    if (full) {
        g_beforeFs.length = sizeof(g_beforeFs);
        GetWindowPlacement(g_hwnd, &g_beforeFs);
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi);
        g_beforeFsStyle = GetWindowLongPtrW(g_hwnd, GWL_STYLE);
        g_fullscreen = true;
        g_addrEditing = false;
        SetWindowLongPtrW(g_hwnd, GWL_STYLE, g_beforeFsStyle & ~WS_OVERLAPPEDWINDOW);
        SetWindowPos(g_hwnd, nullptr, mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    } else {
        g_fullscreen = false;
        SetWindowLongPtrW(g_hwnd, GWL_STYLE, g_beforeFsStyle);
        SetWindowPos(g_hwnd, nullptr, 0, 0, 0, 0, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED);
        SetWindowPlacement(g_hwnd, &g_beforeFs);
    }
    SyncChromeAndLayout();
}

// ------------------------------------------------------------------ Autocomplete
static void UpdateSuggestionsFromEdit() {
    if ((g_bench && !g_testInput) || !g_addrEdit || !g_addrEditing) { HideSuggestOverlay(); return; }
    wchar_t buf[4096]{};
    GetWindowTextW(g_addrEdit, buf, (int)std::size(buf));
    std::wstring q(buf);
    if (q.empty()) { g_suggestItems.clear(); HideSuggestOverlay(); return; }

    std::vector<search::OpenTabEntry> openTabs;
    openTabs.reserve(g_tabs.size());
    const bool privateMode = ActiveTab() && ActiveTab()->isPrivate;
    for (const auto& t : g_tabs) {
        if (privateMode != t->isPrivate) continue;
        openTabs.push_back({t->id, t->title, t->url, t->pinned, t->isPrivate});
    }
    static const std::vector<search::CommandEntry> kCommands = {
        {L"settings", L"Settings", L"preferences config"},
        {L"passwords", L"Passwords", L"credentials logins"},
        {L"bookmarks", L"Bookmarks", L"saved favorites"},
        {L"history", L"History", L"recent pages"},
        {L"downloads", L"Downloads", L"files"},
        {L"extensions", L"Extensions", L"chrome mv3 addons"},
        {L"screenshot", L"Capture Screenshot", L"png capture"},
    };
    static const search::HistoryStore noHistory{};
    g_suggestItems = search::buildSuggestions(
        q, openTabs, g_bookmarks, privateMode ? noHistory : g_history, kCommands, 8,
        g_prefs.searchEngine, g_prefs.searchCustom, g_prefs.customEngines);
    overlay::g_sug.selected = 0;
    overlay::g_sug.hover = -1;
    PositionSuggestOverlay();
}

static void ExecuteSuggestion(int index) {
    if (index < 0 || index >= (int)g_suggestItems.size()) return;
    auto item = g_suggestItems[index];
    if (auto* tab = ActiveTab()) (g_centerEditing ? tab->centerDraft : tab->addressDraft).clear();
    EndAddressEdit();
    switch (item.kind) {
    case search::SuggestionKind::OpenTab: {
        int ti = FindTabIndex(item.tabId);
        if (ti >= 0) SelectTab(ti);
        else NavigateActive(item.target);
        break;
    }
    case search::SuggestionKind::Command:
        if (item.target == L"settings") OpenInternalPage(L"settings");
        else if (item.target == L"passwords") OpenInternalPage(L"settings", L"passwords");
        else if (item.target == L"bookmarks") OpenInternalPage(L"bookmarks");
        else if (item.target == L"history") OpenInternalPage(L"history");
        else if (item.target == L"downloads") OpenInternalPage(L"downloads");
        else if (item.target == L"extensions") OpenInternalPage(L"settings", L"extensions");
        else if (item.target == L"screenshot") HandleCommand(CMD_CAPTURE_SCREENSHOT);
        break;
    default:
        NavigateActive(item.target);
        break;
    }
}

// ------------------------------------------------------------------ Internal HTML setup
static bool EnsureInternalHostFiles() {
    if (!g_internalPageVersion.empty()) return true;
    fs::path dir = g_dataDir / L"internal";
    std::error_code ec;
    fs::create_directories(dir, ec);
    auto page = search_pages::kInternalHtmlStr();
    // Static catalog only. User overrides arrive as structured preferences,
    // never interpolated into HTML or executable JavaScript.
    auto catalog = search::Json::makeObj();
    auto& rows = catalog.obj["bindings"] = search::Json::makeArr();
    for (const auto& b : search::keys::bindings) {
        auto row = search::Json::makeObj();
        row.obj["name"] = search::Json::makeWStr(b.name);
        row.obj["original"] = search::Json::makeWStr(b.original);
        rows.arr.push_back(std::move(row));
    }
    auto& choices = catalog.obj["keyChoices"] = search::Json::makeArr();
    for (const auto& [code, key] : search::keys::choices()) choices.arr.push_back(search::Json::makeWStr(key));
    const auto keyPos = page.find("__SAPPION_KEYS__");
    auto data = catalog.dump();
    if (keyPos == page.npos) return false;
    for (size_t pos=0; (pos=data.find_first_of("<&",pos))!=data.npos; ++pos)
        data.replace(pos,1,data[pos]=='<' ? "&lt;" : "&amp;");
    page.replace(keyPos, sizeof("__SAPPION_KEYS__")-1, data);
    const auto nonce = search::WideToUtf8(GenerateNonce());
    if (nonce.size() < 24) return false;
    for (size_t i = 0; (i = page.find("__SEARCH_NONCE__", i)) != std::string::npos; i += nonce.size())
        page.replace(i, sizeof("__SEARCH_NONCE__") - 1, nonce);
    if (!search::WriteFileAtomic(dir / L"index.html", page)) return false;
    g_internalPageVersion = GenerateNonce(); // independent of the CSP nonce
    return !g_internalPageVersion.empty();
}

static void ParseInternalUrl(const std::wstring& url, std::wstring& outRoute, std::wstring& outPage) {
    outRoute = L"settings";
    outPage = g_prefs.lastSettingsPage.empty() ? L"general" : g_prefs.lastSettingsPage;
    std::wstring u = url;
    if (search::EqualsIgnoreCaseAscii(u, L"chrome://extensions")) { outRoute = L"settings"; outPage = L"extensions"; return; }
    if (search::StartsWithIgnoreCaseAscii(u, L"sappion://")) u.erase(0, 10);
    else if (search::StartsWithIgnoreCaseAscii(u, L"search://")) u.erase(0, 9);
    else return;
    auto slash = u.find(L'/');
    if (slash == std::wstring::npos) {
        outRoute = u.empty() ? L"settings" : u;
    } else {
        outRoute = u.substr(0, slash);
        std::wstring detail = u.substr(slash + 1);
        while (!detail.empty() && detail.back() == L'/') detail.pop_back();
        if (!detail.empty()) outPage = detail;
    }
    if (outRoute == L"passwords") { outRoute = L"settings"; outPage = L"passwords"; }
    if (outRoute == L"release-notes") { outRoute = L"settings"; outPage = L"whatsNew"; }
}

static std::wstring InternalTitleFor(const std::wstring& route) {
    if (route == L"bookmarks") return L"Bookmarks";
    if (route == L"history") return L"History";
    if (route == L"downloads") return L"Downloads";
    if (route == L"passwords") return L"Passwords";
    if (route == L"archive") return L"Archived Tabs";
    if (route == L"import") return L"Bring Things Over";
    return L"Settings";
}

// ------------------------------------------------------------------ On-demand memory snapshot
static bool IncludeOwnedDescendants(std::set<DWORD>& ids) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    bool treeOk = false;
    if (snapshot != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W entry{sizeof(PROCESSENTRY32W)};
        std::vector<std::pair<DWORD, DWORD>> edges;
        if (Process32FirstW(snapshot, &entry)) {
            do {
                if (entry.th32ProcessID && entry.th32ParentProcessID)
                    edges.emplace_back(entry.th32ParentProcessID, entry.th32ProcessID);
            } while (Process32NextW(snapshot, &entry));
            treeOk = GetLastError() == ERROR_NO_MORE_FILES;
        }
        CloseHandle(snapshot);
        bool changed;
        do {
            changed = false;
            for (auto [parent, child] : edges)
                if (ids.contains(parent) && ids.insert(child).second) changed = true;
        } while (changed);
    }
    return treeOk;
}

static search::Json BuildMemoryJsonObj() {
    std::set<DWORD> ids{GetCurrentProcessId()};
    uint64_t shellBytes = 0;
    ComPtr<ICoreWebView2Environment8> e8;
    ComPtr<ICoreWebView2ProcessInfoCollection> infos;
    if (g_env && SUCCEEDED(g_env.As(&e8)) && SUCCEEDED(e8->GetProcessInfos(&infos))) {
        UINT32 n = 0; infos->get_Count(&n);
        for (UINT32 i = 0; i < n; ++i) {
            ComPtr<ICoreWebView2ProcessInfo> item; INT32 pid = 0;
            if (SUCCEEDED(infos->GetValueAtIndex(i, &item)) && SUCCEEDED(item->get_ProcessId(&pid)) && pid > 0)
                ids.insert((DWORD)pid);
        }
    }
    const bool snapshotOk = IncludeOwnedDescendants(ids);
    uint64_t commit = 0, privateWS = 0, workingSet = 0;
    int counted = 0;
    for (DWORD pid : ids) {
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, pid);
        if (!h) continue;
        PROCESS_MEMORY_COUNTERS_EX2 m{}; m.cb = sizeof(m);
        if (K32GetProcessMemoryInfo(h, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof(m))) {
            commit += m.PrivateUsage;
            privateWS += m.PrivateWorkingSetSize;
            workingSet += m.WorkingSetSize;
            if (pid == GetCurrentProcessId()) shellBytes = m.PrivateUsage;
            ++counted;
        }
        CloseHandle(h);
    }
    auto mi = search::TabLifecycleManager::detectMemoryInfo();
    search::Json j = search::Json::makeObj();
    j.obj["privateBytes"] = search::Json::makeNum((double)commit);
    j.obj["privateWs"] = search::Json::makeNum((double)privateWS);
    j.obj["workingSetBytes"] = search::Json::makeNum((double)workingSet);
    j.obj["shellBytes"] = search::Json::makeNum((double)shellBytes);
    j.obj["processCount"] = search::Json::makeNum(counted);
    j.obj["partial"] = search::Json::makeBool(!snapshotOk || counted != (int)ids.size());
    j.obj["liveTabs"] = search::Json::makeNum((double)g_lifecycle.liveControllerCount());
    j.obj["budget"] = search::Json::makeNum(g_lifecycle.liveBudget());
    j.obj["ramGb"] = search::Json::makeNum(std::round((double)mi.totalPhysBytes / (1024.0 * 1024.0 * 1024.0)));
    return j;
}

// ------------------------------------------------------------------ WebView2 settings & policies
static COREWEBVIEW2_TRACKING_PREVENTION_LEVEL TrackingLevelFromPref(std::wstring_view level) {
    if (level == L"none") return COREWEBVIEW2_TRACKING_PREVENTION_LEVEL_NONE;
    if (level == L"basic") return COREWEBVIEW2_TRACKING_PREVENTION_LEVEL_BASIC;
    if (level == L"strict") return COREWEBVIEW2_TRACKING_PREVENTION_LEVEL_STRICT;
    return COREWEBVIEW2_TRACKING_PREVENTION_LEVEL_BALANCED;
}

static void ClearInternalHostMapping(Tab* t) {
    if (!t || !t->webview) return;
    ComPtr<ICoreWebView2_3> w3;
    if (SUCCEEDED(t->webview.As(&w3))) {
        w3->ClearVirtualHostNameToFolderMapping(L"search.internal");
    }
}

static bool ApplyWebViewSettings(Tab* t) {
    if (!t || !t->webview) return false;
    ComPtr<ICoreWebView2Settings> s;
    if (FAILED(t->webview->get_Settings(&s)) || !s ||
        FAILED(s->put_AreHostObjectsAllowed(FALSE)) ||
        FAILED(s->put_IsWebMessageEnabled(t->isInternal && !g_bench ? TRUE : FALSE))) return false;
    s->put_AreDevToolsEnabled(!t->isInternal && g_prefs.devToolsEnabled ? TRUE : FALSE);

    // WebView2 shares these two settings across all controllers in the same
    // profile. Opening Settings must not reset them for a normal browsing tab.
    const BOOL save = !t->isPrivate && g_prefs.passwordsSave;
    const BOOL fill = !t->isPrivate && g_prefs.passwordsFill;
    ComPtr<ICoreWebView2Settings4> s4;
    BOOL actualSave = FALSE, actualFill = FALSE;
    if (FAILED(s.As(&s4)) || !s4 ||
        FAILED(s4->put_IsPasswordAutosaveEnabled(save)) ||
        FAILED(s4->put_IsGeneralAutofillEnabled(fill)) ||
        FAILED(s4->get_IsPasswordAutosaveEnabled(&actualSave)) ||
        FAILED(s4->get_IsGeneralAutofillEnabled(&actualFill)) ||
        actualSave != save || actualFill != fill) return false;
    ComPtr<ICoreWebView2Settings7> s7;
    if (SUCCEEDED(s.As(&s7))) {
        COREWEBVIEW2_PDF_TOOLBAR_ITEMS hidden = g_prefs.pdfToolbarEnabled
            ? COREWEBVIEW2_PDF_TOOLBAR_ITEMS_NONE
            : (COREWEBVIEW2_PDF_TOOLBAR_ITEMS)(COREWEBVIEW2_PDF_TOOLBAR_ITEMS_SAVE | COREWEBVIEW2_PDF_TOOLBAR_ITEMS_PRINT |
                                               COREWEBVIEW2_PDF_TOOLBAR_ITEMS_SAVE_AS | COREWEBVIEW2_PDF_TOOLBAR_ITEMS_MORE_SETTINGS);
        s7->put_HiddenPdfToolbarItems(hidden);
    }
    ComPtr<ICoreWebView2Settings8> s8;
    if (SUCCEEDED(s.As(&s8))) {
        s8->put_IsReputationCheckingRequired(g_prefs.smartScreenEnabled ? TRUE : FALSE);
    }
    ComPtr<ICoreWebView2_13> w13;
    ComPtr<ICoreWebView2Profile> prof;
    ComPtr<ICoreWebView2Profile3> prof3;
    if (SUCCEEDED(t->webview.As(&w13)) && SUCCEEDED(w13->get_Profile(&prof)) && prof && SUCCEEDED(prof.As(&prof3))) {
        prof3->put_PreferredTrackingPreventionLevel(TrackingLevelFromPref(g_prefs.trackingPrevention));
    }
    if (t->controller && !t->isInternal) {
        t->controller->put_ZoomFactor(g_prefs.pageZoom);
    }
    return true;
}

static bool ApplyAllTabsSettings() {
    bool applied = true;
    for (auto& t : g_tabs) {
        if (t->webview && !ApplyWebViewSettings(t.get())) applied = false;
    }
    if (!applied) SetToast(L"Browser settings could not be verified. Restart before signing in.");
    return applied;
}

static void InjectCurtainForCurrentHost(Tab* t) {
    if (!t || !t->webview || t->isInternal || g_bench) return;
    std::wstring host = search::CurtainStore::normalizeHost(t->url);
    std::wstring css = g_curtain.cssForHost(host);
    if (css.empty()) return;
    std::string escCss = search::Json::escape(search::WideToUtf8(css));
    std::string js = std::string(search_js::kCurtainSheets) + "\nwindow.__officeSheet('office-veil', " + escCss + ");";
    t->webview->ExecuteScript(search::Utf8ToWide(js).c_str(), nullptr);
}

static void InjectDuskIfEnabled(Tab* t) {
    if (!t || !t->webview || t->isInternal || g_bench) return;
    std::string js = std::string(search_js::kDuskStyleScript) + "(" + (g_prefs.pagesDusk ? "true" : "false") + ");";
    t->webview->ExecuteScript(search::Utf8ToWide(js).c_str(), nullptr);
}

static void ToggleReaderMode(Tab* t) {
    if (!t || !t->webview || t->isInternal || t->url == L"about:blank") return;
    if (t->readerActive) {
        t->readerActive = false;
        t->webview->Reload();
        SetToast(L"Exited reading mode");
        return;
    }
    t->readerActive = true;
    std::string sheetJson = search::Json::escape(search_js::kReaderSheet);
    std::string look = g_prefs.readerFollows ? (IsDarkMode() ? "dark" : "light") : "light";
    std::string js = "(function(){ var sheet=" + sheetJson + "; var readerLook=" + search::Json::escape(look) + ";\n" +
                     search_js::kReaderScriptStr() + "\n})();";
    t->webview->ExecuteScript(search::Utf8ToWide(js).c_str(),
        Callback<ICoreWebView2ExecuteScriptCompletedHandler>([](HRESULT hr, LPCWSTR json) -> HRESULT {
            if (SUCCEEDED(hr) && json && wcscmp(json, L"\"none\"") == 0)
                SetToast(L"No article detected on this page");
            else
                SetToast(std::wstring(L"Reading mode - ") + g_prefs.shortcut(L"Ctrl+Shift+R") + L" to exit");
            return S_OK;
        }).Get());
}

static void TogglePiP(Tab* t) {
    if (!t || !t->webview || t->isInternal) return;
    t->webview->ExecuteScript(search::Utf8ToWide(search_js::kPiPToggleScript).c_str(),
        Callback<ICoreWebView2ExecuteScriptCompletedHandler>([](HRESULT, LPCWSTR json) -> HRESULT {
            std::wstring res = json ? json : L"";
            if (res.find(L"none") != std::wstring::npos) SetToast(L"No video found on this page");
            else if (res.find(L"entered") != std::wstring::npos) SetToast(L"Picture-in-Picture active");
            else if (res.find(L"exit") != std::wstring::npos) SetToast(L"Closed Picture-in-Picture");
            else SetToast(L"PiP unavailable on this video");
            return S_OK;
        }).Get());
}

static void ToggleElementPicker(Tab* t) {
    if (!t || !t->webview || t->isInternal || g_bench) return;
    if (t->pickerActive) {
        std::string escTok = search::Json::escape(search::WideToUtf8(t->pickerNonce));
        t->pickerActive = false;
        t->pickerNonce.clear();
        KillTimer(g_hwnd, kTimerPickerPoll);
        t->webview->ExecuteScript(search::Utf8ToWide(search_js::makePickerStartScript(escTok)).c_str(), nullptr);
        SetToast(L"Element picker cancelled");
        return;
    }
    t->pickerNonce = GenerateNonce();
    t->pickerActive = true;
    std::string escTok = search::Json::escape(search::WideToUtf8(t->pickerNonce));
    t->webview->ExecuteScript(search::Utf8ToWide(search_js::makePickerStartScript(escTok)).c_str(), nullptr);
    SetTimer(g_hwnd, kTimerPickerPoll, 250, nullptr);
    SetToast(L"Click any element to hide · Esc to cancel");
}

static void PollElementPickers() {
    bool anyActive = false;
    for (auto& t : g_tabs) {
        if (!t->pickerActive || !t->webview || t->isInternal) continue;
        anyActive = true;
        int tabId = t->id;
        std::wstring nonce = t->pickerNonce;
        std::string escTok = search::Json::escape(search::WideToUtf8(nonce));
        t->webview->ExecuteScript(
            search::Utf8ToWide(search_js::makePickerPollScript(escTok)).c_str(),
            Callback<ICoreWebView2ExecuteScriptCompletedHandler>([tabId, nonce](HRESULT hr, LPCWSTR json) -> HRESULT {
                auto* tab = FindTab(tabId);
                if (!tab || !tab->pickerActive || tab->pickerNonce != nonce) return S_OK;
                if (FAILED(hr) || !json || wcscmp(json, L"null") == 0) return S_OK;
                search::Json j;
                if (!search::Json::parse(search::WideToUtf8(json), j) || j.type != search::Json::Obj) return S_OK;
                if (j.getBool("cancelled", false)) {
                    tab->pickerActive = false;
                    tab->pickerNonce.clear();
                    SetToast(L"Element picker cancelled");
                    return S_OK;
                }
                std::wstring sel = j.getWStr("selector");
                if (!sel.empty()) {
                    tab->pickerActive = false;
                    tab->pickerNonce.clear();
                    if (search::CurtainStore::isSafeSelector(sel)) {
                        std::wstring host = search::CurtainStore::normalizeHost(tab->url);
                        std::wstring label = j.getWStr("label", sel);
                        if (g_curtain.add(host, sel, label)) {
                            SaveCurtain();
                            InjectCurtainForCurrentHost(tab);
                            SetToast(L"Hidden permanently on " + host);
                        }
                    } else {
                        SetToast(L"Ignored unsafe selector");
                    }
                    return S_OK;
                }
                if (!j.getBool("active", true)) {
                    tab->pickerActive = false;
                    tab->pickerNonce.clear();
                }
                return S_OK;
            }).Get());
    }
    if (!anyActive && g_hwnd) KillTimer(g_hwnd, kTimerPickerPoll);
}

static void CaptureActiveScreenshot() {
    Tab* t = ActiveTab();
    if (!t || !t->webview || g_bench) { SetToast(L"Open a webpage to capture a screenshot"); return; }
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(nullptr, 0));
    if (!stream) { SetToast(L"Failed to allocate screenshot buffer"); return; }
    t->webview->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, stream.Get(),
        Callback<ICoreWebView2CapturePreviewCompletedHandler>([stream](HRESULT hr) -> HRESULT {
            if (FAILED(hr)) { SetToast(L"Screenshot failed"); return S_OK; }
            STATSTG stat{};
            if (FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart == 0) {
                SetToast(L"Screenshot was empty"); return S_OK;
            }
            size_t len = (size_t)stat.cbSize.QuadPart;
            std::vector<uint8_t> bytes(len);
            LARGE_INTEGER zero{};
            stream->Seek(zero, STREAM_SEEK_SET, nullptr);
            ULONG got = 0;
            stream->Read(bytes.data(), (ULONG)len, &got);
            bytes.resize(got);

            const bool doCopy = (g_prefs.screenshotMode == L"copy" || g_prefs.screenshotMode == L"save_and_copy");
            const bool doSave = (g_prefs.screenshotMode == L"save" || g_prefs.screenshotMode == L"save_and_copy");
            if (doCopy) CopyPngToClipboard(bytes);
            if (doSave) {
                SYSTEMTIME st{}; GetLocalTime(&st);
                wchar_t fname[64]{};
                swprintf_s(fname, L"SAPPION-%04d%02d%02d-%02d%02d%02d.png",
                           st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
                fs::path dir = DefaultScreenshotsDir();
                std::error_code ec; fs::create_directories(dir, ec);
                std::string raw(reinterpret_cast<const char*>(bytes.data()), bytes.size());
                if (search::WriteFileAtomic(dir / fname, raw)) {
                    SetToast(doCopy ? L"Screenshot saved & copied to clipboard" : L"Screenshot saved to Pictures\\SAPPION Screenshots");
                } else {
                    SetToast(doCopy ? L"Screenshot copied (save failed)" : L"Failed to save screenshot");
                }
            } else {
                SetToast(L"Screenshot copied to clipboard");
            }
            return S_OK;
        }).Get());
}

// ------------------------------------------------------------------ Internal page hydration & RPC
static search::Json BuildUnifiedDownloadsJson() {
    search::Json arr = search::Json::makeArr();
    if (g_downloadManager) {
        for (const auto& d : g_downloadManager->snapshot()) {
            search::Json j = search::Json::makeObj();
            j.obj["id"] = search::Json::makeNum((double)d.id);
            j.obj["fileName"] = search::Json::makeWStr(d.fileName);
            j.obj["url"] = search::Json::makeWStr(d.url);
            j.obj["path"] = search::Json::makeWStr(d.destPath);
            j.obj["fullPath"] = search::Json::makeWStr(d.destPath);
            j.obj["state"] = search::Json::makeWStr(search::DownloadSnapshot::stateToString(d.state));
            j.obj["total"] = search::Json::makeNum((double)d.totalBytes);
            j.obj["totalBytes"] = search::Json::makeNum((double)d.totalBytes);
            j.obj["received"] = search::Json::makeNum((double)d.receivedBytes);
            j.obj["receivedBytes"] = search::Json::makeNum((double)d.receivedBytes);
            j.obj["speedBps"] = search::Json::makeNum(d.speedBytesPerSec);
            j.obj["etaSeconds"] = search::Json::makeNum((double)d.etaSeconds);
            j.obj["activeConnections"] = search::Json::makeNum(d.activeConnections);
            j.obj["connections"] = search::Json::makeNum(d.totalSegments);
            arr.arr.push_back(std::move(j));
        }
    }
    for (const auto& d : g_fallbackDownloads) {
        search::Json j = d.toJson();
        j.obj["fullPath"] = search::Json::makeWStr(d.path);
        j.obj["totalBytes"] = search::Json::makeNum((double)d.total);
        j.obj["receivedBytes"] = search::Json::makeNum((double)d.received);
        arr.arr.push_back(std::move(j));
    }
    return arr;
}

static bool ResolveValidatedDownloadPath(const search::Json& msg, int64_t& outDmId, std::wstring& outPath) {
    outDmId = 0;
    outPath.clear();
    int64_t reqId = msg.getInt64("id", 0);
    std::wstring reqPath = msg.getWStr("path");

    if (g_downloadManager) {
        for (const auto& d : g_downloadManager->snapshot()) {
            if ((reqId > 0 && d.id == reqId) || (!reqPath.empty() && !d.destPath.empty() && d.destPath == reqPath)) {
                outDmId = d.id;
                outPath = d.destPath;
                return !outPath.empty();
            }
        }
    }
    for (const auto& d : g_fallbackDownloads) {
        if ((reqId > 0 && d.id == reqId) || (!reqPath.empty() && !d.path.empty() && d.path == reqPath)) {
            outPath = d.path;
            return !outPath.empty();
        }
    }
    return false;
}

static bool IsInternalDocument(std::wstring_view src) {
    return src == kInternalHostUrl || src.starts_with(L"https://search.internal/index.html?");
}

static bool TrustedInternalTab(Tab* t, std::wstring_view expected = {}) {
    if (!t || !t->webview || !t->isInternal || t->isPrivate || g_bench) return false;
    PWSTR src = nullptr;
    const HRESULT hr = t->webview->get_Source(&src);
    const bool trusted = SUCCEEDED(hr) && src && IsInternalDocument(src) &&
                         (expected.empty() || expected == src);
    CoTaskMemFree(src);
    return trusted;
}

// The runtime owns extension state per profile. Never replay a shared folder
// registry into another user's profile. Keep WebUI on its own profile so an
// extension matching all URLs cannot run content scripts in Settings.
struct ProfileLease {
    ComPtr<ICoreWebView2Profile> profile;
    ComPtr<ICoreWebView2Controller> temporary;
    ~ProfileLease() { if (temporary) temporary->Close(); }
    bool bind(ICoreWebView2* view, const std::wstring& expected) {
        ComPtr<ICoreWebView2_13> host;
        BOOL priv = TRUE;
        PWSTR raw = nullptr;
        if (!view || FAILED(view->QueryInterface(IID_PPV_ARGS(&host))) ||
            FAILED(host->get_Profile(&profile)) || !profile ||
            FAILED(profile->get_IsInPrivateModeEnabled(&priv)) || priv ||
            FAILED(profile->get_ProfileName(&raw))) return false;
        return search::EqualsIgnoreCaseAscii(search::wv2TakeCoMemString(raw), expected);
    }
};
using NormalProfile = std::shared_ptr<ProfileLease>;

static void WithNormalProfile(int id, std::function<void(NormalProfile)> run) {
    if (!TrustedInternalTab(FindTab(id)) || !g_env || g_closing) return;
    const auto name = search::SanitizeProfileFolderName(g_profiles.active() ? g_profiles.active()->profileName : L"Default");
    for (const auto& tab : g_tabs) {
        if (tab->isPrivate || !tab->webview || (tab->isInternal && g_envExtensionsActive)) continue;
        auto lease = std::make_shared<ProfileLease>();
        if (lease->bind(tab->webview.Get(), name)) { run(lease); return; }
    }
    // A cold launch directly into Settings may have no normal tab yet.
    ComPtr<ICoreWebView2Environment10> env;
    ComPtr<ICoreWebView2ControllerOptions> opts;
    if (SUCCEEDED(g_env.As(&env)) && SUCCEEDED(env->CreateCoreWebView2ControllerOptions(&opts)) &&
        opts && SUCCEEDED(opts->put_ProfileName(name.c_str())) &&
        SUCCEEDED(opts->put_IsInPrivateModeEnabled(FALSE))) {
        HRESULT hr = env->CreateCoreWebView2ControllerWithOptions(g_hwnd, opts.Get(),
            Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                [id, name, run](HRESULT result, ICoreWebView2Controller* controller) -> HRESULT {
                    auto lease = std::make_shared<ProfileLease>();
                    lease->temporary = controller;
                    if (g_closing || !TrustedInternalTab(FindTab(id))) return S_OK;
                    ComPtr<ICoreWebView2> view;
                    if (SUCCEEDED(result) && controller && SUCCEEDED(controller->put_IsVisible(FALSE)) &&
                        SUCCEEDED(controller->get_CoreWebView2(&view)) && lease->bind(view.Get(), name)) run(lease);
                    else run(nullptr);
                    return S_OK;
                }).Get());
        if (SUCCEEDED(hr)) return;
    }
    run(nullptr);
}

static bool ExtensionsPage(int id) {
    auto* t = FindTab(id);
    return !g_closing && TrustedInternalTab(t) && t == ActiveTab() &&
        t->internalRoute == L"settings" && t->internalPage == L"extensions";
}

static void ShowExtensions(int id, const std::wstring& notice = {}) {
    if (!g_envExtensionsActive || !ExtensionsPage(id)) return;
    WithNormalProfile(id, [id, notice](NormalProfile lease) {
        if (!ExtensionsPage(id)) return;
        auto send = [id, notice](HRESULT hr, ICoreWebView2BrowserExtensionList* list) -> HRESULT {
            if (!ExtensionsPage(id)) return S_OK;
            search::Json d = search::Json::makeObj(), items = search::Json::makeArr();
            UINT32 count = 0;
            bool ok = SUCCEEDED(hr) && list && SUCCEEDED(list->get_Count(&count));
            for (UINT32 i = 0; ok && i < count; ++i) {
                ComPtr<ICoreWebView2BrowserExtension> ext;
                PWSTR key = nullptr, label = nullptr;
                BOOL enabled = FALSE;
                if (FAILED(list->GetValueAtIndex(i, &ext)) || !ext ||
                    FAILED(ext->get_IsEnabled(&enabled)) || FAILED(ext->get_Id(&key)) ||
                    FAILED(ext->get_Name(&label))) {
                    CoTaskMemFree(key); CoTaskMemFree(label); ok = false; break;
                }
                auto extId = search::wv2TakeCoMemString(key);
                auto name = search::wv2TakeCoMemString(label);
                if (!search::ext_detail::isValidExtensionId(extId)) continue;
                auto item = search::Json::makeObj();
                item.obj["id"] = search::Json::makeWStr(extId);
                item.obj["name"] = search::Json::makeWStr(name.substr(0, 128));
                item.obj["enabled"] = search::Json::makeBool(enabled != FALSE);
                items.arr.push_back(std::move(item));
            }
            d.obj["extensions"] = std::move(items);
            d.obj["extensionError"] = search::Json::makeBool(!ok);
            if (!notice.empty()) d.obj["toast"] = search::Json::makeWStr(notice);
            FindTab(id)->webview->PostWebMessageAsJson(search::Utf8ToWide(d.dump()).c_str());
            return S_OK;
        };
        ComPtr<ICoreWebView2Profile7> profile;
        if (!lease || FAILED(lease->profile.As(&profile)) ||
            FAILED(profile->GetBrowserExtensions(Callback<ICoreWebView2ProfileGetBrowserExtensionsCompletedHandler>(
                [send, lease](HRESULT hr, ICoreWebView2BrowserExtensionList* list) {
                    return send(hr, list);
                }).Get()))) send(E_FAIL, nullptr);
    });
}

static void UpdateExtension(int id, const std::string& action, const std::wstring& key) {
    if (!g_envExtensionsActive || !ExtensionsPage(id) || !search::ext_detail::isValidExtensionId(key)) return;
    WithNormalProfile(id, [id, action, key](NormalProfile lease) {
        if (!ExtensionsPage(id)) return;
        if (!lease) { SetToast(L"Profile unavailable"); return; }
        auto finished = [id, lease](HRESULT hr) {
            ShowExtensions(id, SUCCEEDED(hr) ? L"Extension updated" : L"Could not update extension");
        };
        HRESULT hr = action == "removeExtension"
            ? search::removeExtensionAsync(lease->profile.Get(), key, finished)
            : search::setExtensionEnabledAsync(lease->profile.Get(), key, action == "enableExtension", finished);
        if (FAILED(hr)) finished(hr);
    });
}

static void HydrateInternalTab(Tab* t, const std::wstring& toastMsg) {
    if (!TrustedInternalTab(t)) return;
    search::Json d = search::Json::makeObj();
    d.obj["route"] = search::Json::makeWStr(t->internalRoute);
    d.obj["page"] = search::Json::makeWStr(t->internalPage);
    d.obj["prefs"] = g_prefs.toHydrateJson();
    // Keep large or sensitive lists native until their own page is in view.
    const auto& route = t->internalRoute;
    const auto& page = t->internalPage;
    const bool settings = route == L"settings";
    if (settings && page == L"themes")
        d.obj["homeImage"] = search::Json::makeStr(search::home_image::preview(g_dataDir / L"new-tab.jpg"));
    if (route == L"bookmarks") d.obj["bookmarks"] = g_bookmarks.toJson();
    if (route == L"history") d.obj["history"] = g_history.toJson();
    if (route == L"downloads") d.obj["downloads"] = BuildUnifiedDownloadsJson();
    if (settings && page == L"passwords") {
        if (auto* profile = g_profiles.active()) d.obj["profileName"] = search::Json::makeWStr(profile->name);
        d.obj["helloAvailable"] = search::Json::makeBool(search::PasswordVault::isHelloAvailable());
        d.obj["managerUnlocked"] = search::Json::makeBool(t->manager != nullptr);
        if (t->manager) {
            // Masked list only: origins + usernames. Passwords never ride along
            // except a single explicit reveal (below), consumed exactly once.
            search::Json arr = search::Json::makeArr();
            for (const auto& e : t->manager->entries()) {
                search::Json row = search::Json::makeObj();
                row.obj["origin"] = search::Json::makeWStr(e.origin);
                row.obj["user"] = search::Json::makeWStr(e.user);
                arr.arr.push_back(std::move(row));
            }
            d.obj["managerEntries"] = std::move(arr);
            if (t->managerRevealIndex >= 0 && !t->managerRevealText.empty() &&
                (size_t)t->managerRevealIndex < t->manager->entries().size()) {
                search::Json rev = search::Json::makeObj();
                rev.obj["index"] = search::Json::makeNum((double)t->managerRevealIndex);
                rev.obj["password"] = search::Json::makeWStr(t->managerRevealText);
                d.obj["managerReveal"] = std::move(rev);
            }
        }
        t->managerRevealIndex = -1;
        search::vault_detail::SecureZeroWStr(t->managerRevealText);
        t->managerRevealText.clear();
    }
    d.obj["shieldRules"] = search::Json::makeNum((double)g_shield.ruleCount());
    d.obj["version"] = search::Json::makeWStr(kAppVersion);
    if (settings && page == L"tabs") d.obj["archiveCount"] = search::Json::makeNum((double)g_archive.size());
    if (settings && page == L"profiles") {
        search::Json profArr = search::Json::makeArr();
        for (const auto& p : g_profiles.profiles) profArr.arr.push_back(p.toJson());
        d.obj["profiles"] = std::move(profArr);
        d.obj["activeProfileId"] = search::Json::makeWStr(g_profiles.activeProfileId);
    }
    if (settings && page == L"spaces") {
        search::Json spArr = search::Json::makeArr();
        for (const auto& s : g_spaces.spaces) spArr.arr.push_back(s.toJson());
        d.obj["spaces"] = std::move(spArr);
    }
    if (settings && (page == L"permissions" || page == L"notifications")) {
        search::Json permArr = search::Json::makeArr();
        for (const auto& rec : g_permissions.listAll())
            if ((rec.kind == search::PermissionKind::Notifications) == (page == L"notifications"))
                permArr.arr.push_back(rec.toJson());
        d.obj["permissions"] = std::move(permArr);
        search::Json httpArr = search::Json::makeArr();
        if (page == L"permissions") for (const auto& h : g_permissions.listHttpAllowedHosts()) httpArr.arr.push_back(search::Json::makeWStr(h));
        d.obj["httpExceptions"] = std::move(httpArr);
    }
    if (route == L"archive") {
        search::Json arArr = search::Json::makeArr();
        for (const auto& ar : g_archive) arArr.arr.push_back(ar.toJson());
        d.obj["archive"] = std::move(arArr);
    }
    if (settings && page == L"privacy") {
        search::Json hid = search::Json::makeObj();
        for (const auto& [h, rules] : g_curtain.byHost) {
            search::Json ra = search::Json::makeArr();
            for (const auto& r : rules) ra.arr.push_back(r.toJson());
            hid.obj[search::WideToUtf8(h)] = std::move(ra);
        }
        d.obj["hidden"] = std::move(hid);
        d.obj["customFilters"] = search::Json::makeWStr(g_customFiltersCache);
    }
    d.obj["extensionActive"] = search::Json::makeBool(g_envExtensionsActive);
    d.obj["extensionRequested"] = search::Json::makeBool(g_extensionsEnabled);

    if (t->internalRoute == L"settings" && t->internalPage == L"performance") {
        d.obj["memory"] = BuildMemoryJsonObj();
    }
    if (!toastMsg.empty()) d.obj["toast"] = search::Json::makeWStr(toastMsg);
    // Structured data only. Never splice profile or history data into executable JS.
    t->webview->PostWebMessageAsJson(search::Utf8ToWide(d.dump()).c_str());
}

static void RefreshVisibleInternalTabs(const wchar_t* onlyRoute = nullptr) {
    for (auto& t : g_tabs) {
        if (!t->isInternal || !t->webview) continue;
        if (onlyRoute && t->internalRoute != onlyRoute) continue;
        HydrateInternalTab(t.get());
    }
}

static void SwitchToProfile(const std::wstring& profileId) {
    if (!g_profiles.findById(profileId) || g_profiles.activeProfileId == profileId) return;
    if (g_asyncWriter) g_asyncWriter->flushNow();
    SaveSessionNow(true);
    SavePermissions();
    CancelPermissionPrompt();

    for (auto& t : g_tabs) {
        if (t->popupDeferral) t->popupDeferral->Complete();
        if (t->controller) t->controller->Close();
        t->webview.Reset(); t->controller.Reset();
    }
    g_tabs.clear();
    g_lifecycle.clear();
    g_faviconRequested.clear();
    g_renderer.clearFavicons();
    g_active = -1;
    g_splitTabId = -1;

    g_profiles.setActive(profileId);
    g_prefs.activeProfileId = profileId;
    SaveProfiles();
    SavePrefs();

    LoadActiveProfileStores();
    RefreshTheme();

    g_tabGroups.groups.clear();
    RestoreSessionIfEnabled();
    SetToast(L"Switched to profile: " + (g_profiles.active() ? g_profiles.active()->name : profileId));
}

static void HandleInternalMessage(Tab* t, ICoreWebView2WebMessageReceivedEventArgs* args, const std::wstring& jsonStr) {
    if (!t || !t->isInternal || !t->webview || !args) return;
    // Security (BUG-03): check args->get_Source (actual sender frame), NOT webview->get_Source!
    PWSTR src = nullptr;
    if (FAILED(args->get_Source(&src)) || !src) return;
    std::wstring origin(src);
    CoTaskMemFree(src);
    if (!IsInternalDocument(origin) || !TrustedInternalTab(t, origin)) return;

    search::Json msg;
    if (!search::Json::parse(search::WideToUtf8(jsonStr), msg) || msg.type != search::Json::Obj) return;
    std::string type = msg.getStr("type");

    if (type == "ready") {
        HydrateInternalTab(t);
    } else if (type == "internalRoute") {
        const auto route = msg.getWStr("route");
        const auto page = msg.getWStr("page");
        static const std::set<std::wstring> tools{
            L"bookmarks", L"history", L"downloads", L"archive", L"import"};
        static const std::set<std::wstring> sections{
            L"whatsNew", L"general", L"appearance", L"themes", L"tabs", L"performance",
            L"browsing", L"spaces", L"profiles", L"passwords", L"privacy", L"permissions", L"notifications",
            L"extensions", L"keyboard", L"about"};
        if (route == L"settings") {
            if (!sections.contains(page)) return;
            if (g_prefs.lastSettingsPage != page) { g_prefs.lastSettingsPage = page; SavePrefs(); }
            t->url = L"search://settings/" + page;
        } else {
            if (!tools.contains(route)) return;
            t->url = L"search://" + route;
        }
        if (route != L"settings" || page != L"passwords") t->lockManager();
        t->internalRoute = route;
        t->internalPage = route == L"settings" ? page : L"";
        t->title = InternalTitleFor(route);
        HydrateInternalTab(t);
        SyncChromeAndLayout();
    } else if (type == "listExtensions") {
        ShowExtensions(t->id);
    } else if (type == "loadExtension") {
        if (ExtensionsPage(t->id)) PostMessageW(g_hwnd, WM_APP_EXT_LOADED, t->id, 0);
    } else if (type == "disableExtensionSupport") {
        if (ExtensionsPage(t->id) && g_extensionsEnabled)
            PostMessageW(g_hwnd, WM_APP_EXT_LOADED, t->id, 1);
    } else if (type == "enableExtension" || type == "disableExtension" || type == "removeExtension") {
        UpdateExtension(t->id, type, msg.getWStr("id"));
    } else if (type == "bindShortcut" || type == "resetShortcuts") {
        if (t != ActiveTab() || t->internalRoute != L"settings" || t->internalPage != L"keyboard") return;
        auto edits = g_prefs.keyEdits;
        if (type == "resetShortcuts") edits.clear();
        else {
            auto original = msg.getWStr("original"), key = msg.getWStr("key");
            if (original == key) edits.erase(original);
            else edits[original] = key;
        }
        if (!search::keys::valid(edits)) { HydrateInternalTab(t, L"Shortcut unavailable or already assigned"); return; }
        g_prefs.keyEdits = std::move(edits);
        SavePrefs();
        HydrateInternalTab(t, L"Shortcuts saved");
        SyncChromeAndLayout();
    } else if (type == "setPref") {
        std::string key = msg.getStr("key");
        auto* val = msg.get("value");
        const bool save = g_prefs.passwordsSave, fill = g_prefs.passwordsFill;
        const bool autofill = key == "passwords.save" || key == "passwords.fill";
        if (val && g_prefs.applyKey(key, *val)) {
            if (autofill && !ApplyAllTabsSettings()) {
                g_prefs.passwordsSave = save;
                g_prefs.passwordsFill = fill;
                ApplyAllTabsSettings();
                HydrateInternalTab(t, L"Could not apply the change. Restart SAPPION and try again.");
                return;
            }
            SavePrefs();
            if (key == "notifications.paused" && g_prefs.notificationsPaused &&
                g_pendingPerm && g_pendingPerm->kind == search::PermissionKind::Notifications) CancelPermissionPrompt();
            if (key == "downloads.maxConnections" && g_downloadManager)
                g_downloadManager->setMaxConnections(g_prefs.downloadMaxConnections);
            if (key == "history.cap")
                g_history.setCap((size_t)g_prefs.historyCap);
            if (key == "tabs.liveBudget" || key == "tabs.liveBudgetOverride")
                g_lifecycle.setUserBudgetOverride(g_prefs.liveTabBudgetOverride);
            if (key == "tabs.sleep" && !g_prefs.tabsSleep) {
                for (auto& tab : g_tabs) RestoreTabMemory(tab.get());
            }
            if (key == "tabs.sleep.minutes" || key == "tabs.sleep.pace" || key == "tabs.sleep.timeoutSec") {
                search::LifecycleConfig cfg;
                cfg.userLiveBudgetOverride = g_prefs.liveTabBudgetOverride;
                cfg.suspendAfterMs = (uint64_t)g_prefs.autoSuspendTimeoutSec * 1000ULL;
                g_lifecycle.setConfig(cfg);
            }
            RefreshTheme();
            if (!autofill) ApplyAllTabsSettings();
            if (key == "pages.dusk") {
                for (auto& tab : g_tabs) InjectDuskIfEnabled(tab.get());
            }
            SyncChromeAndLayout();
            KickAnimation();
        } else HydrateInternalTab(t, L"Could not save that setting");
    } else if (type == "openUrl") {
        std::wstring rawUrl = msg.getWStr("url");
        if (!IsSafeOpenUrlScheme(rawUrl)) {
            HydrateInternalTab(t, L"Blocked unsafe link scheme");
            return;
        }
        std::wstring norm = search::IsInternalUrl(rawUrl)
            ? rawUrl
            : search::NormalizeAddress(rawUrl, g_prefs.searchEngine, g_prefs.searchCustom, g_prefs.privacyHttpsFirst, g_permissions.listHttpAllowedHosts());
        if (!IsSafeOpenUrlScheme(norm)) return;
        if (search::IsInternalUrl(norm)) {
            std::wstring route, page;
            ParseInternalUrl(norm, route, page);
            OpenInternalPage(route, page);
            return;
        }
        // A Settings controller lacks the HTTP(S) filters installed on web tabs.
        CreateTab(false, norm);
    } else if (type == "addBookmark") {
        std::wstring url = search::NormalizeAddress(msg.getWStr("url"), g_prefs.searchEngine, g_prefs.searchCustom, g_prefs.privacyHttpsFirst, g_permissions.listHttpAllowedHosts());
        if (g_bookmarks.add(msg.getWStr("title"), url)) {
            SaveBookmarks();
            g_chrome.bookmarkPulseTrigger++;
            SyncChromeAndLayout();
            KickAnimation();
        }
        HydrateInternalTab(t, L"Bookmark saved");
    } else if (type == "deleteBookmark") {
        g_bookmarks.removeById(msg.getWStr("id"));
        SaveBookmarks();
        SyncChromeAndLayout();
        HydrateInternalTab(t, L"Bookmark removed");
    } else if (type == "importBrowserBookmarks") {
        std::string b = msg.getStr("browser");
        fs::path local = AppDataDir().parent_path();
        fs::path bmPath; std::wstring srcName;
        if (b == "edge") { bmPath = local / L"Microsoft/Edge/User Data/Default/Bookmarks"; srcName = L"Edge"; }
        else if (b == "chrome") { bmPath = local / L"Google/Chrome/User Data/Default/Bookmarks"; srcName = L"Chrome"; }
        else if (b == "brave") { bmPath = local / L"BraveSoftware/Brave-Browser/User Data/Default/Bookmarks"; srcName = L"Brave"; }
        int added = (!bmPath.empty() && fs::exists(bmPath)) ? g_bookmarks.importChromiumJson(bmPath, srcName) : 0;
        SaveBookmarks();
        HydrateInternalTab(t, added > 0 ? L"Imported " + std::to_wstring(added) + L" bookmark(s) from " + srcName
                                        : L"No new bookmarks found in " + srcName);
    } else if (type == "importBookmarksHtml") {
        wchar_t path[MAX_PATH]{};
        OPENFILENAMEW ofn{sizeof(ofn)};
        ofn.hwndOwner = g_hwnd;
        ofn.lpstrFilter = L"HTML Bookmarks (*.html;*.htm)\0*.html;*.htm\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile = path; ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&ofn)) {
            int added = g_bookmarks.importNetscapeHtmlFile(path);
            SaveBookmarks();
            HydrateInternalTab(t, L"Imported " + std::to_wstring(added) + L" bookmark(s)");
        }
    } else if (type == "exportBookmarksHtml") {
        wchar_t path[MAX_PATH] = L"bookmarks.html";
        OPENFILENAMEW ofn{sizeof(ofn)};
        ofn.hwndOwner = g_hwnd;
        ofn.lpstrFilter = L"HTML Bookmarks (*.html)\0*.html\0";
        ofn.lpstrFile = path; ofn.nMaxFile = MAX_PATH;
        ofn.lpstrDefExt = L"html";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
        if (GetSaveFileNameW(&ofn)) {
            bool ok = g_bookmarks.saveNetscapeHtml(path);
            HydrateInternalTab(t, ok ? L"Bookmarks exported" : L"Export failed");
        }
    } else if (type == "exportHistory") {
        wchar_t path[MAX_PATH] = L"sappion-history.csv";
        OPENFILENAMEW ofn{sizeof(ofn)};
        ofn.hwndOwner = g_hwnd;
        ofn.lpstrFilter = L"CSV History (*.csv)\0*.csv\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile = path; ofn.nMaxFile = MAX_PATH;
        ofn.lpstrDefExt = L"csv";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
        if (GetSaveFileNameW(&ofn)) {
            const std::string csv = g_history.dumpCsv();
            const bool ok = search::WriteFileAtomic(path, csv);
            HydrateInternalTab(t, ok ? L"History exported (" + std::to_wstring(g_history.entries.size()) + L" entries)"
                                     : L"History export failed");
        }
    } else if (type == "clearHistory") {
        g_history.clear();
        SaveHistoryAsync(true);
        HydrateInternalTab(t, L"History cleared");
    } else if (type == "deleteHistory") {
        g_history.removeUrl(msg.getWStr("url"));
        SaveHistoryAsync(false);
        HydrateInternalTab(t);
    } else if (type == "deleteHistoryBulk") {
        std::vector<std::wstring> urls;
        if (auto* a = msg.get("urls"); a && a->type == search::Json::Arr) {
            for (const auto& x : a->arr) {
                if (x.type == search::Json::Str) urls.push_back(search::Utf8ToWide(x.str));
                if (urls.size() >= 10000) break;
            }
        }
        const size_t before = g_history.entries.size();
        g_history.removeUrls(urls);
        SaveHistoryAsync(false);
        const size_t removed = before - g_history.entries.size();
        HydrateInternalTab(t, removed == 1 ? L"1 entry removed from history"
                                           : L"Removed " + std::to_wstring(removed) + L" entries from history");
    } else if (type == "addSpace") {
        g_spaces.spaces.push_back({search::NewUuid(), msg.getWStr("name"), std::clamp(msg.getInt("colour", 1), 0, 5), false});
        SaveSpaces(); RefreshTheme(); SyncChromeAndLayout();
        HydrateInternalTab(t, L"Space added");
    } else if (type == "switchSpace") {
        SwitchToSpace(msg.getWStr("id"));
        HydrateInternalTab(t);
    } else if (type == "deleteSpace") {
        std::wstring id = msg.getWStr("id");
        const bool wasActive = (id == g_spaces.activeSpaceId);
        g_spaces.removeById(id); // ensureDefault() re-points activeSpaceId if needed
        // Keep the deleted space's tabs reachable in the now-active space.
        for (auto& tab : g_tabs)
            if (tab->spaceId == id) tab->spaceId = g_spaces.activeSpaceId;
        g_tabGroups.removeSpace(id);
        if (wasActive) SwitchToSpace(g_spaces.activeSpaceId, true);
        else { SaveSpaces(); RefreshTheme(); SyncChromeAndLayout(); }
        HydrateInternalTab(t, L"Space removed");
    } else if (type == "createProfile") {
        auto& p = g_profiles.create(msg.getWStr("name"), std::clamp(msg.getInt("colour", 1), 0, 5));
        SaveProfiles();
        HydrateInternalTab(t, L"Profile created: " + p.name);
        SyncChromeAndLayout();
    } else if (type == "switchProfile") {
        SwitchToProfile(msg.getWStr("id"));
    } else if (type == "deleteProfile") {
        std::wstring id = msg.getWStr("id");
        if (id == g_profiles.activeProfileId) SwitchToProfile(g_profiles.defaultProfile().id);
        g_profiles.deleteProfileData(g_dataDir, id);
        g_profiles.remove(id);
        SaveProfiles();
        SyncChromeAndLayout();
        RefreshVisibleInternalTabs();
    } else if (type == "chooseBackground" || type == "removeBackground") {
        if (!g_bench && t == ActiveTab() && !t->isPrivate && t->internalRoute == L"settings" && t->internalPage == L"themes")
            PostMessageW(g_hwnd,WM_APP_BACKGROUND,t->id,type == "removeBackground");
    } else if (type == "notificationSettings") {
        if (!g_bench && t == ActiveTab() && t->internalRoute == L"settings" && t->internalPage == L"notifications")
            ShellExecuteW(g_hwnd,L"open",L"ms-settings:notifications",nullptr,nullptr,SW_SHOWNORMAL);
    } else if (type == "setSitePermission") {
        auto kindOpt = search::ParsePermissionKindKey(msg.getStr("kind"));
        if (kindOpt) {
            auto dec = search::ParsePermissionDecisionKey(msg.getStr("decision"));
            const auto site = search::perm_detail::NormalizeOrigin(msg.getWStr("host"), true);
            if (!g_permissions.set(site, *kindOpt, dec)) {
                HydrateInternalTab(t, L"Enter a valid HTTP or HTTPS site address");
                return;
            }
            SavePermissions();
            HydrateInternalTab(t, L"Permission updated");
        }
    } else if (type == "resetSitePermission") {
        auto kindOpt = search::ParsePermissionKindKey(msg.getStr("kind"));
        if (kindOpt) {
            g_permissions.reset(msg.getWStr("host"), *kindOpt);
            SavePermissions();
            HydrateInternalTab(t, L"Permission reset");
        }
    } else if (type == "clearSitePermissions") {
        for (const auto& rec : g_permissions.listAll())
            if (rec.kind != search::PermissionKind::Notifications) g_permissions.reset(rec.host,rec.kind);
        g_permissions.clearHttpExceptions();
        SavePermissions();
        HydrateInternalTab(t, L"Site permissions cleared");
    } else if (type == "removeHttpException") {
        g_permissions.allowHttpForHost(msg.getWStr("host"), false);
        SavePermissions();
        HydrateInternalTab(t, L"HTTPS-first restored for site");
    } else if (type == "saveCustomFilters") {
        g_customFiltersCache = msg.getWStr("rules");
        search::WriteFileAtomic(g_profilePaths.filtersFile(), search::WideToUtf8(g_customFiltersCache));
        g_shield.clearCustomRules();
        size_t cnt = g_shield.loadCustomRules(g_customFiltersCache);
        HydrateInternalTab(t, L"Loaded " + std::to_wstring(cnt) + L" custom rule(s)");
    } else if (type == "reloadCustomFilters") {
        LoadCustomFiltersFile();
        HydrateInternalTab(t, L"Filters reloaded (" + std::to_wstring(g_shield.ruleCount()) + L" rules)");
    } else if (type == "clearHidden") {
        g_curtain.clearHost(msg.getWStr("host"));
        SaveCurtain();
        HydrateInternalTab(t, L"Hidden rules cleared for site");
    } else if (type == "clearArchive") {
        g_archive.clear();
        SaveArchive();
        HydrateInternalTab(t, L"Archive cleared");
    } else if (type == "refreshMemory") {
        HydrateInternalTab(t, L"Memory snapshot updated");
    } else if (type == "captureScreenshot") {
        CaptureActiveScreenshot();
    } else if (type == "openDownloadsFolder") {
        fs::path dir = g_prefs.downloadsDir.empty() ? DefaultDownloadsDir() : fs::path(g_prefs.downloadsDir);
        ShellExecuteW(g_hwnd, L"open", dir.c_str(), nullptr, nullptr, SW_SHOW);
    } else if (type == "openDownloadFile") {
        int64_t dmId = 0; std::wstring path;
        if (!ResolveValidatedDownloadPath(msg, dmId, path)) {
            HydrateInternalTab(t, L"Unknown download entry");
            return;
        }
        if (dmId > 0 && g_downloadManager) g_downloadManager->openFile(dmId);
        else ShellExecuteW(g_hwnd, L"open", path.c_str(), nullptr, nullptr, SW_SHOW);
    } else if (type == "showDownloadInFolder") {
        int64_t dmId = 0; std::wstring path;
        if (!ResolveValidatedDownloadPath(msg, dmId, path)) {
            HydrateInternalTab(t, L"Unknown download entry");
            return;
        }
        if (dmId > 0 && g_downloadManager) g_downloadManager->showInFolder(dmId);
        else {
            std::wstring arg = L"/select,\"" + path + L"\"";
            ShellExecuteW(g_hwnd, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOW);
        }
    } else if (type == "pauseDownload" && g_downloadManager) {
        g_downloadManager->pause(msg.getInt64("id", 0));
        HydrateInternalTab(t);
    } else if (type == "resumeDownload" && g_downloadManager) {
        g_downloadManager->resume(msg.getInt64("id", 0));
        HydrateInternalTab(t);
    } else if (type == "cancelDownload" && g_downloadManager) {
        g_downloadManager->cancel(msg.getInt64("id", 0));
        HydrateInternalTab(t);
    } else if (type == "retryDownload" && g_downloadManager) {
        g_downloadManager->retry(msg.getInt64("id", 0));
        HydrateInternalTab(t);
    } else if (type == "removeDownload") {
        int64_t id = msg.getInt64("id", 0);
        if (id >= kFallbackDownloadIdBase) {
            std::erase_if(g_fallbackDownloads, [&](const auto& d) { return d.id == id; });
        } else if (g_downloadManager) {
            g_downloadManager->remove(id);
        }
        HydrateInternalTab(t);
    } else if (type == "clearCompletedDownloads" || type == "clearDownloads") {
        if (g_downloadManager) g_downloadManager->clearCompleted();
        std::erase_if(g_fallbackDownloads, [](const auto& d) { return d.state == L"completed" || d.state == L"interrupted"; });
        HydrateInternalTab(t);
    } else if (type == "signInOptions" || type == "clearPasswords") {
        if (g_bench || t != ActiveTab() || t->internalRoute != L"settings" || t->internalPage != L"passwords") return;
        if (type == "signInOptions") ShellExecuteW(g_hwnd, L"open", L"ms-settings:signinoptions", nullptr, nullptr, SW_SHOWNORMAL);
        else PostMessageW(g_hwnd, WM_APP_CLEAR_PASSWORDS, t->id, 0);
    } else if (type == "managerLock" || type == "managerReveal" || type == "managerSave" || type == "managerDelete") {
        if (g_bench || t != ActiveTab() || t->internalRoute != L"settings" || t->internalPage != L"passwords" || t->isPrivate) return;
        if (type == "managerLock") {
            t->lockManager();
            HydrateInternalTab(t, L"Password Manager locked");
            return;
        }
        if (!t->manager) { HydrateInternalTab(t, L"Unlock Password Manager first."); return; }
        if (type == "managerReveal") {
            const int idx = msg.getInt("index", -1);
            std::wstring pw;
            if (idx >= 0 && t->manager->reveal((size_t)idx, pw)) {
                search::vault_detail::SecureZeroWStr(t->managerRevealText);
                t->managerRevealIndex = idx;
                t->managerRevealText = pw;
                search::vault_detail::SecureZeroWStr(pw);
            }
            HydrateInternalTab(t);
        } else if (type == "managerSave") {
            const int idx = msg.getInt("index", -1);
            auto site = msg.getWStr("site");
            auto user = msg.getWStr("user");
            auto pass = msg.getWStr("password");
            struct WipePass { std::wstring& s; ~WipePass() { search::vault_detail::SecureZeroWStr(s); } } wipe{pass};
            bool ok = false;
            auto updated = *t->manager;
            if (pass.empty() && idx >= 0) { // edit without touching password: keep the sealed one (native-only reveal)
                std::wstring kept;
                if (t->manager->reveal((size_t)idx, kept)) {
                    ok = updated.put(idx, site, user, kept);
                    search::vault_detail::SecureZeroWStr(kept);
                }
            } else {
                ok = updated.put(idx, site, user, pass);
            }
            ok = ok && CommitLogins(t,updated);
            HydrateInternalTab(t, ok ? L"Login saved in Password Manager"
                                     : L"Could not save: check the website address, or this login already exists.");
        } else { // managerDelete
            const int idx = msg.getInt("index", -1);
            auto updated = *t->manager;
            const bool ok = idx >= 0 && updated.remove((size_t)idx) && CommitLogins(t,updated);
            HydrateInternalTab(t, ok ? L"Login deleted" : L"Could not delete that login.");
        }
    } else if (type == "openManager" || type == "importLogins" || type == "exportLogins" || type == "eraseLogins") {
        if (g_bench || t != ActiveTab() || t->internalRoute != L"settings" || t->internalPage != L"passwords" || t->isPrivate) return;
        if (type != "openManager" && !t->manager) { HydrateInternalTab(t, L"Unlock Password Manager first."); return; }
        auto stillAllowed = [id=t->id, profile=g_profiles.activeProfileId, unlocking=type=="openManager"] {
            auto* current=ActiveTab();
            return current && current->id==id && !current->isPrivate && TrustedInternalTab(current) &&
                   current->internalRoute==L"settings" && current->internalPage==L"passwords" &&
                   profile==g_profiles.activeProfileId && (unlocking || current->manager);
        };
        std::wstring failToast;
        const bool verified=VerifyHelloGate(failToast);
        if (!stillAllowed()) return;
        if (!verified) { HydrateInternalTab(t, failToast); return; }
        if (type == "openManager") {
            auto store=std::make_unique<search::logins::Store>(g_profiles.activeProfileId);
            if (!store->read(g_profilePaths.loginsFile())) {
                t->lockManager();
                HydrateInternalTab(t,L"Cannot read saved logins. The existing file was left unchanged.");
                return;
            }
            t->manager=std::move(store);
            HydrateInternalTab(t, t->manager->entries().size() == 1
                                      ? L"Password Manager unlocked — 1 login saved"
                                      : L"Password Manager unlocked");
        } else if (type == "importLogins") {
            wchar_t path[MAX_PATH]{};
            OPENFILENAMEW ofn{sizeof(ofn)};
            ofn.hwndOwner = g_hwnd;
            ofn.lpstrFilter = L"CSV Password Files (*.csv)\0*.csv\0All Files (*.*)\0*.*\0";
            ofn.lpstrFile = path; ofn.nMaxFile = MAX_PATH;
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
            if (GetOpenFileNameW(&ofn) && stillAllowed()) {
                std::string csv;
                search::CsvImportResult res;
                const bool readOk = search::ReadFileAll(path, csv, 3ULL * 1024 * 1024);
                auto updated = *t->manager;
                const bool ok = readOk && updated.importCsv(csv, res) && CommitLogins(t,updated);
                search::vault_detail::SecureZeroStr(csv);
                HydrateInternalTab(t, ok ? (L"Imported " + std::to_wstring(res.kept) + L" login(s), skipped " +
                                           std::to_wstring(res.skipped) + L". Existing logins were kept.")
                                         : L"Could not read or save that CSV. Nothing was changed.");
            }
        } else if (type == "exportLogins") {
            if (MessageBoxW(g_hwnd,L"Anyone with this CSV can read your passwords. Do not open it in a spreadsheet. Delete the file after use. Continue?",
                            L"Export unencrypted passwords",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES || !stillAllowed()) return;
            wchar_t path[MAX_PATH] = L"sappion-passwords.csv";
            OPENFILENAMEW ofn{sizeof(ofn)};
            ofn.hwndOwner = g_hwnd;
            ofn.lpstrFilter = L"CSV Password Files (*.csv)\0*.csv\0";
            ofn.lpstrFile = path; ofn.nMaxFile = MAX_PATH;
            ofn.lpstrDefExt = L"csv";
            ofn.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | OFN_DONTADDTORECENT;
            if (GetSaveFileNameW(&ofn) && stillAllowed()) {
                HANDLE file = CreateFileW(path, GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NOT_CONTENT_INDEXED, nullptr);
                bool ok = false;
                if (file != INVALID_HANDLE_VALUE) {
                    ok = t->manager->exportCsv([file](std::string_view chunk) {
                        DWORD wrote = 0;
                        return WriteFile(file, chunk.data(), (DWORD)chunk.size(), &wrote, nullptr) && wrote == chunk.size();
                    }) && FlushFileBuffers(file);
                    if (!ok) {
                        FILE_DISPOSITION_INFO remove{TRUE};
                        SetFileInformationByHandle(file,FileDispositionInfo,&remove,sizeof(remove));
                    }
                    CloseHandle(file);
                }
                HydrateInternalTab(t, ok ? L"Passwords exported. Anyone with this file can read them — delete it as soon as you are done."
                                         : L"Export failed. Choose a new filename and check for a partial CSV.");
            }
        } else { // eraseLogins (page requires its own two-step confirmation first)
            search::logins::Store empty(g_profiles.activeProfileId);
            t->managerRevealIndex = -1;
            search::vault_detail::SecureZeroWStr(t->managerRevealText);
            t->managerRevealText.clear();
            HydrateInternalTab(t, CommitLogins(t,empty) ? L"All Password Manager logins deleted" : L"Could not clear the password store.");
        }
    } else if (type == "clearBrowsingData") {
        bool doHist = msg.getBool("history", false);
        bool doCookies = msg.getBool("cookies", false);
        bool doCache = msg.getBool("cache", false);
        bool doStorage = msg.getBool("storage", false);
        bool doDownloads = msg.getBool("downloads", false);
        std::string range = msg.getStr("range", "all");
        int64_t cutoff = 0;
        int64_t now = search::NowEpoch();
        if (range == "hour") cutoff = now - 3600;
        else if (range == "day") cutoff = now - 86400;
        else if (range == "week") cutoff = now - 7 * 86400;

        if (doHist) {
            g_history.clearSince(cutoff);
            SaveHistoryAsync(true);
        }
        if (doDownloads) {
            if (g_downloadManager) g_downloadManager->clearCompleted();
            g_fallbackDownloads.clear();
        }
        COREWEBVIEW2_BROWSING_DATA_KINDS kinds = (COREWEBVIEW2_BROWSING_DATA_KINDS)0;
        if (doCookies) kinds = (COREWEBVIEW2_BROWSING_DATA_KINDS)(kinds | COREWEBVIEW2_BROWSING_DATA_KINDS_COOKIES);
        if (doCache) kinds = (COREWEBVIEW2_BROWSING_DATA_KINDS)(kinds | COREWEBVIEW2_BROWSING_DATA_KINDS_DISK_CACHE | COREWEBVIEW2_BROWSING_DATA_KINDS_CACHE_STORAGE);
        if (doStorage) kinds = (COREWEBVIEW2_BROWSING_DATA_KINDS)(kinds | COREWEBVIEW2_BROWSING_DATA_KINDS_ALL_DOM_STORAGE | COREWEBVIEW2_BROWSING_DATA_KINDS_INDEXED_DB | COREWEBVIEW2_BROWSING_DATA_KINDS_LOCAL_STORAGE | COREWEBVIEW2_BROWSING_DATA_KINDS_SERVICE_WORKERS);

        if ((int)kinds != 0) {
            // Internal pages may live in a separate, extension-free WebView2 profile.
            WithNormalProfile(t->id, [id = t->id, kinds](NormalProfile lease) {
                auto done = [id, lease](HRESULT result) -> HRESULT {
                    if (auto* tab = FindTab(id)) HydrateInternalTab(tab, SUCCEEDED(result)
                        ? L"Selected browsing data cleared" : L"Could not clear all browsing data");
                    return S_OK;
                };
                ComPtr<ICoreWebView2Profile2> profile;
                if (!lease || FAILED(lease->profile.As(&profile)) ||
                    FAILED(profile->ClearBrowsingData(kinds,
                        Callback<ICoreWebView2ClearBrowsingDataCompletedHandler>(done).Get()))) done(E_FAIL);
            });
            return;
        }
        HydrateInternalTab(t, L"Selected browsing data cleared");
    }
}

// ------------------------------------------------------------------ Unified Keyboard Shortcut Dispatcher
static bool DispatchShortcut(UINT vk, bool ctrl, bool shift, bool alt, bool fromEdit, bool fromWebView) {
    if (g_bench) return false;
    if (GetKeyState(VK_RMENU) & 0x8000) return false; // AltGr
    UINT action = search::keys::command(g_prefs.keyEdits, vk, ctrl, shift, alt);
    if (fromEdit && ctrl && !shift && !alt && vk == 'H' && action == CMD_HISTORY) return false;
    if (ctrl && !alt) {
        if (!action && vk >= '1' && vk <= '9' && !shift) {
            auto vis = VisibleTabIndices();
            if (!vis.empty()) {
                int target = (vk == '9') ? vis.back() : (int)(vk - '1' < vis.size() ? vis[vk - '1'] : -1);
                if (target >= 0) {
                    if (fromWebView) {
                        PostMessageW(g_hwnd, WM_APP_BROWSER_CMD, (WPARAM)(4000 + target), 0);
                    } else {
                        SelectTab(target);
                    }
                    return true;
                }
            }
        }
    } else if (!ctrl && !alt && vk == VK_BACK && g_prefs.keysBackspaceBack && !fromEdit && !fromWebView) {
        action = CMD_BACK;
    }

    if (!action) return false;
    if (fromWebView) PostMessageW(g_hwnd, WM_APP_BROWSER_CMD, action, 0);
    else HandleCommand(action);
    return true;
}

// ------------------------------------------------------------------ WebView2 handlers
// SAPPION-styled page context menu (replaces WebView2's stock menu): built
// from the ContextMenuRequested target and drawn by our D2D overlay popup
// with MDL2 glyphs, theme colors and rounded hover pills.
struct PageMenuContext {
    std::wstring linkUri, linkText, sourceUri, selection;
    bool hasLink = false, hasSource = false, hasSelection = false;
    bool isImage = false, isEditable = false;
    void clear() { *this = {}; }
};
static PageMenuContext g_pageMenuCtx;

static void ShowPageContextMenu(Tab* t, POINT screenPt) {
    if (!t || !t->webview) return;
    std::vector<search_chrome::PopupMenuItem> items;
    BOOL canBack = FALSE, canFwd = FALSE;
    t->webview->get_CanGoBack(&canBack);
    t->webview->get_CanGoForward(&canFwd);
    items.push_back({CMD_PAGE_BACK, L"Back", L"Alt+Left", false, canBack != FALSE});
    items.push_back({CMD_PAGE_FWD, L"Forward", L"Alt+Right", false, canFwd != FALSE});
    items.push_back({CMD_PAGE_RELOAD, L"Reload", L"Ctrl+R"});

    const auto& ctx = g_pageMenuCtx;
    if (ctx.hasLink) {
        items.push_back({0, L"", L"", false, true, true});
        items.push_back({CMD_PAGE_OPEN_LINK_NEW, L"Open link in new tab"});
        items.push_back({CMD_PAGE_OPEN_LINK_PRIVATE, L"Open link in private tab"});
        items.push_back({CMD_PAGE_COPY_LINK, L"Copy link address"});
        if (!ctx.linkText.empty()) items.push_back({CMD_PAGE_COPY_LINK_TEXT, L"Copy link text"});
    }
    if (ctx.hasSource && ctx.isImage) {
        items.push_back({0, L"", L"", false, true, true});
        items.push_back({CMD_PAGE_OPEN_IMAGE_NEW, L"Open image in new tab"});
        items.push_back({CMD_PAGE_COPY_IMAGE_URL, L"Copy image address"});
        if (g_downloadManager && search::DownloadManager::canHandleUrl(ctx.sourceUri, L"GET"))
            items.push_back({CMD_PAGE_SAVE_IMAGE, L"Save image"});
    }
    if (ctx.hasSelection) {
        items.push_back({0, L"", L"", false, true, true});
        items.push_back({CMD_PAGE_COPY_SELECTION, L"Copy", L"Ctrl+C"});
        std::wstring snip = ctx.selection;
        if (snip.size() > 24) snip = snip.substr(0, 24) + L"\u2026";
        items.push_back({CMD_PAGE_SEARCH_SELECTION, L"Search for \u201C" + snip + L"\u201D"});
    }
    items.push_back({0, L"", L"", false, true, true});
    if (!t->isInternal) {
        if (!t->url.empty() && g_downloadManager && search::DownloadManager::canHandleUrl(t->url, L"GET"))
            items.push_back({CMD_PAGE_SAVE, L"Save page"});
        items.push_back({CMD_PAGE_PRINT, L"Print", L"Ctrl+P"});
        if (ctx.isEditable) items.push_back({CMD_PAGE_PASTE_GO, L"Paste and go"});
        if (g_prefs.devToolsEnabled) items.push_back({CMD_PAGE_INSPECT, L"Inspect", L"F12"});
    }
    items.push_back({CMD_PAGE_FULLSCREEN, L"Fullscreen", L"F11"});
    overlay::ShowPopupMenuAt(screenPt, false, std::move(items), t->id);
}

// Fetch the page's real favicon (PNG) from WebView2 and hand the bytes to
// the renderer cache. Private tabs cache by tab id only, never by origin.
static void FetchTabFavicon(Tab* tab) {
    if (!tab || tab->isInternal || !tab->webview) return; // refetch freely: same-tab navigations change origin
    ComPtr<ICoreWebView2_15> w15;
    if (FAILED(tab->webview->QueryInterface(IID_PPV_ARGS(&w15))) || !w15) return;
    const int id = tab->id;
    w15->GetFavicon(COREWEBVIEW2_FAVICON_IMAGE_FORMAT_PNG,
        Callback<ICoreWebView2GetFaviconCompletedHandler>(
            [id](HRESULT hr, IStream* stream) -> HRESULT {
                if (FAILED(hr) || !stream) return S_OK;
                STATSTG st{};
                if (FAILED(stream->Stat(&st, STATFLAG_NONAME)) || st.cbSize.QuadPart <= 0 ||
                    st.cbSize.QuadPart > 1024 * 1024) return S_OK;
                std::vector<uint8_t> bytes((size_t)st.cbSize.QuadPart);
                ULONG read = 0;
                if (FAILED(stream->Read(bytes.data(), (ULONG)bytes.size(), &read)) || read != bytes.size()) return S_OK;
                auto* t2 = FindTab(id);
                if (!t2) return S_OK;
                const auto origin = search::perm_detail::NormalizeOrigin(t2->url);
                if (g_renderer.setTabFavicon(id, bytes, origin, !t2->isPrivate)) MarkChromeDirty();
                return S_OK;
            }).Get());
}

static void AttachHandlers(Tab* t) {
    auto* wv = t->webview.Get();
    const int id = t->id;
    EventRegistrationToken token{};

    // Hot-path optimization (BUG-12): ONLY intercept http/https on non-internal tabs (never data:/blob:/search.internal!)
    if (!g_bench && !t->isInternal) {
        wv->AddWebResourceRequestedFilter(L"http://*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
        wv->AddWebResourceRequestedFilter(L"https://*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
        wv->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>(
            [id](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* args) -> HRESULT {
                auto* tab = FindTab(id);
                if (!tab || tab->isInternal) return S_OK;
                ComPtr<ICoreWebView2WebResourceRequest> req;
                if (FAILED(args->get_Request(&req)) || !req) return S_OK;
                PWSTR uriRaw = nullptr;
                if (FAILED(req->get_Uri(&uriRaw)) || !uriRaw) return S_OK;
                const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> ownedUri(uriRaw, CoTaskMemFree);
                const std::wstring_view uri(uriRaw);
                const std::wstring_view pageUrl(tab->url);
                const auto& pageContainer = tab->pageHost();

                ComPtr<ICoreWebView2HttpRequestHeaders> hdrs;
                bool gotHdrs = SUCCEEDED(req->get_Headers(&hdrs)) && hdrs;
                if (gotHdrs && g_prefs.privacyGpc) hdrs->SetHeader(L"Sec-GPC", L"1");

                // Third-party cookie stripping (paired with Profile3 TrackingPreventionLevel)
                if (gotHdrs && g_prefs.thirdPartyCookiesMode != L"allow") {
                    bool blockAll = (g_prefs.thirdPartyCookiesMode == L"block");
                    if (g_shield.shouldStripThirdPartyCookies(uri, pageUrl, blockAll)) {
                        hdrs->RemoveHeader(L"Cookie");
                    }
                }
                if (g_prefs.shieldEnabled && !g_prefs.isShieldPaused(pageContainer) && g_shield.shouldBlock(uri, pageContainer)) {
                    ComPtr<ICoreWebView2WebResourceResponse> resp;
                    if (g_env && SUCCEEDED(g_env->CreateWebResourceResponse(nullptr, 403, L"Blocked", L"", &resp)) && resp) {
                        args->put_Response(resp.Get());
                        tab->blockedCount++;
                        if (tab == ActiveTab()) g_chrome.activeBlockedCount = tab->blockedCount;
                    }
                }
                return S_OK;
            }).Get(), &token);
    }

    wv->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
        [id](ICoreWebView2* sender, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
            auto* tab = FindTab(id);
            if (!tab || !tab->isInternal || tab->webview.Get() != sender) return S_OK;
            PWSTR msg = nullptr;
            if (SUCCEEDED(args->get_WebMessageAsJson(&msg)) && msg) {
                HandleInternalMessage(tab, args, msg);
                CoTaskMemFree(msg);
            }
            return S_OK;
        }).Get(), &token);

    wv->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
        [id](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
            auto* tab = FindTab(id);
            if (!tab) return S_OK;
            if (g_pendingPerm && g_pendingPerm->tabId == id) CancelPermissionPrompt();
            // Internal controllers are never reused for external navigation.
            if (tab->isInternal) {
                PWSTR uri = nullptr;
                const bool trusted = SUCCEEDED(args->get_Uri(&uri)) && uri && IsInternalDocument(uri);
                CoTaskMemFree(uri);
                if (!trusted) { args->put_Cancel(TRUE); return S_OK; }
            }
            tab->loading = true;
            RestoreTabMemory(tab);
            tab->readerActive = false;
            tab->blockedCount = 0;
            tab->crashed = false;
            tab->unresponsive = false;

            if (!g_bench && !tab->isInternal) {
                PWSTR uriRaw = nullptr;
                if (SUCCEEDED(args->get_Uri(&uriRaw)) && uriRaw) {
                    std::wstring orig(uriRaw);
                    CoTaskMemFree(uriRaw);

                    // 1. Local phishing / homograph check (100% offline)
                    if (g_prefs.phishingProtection && (orig.starts_with(L"http://") || orig.starts_with(L"https://"))) {
                        if (!(tab->phishDismissed && tab->phishAllowedUrl == orig)) {
                            auto tc = g_shield.checkUrl(orig);
                            if (tc.isThreat) {
                                args->put_Cancel(TRUE);
                                tab->loading = false;
                                tab->phishVisible = true;
                                tab->phishPendingUrl = orig;
                                tab->phishInfo = std::move(tc);
                                if (tab == ActiveTab()) SyncChromeAndLayout();
                                return S_OK;
                            }
                        }
                        tab->phishVisible = false;
                    }

                    // 2. HTTPS-first, except loopback and hosts the user chose to
                    // keep on http (#671). Never a silent https:// -> http:// retry.
                    if (g_prefs.privacyHttpsFirst &&
                        search::isHttpsUpgradeCandidate(orig, g_permissions.listHttpAllowedHosts(), true)) {
                        std::wstring up = search::upgradeToHttps(orig, g_permissions.listHttpAllowedHosts(), true);
                        if (up != orig) {
                            args->put_Cancel(TRUE);
                            tab->webview->Navigate(up.c_str());
                            return S_OK;
                        }
                    }


                    // 3. Click-ID stripping (guarded against redirect loops)
                    if (g_prefs.privacyClickIds && (orig.starts_with(L"http://") || orig.starts_with(L"https://")) && orig != tab->lastStrippedUrl) {
                        std::wstring clean = search::Shield::stripClickIds(orig);
                        if (clean != orig) {
                            tab->lastStrippedUrl = clean;
                            args->put_Cancel(TRUE);
                            tab->webview->Navigate(clean.c_str());
                            return S_OK;
                        }
                    }
                    tab->isPdf = IsPdfUrl(orig);
                }
            }

            if (g_bench && g_navStartMs == 0) g_navStartMs = MsSinceStart();
            if (tab == ActiveTab()) { SyncChromeAndLayout(); KickAnimation(); }
            else MarkChromeDirty();
            return S_OK;
        }).Get(), &token);

    wv->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>(
        [id](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
            auto* tab = FindTab(id);
            if (!tab) return S_OK;
            BOOL ok = FALSE; args->get_IsSuccess(&ok);
            COREWEBVIEW2_WEB_ERROR_STATUS err = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
            if (!ok) args->get_WebErrorStatus(&err);
            tab->loading = false;
            UpdateLifecycleSweepTimer();
            tab->isPdf = IsPdfUrl(tab->url);
            if (g_bench) { g_navError = ok ? 0 : (int)err; g_navEndMs = MsSinceStart(); }

            if (!g_bench && ok && !tab->isPrivate && !tab->isInternal) {
                if (MayRememberPage(tab->url)) {
                    g_history.record(tab->url, tab->title);
                    SaveHistoryAsync(false);
                }
                FetchTabFavicon(tab);
                ScheduleSessionSave();
                InjectCurtainForCurrentHost(tab);
                if (g_prefs.pagesDusk) InjectDuskIfEnabled(tab);
            }
            if (!ok && !g_bench && err != COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED) {
                SetToast(L"Failed to load (error " + std::to_wstring((int)err) + L")");
            }
            if (tab == ActiveTab()) { SyncChromeAndLayout(); KickAnimation(); }
            else MarkChromeDirty();

            if (g_bench && tab == ActiveTab() && !g_probeStarted) {
                g_probeStarted = true;
                if (ok && g_holdMs) SampleRendererMemory();
                if (ok && g_benchUrl == kHelloUrl) {
                    BOOL native = FALSE; HRESULT nativeHr = WebAuthNIsUserVerifyingPlatformAuthenticatorAvailable(&native);
                    std::wstring params = LR"JSON({"expression":"(async()=>({secure:isSecureContext,webAuthn:!!window.PublicKeyCredential,platform:await PublicKeyCredential.isUserVerifyingPlatformAuthenticatorAvailable(),conditional:await PublicKeyCredential.isConditionalMediationAvailable()}))()","awaitPromise":true,"returnByValue":true})JSON";
                    tab->webview->CallDevToolsProtocolMethod(L"Runtime.evaluate", params.c_str(),
                        Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(
                            [native, nativeHr](HRESULT result, LPCWSTR json) -> HRESULT {
                                if (SUCCEEDED(result) && json) {
                                    g_benchScriptResult = "{\"nativeAvailable\":" + std::string(native ? "true" : "false") +
                                        ",\"nativeHresult\":" + std::to_string((long)nativeHr) + ",\"webViewResult\":" + search::WideToUtf8(json) + "}";
                                }
                                BenchFinish(SUCCEEDED(result) ? 0 : 3);
                                return S_OK;
                            }).Get());
                    return S_OK;
                }
                static const wchar_t* probe = LR"JS((()=>{return {origin:location.origin,ready:document.readyState,webAuthn:!!window.PublicKeyCredential,pip:!!document.pictureInPictureEnabled,layout:document.documentElement.getAttribute("data-layout-check")}})())JS";
                static const wchar_t* settingsProbe = LR"JS((()=>{
                    const field=document.querySelector('#railSearch'), icon=field?.parentElement.querySelector('svg');
                    const style=field && getComputedStyle(field);
                    return {origin:location.origin,page:document.querySelector('.page-title')?.textContent,
                        bindings:document.querySelectorAll('[data-change="shortcut"]').length,
                        swatches:document.querySelectorAll('.swatch').length,
                        passwords:document.querySelectorAll('#rail [data-page="passwords"],#rail [data-route="passwords"]').length,
                        enable:!!document.querySelector('[data-rpc="loadExtension"]'),
                        versioned:new URL(location.href).searchParams.has('v'),
                        gap:icon && field.getBoundingClientRect().left + parseFloat(style.borderLeftWidth)
                            + parseFloat(style.paddingLeft) - icon.getBoundingClientRect().right};
                })())JS";
                tab->webview->ExecuteScript(tab->isInternal ? settingsProbe : probe, Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
                    [ok](HRESULT result, LPCWSTR json) -> HRESULT {
                        if (SUCCEEDED(result) && json) g_benchScriptResult = search::WideToUtf8(json);
                        g_pendingExit = ok && SUCCEEDED(result) ? 0 : 2;
                        if (g_holdMs && g_pendingExit == 0) {
                            KillTimer(g_hwnd, kTimerBenchDeadline);
                            g_benchDeadlineTick = 0;
                            SetTimer(g_hwnd, kTimerBenchHold, g_holdMs, nullptr);
                        } else BenchFinish(g_pendingExit);
                        return S_OK;
                    }).Get());
            }
            return S_OK;
        }).Get(), &token);

    // Fix BUG-03: if an internal tab ever navigates away from https://search.internal/, immediately drop privileges!
    wv->add_SourceChanged(Callback<ICoreWebView2SourceChangedEventHandler>(
        [id](ICoreWebView2* sender, ICoreWebView2SourceChangedEventArgs*) -> HRESULT {
            auto* tab = FindTab(id);
            if (!tab) return S_OK;
            PWSTR src = nullptr;
            if (SUCCEEDED(sender->get_Source(&src)) && src) {
                std::wstring s(src);
                CoTaskMemFree(src);
                if (tab->isInternal) {
                    if (!IsInternalDocument(s)) {
                        tab->isInternal = false;
                        tab->lockManager();
                        ClearInternalHostMapping(tab);
                        tab->url = s;
                        ApplyWebViewSettings(tab);
                        if (tab == ActiveTab()) SyncChromeAndLayout();
                    }
                    return S_OK;
                }
                tab->url = s;
                tab->isPdf = IsPdfUrl(s);
                if (tab == ActiveTab()) SyncChromeAndLayout();
                else MarkChromeDirty();
            }
            return S_OK;
        }).Get(), &token);

    wv->add_HistoryChanged(Callback<ICoreWebView2HistoryChangedEventHandler>(
        [id](ICoreWebView2* sender, IUnknown*) -> HRESULT {
            auto* tab = ActiveTab();
            if (tab && tab->id == id && tab->webview.Get() == sender) MarkChromeDirty();
            return S_OK;
        }).Get(), &token);

    wv->add_DocumentTitleChanged(Callback<ICoreWebView2DocumentTitleChangedEventHandler>(
        [id](ICoreWebView2* sender, IUnknown*) -> HRESULT {
            auto* tab = FindTab(id);
            if (!tab || tab->isInternal || sender != tab->webview.Get()) return S_OK;
            PWSTR title = nullptr;
            if (SUCCEEDED(sender->get_DocumentTitle(&title)) && title) {
                tab->title = title;
                CoTaskMemFree(title);
                if (!tab->isPrivate) {
                    ScheduleSessionSave();
                    if (MayRememberPage(tab->url) && g_history.updateTitle(tab->url, tab->title))
                        SaveHistoryAsync(false);
                }
                MarkChromeDirty();
            }
            return S_OK;
        }).Get(), &token);

    // Replace the stock WebView2 context menu with the SAPPION popup.
    {
        ComPtr<ICoreWebView2_11> w11;
        if (SUCCEEDED(wv->QueryInterface(IID_PPV_ARGS(&w11)))) {
            w11->add_ContextMenuRequested(Callback<ICoreWebView2ContextMenuRequestedEventHandler>(
                [id](ICoreWebView2*, ICoreWebView2ContextMenuRequestedEventArgs* args) -> HRESULT {
                    auto* tab = FindTab(id);
                    if (!tab) return S_OK;
                    args->put_Handled(TRUE); // never show the default menu
                    if (g_bench || g_closing) return S_OK;
                    ComPtr<ICoreWebView2ContextMenuTarget> target;
                    POINT loc{};
                    if (FAILED(args->get_ContextMenuTarget(&target)) || !target ||
                        FAILED(args->get_Location(&loc))) return S_OK;
                    g_pageMenuCtx.clear();
                    COREWEBVIEW2_CONTEXT_MENU_TARGET_KIND kind = COREWEBVIEW2_CONTEXT_MENU_TARGET_KIND_PAGE;
                    BOOL b = FALSE;
                    PWSTR s = nullptr;
                    if (SUCCEEDED(target->get_Kind(&kind)))
                        g_pageMenuCtx.isImage = (kind == COREWEBVIEW2_CONTEXT_MENU_TARGET_KIND_IMAGE);
                    if (SUCCEEDED(target->get_IsEditable(&b))) g_pageMenuCtx.isEditable = (b != FALSE);
                    if (SUCCEEDED(target->get_HasLinkUri(&b)) && b && SUCCEEDED(target->get_LinkUri(&s)) && s) {
                        g_pageMenuCtx.hasLink = true; g_pageMenuCtx.linkUri = s; CoTaskMemFree(s); s = nullptr;
                    }
                    if (SUCCEEDED(target->get_HasLinkText(&b)) && b && SUCCEEDED(target->get_LinkText(&s)) && s) {
                        g_pageMenuCtx.linkText = s; CoTaskMemFree(s); s = nullptr;
                    }
                    if (SUCCEEDED(target->get_HasSourceUri(&b)) && b && SUCCEEDED(target->get_SourceUri(&s)) && s) {
                        g_pageMenuCtx.hasSource = true; g_pageMenuCtx.sourceUri = s; CoTaskMemFree(s); s = nullptr;
                    }
                    if (SUCCEEDED(target->get_HasSelection(&b)) && b && SUCCEEDED(target->get_SelectionText(&s)) && s) {
                        g_pageMenuCtx.hasSelection = true; g_pageMenuCtx.selection = s; CoTaskMemFree(s); s = nullptr;
                    }
                    // Location is relative to the WebView2 bounds, i.e. the
                    // tab's pageContainer client area.
                    POINT sp = loc;
                    ClientToScreen(tab->pageContainer ? tab->pageContainer : g_hwnd, &sp);
                    ShowPageContextMenu(tab, sp);
                    return S_OK;
                }).Get(), &token);
        }
    }

    // Real site favicon: refresh the cached bitmap whenever WebView2 reports a new one.
    {
        ComPtr<ICoreWebView2_15> w15;
        if (SUCCEEDED(wv->QueryInterface(IID_PPV_ARGS(&w15)))) {
            w15->add_FaviconChanged(Callback<ICoreWebView2FaviconChangedEventHandler>(
                [id](ICoreWebView2*, IUnknown*) -> HRESULT {
                    auto* tab = FindTab(id);
                    if (tab) FetchTabFavicon(tab);
                    return S_OK;
                }).Get(), &token);
        }
    }

    // Audio playing state tracking for TabLifecycleManager protection & audio badge
    ComPtr<ICoreWebView2_8> w8;
    if (SUCCEEDED(wv->QueryInterface(IID_PPV_ARGS(&w8)))) {
        w8->add_IsDocumentPlayingAudioChanged(Callback<ICoreWebView2IsDocumentPlayingAudioChangedEventHandler>(
            [id](ICoreWebView2* sender, IUnknown*) -> HRESULT {
                auto* tab = FindTab(id);
                if (!tab) return S_OK;
                ComPtr<ICoreWebView2_8> audioIf;
                BOOL playing = FALSE;
                if (SUCCEEDED(sender->QueryInterface(IID_PPV_ARGS(&audioIf))) && SUCCEEDED(audioIf->get_IsDocumentPlayingAudio(&playing))) {
                    tab->playingAudio = (playing != FALSE);
                    if (tab->playingAudio) RestoreTabMemory(tab);
                    UpdateLifecycleSweepTimer();
                    RebuildChromeState();
                    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
                }
                return S_OK;
            }).Get(), &token);
    }

    wv->add_ContainsFullScreenElementChanged(Callback<ICoreWebView2ContainsFullScreenElementChangedEventHandler>(
        [id](ICoreWebView2* sender, IUnknown*) -> HRESULT {
            auto* tab = FindTab(id);
            BOOL full = FALSE;
            if (tab && tab == ActiveTab() && SUCCEEDED(sender->get_ContainsFullScreenElement(&full)))
                SetFullscreen(full != FALSE);
            return S_OK;
        }).Get(), &token);

    // Popup gating via PermissionStore (PermissionKind::Popups)
    wv->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
        [id](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
            auto* tab = FindTab(id);
            BOOL userInit = FALSE; args->get_IsUserInitiated(&userInit);
            args->put_Handled(TRUE);
            if (!tab || tab->isInternal || g_bench) return S_OK;
            // A subframe must never inherit the top document's popup grant.
            ComPtr<ICoreWebView2NewWindowRequestedEventArgs3> details;
            ComPtr<ICoreWebView2FrameInfo> frame;
            PWSTR source = nullptr;
            if (SUCCEEDED(args->QueryInterface(IID_PPV_ARGS(&details))) &&
                SUCCEEDED(details->get_OriginalSourceFrameInfo(&frame)) && frame)
                frame->get_Source(&source);
            const auto origin = search::perm_detail::NormalizeOrigin(source ? source : L"");
            CoTaskMemFree(source);
            auto dec = tab->isPrivate ? search::PermissionDecision::Ask :
                g_permissions.get(origin, search::PermissionKind::Popups);
            if (!tab->isPrivate && origin.empty() && g_permissions.get(tab->url, search::PermissionKind::Popups) ==
                    search::PermissionDecision::Deny) return S_OK;
            if (!userInit && dec != search::PermissionDecision::Allow) return S_OK;
            if (dec == search::PermissionDecision::Deny) return S_OK;
            ComPtr<ICoreWebView2Deferral> def;
            if (SUCCEEDED(args->GetDeferral(&def)) && def)
                CreateTab(tab->isPrivate, L"about:blank", args, def.Get());
            return S_OK;
        }).Get(), &token);

    // DownloadManager handoff (cancels WebView2 duplicate ONLY after enqueue() > 0!)
    ComPtr<ICoreWebView2_4> dlHost;
    if (SUCCEEDED(wv->QueryInterface(IID_PPV_ARGS(&dlHost)))) {
        dlHost->add_DownloadStarting(Callback<ICoreWebView2DownloadStartingEventHandler>(
            [id](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* args) -> HRESULT {
                if (g_bench) { args->put_Cancel(TRUE); return S_OK; }
                Tab* tab = FindTab(id);
                bool isPriv = tab && tab->isPrivate;
                ComPtr<ICoreWebView2DownloadOperation> op;
                if (FAILED(args->get_DownloadOperation(&op)) || !op) return S_OK;

                PWSTR uriRaw = nullptr;
                std::wstring uri;
                if (SUCCEEDED(op->get_Uri(&uriRaw)) && uriRaw) { uri = uriRaw; CoTaskMemFree(uriRaw); }
                PWSTR pathRaw = nullptr;
                std::wstring suggestedPath;
                if (SUCCEEDED(args->get_ResultFilePath(&pathRaw)) && pathRaw) { suggestedPath = pathRaw; CoTaskMemFree(pathRaw); }
                std::wstring suggestedName = suggestedPath.empty() ? L"" : fs::path(suggestedPath).filename().wstring();
                fs::path destDir = g_prefs.downloadsDir.empty() ? DefaultDownloadsDir() : fs::path(g_prefs.downloadsDir);

                if (g_prefs.downloadsAsk) {
                    wchar_t chosen[MAX_PATH]{};
                    wcsncpy_s(chosen, suggestedName.c_str(), _TRUNCATE);
                    OPENFILENAMEW ofn{sizeof(ofn)};
                    ofn.hwndOwner = g_hwnd;
                    ofn.lpstrFilter = L"All Files (*.*)\0*.*\0";
                    ofn.lpstrFile = chosen; ofn.nMaxFile = MAX_PATH;
                    std::wstring initDir = destDir.wstring();
                    ofn.lpstrInitialDir = initDir.c_str();
                    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
                    if (!GetSaveFileNameW(&ofn)) { args->put_Cancel(TRUE); return S_OK; }
                    destDir = fs::path(chosen).parent_path();
                    suggestedName = fs::path(chosen).filename().wstring();
                }

                // #672: optionally open PDF downloads in a tab instead of saving.
                if (g_prefs.pdfOpenInTab &&
                    (search::StartsWithIgnoreCaseAscii(uri, L"http://") || search::StartsWithIgnoreCaseAscii(uri, L"https://")) &&
                    (IsPdfUrl(uri) ||
                     (suggestedName.size() >= 4 && search::EqualsIgnoreCaseAscii(std::wstring_view(suggestedName).substr(suggestedName.size() - 4), L".pdf")))) {
                    args->put_Cancel(TRUE);
                    CreateTab(isPriv, uri);
                    return S_OK;
                }

                // #829: warn before downloading the same file twice. The segmented
                // manager uniquifies names, so an existing file means a second copy
                // is about to be made; ask-mode already prompts via its save dialog.
                if (!g_prefs.downloadsAsk && !suggestedName.empty()) {
                    std::error_code ec;
                    if (fs::exists(destDir / suggestedName, ec)) {
                        std::wstring prompt = L"'" + suggestedName + L"' is already in your downloads folder.\n\nDownload it again?";
                        if (MessageBoxW(g_hwnd, prompt.c_str(), L"SAPPION", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON1) != IDYES) {
                            args->put_Cancel(TRUE);
                            return S_OK;
                        }
                    }
                }

                // Hand off eligible HTTP/HTTPS GET downloads to segmented WinHTTP DownloadManager
                if (g_downloadManager && search::DownloadManager::canHandleUrl(uri, L"GET")) {
                    std::wstring referer = tab && !tab->isInternal ? tab->url : L"";
                    int64_t dmId = g_downloadManager->enqueue(uri, destDir, suggestedName, L"", L"", referer, isPriv);
                    if (dmId > 0) {
                        TrackRecent(dmId, isPriv);
                        args->put_Cancel(TRUE);
                        g_chrome.downloadPulseTrigger++;
                        SetToast(L"Downloading " + (suggestedName.empty() ? search::HostOfUrl(uri) : suggestedName));
                        KickAnimation();
                        return S_OK;
                    }
                }

                // Clean fallback to native WebView2 download (blob:/data:/auth)
                search::DownloadEntry e;
                e.id = (int)g_nextFallbackDownloadId++;
                TrackRecent(e.id, isPriv);
                if (!g_prefs.downloadsDir.empty() && !suggestedName.empty()) {
                    std::wstring full = (destDir / suggestedName).wstring();
                    args->put_ResultFilePath(full.c_str());
                    e.path = full;
                } else {
                    e.path = suggestedPath;
                }
                e.fileName = fs::path(e.path).filename().wstring();
                e.url = uri;
                INT64 total = 0; op->get_TotalBytesToReceive(&total); e.total = total;
                g_fallbackDownloads.insert(g_fallbackDownloads.begin(), e);
                int dlId = e.id;
                EventRegistrationToken tk{};
                op->add_BytesReceivedChanged(Callback<ICoreWebView2BytesReceivedChangedEventHandler>(
                    [dlId](ICoreWebView2DownloadOperation* o, IUnknown*) -> HRESULT {
                        if (g_closing) return S_OK;
                        INT64 rx = 0; o->get_BytesReceived(&rx);
                        for (auto& d : g_fallbackDownloads) if (d.id == dlId) { d.received = rx; break; }
                        PostMessageW(g_hwnd, WM_APP_DOWNLOAD_TICK, 0, 0);
                        return S_OK;
                    }).Get(), &tk);
                auto* owner = FindTab(id);
                const uint64_t generation = owner ? owner->viewGeneration : 0;
                if (owner) {
                    ++owner->webDownloads;
                    RestoreTabMemory(owner);
                }
                op->add_StateChanged(Callback<ICoreWebView2StateChangedEventHandler>(
                    [dlId, id, generation, inProgress = true](ICoreWebView2DownloadOperation* o, IUnknown*) mutable -> HRESULT {
                        if (g_closing) return S_OK;
                        COREWEBVIEW2_DOWNLOAD_STATE st{};
                        if (FAILED(o->get_State(&st))) return S_OK;
                        const bool running = st == COREWEBVIEW2_DOWNLOAD_STATE_IN_PROGRESS;
                        if (running != inProgress) {
                            inProgress = running;
                            if (auto* t = FindTab(id); t && t->viewGeneration == generation) {
                                if (running) { ++t->webDownloads; RestoreTabMemory(t); }
                                else if (t->webDownloads) --t->webDownloads;
                                UpdateLifecycleSweepTimer();
                            }
                        }
                        for (auto& d : g_fallbackDownloads) if (d.id == dlId) {
                            if (st == COREWEBVIEW2_DOWNLOAD_STATE_COMPLETED) {
                                d.state = L"completed";
                                SetToast(L"Downloaded " + d.fileName);
                            } else if (st == COREWEBVIEW2_DOWNLOAD_STATE_INTERRUPTED) {
                                d.state = L"interrupted";
                            }
                            break;
                        }
                        PostMessageW(g_hwnd, WM_APP_DOWNLOAD_TICK, 0, 0);
                        return S_OK;
                    }).Get(), &tk);
                SetToast(L"Downloading " + e.fileName);
                return S_OK;
            }).Get(), &token);
    }

    // Suppress delivery as well as prompts, even when the runtime has a prior grant.
    ComPtr<ICoreWebView2_24> notify;
    if (SUCCEEDED(wv->QueryInterface(IID_PPV_ARGS(&notify)))) {
        notify->add_NotificationReceived(Callback<ICoreWebView2NotificationReceivedEventHandler>(
            [id](ICoreWebView2*, ICoreWebView2NotificationReceivedEventArgs* args) -> HRESULT {
                auto* owner = FindTab(id);
                PWSTR sender = nullptr;
                args->get_SenderOrigin(&sender);
                auto origin = search::perm_detail::NormalizeOrigin(sender ? sender : L"");
                CoTaskMemFree(sender);
                const bool allowed = owner && !owner->isInternal && !g_bench && !g_prefs.notificationsPaused &&
                    !origin.empty() && (owner->isPrivate ? owner->privateNotices.contains(origin) :
                    g_permissions.get(origin,search::PermissionKind::Notifications) == search::PermissionDecision::Allow);
                if (!allowed) {
                    args->put_Handled(TRUE);
                    ComPtr<ICoreWebView2Notification> notice;
                    if (SUCCEEDED(args->get_Notification(&notice)) && notice) notice->ReportClosed();
                }
                return S_OK;
            }).Get(), &token);
    }
    // Real PermissionRequested backed by PermissionStore + native PermPromptView
    wv->add_PermissionRequested(Callback<ICoreWebView2PermissionRequestedEventHandler>(
        [id](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* args) -> HRESULT {
            auto* tab = FindTab(id);
            ComPtr<ICoreWebView2PermissionRequestedEventArgs3> details;
            // Keep one source of truth. A second saved decision in WebView2
            // could outlive a reset in Settings or a private session.
            if (FAILED(args->QueryInterface(IID_PPV_ARGS(&details))) ||
                FAILED(details->put_SavesInProfile(FALSE)) || g_bench || !tab || tab->isInternal) {
                args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
                return S_OK;
            }
            COREWEBVIEW2_PERMISSION_KIND rawKind{};
            args->get_PermissionKind(&rawKind);
            auto kindOpt = search::PermissionKindFromWebView2(rawKind);
            if (!kindOpt) return S_OK;
            PWSTR raw = nullptr;
            args->get_Uri(&raw);
            const auto origin = search::perm_detail::NormalizeOrigin(raw ? raw : L"");
            CoTaskMemFree(raw);
            args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
            if (origin.empty()) return S_OK;
            if (*kindOpt == search::PermissionKind::Notifications && g_prefs.notificationsPaused) return S_OK;
            auto fallback = (*kindOpt == search::PermissionKind::Notifications && !g_prefs.notificationsAsk)
                ? search::PermissionDecision::Deny : search::PermissionDecision::Ask;
            const auto saved = tab->isPrivate ? fallback : g_permissions.get(origin, *kindOpt, fallback);
            if (saved != search::PermissionDecision::Ask) {
                args->put_State(search::PermissionDecisionToWebView2State(saved));
                return S_OK;
            }
            if (g_pendingPerm || tab != ActiveTab()) return S_OK;
            ComPtr<ICoreWebView2Deferral> def;
            if (SUCCEEDED(args->GetDeferral(&def)) && def) {
                g_pendingPerm = PendingPermission{id, origin, *kindOpt, args, def};
                SyncChromeAndLayout();
            }
            return S_OK;
        }).Get(), &token);

    // Real ProcessFailed kind dispatch + CrashBannerView recovery UI
    wv->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>(
        [id](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* args) -> HRESULT {
            if (g_bench) { BenchFinish(6); return S_OK; }
            COREWEBVIEW2_PROCESS_FAILED_KIND kind{};
            args->get_ProcessFailedKind(&kind);
            if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED ||
                (g_pendingPerm && g_pendingPerm->tabId == id)) CancelPermissionPrompt();
            if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED) {
                g_env.Reset();
                g_envReady = false;
                g_envStarting = false;
                g_lifecycle.clear();
                for (auto& t2 : g_tabs) {
                    ++t2->viewGeneration;
                    if (t2->controller) { t2->controller.Reset(); t2->webview.Reset(); t2->find.Reset(); }
                    t2->started = false;
                    t2->crashed = true;
                    t2->unresponsive = false;
                }
                SetToast(L"Browser engine stopped — click Reload tab to recover");
                SyncChromeAndLayout();
                return S_OK;
            }
            auto* tab = FindTab(id);
            if (!tab) return S_OK;
            if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED ||
                kind == COREWEBVIEW2_PROCESS_FAILED_KIND_FRAME_RENDER_PROCESS_EXITED) {
                tab->crashed = true;
                tab->unresponsive = false;
                tab->loading = false;
                if (tab == ActiveTab() || tab->id == g_splitTabId) SyncChromeAndLayout();
                else MarkChromeDirty();
            } else if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_UNRESPONSIVE) {
                tab->crashed = true;
                tab->unresponsive = true;
                if (tab == ActiveTab() || tab->id == g_splitTabId) SyncChromeAndLayout();
                else MarkChromeDirty();
            }
            return S_OK;
        }).Get(), &token);

    // Unified AcceleratorKeyPressed
    t->controller->add_AcceleratorKeyPressed(Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(
        [](ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* args) -> HRESULT {
            UINT vk = 0; args->get_VirtualKey(&vk);
            COREWEBVIEW2_KEY_EVENT_KIND kind{}; args->get_KeyEventKind(&kind);
            if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN && kind != COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN) return S_OK;
            const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            const bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
            if (DispatchShortcut(vk, ctrl, shift, alt, false, true)) {
                args->put_Handled(TRUE);
            }
            return S_OK;
        }).Get(), &token);
}

static bool MapSpecialHosts(Tab* tab) {
    ComPtr<ICoreWebView2_3> host;
    if (FAILED(tab->webview.As(&host))) return false;
    if (tab->url == kHelloUrl) {
        wchar_t exe[32768]{};
        if (!GetModuleFileNameW(nullptr, exe, 32768)) return false;
        auto folder = fs::path(exe).parent_path() / L"hello";
        return fs::exists(folder / L"index.html") &&
               SUCCEEDED(host->SetVirtualHostNameToFolderMapping(
                   L"search-hello.test", folder.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY));
    }
    if (tab->isInternal) {
        if (!EnsureInternalHostFiles()) return false;
        auto folder = g_dataDir / L"internal";
        return SUCCEEDED(host->SetVirtualHostNameToFolderMapping(
            L"search.internal", folder.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY));
    }
    return true;
}

static void FailTab(Tab* t, HRESULT hr) {
    if (!t) return;
    t->started = false;
    if (t->popupDeferral) { t->popupDeferral->Complete(); t->popupDeferral.Reset(); t->popup.Reset(); }
    SetToast(L"Engine error " + std::to_wstring((long)hr));
    if (g_bench) BenchFinish(4);
}

static void EnsureTabWebView(Tab* t) {
    if (!t || g_closing || t->started || (!t->popup && !t->prepareRequested && (t->url.empty() || t->url == L"about:blank"))) return;
    if (!g_envReady) { t->prepareRequested = true; EnsureEnvironment(); return; }
    // Clip an owned container, never WebView2's internal child windows.
    if (!t->pageContainer) {
        t->pageContainer = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                                      0, 0, 1, 1, g_hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!t->pageContainer) { FailTab(t, HRESULT_FROM_WIN32(GetLastError())); return; }
    }
    t->started = true;
    t->prepareRequested = false;
    t->discarded = false;
    t->asleep = false;
    const int id = t->id;
    auto created = [id](HRESULT hr, ICoreWebView2Controller* controller) -> HRESULT {
        auto* tab = FindTab(id);
        if (!tab) { if (controller) controller->Close(); return S_OK; }
        if (FAILED(hr) || !controller) { FailTab(tab, FAILED(hr) ? hr : E_FAIL); return S_OK; }
        ++tab->viewGeneration;
        tab->lowTargetTried = tab->suspendPending = tab->cancelSuspend = tab->memoryLow = tab->asleep = false;
        tab->webDownloads = 0;
        tab->retrySuspendAt = 0;
        tab->findEventsHooked = false;
        tab->playingAudio = false;
        tab->visible.reset();
        tab->lastBounds.reset();
        tab->controller = controller;
        if (FAILED(controller->get_CoreWebView2(&tab->webview)) || !tab->webview) {
            controller->Close(); tab->controller.Reset(); FailTab(tab, E_FAIL); return S_OK;
        }
        ComPtr<ICoreWebView2_13> profileHost;
        ComPtr<ICoreWebView2Profile> profile;
        BOOL actual = FALSE;
        bool verified = SUCCEEDED(tab->webview.As(&profileHost)) &&
            SUCCEEDED(profileHost->get_Profile(&profile)) && profile &&
            SUCCEEDED(profile->get_IsInPrivateModeEnabled(&actual));
        if (g_bench) { g_privateVerified = verified; g_actualPrivate = actual != FALSE; g_controllerMs = MsSinceStart(); }
        if (!verified || ((actual != FALSE) != tab->isPrivate)) {
            controller->Close(); tab->webview.Reset(); tab->controller.Reset();
            FailTab(tab, E_ACCESSDENIED); return S_OK;
        }
        if (!MapSpecialHosts(tab) || !ApplyWebViewSettings(tab)) {
            controller->Close(); tab->webview.Reset(); tab->controller.Reset();
            FailTab(tab, E_FAIL); return S_OK;
        }
        AttachHandlers(tab);

        if (g_bench) {
            ComPtr<ICoreWebView2Settings> s; ComPtr<ICoreWebView2Settings4> s4; BOOL en = FALSE;
            if (SUCCEEDED(tab->webview->get_Settings(&s)) && SUCCEEDED(s.As(&s4)) &&
                SUCCEEDED(s4->get_IsPasswordAutosaveEnabled(&en))) g_benchPasswordAutosave = en ? 1 : 0;
        }

        g_lifecycle.upsertTab({tab->id,
                               tab == ActiveTab() ? search::TabLifecycleState::Active : search::TabLifecycleState::Background,
                               GetTickCount64(), tab->pinned, tab->playingAudio, false, false, false, false,
                               tab->isPrivate, tab->id == g_splitTabId, false, 0});
        SyncChromeAndLayout();

        if (tab->popup) {
            tab->popup->put_NewWindow(tab->webview.Get());
            tab->popupDeferral->Complete();
            tab->popupDeferral.Reset(); tab->popup.Reset();
        } else if (tab->isInternal) {
            std::wstring nav = std::wstring(kInternalHostUrl) + L"?v=" + g_internalPageVersion + L"&route=" + tab->internalRoute + L"&page=" + tab->internalPage;
            tab->webview->Navigate(nav.c_str());
        } else if (!tab->url.empty() && tab->url != L"about:blank") {
            tab->webview->Navigate(tab->url.c_str());
            if (tab == ActiveTab() && !g_bench) controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        }
        return S_OK;
    };

    ComPtr<ICoreWebView2Environment10> env10;
    HRESULT hr = g_env.As(&env10);
    ComPtr<ICoreWebView2ControllerOptions> opts;
    if (SUCCEEDED(hr)) hr = env10->CreateCoreWebView2ControllerOptions(&opts);
    std::wstring profName = g_bench ? L"Default"
        : search::SanitizeProfileFolderName(g_profiles.active() ? g_profiles.active()->profileName : L"Default");
    // Double hyphens cannot be produced by SanitizeProfileFolderName.
    if (g_envExtensionsActive && t->isInternal) profName = L"Search--WebUI";
    else if (g_envExtensionsActive && t->isPrivate) profName = L"Search--Private";
    if (SUCCEEDED(hr) && opts) hr = opts->put_ProfileName(profName.c_str());
    if (SUCCEEDED(hr) && opts) hr = opts->put_IsInPrivateModeEnabled(t->isPrivate ? TRUE : FALSE);
    if (SUCCEEDED(hr) && opts) {
        hr = env10->CreateCoreWebView2ControllerWithOptions(
            t->pageContainer, opts.Get(), Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(created).Get());
    } else if (profName == L"Default" && !t->isPrivate && !t->popup) {
        hr = g_env->CreateCoreWebView2Controller(
            t->pageContainer, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(created).Get());
    }
    if (FAILED(hr)) FailTab(t, hr);
}

static std::wstring UserDataDir() {
    if (g_bench) {
        auto folder = fs::absolute(fs::path(search::Utf8ToWide(g_benchOutPrefix))).parent_path();
        return (folder / L"test-profiles" / (L"probe-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()))).wstring();
    }
    return (g_dataDir / L"WebView2").wstring();
}

static void EnsureEnvironment() {
    if (g_envReady || g_envStarting || g_closing) return;
    g_envStarting = true;
    std::wstring udf = UserDataDir();
    std::error_code ec; fs::create_directories(udf, ec);

    ComPtr<ICoreWebView2EnvironmentOptions> envOpts;
    g_envExtensionsActive = false;
    if (!g_bench && g_extensionsEnabled) {
        auto opts = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
        if (opts && SUCCEEDED(search::enableExtensionsOnEnvOptions(opts.Get()))) {
            envOpts = opts;
            g_envExtensionsActive = true;
        }
    }

    HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
        nullptr, udf.c_str(), envOpts.Get(),
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
                g_envStarting = false;
                if (g_closing) return S_OK;
                if (FAILED(hr) || !env) { FailTab(ActiveTab(), FAILED(hr) ? hr : E_FAIL); return S_OK; }
                g_env = env; g_envReady = true; g_envMs = MsSinceStart();
                // Restoring a session must not navigate every saved URL. Only
                // create visible panes and tabs explicitly requested while the
                // environment was starting (including pending popups).
                for (auto& t : g_tabs) {
                    if (t.get() == ActiveTab() || t->id == g_splitTabId || t->popup || t->prepareRequested)
                        EnsureTabWebView(t.get());
                }
                return S_OK;
            }).Get());
    if (FAILED(hr)) { g_envStarting = false; FailTab(ActiveTab(), hr); }
}

// ------------------------------------------------------------------ Adaptive Tab Lifecycle Sweep
static bool CanSleepTab(const Tab* t) {
    return g_prefs.tabsSleep && t->controller && t->webview && !t->visible.value_or(true) &&
           t != ActiveTab() && t->id != g_splitTabId && !t->pinned && !t->playingAudio &&
           !t->loading && !t->webDownloads && !t->crashed && !t->popupDeferral &&
           !(g_pendingPerm && g_pendingPerm->tabId == t->id);
}

static void UpdateLifecycleSweepTimer() {
    if (g_bench || g_closing || !g_hwnd) return;
    // Timeouts apply below the RAM budget as well. Stop polling when nothing
    // eligible remains, including idle sessions with only suspended tabs.
    const bool need = g_prefs.tabsSleep && std::any_of(g_tabs.begin(), g_tabs.end(), [](const auto& t) {
        return !t->asleep && !t->suspendPending && CanSleepTab(t.get());
    });
    // Lower the target soon after hiding a tab. Keep the expensive renderer
    // process sample on its own minute timer. Never restart on each repaint.
    const bool early = need && std::any_of(g_tabs.begin(), g_tabs.end(), [](const auto& t) {
        return !t->lowTargetTried && !t->memoryLow && !t->asleep && !t->suspendPending && CanSleepTab(t.get());
    });
    if (early && !g_lowMemoryArmed) {
        g_lowMemoryArmed = SetTimer(g_hwnd,kTimerLowerMemory,
            static_cast<UINT>(search::LifecycleConfig{}.lowMemoryAfterMs),nullptr) != 0;
    } else if (!early && g_lowMemoryArmed) {
        KillTimer(g_hwnd,kTimerLowerMemory);
        g_lowMemoryArmed = false;
    }
    if (need && !g_lifecycleSweepArmed) {
        g_lifecycleSweepArmed = SetTimer(g_hwnd, kTimerLifecycleSweep, 60'000, nullptr) != 0;
    } else if (!need && g_lifecycleSweepArmed) {
        KillTimer(g_hwnd, kTimerLifecycleSweep);
        g_lifecycleSweepArmed = false;
    }
}

static void RestoreTabMemory(Tab* t) {
    t->retrySuspendAt = 0;
    t->lowTargetTried = false;
    if (t->suspendPending) t->cancelSuspend = true;
    if (!t->webview || (!t->asleep && !t->memoryLow)) return;
    if (t->asleep) {
        ComPtr<ICoreWebView2_3> w3;
        if (FAILED(t->webview.As(&w3)) || FAILED(w3->Resume())) return;
        t->asleep = false;
    }
    if (t->memoryLow) {
        ComPtr<ICoreWebView2_19> w19;
        if (FAILED(t->webview.As(&w19)) ||
            FAILED(w19->put_MemoryUsageTargetLevel(COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_NORMAL))) return;
        t->memoryLow = false;
    }
    g_lifecycle.applyAction({t->id, search::LifecycleActionKind::RestoreNormal,
        t == ActiveTab() ? search::TabLifecycleState::Active : search::TabLifecycleState::Background});
}

static void RequestTabSuspend(Tab* t) {
    if (t->asleep || t->suspendPending || GetTickCount64() < t->retrySuspendAt || !CanSleepTab(t)) return;
    ComPtr<ICoreWebView2_3> w3;
    if (FAILED(t->webview.As(&w3))) return;
    t->suspendPending = true;
    t->cancelSuspend = false;
    HRESULT hr = w3->TrySuspend(Callback<ICoreWebView2TrySuspendCompletedHandler>(
        [id = t->id, generation = t->viewGeneration](HRESULT result, BOOL suspended) -> HRESULT {
            auto* tab = FindTab(id);
            if (!tab || tab->viewGeneration != generation) return S_OK;
            tab->suspendPending = false;
            if (SUCCEEDED(result) && suspended) {
                tab->asleep = true;
                if (tab->cancelSuspend || !CanSleepTab(tab)) {
                    // Activation, split view or media start raced the completion.
                    RestoreTabMemory(tab);
                } else {
                    g_lifecycle.applyAction({id, search::LifecycleActionKind::TrySuspend,
                                             search::TabLifecycleState::Suspended});
                }
                MarkChromeDirty();
            } else if (!tab->cancelSuspend) {
                tab->retrySuspendAt = GetTickCount64() + 120'000;
            }
            UpdateLifecycleSweepTimer();
            return S_OK;
        }).Get());
    if (FAILED(hr)) {
        t->suspendPending = false;
        t->retrySuspendAt = GetTickCount64() + 120'000;
    }
}

static void ApplyLifecyclePolicy() {
    if (g_bench || g_closing || !g_prefs.tabsSleep) return;
    for (auto& t : g_tabs) {
        if (!t->controller) continue;
        g_lifecycle.setFlags(t->id, t->pinned, t->playingAudio, t->webDownloads != 0,
                             false, false, !CanSleepTab(t.get()), t->isPrivate, t->id == g_splitTabId);
    }
    for (const auto& a : g_lifecycle.evaluate(GetTickCount64())) {
        Tab* t = FindTab((int)a.tabId);
        if (!t || !t->webview) continue;
        if (a.kind == search::LifecycleActionKind::RestoreNormal) {
            RestoreTabMemory(t);
        } else if (!CanSleepTab(t) || t->asleep || t->suspendPending) {
            continue;
        } else if (a.kind == search::LifecycleActionKind::SetMemoryLow) {
            // Unsupported runtimes fall back to the minute sweep, never a five-second retry loop.
            t->lowTargetTried = true;
            ComPtr<ICoreWebView2_19> w19;
            if (SUCCEEDED(t->webview.As(&w19)) &&
                SUCCEEDED(w19->put_MemoryUsageTargetLevel(COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_LOW))) {
                t->memoryLow = true;
                g_lifecycle.applyAction(a);
            }
        } else if (a.kind == search::LifecycleActionKind::TrySuspend ||
                   a.kind == search::LifecycleActionKind::DiscardController) {
            // WebView2 cannot prove a page has no unsaved edits. Under pressure
            // suspend early instead of permanently destroying live page state.
            RequestTabSuspend(t);
        }
    }
    UpdateLifecycleSweepTimer();
}

// A renderer can host frames from unrelated tabs. Attribute private commit
// only when the runtime reports exactly one frame and it is a known top
// frame. Missing, shared and subframe-only samples stay unknown (zero).
static void SampleRendererMemory() {
    std::map<UINT32, std::pair<int, uint64_t>> owners;
    for (const auto& t : g_tabs) {
        if (!t->webview) continue;
        g_lifecycle.setEstimatedPrivateBytes(t->id, 0);
        ComPtr<ICoreWebView2_20> view;
        UINT32 frameId = 0;
        if (SUCCEEDED(t->webview.As(&view)) && SUCCEEDED(view->get_FrameId(&frameId))) {
            if (!owners.try_emplace(frameId, t->id, t->viewGeneration).second)
                owners[frameId].first = -1;
        }
    }
    ComPtr<ICoreWebView2Environment13> env;
    if (owners.empty() || !g_env || FAILED(g_env.As(&env))) { ApplyLifecyclePolicy(); return; }
    auto callback = Callback<ICoreWebView2GetProcessExtendedInfosCompletedHandler>(
        [owners = std::move(owners), environment = g_env](HRESULT status, ICoreWebView2ProcessExtendedInfoCollection* infos) -> HRESULT {
            if (g_closing || environment.Get() != g_env.Get()) return S_OK;
            UINT32 count = 0;
            if (SUCCEEDED(status) && infos) infos->get_Count(&count);
            for (UINT32 i = 0; i < count; ++i) {
                ComPtr<ICoreWebView2ProcessExtendedInfo> item;
                ComPtr<ICoreWebView2FrameInfoCollection> frames;
                ComPtr<ICoreWebView2FrameInfoCollectionIterator> it;
                ComPtr<ICoreWebView2FrameInfo> frame;
                ComPtr<ICoreWebView2FrameInfo2> detail;
                ComPtr<ICoreWebView2ProcessInfo> process;
                BOOL more = FALSE;
                UINT32 key = 0;
                INT32 pid = 0;
                if (FAILED(infos->GetValueAtIndex(i, &item)) || !item ||
                    FAILED(item->get_AssociatedFrameInfos(&frames)) || !frames ||
                    FAILED(frames->GetIterator(&it)) || !it || FAILED(it->get_HasCurrent(&more)) || !more ||
                    FAILED(it->GetCurrent(&frame)) || !frame || FAILED(it->MoveNext(&more)) || more ||
                    FAILED(frame.As(&detail)) || FAILED(detail->get_FrameId(&key))) continue;
                const auto owner = owners.find(key);
                if (owner == owners.end()) continue;
                auto* tab = FindTab(owner->second.first);
                if (!tab || tab->viewGeneration != owner->second.second ||
                    FAILED(item->get_ProcessInfo(&process)) || !process ||
                    FAILED(process->get_ProcessId(&pid)) || pid <= 0) continue;
                HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, (DWORD)pid);
                if (!handle) continue;
                PROCESS_MEMORY_COUNTERS_EX counters{};
                if (K32GetProcessMemoryInfo(handle, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)))
                    g_lifecycle.setEstimatedPrivateBytes(tab->id, counters.PrivateUsage);
                CloseHandle(handle);
            }
            ApplyLifecyclePolicy();
            return S_OK;
        });
    if (FAILED(env->GetProcessExtendedInfos(callback.Get()))) ApplyLifecyclePolicy();
}

static void RunLifecycleSweep() {
    if (!g_bench && !g_closing && g_prefs.tabsSleep) SampleRendererMemory();
}

// ------------------------------------------------------------------ Tab operations
static int CreateTab(bool isPrivate, const std::wstring& url,
                     ICoreWebView2NewWindowRequestedEventArgs* popup,
                     ICoreWebView2Deferral* deferral,
                     bool pinned, const std::wstring& title,
                     const std::wstring& groupId) {
    auto t = std::make_unique<Tab>(isPrivate);
    t->id = g_nextId++;
    t->popup = popup; t->popupDeferral = deferral;
    t->pinned = pinned;
    t->spaceId = g_spaces.activeSpaceId;
    t->groupId = groupId;
    t->url = url.empty() ? L"about:blank" : url;
    t->isInternal = search::IsInternalUrl(t->url);
    t->isPdf = IsPdfUrl(t->url);
    if (t->isInternal) {
        ParseInternalUrl(t->url, t->internalRoute, t->internalPage);
        t->title = InternalTitleFor(t->internalRoute);
    } else {
        t->title = !title.empty() ? title : (isPrivate ? L"Private tab" : L"New tab");
    }
    int insertIdx = (int)g_tabs.size();
    if (!popup && g_prefs.tabsNewPlace == L"top") insertIdx = 0;
    else if (!popup && g_prefs.tabsNewPlace == L"next" && g_active >= 0) insertIdx = (std::min)((int)g_tabs.size(), g_active + 1);
    int newId = t->id;
    g_tabs.insert(g_tabs.begin() + insertIdx, std::move(t));
    SelectTab(insertIdx);
    ScheduleSessionSave();
    return newId;
}

static void CloseTab(int idx) {
    if (idx < 0 || idx >= (int)g_tabs.size()) return;
    auto& dying = g_tabs[idx];
    const int dyingId = dying->id;
    if (dyingId == g_splitTabId) g_splitTabId = -1;
    if (g_pendingPerm && g_pendingPerm->tabId == dyingId) CancelPermissionPrompt();
    if (!dying->isPrivate && !dying->url.empty() && dying->url != L"about:blank" && !dying->isInternal && MayRememberPage(dying->url)) {
        g_archive.insert(g_archive.begin(), {dying->title, dying->url, dying->groupId, dying->spaceId, search::NowEpoch()});
        if (g_archive.size() > 50) g_archive.resize(50);
        SaveArchive();
    }
    if (idx == g_active && g_fullscreen) SetFullscreen(false);
    int next = search::SelectionAfterClose(g_active, idx, (int)g_tabs.size() - 1);
    if (g_prefs.tabsCloseGoesBack && idx == g_active && g_prevActiveTabId >= 0) {
        int prevIdx = FindTabIndex(g_prevActiveTabId);
        if (prevIdx >= 0 && prevIdx != idx) next = prevIdx > idx ? prevIdx - 1 : prevIdx;
    }
    if (dying->popupDeferral) dying->popupDeferral->Complete();
    if (dying->controller) dying->controller->Close();
    g_lifecycle.removeTab(dyingId);
    g_tabs.erase(g_tabs.begin() + idx);
    g_active = -1;
    if (g_tabs.empty()) { CreateTab(false, L"about:blank"); return; }
    SelectTab(std::clamp(next, 0, (int)g_tabs.size() - 1));
    UpdateLifecycleSweepTimer();
    ScheduleSessionSave();
}

static void SelectTab(int idx) {
    StopVoice();
    overlay::HideHint();
    if (idx < 0 || idx >= (int)g_tabs.size()) return;
    HidePopupOverlay();
    if (idx != g_active && g_fullscreen) SetFullscreen(false);
    if (g_pendingPerm && g_pendingPerm->tabId != g_tabs[idx]->id) CancelPermissionPrompt();
    if (auto* old = ActiveTab(); old && old->id != g_tabs[idx]->id) {
        if (old->manager) {
            old->lockManager();
            HydrateInternalTab(old);
        }
        g_prevActiveTabId = old->id;
    }
    g_active = idx;
    g_addrEditing = false;
    HideSuggestOverlay();
    g_chrome.showQuick = false;
    Tab* t = g_tabs[idx].get();
    t->lastActiveTickMs = GetTickCount64();
    g_lifecycle.activateTab(t->id, t->lastActiveTickMs);
    EnsureTabWebView(t);
    RestoreTabMemory(t);
    SyncChromeAndLayout();
    // Auto-scroll active tab into view inside sidebar rail (BUG-35 fix!)
    for (int vi = 0; vi < (int)g_chrome.tabs.size(); ++vi) {
        if (g_chrome.tabs[vi].id == t->id) {
            g_renderer.ensureTabVisible(vi, g_prefs, g_chrome);
            break;
        }
    }
    KickAnimation();
}

// Switch spaces for real: set the active space AND activate a tab that belongs
// to it. Only setting activeSpaceId left the previous space's tab active and
// visible (IsTabInVisibleSpace exempts the active tab), so the page never
// changed even though the sidebar list did — "spaces sometimes don't switch".
static void SwitchToSpace(const std::wstring& spaceId, bool force) {
    const bool wasActive = (spaceId == g_spaces.activeSpaceId);
    if (!g_spaces.activate(spaceId)) return;
    if (wasActive && !force) return; // already here: clicking the current space is a no-op
    if (!g_prefs.spacesEnabled) {
        SaveSpaces(); RefreshTheme(); SyncChromeAndLayout();
        return;
    }
    SaveSpaces(); RefreshTheme();
    // A split partner from the previous space does not follow the switch.
    if (g_splitTabId >= 0) {
        Tab* sec = FindTab(g_splitTabId);
        if (sec && !sec->pinned && !sec->isPrivate && sec->spaceId != spaceId)
            g_splitTabId = -1;
    }
    // Prefer this space's own first tab, then any tab visible in every space
    // (pinned/private), otherwise start with a blank tab in the new space.
    for (int i = 0; i < (int)g_tabs.size(); ++i) {
        if (g_tabs[i]->spaceId == spaceId) { SelectTab(i); return; }
    }
    for (int i = 0; i < (int)g_tabs.size(); ++i) {
        if (IsTabInVisibleSpace(g_tabs[i].get())) { SelectTab(i); return; }
    }
    CreateTab(false, L"about:blank"); // stamps the new active spaceId; selects itself
}

static void OpenInternalPage(const std::wstring& route, const std::wstring& page) {
    for (int i = 0; i < (int)g_tabs.size(); ++i) {
        if (g_tabs[i]->isInternal && g_tabs[i]->internalRoute == route) {
            g_tabs[i]->internalPage = page;
            g_tabs[i]->url = route == L"settings" ? L"search://settings/" + page : L"search://" + route;
            SelectTab(i);
            HydrateInternalTab(g_tabs[i].get());
            return;
        }
    }
    std::wstring u = route == L"settings" ? L"search://settings/" + page : L"search://" + route;
    CreateTab(false, u);
}

static void NavigateActive(const std::wstring& raw) {
    StopVoice();
    overlay::HideHint();
    if (g_bench) return;
    Tab* t = ActiveTab();
    if (!t) return;
    if (raw == L"reload:") {
        if (t->crashed) { t->crashed = false; t->unresponsive = false; t->started = false; EnsureTabWebView(t); SyncChromeAndLayout(); return; }
        if (t->webview) { t->readerActive = false; t->webview->Reload(); }
        return;
    }
    if (raw == L"back:") { if (t->webview) t->webview->GoBack(); return; }
    if (raw == L"fwd:") { if (t->webview) t->webview->GoForward(); return; }
    std::wstring target = search::NormalizeAddress(raw, g_prefs.searchEngine, g_prefs.searchCustom, g_prefs.privacyHttpsFirst, g_permissions.listHttpAllowedHosts());
    g_addrEditing = false;
    t->centerDraft.clear();
    t->addressDraft.clear();
    HideSuggestOverlay();
    if (search::IsInternalUrl(target)) {
        std::wstring route, page;
        ParseInternalUrl(target, route, page);
        OpenInternalPage(route, page);
        return;
    }
    if (t->isInternal) {
        CreateTab(false, target);
        return;
    }
    t->phishVisible = false;
    t->crashed = false;
    t->unresponsive = false;
    t->url = target;
    t->isPdf = IsPdfUrl(target);
    if (t->title.empty() || t->title == L"New tab") t->title = search::PrettyUrl(target);
    if (t->webview) {
        if (!ApplyWebViewSettings(t)) { SetToast(L"Navigation blocked. Browser settings unavailable."); return; }
        if (!MapSpecialHosts(t)) { SetToast(L"Diagnostics unavailable"); return; }
        t->webview->Navigate(t->url.c_str());
        if (t->controller) t->controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    } else {
        SetToast(L"Starting browser engine…");
        t->prepareRequested = true;
        EnsureTabWebView(t);
    }
    SyncChromeAndLayout();
    ScheduleSessionSave();
}

// ------------------------------------------------------------------ Find with match counts (BUG-15)
static void EnsureFindObject(Tab* t) {
    if (!t || !t->webview || t->findEventsHooked) return;
    ComPtr<ICoreWebView2_28> host;
    if (FAILED(t->webview.As(&host)) || FAILED(host->get_Find(&t->find)) || !t->find) return;
    t->findEventsHooked = true;
    int tid = t->id;
    EventRegistrationToken tk{};
    t->find->add_ActiveMatchIndexChanged(Callback<ICoreWebView2FindActiveMatchIndexChangedEventHandler>(
        [tid](ICoreWebView2Find* sender, IUnknown*) -> HRESULT {
            auto* tab = FindTab(tid);
            if (!tab) return S_OK;
            INT32 idx = 0; sender->get_ActiveMatchIndex(&idx);
            tab->findMatchIndex = idx;
            if (tab == ActiveTab()) MarkChromeDirty();
            return S_OK;
        }).Get(), &tk);
    t->find->add_MatchCountChanged(Callback<ICoreWebView2FindMatchCountChangedEventHandler>(
        [tid](ICoreWebView2Find* sender, IUnknown*) -> HRESULT {
            auto* tab = FindTab(tid);
            if (!tab) return S_OK;
            INT32 cnt = 0; sender->get_MatchCount(&cnt);
            tab->findMatchCount = cnt;
            if (tab == ActiveTab()) MarkChromeDirty();
            return S_OK;
        }).Get(), &tk);
}

static void CloseFindBar() {
    g_chrome.findVisible = false;
    if (Tab* t = ActiveTab()) {
        if (t->find) t->find->Stop();
        t->findTerm.clear();
        t->findMatchIndex = 0;
        t->findMatchCount = 0;
    }
    SyncChromeAndLayout();
    KickAnimation();
}

static void DoFind(bool next, bool restartIfChanged) {
    Tab* t = ActiveTab();
    if (!t || !t->webview || !g_findEdit) return;
    EnsureFindObject(t);
    ComPtr<ICoreWebView2Environment15> env15;
    if (!t->find || FAILED(g_env.As(&env15))) {
        if (!restartIfChanged) SetToast(L"Find unavailable");
        return;
    }
    wchar_t buf[512]{};
    GetWindowTextW(g_findEdit, buf, 512);
    if (!buf[0]) {
        t->find->Stop();
        t->findTerm.clear();
        t->findMatchIndex = 0;
        t->findMatchCount = 0;
        MarkChromeDirty();
        return;
    }
    if (t->findTerm == buf) {
        if (!restartIfChanged) {
            if (next) t->find->FindNext();
            else t->find->FindPrevious();
        }
        return;
    }
    ComPtr<ICoreWebView2FindOptions> opts;
    if (FAILED(env15->CreateFindOptions(&opts))) return;
    opts->put_FindTerm(buf);
    opts->put_SuppressDefaultFindDialog(TRUE);
    t->findTerm = buf;
    t->find->Start(opts.Get(), Callback<ICoreWebView2FindStartCompletedHandler>(
        [](HRESULT) -> HRESULT { return S_OK; }).Get());
}

// Run native confirmation and the picker outside WebView2 callbacks. The
// renderer never supplies a filename, a profile or an executable command.
static void LoadExtensionInteractive(int id, bool turnOff) {
    if (!ExtensionsPage(id)) return;
    if (turnOff) {
        if (!g_extensionsEnabled || MessageBoxW(g_hwnd,
                L"Turn off extension support for all profiles after restart? Installed extensions will be kept.",
                L"Turn off extensions", MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2) != IDYES ||
                !ExtensionsPage(id)) return;
        if (!search::WriteFileAtomic(g_dataDir / L"extensions.enabled", "0")) {
            HydrateInternalTab(FindTab(id), L"Could not save extension preference");
            return;
        }
        g_extensionsEnabled = false;
        HydrateInternalTab(FindTab(id), g_envExtensionsActive ? L"Restart SAPPION to turn off extensions" : L"Extensions off");
        return;
    }
    if (!g_envExtensionsActive || !g_extensionsEnabled) {
        if (!g_extensionsEnabled) {
            if (MessageBoxW(g_hwnd, L"Enable WebView2 extension support after restarting SAPPION?\n\n"
                    L"Previously installed extensions in your normal profiles may run again. "
                    L"Only load extensions from sources you trust.", L"Enable extensions",
                    MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) != IDYES || !ExtensionsPage(id)) return;
            if (!search::WriteFileAtomic(g_dataDir / L"extensions.enabled", "1")) {
                SetToast(L"Could not save extension preference"); return;
            }
            g_extensionsEnabled = true;
        }
        HydrateInternalTab(FindTab(id), g_envExtensionsActive ? L"Extensions will stay enabled" : L"Restart SAPPION to enable extensions");
        return;
    }
    wchar_t path[32768]{};
    OPENFILENAMEW ofn{sizeof(ofn)};
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrTitle = L"Select the unpacked extension manifest";
    ofn.lpstrFilter = L"Extension manifest (manifest.json)\0manifest.json\0";
    ofn.lpstrFile = path; ofn.nMaxFile = static_cast<DWORD>(std::size(path));
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_NODEREFERENCELINKS;
    if (!GetOpenFileNameW(&ofn) || !ExtensionsPage(id)) return;
    const fs::path file(path);
    const auto folder = file.parent_path();
    search::ExtensionMeta meta;
    std::wstring err, grants;
    if (!search::isLocalManifest(file) || !search::validateManifest(folder, meta, err) ||
        !search::reviewableExtension(meta, grants)) {
        SetToast(L"Choose a local Manifest V3 extension with supported permissions"); return;
    }
    const auto prompt = L"Load unsigned code into your current profile?\n\n" + meta.name + L"  " + meta.version +
        L"\n\nRequested and optional access\n" + grants +
        L"\n\nExtensions may read or change sensitive page data. The selected folder stays linked. "
        L"Changes there can change the running extension. Loading the same ID replaces it. "
        L"Only continue if you trust the extension and its folder.";
    if (MessageBoxW(g_hwnd, prompt.c_str(), L"Load unpacked extension",
                    MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) != IDYES || !ExtensionsPage(id)) return;
    WithNormalProfile(id, [id, folder, meta](NormalProfile lease) {
        if (!ExtensionsPage(id)) return;
        search::ExtensionMeta checked;
        std::wstring err, grants;
        if (!lease || !search::isLocalManifest(folder / L"manifest.json") ||
            !search::validateManifest(folder, checked, err) || !search::reviewableExtension(checked, grants) ||
            checked.name != meta.name || checked.version != meta.version || checked.permissions != meta.permissions) {
            SetToast(L"Profile unavailable or extension changed. Review it again."); return;
        }
        auto result = [id, lease](HRESULT hr, std::wstring key, std::wstring) {
            ShowExtensions(id, SUCCEEDED(hr) && !key.empty() ? L"Extension loaded" : L"WebView2 rejected the extension");
        };
        HRESULT hr = search::addExtensionAsync(lease->profile.Get(), folder, result);
        if (FAILED(hr)) result(hr, {}, {});
    });
}

// ------------------------------------------------------------------ Custom D2D Floating Popup Menus
static void ShowBrowserMenu(POINT screenPt) {
    std::vector<search_chrome::PopupMenuItem> items = {
        {CMD_NEW_TAB, L"New tab", L"Ctrl+T"},
        {CMD_NEW_PRIVATE, L"New private tab", L"Ctrl+Shift+N"},
        {CMD_REOPEN_TAB, L"Reopen closed tab", L"Ctrl+Shift+T", false, !g_archive.empty()},
        {0, L"", L"", false, true, true},
        {CMD_TOGGLE_LAYOUT, L"Sidebar tabs", L"Ctrl+Shift+S", g_prefs.sidebar},
        {CMD_TOGGLE_BM_BAR, L"Bookmarks bar", L"", g_prefs.bookmarksBar},
        {CMD_TOGGLE_DUSK, L"Dusk dark pages", L"", g_prefs.pagesDusk},
        {CMD_SPLIT_TOGGLE, L"Split view", L"Ctrl+Alt+N", g_chrome.splitActive},
        {CMD_CAPTURE_SCREENSHOT, L"Capture screenshot", L"Ctrl+Shift+X"},
        {0, L"", L"", false, true, true},
        {CMD_BOOKMARKS, L"Bookmarks", L""},
        {CMD_HISTORY, L"History", L"Ctrl+Y"},
        {CMD_DOWNLOADS, L"Downloads", L"Ctrl+Shift+J"},
        {CMD_PASSWORDS, L"Passwords", L"Ctrl+Alt+L"},
        {CMD_EXTENSIONS, L"Extensions", L""},
        {CMD_IMPORT, L"Bring Things Over…", L""},
        {0, L"", L"", false, true, true},
        {CMD_SETTINGS, L"Settings", L"Ctrl+,"},
    };
    overlay::ShowPopupMenuAt(screenPt, true, std::move(items));
}

static void ShowSiteCardMenu(POINT screenPt) {
    Tab* t = ActiveTab();
    if (!t) return;
    std::wstring host = search::HostOfUrl(t->url);
    bool isBlank = t->url.empty() || t->url == L"about:blank";
    bool paused = g_prefs.isShieldPaused(host);
    std::wstring secLabel = t->isInternal ? L"SAPPION internal page"
        : isBlank ? L"New tab"
        : t->url.starts_with(L"https://") ? L"Connection is secure (HTTPS)"
        : t->url.starts_with(L"http://") ? L"Connection is not secure (HTTP)"
        : L"Local page";

    std::vector<search_chrome::PopupMenuItem> items;
    items.push_back({0, secLabel, L"", false, false});
    items.push_back({0, L"", L"", false, true, true});
    // Single '&' (D2D renders literally!) and NEVER say "on about" for about:blank!
    if (!isBlank && !host.empty() && !t->isInternal) {
        std::wstring shLabel = L"Block ads & trackers on " + host + L" (" + std::to_wstring(t->blockedCount) + L")";
        items.push_back({CMD_TOGGLE_SHIELD_SITE, shLabel, L"", g_prefs.shieldEnabled && !paused});
    }
    if (!isBlank && !t->isInternal) {
        items.push_back({CMD_READER, L"Reading mode", L"Ctrl+Shift+R", t->readerActive});
        items.push_back({CMD_PIP, L"Picture-in-Picture", L"Ctrl+Shift+P"});
        items.push_back({CMD_HIDE_ELEMENT, L"Hide element on page", L"Ctrl+Shift+H"});
        items.push_back({CMD_MANAGE_HIDDEN, L"Manage hidden elements", L"Ctrl+Shift+U"});
        items.push_back({0, L"", L"", false, true, true});
        items.push_back({CMD_BOOKMARK_PAGE, L"Bookmark this page", L"Ctrl+Shift+B", g_bookmarks.contains(t->url)});
        items.push_back({CMD_COPY_URL, L"Copy address", L"Ctrl+Shift+C"});
    }
    items.push_back({CMD_PIN_ACTIVE, t->pinned ? L"Unpin tab" : L"Pin tab", L""});
    items.push_back({CMD_DUPLICATE_TAB, L"Duplicate tab", L"Ctrl+D"});
    items.push_back({CMD_SPLIT_TOGGLE, L"Toggle Split View", L"Ctrl+Alt+N", g_chrome.splitActive});
    items.push_back({CMD_CAPTURE_SCREENSHOT, L"Capture screenshot", L"Ctrl+Shift+X"});
    if (!isBlank && !t->isInternal)
        items.push_back({CMD_DEVTOOLS, L"Developer Tools", L"F12"});
    overlay::ShowPopupMenuAt(screenPt, false, std::move(items));
}

static void ShowTabContextMenu(int tabId, POINT screenPt) {
    Tab* t = FindTab(tabId);
    if (!t) return;
    std::vector<search_chrome::PopupMenuItem> items = {
        {CMD_POPUP_TAB_PIN, t->pinned ? L"Unpin tab" : L"Pin tab", L""},
        {CMD_POPUP_TAB_DUP, L"Duplicate tab", L""},
        {CMD_POPUP_TAB_SPLIT, g_splitTabId == tabId ? L"Exit split view" : L"Split with active pane", L""},
        {CMD_POPUP_TAB_MUTE, t->muted ? L"Unmute tab" : L"Mute tab", L""},
        {0, L"", L"", false, true, true},
        {CMD_POPUP_TAB_NEW_GROUP, L"Add to new group…", L""},
    };
    auto spaceGroups = g_tabGroups.inSpace(g_spaces.activeSpaceId);
    for (size_t i = 0; i < spaceGroups.size() && i < 20; ++i) {
        items.push_back({CMD_POPUP_TAB_ASSIGN_GROUP_BASE + (int)i, L"Group: " + spaceGroups[i]->name, L"", t->groupId == spaceGroups[i]->id});
    }
    if (!t->groupId.empty()) items.push_back({CMD_POPUP_TAB_UNGROUP, L"Remove from group", L""});
    items.push_back({0, L"", L"", false, true, true});
    items.push_back({CMD_POPUP_TAB_CLOSE, L"Close tab", L"Ctrl+W", false, true, false, true});
    items.push_back({CMD_POPUP_TAB_CLOSE_OTHERS, L"Close other tabs", L""});
    overlay::ShowPopupMenuAt(screenPt, false, std::move(items), tabId);
}

static void ShowGroupContextMenu(const std::wstring& groupId, POINT screenPt) {
    auto* g = g_tabGroups.findById(groupId);
    if (!g) return;
    static constexpr const wchar_t* kNames[6] = {L"Slate", L"Blue", L"Green", L"Orange", L"Red", L"Violet"};
    std::vector<search_chrome::PopupMenuItem> items = {
        {CMD_POPUP_GRP_NEW_TAB, L"New tab in group", L""},
        {CMD_POPUP_GRP_RENAME, L"Rename group…", L""},
        {0, L"", L"", false, true, true},
    };
    for (int c = 0; c < 6; ++c) {
        items.push_back({CMD_POPUP_GRP_COLOUR_BASE + c, std::wstring(L"Color: ") + kNames[c], L"", g->colour == c});
    }
    items.push_back({0, L"", L"", false, true, true});
    items.push_back({CMD_POPUP_GRP_UNGROUP, L"Ungroup tabs", L""});
    items.push_back({CMD_POPUP_GRP_CLOSE, L"Close group", L"", false, true, false, true});
    overlay::ShowPopupMenuAt(screenPt, false, std::move(items), -1, groupId);
}

static void ShowProfileMenu(POINT screenPt) {
    std::vector<search_chrome::PopupMenuItem> items;
    for (size_t i = 0; i < g_profiles.profiles.size() && i < 20; ++i) {
        const auto& p = g_profiles.profiles[i];
        items.push_back({CMD_POPUP_PROFILE_BASE + (int)i, p.name, L"", p.id == g_profiles.activeProfileId});
    }
    items.push_back({0, L"", L"", false, true, true});
    items.push_back({CMD_PROFILES_SETTINGS, L"Manage profiles…", L""});
    overlay::ShowPopupMenuAt(screenPt, false, std::move(items));
}

static void OnPopupCommand(int cmdId, int ctxTabId, const std::wstring& ctxGroupId) {
    if (cmdId >= CMD_POPUP_PROFILE_BASE && cmdId < CMD_POPUP_PROFILE_BASE + 100) {
        size_t pi = (size_t)(cmdId - CMD_POPUP_PROFILE_BASE);
        if (pi < g_profiles.profiles.size()) SwitchToProfile(g_profiles.profiles[pi].id);
        return;
    }
    if (cmdId >= CMD_POPUP_TAB_ASSIGN_GROUP_BASE && cmdId < CMD_POPUP_TAB_ASSIGN_GROUP_BASE + 100) {
        Tab* t = FindTab(ctxTabId);
        auto spaceGroups = g_tabGroups.inSpace(g_spaces.activeSpaceId);
        size_t gi = (size_t)(cmdId - CMD_POPUP_TAB_ASSIGN_GROUP_BASE);
        if (t && gi < spaceGroups.size()) {
            t->groupId = spaceGroups[gi]->id;
            ScheduleSessionSave(); SyncChromeAndLayout();
        }
        return;
    }
    if (cmdId >= CMD_POPUP_GRP_COLOUR_BASE && cmdId < CMD_POPUP_GRP_COLOUR_BASE + 6) {
        g_tabGroups.setColour(ctxGroupId, cmdId - CMD_POPUP_GRP_COLOUR_BASE);
        ScheduleSessionSave(); SyncChromeAndLayout();
        return;
    }
    switch (cmdId) {
    case CMD_POPUP_TAB_PIN:
        if (Tab* t = FindTab(ctxTabId)) { t->pinned = !t->pinned; ScheduleSessionSave(); SyncChromeAndLayout(); }
        break;
    case CMD_POPUP_TAB_DUP:
        if (Tab* t = FindTab(ctxTabId)) CreateTab(t->isPrivate, t->url, nullptr, nullptr, false, t->title, t->groupId);
        break;
    case CMD_POPUP_TAB_SPLIT:
        if (Tab* t = FindTab(ctxTabId)) {
            g_splitTabId = (g_splitTabId == ctxTabId) ? -1 : ctxTabId;
            if (g_splitTabId >= 0) EnsureTabWebView(t);
            SyncChromeAndLayout();
        }
        break;
    case CMD_POPUP_TAB_MUTE:
        if (Tab* t = FindTab(ctxTabId)) {
            t->muted = !t->muted;
            if (t->webview) { ComPtr<ICoreWebView2_8> w8; if (SUCCEEDED(t->webview.As(&w8))) w8->put_IsMuted(t->muted ? TRUE : FALSE); }
            SyncChromeAndLayout();
        }
        break;
    case CMD_POPUP_TAB_NEW_GROUP:
        if (Tab* t = FindTab(ctxTabId)) {
            std::wstring name = L"Group " + std::to_wstring(g_tabGroups.groups.size() + 1);
            if (PromptTextDialog(L"New tab group", name, name) && !name.empty()) {
                auto& g = g_tabGroups.create(g_spaces.activeSpaceId, name, (int)(g_tabGroups.groups.size() % 5) + 1);
                t->groupId = g.id;
                ScheduleSessionSave(); SyncChromeAndLayout();
            }
        }
        break;
    case CMD_POPUP_TAB_UNGROUP:
        if (Tab* t = FindTab(ctxTabId)) { t->groupId.clear(); ScheduleSessionSave(); SyncChromeAndLayout(); }
        break;
    case CMD_POPUP_TAB_CLOSE:
        if (int idx = FindTabIndex(ctxTabId); idx >= 0) CloseTab(idx);
        break;
    case CMD_POPUP_TAB_CLOSE_OTHERS:
        for (int i = (int)g_tabs.size() - 1; i >= 0; --i) {
            if (g_tabs[i]->id != ctxTabId && !g_tabs[i]->pinned) CloseTab(i);
        }
        break;
    case CMD_POPUP_GRP_NEW_TAB:
        CreateTab(false, L"about:blank", nullptr, nullptr, false, L"", ctxGroupId);
        BeginAddressEdit(true, true);
        break;
    case CMD_POPUP_GRP_RENAME:
        if (auto* g = g_tabGroups.findById(ctxGroupId)) {
            std::wstring name = g->name;
            if (PromptTextDialog(L"Rename group", name, name) && !name.empty()) {
                g_tabGroups.rename(ctxGroupId, name);
                ScheduleSessionSave(); SyncChromeAndLayout();
            }
        }
        break;
    case CMD_POPUP_GRP_UNGROUP:
        for (auto& t : g_tabs) if (t->groupId == ctxGroupId) t->groupId.clear();
        g_tabGroups.remove(ctxGroupId);
        ScheduleSessionSave(); SyncChromeAndLayout();
        break;
    case CMD_POPUP_GRP_CLOSE:
        for (int i = (int)g_tabs.size() - 1; i >= 0; --i) {
            if (g_tabs[i]->groupId == ctxGroupId) CloseTab(i);
        }
        g_tabGroups.remove(ctxGroupId);
        ScheduleSessionSave(); SyncChromeAndLayout();
        break;
    case CMD_PAGE_BACK:
        if (Tab* t = FindTab(ctxTabId)) { if (t->webview) t->webview->GoBack(); }
        break;
    case CMD_PAGE_FWD:
        if (Tab* t = FindTab(ctxTabId)) { if (t->webview) t->webview->GoForward(); }
        break;
    case CMD_PAGE_RELOAD:
        if (Tab* t = FindTab(ctxTabId)) { if (t->webview) t->webview->Reload(); }
        break;
    case CMD_PAGE_SAVE:
        if (Tab* t = FindTab(ctxTabId); t && g_downloadManager && !t->url.empty() &&
            search::DownloadManager::canHandleUrl(t->url, L"GET")) {
            fs::path destDir = g_prefs.downloadsDir.empty() ? DefaultDownloadsDir() : fs::path(g_prefs.downloadsDir);
            TrackRecent(g_downloadManager->enqueue(t->url, destDir, L"", L"", L"", t->url, t->isPrivate), t->isPrivate);
            SetToast(L"Saving page to Downloads\u2026");
        }
        break;
    case CMD_PAGE_PRINT:
        if (Tab* t = FindTab(ctxTabId); t && t->webview) {
            ComPtr<ICoreWebView2_16> w16;
            if (SUCCEEDED(t->webview.As(&w16))) w16->ShowPrintUI(COREWEBVIEW2_PRINT_DIALOG_KIND_BROWSER);
            else t->webview->ExecuteScript(L"window.print()", nullptr);
        }
        break;
    case CMD_PAGE_SEARCH_SELECTION: {
        std::wstring q = g_pageMenuCtx.selection.substr(0, 2048);
        while (!q.empty() && iswspace(q.front())) q.erase(q.begin());
        while (!q.empty() && iswspace(q.back())) q.pop_back();
        if (!q.empty())
            CreateTab(false, search::ApplySearchTemplate(search::EngineTemplate(g_prefs.searchEngine, g_prefs.searchCustom), q));
        break;
    }
    case CMD_PAGE_COPY_LINK:
        CopyTextToClipboard(g_pageMenuCtx.linkUri);
        SetToast(L"Link copied");
        break;
    case CMD_PAGE_COPY_LINK_TEXT:
        CopyTextToClipboard(g_pageMenuCtx.linkText);
        break;
    case CMD_PAGE_OPEN_LINK_NEW:
        if (!g_pageMenuCtx.linkUri.empty()) CreateTab(false, g_pageMenuCtx.linkUri);
        break;
    case CMD_PAGE_OPEN_LINK_PRIVATE:
        if (!g_pageMenuCtx.linkUri.empty()) CreateTab(true, g_pageMenuCtx.linkUri);
        break;
    case CMD_PAGE_OPEN_IMAGE_NEW:
        if (!g_pageMenuCtx.sourceUri.empty()) CreateTab(false, g_pageMenuCtx.sourceUri);
        break;
    case CMD_PAGE_COPY_IMAGE_URL:
        CopyTextToClipboard(g_pageMenuCtx.sourceUri);
        SetToast(L"Image address copied");
        break;
    case CMD_PAGE_SAVE_IMAGE:
        if (g_downloadManager && !g_pageMenuCtx.sourceUri.empty() &&
            search::DownloadManager::canHandleUrl(g_pageMenuCtx.sourceUri, L"GET")) {
            fs::path destDir = g_prefs.downloadsDir.empty() ? DefaultDownloadsDir() : fs::path(g_prefs.downloadsDir);
            if (Tab* t = FindTab(ctxTabId))
                TrackRecent(g_downloadManager->enqueue(g_pageMenuCtx.sourceUri, destDir, L"", L"", L"", t->url, t->isPrivate), t->isPrivate);
            else g_downloadManager->enqueue(g_pageMenuCtx.sourceUri, destDir, L"", L"", L"", L"", false);
            SetToast(L"Saving image to Downloads\u2026");
        }
        break;
    case CMD_PAGE_COPY_SELECTION:
        if (!g_pageMenuCtx.selection.empty()) CopyTextToClipboard(g_pageMenuCtx.selection);
        break;
    case CMD_PAGE_PASTE_GO:
        HandleCommand(CMD_PASTE_GO);
        break;
    case CMD_PAGE_INSPECT:
        HandleCommand(CMD_DEVTOOLS);
        break;
    case CMD_PAGE_FULLSCREEN:
        HandleCommand(CMD_FULLSCREEN);
        break;
    default:
        HandleCommand((UINT)cmdId);
        break;
    }
}

// ------------------------------------------------------------------ Bench helpers
static std::string BenchMemoryJson() {
    std::set<DWORD> ids{GetCurrentProcessId()};
    bool engineIdsOk = !g_env;
    ComPtr<ICoreWebView2Environment8> e8;
    ComPtr<ICoreWebView2ProcessInfoCollection> infos;
    if (g_env && SUCCEEDED(g_env.As(&e8)) && SUCCEEDED(e8->GetProcessInfos(&infos))) {
        UINT32 n = 0; infos->get_Count(&n); engineIdsOk = true;
        for (UINT32 i = 0; i < n; ++i) {
            ComPtr<ICoreWebView2ProcessInfo> item; INT32 pid = 0;
            if (SUCCEEDED(infos->GetValueAtIndex(i, &item)) && SUCCEEDED(item->get_ProcessId(&pid)) && pid > 0) ids.insert((DWORD)pid);
            else engineIdsOk = false;
        }
    }
    // WebView2's process API can omit helpers (for example Crashpad). Include
    // descendants from a single OS snapshot and de-duplicate before summing.
    const size_t apiCount = ids.size();
    const bool treeOk = IncludeOwnedDescendants(ids);
    unsigned long long commit = 0, privateWS = 0, workingSet = 0; int counted = 0;
    for (DWORD pid : ids) {
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, pid);
        if (!h) continue;
        PROCESS_MEMORY_COUNTERS_EX2 m{}; m.cb = sizeof(m);
        if (K32GetProcessMemoryInfo(h, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof(m))) {
            commit += m.PrivateUsage; privateWS += m.PrivateWorkingSetSize; workingSet += m.WorkingSetSize; ++counted;
        }
        CloseHandle(h);
    }
    return "{\"apiProcessCount\":" + std::to_string(apiCount) + ",\"ownedProcessCount\":" + std::to_string(ids.size()) + ",\"sampledCount\":" + std::to_string(counted) +
        ",\"allReportedPidsSampled\":" + (engineIdsOk && treeOk && counted == (int)ids.size() ? "true" : "false") +
        ",\"privateBytes\":" + std::to_string(commit) + ",\"workingSetBytes\":" + std::to_string(workingSet) +
        ",\"privateWorkingSetBytes\":" + (counted > 0 ? std::to_string(privateWS) : "null") + "}";
}

#if defined(SEARCH_BENCH)
static void CaptureBlankShell(HWND target, const wchar_t* suffix);
#include "../tests/chrome_checks.h"
#endif

static void CaptureBlankShell(HWND target, const wchar_t* suffix) {
    if (!g_bench || !g_blankBench || !g_captureShell || g_env) return;
    RECT r{}; GetClientRect(target, &r);
    int w = r.right, h = r.bottom; if (w <= 0 || h <= 0 || w > 8192 || h > 8192) return;
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    void* data = nullptr; HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP image = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &data, nullptr, 0);
    if (image && data) {
        auto old = SelectObject(dc, image);
        if (PrintWindow(target, dc, PW_CLIENTONLY | 2)) {
            BITMAPFILEHEADER head{}; head.bfType = 0x4D42; head.bfOffBits = sizeof(head) + sizeof(BITMAPINFOHEADER);
            head.bfSize = head.bfOffBits + w * h * 4;
            FILE* f = nullptr; std::wstring path = search::Utf8ToWide(g_benchOutPrefix) + suffix;
            if (_wfopen_s(&f, path.c_str(), L"wb") == 0 && f) {
                fwrite(&head, sizeof(head), 1, f); fwrite(&bi.bmiHeader, sizeof(BITMAPINFOHEADER), 1, f);
                fwrite(data, 4, (size_t)w * h, f); fclose(f);
            }
        }
        SelectObject(dc, old); DeleteObject(image);
    }
    DeleteDC(dc);
}

static void BenchFinish(int code) {
    if (g_benchDone) return;
    g_benchDone = true; g_benchExit = code;
    if (!g_benchOutPrefix.empty()) {
        std::FILE* f = nullptr; _wfopen_s(&f, search::Utf8ToWide(g_benchOutPrefix).c_str(), L"wb");
        if (f) {
            search::TabLifecycleEntry current;
            if (auto* tab = ActiveTab()) g_lifecycle.getTab(tab->id, current);
            std::string doc = "{\"exit\":" + std::to_string(code) +
                ",\"elapsedMs\":" + std::to_string((long long)MsSinceStart()) +
                ",\"windowMs\":" + std::to_string(g_windowMs) +
                ",\"environmentMs\":" + std::to_string(g_envMs) +
                ",\"controllerMs\":" + std::to_string(g_controllerMs) +
                ",\"navigationStartMs\":" + std::to_string(g_navStartMs) +
                ",\"navigationEndMs\":" + std::to_string(g_navEndMs) +
                ",\"navigationError\":" + std::to_string(g_navError) +
                ",\"privateVerified\":" + (g_privateVerified ? "true" : "false") +
                ",\"actualPrivate\":" + (g_actualPrivate ? "true" : "false") +
                ",\"tabCount\":" + std::to_string(g_tabs.size()) +
                ",\"tabsCreatedMs\":" + std::to_string(g_tabsCreatedMs) +
                ",\"passwordAutosave\":" + (g_benchPasswordAutosave < 0 ? "null" : g_benchPasswordAutosave ? "true" : "false") +
                ",\"singleFrameRendererBytes\":" + std::to_string(current.estimatedPrivateBytes) +
                ",\"memory\":" + BenchMemoryJson() +
                ",\"probe\":" + (g_benchScriptResult.empty() ? std::string("null") : g_benchScriptResult) + "}";
            std::fwrite(doc.data(), 1, doc.size(), f);
            std::fclose(f);
        }
    }
    CaptureBlankShell(g_hwnd, L".bmp");
    KillTimer(g_hwnd, kTimerBenchDeadline); KillTimer(g_hwnd, kTimerBenchHold);
    PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
}

// ------------------------------------------------------------------ Subclassed EDIT controls
static LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    WNDPROC orig = (hwnd == g_addrEdit) ? g_origAddrProc : g_origFindProc;
    if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
        const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        const bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
        if (wp == VK_ESCAPE) {
            if (hwnd == g_addrEdit) {
                if (auto* t = ActiveTab()) (g_centerEditing ? t->centerDraft : t->addressDraft).clear();
                EndAddressEdit();
            }
            else CloseFindBar();
            return 0;
        }
        if (hwnd == g_addrEdit && overlay::g_sug.visible && !g_suggestItems.empty()) {
            if (wp == VK_DOWN) {
                overlay::g_sug.selected = (overlay::g_sug.selected + 1) % (int)g_suggestItems.size();
                InvalidateRect(overlay::g_sug.d2d.hwnd, nullptr, FALSE);
                return 0;
            }
            if (wp == VK_UP) {
                int n = (int)g_suggestItems.size();
                overlay::g_sug.selected = (overlay::g_sug.selected - 1 + n) % n;
                InvalidateRect(overlay::g_sug.d2d.hwnd, nullptr, FALSE);
                return 0;
            }
        }
        // Unified shortcut handler respects AltGr (ctrl && alt)!
        if (DispatchShortcut((UINT)wp, ctrl, shift, alt, true, false)) return 0;
    }
    if (msg == WM_CHAR && wp == VK_RETURN) {
        if (hwnd == g_addrEdit) {
            if (overlay::g_sug.visible && !g_suggestItems.empty() && overlay::g_sug.selected >= 0 &&
                overlay::g_sug.selected < (int)g_suggestItems.size()) {
                // If user typed something matching top suggestion or navigated list, execute it
                ExecuteSuggestion(overlay::g_sug.selected);
            } else {
                wchar_t buf[4096]{}; GetWindowTextW(hwnd, buf, 4096);
                NavigateActive(buf);
            }
        } else {
            DoFind(!(GetKeyState(VK_SHIFT) & 0x8000), false);
        }
        return 0;
    }
    if (msg == WM_KILLFOCUS && hwnd == g_addrEdit) {
        if (!g_suppressAddrKillFocus) {
            POINT pt{}; GetCursorPos(&pt);
            ScreenToClient(g_hwnd, &pt);
            auto hit = g_renderer.hitTest(ToDip(pt.x), ToDip(pt.y));
            // BUG-17 fix: defer blur collapse when user is clicking toolbar icons inside address pill
            HWND fg = GetFocus();
            if (fg != overlay::g_sug.d2d.hwnd &&
                hit.kind != search_chrome::HitKind::AddrSiteCard &&
                hit.kind != search_chrome::HitKind::AddrBookmark) {
                g_addrEditing = false;
                HideSuggestOverlay();
                SyncChromeAndLayout();
                KickAnimation();
            }
        }
    }
    LRESULT res = CallWindowProcW(orig, hwnd, msg, wp, lp);
    if (!g_bench && hwnd == g_addrEdit && (msg == WM_CHAR || msg == WM_PASTE || msg == WM_KEYUP)) {
        if (msg == WM_CHAR && wp >= 32) {
            if (auto* t = ActiveTab(); t && !t->started && !t->prepareRequested && GetWindowTextLengthW(hwnd) > 0) {
                t->prepareRequested = true;
                EnsureTabWebView(t);
            }
        }
        if (msg != WM_KEYUP || wp == VK_BACK || wp == VK_DELETE)
            UpdateSuggestionsFromEdit();
    }
    if (!g_bench && hwnd == g_findEdit && (msg == WM_CHAR || msg == WM_PASTE || msg == WM_KEYUP)) {
        if (msg == WM_CHAR && wp != VK_RETURN && wp != VK_ESCAPE) DoFind(true, true);
        else if (msg == WM_KEYUP && (wp == VK_BACK || wp == VK_DELETE)) DoFind(true, true);
    }
    return res;
}

// ------------------------------------------------------------------ Command dispatch
static void HandleCommand(UINT id) {
    Tab* t = ActiveTab();
    switch (id) {
    case CMD_BACK: NavigateActive(L"back:"); break;
    case CMD_FWD: NavigateActive(L"fwd:"); break;
    case CMD_RELOAD:
        if (t && t->loading && t->webview) t->webview->Stop();
        else NavigateActive(L"reload:");
        break;
    case CMD_NEW_TAB: CreateTab(false, L"about:blank"); BeginAddressEdit(true, true); break;
    case CMD_NEW_PRIVATE: CreateTab(true, L"about:blank"); BeginAddressEdit(true, true); break;
    case CMD_CLOSE_TAB: CloseTab(g_active); break;
    case CMD_REOPEN_TAB:
        if (!g_archive.empty()) {
            auto a = g_archive.front(); g_archive.erase(g_archive.begin());
            SaveArchive();
            CreateTab(false, a.url, nullptr, nullptr, false, a.title, a.groupId);
        }
        break;
    case CMD_FOCUS_ADDR: BeginAddressEdit(true, g_fullscreen && g_chrome.activeIsBlank); break;
    case CMD_FIND:
        g_chrome.findVisible = true;
        SyncChromeAndLayout();
        KickAnimation();
        SetFocus(g_findEdit);
        SendMessageW(g_findEdit, EM_SETSEL, 0, -1);
        break;
    case CMD_NEXT_TAB: {
        auto vis = VisibleTabIndices();
        if (vis.empty()) break;
        auto it = std::find(vis.begin(), vis.end(), g_active);
        size_t pos = (it == vis.end()) ? 0 : (size_t)(it - vis.begin());
        SelectTab(vis[(pos + 1) % vis.size()]);
        break;
    }
    case CMD_PREV_TAB: {
        auto vis = VisibleTabIndices();
        if (vis.empty()) break;
        auto it = std::find(vis.begin(), vis.end(), g_active);
        size_t pos = (it == vis.end()) ? 0 : (size_t)(it - vis.begin());
        SelectTab(vis[(pos + vis.size() - 1) % vis.size()]);
        break;
    }
    case CMD_TOGGLE_SIDEBAR_FOLD:
        g_prefs.sidebarFolded = !g_prefs.sidebarFolded;
        SavePrefs(); SyncChromeAndLayout(); KickAnimation();
        break;
    case CMD_TOGGLE_LAYOUT:
        g_prefs.sidebar = !g_prefs.sidebar; g_prefs.sidebarFolded = false;
        SavePrefs(); SyncChromeAndLayout(); KickAnimation();
        break;
    case CMD_TOGGLE_BM_BAR: g_prefs.bookmarksBar = !g_prefs.bookmarksBar; SavePrefs(); SyncChromeAndLayout(); break;
    case CMD_TOGGLE_DUSK:
        g_prefs.pagesDusk = !g_prefs.pagesDusk; SavePrefs();
        for (auto& tab : g_tabs) InjectDuskIfEnabled(tab.get());
        SetToast(g_prefs.pagesDusk ? L"Dusk dark pages on" : L"Dusk dark pages off");
        break;
    case CMD_BOOKMARK_PAGE:
        if (t && !t->url.empty() && t->url != L"about:blank" && !t->isInternal) {
            if (g_bookmarks.contains(t->url)) { g_bookmarks.removeByUrl(t->url); SetToast(L"Bookmark removed"); }
            else { g_bookmarks.add(t->title, t->url); g_chrome.bookmarkPulseTrigger++; SetToast(L"Bookmarked"); }
            SaveBookmarks(); SyncChromeAndLayout(); KickAnimation();
        }
        break;
    case CMD_READER: ToggleReaderMode(t); break;
    case CMD_PIP: TogglePiP(t); break;
    case CMD_HIDE_ELEMENT: ToggleElementPicker(t); break;
    case CMD_MANAGE_HIDDEN: OpenInternalPage(L"settings", L"privacy"); break;
    case CMD_SETTINGS: OpenInternalPage(L"settings", g_prefs.lastSettingsPage); break;
    case CMD_PROFILES_SETTINGS: OpenInternalPage(L"settings", L"profiles"); break;
    case CMD_EXTENSIONS: OpenInternalPage(L"settings", L"extensions"); break;
    case CMD_HISTORY: OpenInternalPage(L"history"); break;
    case CMD_BOOKMARKS: OpenInternalPage(L"bookmarks"); break;
    case CMD_DOWNLOADS: OpenInternalPage(L"downloads"); break;
    case CMD_PASSWORDS: OpenInternalPage(L"settings", L"passwords"); break;
    case CMD_IMPORT: OpenInternalPage(L"import"); break;
    case CMD_ARCHIVE: OpenInternalPage(L"archive"); break;
    case CMD_DUPLICATE_TAB: if (t) CreateTab(t->isPrivate, t->url, nullptr, nullptr, false, t->title, t->groupId); break;
    case CMD_COPY_URL: if (t && !t->url.empty()) { CopyTextToClipboard(t->url); SetToast(L"Address copied"); } break;
    case CMD_PASTE_GO:
        if (OpenClipboard(g_hwnd)) {
            if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
                if (auto* p = (const wchar_t*)GlobalLock(h)) { std::wstring s(p); GlobalUnlock(h); NavigateActive(s); }
            }
            CloseClipboard();
        }
        break;
    case CMD_SPLIT_TOGGLE:
        if (g_splitTabId >= 0) {
            g_splitTabId = -1;
        } else if (g_tabs.size() >= 2) {
            int other = (g_active + 1) % (int)g_tabs.size();
            g_splitTabId = g_tabs[other]->id;
            EnsureTabWebView(g_tabs[other].get());
        } else {
            // Fix BUG-14: record explicit id BEFORE CreateTab so tabsNewPlace=="top" never picks itself!
            int origId = t ? t->id : -1;
            int newId = CreateTab(false, L"about:blank");
            g_splitTabId = (origId >= 0 && origId != newId) ? origId : -1;
            if (auto* origTab = FindTab(origId)) EnsureTabWebView(origTab);
        }
        SyncChromeAndLayout();
        break;
    case CMD_FULLSCREEN: SetFullscreen(!g_fullscreen); break;
    case CMD_DEVTOOLS: if (t && t->webview && !t->isInternal && g_prefs.devToolsEnabled) t->webview->OpenDevToolsWindow(); break;
    case CMD_CAPTURE_SCREENSHOT: CaptureActiveScreenshot(); break;
    case CMD_PDF_PRINT:
        if (t && t->webview) {
            ComPtr<ICoreWebView2_16> w16;
            if (SUCCEEDED(t->webview.As(&w16))) w16->ShowPrintUI(COREWEBVIEW2_PRINT_DIALOG_KIND_BROWSER);
            else t->webview->ExecuteScript(L"window.print()", nullptr);
        }
        break;
    case CMD_PDF_SAVE:
        if (t && t->webview) {
            if (g_downloadManager && search::DownloadManager::canHandleUrl(t->url, L"GET")) {
                fs::path destDir = g_prefs.downloadsDir.empty() ? DefaultDownloadsDir() : fs::path(g_prefs.downloadsDir);
                TrackRecent(g_downloadManager->enqueue(t->url, destDir, L"", L"", L"", t->url, t->isPrivate), t->isPrivate);
                SetToast(L"Saving PDF to Downloads…");
            } else {
                ComPtr<ICoreWebView2_16> w16;
                if (SUCCEEDED(t->webview.As(&w16))) w16->ShowPrintUI(COREWEBVIEW2_PRINT_DIALOG_KIND_SYSTEM);
            }
        }
        break;
    case CMD_QUICK_SWITCHER:
        HidePopupOverlay();
        EndAddressEdit();
        g_chrome.showQuick = !g_chrome.showQuick;
        g_chrome.quickQuery.clear();
        g_chrome.quickSelected = 0;
        g_chrome.quickScrollOffset = 0;
        SyncChromeAndLayout();
        if (g_chrome.showQuick) SetFocus(g_hwnd);
        KickAnimation();
        break;
    case CMD_PIN_ACTIVE: if (t) { t->pinned = !t->pinned; ScheduleSessionSave(); SyncChromeAndLayout(); } break;
    case CMD_MUTE_ACTIVE:
        if (t) {
            t->muted = !t->muted;
            if (t->webview) { ComPtr<ICoreWebView2_8> w8; if (SUCCEEDED(t->webview.As(&w8))) w8->put_IsMuted(t->muted ? TRUE : FALSE); }
            SetToast(t->muted ? L"Tab muted" : L"Tab unmuted");
            SyncChromeAndLayout();
        }
        break;
    case CMD_TOGGLE_SHIELD_SITE:
        if (t && !t->url.empty() && t->url != L"about:blank") {
            std::wstring host = search::HostOfUrl(t->url);
            bool nowPaused = !g_prefs.isShieldPaused(host);
            g_prefs.setShieldPaused(host, nowPaused);
            SavePrefs();
            SetToast(nowPaused ? L"Shield paused on " + host : L"Shield enabled on " + host);
            if (t->webview) t->webview->Reload();
        }
        break;
    case CMD_ZOOM_IN:
        g_prefs.pageZoom = (std::min)(3.0, g_prefs.pageZoom + 0.1);
        SavePrefs(); ApplyAllTabsSettings(); SetToast(L"Zoom " + std::to_wstring((int)std::lround(g_prefs.pageZoom * 100)) + L"%");
        break;
    case CMD_ZOOM_OUT:
        g_prefs.pageZoom = (std::max)(0.5, g_prefs.pageZoom - 0.1);
        SavePrefs(); ApplyAllTabsSettings(); SetToast(L"Zoom " + std::to_wstring((int)std::lround(g_prefs.pageZoom * 100)) + L"%");
        break;
    case CMD_ZOOM_RESET:
        g_prefs.pageZoom = 1.0;
        SavePrefs(); ApplyAllTabsSettings(); SetToast(L"Zoom 100%");
        break;
    }
}

static void ExecuteQuickItem(int idx) {
    if (idx < 0 || idx >= (int)g_quickTargets.size()) return;
    auto tgt = g_quickTargets[idx];
    g_chrome.showQuick = false;
    SyncChromeAndLayout();
    switch (tgt.kind) {
    case QuickTarget::Kind::Tab:
        if (int ti = FindTabIndex(tgt.tabId); ti >= 0) SelectTab(ti);
        break;
    case QuickTarget::Kind::Url:
        CreateTab(false, tgt.url);
        break;
    case QuickTarget::Kind::Command:
        HandleCommand(tgt.cmdId);
        break;
    case QuickTarget::Kind::Internal:
        OpenInternalPage(tgt.route, tgt.page);
        break;
    }
}

// ------------------------------------------------------------------ Single-Instance Named Pipe
static bool TryForwardToExistingInstance() {
    g_instanceMutex = CreateMutexW(nullptr, FALSE, kSingleInstanceMutex);
    if (!g_instanceMutex || GetLastError() != ERROR_ALREADY_EXISTS) return false;

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::string payload = "__ACTIVATE__";
    if (argv && argc > 1) {
        for (int i = 1; i < argc; ++i) {
            if (argv[i][0] != L'-') { payload = search::WideToUtf8(argv[i]); break; }
        }
    }
    if (argv) LocalFree(argv);

    if (WaitNamedPipeW(kSingleInstancePipe, 1500)) {
        HANDLE hPipe = CreateFileW(kSingleInstancePipe, GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (hPipe != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(hPipe, payload.data(), (DWORD)payload.size(), &written, nullptr);
            CloseHandle(hPipe);
        }
    }
    return true;
}

static void StartPipeServer() {
    g_pipeStop.store(false, std::memory_order_release);
    g_pipeThread = std::thread([]() {
        while (!g_pipeStop.load(std::memory_order_acquire)) {
            HANDLE hPipe = CreateNamedPipeW(
                kSingleInstancePipe, PIPE_ACCESS_INBOUND,
                PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
                1, 0, 4096, 0, nullptr);
            if (hPipe == INVALID_HANDLE_VALUE) break;
            BOOL connected = ConnectNamedPipe(hPipe, nullptr) ? TRUE : (GetLastError() == ERROR_PIPE_CONNECTED);
            if (connected && !g_pipeStop.load(std::memory_order_acquire)) {
                char buf[4096]{};
                DWORD read = 0;
                if (ReadFile(hPipe, buf, sizeof(buf) - 1, &read, nullptr) && read > 0) {
                    buf[read] = '\0';
                    auto* urlCopy = new std::wstring(search::Utf8ToWide(std::string_view(buf, read)));
                    if (g_hwnd && !g_closing) PostMessageW(g_hwnd, WM_APP_PIPE_URL, 0, (LPARAM)urlCopy);
                    else delete urlCopy;
                }
            }
            DisconnectNamedPipe(hPipe);
            CloseHandle(hPipe);
        }
    });
}

static void StopPipeServer() {
    g_pipeStop.store(true, std::memory_order_release);
    // Wake blocked ConnectNamedPipe cleanly via local client connect
    HANDLE hWake = CreateFileW(kSingleInstancePipe, GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hWake != INVALID_HANDLE_VALUE) CloseHandle(hWake);
    if (g_pipeThread.joinable()) g_pipeThread.join();
}

// ------------------------------------------------------------------ Window procedure
static void ToggleZoom(HWND hwnd) {
    ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
    SyncChromeAndLayout();
}

// Frameless drag zones: dead space in the top strip (tabs-across-top mode) or
// in the caption strip above the stage (sidebar mode). Points over any
// rendered control are never caption — hitTest decides.
static bool IsCaptionDragPoint(float dipX, float dipY) {
    if (g_fullscreen || !g_hwnd || IsZoomed(g_hwnd)) return false;
    const auto& lay = g_renderer.lastLayout();
    if (lay.showSide) {
        if (dipY >= search_ui::kCaptionStripHeight || dipX <= lay.sideRect.right) return false;
    } else if (dipY >= lay.topStripRect.bottom) {
        return false;
    }
    return g_renderer.hitTest(dipX, dipY).kind == search_chrome::HitKind::None;
}

// During a sidebar/split divider drag, native child windows (WebView2 page
// containers, EDIT fields) are hidden and only the D2D chrome repaints at the
// new width. Repositioning + Chromium relayout then happens exactly once on
// release (the sync's reshow branch), instead of flooding SetWindowPos /
// SetWindowRgn / put_Bounds on every WM_MOUSEMOVE and tearing against the
// D2D presents — the fast-drag glitch.
static void HideChildrenForDrag() {
    for (auto& t : g_tabs) if (t && t->pageContainer) ShowWindow(t->pageContainer, SW_HIDE);
    if (g_addrEdit) ShowWindow(g_addrEdit, SW_HIDE);
    if (g_findEdit) ShowWindow(g_findEdit, SW_HIDE);
    overlay::HideHint();
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_hwnd = hwnd;
        g_dpi = GetDpiForWindow(hwnd);
        RefreshTheme();
        g_renderer.attach(hwnd);
        g_framePacer.attach(hwnd, kTimerAnim);
        g_addrEdit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL,
                                     0, 0, 100, 22, hwnd, (HMENU)(INT_PTR)3010, GetModuleHandleW(nullptr), nullptr);
        SendMessageW(g_addrEdit, EM_SETLIMITTEXT, 4095, 0);
        SendMessageW(g_addrEdit, EM_SETLIMITTEXT, 4095, 0);
        SendMessageW(g_addrEdit, EM_SETCUEBANNER, TRUE, (LPARAM)L"Search or enter address");
        SendMessageW(g_addrEdit, WM_SETFONT, (WPARAM)g_editFont, TRUE);
        g_findEdit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL,
                                     0, 0, 100, 22, hwnd, (HMENU)(INT_PTR)3011, GetModuleHandleW(nullptr), nullptr);
        SendMessageW(g_findEdit, EM_SETCUEBANNER, TRUE, (LPARAM)L"Find in page…");
        SendMessageW(g_findEdit, WM_SETFONT, (WPARAM)g_editFont, TRUE);
        g_origAddrProc = (WNDPROC)SetWindowLongPtrW(g_addrEdit, GWLP_WNDPROC, (LONG_PTR)EditProc);
        g_origFindProc = (WNDPROC)SetWindowLongPtrW(g_findEdit, GWLP_WNDPROC, (LONG_PTR)EditProc);
        return 0;
    }
    case WM_SIZE: {
        overlay::HideHint();
        if (wp == SIZE_MINIMIZED) { StopVoice(); return 0; } // SIZE_MINIMIZED guard!
        const DWORD corner = wp == SIZE_MAXIMIZED || g_fullscreen ? 1 : 2;
        DwmSetWindowAttribute(hwnd, 33, &corner, sizeof(corner));
        g_renderer.resize(LOWORD(lp), HIWORD(lp));
        SyncChromeAndLayout();
        return 0;
    }
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) { StopVoice(); overlay::HideHint(); }
        break;
    case WM_ACTIVATEAPP:
        if (!wp) { StopVoice(); overlay::HideHint(); }
        break;
    case WM_APP_VOICE: VoiceEvent(); return 0;
    case WM_APP_FAVICON: {
        auto* result = reinterpret_cast<FaviconFetchResult*>(lp);
        if (result) {
            if (g_faviconInFlight) --g_faviconInFlight;
            if (result->profile == g_profiles.activeProfileId && !result->bytes.empty())
                g_renderer.setOriginFavicon(result->origin,result->bytes);
            delete result;
            MarkChromeDirty();
        }
        return 0;
    }
    case WM_MOVE:
        overlay::HideHint();
        if (g_addrEditing && overlay::g_sug.visible) PositionSuggestOverlay();
        return 0;
    case WM_NCCALCSIZE:
        // Frameless: the client always fills the whole window rect. DefWindowProc
        // would inset it by the thickframe/caption metrics when restored,
        // leaving an unpainted non-client band whose square corners step
        // against DWM's rounded outer corners (the restored-window corner
        // glitch). Resize borders and caption dragging are handled in
        // WM_NCHITTEST, so nothing native is lost.
        return 0;
    case WM_GETMINMAXINFO: {
        auto* m = (MINMAXINFO*)lp;
        m->ptMinTrackSize.x = Px(520);
        m->ptMinTrackSize.y = Px(360);
        MONITORINFO monitor{sizeof(MONITORINFO)};
        if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor))
            search::window::SetMaxBounds(*m, monitor, g_fullscreen);
        return 0;
    }
    case WM_NCHITTEST: {
        if (g_fullscreen || IsZoomed(hwnd)) return HTCLIENT;
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (!ScreenToClient(hwnd, &pt)) return HTCLIENT;
        RECT rc{};
        GetClientRect(hwnd, &rc);
        const int B = 8; // resize border, physical px
        const bool l = pt.x < B, r = pt.x >= rc.right - B;
        const bool t = pt.y < B, b = pt.y >= rc.bottom - B;
        if (t && l) return HTTOPLEFT;
        if (t && r) return HTTOPRIGHT;
        if (b && l) return HTBOTTOMLEFT;
        if (b && r) return HTBOTTOMRIGHT;
        if (l) return HTLEFT;
        if (r) return HTRIGHT;
        if (t) return HTTOP;
        if (b) return HTBOTTOM;
        if (IsCaptionDragPoint(ToDip(pt.x), ToDip(pt.y))) return HTCAPTION;
        return HTCLIENT;
    }
    case WM_NCLBUTTONDBLCLK:
        ToggleZoom(hwnd);
        return 0;
    case WM_DPICHANGED: {
        g_dpi = HIWORD(wp);
        g_renderer.setDpi((float)g_dpi);
        g_framePacer.refreshDisplayRate();
        RefreshTheme();
        search::window::RefreshBounds(hwnd, g_fullscreen, reinterpret_cast<RECT*>(lp));
        SyncChromeAndLayout();
        return 0;
    }
    case WM_DISPLAYCHANGE:
        g_framePacer.refreshDisplayRate();
        [[fallthrough]];
    case WM_SETTINGCHANGE:
        if (msg == WM_DISPLAYCHANGE || wp == SPI_SETWORKAREA)
            search::window::RefreshBounds(hwnd, g_fullscreen);
        RefreshTheme();
        SyncChromeAndLayout();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd, &ps);
        const bool rebuilt = g_chromeDirty;
        const auto previousBookmarks = g_chrome.visibleBookmarks;
        if (rebuilt) RebuildChromeState();
        g_renderer.render(g_theme, g_prefs, g_chrome);
        if (rebuilt || previousBookmarks != g_chrome.visibleBookmarks) RequestBookmarkFavicons();
        if (!g_bench) {
            if (g_renderer.needsMoreFrames() && !g_framePacer.isActive()) KickAnimation();
            else if (!g_renderer.needsMoreFrames() && g_framePacer.isActive()) g_framePacer.stop();
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, g_theme.editInk);
        SetBkColor((HDC)wp, g_theme.groundRgb);
        return (LRESULT)((HWND)lp == g_findEdit ? g_findBrush : g_editBrush);
    case WM_SETCURSOR: {
        if (LOWORD(lp) == HTCLIENT && !g_bench) {
            POINT pt{}; GetCursorPos(&pt); ScreenToClient(hwnd, &pt);
            auto hit = g_renderer.hitTest(ToDip(pt.x), ToDip(pt.y));
            if (hit.kind == search_chrome::HitKind::SideResizeEdge || hit.kind == search_chrome::HitKind::SplitDivider)
                SetCursor(LoadCursor(nullptr, IDC_SIZEWE));
            else if (hit.kind == search_chrome::HitKind::AddrPill || hit.kind == search_chrome::HitKind::BlankOmnibox)
                SetCursor(LoadCursor(nullptr, IDC_IBEAM));
            else if (hit.kind != search_chrome::HitKind::None)
                SetCursor(LoadCursor(nullptr, IDC_HAND));
            else
                SetCursor(LoadCursor(nullptr, IDC_ARROW));
            return TRUE;
        }
        break;
    }
    case WM_MOUSEMOVE: {
        if (g_bench && !g_testInput) return 0;
        if (!g_mouseTracked) {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
            g_mouseTracked = !!TrackMouseEvent(&tme);
        }
        float x = ToDip(GET_X_LPARAM(lp)), y = ToDip(GET_Y_LPARAM(lp));
        if (g_draggingSide) {
            // Chrome-only repaint while dragging (children hidden at drag start);
            // the expensive sync + Chromium relayout happens once on release.
            RECT rc{}; GetClientRect(hwnd, &rc);
            float dipW = ToDip(rc.right);
            int newW = (g_prefs.sidebarPosition == L"right") ? (int)(dipW - x) : (int)x;
            g_prefs.columnWidth = std::clamp(newW, (int)search_ui::kSideWidthMin, (int)search_ui::kSideWidthMax);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (g_draggingSplit) {
            const auto& sr = g_renderer.lastLayout().stageRect;
            float avail = sr.right - sr.left;
            if (avail > 100) g_chrome.splitRatio = std::clamp((x - sr.left) / avail, 0.2f, 0.8f);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (g_draggingThumb) {
            const auto& ts = g_renderer.lastLayout().tabScrollRect;
            float trackH = ts.bottom - ts.top;
            if (trackH > 1.0f && g_chrome.maxScrollY > 0) {
                float frac = std::clamp((y - ts.top - g_dragThumbOffset) / trackH, 0.0f, 1.0f);
                g_chrome.scrollY = (int)std::lround(frac * (float)g_chrome.maxScrollY);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        auto hit = g_renderer.hitTest(x, y);
        bool thumbHov = (hit.kind == search_chrome::HitKind::TabScrollThumb);
        if (hit.kind != g_chrome.hoverKind || hit.index != g_chrome.hoverIndex || thumbHov != g_chrome.scrollBarHovered) {
            overlay::HideHint();
            if (hit.kind != search_chrome::HitKind::None) {
                overlay::hintHit = hit;
                SetTimer(hwnd, kTimerHover, 350, nullptr);
            }
            g_chrome.hoverKind = hit.kind;
            g_chrome.hoverIndex = hit.index;
            g_chrome.scrollBarHovered = thumbHov;
            KickAnimation();
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        overlay::HideHint();
        g_mouseTracked = false;
        g_chrome.hoverKind = search_chrome::HitKind::None;
        g_chrome.hoverIndex = -1;
        g_chrome.scrollBarHovered = false;
        g_chrome.pressed = false;
        KickAnimation();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_CAPTURECHANGED:
    case WM_CANCELMODE:
        // BUG-18 fix: never leave drag state stuck after Alt+Tab or popup focus steal
        if (g_draggingSide || g_draggingSplit) SyncChromeAndLayout(); // unhide children hidden for the drag
        g_draggingSide = false;
        g_draggingSplit = false;
        g_draggingThumb = false;
        g_chrome.pressed = false;
        return 0;
    case WM_MOUSEWHEEL: {
        if (g_bench) return 0;
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        if (g_prefs.wheelZoom && (GetKeyState(VK_CONTROL) & 0x8000)) {
            HandleCommand(delta > 0 ? CMD_ZOOM_IN : CMD_ZOOM_OUT);
            return 0;
        }
        if (g_chrome.showQuick) {
            int n = (int)g_chrome.quickItems.size();
            g_chrome.quickScrollOffset = std::clamp(g_chrome.quickScrollOffset + (delta > 0 ? -1 : 1), 0, (std::max)(0, n - 10));
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd, &pt);
        float x = ToDip(pt.x), y = ToDip(pt.y);
        const auto& ts = g_renderer.lastLayout().tabScrollRect;
        if (x >= ts.left && x <= ts.right && y >= ts.top && y <= ts.bottom) {
            // Smooth wheel: move the target; the renderer eases scrollY toward
            // it per frame (see tickAnimation). Base on scrollY when the wheel
            // has been idle so programmatic scrolls are never fought.
            const uint64_t nowMs = GetTickCount64();
            const float base = (nowMs - g_chrome.scrollWheelTickMs > 600) ? (float)g_chrome.scrollY : g_chrome.scrollTargetY;
            g_chrome.scrollTargetY = std::clamp(base - delta / 2.0f, 0.0f, (float)g_chrome.maxScrollY);
            g_chrome.scrollWheelTickMs = nowMs;
            KickAnimation();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        break;
    }
    case WM_LBUTTONDOWN: {
        if (g_bench && !g_testInput) return 0;
        overlay::HideHint();
        g_chrome.pressed = true;
        float x = ToDip(GET_X_LPARAM(lp)), y = ToDip(GET_Y_LPARAM(lp));
        auto hit = g_renderer.hitTest(x, y);
        using HK = search_chrome::HitKind;
        if (hit.kind == HK::VoiceInput) {
            if (g_chrome.listening) StopVoice(); else StartVoice();
            return 0;
        }
        StopVoice();
        if (hit.kind == HK::SideResizeEdge) { g_draggingSide = true; SetCapture(hwnd); HideChildrenForDrag(); return 0; }
        if (hit.kind == HK::SplitDivider) { g_draggingSplit = true; SetCapture(hwnd); HideChildrenForDrag(); return 0; }
        if (hit.kind == HK::TabScrollThumb) { g_draggingThumb = true; g_dragThumbOffset = y - hit.rc.top; SetCapture(hwnd); return 0; }
        if (hit.kind == HK::Back) HandleCommand(CMD_BACK);
        else if (hit.kind == HK::Fwd) HandleCommand(CMD_FWD);
        else if (hit.kind == HK::Reload) HandleCommand(CMD_RELOAD);
        else if (hit.kind == HK::CaptionMin) ShowWindow(hwnd, SW_MINIMIZE);
        else if (hit.kind == HK::CaptionMax) ToggleZoom(hwnd);
        else if (hit.kind == HK::CaptionClose) PostMessageW(hwnd, WM_CLOSE, 0, 0);
        else if (hit.kind == HK::Fold) HandleCommand(CMD_TOGGLE_SIDEBAR_FOLD);
        else if (hit.kind == HK::Menu) {
            POINT pt{Px(hit.rc.right), Px(hit.rc.bottom + 2)}; ClientToScreen(hwnd, &pt);
            ShowBrowserMenu(pt);
        } else if (hit.kind == HK::ProfilePill) {
            POINT pt{Px(hit.rc.left), Px(hit.rc.bottom + 4)}; ClientToScreen(hwnd, &pt);
            ShowProfileMenu(pt);
        } else if (hit.kind == HK::DownloadBadge) {
            HandleCommand(CMD_DOWNLOADS);
        } else if (hit.kind == HK::ScreenshotBtn) {
            HandleCommand(CMD_CAPTURE_SCREENSHOT);
        } else if (hit.kind == HK::PdfPrintBtn) {
            HandleCommand(CMD_PDF_PRINT);
        } else if (hit.kind == HK::PdfSaveBtn) {
            HandleCommand(CMD_PDF_SAVE);
        } else if (hit.kind == HK::AddrSiteCard) {
            g_suppressAddrKillFocus = true;
            POINT pt{Px(hit.rc.left), Px(hit.rc.bottom + 4)}; ClientToScreen(hwnd, &pt);
            ShowSiteCardMenu(pt);
            g_suppressAddrKillFocus = false;
        } else if (hit.kind == HK::AddrBookmark) {
            g_suppressAddrKillFocus = true;
            HandleCommand(CMD_BOOKMARK_PAGE);
            g_suppressAddrKillFocus = false;
        } else if (hit.kind == HK::HomeLink && hit.index >= 0 && (size_t)hit.index < g_prefs.homeLinks.size()) {
            NavigateActive(g_prefs.homeLinks[hit.index].url);
        } else if (hit.kind == HK::AddrPill || hit.kind == HK::BlankOmnibox) {
            BeginAddressEdit(hit.kind == HK::AddrPill, hit.kind == HK::BlankOmnibox);
        } else if (hit.kind == HK::Tab || hit.kind == HK::PinTab) {
            if (hit.index >= 0 && hit.index < (int)g_chrome.tabs.size()) {
                int realIdx = FindTabIndex(g_chrome.tabs[hit.index].id);
                if (realIdx >= 0) SelectTab(realIdx);
            }
        } else if (hit.kind == HK::TabAudioMute) {
            if (hit.index >= 0 && hit.index < (int)g_chrome.tabs.size()) {
                if (Tab* t = FindTab(g_chrome.tabs[hit.index].id)) {
                    t->muted = !t->muted;
                    if (t->webview) { ComPtr<ICoreWebView2_8> w8; if (SUCCEEDED(t->webview.As(&w8))) w8->put_IsMuted(t->muted ? TRUE : FALSE); }
                    SyncChromeAndLayout();
                }
            }
        } else if (hit.kind == HK::TabClose) {
            if (hit.index >= 0 && hit.index < (int)g_chrome.tabs.size()) {
                int realIdx = FindTabIndex(g_chrome.tabs[hit.index].id);
                if (realIdx >= 0) CloseTab(realIdx);
            }
        } else if (hit.kind == HK::GroupHeader) {
            if (g_tabGroups.toggleCollapsed(hit.extra)) {
                ScheduleSessionSave(); SyncChromeAndLayout(); KickAnimation();
            }
        } else if (hit.kind == HK::GroupMenu) {
            POINT pt{Px(hit.rc.right), Px(hit.rc.bottom + 2)}; ClientToScreen(hwnd, &pt);
            ShowGroupContextMenu(hit.extra, pt);
        } else if (hit.kind == HK::NewTab) {
            HandleCommand(CMD_NEW_TAB);
        } else if (hit.kind == HK::SpaceDot) {
            SwitchToSpace(hit.extra);
        } else if (hit.kind == HK::BookmarksBarItem) {
            NavigateActive(hit.extra);
        } else if (hit.kind == HK::BmOverflow) {
            HandleCommand(CMD_BOOKMARKS);
        } else if (hit.kind == HK::FootBookmarks) HandleCommand(CMD_BOOKMARKS);
        else if (hit.kind == HK::FootHistory) HandleCommand(CMD_HISTORY);
        else if (hit.kind == HK::FootDownloads) HandleCommand(CMD_DOWNLOADS);
        else if (hit.kind == HK::FootPasswords) HandleCommand(CMD_PASSWORDS);
        else if (hit.kind == HK::FootLayout) HandleCommand(CMD_TOGGLE_LAYOUT);
        else if (hit.kind == HK::FootSettings) HandleCommand(CMD_SETTINGS);
        else if (hit.kind == HK::FindPrev) DoFind(false, false);
        else if (hit.kind == HK::FindNext) DoFind(true, false);
        else if (hit.kind == HK::FindClose) CloseFindBar();
        else if (hit.kind == HK::QuickItem) ExecuteQuickItem(hit.index);
        else if (hit.kind == HK::CrashReload) {
            if (Tab* at = ActiveTab()) {
                at->crashed = false; at->unresponsive = false;
                if (at->webview) at->webview->Reload();
                else { at->started = false; EnsureTabWebView(at); }
                SyncChromeAndLayout();
            }
        } else if (hit.kind == HK::CrashClose) {
            if (Tab* at = ActiveTab()) {
                if (at->unresponsive) { at->crashed = false; at->unresponsive = false; SyncChromeAndLayout(); }
                else CloseTab(g_active);
            }
        } else if (hit.kind == HK::PhishBack) {
            if (Tab* at = ActiveTab()) {
                at->phishVisible = false;
                if (at->webview) {
                    BOOL canBack = FALSE; at->webview->get_CanGoBack(&canBack);
                    if (canBack) at->webview->GoBack();
                    else { at->url = L"about:blank"; }
                } else at->url = L"about:blank";
                SyncChromeAndLayout();
            }
        } else if (hit.kind == HK::PhishProceed) {
            if (Tab* at = ActiveTab(); at && !at->phishPendingUrl.empty()) {
                std::wstring u = at->phishPendingUrl;
                at->phishVisible = false;
                at->phishDismissed = true;
                at->phishAllowedUrl = u;
                at->phishPendingUrl.clear();
                if (at->webview) at->webview->Navigate(u.c_str());
                SyncChromeAndLayout();
            }
        } else if (hit.kind == HK::PermAllow || hit.kind == HK::PermDeny || hit.kind == HK::PermDismiss) {
            if (g_pendingPerm) {
                auto pp = std::move(*g_pendingPerm);
                g_pendingPerm.reset();
                auto* owner = ActiveTab();
                if (owner && owner->id == pp.tabId && hit.kind != HK::PermDismiss) {
                    const auto decision = hit.kind == HK::PermAllow
                        ? search::PermissionDecision::Allow : search::PermissionDecision::Deny;
                    if (owner->isPrivate && pp.kind == search::PermissionKind::Notifications) {
                        if (decision == search::PermissionDecision::Allow) owner->privateNotices.insert(pp.host);
                        else owner->privateNotices.erase(pp.host);
                    }
                    if (!owner->isPrivate && g_permissions.set(pp.host, pp.kind, decision)) SavePermissions();
                    pp.args->put_State(search::PermissionDecisionToWebView2State(decision));
                }
                if (pp.deferral) pp.deferral->Complete();
                SyncChromeAndLayout();
            }
        } else {
            if (g_chrome.showQuick) { g_chrome.showQuick = false; SyncChromeAndLayout(); }
            if (g_addrEditing) EndAddressEdit();
        }
        KickAnimation();
        return 0;
    }
    case WM_LBUTTONUP:
        g_chrome.pressed = false;
        if (g_draggingSide) { g_draggingSide = false; ReleaseCapture(); SyncChromeAndLayout(); SavePrefs(); }
        if (g_draggingSplit) { g_draggingSplit = false; ReleaseCapture(); SyncChromeAndLayout(); }
        if (g_draggingThumb) { g_draggingThumb = false; ReleaseCapture(); }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_RBUTTONDOWN: {
        if (g_bench) return 0;
        float x = ToDip(GET_X_LPARAM(lp)), y = ToDip(GET_Y_LPARAM(lp));
        auto hit = g_renderer.hitTest(x, y);
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; ClientToScreen(hwnd, &pt);
        const auto bmRect = g_renderer.lastLayout().bmBarRect;
        if (g_prefs.bookmarksBar && !g_fullscreen && x >= bmRect.left && x < bmRect.right && y >= bmRect.top && y < bmRect.bottom) {
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, 1, L"Hide bookmarks bar");
            AppendMenuW(menu, MF_STRING, 2, L"Open Bookmarks");
            const UINT cmd = TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD, pt.x, pt.y, 0, hwnd, nullptr);
            DestroyMenu(menu);
            if (cmd == 1) {
                g_prefs.bookmarksBar = false;
                SavePrefs();
                SyncChromeAndLayout();
            } else if (cmd == 2) {
                OpenInternalPage(L"bookmarks");
            }
            return 0;
        }
        if (hit.kind == search_chrome::HitKind::Tab || hit.kind == search_chrome::HitKind::PinTab) {
            if (hit.index >= 0 && hit.index < (int)g_chrome.tabs.size()) {
                ShowTabContextMenu(g_chrome.tabs[hit.index].id, pt); // Safe ID, zero UAF!
            }
        } else if (hit.kind == search_chrome::HitKind::GroupHeader || hit.kind == search_chrome::HitKind::GroupMenu) {
            ShowGroupContextMenu(hit.extra, pt);
        }
        return 0;
    }
    case WM_TIMER:
        if (wp == kTimerVoice) {
            if (g_chrome.listening) { StopVoice(); SetToast(L"Dictation timed out — tap the microphone to try again."); }
            return 0;
        }
        if (wp == kTimerHover) { overlay::ShowHint(); return 0; }
        if (wp == kTimerAnim) {
            g_framePacer.beginFrame();
            if (g_chromeDirty) RebuildChromeState();
            float fold = g_renderer.animatedFoldOpenFactor();
            bool more = g_renderer.tickAnimation(GetTickCount64(), g_prefs, g_chrome);
            if (fold != g_renderer.animatedFoldOpenFactor()) SyncChromeAndLayout();
            g_framePacer.endFrame(more); // IMMEDIATELY KillTimer when more == false!
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (wp == kTimerBenchHold && g_bench && !g_benchDone) { BenchFinish(g_pendingExit); return 0; }
        if (wp == kTimerBenchDeadline && g_bench && !g_benchDone && g_benchDeadlineTick && GetTickCount64() > g_benchDeadlineTick) { BenchFinish(5); return 0; }
        if (wp == kTimerToastClear) {
            KillTimer(hwnd, kTimerToastClear);
            g_chrome.statusToast.clear();
            KickAnimation();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (wp == kTimerSessionSave) { KillTimer(hwnd, kTimerSessionSave); SaveSessionNow(false); return 0; }
        if (wp == kTimerPickerPoll) { PollElementPickers(); return 0; }
        if (wp == kTimerLowerMemory) {
            KillTimer(hwnd,kTimerLowerMemory);
            g_lowMemoryArmed = false;
            ApplyLifecyclePolicy();
            return 0;
        }
        if (wp == kTimerLifecycleSweep) { RunLifecycleSweep(); return 0; }
        return 0;
    case WM_APP_BACKGROUND: {
        auto valid = [id=static_cast<int>(wp)]() {
            auto t=ActiveTab();
            return !g_bench && !g_closing && t && t->id==id && !t->isPrivate && TrustedInternalTab(t) &&
                   t->internalRoute==L"settings" && t->internalPage==L"themes";
        };
        if (!valid()) return 0;
        const auto file=g_dataDir / L"new-tab.jpg";
        if (lp) {
            std::error_code ec;
            fs::remove(file,ec);
            if (ec) { HydrateInternalTab(ActiveTab(),L"Could not remove the background"); return 0; }
            if (g_prefs.homeTheme==L"image") g_prefs.homeTheme=L"off";
        } else {
            wchar_t path[32768]{};
            OPENFILENAMEW ofn{};
            ofn.lStructSize=sizeof(ofn);
            ofn.hwndOwner=hwnd;
            ofn.lpstrFilter=L"JPEG or PNG\0*.jpg;*.jpeg;*.png\0";
            ofn.lpstrFile=path;
            ofn.nMaxFile=static_cast<DWORD>(std::size(path));
            ofn.Flags=OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
            if (!GetOpenFileNameW(&ofn) || !valid()) return 0;
            std::string jpg;
            if (!search::home_image::encode(path,2048,jpg)) {
                HydrateInternalTab(ActiveTab(),L"Choose a valid JPG or PNG up to 16 MB and 40 megapixels");
                return 0;
            }
            if (!search::WriteFileAtomic(file,jpg)) {
                HydrateInternalTab(ActiveTab(),L"Could not save the background");
                return 0;
            }
            g_prefs.homeTheme=L"image";
        }
        g_renderer.setBackgroundPath(file);
        SavePrefs();
        SyncChromeAndLayout();
        RefreshVisibleInternalTabs();
        return 0;
    }
    case WM_APP_CLEAR_PASSWORDS: {
        auto allowed = [id = (int)wp]() {
            auto* tab = ActiveTab();
            return !g_bench && tab && !tab->isPrivate && tab->id == id && TrustedInternalTab(tab) &&
                   tab->internalRoute == L"settings" && tab->internalPage == L"passwords";
        };
        if (!allowed() || !g_profiles.active()) return 0;
        auto profileId = g_profiles.activeProfileId;
        std::wstring failToast;
        if (!VerifyHelloGate(failToast)) {
            if (allowed()) HydrateInternalTab(ActiveTab(),failToast);
            return 0;
        }
        if (!allowed() || profileId != g_profiles.activeProfileId) return 0;
        auto question = L"Permanently remove all WebView2 saved passwords from the SAPPION profile " +
            g_profiles.active()->name + L"? This cannot be undone.";
        if (MessageBoxW(hwnd, question.c_str(), L"Remove saved passwords",
                        MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES ||
            !allowed() || profileId != g_profiles.activeProfileId) return 0;
        WithNormalProfile((int)wp, [id = (int)wp](NormalProfile lease) {
            auto done = [id, lease](HRESULT result) -> HRESULT {
                if (auto* tab = FindTab(id)) HydrateInternalTab(tab, SUCCEEDED(result)
                    ? L"Saved passwords removed" : L"Could not remove saved passwords");
                return S_OK;
            };
            ComPtr<ICoreWebView2Profile2> profile;
            if (!lease || FAILED(lease->profile.As(&profile)) ||
                FAILED(profile->ClearBrowsingData(COREWEBVIEW2_BROWSING_DATA_KINDS_PASSWORD_AUTOSAVE,
                    Callback<ICoreWebView2ClearBrowsingDataCompletedHandler>(done).Get()))) done(E_FAIL);
        });
        return 0;
    }
    case WM_APP_EXT_LOADED:
        LoadExtensionInteractive(static_cast<int>(wp), lp != 0);
        return 0;
    case WM_APP_BROWSER_CMD:
        if (!g_bench) {
            if (wp >= 4000 && wp < 5000) SelectTab((int)(wp - 4000));
            else HandleCommand((UINT)wp);
        }
        return 0;
    case WM_APP_DOWNLOAD_TICK:
        if (!g_closing) {
            if (!overlay::hintRefreshPending && overlay::DownloadsHint() && IsWindowVisible(overlay::hint.hwnd))
                overlay::hintRefreshPending = SetTimer(hwnd, kTimerHover, 125, nullptr) != 0;
            RefreshVisibleInternalTabs(L"downloads");
            MarkChromeDirty();
        }
        return 0;
    case WM_APP_PIPE_URL: {
        std::unique_ptr<std::wstring> url(reinterpret_cast<std::wstring*>(lp));
        if (!g_closing && url) {
            if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
            SetForegroundWindow(hwnd);
            if (*url != L"__ACTIVATE__" && IsSafeOpenUrlScheme(*url)) {
                CreateTab(false, *url);
            }
        }
        return 0;
    }
    case WM_COMMAND:
        if ((HWND)lp == g_addrEdit && HIWORD(wp) == EN_CHANGE && g_addrEditing && !g_settingEditorText) {
            if (auto* tab = ActiveTab()) {
                wchar_t draft[4096]{};
                GetWindowTextW(g_addrEdit, draft, (int)std::size(draft));
                (g_centerEditing ? tab->centerDraft : tab->addressDraft) = draft;
            }
            return 0;
        }
        if (!g_bench) HandleCommand(LOWORD(wp));
        return 0;
    case WM_ENDSESSION:
        if (wp && !g_bench) {
            SaveWindowPlacementToPrefs();
            SavePrefs();
            SavePermissions();
            if (g_sessionSavePending) SaveSessionNow(true);
            SaveHistoryAsync(true);
            if (g_asyncWriter) g_asyncWriter->flushNow();
            if (g_downloadManager) g_downloadManager->shutdown();
        }
        return 0;
    case WM_CLOSE:
        if (!g_bench && g_prefs.quitConfirm) {
            int nonBlank = 0;
            for (const auto& t : g_tabs) if (!t->url.empty() && t->url != L"about:blank") ++nonBlank;
            if (nonBlank > 1) {
                int r = MessageBoxW(hwnd, L"Close SAPPION and all open tabs?", L"Confirm quit",
                                    MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON1);
                if (r != IDYES) return 0;
            }
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY: {
        StopVoice();
        overlay::HideHint();
        // Strict shutdown order (fixes exit tail & dangling async callbacks!)
        g_closing = true;
        g_framePacer.stop();
        KillTimer(hwnd, kTimerBenchDeadline);
        KillTimer(hwnd, kTimerBenchHold);
        KillTimer(hwnd, kTimerToastClear);
        KillTimer(hwnd, kTimerSessionSave);
        KillTimer(hwnd, kTimerPickerPoll);
        KillTimer(hwnd, kTimerLowerMemory);
        KillTimer(hwnd, kTimerLifecycleSweep);

        if (overlay::g_pop.d2d.hwnd) { DestroyWindow(overlay::g_pop.d2d.hwnd); }
        if (overlay::g_sug.d2d.hwnd) { DestroyWindow(overlay::g_sug.d2d.hwnd); }

        if (!g_bench) {
            StopPipeServer();
            SaveWindowPlacementToPrefs();
            SavePrefs();
            SavePermissions();
            if (g_sessionSavePending) SaveSessionNow(true);
            SaveHistoryAsync(true);
        }
        if (g_downloadManager) { g_downloadManager->shutdown(); g_downloadManager.reset(); }
        if (g_asyncWriter) { g_asyncWriter->flushNow(); g_asyncWriter.reset(); }
        CancelPermissionPrompt();
        for (auto& t : g_tabs) {
            if (t->popupDeferral) t->popupDeferral->Complete();
            if (t->find) { t->find->Stop(); t->find.Reset(); }
            if (t->controller) t->controller->Close();
            t->webview.Reset();
            t->controller.Reset();
        }
        g_tabs.clear();
        g_env.Reset();
        g_renderer.discardTarget();
        if (g_editBrush) { DeleteObject(g_editBrush); g_editBrush = nullptr; }
        if (g_findBrush) { DeleteObject(g_findBrush); g_findBrush = nullptr; }
        if (g_editFont) { DeleteObject(g_editFont); g_editFont = nullptr; }
        if (g_instanceMutex) { CloseHandle(g_instanceMutex); g_instanceMutex = nullptr; }
        g_hwnd = nullptr;
        PostQuitMessage(0);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ------------------------------------------------------------------ Session restore
static void RestoreSessionIfEnabled() {
    if (g_prefs.startFresh || !g_prefs.startupSessionRestore) { CreateTab(false, L"about:blank"); return; }
    search::SessionSnapshot snap;
    if (!snap.load(g_profilePaths.readSessionFile()) || snap.tabs.empty()) {
        CreateTab(false, L"about:blank");
        return;
    }
    g_tabGroups = snap.groups;
    // Session indices refer to the unfiltered list. Never activate a
    // different saved URL just because an internal page preceded it.
    int idx = -1;
    const int split = snap.splitTabIndices.empty() ? -1 : snap.splitTabIndices.front();
    for (int saved = 0; saved < (int)snap.tabs.size(); ++saved) {
        const auto& rec = snap.tabs[saved];
        if (search::IsInternalUrl(rec.url) || !MayRememberPage(rec.url)) continue;
        auto t = std::make_unique<Tab>(false);
        t->id = g_nextId++;
        t->url = rec.url;
        t->title = rec.title.empty() ? L"New tab" : rec.title;
        t->pinned = rec.pinned;
        t->spaceId = rec.spaceId.empty() ? g_spaces.activeSpaceId : rec.spaceId;
        t->groupId = rec.groupId;
        if (saved == snap.activeIndex) idx = (int)g_tabs.size();
        if (saved == split && split != snap.activeIndex) {
            g_splitTabId = t->id;
            g_chrome.splitRatio = (float)snap.splitRatioX;
        }
        g_tabs.push_back(std::move(t));
    }
    if (idx >= 0) SelectTab(idx);
    else CreateTab(false, L"about:blank");
    // A blank primary pane doesn't create an environment on its own.
    if (g_splitTabId >= 0) EnsureTabWebView(FindTab(g_splitTabId));
}

// ------------------------------------------------------------------ Entry point
int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, PWSTR, int) {
    g_t0 = std::chrono::steady_clock::now();
    std::wstring startupUrl;
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        for (int i = 1; argv && i < argc; ++i) {
#if defined(SEARCH_BENCH)
            if (wcscmp(argv[i], L"--bench") == 0 && i + 2 < argc) {
                g_bench = true; g_benchUrl = argv[i + 1]; g_benchOutPrefix = search::WideToUtf8(argv[i + 2]); i += 2;
            } else if (wcscmp(argv[i], L"--blank-bench") == 0 && i + 1 < argc) {
                g_bench = true; g_blankBench = true; g_benchOutPrefix = search::WideToUtf8(argv[++i]);
            } else if (wcscmp(argv[i], L"--check-chrome") == 0) {
                g_checkChrome = true;
            } else if (wcscmp(argv[i], L"--capture-shell") == 0) {
                g_captureShell = true;
            } else if (wcscmp(argv[i], L"--top-layout") == 0) {
                g_benchTopLayout = true;
            } else if (wcscmp(argv[i], L"--tabs") == 0 && i + 1 < argc) {
                g_blankCount = (unsigned)std::clamp(wcstoul(argv[++i], nullptr, 10), 1UL, 400UL);
            } else if (wcscmp(argv[i], L"--hold-ms") == 0 && i + 1 < argc) {
                g_holdMs = (unsigned)(std::min)(120000UL, wcstoul(argv[++i], nullptr, 10));
            } else if (wcscmp(argv[i], L"--private") == 0) {
                g_benchPrivate = true;
            } else if (wcscmp(argv[i], L"--theme") == 0 && i + 1 < argc) {
                g_themeOverride = search::ToLowerCopy(argv[++i]);
            } else
#endif
            if (argv[i][0] != L'-' && startupUrl.empty()) {
                startupUrl = argv[i];
            }
        }
        if (argv) LocalFree(argv);
    }

    // Single-instance handoff (skipped in --bench mode!)
    if (!g_bench && TryForwardToExistingInstance()) {
        if (g_instanceMutex) CloseHandle(g_instanceMutex);
        return 0;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    // Even an internal-page test generates HTML. Keep every test write outside the real profile.
    g_dataDir = g_bench ? fs::path(UserDataDir()).parent_path() / L"shell" : AppDataDir();

    if (!g_bench) {
        std::error_code ec; fs::create_directories(g_dataDir, ec);
        EnsureAsyncWriter();
        g_prefs.load(g_dataDir / L"prefs.json");
        g_renderer.setBackgroundPath(g_dataDir / L"new-tab.jpg");
        g_profiles.load(g_dataDir / L"profiles.json");
        if (!g_prefs.activeProfileId.empty() && g_profiles.findById(g_prefs.activeProfileId))
            g_profiles.setActive(g_prefs.activeProfileId);
        LoadActiveProfileStores();

        RefreshExtensionsFlag();

        search::LifecycleConfig lcCfg;
        lcCfg.userLiveBudgetOverride = g_prefs.liveTabBudgetOverride;
        lcCfg.suspendAfterMs = (uint64_t)g_prefs.autoSuspendTimeoutSec * 1000ULL;
        g_lifecycle.setConfig(lcCfg);

        g_downloadManager = std::make_unique<search::DownloadManager>(
            g_prefs.downloadMaxConnections, g_dataDir / L"download-sidecars");
        g_downloadManager->setOnChange([]() {
            if (g_hwnd && !g_closing) PostMessageW(g_hwnd, WM_APP_DOWNLOAD_TICK, 0, 0);
        });
        g_downloadManager->loadPendingSidecars();
    } else {
        g_spaces.ensureDefault();
        g_profiles.ensureDefault();
        if (g_benchTopLayout) g_prefs.sidebar = false;
    }

    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hinst;
    wc.lpszClassName = L"SearchWindow";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hinst, MAKEINTRESOURCEW(1));
    RegisterClassW(&wc);

    int wx = CW_USEDEFAULT, wy = CW_USEDEFAULT, ww = 1280, wh = 820;
    bool wMax = false;
    ApplyWindowPlacementFromPrefs(wx, wy, ww, wh, wMax);

    // Frameless (Comet-style): no OS caption bar; the tab strip carries our
    // own caption buttons and drag zones (see WM_NCHITTEST). WS_THICKFRAME
    // keeps native resizing. Avoid a glass strip inside the client area.
    g_hwnd = CreateWindowExW(
        g_bench ? WS_EX_NOACTIVATE : 0, wc.lpszClassName,
        g_bench ? L"SAPPION automated benchmark" : L"SAPPION",
        WS_POPUP | WS_THICKFRAME | WS_CLIPCHILDREN | (g_bench ? WS_DISABLED : 0),
        wx, wy, ww, wh, nullptr, nullptr, hinst, nullptr);
    if (!g_hwnd) {
        if (g_instanceMutex) CloseHandle(g_instanceMutex);
        CoUninitialize();
        return 7;
    }
    {
        MARGINS frame{};
        DwmExtendFrameIntoClientArea(g_hwnd, &frame);
        int cornerPref = 2; // Rounded only while restored.
        DwmSetWindowAttribute(g_hwnd, 33, &cornerPref, sizeof(cornerPref));
        COLORREF noBorder = 0xFFFFFFFE; // DWM_BORDER_COLOR_NONE
        DwmSetWindowAttribute(g_hwnd, 34, &noBorder, sizeof(noBorder));
        SetWindowPos(g_hwnd, nullptr, 0, 0, 0, 0,
                     SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    if (!g_bench) StartPipeServer();
    ShowWindow(g_hwnd, g_bench ? SW_SHOWNOACTIVATE : (wMax ? SW_SHOWMAXIMIZED : SW_SHOW));
    UpdateWindow(g_hwnd);
    g_windowMs = MsSinceStart();

    if (g_bench) {
        if (g_blankBench) {
            for (unsigned i = 0; i < g_blankCount; ++i) {
                auto t = std::make_unique<Tab>(false);
                t->id = g_nextId++; t->url = L"about:blank"; t->title = L"New tab";
                g_tabs.push_back(std::move(t));
            }
            SelectTab((int)g_tabs.size() - 1);
            g_tabsCreatedMs = MsSinceStart();
#if defined(SEARCH_BENCH)
            if (g_checkChrome) RunChromeChecks();
#endif
            SetTimer(g_hwnd, kTimerBenchHold, g_holdMs ? g_holdMs : 1000, nullptr);
        } else {
            g_benchDeadlineTick = GetTickCount64() + 30000;
            SetTimer(g_hwnd, kTimerBenchDeadline, 1000, nullptr);
            CreateTab(g_benchPrivate, g_benchUrl);
        }
    } else {
        RestoreSessionIfEnabled();
        if (!startupUrl.empty() && IsSafeOpenUrlScheme(startupUrl)) CreateTab(false, startupUrl);
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (g_bench && !g_benchDone && g_benchDeadlineTick && GetTickCount64() > g_benchDeadlineTick) {
            BenchFinish(5);
        }
        // Quick Switcher live keyboard capture & filter (BUG-27 fix!)
        if (g_chrome.listening && (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN)) {
            StopVoice();
            if (msg.wParam == VK_ESCAPE) continue;
        }
        if (!g_bench && g_chrome.showQuick) {
            if (msg.message == WM_KEYDOWN) {
                if (msg.wParam == VK_ESCAPE) { g_chrome.showQuick = false; SyncChromeAndLayout(); continue; }
                if (msg.wParam == VK_DOWN) {
                    int n = (std::max)(1, (int)g_chrome.quickItems.size());
                    g_chrome.quickSelected = (g_chrome.quickSelected + 1) % n;
                    InvalidateRect(g_hwnd, nullptr, FALSE);
                    continue;
                }
                if (msg.wParam == VK_UP) {
                    int n = (std::max)(1, (int)g_chrome.quickItems.size());
                    g_chrome.quickSelected = (g_chrome.quickSelected - 1 + n) % n;
                    InvalidateRect(g_hwnd, nullptr, FALSE);
                    continue;
                }
                if (msg.wParam == VK_RETURN) { ExecuteQuickItem(g_chrome.quickSelected); continue; }
                if (msg.wParam == VK_BACK) {
                    if (!g_chrome.quickQuery.empty()) g_chrome.quickQuery.pop_back();
                    g_chrome.quickSelected = 0; g_chrome.quickScrollOffset = 0;
                    RebuildQuickItems(); InvalidateRect(g_hwnd, nullptr, FALSE);
                    continue;
                }
            } else if (msg.message == WM_CHAR && msg.wParam >= 32 && !(GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_MENU) & 0x8000)) {
                g_chrome.quickQuery.push_back((wchar_t)msg.wParam);
                g_chrome.quickSelected = 0; g_chrome.quickScrollOffset = 0;
                RebuildQuickItems(); InvalidateRect(g_hwnd, nullptr, FALSE);
                continue;
            }
        }
        if (!g_bench && (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN) && msg.hwnd != g_addrEdit && msg.hwnd != g_findEdit &&
            msg.hwnd != overlay::g_pop.d2d.hwnd) {
            const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            const bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
            if (DispatchShortcut((UINT)msg.wParam, ctrl, shift, alt, false, false)) continue;
        }
        // Instant type-to-search on blank tab
        if (!g_bench && msg.message == WM_CHAR && msg.hwnd == g_hwnd && !g_addrEditing && !g_chrome.showQuick &&
            g_chrome.activeIsBlank && msg.wParam >= 32 && !(GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_MENU) & 0x8000)) {
            BeginAddressEdit(true, true);
            wchar_t ch[2] = {(wchar_t)msg.wParam, 0};
            SetWindowTextW(g_addrEdit, ch);
            SendMessageW(g_addrEdit, EM_SETSEL, 1, 1);
            UpdateSuggestionsFromEdit();
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    CoUninitialize();
    return g_bench ? g_benchExit : 0;
}

