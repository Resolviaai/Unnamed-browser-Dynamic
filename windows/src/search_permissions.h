// Thread-safe per-site permissions store persisted atomically to %LOCALAPPDATA%\Search\permissions.json.
// Maps cleanly to WebView2 COREWEBVIEW2_PERMISSION_KIND / COREWEBVIEW2_PERMISSION_STATE without requiring
// WebView2.h when compiled standalone; typed overloads activate automatically when WebView2.h is included.
#pragma once
#include "search_prefs.h"
#include <shlobj_core.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#include <algorithm>
#include <ctime>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

namespace search {

enum class PermissionKind {
    Camera = 0,
    Microphone,
    Geolocation,
    Notifications,
    ClipboardRead,
    Autoplay,
    Midi,
    Popups,
    ThirdPartyCookies,
    Shield
};

enum class PermissionDecision {
    Ask = 0,
    Allow = 1,
    Deny = 2
};

struct SitePermissionRecord {
    std::wstring host;
    PermissionKind kind = PermissionKind::Notifications;
    PermissionDecision decision = PermissionDecision::Ask;
    int64_t updatedAt = 0;

    Json toJson() const;
};

namespace perm_detail {

// WebView2 supplies a serialized HTTP(S) origin. Only the manual Settings
// editor accepts a bare host, as shorthand for HTTPS on its default port.
inline std::wstring NormalizeOrigin(std::wstring_view url, bool allowBareHost = false) {
    bool tls = true;
    if (StartsWithIgnoreCaseAscii(url, L"https://")) url.remove_prefix(8);
    else if (StartsWithIgnoreCaseAscii(url, L"http://")) { tls = false; url.remove_prefix(7); }
    else if (!allowBareHost || url.find_first_of(L"/?#") != url.npos) return {};
    auto authority = url.substr(0, url.find_first_of(L"/?#"));
    if (authority.empty() || authority.size() > 270) return {};
    std::wstring origin = tls ? L"https://" : L"http://";
    if (authority.front() == L'[') {
        const auto close = authority.find(L']');
        if (close == authority.npos || authority.find(L'\0') != authority.npos) return {};
        IN6_ADDR addr{};
        wchar_t text[INET6_ADDRSTRLEN]{};
        if (InetPtonW(AF_INET6, std::wstring(authority.substr(1, close - 1)).c_str(), &addr) != 1 ||
            !InetNtopW(AF_INET6, &addr, text, INET6_ADDRSTRLEN)) return {};
        origin += L"["; origin += text; origin += L"]";
        authority.remove_prefix(close + 1);
    } else {
        const auto host = authority.substr(0, authority.find(L':'));
        if (host.empty() || host.size() > 254 || host.front() == L'.' || host.find(L"..") != host.npos) return {};
        // Accept canonical ASCII (including punycode). Keep www and final dots.
        for (wchar_t c : host) {
            if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
            if (!(c >= L'a' && c <= L'z') && !(c >= L'0' && c <= L'9') &&
                c != L'.' && c != L'-' && c != L'_') return {};
            origin += c;
        }
        authority.remove_prefix(host.size());
    }
    if (!authority.empty()) {
        if (authority.front() != L':' || authority.size() == 1) return {};
        unsigned port = 0;
        for (auto c : authority.substr(1)) {
            if (c < L'0' || c > L'9') return {};
            port = port * 10 + (c - L'0');
            if (port > 65535) return {};
        }
        if (!port) return {};
        if (port != (tls ? 443u : 80u)) origin += L":" + std::to_wstring(port);
    }
    return origin;
}

// Only HTTPS-first exceptions use host-wide matching.
inline std::wstring NormalizeHost(std::wstring_view urlOrHost) {
    while (!urlOrHost.empty() && (urlOrHost.front() == L' ' || urlOrHost.front() == L'\t'))
        urlOrHost.remove_prefix(1);
    while (!urlOrHost.empty() && (urlOrHost.back() == L' ' || urlOrHost.back() == L'\t'))
        urlOrHost.remove_suffix(1);
    if (urlOrHost.empty()) return {};
    std::wstring h;
    if (urlOrHost.find(L"://") != std::wstring_view::npos) {
        h = HostOfUrl(urlOrHost);
    } else {
        auto end = urlOrHost.find_first_of(L"/?#");
        auto sub = urlOrHost.substr(0, end == std::wstring_view::npos ? urlOrHost.size() : end);
        auto at = sub.rfind(L'@');
        if (at != std::wstring_view::npos) sub.remove_prefix(at + 1);
        if (!sub.empty() && sub.front() == L'[') {
            auto close = sub.find(L']');
            h.assign(close == std::wstring_view::npos ? sub.substr(1) : sub.substr(1, close - 1));
        } else {
            auto colon = sub.find(L':');
            h.assign(colon == std::wstring_view::npos ? sub : sub.substr(0, colon));
        }
        for (auto& ch : h) ch = static_cast<wchar_t>(std::towlower(ch));
    }
    while (!h.empty() && h.back() == L'.') h.pop_back();
    if (h.starts_with(L"www.")) h.erase(0, 4);
    return h;
}

inline int64_t NowEpochSeconds() {
    return static_cast<int64_t>(std::time(nullptr));
}

} // namespace perm_detail

inline constexpr const wchar_t* PermissionKindLabel(PermissionKind k) noexcept {
    switch (k) {
    case PermissionKind::Camera: return L"Camera";
    case PermissionKind::Microphone: return L"Microphone";
    case PermissionKind::Geolocation: return L"Location";
    case PermissionKind::Notifications: return L"Notifications";
    case PermissionKind::ClipboardRead: return L"Clipboard Read";
    case PermissionKind::Autoplay: return L"Autoplay";
    case PermissionKind::Midi: return L"MIDI Devices";
    case PermissionKind::Popups: return L"Pop-ups";
    case PermissionKind::ThirdPartyCookies: return L"Third-Party Cookies";
    case PermissionKind::Shield: return L"Shield (Ads & Trackers)";
    }
    return L"Unknown";
}

inline constexpr const char* PermissionKindKey(PermissionKind k) noexcept {
    switch (k) {
    case PermissionKind::Camera: return "camera";
    case PermissionKind::Microphone: return "microphone";
    case PermissionKind::Geolocation: return "geolocation";
    case PermissionKind::Notifications: return "notifications";
    case PermissionKind::ClipboardRead: return "clipboardRead";
    case PermissionKind::Autoplay: return "autoplay";
    case PermissionKind::Midi: return "midi";
    case PermissionKind::Popups: return "popups";
    case PermissionKind::ThirdPartyCookies: return "thirdPartyCookies";
    case PermissionKind::Shield: return "shield";
    }
    return "unknown";
}

inline std::optional<PermissionKind> ParsePermissionKindKey(std::string_view key) noexcept {
    if (key == "camera") return PermissionKind::Camera;
    if (key == "microphone") return PermissionKind::Microphone;
    if (key == "geolocation" || key == "location") return PermissionKind::Geolocation;
    if (key == "notifications") return PermissionKind::Notifications;
    if (key == "clipboardRead" || key == "clipboard") return PermissionKind::ClipboardRead;
    if (key == "autoplay") return PermissionKind::Autoplay;
    if (key == "midi") return PermissionKind::Midi;
    if (key == "popups") return PermissionKind::Popups;
    if (key == "thirdPartyCookies") return PermissionKind::ThirdPartyCookies;
    if (key == "shield") return PermissionKind::Shield;
    return std::nullopt;
}

inline constexpr const char* PermissionDecisionKey(PermissionDecision d) noexcept {
    switch (d) {
    case PermissionDecision::Ask: return "ask";
    case PermissionDecision::Allow: return "allow";
    case PermissionDecision::Deny: return "deny";
    }
    return "ask";
}

inline constexpr const wchar_t* PermissionDecisionLabel(PermissionDecision d) noexcept {
    switch (d) {
    case PermissionDecision::Ask: return L"Ask";
    case PermissionDecision::Allow: return L"Allow";
    case PermissionDecision::Deny: return L"Deny";
    }
    return L"Ask";
}

inline PermissionDecision ParsePermissionDecisionKey(std::string_view key,
                                                     PermissionDecision def = PermissionDecision::Ask) noexcept {
    if (key == "allow") return PermissionDecision::Allow;
    if (key == "deny" || key == "block") return PermissionDecision::Deny;
    if (key == "ask" || key == "default") return PermissionDecision::Ask;
    return def;
}

inline Json SitePermissionRecord::toJson() const {
    Json j = Json::makeObj();
    j.obj["host"] = Json::makeWStr(host);
    j.obj["kind"] = Json::makeStr(PermissionKindKey(kind));
    j.obj["label"] = Json::makeWStr(PermissionKindLabel(kind));
    j.obj["decision"] = Json::makeStr(PermissionDecisionKey(decision));
    j.obj["updatedAt"] = Json::makeNum(static_cast<double>(updatedAt));
    return j;
}

// Maps WebView2 SDK COREWEBVIEW2_PERMISSION_KIND numeric values without requiring WebView2.h:
//   MICROPHONE=1, CAMERA=2, GEOLOCATION=3, NOTIFICATIONS=4, CLIPBOARD_READ=6,
//   AUTOPLAY=9, MIDI_SYSTEM_EXCLUSIVE_MESSAGES=11, WINDOW_MANAGEMENT=12.
// Note: JavaScript window.open() popups fire NewWindowRequested in WebView2, NOT PermissionRequested;
// check PermissionKind::Popups directly inside your NewWindowRequested handler.
inline std::optional<PermissionKind> PermissionKindFromWebView2Int(int rawKind) noexcept {
    switch (rawKind) {
    case 1:  return PermissionKind::Microphone;
    case 2:  return PermissionKind::Camera;
    case 3:  return PermissionKind::Geolocation;
    case 4:  return PermissionKind::Notifications;
    case 6:  return PermissionKind::ClipboardRead;
    case 9:  return PermissionKind::Autoplay;
    case 11: return PermissionKind::Midi;
    default: return std::nullopt;
    }
}

inline constexpr int PermissionKindToWebView2Int(PermissionKind kind) noexcept {
    switch (kind) {
    case PermissionKind::Microphone:    return 1;
    case PermissionKind::Camera:        return 2;
    case PermissionKind::Geolocation:   return 3;
    case PermissionKind::Notifications: return 4;
    case PermissionKind::ClipboardRead: return 6;
    case PermissionKind::Autoplay:      return 9;
    case PermissionKind::Midi:          return 11;
    default:                            return 0; // UNKNOWN_PERMISSION (non-PermissionRequested policy)
    }
}

inline constexpr int PermissionDecisionToWebView2StateInt(PermissionDecision d) noexcept {
    switch (d) {
    case PermissionDecision::Ask:   return 0; // COREWEBVIEW2_PERMISSION_STATE_DEFAULT
    case PermissionDecision::Allow: return 1; // COREWEBVIEW2_PERMISSION_STATE_ALLOW
    case PermissionDecision::Deny:  return 2; // COREWEBVIEW2_PERMISSION_STATE_DENY
    }
    return 0;
}

#if defined(__ICoreWebView2_INTERFACE_DEFINED__)
inline std::optional<PermissionKind> PermissionKindFromWebView2(COREWEBVIEW2_PERMISSION_KIND k) noexcept {
    return PermissionKindFromWebView2Int(static_cast<int>(k));
}

inline COREWEBVIEW2_PERMISSION_STATE PermissionDecisionToWebView2State(PermissionDecision d) noexcept {
    return static_cast<COREWEBVIEW2_PERMISSION_STATE>(PermissionDecisionToWebView2StateInt(d));
}
#endif

class PermissionStore {
public:
    static std::filesystem::path defaultPath() {
        wchar_t buf[MAX_PATH]{};
        if (SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, buf) == S_OK) {
            return std::filesystem::path(buf) / L"Search" / L"permissions.json";
        }
        return std::filesystem::current_path() / L"SearchData" / L"permissions.json";
    }

    PermissionDecision get(std::wstring_view hostOrUrl, PermissionKind kind,
                           PermissionDecision defaultVal = PermissionDecision::Ask) const {
        std::wstring host = perm_detail::NormalizeOrigin(hostOrUrl);
        if (host.empty()) return defaultVal;
        std::shared_lock lock(mtx_);
        auto hit = entries_.find(host);
        if (hit == entries_.end()) return defaultVal;
        auto kit = hit->second.find(kind);
        return kit == hit->second.end() ? defaultVal : kit->second.decision;
    }

    bool set(std::wstring_view hostOrUrl, PermissionKind kind, PermissionDecision decision) {
        std::wstring host = perm_detail::NormalizeOrigin(hostOrUrl);
        if (host.empty()) return false;
        std::unique_lock lock(mtx_);
        entries_[host][kind] = Entry{decision, perm_detail::NowEpochSeconds()};
        return true;
    }

    // Removes an explicit override so future get() calls fall back to defaultVal.
    bool reset(std::wstring_view hostOrUrl, PermissionKind kind) {
        std::wstring host = perm_detail::NormalizeOrigin(hostOrUrl);
        if (host.empty()) return false;
        std::unique_lock lock(mtx_);
        auto hit = entries_.find(host);
        if (hit == entries_.end()) return false;
        size_t erased = hit->second.erase(kind);
        if (hit->second.empty()) entries_.erase(hit);
        return erased > 0;
    }

    bool removeHost(std::wstring_view hostOrUrl) {
        const auto origin = perm_detail::NormalizeOrigin(hostOrUrl);
        std::unique_lock lock(mtx_);
        if (!origin.empty()) return entries_.erase(origin) > 0;
        return httpAllowedHosts_.erase(perm_detail::NormalizeHost(hostOrUrl)) > 0;
    }

    std::vector<SitePermissionRecord> listAll() const {
        std::shared_lock lock(mtx_);
        std::vector<SitePermissionRecord> out;
        for (const auto& [host, map] : entries_) {
            for (const auto& [kind, e] : map) {
                out.push_back(SitePermissionRecord{host, kind, e.decision, e.updatedAt});
            }
        }
        return out;
    }

    std::vector<SitePermissionRecord> listForHost(std::wstring_view hostOrUrl) const {
        std::wstring host = perm_detail::NormalizeOrigin(hostOrUrl);
        std::vector<SitePermissionRecord> out;
        if (host.empty()) return out;
        std::shared_lock lock(mtx_);
        auto hit = entries_.find(host);
        if (hit == entries_.end()) return out;
        for (const auto& [kind, e] : hit->second) {
            out.push_back(SitePermissionRecord{host, kind, e.decision, e.updatedAt});
        }
        return out;
    }

    void clearAll() {
        std::unique_lock lock(mtx_);
        entries_.clear();
        httpAllowedHosts_.clear();
    }

    size_t hostCount() const {
        std::shared_lock lock(mtx_);
        return entries_.size();
    }

    size_t ruleCount() const {
        std::shared_lock lock(mtx_);
        size_t total = 0;
        for (const auto& [host, map] : entries_) total += map.size();
        return total;
    }

    // HTTPS-first downgrade exception tracking
    void allowHttpForHost(std::wstring_view hostOrUrl, bool allow = true) {
        std::wstring host = perm_detail::NormalizeHost(hostOrUrl);
        if (host.empty()) return;
        std::unique_lock lock(mtx_);
        if (allow) httpAllowedHosts_.insert(std::move(host));
        else httpAllowedHosts_.erase(host);
    }

    bool isHttpAllowed(std::wstring_view hostOrUrl) const {
        std::wstring host = perm_detail::NormalizeHost(hostOrUrl);
        if (host.empty()) return false;
        std::shared_lock lock(mtx_);
        return httpAllowedHosts_.contains(host);
    }

    std::vector<std::wstring> listHttpAllowedHosts() const {
        std::shared_lock lock(mtx_);
        return std::vector<std::wstring>(httpAllowedHosts_.begin(), httpAllowedHosts_.end());
    }

    void clearHttpExceptions() {
        std::unique_lock lock(mtx_);
        httpAllowedHosts_.clear();
    }

    Json toJson() const {
        std::shared_lock lock(mtx_);
        Json root = Json::makeObj();
        root.obj["version"] = Json::makeNum(2);

        Json sites = Json::makeObj();
        for (const auto& [host, kinds] : entries_) {
            Json kObj = Json::makeObj();
            for (const auto& [kind, e] : kinds) {
                Json rec = Json::makeObj();
                rec.obj["decision"] = Json::makeStr(PermissionDecisionKey(e.decision));
                rec.obj["updatedAt"] = Json::makeNum(static_cast<double>(e.updatedAt));
                kObj.obj[PermissionKindKey(kind)] = std::move(rec);
            }
            sites.obj[WideToUtf8(host)] = std::move(kObj);
        }
        root.obj["sites"] = std::move(sites);

        Json httpArr = Json::makeArr();
        for (const auto& h : httpAllowedHosts_) httpArr.arr.push_back(Json::makeWStr(h));
        root.obj["httpAllowed"] = std::move(httpArr);
        return root;
    }

    bool fromJson(const Json& root) {
        if (root.type != Json::Obj) return false;
        std::map<std::wstring, std::map<PermissionKind, Entry>> parsedEntries;
        std::set<std::wstring> parsedHttp;
        const bool legacy = root.getNum("version", 1) == 1;
        if (!legacy && root.getNum("version", 1) != 2) return false;

        if (const Json* sites = root.get("sites"); sites && sites->type == Json::Obj) {
            for (const auto& [rawHost, kinds] : sites->obj) {
                if (kinds.type != Json::Obj) continue;
                std::wstring host = perm_detail::NormalizeOrigin(Utf8ToWide(rawHost), legacy);
                if (host.empty()) continue;
                for (const auto& [kStr, val] : kinds.obj) {
                    auto kind = ParsePermissionKindKey(kStr);
                    if (!kind) continue;
                    PermissionDecision dec = PermissionDecision::Ask;
                    int64_t ts = 0;
                    if (val.type == Json::Str) {
                        dec = ParsePermissionDecisionKey(val.str);
                    } else if (val.type == Json::Obj) {
                        dec = ParsePermissionDecisionKey(val.getStr("decision", "ask"));
                        ts = static_cast<int64_t>(val.getNum("updatedAt", 0));
                    } else {
                        continue;
                    }
                    // Old host keys lost scheme, port and www. Never infer a grant.
                    if (!legacy || dec == PermissionDecision::Deny)
                        parsedEntries[host][*kind] = Entry{dec, ts};
                }
            }
        }

        if (const Json* httpArr = root.get("httpAllowed"); httpArr && httpArr->type == Json::Arr) {
            for (const auto& item : httpArr->arr) {
                if (item.type == Json::Str) {
                    std::wstring h = perm_detail::NormalizeHost(Utf8ToWide(item.str));
                    if (!h.empty()) parsedHttp.insert(std::move(h));
                }
            }
        }

        std::unique_lock lock(mtx_);
        entries_ = std::move(parsedEntries);
        httpAllowedHosts_ = std::move(parsedHttp);
        return true;
    }

    bool load(const std::filesystem::path& file) {
        std::string txt;
        if (!ReadFileAll(file, txt) || txt.empty()) return false;
        Json j;
        if (!Json::parse(txt, j)) return false;
        return fromJson(j);
    }

    bool load() { return load(defaultPath()); }

    bool save(const std::filesystem::path& file) const {
        return WriteFileAtomic(file, toJson().dump());
    }

    bool save() const { return save(defaultPath()); }

private:
    struct Entry {
        PermissionDecision decision = PermissionDecision::Ask;
        int64_t updatedAt = 0;
    };

    mutable std::shared_mutex mtx_;
    std::map<std::wstring, std::map<PermissionKind, Entry>> entries_;
    std::set<std::wstring> httpAllowedHosts_;
};

} // namespace search
