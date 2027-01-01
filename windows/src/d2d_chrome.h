// Hardware-accelerated Direct2D + DirectWrite chrome for Search for Windows.
// Renders cached crisp vector icons, rounded page cards, virtualized sidebar & top-strip tabs,
// collapsible colored Tab Groups, scrollbar thumb, spaces strip, pinned squares, profile pill,
// downloads progress badge, smart address autocomplete dropdown, live-filter Quick Switcher,
// find bar with match counts, 2px top loading progress bar, renderer crash recovery & phishing
// banners, inline permission prompt, subtle delayed tooltips, and interruptible ease-out
// micro-animations paced strictly by needsMoreFrames() (0 CPU/GPU timers at rest).
#pragma once
#include "design_tokens.h"
#include "search_prefs.h"
#include "search_data.h"
#include "home_image.h"
#include "search_permissions.h"
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")

namespace search_chrome {

using Microsoft::WRL::ComPtr;

enum class HitKind {
    None,
    Back, Fwd, Reload, Fold, Menu,
    AddrPill, AddrSiteCard, AddrBookmark,
    Tab, TabClose, PinTab, NewTab,
    TabAudioMute,
    GroupHeader, GroupMenu,
    SpaceDot,
    FootBookmarks, FootHistory, FootDownloads, FootPasswords, FootLayout, FootSettings,
    ProfilePill,
    DownloadBadge,
    ScreenshotBtn, PdfPrintBtn, PdfSaveBtn,
    SideResizeEdge,
    SplitDivider, SplitDivider2,
    BlankOmnibox, HomeLink, VoiceInput,
    BookmarksBarItem, BmOverflow,
    SuggestionItem,
    QuickItem,
    FindPrev, FindNext, FindClose,
    CrashReload, CrashClose,
    PhishBack, PhishProceed,
    PermAllow, PermDeny, PermDismiss,
    TabScrollThumb,
    PopupItem,
    CaptionMin, CaptionMax, CaptionClose,
};

struct HitRect {
    HitKind kind = HitKind::None;
    D2D1_RECT_F rc{};
    int index = -1;
    std::wstring extra;
};

struct TabView {
    int id = 0;
    std::wstring title;
    std::wstring host;
    std::wstring groupId;
    bool isPrivate = false;
    bool pinned = false;
    bool loading = false;
    bool active = false;
    bool splitMember = false;
    bool asleep = false;
    bool isPlayingAudio = false;
    bool muted = false;
    bool crashed = false;
    bool isPdf = false;
    int splitPaneIndex = -1;
    int blockedCount = 0;
    std::wstring origin; // normalized scheme://host[:port] for favicon lookup
};

struct GroupView {
    std::wstring id;
    std::wstring name;
    std::wstring spaceId;
    int colour = 1; // 0..5 kSpaceColours
    bool collapsed = false;
    int tabCount = 0;
};

struct SpaceView {
    std::wstring id;
    std::wstring name;
    int colour = 0;
    bool active = false;
};

struct ProfileView {
    std::wstring id;
    std::wstring name;
    int colour = 0;
    bool active = false;
};

enum class SuggestKindView {
    OpenTab, Bookmark, History, Command, SearchQuery, DirectUrl
};

struct SuggestionView {
    SuggestKindView kind = SuggestKindView::SearchQuery;
    std::wstring title;
    std::wstring subtitle;
    std::wstring target;
};

struct DownloadBadgeView {
    int activeCount = 0;
    int64_t receivedBytes = 0;
    int64_t totalBytes = -1;    // -1 if unknown / indeterminate
    double speedBps = 0.0;
    float progress = -1.0f;     // 0..1 when known, -1 indeterminate
};

struct CrashBannerView {
    bool visible = false;
    bool unresponsive = false;
    std::wstring title;         // default: "This tab stopped responding"
    std::wstring message;       // default: "Reload the tab to try again, or close it."
    std::wstring primaryLabel;  // default: "Reload tab"
    std::wstring secondaryLabel;// default: "Close tab"
};

struct PhishBannerView {
    bool visible = false;
    std::wstring title;         // default: "Deceptive site warning"
    std::wstring reason;
    std::wstring domain;
};

struct PermPromptView {
    bool visible = false;
    std::wstring host;
    std::wstring permissionLabel;
};

struct PopupMenuItem {
    int cmdId = 0;
    std::wstring label;
    std::wstring shortcut;
    bool checked = false;
    bool enabled = true;
    bool separator = false;
    bool danger = false;
};

struct ChromeState {
    bool fullscreen = false;
    bool windowZoomed = false; // frameless caption buttons draw restore glyph when true
    bool canBack = false;
    bool canFwd = false;
    bool activeLoading = false;
    float loadingProgress = 0.0f; // optional 0..1 override; 0 uses smooth asymptotic progress
    bool activeBookmarked = false;
    bool activePrivate = false;
    bool activeInsecure = false;
    bool activeInternal = false;
    bool activeIsPdf = false;
    bool addrEditing = false;
    bool centerEditing = false;
    bool listening = false;
    float voiceLevel = 0;
    std::wstring centerText;
    bool addrEmpty = true;
    bool findVisible = false;
    bool findEditing = false;
    int findMatchIndex = 0;
    int findMatchCount = 0;
    std::wstring displayAddress;
    std::wstring statusToast;
    bool splitActive = false;
    float splitRatio = 0.5f;
    bool activeIsBlank = true;
    int activeBlockedCount = 0;
    int scrollY = 0;
    int maxScrollY = 0;
    float scrollTargetY = 0.0f; // smooth-wheel animation target (resynced to scrollY when idle)
    uint64_t scrollWheelTickMs = 0;
    bool scrollBarHovered = false;
    bool showQuick = false;
    std::wstring quickQuery;
    int quickSelected = 0;
    int quickScrollOffset = 0;
    std::vector<std::pair<std::wstring, std::wstring>> quickItems; // title, subtitle
    bool showPopup = false;
    D2D1_POINT_2F popupAnchor{0.0f, 0.0f}; // DIP anchor point
    bool popupAlignRight = false;
    int popupSelected = -1;
    std::vector<PopupMenuItem> popupItems;
    D2D1_RECT_F popupRect{}; // output bounds filled during render() for outside-click dismissal
    bool showSuggestions = false;
    int suggestionSelected = 0;
    std::vector<SuggestionView> suggestions;
    std::vector<TabView> tabs;
    uint64_t tabRevision = 0;
    bool anyTabLoading = false;
    std::vector<GroupView> groups;
    std::vector<SpaceView> spaces;
    std::vector<ProfileView> profiles;
    std::wstring activeProfileName;
    int activeProfileColour = 0;
    DownloadBadgeView downloads{};
    CrashBannerView crashBanner{};
    PhishBannerView phishBanner{};
    PermPromptView permPrompt{};
    std::vector<search::BookmarkItem> barBookmarks;
    HitKind hoverKind = HitKind::None;
    int hoverIndex = -1;
    bool pressed = false;
    HitKind focusKind = HitKind::None;
    int focusIndex = -1;
    bool keyboardFocusVisible = false;
    bool animationsEnabled = true;
    bool reduceMotion = false;
    bool showNativeTooltip = false; // owned popup above the page HWND
    int bookmarkPulseTrigger = 0;
    int downloadPulseTrigger = 0;
    // Output filled during render() so host may inspect or mirror tooltip.
    std::wstring hoveredTooltip;
    bool hasBookmarkOverflow = false;
    size_t visibleBookmarks = 0;
};

struct LayoutMetrics {
    D2D1_RECT_F client{};
    D2D1_RECT_F sideRect{};
    D2D1_RECT_F topStripRect{};
    D2D1_RECT_F bmBarRect{};
    D2D1_RECT_F findBarRect{};
    D2D1_RECT_F stageRect{};
    D2D1_RECT_F primaryWebRect{};
    D2D1_RECT_F secondaryWebRect{};
    D2D1_RECT_F splitDividerRect{};
    D2D1_RECT_F homeBox{}, homeEdit{}, voiceButton{};
    D2D1_RECT_F addrPillRect{};
    D2D1_RECT_F addrEditRect{};
    D2D1_RECT_F findEditRect{};
    D2D1_RECT_F sideResizeRect{};
    D2D1_RECT_F tabScrollRect{};
    D2D1_RECT_F scrollThumbRect{};
    bool showSide = true;
    bool sideRight = false;
    bool cards = true;
};

class Renderer {
public:
    void attach(HWND hwnd) { hwnd_ = hwnd; }

    bool ensureFactories() {
        if (!d2dFactory_) {
            if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf())))
                return false;
        }
        if (!dwriteFactory_) {
            if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                           reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf()))))
                return false;
            ensureFonts();
        }
        ensureGeometries();
        return true;
    }

    void resize(UINT w, UINT h) {
        if (w == 0 || h == 0) return; // SIZE_MINIMIZED guard
        if (target_) {
            const auto size = target_->GetPixelSize();
            if (size.width == w && size.height == h) return;
            if (FAILED(target_->Resize(D2D1::SizeU(w, h)))) discardTarget();
            gradCacheValid_ = false;
        }
    }

    void setDpi(float dpi) {
        if (target_ && dpi > 0.0f) target_->SetDpi(dpi, dpi);
    }

    void setBackgroundPath(std::filesystem::path file) {
        backgroundPath_ = std::move(file);
        background_.Reset();
        backgroundFailed_ = false;
    }

    void discardTarget() {
        background_.Reset();
        backgroundFailed_ = false;
        gradBrush_.Reset();
        gradCacheValid_ = false;
        brush_.Reset();
        target_.Reset();
        faviconTabs_.clear();
        faviconOrigins_.clear();
    }

    // ---- Real site favicons (WebView2 GetFavicon PNG / fetched .ico bytes) ----
    static wchar_t hostLetter(std::wstring_view urlOrHost) noexcept {
        std::wstring_view s = urlOrHost;
        const auto scheme = s.find(L"://");
        if (scheme != std::wstring_view::npos) s = s.substr(scheme + 3);
        const auto at = s.find(L'@');
        if (at != std::wstring_view::npos) s = s.substr(at + 1);
        while (!s.empty() && s.front() == L'[') { // IPv6 literal: first hex digit rules
            s.remove_prefix(1);
            break;
        }
        const auto end = s.find_first_of(L"/:?#]");
        if (end != std::wstring_view::npos) s = s.substr(0, end);
        if (search::EqualsIgnoreCaseAscii(s, L"about")) return L'\u2022';
        if (search::StartsWithIgnoreCaseAscii(s, L"www.")) s.remove_prefix(4);
        for (wchar_t c : s) {
            if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9'))
                return (wchar_t)towupper(c);
            if (c > 127) return c;
        }
        return L'\u2022';
    }

    void clearFavicons() {
        faviconOrigins_.clear();
        faviconTabs_.clear();
        pendingOriginFavicons_.clear();
        pendingTabFavicons_.clear();
    }
    void rememberOrigin(const std::wstring& origin, const ComPtr<ID2D1Bitmap>& bitmap) {
        if (faviconOrigins_.size() >= 256 && !faviconOrigins_.contains(origin))
            faviconOrigins_.erase(faviconOrigins_.begin());
        faviconOrigins_[origin]=bitmap;
    }
    bool setTabFavicon(int tabId, const std::vector<uint8_t>& bytes, const std::wstring& origin, bool cacheOrigin) {
        if (tabId < 0 || bytes.empty() || bytes.size() > 1024 * 1024) return false;
        if (!target_) { pendingTabFavicons_[tabId] = bytes; return true; }
        auto bmp = decodeFavicon(bytes);
        if (!bmp) return false;
        faviconTabs_[tabId] = bmp;
        if (cacheOrigin && !origin.empty()) rememberOrigin(origin,bmp);
        return true;
    }
    bool setOriginFavicon(const std::wstring& origin, const std::vector<uint8_t>& bytes) {
        if (origin.empty() || bytes.empty() || bytes.size() > 1024 * 1024) return false;
        if (!target_) { pendingOriginFavicons_[origin] = bytes; return true; }
        auto bmp = decodeFavicon(bytes);
        if (!bmp) return false;
        rememberOrigin(origin,bmp);
        return true;
    }
    bool hasTabFavicon(int tabId) const { return faviconTabs_.count(tabId) || pendingTabFavicons_.count(tabId); }
    bool hasOriginFavicon(const std::wstring& origin) const {
        return faviconOrigins_.count(origin) || pendingOriginFavicons_.count(origin);
    }
    ID2D1Bitmap* faviconForTab(const TabView& t) const {
        auto it = faviconTabs_.find(t.id);
        if (it != faviconTabs_.end()) return it->second.Get();
        if (!t.origin.empty()) {
            auto io = faviconOrigins_.find(t.origin);
            if (io != faviconOrigins_.end()) return io->second.Get();
        }
        return nullptr;
    }
    ID2D1Bitmap* faviconForUrl(std::wstring_view url) const {
        const auto origin = search::perm_detail::NormalizeOrigin(url);
        if (origin.empty()) return nullptr;
        auto io = faviconOrigins_.find(origin);
        return io == faviconOrigins_.end() ? nullptr : io->second.Get();
    }
    void pruneFavicons(const ChromeState& st) {
        if (faviconTabs_.empty()) return;
        for (auto it = faviconTabs_.begin(); it != faviconTabs_.end();) {
            bool alive = false;
            for (const auto& t : st.tabs) if (t.id == it->first) { alive = true; break; }
            if (alive) ++it; else it = faviconTabs_.erase(it);
        }
    }

    bool ensureTarget() {
        if (!hwnd_ || IsIconic(hwnd_)) return false;
        if (target_) return true;
        if (!ensureFactories()) return false;
        RECT rc{};
        if (!GetClientRect(hwnd_, &rc) || rc.right <= 0 || rc.bottom <= 0) return false;
        D2D1_SIZE_U sz = D2D1::SizeU((UINT32)rc.right, (UINT32)rc.bottom);
        auto props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
            96.0f, 96.0f);
        auto hwndProps = D2D1::HwndRenderTargetProperties(hwnd_, sz);
        if (FAILED(d2dFactory_->CreateHwndRenderTarget(props, hwndProps, target_.GetAddressOf())))
            return false;
        target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
        UINT dpi = GetDpiForWindow(hwnd_);
        if (dpi > 0) target_->SetDpi((float)dpi, (float)dpi);
        if (FAILED(target_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), brush_.GetAddressOf()))) {
            discardTarget();
            return false;
        }
        gradCacheValid_ = false;
        for (auto& [id, bytes] : pendingTabFavicons_) {
            if (auto bmp = decodeFavicon(bytes)) faviconTabs_[id] = bmp;
        }
        pendingTabFavicons_.clear();
        for (auto& [origin, bytes] : pendingOriginFavicons_) {
            if (auto bmp = decodeFavicon(bytes)) rememberOrigin(origin,bmp);
        }
        pendingOriginFavicons_.clear();
        return true;
    }

    // ------------------------------------------------------------------ Animation & Pacing API
    static bool osReducedMotion() noexcept {
        BOOL anim = TRUE;
        if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &anim, 0))
            return anim == FALSE;
        return false;
    }

    uint32_t recommendedFrameIntervalMs() const noexcept {
        DWORD hz = 60;
        if (hwnd_) {
            HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
            MONITORINFOEXW mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(mon, &mi)) {
                DEVMODEW dm{};
                dm.dmSize = sizeof(dm);
                if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency >= 30)
                    hz = dm.dmDisplayFrequency;
            }
        }
        return (uint32_t)std::clamp((int)std::lround(1000.0 / (double)hz), 4, 16);
    }

    // Returns true if another animation frame is needed; false => host MUST KillTimer immediately!
    bool needsMoreFrames() const noexcept {
        return animNeedsMore_;
    }

    // Advance all interruptible ease-out transitions. Safe to call from animation timer or render().
    bool tickAnimation(uint64_t nowMs, const search::Preferences& prefs, ChromeState& st) { // non-const: eases scrollY
        if (lastAnimTickMs_ == 0) {
            lastAnimTickMs_ = nowMs;
            syncInstant(prefs, st);
            animNeedsMore_ = hasContinuousAnimation(st);
            return animNeedsMore_;
        }
        float dtSec = (float)(nowMs >= lastAnimTickMs_ ? (nowMs - lastAnimTickMs_) : 0) * 0.001f;
        dtSec = std::clamp(dtSec, 0.0f, 0.05f); // prevent jump after sleep/debugger pause
        lastAnimTickMs_ = nowMs;

        const bool instant = !st.animationsEnabled || st.reduceMotion || osReducedMotion();
        bool moving = false;

        // Bookmark / download confirmation pulses
        if (st.bookmarkPulseTrigger != lastBookmarkPulse_) {
            lastBookmarkPulse_ = st.bookmarkPulseTrigger;
            if (!instant) bookmarkPulse_ = 1.0f;
        }
        if (st.downloadPulseTrigger != lastDownloadPulse_) {
            lastDownloadPulse_ = st.downloadPulseTrigger;
            if (!instant) downloadPulse_ = 1.0f;
        }
        moving |= search_ui::motion::approach(bookmarkPulse_, 0.0f, dtSec, search_ui::motion::kPanelMs, instant, 0.01f);
        moving |= search_ui::motion::approach(downloadPulse_, 0.0f, dtSec, search_ui::motion::kPanelMs, instant, 0.01f);

        // Sidebar fold glide (0 = open, 1 = folded)
        const float foldTarget = (prefs.sidebar && prefs.sidebarFolded) ? 1.0f : 0.0f;
        moving |= search_ui::motion::approach(foldProgress_, foldTarget, dtSec, search_ui::motion::kPanelMs, instant);

        // Address pill focus highlight, dropdowns, find bar, quick switcher
        moving |= search_ui::motion::approach(addrFocus_, st.addrEditing ? 1.0f : 0.0f, dtSec, search_ui::motion::kMicroMs, instant);
        moving |= search_ui::motion::approach(suggestOpen_, (st.showSuggestions && !st.suggestions.empty()) ? 1.0f : 0.0f,
                                              dtSec, search_ui::motion::kMicroMs, instant);
        moving |= search_ui::motion::approach(quickOpen_, st.showQuick ? 1.0f : 0.0f, dtSec, search_ui::motion::kMicroMs, instant);
        moving |= search_ui::motion::approach(popupOpen_, (st.showPopup && !st.popupItems.empty()) ? 1.0f : 0.0f,
                                              dtSec, 120.0f, instant);
        moving |= search_ui::motion::approach(findOpen_, st.findVisible ? 1.0f : 0.0f, dtSec, search_ui::motion::kPanelMs, instant);

        // Scrollbar hover highlight fade
        moving |= search_ui::motion::approach(scrollBarHover_, st.scrollBarHovered ? 1.0f : 0.0f,
                                              dtSec, search_ui::motion::kHoverMs, instant);

        // Press feedback darkening
        moving |= search_ui::motion::approach(pressFactor_, st.pressed ? 1.0f : 0.0f, dtSec, 85.0f, instant);

        // Toast slide & fade
        if (!st.statusToast.empty()) {
            displayToast_ = st.statusToast;
            moving |= search_ui::motion::approach(toastAlpha_, 1.0f, dtSec, search_ui::motion::kPanelMs, instant);
        } else {
            moving |= search_ui::motion::approach(toastAlpha_, 0.0f, dtSec, search_ui::motion::kMicroMs, instant);
            if (toastAlpha_ <= 0.005f) displayToast_.clear();
        }

        // Top-of-page 2px loading progress bar
        if (st.activeLoading) {
            float targetP = (st.loadingProgress > 0.01f) ? std::clamp(st.loadingProgress, 0.08f, 0.98f) : 0.86f;
            float speedMs = (st.loadingProgress > 0.01f) ? 180.0f : 2600.0f;
            if (!instant && loadProgress_ < 0.05f) loadProgress_ = 0.08f;
            moving |= search_ui::motion::approach(loadProgress_, targetP, dtSec, speedMs, instant, 0.004f);
            moving |= search_ui::motion::approach(loadBarAlpha_, 1.0f, dtSec, 110.0f, instant);
            moving = true;
        } else if (loadBarAlpha_ > 0.004f) {
            if (loadProgress_ < 1.0f && !instant) {
                moving |= search_ui::motion::approach(loadProgress_, 1.0f, dtSec, 120.0f, instant, 0.01f);
                moving = true;
            } else {
                moving |= search_ui::motion::approach(loadBarAlpha_, 0.0f, dtSec, 180.0f, instant, 0.01f);
                if (loadBarAlpha_ <= 0.01f) loadProgress_ = 0.0f;
            }
        } else {
            loadProgress_ = 0.0f;
        }

        // Tab & button hover pills (fixed-size slot ring, zero heap allocations)
        for (auto& slot : hoverSlots_) {
            bool isTarget = (slot.kind == st.hoverKind && slot.index == st.hoverIndex && st.hoverKind != HitKind::None);
            float tgt = isTarget ? 1.0f : 0.0f;
            moving |= search_ui::motion::approach(slot.alpha, tgt, dtSec, search_ui::motion::kHoverMs, instant, 0.01f);
            if (!isTarget && slot.alpha <= 0.005f) {
                slot.kind = HitKind::None;
                slot.index = -1;
                slot.alpha = 0.0f;
            }
        }
        if (st.hoverKind != HitKind::None) {
            ensureHoverSlot(st.hoverKind, st.hoverIndex, instant ? 1.0f : 0.0f);
            if (!instant && hoverAlpha(st.hoverKind, st.hoverIndex) < 0.99f) moving = true;
        }

        // Group chevron animations
        for (const auto& g : st.groups) {
            uint64_t h = hashWStr(g.id);
            float tgt = g.collapsed ? 1.0f : 0.0f;
            GroupAnimSlot* s = findOrAllocGroupSlot(h, tgt);
            moving |= search_ui::motion::approach(s->collapsed, tgt, dtSec, search_ui::motion::kMicroMs, instant, 0.01f);
        }

        // Mic: SAPI sends no audio-level events in silence, so pulse a baseline
        // level while listening and let real levels ride on top of it.
        if (st.listening) {
            const float pulse = st.reduceMotion ? 0.25f : 0.22f + 0.13f * std::sin((float)nowMs * 0.008f);
            voiceLevel_ = (std::max)(st.voiceLevel, pulse);
            if (!instant) moving = true;
        } else {
            voiceLevel_ = 0.0f;
        }

        // Spinner angle & downloads arc only rotate while active
        bool anySpinner = hasContinuousAnimation(st);
        if (anySpinner && !instant) {
            spinnerAngle_ += dtSec * 420.0f;
            if (spinnerAngle_ >= 360.0f) spinnerAngle_ -= 360.0f;
            moving = true;
        }

        // Active tab pill slide (snaps cleanly on instant/first render or tab count changes)
        if (activePillInit_) {
            moving |= search_ui::motion::approach(activePillX_, activePillTargetX_, dtSec, search_ui::motion::kTabSlideMs, instant, 0.35f);
            moving |= search_ui::motion::approach(activePillY_, activePillTargetY_, dtSec, search_ui::motion::kTabSlideMs, instant, 0.35f);
            moving |= search_ui::motion::approach(activePillW_, activePillTargetW_, dtSec, search_ui::motion::kTabSlideMs, instant, 0.35f);
        }

        // Tooltip hover delay tracking
        if (st.showNativeTooltip && st.hoverKind != HitKind::None && !st.pressed && !st.addrEditing && !st.showQuick && !st.showPopup) {
            if (st.hoverKind != tipKind_ || st.hoverIndex != tipIndex_) {
                tipKind_ = st.hoverKind;
                tipIndex_ = st.hoverIndex;
                tipStartMs_ = nowMs;
                tipVisible_ = false;
            }
            if (!tipVisible_ && !pendingTooltip_.empty()) {
                if ((float)(nowMs - tipStartMs_) >= search_ui::motion::kTooltipDelayMs) {
                    tipVisible_ = true;
                    moving |= search_ui::motion::approach(tipAlpha_, 1.0f, dtSec, 110.0f, instant);
                } else {
                    moving = true; // wait for delay timer to elapse
                }
            } else if (tipVisible_) {
                moving |= search_ui::motion::approach(tipAlpha_, 1.0f, dtSec, 110.0f, instant);
            }
        } else {
            tipKind_ = HitKind::None;
            tipIndex_ = -1;
            tipVisible_ = false;
            moving |= search_ui::motion::approach(tipAlpha_, 0.0f, dtSec, 90.0f, instant);
        }

        // Smooth mouse-wheel scrolling: ease scrollY toward the wheel target
        // while the wheel is the last input; resync to programmatic scrolls
        // (keyboard navigation, thumb drags) once the wheel goes idle.
        if (instant || st.reduceMotion) {
            st.scrollTargetY = (float)st.scrollY;
        } else if (nowMs - st.scrollWheelTickMs > 600) {
            st.scrollTargetY = (float)st.scrollY;
        } else {
            float before = (float)st.scrollY;
            float cur = before;
            search_ui::motion::approach(cur, st.scrollTargetY, dtSec, 90.0f, false, 0.5f);
            st.scrollY = (int)std::lround(cur);
            if (std::fabs(cur - st.scrollTargetY) < 1.0f) {
                st.scrollY = (int)std::lround(st.scrollTargetY);
                st.scrollTargetY = (float)st.scrollY;
            }
            moving |= (st.scrollY != (int)before);
        }

        animNeedsMore_ = moving || anySpinner;
        return animNeedsMore_;
    }

    // Current animated sidebar width factor (1.0 open -> 0.0 folded) for smooth fold slide.
    float animatedFoldOpenFactor() const noexcept { return 1.0f - foldProgress_; }

    // ------------------------------------------------------------------ Layout & Auto-Scroll (BUG-35)
    // Pure layout calculation — safe to invoke before WM_PAINT so addrEditRect/findEditRect never go stale.
    LayoutMetrics computeLayout(float dipW, float dipH, const search::Preferences& prefs, const ChromeState& st) const {
        LayoutMetrics m{};
        m.client = D2D1::RectF(0, 0, dipW, dipH);
        auto placeHome = [&]() {
            const auto pane = m.primaryWebRect;
            const float width = pane.right - pane.left;
            const float height = pane.bottom - pane.top;
            if (!st.activeIsBlank || width < 140 || height < 100) return;
            const float cx = (pane.left + pane.right) * 0.5f;
            const float cy = pane.top + height * 0.44f;
            const float half = (std::min)(260.0f, (width - (width > 300 ? 64.0f : 16.0f)) * 0.5f);
            m.homeBox = D2D1::RectF(cx-half, cy-24, cx+half, cy+24);
            m.voiceButton = D2D1::RectF(cx+half-41, cy-16, cx+half-9, cy+16);
            m.homeEdit = D2D1::RectF(cx-half+38, cy-9, m.voiceButton.left-6, cy+10);
        };
        if (st.fullscreen) {
            m.stageRect = m.client;
            m.primaryWebRect = m.client;
            placeHome();
            return m;
        }
        const bool animatingFold = (foldProgress_ > 0.002f && foldProgress_ < 0.998f);
        m.showSide = prefs.sidebar && (!prefs.sidebarFolded || animatingFold);
        m.sideRight = prefs.sidebarPosition == L"right";
        m.cards = prefs.layoutCards;
        const float gap = m.cards ? search_ui::kCardGap : 0.0f;
        const float baseSideW = (std::min)((float)std::clamp(prefs.columnWidth,
            (int)search_ui::kSideWidthMin, (int)search_ui::kSideWidthMax),
            (std::max)(search_ui::kSideWidthMin, dipW - 230.0f));
        const float sideW = m.showSide ? baseSideW * (1.0f - foldProgress_) : 0.0f;

        if (m.showSide) {
            if (m.sideRight) {
                m.sideRect = D2D1::RectF(dipW - sideW, 0, dipW, dipH);
                m.sideResizeRect = D2D1::RectF(dipW - sideW - 4, 0, dipW - sideW + 4, dipH);
                m.stageRect = D2D1::RectF(gap, gap, (std::max)(gap + 1.0f, dipW - sideW - gap), (std::max)(gap + 1.0f, dipH - gap));
            } else {
                m.sideRect = D2D1::RectF(0, 0, sideW, dipH);
                m.sideResizeRect = D2D1::RectF(sideW - 4, 0, sideW + 4, dipH);
                m.stageRect = D2D1::RectF(sideW + gap, gap, (std::max)(sideW + gap + 1.0f, dipW - gap), (std::max)(gap + 1.0f, dipH - gap));
            }
            const float pad = search_ui::kSidePadding;
            const float rowH = prefs.sidebarRoomy ? search_ui::kRowHeightRoomy : search_ui::kRowHeight;
            m.addrPillRect = D2D1::RectF(m.sideRect.left + pad, search_ui::kStripHeight,
                                         (std::max)(m.sideRect.left + pad + 1.0f, m.sideRect.right - pad),
                                         search_ui::kStripHeight + rowH);
            float trailReserve = (!st.activeIsBlank && !st.activeInternal && !st.addrEditing) ? 48.0f : 26.0f;
            float leadReserve = (st.activeInsecure && !st.addrEditing) ? 26.0f : 10.0f;
            m.addrEditRect = D2D1::RectF(m.addrPillRect.left + leadReserve, m.addrPillRect.top + 4.0f,
                                         (std::max)(m.addrPillRect.left + leadReserve + 1.0f, m.addrPillRect.right - trailReserve),
                                         m.addrPillRect.bottom - 4.0f);
            // Frameless: caption buttons live in a draggable strip above the stage.
            m.stageRect.top += search_ui::kCaptionStripHeight;
        } else {
            const float stripH = prefs.compactStrip ? search_ui::kCompactStripHeight : search_ui::kTopStripHeight;
            m.topStripRect = D2D1::RectF(0, 0, dipW, stripH);
            m.stageRect = D2D1::RectF(gap, stripH, (std::max)(gap + 1.0f, dipW - gap), (std::max)(stripH + 1.0f, dipH - gap));
            float cy = stripH * 0.5f;
            float x = 10.0f + 34.0f + 56.0f;
            float aw = (std::min)(280.0f, (std::max)(140.0f, dipW * 0.24f));
            m.addrPillRect = D2D1::RectF(x, cy - 13.0f, x + aw, cy + 13.0f);
            float trailReserve = (!st.activeIsBlank && !st.activeInternal && !st.addrEditing) ? 46.0f : 26.0f;
            m.addrEditRect = D2D1::RectF(m.addrPillRect.left + 10.0f, m.addrPillRect.top + 4.0f,
                                         (std::max)(m.addrPillRect.left + 11.0f, m.addrPillRect.right - trailReserve),
                                         m.addrPillRect.bottom - 4.0f);
        }

        if (prefs.bookmarksBar) {
            if (m.showSide) {
                // Sidebar: the bookmarks bar shares the 32 DIP caption row above
                // the stage (caption buttons own its right end) instead of
                // floating as a second strip between the tabs and the page.
                m.bmBarRect = D2D1::RectF(m.stageRect.left, 0.0f,
                                          m.stageRect.right - search_ui::kCaptionReserveWidth,
                                          search_ui::kCaptionStripHeight);
                // The page card extends up to meet the bar row (no dead gap strip).
                m.stageRect.top -= gap;
            } else {
                float bh = 28.0f;
                m.bmBarRect = D2D1::RectF(m.stageRect.left, m.stageRect.top, m.stageRect.right, m.stageRect.top + bh);
                m.stageRect.top += bh + (m.cards ? 2.0f : 0.0f);
            }
        }

        D2D1_RECT_F inner = m.stageRect;
        if (m.cards) {
            inner.left += 1.0f; inner.top += 1.0f; inner.right -= 1.0f; inner.bottom -= 1.0f;
        }
        if (st.permPrompt.visible) {
            inner.top += 42.0f;
        }
        if (st.findVisible) {
            float fh = search_ui::kFindBarHeight;
            float fw = (std::min)(390.0f, (std::max)(180.0f, inner.right - inner.left - 16.0f));
            m.findBarRect = D2D1::RectF(inner.right - fw - 10.0f, inner.top + 8.0f, inner.right - 10.0f, inner.top + 8.0f + fh);
            m.findEditRect = D2D1::RectF(m.findBarRect.left + 12.0f, m.findBarRect.top + 7.0f,
                                         (std::max)(m.findBarRect.left + 20.0f, m.findBarRect.right - 156.0f),
                                         m.findBarRect.bottom - 7.0f);
        }

        if (st.splitActive && (inner.right - inner.left) >= 520.0f) {
            float avail = inner.right - inner.left - search_ui::kSplitDivider;
            float leftW = std::clamp(avail * st.splitRatio, 220.0f, avail - 220.0f);
            m.primaryWebRect = D2D1::RectF(inner.left, inner.top, inner.left + leftW, inner.bottom);
            m.splitDividerRect = D2D1::RectF(inner.left + leftW, inner.top, inner.left + leftW + search_ui::kSplitDivider, inner.bottom);
            m.secondaryWebRect = D2D1::RectF(m.splitDividerRect.right, inner.top, inner.right, inner.bottom);
        } else {
            m.primaryWebRect = inner;
        }
        placeHome();
        return m;
    }

    // Scrolls st.scrollY just enough so tabIndex (in st.tabs) is cleanly visible inside the sidebar rail (BUG-35).
    void ensureTabVisible(int tabIndex, float rowH, ChromeState& st) const {
        if (tabIndex < 0 || tabIndex >= (int)st.tabs.size()) return;
        if (st.tabs[tabIndex].pinned) return; // pinned grid stays above scroll container
        float viewH = layout_.tabScrollRect.bottom - layout_.tabScrollRect.top;
        if (viewH <= 1.0f) {
            // Estimate from client/window rect if called before first render()
            RECT rc{};
            if (hwnd_ && GetClientRect(hwnd_, &rc) && rc.bottom > 0) {
                UINT dpi = GetDpiForWindow(hwnd_);
                float scale = dpi > 0 ? (float)dpi / 96.0f : 1.0f;
                viewH = (std::max)(120.0f, ((float)rc.bottom / scale) - 180.0f);
            } else {
                viewH = 500.0f;
            }
        }
        const float step = rowH + search_ui::kRowGap;
        const auto& rows = sidebarRows(st, step);
        const auto row = rows.tabRows[tabIndex];
        const float targetTop = row < 0 ? -1.0f : rows.offsets[row];
        const float targetBottom = targetTop + rowH;
        const float totalH = rows.offsets.back() + step + 4.0f;
        st.maxScrollY = (int)(std::max)(0.0f, totalH - viewH);
        if (targetTop >= 0.0f) {
            constexpr float kPad = 8.0f;
            if (targetTop - kPad < (float)st.scrollY)
                st.scrollY = (int)(std::max)(0.0f, targetTop - kPad);
            else if (targetBottom + kPad > (float)st.scrollY + viewH)
                st.scrollY = (int)(targetBottom + kPad - viewH);
        }
        st.scrollY = std::clamp(st.scrollY, 0, st.maxScrollY);
    }

    // Convenience overload using Preferences row height.
    void ensureTabVisible(int tabIndex, const search::Preferences& prefs, ChromeState& st) const {
        float rowH = prefs.sidebarRoomy ? search_ui::kRowHeightRoomy : search_ui::kRowHeight;
        ensureTabVisible(tabIndex, rowH, st);
    }

    const std::vector<HitRect>& hits() const noexcept { return hits_; }
    const LayoutMetrics& lastLayout() const noexcept { return layout_; }

    HitRect hitTest(float dipX, float dipY) const {
        for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
            const auto& r = it->rc;
            if (dipX >= r.left && dipX <= r.right && dipY >= r.top && dipY <= r.bottom)
                return *it;
        }
        return {};
    }

    void render(const search_ui::Theme& th, const search::Preferences& prefs, ChromeState& st) {
        if (!hwnd_ || IsIconic(hwnd_)) return;
        if (!ensureTarget()) return;
        D2D1_SIZE_F sz = target_->GetSize();
        if (sz.width <= 0.0f || sz.height <= 0.0f) return;

        // Tick animations cleanly using monotonic clock so hover/slide stay smooth even on repaint.
        tickAnimation(GetTickCount64(), prefs, st);

        layout_ = computeLayout(sz.width, sz.height, prefs, st);
        if (!st.activeIsBlank || st.activePrivate || prefs.homeTheme != L"image") background_.Reset();
        pruneFavicons(st);
        hits_.clear();
        pendingTooltip_.clear();
        st.hoveredTooltip.clear();
        st.hasBookmarkOverflow = false;
        st.visibleBookmarks = 0;

        target_->BeginDraw();
        target_->Clear(th.frame.d2d());

        if (!st.fullscreen) {
            if (layout_.showSide) drawSidebar(th, prefs, st);
            else drawTopStrip(th, prefs, st);
            if (prefs.bookmarksBar) drawBookmarksBar(th, st);
            drawCaptionButtons(th, st);
        }

        drawStageCard(th, prefs, st);

        // Top-of-page 2px loading progress bar inside stage card
        if (loadBarAlpha_ > 0.01f && loadProgress_ > 0.005f) {
            drawLoadingProgressBar(th, st);
        }

        // Inline non-blocking permission prompt bar
        if (st.permPrompt.visible) {
            drawPermissionPrompt(th, st);
        }

        // Renderer Crash Recovery Banner / Local Anti-Phishing Interstitial
        if (st.phishBanner.visible) {
            drawPhishBanner(th, st);
        } else if (st.crashBanner.visible) {
            drawCrashBanner(th, st);
        }

        // Find bar (smooth reveal)
        if (findOpen_ > 0.01f) {
            drawFindBar(th, st);
        }

        // Smart Address Bar Autocomplete Dropdown (floats cleanly above stage)
        if (suggestOpen_ > 0.01f && !st.suggestions.empty() && !st.fullscreen) {
            drawAutocompleteDropdown(th, prefs, st);
        }

        // Live-Filter Quick Switcher (Ctrl+K)
        if (quickOpen_ > 0.01f) {
            drawQuickSwitcher(th, st);
        }

        // Custom themed Direct2D Floating Popup Menu (replaces white Win32 TrackPopupMenu)
        if (popupOpen_ > 0.01f && !st.popupItems.empty()) {
            drawPopupMenu(th, st);
        } else {
            st.popupRect = {};
        }

        // Delayed minimal tooltip
        if (tipAlpha_ > 0.01f && !pendingTooltip_.empty() && !st.showPopup) {
            drawTooltip(th, pendingTooltip_, tipAnchor_);
        }

        HRESULT hr = target_->EndDraw();
        if (hr == D2DERR_RECREATE_TARGET) {
            discardTarget();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }

private:
    struct HoverSlot { HitKind kind = HitKind::None; int index = -1; float alpha = 0.0f; };
    struct GroupAnimSlot { uint64_t hash = 0; float collapsed = 0.0f; bool used = false; };
    struct WidthCacheEntry { uint64_t hash = 0; float width = 0.0f; IDWriteTextFormat* fmt = nullptr; };
    struct SidebarEntry {
        bool isGroup = false;
        int groupIdx = -1;
        int tabIdx = -1;
        int groupColour = 0;
        bool inGroup = false;
        bool groupLast = false;
    };

    struct RowCache {
        uint64_t revision = 0;
        float step = 0;
        int active = -1;
        int normalCount = 0;
        std::vector<SidebarEntry> entries;
        std::vector<float> offsets;
        std::vector<int> pins;
        std::vector<int> tabRows;
    };
    mutable RowCache rows_;
    HWND hwnd_ = nullptr;
    ComPtr<ID2D1Factory> d2dFactory_;
    ComPtr<IDWriteFactory> dwriteFactory_;
    ComPtr<ID2D1HwndRenderTarget> target_;
    std::filesystem::path backgroundPath_;
    ComPtr<ID2D1BitmapBrush> background_;
    bool backgroundFailed_ = false;
    ComPtr<IWICImagingFactory> wicFactory_;
    std::map<int, ComPtr<ID2D1Bitmap>> faviconTabs_;
    std::map<std::wstring, ComPtr<ID2D1Bitmap>> faviconOrigins_;
    std::map<int, std::vector<uint8_t>> pendingTabFavicons_;
    std::map<std::wstring, std::vector<uint8_t>> pendingOriginFavicons_;
    float voiceLevel_ = 0.0f; // smoothed mic level; pulses while listening before first level event
    ComPtr<ID2D1SolidColorBrush> brush_;
    ComPtr<ID2D1LinearGradientBrush> gradBrush_;
    std::wstring gradThemeCache_;
    D2D1_RECT_F gradRectCache_{};
    bool gradCacheValid_ = false;

    // Non-mutating cached text formats (leading/center/trailing)
    ComPtr<IDWriteTextFormat> fontTitle_, fontTitleCenter_;
    ComPtr<IDWriteTextFormat> fontSmall_, fontSmallCenter_, fontSmallRight_;
    ComPtr<IDWriteTextFormat> fontMicro_, fontHero_, fontMono_;

    // Cached reusable vector geometries (zero per-frame path allocation)
    ComPtr<ID2D1PathGeometry> geoReload_, geoBookmark_, geoBookmarkFill_, geoWarning_, geoShield_, geoFolder_;

    std::vector<HitRect> hits_;
    LayoutMetrics layout_{};

    // Animation state
    uint64_t lastAnimTickMs_ = 0;
    bool animNeedsMore_ = false;
    float foldProgress_ = 0.0f;
    float addrFocus_ = 0.0f;
    float suggestOpen_ = 0.0f;
    float quickOpen_ = 0.0f;
    float popupOpen_ = 0.0f;
    float findOpen_ = 0.0f;
    float scrollBarHover_ = 0.0f;
    float pressFactor_ = 0.0f;
    float toastAlpha_ = 0.0f;
    std::wstring displayToast_;
    float loadProgress_ = 0.0f;
    float loadBarAlpha_ = 0.0f;
    float spinnerAngle_ = 0.0f;
    float bookmarkPulse_ = 0.0f;
    float downloadPulse_ = 0.0f;
    int lastBookmarkPulse_ = 0;
    int lastDownloadPulse_ = 0;
    bool activePillInit_ = false;
    float activePillX_ = 0.0f, activePillY_ = 0.0f, activePillW_ = 0.0f;
    float activePillTargetX_ = 0.0f, activePillTargetY_ = 0.0f, activePillTargetW_ = 0.0f;
    bool lastSideMode_ = true;
    int lastTabCount_ = -1;
    int lastScrollY_ = 0;
    std::array<HoverSlot, 24> hoverSlots_{};
    std::array<GroupAnimSlot, 24> groupSlots_{};
    mutable std::array<WidthCacheEntry, 64> widthCache_{};
    mutable size_t widthCacheCursor_ = 0;

    // Tooltip state
    HitKind tipKind_ = HitKind::None;
    int tipIndex_ = -1;
    uint64_t tipStartMs_ = 0;
    bool tipVisible_ = false;
    float tipAlpha_ = 0.0f;
    std::wstring pendingTooltip_;
    D2D1_RECT_F tipAnchor_{};

    static uint64_t hashWStr(const std::wstring& s) noexcept {
        uint64_t h = 14695981039346656037ULL;
        for (wchar_t ch : s) {
            h ^= (uint64_t)(uint16_t)ch;
            h *= 1099511628211ULL;
        }
        return h;
    }

    ComPtr<ID2D1Bitmap> decodeFavicon(const std::vector<uint8_t>& bytes) {
        if (!target_ || bytes.empty()) return nullptr;
        if (!wicFactory_) {
            if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                        IID_PPV_ARGS(&wicFactory_)))) return nullptr;
        }
        ComPtr<IWICStream> stream;
        if (FAILED(wicFactory_->CreateStream(&stream)) ||
            FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), (DWORD)bytes.size()))) return nullptr;
        ComPtr<IWICBitmapDecoder> decoder;
        if (FAILED(wicFactory_->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder))) return nullptr;
        ComPtr<IWICBitmapFrameDecode> frame;
        if (FAILED(decoder->GetFrame(0, &frame)) || !frame) return nullptr;
        ComPtr<IWICFormatConverter> converter;
        if (FAILED(wicFactory_->CreateFormatConverter(&converter)) ||
            FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                         nullptr, 0.0, WICBitmapPaletteTypeCustom))) return nullptr;
        ComPtr<IWICBitmapSource> source = converter;
        UINT w = 0, h = 0;
        if (SUCCEEDED(converter->GetSize(&w, &h)) && (w > 64 || h > 64) && w && h) {
            const float scale = 64.0f / (float)(w > h ? w : h);
            ComPtr<IWICBitmapScaler> scaler;
            if (SUCCEEDED(wicFactory_->CreateBitmapScaler(&scaler)) &&
                SUCCEEDED(scaler->Initialize(converter.Get(), (UINT)(w * scale + 0.5f), (UINT)(h * scale + 0.5f),
                                             WICBitmapInterpolationModeFant)) && scaler) source = scaler;
        }
        ComPtr<ID2D1Bitmap> bmp;
        if (FAILED(target_->CreateBitmapFromWicBitmap(source.Get(), &bmp)) || !bmp) return nullptr;
        return bmp;
    }

    bool drawFaviconBitmap(ID2D1Bitmap* bmp, D2D1_RECT_F rc) {
        if (!bmp || !target_ || rc.right <= rc.left || rc.bottom <= rc.top) return false;
        target_->DrawBitmap(bmp, rc, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        return true;
    }
    bool drawTabFavicon(const TabView& t, D2D1_RECT_F rc) { return drawFaviconBitmap(faviconForTab(t), rc); }
    bool drawUrlFavicon(std::wstring_view url, D2D1_RECT_F rc) { return drawFaviconBitmap(faviconForUrl(url), rc); }

    static bool hasContinuousAnimation(const ChromeState& st) noexcept {
        return st.activeLoading || st.downloads.activeCount > 0 || st.anyTabLoading || st.listening;
    }

    void syncInstant(const search::Preferences& prefs, const ChromeState& st) {
        foldProgress_ = (prefs.sidebar && prefs.sidebarFolded) ? 1.0f : 0.0f;
        addrFocus_ = st.addrEditing ? 1.0f : 0.0f;
        suggestOpen_ = (st.showSuggestions && !st.suggestions.empty()) ? 1.0f : 0.0f;
        quickOpen_ = st.showQuick ? 1.0f : 0.0f;
        popupOpen_ = (st.showPopup && !st.popupItems.empty()) ? 1.0f : 0.0f;
        findOpen_ = st.findVisible ? 1.0f : 0.0f;
        toastAlpha_ = st.statusToast.empty() ? 0.0f : 1.0f;
        displayToast_ = st.statusToast;
        lastBookmarkPulse_ = st.bookmarkPulseTrigger;
        lastDownloadPulse_ = st.downloadPulseTrigger;
    }

    float hoverAlpha(HitKind k, int idx) const noexcept {
        for (const auto& s : hoverSlots_)
            if (s.kind == k && s.index == idx) return s.alpha;
        return 0.0f;
    }

    void ensureHoverSlot(HitKind k, int idx, float initAlpha) noexcept {
        for (const auto& s : hoverSlots_)
            if (s.kind == k && s.index == idx) return;
        HoverSlot* victim = &hoverSlots_[0];
        for (auto& s : hoverSlots_) {
            if (s.kind == HitKind::None) { victim = &s; break; }
            if (s.alpha < victim->alpha) victim = &s;
        }
        victim->kind = k;
        victim->index = idx;
        victim->alpha = initAlpha;
    }

    GroupAnimSlot* findOrAllocGroupSlot(uint64_t hash, float initVal) noexcept {
        for (auto& s : groupSlots_)
            if (s.used && s.hash == hash) return &s;
        for (auto& s : groupSlots_) {
            if (!s.used) {
                s.used = true;
                s.hash = hash;
                s.collapsed = initVal;
                return &s;
            }
        }
        groupSlots_[0] = {hash, initVal, true};
        return &groupSlots_[0];
    }

    float groupCollapseFactor(const GroupView& g) const noexcept {
        uint64_t h = hashWStr(g.id);
        for (const auto& s : groupSlots_)
            if (s.used && s.hash == h) return s.collapsed;
        return g.collapsed ? 1.0f : 0.0f;
    }

    void ensureFonts() {
        auto makeFmt = [&](float size, DWRITE_FONT_WEIGHT weight, ComPtr<IDWriteTextFormat>& out,
                           DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING,
                           const wchar_t* preferred = L"Segoe UI Variable") {
            HRESULT hr = dwriteFactory_->CreateTextFormat(
                preferred, nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                size, L"en-US", out.GetAddressOf());
            if (FAILED(hr)) {
                dwriteFactory_->CreateTextFormat(
                    L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                    size, L"en-US", out.GetAddressOf());
            }
            if (out) {
                out->SetTextAlignment(align);
                out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
                ComPtr<IDWriteInlineObject> ell;
                dwriteFactory_->CreateEllipsisTrimmingSign(out.Get(), ell.GetAddressOf());
                out->SetTrimming(&trim, ell.Get());
            }
        };
        makeFmt(search_ui::kTitleFontSize, DWRITE_FONT_WEIGHT_NORMAL, fontTitle_, DWRITE_TEXT_ALIGNMENT_LEADING);
        makeFmt(search_ui::kTitleFontSize, DWRITE_FONT_WEIGHT_NORMAL, fontTitleCenter_, DWRITE_TEXT_ALIGNMENT_CENTER);
        makeFmt(search_ui::kSmallFontSize, DWRITE_FONT_WEIGHT_NORMAL, fontSmall_, DWRITE_TEXT_ALIGNMENT_LEADING);
        makeFmt(search_ui::kSmallFontSize, DWRITE_FONT_WEIGHT_NORMAL, fontSmallCenter_, DWRITE_TEXT_ALIGNMENT_CENTER);
        makeFmt(search_ui::kSmallFontSize, DWRITE_FONT_WEIGHT_NORMAL, fontSmallRight_, DWRITE_TEXT_ALIGNMENT_TRAILING);
        makeFmt(search_ui::kMicroFontSize, DWRITE_FONT_WEIGHT_MEDIUM, fontMicro_, DWRITE_TEXT_ALIGNMENT_CENTER);
        makeFmt(22.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, fontHero_, DWRITE_TEXT_ALIGNMENT_CENTER);
        makeFmt(11.5f, DWRITE_FONT_WEIGHT_NORMAL, fontMono_, DWRITE_TEXT_ALIGNMENT_LEADING, L"Cascadia Code");
    }

    // Build reusable unit-scale geometries centered around (0,0) once.
    void ensureGeometries() {
        if (!d2dFactory_ || geoBookmark_) return;
        // Bookmark outline & fill
        if (SUCCEEDED(d2dFactory_->CreatePathGeometry(geoBookmark_.GetAddressOf()))) {
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(geoBookmark_->Open(sink.GetAddressOf()))) {
                sink->BeginFigure(D2D1::Point2F(-3.8f, -5.2f), D2D1_FIGURE_BEGIN_FILLED);
                sink->AddLine(D2D1::Point2F(3.8f, -5.2f));
                sink->AddLine(D2D1::Point2F(3.8f, 5.2f));
                sink->AddLine(D2D1::Point2F(0.0f, 2.2f));
                sink->AddLine(D2D1::Point2F(-3.8f, 5.2f));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
            }
        }
        geoBookmarkFill_ = geoBookmark_;
        // Reload arc
        if (SUCCEEDED(d2dFactory_->CreatePathGeometry(geoReload_.GetAddressOf()))) {
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(geoReload_->Open(sink.GetAddressOf()))) {
                sink->BeginFigure(D2D1::Point2F(4.2f, -2.4f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddArc(D2D1::ArcSegment(
                    D2D1::Point2F(4.8f, 0.6f), D2D1::SizeF(4.8f, 4.8f), 0.0f,
                    D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
            }
        }
        // Warning triangle
        if (SUCCEEDED(d2dFactory_->CreatePathGeometry(geoWarning_.GetAddressOf()))) {
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(geoWarning_->Open(sink.GetAddressOf()))) {
                sink->BeginFigure(D2D1::Point2F(0.0f, -5.6f), D2D1_FIGURE_BEGIN_FILLED);
                sink->AddLine(D2D1::Point2F(5.8f, 4.8f));
                sink->AddLine(D2D1::Point2F(-5.8f, 4.8f));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
            }
        }
        // Shield
        if (SUCCEEDED(d2dFactory_->CreatePathGeometry(geoShield_.GetAddressOf()))) {
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(geoShield_->Open(sink.GetAddressOf()))) {
                sink->BeginFigure(D2D1::Point2F(0.0f, -5.6f), D2D1_FIGURE_BEGIN_FILLED);
                sink->AddLine(D2D1::Point2F(4.8f, -3.5f));
                sink->AddLine(D2D1::Point2F(4.4f, 1.4f));
                sink->AddLine(D2D1::Point2F(0.0f, 5.6f));
                sink->AddLine(D2D1::Point2F(-4.4f, 1.4f));
                sink->AddLine(D2D1::Point2F(-4.8f, -3.5f));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
            }
        }
        // Folder
        if (SUCCEEDED(d2dFactory_->CreatePathGeometry(geoFolder_.GetAddressOf()))) {
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(geoFolder_->Open(sink.GetAddressOf()))) {
                sink->BeginFigure(D2D1::Point2F(-5.4f, -3.8f), D2D1_FIGURE_BEGIN_FILLED);
                sink->AddLine(D2D1::Point2F(-1.4f, -3.8f));
                sink->AddLine(D2D1::Point2F(-0.2f, -2.2f));
                sink->AddLine(D2D1::Point2F(5.4f, -2.2f));
                sink->AddLine(D2D1::Point2F(5.4f, 4.2f));
                sink->AddLine(D2D1::Point2F(-5.4f, 4.2f));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
            }
        }
    }

    float measureTextWidth(const std::wstring& s, IDWriteTextFormat* fmt) const {
        if (!dwriteFactory_ || !fmt || s.empty()) return 0.0f;
        uint64_t h = hashWStr(s);
        for (const auto& e : widthCache_)
            if (e.hash == h && e.fmt == fmt) return e.width;
        ComPtr<IDWriteTextLayout> layout;
        float w = (float)s.size() * 6.5f;
        if (SUCCEEDED(dwriteFactory_->CreateTextLayout(s.c_str(), (UINT32)s.size(), fmt, 1000.0f, 32.0f, layout.GetAddressOf()))) {
            DWRITE_TEXT_METRICS m{};
            if (SUCCEEDED(layout->GetMetrics(&m))) w = m.widthIncludingTrailingWhitespace;
        }
        widthCache_[widthCacheCursor_] = {h, w, fmt};
        widthCacheCursor_ = (widthCacheCursor_ + 1) % widthCache_.size();
        return w;
    }

    void fillRound(D2D1_RECT_F rc, float rad, search_ui::RGBA c, float alphaScale = 1.0f) {
        if (c.a * alphaScale <= 0.002f) return;
        brush_->SetColor(c.d2d(alphaScale));
        target_->FillRoundedRectangle(D2D1::RoundedRect(rc, rad, rad), brush_.Get());
    }
    void strokeRound(D2D1_RECT_F rc, float rad, search_ui::RGBA c, float w = 1.0f, float alphaScale = 1.0f) {
        if (c.a * alphaScale <= 0.002f) return;
        brush_->SetColor(c.d2d(alphaScale));
        target_->DrawRoundedRectangle(D2D1::RoundedRect(rc, rad, rad), brush_.Get(), w);
    }
    void drawText(const std::wstring& s, D2D1_RECT_F rc, IDWriteTextFormat* fmt, search_ui::RGBA c, float alphaScale = 1.0f) {
        if (!fmt || s.empty() || c.a * alphaScale <= 0.002f) return;
        brush_->SetColor(c.d2d(alphaScale));
        target_->DrawTextW(s.c_str(), (UINT32)s.size(), fmt, rc, brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    void line(float x1, float y1, float x2, float y2, search_ui::RGBA c, float w = 1.4f, float alphaScale = 1.0f) {
        if (c.a * alphaScale <= 0.002f) return;
        brush_->SetColor(c.d2d(alphaScale));
        target_->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), brush_.Get(), w);
    }
    void drawFocusOutline(D2D1_RECT_F rc, float rad, const search_ui::Theme& th, const ChromeState& st, HitKind k, int idx = -1) {
        if (st.keyboardFocusVisible && st.focusKind == k && st.focusIndex == idx) {
            strokeRound(D2D1::RectF(rc.left - 1.0f, rc.top - 1.0f, rc.right + 1.0f, rc.bottom + 1.0f),
                        rad + 1.0f, th.focusRing, 1.8f);
        }
    }
    bool isHover(const ChromeState& st, HitKind k, int idx = -1) const noexcept {
        return st.hoverKind == k && st.hoverIndex == idx;
    }
    void registerTooltip(const ChromeState& st, HitKind k, int idx, D2D1_RECT_F rc, const wchar_t* text) {
        if (text && text[0] && isHover(st, k, idx)) {
            pendingTooltip_ = text;
            tipAnchor_ = rc;
            const_cast<ChromeState&>(st).hoveredTooltip = text;
        }
    }

    static D2D1_RECT_F scaleRectCenter(D2D1_RECT_F rc, float s) noexcept {
        float cx = (rc.left + rc.right) * 0.5f;
        float cy = (rc.top + rc.bottom) * 0.5f;
        float hw = (rc.right - rc.left) * 0.5f * s;
        float hh = (rc.bottom - rc.top) * 0.5f * s;
        return D2D1::RectF(cx - hw, cy - hh, cx + hw, cy + hh);
    }

    void drawTransformedGeo(ID2D1PathGeometry* geo, float cx, float cy, float s, float deg,
                            search_ui::RGBA c, bool filled, float strokeW = 1.45f, float alphaScale = 1.0f) {
        if (!geo) return;
        brush_->SetColor(c.d2d(alphaScale));
        D2D1_MATRIX_3X2_F old{};
        target_->GetTransform(&old);
        target_->SetTransform(D2D1::Matrix3x2F::Scale(s, s) *
                              D2D1::Matrix3x2F::Rotation(deg) *
                              D2D1::Matrix3x2F::Translation(cx, cy) * old);
        if (filled) target_->FillGeometry(geo, brush_.Get());
        else target_->DrawGeometry(geo, brush_.Get(), strokeW / (std::max)(0.25f, s));
        target_->SetTransform(old);
    }

    void drawSpinner(float cx, float cy, float r, search_ui::RGBA c, float strokeW = 1.5f) {
        // Explicit brush color (fixes BUG-26 stale brush bug!) + smooth animated arc.
        brush_->SetColor(D2D1::ColorF(c.r, c.g, c.b, c.a * 0.20f));
        target_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), brush_.Get(), strokeW);
        D2D1_MATRIX_3X2_F old{};
        target_->GetTransform(&old);
        target_->SetTransform(D2D1::Matrix3x2F::Scale(r / 4.8f, r / 4.8f) *
                              D2D1::Matrix3x2F::Rotation(spinnerAngle_) *
                              D2D1::Matrix3x2F::Translation(cx, cy) * old);
        brush_->SetColor(c.d2d());
        target_->DrawGeometry(geoReload_.Get(), brush_.Get(), strokeW / (std::max)(0.25f, r / 4.8f));
        target_->SetTransform(old);
    }

    void drawIcon(const char* name, float cx, float cy, search_ui::RGBA c, float s = 1.0f, float rotDeg = 0.0f, float alphaScale = 1.0f) {
        if (c.a * alphaScale <= 0.002f) return;
        brush_->SetColor(c.d2d(alphaScale));
        float w = 1.45f * s;
        if (std::strcmp(name, "back") == 0) {
            line(cx + 2.5f * s, cy - 4.5f * s, cx - 2.2f * s, cy, c, w, alphaScale);
            line(cx - 2.2f * s, cy, cx + 2.5f * s, cy + 4.5f * s, c, w, alphaScale);
        } else if (std::strcmp(name, "fwd") == 0) {
            line(cx - 2.5f * s, cy - 4.5f * s, cx + 2.2f * s, cy, c, w, alphaScale);
            line(cx + 2.2f * s, cy, cx - 2.5f * s, cy + 4.5f * s, c, w, alphaScale);
        } else if (std::strcmp(name, "chevron") == 0) {
            D2D1_MATRIX_3X2_F old{};
            target_->GetTransform(&old);
            target_->SetTransform(D2D1::Matrix3x2F::Rotation(rotDeg, D2D1::Point2F(cx, cy)) * old);
            line(cx - 3.2f * s, cy - 1.5f * s, cx, cy + 1.8f * s, c, w, alphaScale);
            line(cx, cy + 1.8f * s, cx + 3.2f * s, cy - 1.5f * s, c, w, alphaScale);
            target_->SetTransform(old);
        } else if (std::strcmp(name, "reload") == 0) {
            drawTransformedGeo(geoReload_.Get(), cx, cy, s, 0.0f, c, false, w, alphaScale);
            line(cx + 4.6f * s, cy - 5.2f * s, cx + 4.4f * s, cy - 1.9f * s, c, w, alphaScale);
            line(cx + 1.2f * s, cy - 1.9f * s, cx + 4.4f * s, cy - 1.9f * s, c, w, alphaScale);
        } else if (std::strcmp(name, "close") == 0 || std::strcmp(name, "stop") == 0) {
            float d = 3.6f * s;
            line(cx - d, cy - d, cx + d, cy + d, c, w, alphaScale);
            line(cx + d, cy - d, cx - d, cy + d, c, w, alphaScale);
        } else if (std::strcmp(name, "plus") == 0) {
            float d = 4.6f * s;
            line(cx - d, cy, cx + d, cy, c, w, alphaScale);
            line(cx, cy - d, cx, cy + d, c, w, alphaScale);
        } else if (std::strcmp(name, "dots") == 0) {
            for (int i = -1; i <= 1; ++i)
                target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + i * 4.2f * s, cy), 1.25f * s, 1.25f * s), brush_.Get());
        } else if (std::strcmp(name, "sidebar") == 0) {
            auto r = D2D1::RoundedRect(D2D1::RectF(cx - 6 * s, cy - 4.8f * s, cx + 6 * s, cy + 4.8f * s), 2 * s, 2 * s);
            target_->DrawRoundedRectangle(r, brush_.Get(), w);
            line(cx - 2 * s, cy - 4.6f * s, cx - 2 * s, cy + 4.6f * s, c, w, alphaScale);
        } else if (std::strcmp(name, "sliders") == 0) {
            for (int i = -1; i <= 1; ++i) {
                float y = cy + i * 3.5f * s;
                line(cx - 5 * s, y, cx + 5 * s, y, c, 1.25f * s, alphaScale);
                float ox = (i == 0 ? 1.8f : (i < 0 ? -1.8f : 0.4f)) * s;
                target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + ox, y), 1.5f * s, 1.5f * s), brush_.Get());
            }
        } else if (std::strcmp(name, "bookmark") == 0) {
            drawTransformedGeo(geoBookmark_.Get(), cx, cy, s, 0.0f, c, false, w, alphaScale);
        } else if (std::strcmp(name, "bookmark_fill") == 0) {
            drawTransformedGeo(geoBookmarkFill_.Get(), cx, cy, s, 0.0f, c, true, w, alphaScale);
        } else if (std::strcmp(name, "clock") == 0) {
            target_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 5.2f * s, 5.2f * s), brush_.Get(), w);
            line(cx, cy - 2.9f * s, cx, cy, c, w, alphaScale);
            line(cx, cy, cx + 2.4f * s, cy + 1.4f * s, c, w, alphaScale);
        } else if (std::strcmp(name, "download") == 0) {
            line(cx, cy - 5 * s, cx, cy + 2.2f * s, c, w, alphaScale);
            line(cx - 3 * s, cy - 0.5f * s, cx, cy + 2.5f * s, c, w, alphaScale);
            line(cx + 3 * s, cy - 0.5f * s, cx, cy + 2.5f * s, c, w, alphaScale);
            line(cx - 4.8f * s, cy + 5.2f * s, cx + 4.8f * s, cy + 5.2f * s, c, w, alphaScale);
        } else if (std::strcmp(name, "key") == 0) {
            target_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 2.5f * s, cy), 2.7f * s, 2.7f * s), brush_.Get(), w);
            line(cx + 0.2f * s, cy, cx + 5.4f * s, cy, c, w, alphaScale);
            line(cx + 3.4f * s, cy, cx + 3.4f * s, cy + 2.2f * s, c, w, alphaScale);
            line(cx + 5.2f * s, cy, cx + 5.2f * s, cy + 1.7f * s, c, w, alphaScale);
        } else if (std::strcmp(name, "gear") == 0) {
            target_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 2.2f * s, 2.2f * s), brush_.Get(), w);
            target_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 4.8f * s, 4.8f * s), brush_.Get(), 1.15f * s);
            for (int i = 0; i < 8; ++i) {
                float a = i * 3.14159265f / 4.0f;
                line(cx + std::cos(a) * 4.5f * s, cy + std::sin(a) * 4.5f * s,
                     cx + std::cos(a) * 6.0f * s, cy + std::sin(a) * 6.0f * s, c, 1.3f * s, alphaScale);
            }
        } else if (std::strcmp(name, "search") == 0) {
            target_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 1.2f * s, cy - 1.2f * s), 4.2f * s, 4.2f * s), brush_.Get(), w);
            line(cx + 2.0f * s, cy + 2.0f * s, cx + 5.2f * s, cy + 5.2f * s, c, w, alphaScale);
        } else if (std::strcmp(name, "top_layout") == 0) {
            auto r = D2D1::RoundedRect(D2D1::RectF(cx - 6 * s, cy - 4.8f * s, cx + 6 * s, cy + 4.8f * s), 2 * s, 2 * s);
            target_->DrawRoundedRectangle(r, brush_.Get(), w);
            line(cx - 5.8f * s, cy - 1.4f * s, cx + 5.8f * s, cy - 1.4f * s, c, w, alphaScale);
        } else if (std::strcmp(name, "lock_open") == 0) {
            auto r = D2D1::RoundedRect(D2D1::RectF(cx - 4 * s, cy - 0.5f * s, cx + 4 * s, cy + 4.8f * s), 1.4f * s, 1.4f * s);
            target_->DrawRoundedRectangle(r, brush_.Get(), 1.25f * s);
            line(cx - 2.2f * s, cy - 0.5f * s, cx - 2.2f * s, cy - 3.0f * s, c, 1.25f * s, alphaScale);
            line(cx - 2.2f * s, cy - 3.0f * s, cx + 0.5f * s, cy - 4.2f * s, c, 1.25f * s, alphaScale);
        } else if (std::strcmp(name, "globe") == 0) {
            target_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 5.0f * s, 5.0f * s), brush_.Get(), 1.25f * s);
            target_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 2.3f * s, 5.0f * s), brush_.Get(), 1.1f * s);
            line(cx - 4.8f * s, cy, cx + 4.8f * s, cy, c, 1.1f * s, alphaScale);
        } else if (std::strcmp(name, "tab") == 0) {
            target_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 5 * s, cy - 4 * s, cx + 5 * s, cy + 4 * s), 1.5f * s, 1.5f * s), brush_.Get(), 1.25f * s);
            line(cx - 4.8f * s, cy - 1.5f * s, cx + 4.8f * s, cy - 1.5f * s, c, 1.1f * s, alphaScale);
        } else if (std::strcmp(name, "command") == 0) {
            line(cx - 4.5f * s, cy - 3.2f * s, cx - 1.2f * s, cy, c, 1.35f * s, alphaScale);
            line(cx - 1.2f * s, cy, cx - 4.5f * s, cy + 3.2f * s, c, 1.35f * s, alphaScale);
            line(cx + 0.2f * s, cy + 3.2f * s, cx + 4.5f * s, cy + 3.2f * s, c, 1.35f * s, alphaScale);
        } else if (std::strcmp(name, "audio") == 0 || std::strcmp(name, "audio_muted") == 0) {
            line(cx - 4.5f * s, cy - 1.8f * s, cx - 2.2f * s, cy - 1.8f * s, c, 1.3f * s, alphaScale);
            line(cx - 2.2f * s, cy - 1.8f * s, cx + 0.6f * s, cy - 4.2f * s, c, 1.3f * s, alphaScale);
            line(cx + 0.6f * s, cy - 4.2f * s, cx + 0.6f * s, cy + 4.2f * s, c, 1.3f * s, alphaScale);
            line(cx + 0.6f * s, cy + 4.2f * s, cx - 2.2f * s, cy + 1.8f * s, c, 1.3f * s, alphaScale);
            line(cx - 2.2f * s, cy + 1.8f * s, cx - 4.5f * s, cy + 1.8f * s, c, 1.3f * s, alphaScale);
            line(cx - 4.5f * s, cy + 1.8f * s, cx - 4.5f * s, cy - 1.8f * s, c, 1.3f * s, alphaScale);
            if (std::strcmp(name, "audio") == 0) {
                line(cx + 2.8f * s, cy - 2.2f * s, cx + 3.6f * s, cy, c, 1.25f * s, alphaScale);
                line(cx + 3.6f * s, cy, cx + 2.8f * s, cy + 2.2f * s, c, 1.25f * s, alphaScale);
            } else {
                line(cx + 2.4f * s, cy - 2.2f * s, cx + 5.2f * s, cy + 2.2f * s, c, 1.3f * s, alphaScale);
                line(cx + 5.2f * s, cy - 2.2f * s, cx + 2.4f * s, cy + 2.2f * s, c, 1.3f * s, alphaScale);
            }
        } else if (std::strcmp(name, "camera") == 0) {
            target_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 5.2f * s, cy - 3.4f * s, cx + 5.2f * s, cy + 4.2f * s), 1.5f * s, 1.5f * s), brush_.Get(), 1.25f * s);
            line(cx - 2.2f * s, cy - 3.4f * s, cx - 1.2f * s, cy - 5.0f * s, c, 1.25f * s, alphaScale);
            line(cx - 1.2f * s, cy - 5.0f * s, cx + 1.2f * s, cy - 5.0f * s, c, 1.25f * s, alphaScale);
            line(cx + 1.2f * s, cy - 5.0f * s, cx + 2.2f * s, cy - 3.4f * s, c, 1.25f * s, alphaScale);
            target_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + 0.5f * s), 1.9f * s, 1.9f * s), brush_.Get(), 1.2f * s);
        } else if (std::strcmp(name, "print") == 0) {
            target_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 4.8f * s, cy - 1.4f * s, cx + 4.8f * s, cy + 3.0f * s), 1.0f * s, 1.0f * s), brush_.Get(), 1.2f * s);
            target_->DrawRectangle(D2D1::RectF(cx - 3.0f * s, cy - 4.8f * s, cx + 3.0f * s, cy - 1.4f * s), brush_.Get(), 1.2f * s);
            target_->DrawRectangle(D2D1::RectF(cx - 2.8f * s, cy + 1.0f * s, cx + 2.8f * s, cy + 4.8f * s), brush_.Get(), 1.2f * s);
        } else if (std::strcmp(name, "warning") == 0) {
            drawTransformedGeo(geoWarning_.Get(), cx, cy, s, 0.0f, c, false, 1.4f, alphaScale);
            line(cx, cy - 2.4f * s, cx, cy + 1.1f * s, c, 1.4f * s, alphaScale);
            brush_->SetColor(c.d2d(alphaScale));
            target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + 3.0f * s), 0.75f * s, 0.75f * s), brush_.Get());
        } else if (std::strcmp(name, "shield") == 0) {
            drawTransformedGeo(geoShield_.Get(), cx, cy, s, 0.0f, c, false, 1.35f, alphaScale);
        } else if (std::strcmp(name, "folder") == 0) {
            drawTransformedGeo(geoFolder_.Get(), cx, cy, s, 0.0f, c, false, 1.25f, alphaScale);
        } else if (std::strcmp(name, "more") == 0) {
            line(cx - 3.2f * s, cy - 2.8f * s, cx - 0.5f * s, cy, c, 1.3f * s, alphaScale);
            line(cx - 0.5f * s, cy, cx - 3.2f * s, cy + 2.8f * s, c, 1.3f * s, alphaScale);
            line(cx + 0.8f * s, cy - 2.8f * s, cx + 3.5f * s, cy, c, 1.3f * s, alphaScale);
            line(cx + 3.5f * s, cy, cx + 0.8f * s, cy + 2.8f * s, c, 1.3f * s, alphaScale);
        } else if (std::strcmp(name, "check") == 0) {
            line(cx - 4.0f * s, cy + 0.2f * s, cx - 1.2f * s, cy + 3.2f * s, c, 1.6f * s, alphaScale);
            line(cx - 1.2f * s, cy + 3.2f * s, cx + 4.4f * s, cy - 3.0f * s, c, 1.6f * s, alphaScale);
        }
    }

    void drawDoor(const search_ui::Theme& th, const ChromeState& st, D2D1_RECT_F rc, HitKind kind,
                  const char* icon, bool enabled = true, int index = -1, bool active = false,
                  const wchar_t* tooltip = nullptr, float iconScale = 1.0f) {
        hits_.push_back({kind, rc, index, {}});
        bool hovered = isHover(st, kind, index);
        bool pressedHere = hovered && st.pressed && enabled;
        float hAlpha = enabled ? hoverAlpha(kind, index) : 0.0f;
        D2D1_RECT_F drawRc = pressedHere ? scaleRectCenter(rc, search_ui::motion::kPressScale) : rc;
        if (active) {
            fillRound(drawRc, 7.0f, pressedHere ? th.press : th.wash);
        } else if (hAlpha > 0.01f) {
            fillRound(drawRc, 7.0f, pressedHere ? th.press : th.hover, pressedHere ? 1.0f : hAlpha);
        }
        drawFocusOutline(drawRc, 7.0f, th, st, kind, index);
        auto ink = !enabled ? th.faint : (active || hovered ? th.ink : th.muted);
        if (kind == HitKind::AddrBookmark && bookmarkPulse_ > 0.01f) {
            iconScale *= (1.0f + 0.16f * std::sin(bookmarkPulse_ * 3.14159265f));
        }
        drawIcon(icon, (drawRc.left + drawRc.right) * 0.5f, (drawRc.top + drawRc.bottom) * 0.5f, ink,
                 pressedHere ? iconScale * 0.94f : iconScale);
        registerTooltip(st, kind, index, rc, tooltip);
    }

    void drawDownloadBadgeOverlay(const search_ui::Theme& th, const ChromeState& st, D2D1_RECT_F btnRc) {
        if (st.downloads.activeCount <= 0 && downloadPulse_ <= 0.01f) return;
        float cx = btnRc.right - 5.0f;
        float cy = btnRc.top + 5.0f;
        if (st.downloads.activeCount > 0) {
            float r = 6.2f;
            brush_->SetColor(th.frame.d2d());
            target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r + 1.0f, r + 1.0f), brush_.Get());
            brush_->SetColor(th.hairline.d2d());
            target_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), brush_.Get(), 1.5f);
            if (st.downloads.progress >= 0.0f && st.downloads.progress <= 1.0f) {
                float p = std::clamp(st.downloads.progress, 0.05f, 1.0f);
                // Minimal progress dot arc indicator inside badge + thin bottom bar under icon
                float bw = btnRc.right - btnRc.left - 6.0f;
                D2D1_RECT_F track = D2D1::RectF(btnRc.left + 3.0f, btnRc.bottom - 3.0f, btnRc.right - 3.0f, btnRc.bottom - 1.0f);
                fillRound(track, 1.0f, th.hairline);
                fillRound(D2D1::RectF(track.left, track.top, track.left + bw * p, track.bottom), 1.0f, th.safe);
            } else {
                drawSpinner(cx, cy, 4.6f, th.safe, 1.3f);
            }
            brush_->SetColor(th.safe.d2d());
            target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 4.6f, 4.6f), brush_.Get());
            wchar_t num[12]{};
            wsprintfW(num, L"%d", (std::min)(st.downloads.activeCount, 9));
            drawText(num, D2D1::RectF(cx - 5.0f, cy - 5.0f, cx + 5.0f, cy + 5.0f), fontMicro_.Get(),
                     th.dark ? search_ui::grey(0.08f) : search_ui::grey(1.0f));
        } else if (downloadPulse_ > 0.01f) {
            brush_->SetColor(th.safe.d2d(downloadPulse_));
            target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 3.4f, 3.4f), brush_.Get());
        }
    }

    void drawProfileButton(const search_ui::Theme& th, const ChromeState& st, D2D1_RECT_F rc) {
        hits_.push_back({HitKind::ProfilePill, rc, -1, {}});
        bool hov = isHover(st, HitKind::ProfilePill);
        float ha = hoverAlpha(HitKind::ProfilePill, -1);
        D2D1_RECT_F dr = (hov && st.pressed) ? scaleRectCenter(rc, search_ui::motion::kPressScale) : rc;
        if (ha > 0.01f) fillRound(dr, 7.0f, th.hover, ha);
        drawFocusOutline(dr, 7.0f, th, st, HitKind::ProfilePill);
        float cx = (dr.left + dr.right) * 0.5f;
        float cy = (dr.top + dr.bottom) * 0.5f;
        int colIdx = std::clamp(st.activeProfileColour, 0, 5);
        auto c = (colIdx == 0) ? th.muted : search_ui::kSpaceColours[colIdx];
        brush_->SetColor(c.d2d(0.20f));
        target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 8.5f, 8.5f), brush_.Get());
        brush_->SetColor(c.d2d());
        target_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 8.5f, 8.5f), brush_.Get(), 1.25f);
        std::wstring initial = st.activeProfileName.empty() ? L"P" : std::wstring(1, (wchar_t)towupper(st.activeProfileName[0]));
        drawText(initial, D2D1::RectF(cx - 8.5f, cy - 8.5f, cx + 8.5f, cy + 8.5f), fontMicro_.Get(), hov ? th.ink : c);
        registerTooltip(st, HitKind::ProfilePill, -1, rc,
                        st.activeProfileName.empty() ? L"Profile" : st.activeProfileName.c_str());
    }

    // Builds ordered visual rows for unpinned tabs, grouping contiguous/matching tabs under GroupView headings.
    std::vector<SidebarEntry> buildSidebarEntries(const ChromeState& st) const {
        std::vector<SidebarEntry> out;
        std::vector<bool> emittedGroup(st.groups.size(), false);
        std::vector<bool> emittedTab(st.tabs.size(), false);

        auto findGroupIdx = [&](const std::wstring& gid) -> int {
            if (gid.empty()) return -1;
            for (size_t gi = 0; gi < st.groups.size(); ++gi)
                if (st.groups[gi].id == gid) return (int)gi;
            return -1;
        };

        for (size_t i = 0; i < st.tabs.size(); ++i) {
            if (st.tabs[i].pinned || emittedTab[i]) continue;
            int gi = findGroupIdx(st.tabs[i].groupId);
            if (gi >= 0 && !emittedGroup[gi]) {
                emittedGroup[gi] = true;
                const auto& g = st.groups[gi];
                out.push_back({true, gi, -1, g.colour, true, false});
                std::vector<int> members;
                for (size_t j = i; j < st.tabs.size(); ++j) {
                    if (!st.tabs[j].pinned && !emittedTab[j] && st.tabs[j].groupId == g.id) {
                        members.push_back((int)j);
                        emittedTab[j] = true;
                    }
                }
                if (!g.collapsed) {
                    for (size_t k = 0; k < members.size(); ++k) {
                        out.push_back({false, gi, members[k], g.colour, true, k + 1 == members.size()});
                    }
                }
            } else if (gi < 0) {
                emittedTab[i] = true;
                out.push_back({false, -1, (int)i, 0, false, false});
            }
        }
        return out;
    }

    // Reuse the same row order and prefix offsets for selection, scrolling
    // and hit testing. Animation frames do not change the tab model.
    const RowCache& sidebarRows(const ChromeState& st, float step) const {
        if (rows_.revision == st.tabRevision && rows_.step == step) return rows_;
        rows_.revision = st.tabRevision;
        rows_.step = step;
        rows_.active = -1;
        rows_.normalCount = 0;
        rows_.entries = buildSidebarEntries(st);
        rows_.pins.clear();
        for (size_t i = 0; i < st.tabs.size(); ++i)
            if (st.tabs[i].pinned) rows_.pins.push_back((int)i);
        rows_.offsets.clear();
        rows_.offsets.push_back(0);
        rows_.tabRows.assign(st.tabs.size(), -1);
        for (size_t i = 0; i < rows_.entries.size(); ++i) {
            const auto& e = rows_.entries[i];
            if (!e.isGroup) {
                ++rows_.normalCount;
                rows_.tabRows[e.tabIdx] = (int)i;
                if (st.tabs[e.tabIdx].active) rows_.active = (int)i;
            }
            const float height = e.isGroup ? search_ui::kGroupHeaderHeight + 2.0f : step;
            rows_.offsets.push_back(rows_.offsets.back() + height);
        }
        return rows_;
    }

    void drawSidebar(const search_ui::Theme& th, const search::Preferences& prefs, ChromeState& st) {
        const auto sr = layout_.sideRect;
        if (sr.right - sr.left < 24.0f) return; // mid-fold tail

        target_->PushAxisAlignedClip(sr, D2D1_ANTIALIAS_MODE_ALIASED);
        const float pad = search_ui::kSidePadding;
        const float door = search_ui::kDoorSize;
        const float navY = 11.0f; // doors 26px: 11..37, address pill starts at kStripHeight (44)
        const float sideW = sr.right - sr.left;
        const bool narrow = (sideW < 160.0f); // Design.swift compact icon-strip mode

        // Resize edge hit target
        hits_.push_back({HitKind::SideResizeEdge, layout_.sideResizeRect, -1, {}});

        // Top helm buttons matching Side.swift
        drawDoor(th, st, D2D1::RectF(sr.left + pad, navY, sr.left + pad + door, navY + door), HitKind::Back, "back", st.canBack, -1, false, (std::wstring(L"Back (") + prefs.shortcut(L"Alt+Left") + L")").c_str());
        drawDoor(th, st, D2D1::RectF(sr.left + pad + 28, navY, sr.left + pad + 28 + door, navY + door), HitKind::Fwd, "fwd", st.canFwd, -1, false, (std::wstring(L"Forward (") + prefs.shortcut(L"Alt+Right") + L")").c_str());
        if (sideW >= 120) {
            const float reloadX = sr.left + pad + (narrow ? 51 : 56);
            drawDoor(th, st, D2D1::RectF(reloadX, navY, reloadX + door, navY + door),
                     HitKind::Reload, st.activeLoading ? "stop" : "reload", true, -1, false,
                     st.activeLoading ? L"Stop (Esc)" : (std::wstring(L"Reload (") + prefs.shortcut(L"Ctrl+R") + L")").c_str());
            if (!narrow) drawDoor(th, st, D2D1::RectF(sr.right - pad - 28 - door, navY, sr.right - pad - 28, navY + door),
                     HitKind::Fold, "sidebar", true, -1, false, L"Fold sidebar");
        }
        drawDoor(th, st, D2D1::RectF(sr.right - pad - door, navY, sr.right - pad, navY + door),
                 HitKind::Menu, "dots", true, -1, false, L"Menu");

        // AddressLine pill with smooth focus border interpolation
        const float rowH = prefs.sidebarRoomy ? search_ui::kRowHeightRoomy : search_ui::kRowHeight;
        D2D1_RECT_F addrRc = layout_.addrPillRect;
        fillRound(addrRc, 9.0f, addrFocus_ > 0.05f ? search_ui::RGBA{
            th.fieldBg.r + (th.ground.r - th.fieldBg.r) * addrFocus_,
            th.fieldBg.g + (th.ground.g - th.fieldBg.g) * addrFocus_,
            th.fieldBg.b + (th.ground.b - th.fieldBg.b) * addrFocus_,
            th.fieldBg.a + (th.ground.a - th.fieldBg.a) * addrFocus_
        } : th.fieldBg);
        strokeRound(addrRc, 9.0f, addrFocus_ > 0.05f ? th.focusRing : th.fieldBorder, 1.0f + 0.45f * addrFocus_,
                    addrFocus_ > 0.05f ? (0.45f + 0.55f * addrFocus_) : 1.0f);
        hits_.push_back({HitKind::AddrPill, addrRc, -1, {}});
        drawFocusOutline(addrRc, 9.0f, th, st, HitKind::AddrPill);

        float textLeft = addrRc.left + 10.0f;
        if (st.activeInsecure && !st.addrEditing) {
            drawIcon("lock_open", textLeft + 5.0f, (addrRc.top + addrRc.bottom) * 0.5f, th.unsafe, 0.85f);
            textLeft += 16.0f;
        }
        float trailX = addrRc.right - 24.0f;
        D2D1_RECT_F cardRc = D2D1::RectF(trailX, addrRc.top + 3, trailX + 21, addrRc.bottom - 3);
        hits_.push_back({HitKind::AddrSiteCard, cardRc, -1, {}});
        float cardHa = hoverAlpha(HitKind::AddrSiteCard, -1);
        if (cardHa > 0.01f) fillRound(cardRc, 5.0f, th.hover, cardHa);
        drawIcon("sliders", (cardRc.left + cardRc.right) * 0.5f, (cardRc.top + cardRc.bottom) * 0.5f,
                 isHover(st, HitKind::AddrSiteCard) ? th.ink : th.muted, 0.82f);
        registerTooltip(st, HitKind::AddrSiteCard, -1, cardRc, L"Site controls & Shield");

        if (!st.activeIsBlank && !st.activeInternal && !st.addrEditing && !narrow) {
            D2D1_RECT_F bmRc = D2D1::RectF(trailX - 22.0f, addrRc.top + 3, trailX - 1.0f, addrRc.bottom - 3);
            drawDoor(th, st, bmRc, HitKind::AddrBookmark, st.activeBookmarked ? "bookmark_fill" : "bookmark",
                     true, -1, st.activeBookmarked,
                     st.activeBookmarked ? (std::wstring(L"Remove bookmark (") + prefs.shortcut(L"Ctrl+Shift+B") + L")").c_str() : (std::wstring(L"Bookmark page (") + prefs.shortcut(L"Ctrl+Shift+B") + L")").c_str(), 0.82f);
            trailX -= 22.0f;
        }

        if (!st.addrEditing) {
            std::wstring label = st.displayAddress.empty() ? (narrow ? L"Search" : L"Search or enter address") : st.displayAddress;
            auto col = st.displayAddress.empty() ? th.muted : th.ink;
            drawText(label, D2D1::RectF(textLeft, addrRc.top, (std::max)(textLeft + 1.0f, trailX - 4.0f), addrRc.bottom), fontTitle_.Get(), col);
        }

        float y = addrRc.bottom + 10.0f;

        // Spaces dots strip — active dot ALWAYS gets crisp prominence & outer ring (fixes BUG-36!)
        if (prefs.spacesEnabled && st.spaces.size() > 1) {
            float sx = sr.left + pad + 2.0f;
            for (size_t i = 0; i < st.spaces.size(); ++i) {
                const auto& sp = st.spaces[i];
                D2D1_RECT_F dotRc = D2D1::RectF(sx, y, sx + 22.0f, y + 20.0f);
                hits_.push_back({HitKind::SpaceDot, dotRc, (int)i, sp.id});
                float ha = hoverAlpha(HitKind::SpaceDot, (int)i);
                if (sp.active) fillRound(dotRc, 6.0f, th.wash);
                else if (ha > 0.01f) fillRound(dotRc, 6.0f, th.hover, ha);

                auto dotCol = (sp.colour > 0 && sp.colour < 6) ? search_ui::kSpaceColours[sp.colour] : (sp.active ? th.ink : th.muted);
                float dcx = sx + 11.0f, dcy = y + 10.0f;
                if (sp.active) {
                    // Crisp outer ring makes active Personal unmistakably sharper than inactive Work!
                    brush_->SetColor((sp.colour > 0 ? dotCol : th.ink).d2d(0.42f));
                    target_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(dcx, dcy), 6.2f, 6.2f), brush_.Get(), 1.35f);
                    brush_->SetColor(dotCol.d2d(1.0f));
                    target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dcx, dcy), 3.8f, 3.8f), brush_.Get());
                } else {
                    brush_->SetColor(dotCol.d2d(0.42f));
                    target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dcx, dcy), 2.9f, 2.9f), brush_.Get());
                }
                registerTooltip(st, HitKind::SpaceDot, (int)i, dotRc, sp.name.c_str());
                sx += 24.0f;
            }
            if (!narrow) {
                for (const auto& sp : st.spaces) {
                    if (sp.active) {
                        drawText(sp.name, D2D1::RectF(sx + 4.0f, y, sr.right - pad, y + 20.0f), fontSmall_.Get(), th.ink);
                        break;
                    }
                }
            }
            y += 26.0f;
        }

        // Pinned squares grid (up to 4 cols, 2 cols when narrow icon-strip)
        const float rowStep = rowH + search_ui::kRowGap;
        const auto& rows = sidebarRows(st, rowStep);
        const auto& pinnedIdx = rows.pins;

        if (!pinnedIdx.empty()) {
            const float pinGap = search_ui::kPinGap;
            const int cols = narrow ? 2 : 4;
            const float avail = sr.right - sr.left - 2 * pad;
            const float pinW = (avail - pinGap * (cols - 1)) / cols;
            const float pinH = prefs.sidebarRoomy ? search_ui::kPinSquareRoomy : search_ui::kPinSquare;
            const float rad = prefs.pinCorner == L"sharp" ? 2.0f : prefs.pinCorner == L"boxy" ? 5.0f : prefs.pinCorner == L"round" ? 13.0f : search_ui::kPinRadius;
            for (size_t k = 0; k < pinnedIdx.size(); ++k) {
                int ti = pinnedIdx[k];
                const auto& t = st.tabs[ti];
                int col = (int)(k % cols), row = (int)(k / cols);
                D2D1_RECT_F pr = D2D1::RectF(sr.left + pad + col * (pinW + pinGap), y + row * (pinH + pinGap),
                                             sr.left + pad + col * (pinW + pinGap) + pinW, y + row * (pinH + pinGap) + pinH);
                hits_.push_back({HitKind::PinTab, pr, ti, {}});
                bool hov = isHover(st, HitKind::PinTab, ti);
                D2D1_RECT_F dpr = (hov && st.pressed) ? scaleRectCenter(pr, search_ui::motion::kPressScale) : pr;
                auto bg = t.active ? th.pinLive : (hov ? th.wash : th.tile);
                fillRound(dpr, rad, bg);
                if (t.active) strokeRound(dpr, rad, th.hairline, 1.0f);
                drawFocusOutline(dpr, rad, th, st, HitKind::PinTab, ti);
                if (t.loading) {
                    drawSpinner((dpr.left + dpr.right) * 0.5f, (dpr.top + dpr.bottom) * 0.5f, 5.2f, th.muted, 1.4f);
                } else if (!t.isPrivate && drawTabFavicon(t, D2D1::RectF(dpr.left + (dpr.right - dpr.left - 18.0f) * 0.5f, dpr.top + (dpr.bottom - dpr.top - 18.0f) * 0.5f, dpr.right - (dpr.right - dpr.left - 18.0f) * 0.5f, dpr.bottom - (dpr.bottom - dpr.top - 18.0f) * 0.5f))) {
                    // Site favicon centered in the pinned square.
                } else {
                    wchar_t letter = t.isPrivate ? L'P' : hostLetter(t.host.empty() ? t.title : t.host);
                    drawText(std::wstring(1, letter), dpr, fontTitleCenter_.Get(), t.active ? th.ink : (t.isPrivate ? th.privateTint : th.muted));
                }
                registerTooltip(st, HitKind::PinTab, ti, pr, t.title.empty() ? t.host.c_str() : t.title.c_str());
            }
            const int pinRows = (int)((pinnedIdx.size() + cols - 1) / cols);
            y += pinRows * (pinH + pinGap) + 8.0f;
            line(sr.left + pad + 2, y - 4.0f, sr.right - pad - 2, y - 4.0f, th.hairline, 1.0f);
            y += 4.0f;
        }

        // Virtualized scrollable tab rows (with collapsible colored Tab Groups!)
        const float toastH = toastAlpha_ > 0.01f ? 22.0f : 0.0f;
        const float footTop = sr.bottom - search_ui::kFootHeight - toastH;
        layout_.tabScrollRect = D2D1::RectF(sr.left, y, sr.right, (std::max)(y + 1.0f, footTop));
        const auto& entries = rows.entries;
        const float totalH = 4.0f + rows.offsets.back() + rowStep;

        const float viewH = layout_.tabScrollRect.bottom - layout_.tabScrollRect.top;
        st.maxScrollY = (int)(std::max)(0.0f, totalH - viewH);
        st.scrollY = std::clamp(st.scrollY, 0, st.maxScrollY);

        // Compute active tab target Y for smooth pill slide
        const bool activeFound = rows.active >= 0;
        if (activeFound) {
            const auto& e = entries[rows.active];
            activePillTargetY_ = y - (float)st.scrollY + rows.offsets[rows.active];
            activePillTargetX_ = sr.left + pad + (e.inGroup ? 8.0f : 0.0f);
            activePillTargetW_ = (sr.right - pad) - activePillTargetX_;
        }
        if (activeFound && (!activePillInit_ || !lastSideMode_ || lastTabCount_ != (int)st.tabs.size() ||
                            lastScrollY_ != st.scrollY ||
                            !st.animationsEnabled || st.reduceMotion || osReducedMotion())) {
            activePillX_ = activePillTargetX_;
            activePillY_ = activePillTargetY_;
            activePillW_ = activePillTargetW_;
            activePillInit_ = true;
        }
        lastSideMode_ = true;
        lastTabCount_ = (int)st.tabs.size();
        lastScrollY_ = st.scrollY;

        // Subtle scroll boundary hairline when scrolled away from top
        if (st.scrollY > 2) {
            line(sr.left + pad, y, sr.right - pad, y, th.hairline, 1.0f);
        }

        target_->PushAxisAlignedClip(layout_.tabScrollRect, D2D1_ANTIALIAS_MODE_ALIASED);

        // Smooth sliding active tab pill underneath text (guarded against stray zero-width slivers)
        if (activeFound && activePillW_ > 8.0f && activePillY_ + rowH >= y - 4.0f && activePillY_ <= footTop + 4.0f) {
            D2D1_RECT_F pillRc = D2D1::RectF(activePillX_, activePillY_, activePillX_ + activePillW_, activePillY_ + rowH);
            fillRound(pillRc, 8.0f, th.wash);
            if (prefs.tabsHighContrast) strokeRound(pillRc, 8.0f, th.hairline, 1.0f);
        }

        const float scrollbarPad = st.maxScrollY > 0 ? 7.0f : 0.0f;
        auto first = std::lower_bound(rows.offsets.begin() + 1, rows.offsets.end(), (float)st.scrollY - 2.0f);
        const size_t start = static_cast<size_t>(first - rows.offsets.begin() - 1);
        float ry = y - (float)st.scrollY + rows.offsets[start];
        for (size_t row = start; row < entries.size() && ry <= footTop + 2.0f; ++row) {
            const auto& e = entries[row];
            if (e.isGroup) {
                const float gh = search_ui::kGroupHeaderHeight;
                if (ry + gh >= y - 2.0f && ry <= footTop + 2.0f) {
                    const auto& g = st.groups[e.groupIdx];
                    D2D1_RECT_F gr = D2D1::RectF(sr.left + pad, ry, sr.right - pad - scrollbarPad, ry + gh);
                    hits_.push_back({HitKind::GroupHeader, gr, e.groupIdx, g.id});
                    auto gc = search_ui::kSpaceColours[std::clamp(g.colour, 0, 5)];
                    float gha = hoverAlpha(HitKind::GroupHeader, e.groupIdx);
                    fillRound(gr, 6.0f, gc, gha > 0.01f ? (0.09f + 0.07f * gha) : 0.07f);
                    drawFocusOutline(gr, 6.0f, th, st, HitKind::GroupHeader, e.groupIdx);
                    // Vertical accent pill
                    fillRound(D2D1::RectF(gr.left + 2.0f, gr.top + 4.0f, gr.left + 4.5f, gr.bottom - 4.0f), 1.5f, gc);
                    float rot = -90.0f * groupCollapseFactor(g);
                    drawIcon("chevron", gr.left + 13.0f, (gr.top + gr.bottom) * 0.5f, gc, 0.85f, rot);
                    if (!narrow) {
                        drawText(g.name, D2D1::RectF(gr.left + 22.0f, gr.top, gr.right - 34.0f, gr.bottom), fontSmall_.Get(), th.ink);
                        int cnt = g.tabCount;
                        if (cnt <= 0) {
                            for (const auto& t : st.tabs) if (!t.pinned && t.groupId == g.id) ++cnt;
                        }
                        wchar_t cntBuf[16]{};
                        wsprintfW(cntBuf, L"%d", cnt);
                        D2D1_RECT_F badgeRc = D2D1::RectF(gr.right - 26.0f, gr.top + 4.0f, gr.right - 5.0f, gr.bottom - 4.0f);
                        fillRound(badgeRc, 5.0f, gc, 0.16f);
                        drawText(cntBuf, badgeRc, fontMicro_.Get(), th.ink);
                    }
                    registerTooltip(st, HitKind::GroupHeader, e.groupIdx, gr, L"Click to collapse · Right-click for group options");
                }
                ry += gh + 2.0f;
                continue;
            }

            if (ry + rowH < y - 2.0f) { ry += rowStep; continue; }
            if (ry > footTop + 2.0f) break;

            int ti = e.tabIdx;
            const auto& t = st.tabs[ti];
            auto gc = search_ui::kSpaceColours[std::clamp(e.groupColour, 0, 5)];
            const float indent = e.inGroup ? 8.0f : 0.0f;
            if (e.inGroup) {
                // Colored vertical accent rail behind member tab (matches TabGroups.swift!)
                float railBottom = e.groupLast ? (ry + rowH - 3.0f) : (ry + rowStep);
                fillRound(D2D1::RectF(sr.left + pad + 2.0f, ry, sr.left + pad + 4.5f, railBottom), 1.5f, gc, 0.72f);
            }
            D2D1_RECT_F rr = D2D1::RectF(sr.left + pad + indent, ry, sr.right - pad - scrollbarPad, ry + rowH);
            hits_.push_back({HitKind::Tab, rr, ti, {}});
            bool hov = isHover(st, HitKind::Tab, ti) || isHover(st, HitKind::TabClose, ti) || isHover(st, HitKind::TabAudioMute, ti);
            float ha = (std::max)(hoverAlpha(HitKind::Tab, ti), hoverAlpha(HitKind::TabClose, ti));
            if (e.inGroup && !t.active) {
                fillRound(rr, 8.0f, gc, 0.045f);
            }
            if (!t.active && ha > 0.01f) {
                fillRound(rr, 8.0f, th.hover, ha);
            }
            drawFocusOutline(rr, 8.0f, th, st, HitKind::Tab, ti);

            // Tab mark pill / animated spinner / crashed indicator
            float ms = search_ui::kMarkSize;
            D2D1_RECT_F mr = D2D1::RectF(rr.left + 8.0f, ry + (rowH - ms) * 0.5f, rr.left + 8.0f + ms, ry + (rowH + ms) * 0.5f);
            if (t.crashed) {
                drawIcon("warning", (mr.left + mr.right) * 0.5f, (mr.top + mr.bottom) * 0.5f, th.danger, 0.88f);
            } else if (t.loading) {
                drawSpinner((mr.left + mr.right) * 0.5f, (mr.top + mr.bottom) * 0.5f, 5.2f, t.active ? th.ink : th.muted, 1.45f);
            } else if (!t.isPrivate && drawTabFavicon(t, D2D1::RectF(mr.left + 1.0f, mr.top + 1.0f, mr.right - 1.0f, mr.bottom - 1.0f))) {
                // Real site favicon fills the mark square.
            } else if (!t.isPrivate && (t.host.empty() || search::EqualsIgnoreCaseAscii(t.host, L"about:blank"))) {
                drawIcon("plus", (mr.left + mr.right) * 0.5f, (mr.top + mr.bottom) * 0.5f, th.muted, 0.8f);
            } else {
                auto mf = t.isPrivate ? search_ui::RGBA{th.privateTint.r, th.privateTint.g, th.privateTint.b, 0.22f} : th.markFill;
                fillRound(mr, 4.5f, mf);
                wchar_t letter = t.isPrivate ? L'P' : hostLetter(t.host.empty() ? t.title : t.host);
                drawText(std::wstring(1, letter), mr, fontMicro_.Get(), t.isPrivate ? th.privateTint : th.muted);
            }

            // Trailing audio/mute button & close cross
            float textRight = rr.right - 8.0f;
            if (hov && rr.right - rr.left >= 82.0f) {
                D2D1_RECT_F cr = D2D1::RectF(rr.right - 24.0f, ry + 3.0f, rr.right - 3.0f, ry + rowH - 3.0f);
                hits_.push_back({HitKind::TabClose, cr, ti, {}});
                if (isHover(st, HitKind::TabClose, ti)) fillRound(cr, 5.0f, st.pressed ? th.press : th.wash);
                drawIcon("close", (cr.left + cr.right) * 0.5f, (cr.top + cr.bottom) * 0.5f,
                         isHover(st, HitKind::TabClose, ti) ? th.ink : th.muted, 0.72f);
                textRight = cr.left - 2.0f;
            }
            if ((t.isPlayingAudio || t.muted) && !narrow) {
                D2D1_RECT_F ar = D2D1::RectF(textRight - 20.0f, ry + 3.0f, textRight, ry + rowH - 3.0f);
                hits_.push_back({HitKind::TabAudioMute, ar, ti, {}});
                if (isHover(st, HitKind::TabAudioMute, ti)) fillRound(ar, 5.0f, th.wash);
                drawIcon(t.muted ? "audio_muted" : "audio", (ar.left + ar.right) * 0.5f, (ar.top + ar.bottom) * 0.5f,
                         t.muted ? th.muted : th.ink, 0.80f);
                registerTooltip(st, HitKind::TabAudioMute, ti, ar, t.muted ? L"Unmute tab" : L"Mute tab");
                textRight = ar.left - 2.0f;
            }

            if (textRight > mr.right + 16.0f) {
                std::wstring label = t.title.empty() ? (t.isPrivate ? L"Private tab" : L"New tab") : t.title;
                registerTooltip(st, HitKind::Tab, ti, rr, label.c_str());
                auto titleCol = t.active ? th.ink : (prefs.tabsHighContrast ? th.ink : th.muted);
                float alpha = (t.asleep && prefs.tabsDimSleeping && !t.active) ? 0.65f : 1.0f;
                drawText(label, D2D1::RectF(mr.right + 8.0f, ry, (std::max)(mr.right + 9.0f, textRight), ry + rowH), fontTitle_.Get(), titleCol, alpha);
            }
            ry += rowStep;
        }

        ry = y - (float)st.scrollY + rows.offsets.back();
        // "+ New tab" row right under loose tabs
        D2D1_RECT_F nr = D2D1::RectF(sr.left + pad, ry, sr.right - pad - scrollbarPad, ry + rowH);
        if (nr.bottom >= y && nr.top <= footTop) {
            hits_.push_back({HitKind::NewTab, nr, -1, {}});
            float nha = hoverAlpha(HitKind::NewTab, -1);
            if (nha > 0.01f) fillRound(nr, 8.0f, (isHover(st, HitKind::NewTab) && st.pressed) ? th.press : th.hover, nha);
            drawFocusOutline(nr, 8.0f, th, st, HitKind::NewTab);
            drawIcon("plus", nr.left + 16.0f, (nr.top + nr.bottom) * 0.5f, isHover(st, HitKind::NewTab) ? th.ink : th.muted, 0.85f);
            if (sideW >= 110.0f)
                drawText(L"New tab", D2D1::RectF(nr.left + 32.0f, nr.top, nr.right - 8.0f, nr.bottom),
                         fontTitle_.Get(), isHover(st, HitKind::NewTab) ? th.ink : th.muted);
            registerTooltip(st, HitKind::NewTab, -1, nr, (std::wstring(L"New tab (") + prefs.shortcut(L"Ctrl+T") + L")").c_str());
        }

        // Crisp rounded scrollbar thumb inside virtualized tab rail when maxScrollY > 0 (BUG-35!)
        if (st.maxScrollY > 0 && viewH > 32.0f) {
            const float trackTop = y + 4.0f;
            const float trackBot = footTop - 4.0f;
            const float trackH = trackBot - trackTop;
            const float thumbH = std::clamp(trackH * (viewH / totalH), 24.0f, trackH);
            const float ratio = (float)st.scrollY / (float)st.maxScrollY;
            const float thumbTop = trackTop + ratio * (trackH - thumbH);
            const float thumbW = 3.5f + 2.0f * scrollBarHover_;
            D2D1_RECT_F tr = D2D1::RectF(sr.right - 3.0f - thumbW, thumbTop, sr.right - 3.0f, thumbTop + thumbH);
            layout_.scrollThumbRect = D2D1::RectF(sr.right - 10.0f, thumbTop, sr.right, thumbTop + thumbH);
            hits_.push_back({HitKind::TabScrollThumb, layout_.scrollThumbRect, -1, {}});
            float alpha = 0.28f + 0.45f * scrollBarHover_;
            fillRound(tr, thumbW * 0.5f, th.muted, alpha);
        } else {
            layout_.scrollThumbRect = {};
        }

        target_->PopAxisAlignedClip();

        if (st.scrollY < st.maxScrollY - 2) {
            line(sr.left + pad, footTop, sr.right - pad, footTop, th.hairline, 1.0f);
        }

        // Smooth sliding/fading status toast
        if (toastAlpha_ > 0.01f && !displayToast_.empty()) {
            float offset = (1.0f - toastAlpha_) * 6.0f;
            drawText(displayToast_, D2D1::RectF(sr.left + pad + 2, footTop + offset, sr.right - pad, footTop + 20.0f + offset),
                     fontSmall_.Get(), th.muted, toastAlpha_);
        }

        // Bottom utility foot (quiet monochrome Search row + profile avatar dot)
        float fy = sr.bottom - search_ui::kFootHeight + 6.0f;
        float fx = sr.left + pad;
        if (sideW < pad * 2 + 7 * door + 6) {
            const float gap = ((sr.right - sr.left - 2 * pad) - 4 * door) / 3.0f;
            drawDoor(th, st, D2D1::RectF(fx, fy, fx + door, fy + door), HitKind::FootDownloads, "download", true, -1, false, L"Downloads");
            drawDownloadBadgeOverlay(th, st, D2D1::RectF(fx, fy, fx + door, fy + door)); fx += door + gap;
            drawDoor(th, st, D2D1::RectF(fx, fy, fx + door, fy + door), HitKind::FootLayout, "top_layout", true, -1, false, L"Top tabs"); fx += door + gap;
            drawProfileButton(th, st, D2D1::RectF(fx, fy, fx + door, fy + door)); fx += door + gap;
            drawDoor(th, st, D2D1::RectF(fx, fy, fx + door, fy + door), HitKind::FootSettings, "gear", true, -1, false, L"Settings");
        } else {
            const int count = 7;
            float gap = (std::max)(1.0f, ((sr.right - sr.left - 2 * pad) - count * door) / (float)(count - 1));
            drawDoor(th, st, D2D1::RectF(fx, fy, fx + door, fy + door), HitKind::FootBookmarks, "bookmark", true, -1, false, L"Bookmarks"); fx += door + gap;
            drawDoor(th, st, D2D1::RectF(fx, fy, fx + door, fy + door), HitKind::FootHistory, "clock", true, -1, false, (std::wstring(L"History (") + prefs.shortcut(L"Ctrl+Y") + L")").c_str()); fx += door + gap;
            D2D1_RECT_F dlRc = D2D1::RectF(fx, fy, fx + door, fy + door);
            drawDoor(th, st, dlRc, HitKind::FootDownloads, "download", true, -1, false, (std::wstring(L"Downloads (") + prefs.shortcut(L"Ctrl+Shift+J") + L")").c_str());
            drawDownloadBadgeOverlay(th, st, dlRc); fx += door + gap;
            drawDoor(th, st, D2D1::RectF(fx, fy, fx + door, fy + door), HitKind::FootPasswords, "key", true, -1, false, L"Passwords"); fx += door + gap;
            drawDoor(th, st, D2D1::RectF(fx, fy, fx + door, fy + door), HitKind::FootLayout, "top_layout", true, -1, false, (std::wstring(L"Top strip (") + prefs.shortcut(L"Ctrl+Shift+S") + L")").c_str()); fx += door + gap;
            drawDoor(th, st, D2D1::RectF(fx, fy, fx + door, fy + door), HitKind::FootSettings, "gear", true, -1, false, (std::wstring(L"Settings (") + prefs.shortcut(L"Ctrl+,") + L")").c_str()); fx += door + gap;
            drawProfileButton(th, st, D2D1::RectF(fx, fy, fx + door, fy + door));
        }

        target_->PopAxisAlignedClip();
    }

    // Frameless caption buttons (minimize / maximize-restore / close) at the
    // window's top-right, in the standard Windows positions and sizes.
    void drawCaptionButtons(const search_ui::Theme& th, const ChromeState& st) {
        if (st.fullscreen || layout_.client.right <= 0.0f) return;
        const float bw = search_ui::kCaptionButtonWidth;
        const float bh = search_ui::kCaptionStripHeight;
        float x = layout_.client.right - search_ui::kCaptionReserveWidth;
        const HitKind kinds[3] = {HitKind::CaptionMin, HitKind::CaptionMax, HitKind::CaptionClose};
        for (int i = 0; i < 3; ++i) {
            const HitKind kind = kinds[i];
            D2D1_RECT_F rc = D2D1::RectF(x, 0.0f, x + bw, bh);
            hits_.push_back({kind, rc, i, {}});
            const bool hov = isHover(st, kind, i);
            const float cx = x + bw * 0.5f, cy = bh * 0.5f;
            if (kind == HitKind::CaptionClose && hov) {
                fillRound(rc, 0.0f, search_ui::RGBA{0.91f, 0.16f, 0.13f, 1.0f});
                drawIcon("close", cx, cy, search_ui::RGBA{1.0f, 1.0f, 1.0f, 1.0f}, 0.72f);
            } else {
                if (hov) fillRound(rc, 0.0f, st.pressed ? th.press : th.hover, 1.0f);
                if (kind == HitKind::CaptionMin) {
                    line(cx - 5.0f, cy, cx + 5.0f, cy, th.ink, 1.2f);
                } else if (kind == HitKind::CaptionMax) {
                    if (st.windowZoomed) {
                        strokeRound(D2D1::RectF(cx - 3.0f, cy - 5.0f, cx + 5.0f, cy + 3.0f), 0.8f, th.ink, 1.1f);
                        fillRound(D2D1::RectF(cx - 5.0f, cy - 3.0f, cx + 3.0f, cy + 5.0f), 0.8f, th.frame);
                        strokeRound(D2D1::RectF(cx - 5.0f, cy - 3.0f, cx + 3.0f, cy + 5.0f), 0.8f, th.ink, 1.1f);
                    } else {
                        strokeRound(D2D1::RectF(cx - 4.5f, cy - 4.5f, cx + 4.5f, cy + 4.5f), 0.8f, th.ink, 1.1f);
                    }
                } else {
                    drawIcon("close", cx, cy, th.ink, 0.72f);
                }
            }
            x += bw;
        }
    }

    void drawTopStrip(const search_ui::Theme& th, const search::Preferences& prefs, ChromeState& st) {
        const auto tr = layout_.topStripRect;
        const float door = search_ui::kDoorSize;
        const float cy = (tr.top + tr.bottom) * 0.5f;
        const float dy = cy - door * 0.5f;
        float x = 10.0f;
        drawDoor(th, st, D2D1::RectF(x, dy, x + door, dy + door), HitKind::Back, "back", st.canBack, -1, false, L"Back"); x += 28;
        drawDoor(th, st, D2D1::RectF(x, dy, x + door, dy + door), HitKind::Fwd, "fwd", st.canFwd, -1, false, L"Forward"); x += 28;
        drawDoor(th, st, D2D1::RectF(x, dy, x + door, dy + door), HitKind::Reload, st.activeLoading ? "stop" : "reload", true, -1, false, L"Reload"); x += 34;

        // Address field with insecure lock, bookmark star, and SiteCard parity
        D2D1_RECT_F addrRc = layout_.addrPillRect;
        fillRound(addrRc, 8.0f, st.addrEditing ? th.ground : th.fieldBg);
        strokeRound(addrRc, 8.0f, st.addrEditing ? th.focusRing : th.fieldBorder, st.addrEditing ? 1.3f : 1.0f);
        hits_.push_back({HitKind::AddrPill, addrRc, -1, {}});
        float textLeft = addrRc.left + 10.0f;
        if (st.activeInsecure && !st.addrEditing) {
            drawIcon("lock_open", textLeft + 5.0f, cy, th.unsafe, 0.82f);
            textLeft += 15.0f;
        }
        float trailX = addrRc.right - 23.0f;
        D2D1_RECT_F cardRc = D2D1::RectF(trailX, addrRc.top + 3, addrRc.right - 3, addrRc.bottom - 3);
        hits_.push_back({HitKind::AddrSiteCard, cardRc, -1, {}});
        drawIcon("sliders", (cardRc.left + cardRc.right) * 0.5f, cy, isHover(st, HitKind::AddrSiteCard) ? th.ink : th.muted, 0.8f);
        if (!st.activeIsBlank && !st.activeInternal && !st.addrEditing) {
            D2D1_RECT_F bmRc = D2D1::RectF(trailX - 22.0f, addrRc.top + 3, trailX - 1.0f, addrRc.bottom - 3);
            drawDoor(th, st, bmRc, HitKind::AddrBookmark, st.activeBookmarked ? "bookmark_fill" : "bookmark",
                     true, -1, st.activeBookmarked, L"Bookmark", 0.80f);
            trailX -= 22.0f;
        }
        if (!st.addrEditing) {
            std::wstring lbl = st.displayAddress.empty() ? L"Search or enter address" : st.displayAddress;
            drawText(lbl, D2D1::RectF(textLeft, addrRc.top, (std::max)(textLeft + 1.0f, trailX - 4.0f), addrRc.bottom),
                     fontTitle_.Get(), st.displayAddress.empty() ? th.muted : th.ink);
        }
        x = addrRc.right + 10.0f;

        // Compact active space indicator dot when >1 space
        if (prefs.spacesEnabled && st.spaces.size() > 1) {
            for (size_t i = 0; i < st.spaces.size(); ++i) {
                const auto& sp = st.spaces[i];
                if (!sp.active) continue;
                D2D1_RECT_F dotRc = D2D1::RectF(x, cy - 11.0f, x + 22.0f, cy + 11.0f);
                hits_.push_back({HitKind::SpaceDot, dotRc, (int)i, sp.id});
                auto c = (sp.colour > 0 && sp.colour < 6) ? search_ui::kSpaceColours[sp.colour] : th.ink;
                brush_->SetColor(c.d2d(0.42f));
                target_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x + 11.0f, cy), 5.6f, 5.6f), brush_.Get(), 1.25f);
                brush_->SetColor(c.d2d());
                target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x + 11.0f, cy), 3.4f, 3.4f), brush_.Get());
                registerTooltip(st, HitKind::SpaceDot, (int)i, dotRc, sp.name.c_str());
                x += 26.0f;
                break;
            }
        }

        // Right utility buttons (parity with sidebar!), clear of the caption buttons
        float rx = tr.right - search_ui::kCaptionReserveWidth - 10.0f - door;
        drawDoor(th, st, D2D1::RectF(rx, dy, rx + door, dy + door), HitKind::Menu, "dots", true, -1, false, L"Menu"); rx -= 28;
        drawProfileButton(th, st, D2D1::RectF(rx, dy, rx + door, dy + door)); rx -= 28;
        drawDoor(th, st, D2D1::RectF(rx, dy, rx + door, dy + door), HitKind::FootSettings, "gear", true, -1, false, L"Settings"); rx -= 28;
        D2D1_RECT_F dlRc = D2D1::RectF(rx, dy, rx + door, dy + door);
        drawDoor(th, st, dlRc, HitKind::FootDownloads, "download", true, -1, false, L"Downloads");
        drawDownloadBadgeOverlay(th, st, dlRc); rx -= 28;
        drawDoor(th, st, D2D1::RectF(rx, dy, rx + door, dy + door), HitKind::ScreenshotBtn, "camera", true, -1, false, L"Capture screenshot"); rx -= 28;
        if (st.activeIsPdf) {
            drawDoor(th, st, D2D1::RectF(rx, dy, rx + door, dy + door), HitKind::PdfPrintBtn, "print", true, -1, false, L"Print PDF"); rx -= 28;
        }
        drawDoor(th, st, D2D1::RectF(rx, dy, rx + door, dy + door), HitKind::FootLayout, "sidebar", true, -1, false, L"Sidebar layout"); rx -= 34;

        // Horizontal tabs with pins + colored group headers/underlines
        float avail = rx - x;
        if (avail < 40.0f) return;
        const float rowH = prefs.sidebarRoomy ? search_ui::kRowHeightRoomy : search_ui::kRowHeight;
        const auto& rows = sidebarRows(st, rowH + search_ui::kRowGap);
        const auto& entries = rows.entries;

        // Count compact pinned squares + group chips + normal tabs
        const float pinnedW = (float)rows.pins.size() * 30.0f;
        const int normalCount = rows.normalCount;
        const float groupChipW = ((int)entries.size() - normalCount) * 54.0f;
        float tabW = normalCount > 0 ? std::clamp((avail - 32.0f - pinnedW - groupChipW) / normalCount - 2.0f, 44.0f, 184.0f) : 120.0f;

        // Pinned icon chips first
        for (int i : rows.pins) {
            if (x + 28.0f > rx) break;
            const auto& t = st.tabs[i];
            D2D1_RECT_F pr = D2D1::RectF(x, cy - 13.0f, x + 26.0f, cy + 13.0f);
            hits_.push_back({HitKind::PinTab, pr, (int)i, {}});
            fillRound(pr, 6.0f, t.active ? th.pinLive : (isHover(st, HitKind::PinTab, (int)i) ? th.wash : th.tile));
            if (t.isPrivate || !drawTabFavicon(t, D2D1::RectF(pr.left + 5.0f, pr.top + 5.0f, pr.right - 5.0f, pr.bottom - 5.0f))) {
                wchar_t letter = t.isPrivate ? L'P' : hostLetter(t.host.empty() ? t.title : t.host);
                drawText(std::wstring(1, letter), pr, fontMicro_.Get(), t.active ? th.ink : (t.isPrivate ? th.privateTint : th.muted));
            }
            x += 30.0f;
        }

        // Grouped & loose horizontal tabs
        for (const auto& e : entries) {
            if (e.isGroup) {
                const auto& g = st.groups[e.groupIdx];
                float gw = std::clamp(measureTextWidth(g.name, fontSmall_.Get()) + 22.0f, 42.0f, 96.0f);
                if (x + gw > rx) break;
                auto gc = search_ui::kSpaceColours[std::clamp(g.colour, 0, 5)];
                D2D1_RECT_F gr = D2D1::RectF(x, cy - 12.0f, x + gw, cy + 12.0f);
                hits_.push_back({HitKind::GroupHeader, gr, e.groupIdx, g.id});
                fillRound(gr, 6.0f, gc, g.collapsed ? 0.14f : 0.22f);
                drawText(g.name, D2D1::RectF(gr.left + 6.0f, gr.top, gr.right - 6.0f, gr.bottom), fontSmallCenter_.Get(), th.ink);
                x += gw + 4.0f;
                continue;
            }
            if (x + tabW > rx + 8.0f) break;
            int i = e.tabIdx;
            const auto& t = st.tabs[i];
            D2D1_RECT_F rr = D2D1::RectF(x, cy - 14.0f, x + tabW, cy + 14.0f);
            hits_.push_back({HitKind::Tab, rr, i, {}});
            bool hov = isHover(st, HitKind::Tab, i) || isHover(st, HitKind::TabClose, i);
            float ha = (std::max)(hoverAlpha(HitKind::Tab, i), hoverAlpha(HitKind::TabClose, i));
            if (t.active) fillRound(rr, 8.0f, th.wash);
            else if (ha > 0.01f) fillRound(rr, 8.0f, th.hover, ha);
            if (e.inGroup) {
                auto gc = search_ui::kSpaceColours[std::clamp(e.groupColour, 0, 5)];
                fillRound(D2D1::RectF(rr.left + 6.0f, rr.bottom - 2.0f, rr.right - 6.0f, rr.bottom), 1.0f, gc, 0.85f);
            }
            float tLeft = rr.left + 10.0f;
            if (t.loading && tabW >= 54.0f) {
                drawSpinner(rr.left + 12.0f, cy, 4.4f, t.active ? th.ink : th.muted, 1.3f);
                tLeft = rr.left + 22.0f;
            } else if (tabW >= 54.0f && !t.title.empty()) {
                D2D1_RECT_F fr = D2D1::RectF(rr.left + 8.0f, cy - 8.0f, rr.left + 24.0f, cy + 8.0f);
                if (!t.isPrivate && drawTabFavicon(t, fr)) {
                    tLeft = rr.left + 28.0f;
                } else if (!t.isPrivate && !t.host.empty() && !search::EqualsIgnoreCaseAscii(t.host, L"about:blank")) {
                    fillRound(fr, 4.0f, th.markFill);
                    drawText(std::wstring(1, hostLetter(t.host)), fr, fontMicro_.Get(), th.muted);
                    tLeft = rr.left + 28.0f;
                }
            }
            std::wstring label = t.title.empty() ? L"New tab" : t.title;
            drawText(label, D2D1::RectF(tLeft, rr.top, rr.right - (hov ? 22.0f : 8.0f), rr.bottom),
                     fontTitle_.Get(), t.active ? th.ink : th.muted,
                     (t.asleep && prefs.tabsDimSleeping && !t.active) ? 0.65f : 1.0f);
            if (hov && tabW >= 68.0f) {
                D2D1_RECT_F cr = D2D1::RectF(rr.right - 20.0f, rr.top + 4, rr.right - 3, rr.bottom - 4);
                hits_.push_back({HitKind::TabClose, cr, i, {}});
                drawIcon("close", (cr.left + cr.right) * 0.5f, cy, th.muted, 0.7f);
            }
            x += tabW + 2.0f;
        }
        drawDoor(th, st, D2D1::RectF(x + 2, dy, x + 2 + door, dy + door), HitKind::NewTab, "plus", true, -1, false, L"New tab");
    }

    void drawBookmarksBar(const search_ui::Theme& th, ChromeState& st) {
        const auto br = layout_.bmBarRect;
        if (br.right <= br.left || br.bottom <= br.top) return;
        const float cy = (br.top + br.bottom) * 0.5f;
        const float ih = (std::min)(24.0f, (std::max)(14.0f, br.bottom - br.top - 8.0f));
        float x = br.left + 8.0f;
        const float maxX = br.right - 30.0f;
        for (size_t i = 0; i < st.barBookmarks.size(); ++i) {
            const auto& bm = st.barBookmarks[i];
            float w = std::clamp(measureTextWidth(bm.title, fontSmall_.Get()) + 36.0f, 56.0f, 186.0f);
            if (x + w > maxX) {
                st.hasBookmarkOverflow = true;
                D2D1_RECT_F ovRc = D2D1::RectF(br.right - 26.0f, cy - ih * 0.5f, br.right - 4.0f, cy + ih * 0.5f);
                drawDoor(th, st, ovRc, HitKind::BmOverflow, "more", true, -1, false, L"More bookmarks", 0.85f);
                break;
            }
            D2D1_RECT_F rc = D2D1::RectF(x, cy - ih * 0.5f, x + w, cy + ih * 0.5f);
            ++st.visibleBookmarks;
            hits_.push_back({HitKind::BookmarksBarItem, rc, (int)i, bm.url});
            float ha = hoverAlpha(HitKind::BookmarksBarItem, (int)i);
            if (ha > 0.01f) fillRound(rc, 6.0f, th.hover, ha);
            D2D1_RECT_F fr = D2D1::RectF(rc.left + 6.0f, cy - 8.0f, rc.left + 22.0f, cy + 8.0f);
            if (!drawUrlFavicon(bm.url, fr)) {
                fillRound(fr, 4.0f, th.markFill);
                drawText(std::wstring(1, hostLetter(bm.url)), fr, fontMicro_.Get(), th.muted);
            }
            drawText(bm.title, D2D1::RectF(rc.left + 26, rc.top, rc.right - 8, rc.bottom), fontSmall_.Get(),
                     isHover(st, HitKind::BookmarksBarItem, (int)i) ? th.ink : th.muted);
            registerTooltip(st, HitKind::BookmarksBarItem, (int)i, rc, bm.title.c_str());
            x += w + 4.0f;
        }
        if (!layout_.showSide && layout_.cards)
            line(br.left + 6.0f, br.bottom + 1.0f, br.right - 6.0f, br.bottom + 1.0f, th.hairline, 1.0f);
    }

    void drawStageCard(const search_ui::Theme& th, const search::Preferences& prefs, ChromeState& st) {
        const auto r = layout_.stageRect;
        const float rad = layout_.cards ? search_ui::kCardRadius : 0.0f;
        if (st.activeIsBlank) {
            drawBlankStage(th, prefs, st, r, rad);
        } else {
            fillRound(r, rad, th.ground);
        }
        if (layout_.cards) {
            const float pixel = 96.0f / (float)GetDpiForWindow(hwnd_);
            auto snap = [pixel](float x) { return std::round(x / pixel) * pixel; };
            const float half = pixel * 0.5f;
            const auto edge = D2D1::RectF(snap(r.left)+half, snap(r.top)+half,
                snap(r.right)-half, snap(r.bottom)-half);
            strokeRound(edge, rad-half, th.hairline, pixel);
        }
        if (st.splitActive && layout_.splitDividerRect.right > layout_.splitDividerRect.left) {
            const auto dr = layout_.splitDividerRect;
            hits_.push_back({HitKind::SplitDivider, dr, -1, {}});
            float cx = (dr.left + dr.right) * 0.5f;
            float cy = (dr.top + dr.bottom) * 0.5f;
            float gripH = isHover(st, HitKind::SplitDivider) ? 40.0f : 28.0f;
            fillRound(D2D1::RectF(cx - 2.0f, cy - gripH * 0.5f, cx + 2.0f, cy + gripH * 0.5f), 2.0f,
                      isHover(st, HitKind::SplitDivider) ? th.muted : th.hairline);
        }
    }

    void drawLoadingProgressBar(const search_ui::Theme& th, const ChromeState& st) {
        const auto r = layout_.stageRect;
        float inset = layout_.cards ? 8.0f : 0.0f;
        float x0 = r.left + inset;
        float x1 = r.right - inset;
        if (x1 <= x0 + 4.0f) return;
        float w = (x1 - x0) * std::clamp(loadProgress_, 0.0f, 1.0f);
        auto barCol = st.activePrivate ? th.privateTint : th.ink;
        fillRound(D2D1::RectF(x0, r.top + 1.0f, x0 + w, r.top + 1.0f + search_ui::kLoadBarHeight),
                  1.0f, barCol, 0.72f * loadBarAlpha_);
    }

    bool drawBackground(D2D1_RECT_F r, float rad) {
        if (backgroundFailed_ || backgroundPath_.empty() || r.right<=r.left || r.bottom<=r.top) return false;
        if (!background_) {
            backgroundFailed_ = true;
            if (!wicFactory_ && FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
                                                       IID_PPV_ARGS(&wicFactory_)))) return false;
            auto src=search::home_image::load(wicFactory_.Get(),backgroundPath_,2048);
            ComPtr<IWICFormatConverter> converter;
            ComPtr<ID2D1Bitmap> bitmap;
            if (!src || FAILED(wicFactory_->CreateFormatConverter(&converter)) ||
                FAILED(converter->Initialize(src.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,
                                             nullptr,0,WICBitmapPaletteTypeCustom)) ||
                FAILED(target_->CreateBitmapFromWicBitmap(converter.Get(),nullptr,&bitmap)) ||
                FAILED(target_->CreateBitmapBrush(bitmap.Get(),&background_))) return false;
            backgroundFailed_ = false;
        }
        ComPtr<ID2D1Bitmap> bitmap;
        background_->GetBitmap(&bitmap);
        const auto sz=bitmap->GetSize();
        const float scale=(std::max)((r.right-r.left)/sz.width,(r.bottom-r.top)/sz.height);
        background_->SetTransform(D2D1::Matrix3x2F::Scale(scale,scale) *
            D2D1::Matrix3x2F::Translation((r.left+r.right-scale*sz.width)*.5f,(r.top+r.bottom-scale*sz.height)*.5f));
        target_->FillRoundedRectangle(D2D1::RoundedRect(r,rad,rad),background_.Get());
        fillRound(r,rad,search_ui::rgba(0,0,0,1),.50f);
        return true;
    }

    void drawBlankStage(const search_ui::Theme& th, const search::Preferences& prefs, ChromeState& st,
                        D2D1_RECT_F r, float rad) {
        const std::wstring& theme = prefs.homeTheme;
        bool lightOnTheme = th.dark;
        if (theme == L"image" && !st.activePrivate && drawBackground(r,rad)) {
            lightOnTheme = true;
        } else if (theme == L"off" || theme == L"image") {
            fillRound(r, rad, th.ground);
        } else {
            D2D1_COLOR_F c0 = th.ground.d2d(), c1 = th.frame.d2d();
            auto pair = [&](UINT32 start, UINT32 end) {
                c0 = D2D1::ColorF(start); c1 = D2D1::ColorF(end);
                lightOnTheme = (c0.r+c1.r)*.1063f + (c0.g+c1.g)*.3576f + (c0.b+c1.b)*.0361f < .56f;
            };
            if (theme == L"aurora") pair(0x0f2027, 0x2c5364);
            else if (theme == L"dusk") pair(0x2b1055, 0x657fc7);
            else if (theme == L"paper") pair(0xf6f1e7, 0xe8dfd1);
            else if (theme == L"forest") pair(0x134e4a, 0x0f172a);
            else if (theme == L"ocean") pair(0x082056, 0x087f91);
            else if (theme == L"rose") pair(0xffe2e6, 0xe4d8fc);
            else if (theme == L"amber") pair(0x682f3b, 0xb95d33);
            else if (theme == L"graphite") pair(0x343842, 0x101114);
            else if (theme == L"custom") pair(wcstoul(prefs.colorStart.c_str()+1,nullptr,16),
                                               wcstoul(prefs.colorEnd.c_str()+1,nullptr,16));
            const bool horizontal = prefs.gradientDirection == L"horizontal";
            const bool vertical = prefs.gradientDirection == L"vertical";
            std::wstring key = theme + (th.dark ? L":d" : L":l") + prefs.colorStart + prefs.colorEnd + prefs.gradientDirection;
            if (!gradCacheValid_ || gradThemeCache_ != key ||
                gradRectCache_.left != r.left || gradRectCache_.top != r.top ||
                gradRectCache_.right != r.right || gradRectCache_.bottom != r.bottom) {
                gradBrush_.Reset();
                D2D1_GRADIENT_STOP stops[2] = {{0.0f, c0}, {1.0f, c1}};
                ComPtr<ID2D1GradientStopCollection> coll;
                if (SUCCEEDED(target_->CreateGradientStopCollection(stops, 2, coll.GetAddressOf()))) {
                    target_->CreateLinearGradientBrush(
                        D2D1::LinearGradientBrushProperties(D2D1::Point2F(r.left, r.top), D2D1::Point2F(vertical ? r.left : r.right, horizontal ? r.top : r.bottom)),
                        coll.Get(), gradBrush_.GetAddressOf());
                }
                gradThemeCache_ = std::move(key);
                gradRectCache_ = r;
                gradCacheValid_ = true;
            }
            if (gradBrush_) target_->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), gradBrush_.Get());
            else fillRound(r, rad, th.ground);
        }

        if (theme == L"grid") {
            for (float y = r.top + 16; y < r.bottom - 8; y += 22)
                for (float x = r.left + 16; x < r.right - 8; x += 22)
                    fillRound(D2D1::RectF(x,y,x+1.6f,y+1.6f),.8f,th.muted,.25f);
        }
        const auto omni = layout_.homeBox;
        if (omni.right <= omni.left) return;
        const auto pane = layout_.primaryWebRect;
        const float w = pane.right - pane.left;
        const float cx = (omni.left + omni.right) * 0.5f;
        const float cy = (omni.top + omni.bottom) * 0.5f;
        const auto inkCol = lightOnTheme ? search_ui::rgba(1,1,1,.96f) : search_ui::rgba(.08f,.09f,.12f,1);
        const auto mutedCol = lightOnTheme ? search_ui::rgba(1,1,1,.85f) : search_ui::rgba(.12f,.13f,.16f,.90f);
        const auto boxBg = lightOnTheme ? search_ui::rgba(1,1,1,.12f) : search_ui::rgba(1,1,1,.60f);
        const auto boxBorder = lightOnTheme ? search_ui::rgba(1,1,1,.26f) : search_ui::rgba(0,0,0,.18f);
        if ((prefs.showBrand || st.activePrivate) && cy - 66 > pane.top)
            drawText(st.activePrivate ? L"Private browsing" : L"SAPPION",
                     D2D1::RectF(pane.left, cy-66, pane.right, cy-30), fontHero_.Get(), inkCol);

        hits_.push_back({HitKind::BlankOmnibox, omni, -1, {}});
        const bool hover = isHover(st, HitKind::BlankOmnibox);
        fillRound(omni, 14, st.centerEditing ? th.ground : boxBg);
        strokeRound(omni, 14, st.centerEditing ? th.focusRing : hover ? mutedCol : boxBorder, st.centerEditing ? 1.5f : 1);
        drawIcon("search", omni.left + 21, cy, st.centerEditing ? th.muted : mutedCol, 1);
        if (!st.centerEditing && !st.listening) {
            const wchar_t* hint = st.activePrivate ? L"Search privately or enter an address" : L"Search or enter address";
            drawText(st.centerText.empty() ? hint : st.centerText.c_str(),
                     layout_.homeEdit, fontTitle_.Get(), st.centerText.empty() ? mutedCol : inkCol);
        }
        const auto mic = layout_.voiceButton;
        const float mx = (mic.right + mic.left)*.5f;
        auto mc = st.centerEditing ? th.ink : inkCol;
        hits_.push_back({HitKind::VoiceInput, mic, -1, {}});
        registerTooltip(st, HitKind::VoiceInput, -1, mic, st.listening ? L"Stop dictation" : L"Dictate a search");
        if (isHover(st, HitKind::VoiceInput)) fillRound(mic, 16, mc, .12f);
        if (st.listening) {
            fillRound(D2D1::RectF(mx-5,cy-5,mx+5,cy+5), 2, mc);
            drawText(L"Listening…", layout_.homeEdit, fontTitle_.Get(), inkCol);
            const int columns = (int)(std::min)(15.0f, (omni.right - omni.left - 180) / 8);
            for (int i = -columns; i <= columns; ++i) {
                const float x = mx - 32 - (columns-i)*4.0f;
                const float wave = st.reduceMotion ? .5f : .7f + .3f * std::cos((float)i * 1.35f);
                const int height = (int)(voiceLevel_ * 4 * wave * (1 - std::abs(i)/(columns+1.0f)));
                for (int j = -height; j <= height; ++j)
                    fillRound(D2D1::RectF(x-1, cy+j*3-1, x+1, cy+j*3+1), 1, inkCol);
            }
        } else {
            strokeRound(D2D1::RectF(mx-3,cy-8,mx+3,cy+2),3,mc,1.45f);
            brush_->SetColor(mc.d2d());
            target_->PushAxisAlignedClip(D2D1::RectF(mx-8,cy-1,mx+8,cy+7),D2D1_ANTIALIAS_MODE_ALIASED);
            target_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(mx,cy-1),6,6),brush_.Get(),1.45f);
            target_->PopAxisAlignedClip();
            line(mx,cy+5,mx,cy+8,mc,1.45f);
        }
        // User-defined links remain local and make no background requests.
        if (!st.activePrivate && !prefs.homeLinks.empty()) {
            const int count = (int)prefs.homeLinks.size();
            const int cols = (std::min)(count,(std::max)(1,(int)((w-16)/80)));
            const float start = omni.bottom + (prefs.homeGrid && w > 480 ? 60 : 16);
            for (int i = 0; i < count; ++i) {
                const auto& link = prefs.homeLinks[i];
                const int n = (std::min)(cols, count - (i/cols)*cols);
                const float x = cx + ((i%cols) - (n-1)*.5f)*80;
                const float y = start + (i/cols)*72;
                if (y + 62 > pane.bottom) break;
                const auto rc = D2D1::RectF(x-38,y,x+38,y+62);
                hits_.push_back({HitKind::HomeLink,rc,i,{}});
                if (isHover(st,HitKind::HomeLink,i)) fillRound(rc,10,inkCol,.10f);
                fillRound(D2D1::RectF(x-17,y+3,x+17,y+37),17,boxBg);
                drawText(std::wstring(1,(wchar_t)towupper(link.name.front())),D2D1::RectF(x-17,y+3,x+17,y+37),fontTitleCenter_.Get(),inkCol);
                drawText(link.name,D2D1::RectF(x-36,y+39,x+36,y+58),fontSmallCenter_.Get(),mutedCol);
                registerTooltip(st,HitKind::HomeLink,i,rc,link.name.c_str());
            }
        }

        // Quiet shortcut hints row (measured keycap widths, fixes fragile index check!)
        if (prefs.homeGrid && (prefs.homeLinks.empty() || w > 480) && omni.bottom + 42 < pane.bottom) {
            struct Hint { const wchar_t* key; const wchar_t* label; };
            const Hint kHints[] = {
                {prefs.shortcut(L"Ctrl+T"), L"New tab"},
                {prefs.shortcut(L"Ctrl+K"), L"Switch"},
                {prefs.shortcut(L"Ctrl+Shift+N"), L"Private"},
                {prefs.shortcut(L"Ctrl+,"), L"Settings"},
            };
            float keyW[4]{}, itemW[4]{}, totalW = 0.0f;
            for (int i = 0; i < 4; ++i) {
                keyW[i] = (std::max)(38.0f, measureTextWidth(kHints[i].key, fontMicro_.Get()) + 14.0f);
                float lw = measureTextWidth(kHints[i].label, fontSmall_.Get());
                itemW[i] = keyW[i] + 6.0f + lw;
                totalW += itemW[i] + (i < 3 ? 16.0f : 0.0f);
            }
            if (w > totalW + 40.0f) {
                float sx = cx - totalW * 0.5f;
                float hy = omni.bottom + 18.0f;
                auto keyBg = lightOnTheme ? search_ui::rgba(1, 1, 1, 0.11f) : th.tile;
                auto keyBorder = lightOnTheme ? search_ui::rgba(1, 1, 1, 0.20f) : th.hairline;
                for (int i = 0; i < 4; ++i) {
                    D2D1_RECT_F kr = D2D1::RectF(sx, hy + 1.0f, sx + keyW[i], hy + 19.0f);
                    fillRound(kr, 5.0f, keyBg);
                    strokeRound(kr, 5.0f, keyBorder, 0.8f);
                    drawText(kHints[i].key, kr, fontMicro_.Get(), mutedCol);
                    drawText(kHints[i].label, D2D1::RectF(kr.right + 6.0f, hy, sx + itemW[i] + 4.0f, hy + 20.0f), fontSmall_.Get(), mutedCol);
                    sx += itemW[i] + 16.0f;
                }
            }
        }
    }

    void drawPermissionPrompt(const search_ui::Theme& th, ChromeState& st) {
        const auto r = layout_.stageRect;
        float top = r.top + (layout_.cards ? 1.0f : 0.0f);
        D2D1_RECT_F bar = D2D1::RectF(r.left + 1.0f, top, r.right - 1.0f, top + 40.0f);
        fillRound(bar, 0.0f, th.frame);
        line(bar.left, bar.bottom, bar.right, bar.bottom, th.hairline, 1.0f);
        drawIcon("shield", bar.left + 20.0f, (bar.top + bar.bottom) * 0.5f, th.ink, 0.92f);
        std::wstring msg = st.permPrompt.host + L" wants to use " + st.permPrompt.permissionLabel;
        drawText(msg, D2D1::RectF(bar.left + 36.0f, bar.top, bar.right - 196.0f, bar.bottom), fontTitle_.Get(), th.ink);

        float cy = (bar.top + bar.bottom) * 0.5f;
        D2D1_RECT_F allowRc = D2D1::RectF(bar.right - 182.0f, cy - 12.0f, bar.right - 118.0f, cy + 12.0f);
        D2D1_RECT_F denyRc = D2D1::RectF(bar.right - 110.0f, cy - 12.0f, bar.right - 46.0f, cy + 12.0f);
        D2D1_RECT_F dismissRc = D2D1::RectF(bar.right - 36.0f, cy - 12.0f, bar.right - 12.0f, cy + 12.0f);
        hits_.push_back({HitKind::PermAllow, allowRc, -1, {}});
        hits_.push_back({HitKind::PermDeny, denyRc, -1, {}});
        fillRound(allowRc, 6.0f, th.ink);
        drawText(L"Allow", allowRc, fontSmallCenter_.Get(), th.ground);
        fillRound(denyRc, 6.0f, isHover(st, HitKind::PermDeny) ? th.wash : th.tile);
        strokeRound(denyRc, 6.0f, th.hairline, 1.0f);
        drawText(L"Block", denyRc, fontSmallCenter_.Get(), th.ink);
        drawDoor(th, st, dismissRc, HitKind::PermDismiss, "close", true, -1, false, L"Dismiss", 0.78f);
    }

    void drawCrashBanner(const search_ui::Theme& th, ChromeState& st) {
        const auto r = layout_.primaryWebRect;
        float w = r.right - r.left, h = r.bottom - r.top;
        if (w < 240.0f || h < 160.0f) return;
        float cx = (r.left + r.right) * 0.5f;
        float cy = r.top + h * 0.44f;
        float bw = (std::min)(430.0f, w - 40.0f);
        D2D1_RECT_F card = D2D1::RectF(cx - bw * 0.5f, cy - 78.0f, cx + bw * 0.5f, cy + 78.0f);
        fillRound(card, 12.0f, th.ground);
        strokeRound(card, 12.0f, th.hairline, 1.1f);
        drawIcon("warning", cx, card.top + 30.0f, th.danger, 1.45f);
        std::wstring title = st.crashBanner.title.empty() ? L"This tab stopped responding" : st.crashBanner.title;
        std::wstring msg = st.crashBanner.message.empty() ? L"Reload the tab to try again, or close it." : st.crashBanner.message;
        std::wstring pLbl = st.crashBanner.primaryLabel.empty() ? L"Reload tab" : st.crashBanner.primaryLabel;
        std::wstring sLbl = st.crashBanner.secondaryLabel.empty() ? L"Close tab" : st.crashBanner.secondaryLabel;
        drawText(title, D2D1::RectF(card.left + 20, card.top + 48, card.right - 20, card.top + 74), fontTitleCenter_.Get(), th.ink);
        drawText(msg, D2D1::RectF(card.left + 20, card.top + 74, card.right - 20, card.top + 98), fontSmallCenter_.Get(), th.muted);

        float by = card.bottom - 42.0f;
        D2D1_RECT_F reloadRc = D2D1::RectF(cx - 104.0f, by, cx - 6.0f, by + 28.0f);
        D2D1_RECT_F closeRc = D2D1::RectF(cx + 6.0f, by, cx + 104.0f, by + 28.0f);
        hits_.push_back({HitKind::CrashReload, reloadRc, -1, {}});
        hits_.push_back({HitKind::CrashClose, closeRc, -1, {}});
        fillRound(isHover(st, HitKind::CrashReload) && st.pressed ? scaleRectCenter(reloadRc, 0.97f) : reloadRc, 7.0f, th.ink);
        drawText(pLbl, reloadRc, fontSmallCenter_.Get(), th.ground);
        fillRound(isHover(st, HitKind::CrashClose) && st.pressed ? scaleRectCenter(closeRc, 0.97f) : closeRc, 7.0f,
                  isHover(st, HitKind::CrashClose) ? th.wash : th.tile);
        strokeRound(closeRc, 7.0f, th.hairline, 1.0f);
        drawText(sLbl, closeRc, fontSmallCenter_.Get(), th.ink);
    }

    void drawPhishBanner(const search_ui::Theme& th, ChromeState& st) {
        const auto r = layout_.primaryWebRect;
        float w = r.right - r.left, h = r.bottom - r.top;
        if (w < 240.0f || h < 160.0f) return;
        float cx = (r.left + r.right) * 0.5f;
        float cy = r.top + h * 0.44f;
        float bw = (std::min)(460.0f, w - 40.0f);
        D2D1_RECT_F card = D2D1::RectF(cx - bw * 0.5f, cy - 86.0f, cx + bw * 0.5f, cy + 86.0f);
        fillRound(card, 12.0f, th.ground);
        strokeRound(card, 12.0f, th.danger, 1.4f);
        drawIcon("shield", cx, card.top + 30.0f, th.danger, 1.5f);
        std::wstring title = st.phishBanner.title.empty() ? L"Warning: potential phishing site" : st.phishBanner.title;
        drawText(title, D2D1::RectF(card.left + 20, card.top + 48, card.right - 20, card.top + 74), fontTitleCenter_.Get(), th.danger);
        std::wstring sub = st.phishBanner.domain;
        if (!st.phishBanner.reason.empty()) sub += (sub.empty() ? L"" : L" — ") + st.phishBanner.reason;
        drawText(sub, D2D1::RectF(card.left + 22, card.top + 76, card.right - 22, card.top + 106), fontSmallCenter_.Get(), th.muted);

        float by = card.bottom - 44.0f;
        D2D1_RECT_F backRc = D2D1::RectF(cx - 122.0f, by, cx - 6.0f, by + 28.0f);
        D2D1_RECT_F procRc = D2D1::RectF(cx + 6.0f, by, cx + 122.0f, by + 28.0f);
        hits_.push_back({HitKind::PhishBack, backRc, -1, {}});
        hits_.push_back({HitKind::PhishProceed, procRc, -1, {}});
        fillRound(backRc, 7.0f, th.ink);
        drawText(L"Go back safely", backRc, fontSmallCenter_.Get(), th.ground);
        fillRound(procRc, 7.0f, isHover(st, HitKind::PhishProceed) ? th.wash : th.tile);
        strokeRound(procRc, 7.0f, th.hairline, 1.0f);
        drawText(L"Proceed anyway", procRc, fontSmallCenter_.Get(), th.muted);
    }

    void drawFindBar(const search_ui::Theme& th, ChromeState& st) {
        const float a = search_ui::motion::easeOutCubic(findOpen_);
        float dy = (1.0f - a) * -8.0f;
        D2D1_RECT_F fr = D2D1::RectF(layout_.findBarRect.left, layout_.findBarRect.top + dy,
                                     layout_.findBarRect.right, layout_.findBarRect.bottom + dy);
        fillRound(fr, 10.0f, th.ground, a);
        strokeRound(fr, 10.0f, th.hairline, 1.0f, a);
        float cy = (fr.top + fr.bottom) * 0.5f;
        if (st.findMatchCount > 0 || !st.findEditing) {
            wchar_t cnt[32]{};
            if (st.findMatchCount > 0) wsprintfW(cnt, L"%d / %d", st.findMatchIndex, st.findMatchCount);
            else if (st.findEditing) lstrcpyW(cnt, L"0 / 0");
            if (cnt[0])
                drawText(cnt, D2D1::RectF(fr.right - 152, cy - 11, fr.right - 102, cy + 11),
                         fontSmallRight_.Get(), th.muted, a);
        }
        drawDoor(th, st, D2D1::RectF(fr.right - 98, cy - 13, fr.right - 72, cy + 13), HitKind::FindPrev, "back", true, -1, false, L"Previous match");
        drawDoor(th, st, D2D1::RectF(fr.right - 68, cy - 13, fr.right - 42, cy + 13), HitKind::FindNext, "fwd", true, -1, false, L"Next match");
        drawDoor(th, st, D2D1::RectF(fr.right - 36, cy - 13, fr.right - 10, cy + 13), HitKind::FindClose, "close", true, -1, false, L"Close (Esc)");
    }

    // Smart Address Bar Autocomplete Dropdown rendered directly beneath AddrPill.
    void drawAutocompleteDropdown(const search_ui::Theme& th, const search::Preferences& prefs, ChromeState& st) {
        (void)prefs;
        const float a = search_ui::motion::easeOutCubic(suggestOpen_);
        const auto client = layout_.client;
        const auto ap = layout_.addrPillRect;
        const int maxRows = (int)(std::min)((size_t)8, st.suggestions.size());
        if (maxRows <= 0) return;

        float width = (std::max)(ap.right - ap.left, (std::min)(440.0f, client.right - 24.0f));
        float left = ap.left;
        if (left + width > client.right - 10.0f) left = (std::max)(10.0f, client.right - width - 10.0f);
        float top = ap.bottom + 5.0f + (1.0f - a) * -5.0f;
        float rowH = 34.0f;
        float height = 10.0f + maxRows * rowH;
        D2D1_RECT_F card = D2D1::RectF(left, top, left + width, top + height);

        fillRound(card, 10.0f, th.ground, a);
        strokeRound(card, 10.0f, th.hairline, 1.1f, a);

        float y = card.top + 5.0f;
        for (int i = 0; i < maxRows; ++i) {
            const auto& item = st.suggestions[i];
            D2D1_RECT_F rr = D2D1::RectF(card.left + 5.0f, y, card.right - 5.0f, y + rowH - 2.0f);
            hits_.push_back({HitKind::SuggestionItem, rr, i, item.target});
            bool sel = (i == st.suggestionSelected);
            float ha = hoverAlpha(HitKind::SuggestionItem, i);
            if (sel) fillRound(rr, 7.0f, th.wash, a);
            else if (ha > 0.01f) fillRound(rr, 7.0f, th.hover, ha * a);

            const char* icon = "search";
            switch (item.kind) {
            case SuggestKindView::OpenTab: icon = "tab"; break;
            case SuggestKindView::Bookmark: icon = "bookmark"; break;
            case SuggestKindView::History: icon = "clock"; break;
            case SuggestKindView::Command: icon = "command"; break;
            case SuggestKindView::DirectUrl: icon = "globe"; break;
            case SuggestKindView::SearchQuery: icon = "search"; break;
            }
            drawIcon(icon, rr.left + 14.0f, (rr.top + rr.bottom) * 0.5f, sel ? th.ink : th.muted, 0.85f, 0.0f, a);
            float subW = item.subtitle.empty() ? 0.0f : (std::min)((rr.right - rr.left) * 0.38f, measureTextWidth(item.subtitle, fontSmall_.Get()) + 12.0f);
            float titleRight = rr.right - 10.0f - (subW > 0.0f ? subW + 8.0f : 0.0f);
            drawText(item.title, D2D1::RectF(rr.left + 30.0f, rr.top, (std::max)(rr.left + 32.0f, titleRight), rr.bottom),
                     fontTitle_.Get(), sel ? th.ink : th.muted, a);
            if (subW > 0.0f) {
                drawText(item.subtitle, D2D1::RectF(rr.right - subW - 8.0f, rr.top, rr.right - 10.0f, rr.bottom),
                         fontSmallRight_.Get(), th.muted, a * 0.85f);
            }
            y += rowH;
        }
    }

    // Live-Filter Quick Switcher (Ctrl+K) — supports >8 rows (10-row viewport + scroll + match highlight)
    void drawQuickSwitcher(const search_ui::Theme& th, ChromeState& st) {
        const float a = search_ui::motion::easeOutCubic(quickOpen_);
        const auto r = layout_.stageRect;
        // Subtle quiet scrim (no heavy blur)
        brush_->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, (th.dark ? 0.24f : 0.10f) * a));
        target_->FillRectangle(r, brush_.Get());

        float cx = (r.left + r.right) * 0.5f;
        float bw = (std::min)(540.0f, (std::max)(260.0f, (r.right - r.left) - 48.0f));
        const int maxVis = 10;
        const int total = (int)st.quickItems.size();
        const int visRows = total > 0 ? (std::min)(maxVis, total) : 1;
        const int maxOff = (std::max)(0, total - maxVis);
        int off = std::clamp(st.quickScrollOffset, 0, maxOff);
        if (st.quickSelected < off) off = st.quickSelected;
        else if (st.quickSelected >= off + maxVis) off = st.quickSelected - maxVis + 1;
        off = std::clamp(off, 0, maxOff);
        st.quickScrollOffset = off;

        float rowH = 34.0f;
        float bh = 48.0f + visRows * rowH + 10.0f;
        float top = r.top + search_ui::kStripHeight + (1.0f - a) * -8.0f;
        D2D1_RECT_F card = D2D1::RectF(cx - bw * 0.5f, top, cx + bw * 0.5f, top + bh);
        fillRound(card, 12.0f, th.ground, a);
        strokeRound(card, 12.0f, th.hairline, 1.2f, a);

        // Live query header row with caret & count
        D2D1_RECT_F hdr = D2D1::RectF(card.left + 12.0f, card.top + 6.0f, card.right - 12.0f, card.top + 42.0f);
        drawIcon("search", hdr.left + 8.0f, (hdr.top + hdr.bottom) * 0.5f, th.muted, 0.92f, 0.0f, a);
        if (st.quickQuery.empty()) {
            drawText(L"Jump to tab, bookmark, history, or command…",
                     D2D1::RectF(hdr.left + 26.0f, hdr.top, hdr.right - 46.0f, hdr.bottom), fontTitle_.Get(), th.muted, a);
        } else {
            drawText(st.quickQuery, D2D1::RectF(hdr.left + 26.0f, hdr.top, hdr.right - 46.0f, hdr.bottom), fontTitle_.Get(), th.ink, a);
            float qw = (std::min)(hdr.right - hdr.left - 80.0f, measureTextWidth(st.quickQuery, fontTitle_.Get()));
            float caretX = hdr.left + 27.0f + qw;
            line(caretX, hdr.top + 9.0f, caretX, hdr.bottom - 9.0f, th.ink, 1.4f, a);
        }
        D2D1_RECT_F escPill = D2D1::RectF(hdr.right - 36.0f, hdr.top + 8.0f, hdr.right, hdr.bottom - 8.0f);
        fillRound(escPill, 5.0f, th.tile, a);
        drawText(L"Esc", escPill, fontMicro_.Get(), th.muted, a);
        line(card.left + 10.0f, card.top + 44.0f, card.right - 10.0f, card.top + 44.0f, th.hairline, 1.0f, a);

        if (total == 0) {
            std::wstring emptyMsg = st.quickQuery.empty() ? L"No items available" : (L"No matches for \"" + st.quickQuery + L"\"");
            drawText(emptyMsg, D2D1::RectF(card.left + 16, card.top + 48, card.right - 16, card.top + 48 + rowH),
                     fontSmallCenter_.Get(), th.muted, a);
            return;
        }

        // Case-insensitive query for subtle match highlight
        std::wstring qLow = st.quickQuery;
        for (auto& ch : qLow) ch = (wchar_t)towlower(ch);

        float sbPad = total > maxVis ? 8.0f : 0.0f;
        float y = card.top + 49.0f;
        for (int row = 0; row < visRows; ++row) {
            int i = off + row;
            D2D1_RECT_F rr = D2D1::RectF(card.left + 8.0f, y, card.right - 8.0f - sbPad, y + rowH - 2.0f);
            hits_.push_back({HitKind::QuickItem, rr, i, {}});
            bool sel = (i == st.quickSelected);
            float ha = hoverAlpha(HitKind::QuickItem, i);
            if (sel) fillRound(rr, 7.0f, th.wash, a);
            else if (ha > 0.01f) fillRound(rr, 7.0f, th.hover, ha * a);

            const auto& title = st.quickItems[i].first;
            const auto& sub = st.quickItems[i].second;
            float subW = sub.empty() ? 0.0f : (std::min)((rr.right - rr.left) * 0.36f, measureTextWidth(sub, fontSmall_.Get()) + 12.0f);
            float titleRight = rr.right - 10.0f - (subW > 0.0f ? subW + 8.0f : 0.0f);

            // Subtle query match indicator bar on left if matched
            if (!qLow.empty()) {
                std::wstring tLow = title;
                for (auto& ch : tLow) ch = (wchar_t)towlower(ch);
                if (tLow.find(qLow) != std::wstring::npos) {
                    fillRound(D2D1::RectF(rr.left + 3.0f, rr.top + 8.0f, rr.left + 5.5f, rr.bottom - 8.0f), 1.2f, th.ink, a * 0.55f);
                }
            }

            drawText(title, D2D1::RectF(rr.left + 12.0f, rr.top, (std::max)(rr.left + 14.0f, titleRight), rr.bottom),
                     fontTitle_.Get(), sel ? th.ink : th.muted, a);
            if (subW > 0.0f) {
                drawText(sub, D2D1::RectF(rr.right - subW - 8.0f, rr.top, rr.right - 10.0f, rr.bottom),
                         fontSmallRight_.Get(), th.muted, a);
            }
            y += rowH;
        }

        // Scroll thumb inside Quick Switcher when >10 items
        if (total > maxVis) {
            float trackTop = card.top + 50.0f;
            float trackH = visRows * rowH - 4.0f;
            float thumbH = (std::max)(22.0f, trackH * ((float)maxVis / (float)total));
            float thumbTop = trackTop + ((float)off / (float)maxOff) * (trackH - thumbH);
            fillRound(D2D1::RectF(card.right - 9.0f, thumbTop, card.right - 5.5f, thumbTop + thumbH), 1.75f, th.muted, 0.55f * a);
        }
    }

    void drawPopupMenu(const search_ui::Theme& th, ChromeState& st) {
        const float a = search_ui::motion::easeOutCubic(popupOpen_);
        const float padX = 5.0f;
        const float padY = 5.0f;
        const float rowH = 29.0f;
        const float sepH = 9.0f;
        const float checkCol = 24.0f;

        float maxLabelW = 140.0f;
        float maxShortW = 0.0f;
        float totalH = padY * 2.0f;
        for (const auto& it : st.popupItems) {
            if (it.separator) { totalH += sepH; continue; }
            float lw = measureTextWidth(it.label, fontTitle_.Get());
            if (lw > maxLabelW) maxLabelW = lw;
            if (!it.shortcut.empty()) {
                float sw = measureTextWidth(it.shortcut, fontSmall_.Get());
                if (sw > maxShortW) maxShortW = sw;
            }
            totalH += rowH;
        }
        const float gapShort = maxShortW > 0.0f ? 22.0f : 0.0f;
        float menuW = std::clamp(padX * 2.0f + checkCol + maxLabelW + gapShort + maxShortW + 14.0f, 180.0f,
                                 (std::max)(180.0f, layout_.client.right - 16.0f));
        float menuH = totalH;

        float left = st.popupAlignRight ? (st.popupAnchor.x - menuW) : st.popupAnchor.x;
        float top = st.popupAnchor.y;
        if (left + menuW > layout_.client.right - 8.0f) left = layout_.client.right - menuW - 8.0f;
        if (left < 8.0f) left = 8.0f;
        if (top + menuH > layout_.client.bottom - 8.0f) top = st.popupAnchor.y - menuH;
        if (top < 8.0f) top = 8.0f;
        top += (1.0f - a) * -4.0f;

        D2D1_RECT_F card = D2D1::RectF(left, top, left + menuW, top + menuH);
        st.popupRect = st.showPopup ? card : D2D1_RECT_F{};

        // Subtle calm elevation (1px hairline border + ultra-light 2px shadow ring, zero blinding white)
        fillRound(D2D1::RectF(card.left, card.top + 2.0f, card.right, card.bottom + 2.0f), 10.0f,
                  search_ui::rgba(0.0f, 0.0f, 0.0f, th.dark ? 0.30f : 0.09f), a);
        fillRound(card, 10.0f, th.ground, a);
        strokeRound(card, 10.0f, th.hairline, 1.0f, a);

        float y = card.top + padY;
        for (int i = 0; i < (int)st.popupItems.size(); ++i) {
            const auto& it = st.popupItems[i];
            if (it.separator) {
                float sy = y + sepH * 0.5f;
                line(card.left + 10.0f, sy, card.right - 10.0f, sy, th.hairline, 1.0f, a);
                y += sepH;
                continue;
            }
            D2D1_RECT_F rr = D2D1::RectF(card.left + padX, y, card.right - padX, y + rowH);
            if (it.enabled && st.showPopup) {
                hits_.push_back({HitKind::PopupItem, rr, i, it.label});
                bool hov = isHover(st, HitKind::PopupItem, i);
                bool sel = (i == st.popupSelected);
                float ha = hoverAlpha(HitKind::PopupItem, i);
                if (hov && st.pressed) fillRound(rr, 7.0f, th.press, a);
                else if (sel) fillRound(rr, 7.0f, th.wash, a);
                else if (ha > 0.01f) fillRound(rr, 7.0f, th.hover, ha * a);
                else if (hov) fillRound(rr, 7.0f, th.hover, a);
            }
            float cy = (rr.top + rr.bottom) * 0.5f;
            auto inkCol = !it.enabled ? th.faint : (it.danger ? th.danger : th.ink);
            if (it.checked) {
                drawIcon("check", rr.left + 12.0f, cy, it.enabled ? th.ink : th.faint, 0.85f, 0.0f, a);
            }
            float shortReserve = it.shortcut.empty() ? 0.0f : (maxShortW + 12.0f);
            drawText(it.label, D2D1::RectF(rr.left + checkCol, rr.top, (std::max)(rr.left + checkCol + 1.0f, rr.right - 10.0f - shortReserve), rr.bottom),
                     fontTitle_.Get(), inkCol, a);
            if (!it.shortcut.empty()) {
                drawText(it.shortcut, D2D1::RectF(rr.right - maxShortW - 10.0f, rr.top, rr.right - 10.0f, rr.bottom),
                         fontSmallRight_.Get(), it.enabled ? th.muted : th.faint, a);
            }
            y += rowH;
        }
    }

    void drawTooltip(const search_ui::Theme& th, const std::wstring& text, D2D1_RECT_F anchor) {
        if (text.empty()) return;
        float tw = (std::min)(260.0f, measureTextWidth(text, fontSmall_.Get()) + 16.0f);
        float thh = 24.0f;
        float cx = (anchor.left + anchor.right) * 0.5f;
        float left = std::clamp(cx - tw * 0.5f, 6.0f, (std::max)(6.0f, layout_.client.right - tw - 6.0f));
        float top = anchor.bottom + 6.0f;
        if (top + thh > layout_.client.bottom - 6.0f) top = anchor.top - thh - 6.0f;
        D2D1_RECT_F tr = D2D1::RectF(left, top, left + tw, top + thh);
        fillRound(tr, 6.0f, th.ink, 0.94f * tipAlpha_);
        drawText(text, D2D1::RectF(tr.left + 8.0f, tr.top, tr.right - 8.0f, tr.bottom), fontSmallCenter_.Get(), th.ground, tipAlpha_);
    }
};

} // namespace search_chrome
