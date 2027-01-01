// Persistent local stores for Search for Windows:
// AsyncWriter (coalescing background atomic writes), Spaces, Tab Groups, Session,
// Bookmarks (folder tree + Netscape HTML import/export + Chromium JSON import/export),
// History (O(1) index + frecency cap + compact NDJSON journal), Curtain (hidden rules),
// Downloads, Archive, Autocomplete engine, and legacy DPAPI VaultStore.
//
// VAULT MIGRATION NOTE:
// VaultEntry and VaultStore below remain untouched/compilable until host-integrator
// swaps #include "search_vault.h" into main.cpp. search_vault.h provides the hardened
// replacement (search::HardenedVaultStore, PasswordMeta, self-zeroing VaultSecret,
// BCryptGenRandom generator, httpClearOnly guard, HelloStatus enum, passwords.never).
#pragma once
#include "search_prefs.h"
#include "search_profiles.h"
#include <wincrypt.h>
#include <webauthn.h>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <functional>
#include <mutex>
#include <random>
#include <set>
#include <thread>
#include <unordered_map>

#pragma comment(lib, "crypt32.lib")

namespace search {

inline std::wstring NewUuid() {
    GUID g{};
    if (FAILED(CoCreateGuid(&g))) {
        static std::atomic<uint64_t> s_seq{1};
        std::random_device rd;
        uint64_t hi = ((uint64_t)rd() << 32) ^ (uint64_t)GetTickCount64();
        uint64_t lo = ((uint64_t)GetCurrentProcessId() << 32) ^ s_seq.fetch_add(1, std::memory_order_relaxed);
        wchar_t buf[64]{};
        swprintf_s(buf, L"%08x-%04x-%04x-%04x-%012llx",
                   (unsigned)(hi >> 32), (unsigned)((hi >> 16) & 0xFFFF),
                   (unsigned)(hi & 0xFFFF), (unsigned)((lo >> 48) & 0xFFFF),
                   (unsigned long long)(lo & 0xFFFFFFFFFFFFULL));
        return buf;
    }
    wchar_t buf[64]{};
    swprintf_s(buf, L"%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
               g.Data1, g.Data2, g.Data3, g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
               g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return buf;
}

inline int64_t NowEpoch() {
    return (int64_t)std::time(nullptr);
}

// ------------------------------------------------------------------ AsyncWriter (BUG-06)
// Background coalescing debounced writer so UI thread NEVER blocks on SaveHistory() / SaveSession().
class AsyncWriter {
public:
    AsyncWriter() : worker_([this]() { run(); }) {}

    ~AsyncWriter() {
        flushAndStop();
    }

    AsyncWriter(const AsyncWriter&) = delete;
    AsyncWriter& operator=(const AsyncWriter&) = delete;

    void schedule(const std::filesystem::path& path, std::string data, uint32_t delayMs = 350) {
        if (path.empty()) return;
        auto due = std::chrono::steady_clock::now() + std::chrono::milliseconds(delayMs);
        std::wstring key = ToLowerCopy(path.wstring());
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (stopping_) return;
            auto& slot = pending_[key];
            slot.path = path;
            slot.data = std::move(data);
            slot.due = due;
        }
        cv_.notify_one();
    }

    void flushNow() {
        std::vector<Pending> batch;
        {
            std::unique_lock<std::mutex> lock(mu_);
            if (stopping_) return;
            flushRequested_ = true;
            uint64_t targetGen = flushGen_ + 1;
            flushGen_ = targetGen;
            cv_.notify_one();
            doneCv_.wait(lock, [&]() { return completedFlushGen_ >= targetGen || stopped_; });
        }
    }

    size_t pendingCount() const {
        std::lock_guard<std::mutex> lock(mu_);
        return pending_.size();
    }

    uint64_t completedWrites() const noexcept { return writeCount_.load(std::memory_order_relaxed); }
    uint64_t failedWrites() const noexcept { return failCount_.load(std::memory_order_relaxed); }

private:
    struct Pending {
        std::filesystem::path path;
        std::string data;
        std::chrono::steady_clock::time_point due;
    };

    void flushAndStop() {
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (stopping_) return;
            stopping_ = true;
        }
        cv_.notify_one();
        if (worker_.joinable()) worker_.join();
    }

    void run() {
        for (;;) {
            std::vector<Pending> ready;
            uint64_t servingFlushGen = 0;
            {
                std::unique_lock<std::mutex> lock(mu_);
                for (;;) {
                    if (stopping_ || flushRequested_) {
                        for (auto& [_, p] : pending_) ready.push_back(std::move(p));
                        pending_.clear();
                        if (flushRequested_) {
                            servingFlushGen = flushGen_;
                            flushRequested_ = false;
                        }
                        break;
                    }
                    if (pending_.empty()) {
                        cv_.wait(lock);
                        continue;
                    }
                    auto now = std::chrono::steady_clock::now();
                    auto earliest = now + std::chrono::hours(24);
                    for (auto it = pending_.begin(); it != pending_.end(); ) {
                        if (it->second.due <= now) {
                            ready.push_back(std::move(it->second));
                            it = pending_.erase(it);
                        } else {
                            if (it->second.due < earliest) earliest = it->second.due;
                            ++it;
                        }
                    }
                    if (!ready.empty()) break;
                    cv_.wait_until(lock, earliest);
                }
            }

            for (const auto& item : ready) {
                if (WriteFileAtomic(item.path, item.data)) {
                    writeCount_.fetch_add(1, std::memory_order_relaxed);
                } else {
                    failCount_.fetch_add(1, std::memory_order_relaxed);
                }
            }

            bool exitNow = false;
            {
                std::lock_guard<std::mutex> lock(mu_);
                if (servingFlushGen > completedFlushGen_) {
                    completedFlushGen_ = servingFlushGen;
                    doneCv_.notify_all();
                }
                if (stopping_ && pending_.empty()) {
                    stopped_ = true;
                    doneCv_.notify_all();
                    exitNow = true;
                }
            }
            if (exitNow) break;
        }
    }

    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::condition_variable doneCv_;
    std::map<std::wstring, Pending> pending_;
    bool stopping_ = false;
    bool stopped_ = false;
    bool flushRequested_ = false;
    uint64_t flushGen_ = 0;
    uint64_t completedFlushGen_ = 0;
    std::atomic<uint64_t> writeCount_{0};
    std::atomic<uint64_t> failCount_{0};
    std::thread worker_;
};

// ------------------------------------------------------------------ Spaces (Spaces.swift)
struct Space {
    std::wstring id;
    std::wstring name;
    int colour = 0; // 0..5 matching kSpaceColours
    bool isFirst = false;

    Json toJson() const {
        Json j = Json::makeObj();
        j.obj["id"] = Json::makeWStr(id);
        j.obj["name"] = Json::makeWStr(name);
        j.obj["colour"] = Json::makeNum(colour);
        j.obj["isFirst"] = Json::makeBool(isFirst);
        return j;
    }
};

struct SpaceStore {
    std::vector<Space> spaces;
    std::wstring activeSpaceId = L"00000000-0000-0000-0000-000000000001";

    void ensureDefault() {
        if (spaces.empty()) {
            spaces.push_back({L"00000000-0000-0000-0000-000000000001", L"Personal", 0, true});
            spaces.push_back({L"00000000-0000-0000-0000-000000000002", L"Work", 1, false});
        }
        bool found = false;
        for (const auto& s : spaces) if (s.id == activeSpaceId) { found = true; break; }
        if (!found) activeSpaceId = spaces.front().id;
    }
    const Space* active() const {
        for (const auto& s : spaces) if (s.id == activeSpaceId) return &s;
        return spaces.empty() ? nullptr : &spaces.front();
    }
    const Space* findById(std::wstring_view id) const {
        for (const auto& s : spaces) if (s.id == id) return &s;
        return nullptr;
    }
    // Switch the active space. False (and no change) for an unknown id, so a
    // stale or forged id can never strand the UI on a space that does not exist.
    bool activate(std::wstring_view id) {
        if (!findById(id)) return false;
        activeSpaceId = std::wstring(id);
        return true;
    }
    bool removeById(std::wstring_view id) {
        size_t before = spaces.size();
        spaces.erase(std::remove_if(spaces.begin(), spaces.end(),
                     [&](const Space& s) { return !s.isFirst && s.id == id; }), spaces.end());
        ensureDefault();
        return spaces.size() != before;
    }
    void load(const std::filesystem::path& file) {
        std::string txt;
        if (ReadFileAll(file, txt)) {
            Json j;
            if (Json::parse(txt, j) && j.type == Json::Obj) {
                activeSpaceId = j.getWStr("active", activeSpaceId);
                if (auto* arr = j.get("spaces"); arr && arr->type == Json::Arr) {
                    spaces.clear();
                    for (const auto& item : arr->arr) {
                        if (item.type == Json::Obj) {
                            spaces.push_back({
                                item.getWStr("id", NewUuid()),
                                item.getWStr("name", L"Space"),
                                std::clamp(item.getInt("colour", 0), 0, 5),
                                item.getBool("isFirst", false)
                            });
                        }
                    }
                }
            }
        }
        ensureDefault();
    }
    bool save(const std::filesystem::path& file) const {
        Json j = Json::makeObj();
        j.obj["active"] = Json::makeWStr(activeSpaceId);
        Json arr = Json::makeArr();
        for (const auto& s : spaces) arr.arr.push_back(s.toJson());
        j.obj["spaces"] = std::move(arr);
        return WriteFileAtomic(file, j.dump());
    }
};

// ------------------------------------------------------------------ Tab Groups (TabGroup.swift)
struct TabGroup {
    std::wstring id;
    std::wstring name;
    int colour = 1;       // 0..5 matching kSpaceColours
    bool collapsed = false;
    std::wstring spaceId;
    int64_t order = 0;

    static int chromeNumber(std::wstring_view groupId) noexcept {
        uint32_t hash = 2166136261u;
        for (wchar_t c : groupId) {
            hash = (hash ^ (uint32_t)(c & 0xFF)) * 16777619u;
        }
        int n = (int)(hash & 0x7FFFFFFFu);
        return n == 0 ? 1 : n;
    }

    Json toJson() const {
        Json j = Json::makeObj();
        j.obj["id"] = Json::makeWStr(id);
        j.obj["name"] = Json::makeWStr(name);
        j.obj["colour"] = Json::makeNum(colour);
        j.obj["collapsed"] = Json::makeBool(collapsed);
        if (!spaceId.empty()) j.obj["spaceId"] = Json::makeWStr(spaceId);
        if (order != 0) j.obj["order"] = Json::makeNum((double)order);
        return j;
    }

    static TabGroup fromJson(const Json& j) {
        TabGroup g;
        g.id = j.getWStr("id", NewUuid());
        g.name = j.getWStr("name", L"Group");
        g.colour = std::clamp(j.getInt("colour", 1), 0, 5);
        g.collapsed = j.getBool("collapsed", false);
        g.spaceId = j.getWStr("spaceId");
        g.order = j.getInt64("order", 0);
        return g;
    }
};

struct TabGroupStore {
    std::vector<TabGroup> groups;

    TabGroup& create(const std::wstring& spaceId, const std::wstring& name, int colour = 1) {
        TabGroup g;
        g.id = NewUuid();
        g.name = name.empty() ? L"Group" : name;
        g.colour = std::clamp(colour, 0, 5);
        g.collapsed = false;
        g.spaceId = spaceId;
        g.order = (int64_t)groups.size();
        groups.push_back(std::move(g));
        return groups.back();
    }

    TabGroup* findById(std::wstring_view id) {
        for (auto& g : groups) if (g.id == id) return &g;
        return nullptr;
    }
    const TabGroup* findById(std::wstring_view id) const {
        for (const auto& g : groups) if (g.id == id) return &g;
        return nullptr;
    }

    std::vector<const TabGroup*> inSpace(std::wstring_view spaceId) const {
        std::vector<const TabGroup*> out;
        for (const auto& g : groups) if (g.spaceId == spaceId) out.push_back(&g);
        std::sort(out.begin(), out.end(), [](const auto* a, const auto* b) { return a->order < b->order; });
        return out;
    }

    bool rename(std::wstring_view id, std::wstring_view newName) {
        auto* g = findById(id);
        if (!g || newName.empty()) return false;
        g->name = std::wstring(newName);
        return true;
    }
    bool setColour(std::wstring_view id, int colour) {
        auto* g = findById(id);
        if (!g) return false;
        g->colour = std::clamp(colour, 0, 5);
        return true;
    }
    bool setCollapsed(std::wstring_view id, bool collapsed) {
        auto* g = findById(id);
        if (!g) return false;
        g->collapsed = collapsed;
        return true;
    }
    bool toggleCollapsed(std::wstring_view id) {
        auto* g = findById(id);
        if (!g) return false;
        g->collapsed = !g->collapsed;
        return true;
    }
    bool remove(std::wstring_view id) {
        size_t before = groups.size();
        groups.erase(std::remove_if(groups.begin(), groups.end(),
                     [&](const TabGroup& g) { return g.id == id; }), groups.end());
        return groups.size() != before;
    }
    void removeSpace(std::wstring_view spaceId) {
        groups.erase(std::remove_if(groups.begin(), groups.end(),
                     [&](const TabGroup& g) { return g.spaceId == spaceId; }), groups.end());
    }

    Json toJson() const {
        Json arr = Json::makeArr();
        for (const auto& g : groups) arr.arr.push_back(g.toJson());
        return arr;
    }
    void fromJson(const Json& arr) {
        if (arr.type != Json::Arr) return;
        groups.clear();
        for (const auto& item : arr.arr) {
            if (item.type == Json::Obj) groups.push_back(TabGroup::fromJson(item));
        }
    }
    void load(const std::filesystem::path& file) {
        std::string txt;
        if (!ReadFileAll(file, txt)) return;
        Json j;
        if (Json::parse(txt, j) && j.type == Json::Arr) fromJson(j);
    }
    bool save(const std::filesystem::path& file) const {
        return WriteFileAtomic(file, toJson().dump());
    }
};

// Structured session snapshot (persists tabs + TabGroups + split state inside session.json).
struct SessionTabRecord {
    std::wstring url;
    std::wstring title;
    bool pinned = false;
    std::wstring spaceId;
    std::wstring groupId;
    int64_t lastActiveEpoch = 0;

    Json toJson() const {
        Json j = Json::makeObj();
        j.obj["url"] = Json::makeWStr(url);
        if (!title.empty()) j.obj["title"] = Json::makeWStr(title);
        if (pinned) j.obj["pinned"] = Json::makeBool(true);
        if (!spaceId.empty()) j.obj["spaceId"] = Json::makeWStr(spaceId);
        if (!groupId.empty()) j.obj["groupId"] = Json::makeWStr(groupId);
        if (lastActiveEpoch > 0) j.obj["lastActive"] = Json::makeNum((double)lastActiveEpoch);
        return j;
    }
    static SessionTabRecord fromJson(const Json& j) {
        SessionTabRecord r;
        r.url = j.getWStr("url", L"about:blank");
        r.title = j.getWStr("title");
        r.pinned = j.getBool("pinned", false);
        r.spaceId = j.getWStr("spaceId");
        r.groupId = j.getWStr("groupId");
        r.lastActiveEpoch = j.getInt64("lastActive", 0);
        return r;
    }
};

struct SessionSnapshot {
    std::vector<SessionTabRecord> tabs;
    TabGroupStore groups;
    int activeIndex = 0;
    std::wstring splitLayout = L"vertical";
    double splitRatioX = 0.5;
    double splitRatioY = 0.5;
    std::vector<int> splitTabIndices;

    Json toJson() const {
        Json j = Json::makeObj();
        Json tArr = Json::makeArr();
        for (const auto& t : tabs) tArr.arr.push_back(t.toJson());
        j.obj["tabs"] = std::move(tArr);
        if (!groups.groups.empty()) j.obj["groups"] = groups.toJson();
        j.obj["active"] = Json::makeNum(activeIndex);
        if (!splitTabIndices.empty()) {
            j.obj["splitLayout"] = Json::makeWStr(splitLayout);
            j.obj["splitRatioX"] = Json::makeNum(splitRatioX);
            j.obj["splitRatioY"] = Json::makeNum(splitRatioY);
            Json sArr = Json::makeArr();
            for (int idx : splitTabIndices) sArr.arr.push_back(Json::makeNum(idx));
            j.obj["splitTabs"] = std::move(sArr);
        }
        return j;
    }

    bool load(const std::filesystem::path& file) {
        std::string txt;
        if (!ReadFileAll(file, txt)) return false;
        Json j;
        if (!Json::parse(txt, j) || j.type != Json::Obj) return false;
        tabs.clear();
        if (auto* arr = j.get("tabs"); arr && arr->type == Json::Arr) {
            for (const auto& item : arr->arr) {
                if (item.type == Json::Obj) tabs.push_back(SessionTabRecord::fromJson(item));
            }
        }
        if (auto* gr = j.get("groups"); gr && gr->type == Json::Arr) groups.fromJson(*gr);
        else groups.groups.clear();
        activeIndex = std::clamp(j.getInt("active", 0), 0, tabs.empty() ? 0 : (int)tabs.size() - 1);
        splitLayout = j.getWStr("splitLayout", L"vertical");
        splitRatioX = std::clamp(j.getNum("splitRatioX", 0.5), 0.15, 0.85);
        splitRatioY = std::clamp(j.getNum("splitRatioY", 0.5), 0.15, 0.85);
        splitTabIndices.clear();
        if (auto* st = j.get("splitTabs"); st && st->type == Json::Arr) {
            for (const auto& v : st->arr) {
                if (v.type == Json::Num) splitTabIndices.push_back((int)std::llround(v.num));
            }
        }
        return true;
    }

    bool save(const std::filesystem::path& file) const {
        return WriteFileAtomic(file, toJson().dump());
    }
    void saveAsync(AsyncWriter& writer, const std::filesystem::path& file, uint32_t delayMs = 250) const {
        writer.schedule(file, toJson().dump(), delayMs);
    }
};

// ------------------------------------------------------------------ HTML Helpers (Netscape Bookmarks)
namespace detail {
inline std::string HtmlEscapeUtf8(std::wstring_view ws) {
    std::string s = WideToUtf8(ws);
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&#39;"; break;
        default: out.push_back(c); break;
        }
    }
    return out;
}

inline void AppendCodePointUtf8(std::string& dst, uint32_t cp) {
    if (cp < 0x80) dst.push_back((char)cp);
    else if (cp < 0x800) {
        dst.push_back((char)(0xC0 | (cp >> 6)));
        dst.push_back((char)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        dst.push_back((char)(0xE0 | (cp >> 12)));
        dst.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        dst.push_back((char)(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        dst.push_back((char)(0xF0 | (cp >> 18)));
        dst.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
        dst.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        dst.push_back((char)(0x80 | (cp & 0x3F)));
    }
}

inline std::wstring HtmlUnescapeToWide(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '&') {
            auto semi = s.find(';', i + 1);
            if (semi != std::string_view::npos && semi - i <= 12) {
                auto ent = s.substr(i + 1, semi - i - 1);
                if (ent == "amp") { out.push_back('&'); i = semi; continue; }
                if (ent == "lt") { out.push_back('<'); i = semi; continue; }
                if (ent == "gt") { out.push_back('>'); i = semi; continue; }
                if (ent == "quot") { out.push_back('"'); i = semi; continue; }
                if (ent == "apos") { out.push_back('\''); i = semi; continue; }
                if (ent.size() >= 2 && ent[0] == '#') {
                    uint32_t cp = 0;
                    bool ok = true;
                    if (ent[1] == 'x' || ent[1] == 'X') {
                        for (size_t k = 2; k < ent.size(); ++k) {
                            char c = ent[k];
                            cp <<= 4;
                            if (c >= '0' && c <= '9') cp |= (uint32_t)(c - '0');
                            else if (c >= 'a' && c <= 'f') cp |= (uint32_t)(c - 'a' + 10);
                            else if (c >= 'A' && c <= 'F') cp |= (uint32_t)(c - 'A' + 10);
                            else { ok = false; break; }
                        }
                    } else {
                        for (size_t k = 1; k < ent.size(); ++k) {
                            char c = ent[k];
                            if (c < '0' || c > '9') { ok = false; break; }
                            cp = cp * 10u + (uint32_t)(c - '0');
                        }
                    }
                    if (ok && cp > 0 && cp <= 0x10FFFF) {
                        AppendCodePointUtf8(out, cp);
                        i = semi;
                        continue;
                    }
                }
            }
        }
        out.push_back(s[i]);
    }
    return Utf8ToWide(out);
}

inline std::string_view TrimAscii(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.remove_suffix(1);
    return s;
}

inline size_t FindCaseInsensitiveAscii(std::string_view hay, std::string_view needle, size_t start = 0) noexcept {
    if (needle.empty() || start + needle.size() > hay.size()) return std::string_view::npos;
    for (size_t i = start; i + needle.size() <= hay.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            unsigned char a = (unsigned char)hay[i + j];
            unsigned char b = (unsigned char)needle[j];
            if (a >= 'A' && a <= 'Z') a = (unsigned char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (unsigned char)(b + 32);
            if (a != b) { match = false; break; }
        }
        if (match) return i;
    }
    return std::string_view::npos;
}

inline bool ExtractHtmlAttr(std::string_view tag, std::string_view attrName, std::string_view& outVal) noexcept {
    size_t pos = 0;
    while ((pos = FindCaseInsensitiveAscii(tag, attrName, pos)) != std::string_view::npos) {
        if (pos > 0 && std::isalnum((unsigned char)tag[pos - 1])) { pos += attrName.size(); continue; }
        size_t after = pos + attrName.size();
        while (after < tag.size() && (tag[after] == ' ' || tag[after] == '\t')) ++after;
        if (after >= tag.size() || tag[after] != '=') { pos = after; continue; }
        ++after;
        while (after < tag.size() && (tag[after] == ' ' || tag[after] == '\t')) ++after;
        if (after >= tag.size()) return false;
        if (tag[after] == '"' || tag[after] == '\'') {
            char q = tag[after++];
            size_t end = tag.find(q, after);
            if (end == std::string_view::npos) return false;
            outVal = tag.substr(after, end - after);
            return true;
        }
        size_t end = tag.find_first_of(" \t\r\n>", after);
        outVal = tag.substr(after, end == std::string_view::npos ? tag.size() - after : end - after);
        return true;
    }
    return false;
}

inline std::string CompactEscape(std::wstring_view ws) {
    std::string s = WideToUtf8(ws);
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '\t') out += "\\t";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else out.push_back(c);
    }
    return out;
}

inline std::wstring CompactUnescape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            char e = s[++i];
            if (e == '\\') out.push_back('\\');
            else if (e == 't') out.push_back('\t');
            else if (e == 'n') out.push_back('\n');
            else if (e == 'r') out.push_back('\r');
            else { out.push_back('\\'); out.push_back(e); }
        } else {
            out.push_back(s[i]);
        }
    }
    return Utf8ToWide(out);
}

inline bool AsciiContainsTokenCI(std::wstring_view hay, std::wstring_view needle) noexcept {
    if (needle.empty()) return true;
    if (needle.size() > hay.size()) return false;
    for (size_t i = 0; i + needle.size() <= hay.size(); ++i) {
        bool ok = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            wchar_t a = hay[i + j];
            wchar_t b = needle[j];
            if (a >= L'A' && a <= L'Z') a = (wchar_t)(a + 32);
            else if (a >= 128) a = (wchar_t)std::towlower(a);
            if (b >= L'A' && b <= L'Z') b = (wchar_t)(b + 32);
            else if (b >= 128) b = (wchar_t)std::towlower(b);
            if (a != b) { ok = false; break; }
        }
        if (ok) return true;
    }
    return false;
}

inline bool AllWordsMatchCI(std::wstring_view hay, const std::vector<std::wstring_view>& words) noexcept {
    for (auto w : words) {
        if (!AsciiContainsTokenCI(hay, w)) return false;
    }
    return true;
}

inline std::vector<std::wstring_view> SplitWords(std::wstring_view s) {
    std::vector<std::wstring_view> words;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && std::iswspace(s[i])) ++i;
        if (i >= s.size()) break;
        size_t start = i;
        while (i < s.size() && !std::iswspace(s[i])) ++i;
        words.push_back(s.substr(start, i - start));
    }
    return words;
}

inline std::wstring StripUrlCredsAndFragment(std::wstring_view url) {
    auto schemeEnd = url.find(L"://");
    if (schemeEnd == std::wstring_view::npos) return std::wstring(url);
    auto hash = url.find(L'#', schemeEnd + 3);
    std::wstring_view noFrag = (hash == std::wstring_view::npos) ? url : url.substr(0, hash);
    size_t authStart = schemeEnd + 3;
    size_t authEnd = noFrag.find_first_of(L"/?", authStart);
    auto auth = noFrag.substr(authStart, authEnd == std::wstring_view::npos ? noFrag.size() - authStart : authEnd - authStart);
    auto at = auth.rfind(L'@');
    if (at == std::wstring_view::npos) return std::wstring(noFrag);
    std::wstring out;
    out.reserve(noFrag.size() - (at + 1));
    out.append(noFrag.substr(0, authStart));
    out.append(auth.substr(at + 1));
    if (authEnd != std::wstring_view::npos) out.append(noFrag.substr(authEnd));
    return out;
}

inline std::wstring CanonicalHistoryKey(std::wstring_view url) {
    std::wstring clean = StripUrlCredsAndFragment(url);
    auto schemeEnd = clean.find(L"://");
    if (schemeEnd != std::wstring::npos) {
        for (size_t i = 0; i < schemeEnd; ++i) clean[i] = (wchar_t)std::towlower(clean[i]);
        size_t hostStart = schemeEnd + 3;
        size_t hostEnd = clean.find_first_of(L"/?", hostStart);
        size_t limit = hostEnd == std::wstring::npos ? clean.size() : hostEnd;
        for (size_t i = hostStart; i < limit; ++i) clean[i] = (wchar_t)std::towlower(clean[i]);
        auto queryPos = clean.find(L'?', hostStart);
        size_t pathEnd = queryPos == std::wstring::npos ? clean.size() : queryPos;
        while (pathEnd > hostEnd && hostEnd != std::wstring::npos && clean[pathEnd - 1] == L'/') {
            clean.erase(pathEnd - 1, 1);
            --pathEnd;
        }
    }
    return clean;
}
} // namespace detail

// ------------------------------------------------------------------ Bookmarks (Bookmarks.swift)
struct BookmarkFolder {
    std::wstring id;
    std::wstring parentId; // empty = root
    std::wstring name;
    int64_t order = 0;

    Json toJson() const {
        Json j = Json::makeObj();
        j.obj["id"] = Json::makeWStr(id);
        if (!parentId.empty()) j.obj["parentId"] = Json::makeWStr(parentId);
        j.obj["name"] = Json::makeWStr(name);
        if (order != 0) j.obj["order"] = Json::makeNum((double)order);
        return j;
    }
    static BookmarkFolder fromJson(const Json& j) {
        BookmarkFolder f;
        f.id = j.getWStr("id", NewUuid());
        f.parentId = j.getWStr("parentId");
        f.name = j.getWStr("name", L"Folder");
        f.order = j.getInt64("order", 0);
        return f;
    }
};

struct BookmarkItem {
    std::wstring id;
    std::wstring title;
    std::wstring url;
    std::wstring folder;   // readable path e.g. "Dev / Docs" (kept for UI compatibility)
    std::wstring folderId; // optional link to BookmarkFolder::id

    Json toJson() const {
        Json j = Json::makeObj();
        j.obj["id"] = Json::makeWStr(id);
        j.obj["title"] = Json::makeWStr(title);
        j.obj["url"] = Json::makeWStr(url);
        if (!folder.empty()) j.obj["folder"] = Json::makeWStr(folder);
        if (!folderId.empty()) j.obj["folderId"] = Json::makeWStr(folderId);
        return j;
    }
};

struct BookmarkStore {
    std::vector<BookmarkItem> items;
    std::vector<BookmarkFolder> folders;

    bool contains(const std::wstring& url) const {
        for (const auto& b : items) if (b.url == url) return true;
        return false;
    }

    BookmarkFolder* findFolderById(std::wstring_view id) {
        for (auto& f : folders) if (f.id == id) return &f;
        return nullptr;
    }
    const BookmarkFolder* findFolderById(std::wstring_view id) const {
        for (const auto& f : folders) if (f.id == id) return &f;
        return nullptr;
    }

    BookmarkFolder& ensureFolderPath(std::wstring_view path) {
        std::wstring parentId;
        size_t pos = 0;
        BookmarkFolder* cur = nullptr;
        while (pos <= path.size()) {
            auto sep = path.find(L" / ", pos);
            std::wstring_view part = (sep == std::wstring_view::npos) ? path.substr(pos) : path.substr(pos, sep - pos);
            pos = (sep == std::wstring_view::npos) ? path.size() + 1 : sep + 3;
            while (!part.empty() && std::iswspace(part.front())) part.remove_prefix(1);
            while (!part.empty() && std::iswspace(part.back())) part.remove_suffix(1);
            if (part.empty()) continue;

            cur = nullptr;
            for (auto& f : folders) {
                if (f.parentId == parentId && f.name == part) { cur = &f; break; }
            }
            if (!cur) {
                BookmarkFolder nf{NewUuid(), parentId, std::wstring(part), (int64_t)folders.size()};
                folders.push_back(std::move(nf));
                cur = &folders.back();
            }
            parentId = cur->id;
        }
        return *cur;
    }

    std::wstring addFolder(const std::wstring& name, const std::wstring& parentId = L"") {
        if (name.empty()) return {};
        for (const auto& f : folders) {
            if (f.parentId == parentId && f.name == name) return f.id;
        }
        std::wstring id = NewUuid();
        folders.push_back({id, parentId, name, (int64_t)folders.size()});
        return id;
    }

    bool renameFolder(std::wstring_view id, const std::wstring& newName) {
        auto* f = findFolderById(id);
        if (!f || newName.empty()) return false;
        f->name = newName;
        // Refresh cached readable folder path on affected bookmarks
        for (auto& b : items) {
            if (!b.folderId.empty()) b.folder = folderPath(b.folderId);
        }
        return true;
    }

    std::wstring folderPath(std::wstring_view folderId) const {
        std::vector<std::wstring> chain;
        std::wstring cur(folderId);
        for (int guard = 0; guard < 16 && !cur.empty(); ++guard) {
            const auto* f = findFolderById(cur);
            if (!f) break;
            chain.push_back(f->name);
            cur = f->parentId;
        }
        std::wstring out;
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            if (!out.empty()) out += L" / ";
            out += *it;
        }
        return out;
    }

    bool removeFolder(std::wstring_view id, bool deleteItems = false) {
        std::vector<std::wstring> doomed{std::wstring(id)};
        for (size_t i = 0; i < doomed.size(); ++i) {
            for (const auto& f : folders) {
                if (f.parentId == doomed[i]) doomed.push_back(f.id);
            }
        }
        auto isDoomed = [&](std::wstring_view fid) {
            return std::find(doomed.begin(), doomed.end(), fid) != doomed.end();
        };
        size_t before = folders.size();
        folders.erase(std::remove_if(folders.begin(), folders.end(),
                      [&](const BookmarkFolder& f) { return isDoomed(f.id); }), folders.end());
        if (deleteItems) {
            items.erase(std::remove_if(items.begin(), items.end(),
                        [&](const BookmarkItem& b) { return isDoomed(b.folderId); }), items.end());
        } else {
            for (auto& b : items) {
                if (isDoomed(b.folderId)) { b.folderId.clear(); b.folder.clear(); }
            }
        }
        return folders.size() != before;
    }

    bool add(const std::wstring& title, const std::wstring& url,
             const std::wstring& folder = L"", const std::wstring& folderId = L"") {
        if (url.empty() || url == L"about:blank" || contains(url)) return false;
        if (!StartsWithIgnoreCaseAscii(url, L"http://") && !StartsWithIgnoreCaseAscii(url, L"https://"))
            return false;
        std::wstring resolvedFid = folderId;
        std::wstring resolvedPath = folder;
        if (resolvedFid.empty() && !resolvedPath.empty()) {
            resolvedFid = ensureFolderPath(resolvedPath).id;
        } else if (!resolvedFid.empty() && resolvedPath.empty()) {
            resolvedPath = folderPath(resolvedFid);
        }
        items.push_back({NewUuid(), title.empty() ? PrettyUrl(url) : title, url, resolvedPath, resolvedFid});
        return true;
    }
    void removeByUrl(const std::wstring& url) {
        items.erase(std::remove_if(items.begin(), items.end(), [&](const auto& b) { return b.url == url; }), items.end());
    }
    void removeById(const std::wstring& id) {
        items.erase(std::remove_if(items.begin(), items.end(), [&](const auto& b) { return b.id == id; }), items.end());
    }

    void load(const std::filesystem::path& file) {
        std::string txt;
        if (!ReadFileAll(file, txt)) return;
        Json j;
        if (!Json::parse(txt, j)) return;
        items.clear();
        folders.clear();
        auto loadItems = [&](const Json& arr) {
            for (const auto& x : arr.arr) {
                if (x.type == Json::Obj) {
                    std::wstring fPath = x.getWStr("folder");
                    std::wstring fId = x.getWStr("folderId");
                    if (fId.empty() && !fPath.empty()) fId = ensureFolderPath(fPath).id;
                    items.push_back({x.getWStr("id", NewUuid()), x.getWStr("title"), x.getWStr("url"), fPath, fId});
                }
            }
        };
        if (j.type == Json::Arr) {
            loadItems(j);
        } else if (j.type == Json::Obj) {
            if (auto* fArr = j.get("folders"); fArr && fArr->type == Json::Arr) {
                for (const auto& f : fArr->arr) {
                    if (f.type == Json::Obj) folders.push_back(BookmarkFolder::fromJson(f));
                }
            }
            if (auto* iArr = j.get("items"); iArr && iArr->type == Json::Arr) loadItems(*iArr);
        }
    }

    // Kept as bookmark array for 100% compatibility with search_internal_pages.h HYDRATE payload.
    Json toJson() const {
        Json arr = Json::makeArr();
        for (const auto& b : items) arr.arr.push_back(b.toJson());
        return arr;
    }
    Json foldersToJson() const {
        Json arr = Json::makeArr();
        for (const auto& f : folders) arr.arr.push_back(f.toJson());
        return arr;
    }
    bool save(const std::filesystem::path& file) const {
        if (folders.empty()) return WriteFileAtomic(file, toJson().dump());
        Json root = Json::makeObj();
        root.obj["folders"] = foldersToJson();
        root.obj["items"] = toJson();
        return WriteFileAtomic(file, root.dump());
    }

    // Export Netscape Bookmark HTML format (compatible with Chrome / Edge / Firefox / Safari)
    std::string exportNetscapeHtml() const {
        std::string out;
        out.reserve(items.size() * 96 + 256);
        out += "<!DOCTYPE NETSCAPE-Bookmark-file-1>\n";
        out += "<!-- This is an automatically generated file.\n";
        out += "     It will be read and overwritten.\n";
        out += "     DO NOT EDIT! -->\n";
        out += "<META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; charset=UTF-8\">\n";
        out += "<TITLE>Bookmarks</TITLE>\n<H1>Bookmarks</H1>\n<DL><p>\n";

        auto writeLevel = [&](auto& self, const std::wstring& parentId, int depth) -> void {
            if (depth > 16) return;
            std::string pad((size_t)(depth + 1) * 4, ' ');
            for (const auto& b : items) {
                if (b.folderId == parentId) {
                    out += pad + "<DT><A HREF=\"" + detail::HtmlEscapeUtf8(b.url) + "\">" +
                           detail::HtmlEscapeUtf8(b.title) + "</A>\n";
                }
            }
            for (const auto& f : folders) {
                if (f.parentId != parentId) continue;
                out += pad + "<DT><H3>" + detail::HtmlEscapeUtf8(f.name) + "</H3>\n";
                out += pad + "<DL><p>\n";
                self(self, f.id, depth + 1);
                out += pad + "</DL><p>\n";
            }
        };
        writeLevel(writeLevel, L"", 0);
        out += "</DL><p>\n";
        return out;
    }

    bool saveNetscapeHtml(const std::filesystem::path& path) const {
        return WriteFileAtomic(path, exportNetscapeHtml());
    }

    // Import Netscape Bookmark HTML format (rejects unsafe schemes such as javascript:)
    int importNetscapeHtml(std::string_view html) {
        std::vector<std::wstring> folderStack;
        bool pendingFolderPush = false;
        int added = 0;
        size_t pos = 0;

        while (pos < html.size()) {
            size_t lt = html.find('<', pos);
            if (lt == std::string_view::npos) break;
            size_t gt = html.find('>', lt + 1);
            if (gt == std::string_view::npos) break;
            auto tag = detail::TrimAscii(html.substr(lt + 1, gt - lt - 1));
            pos = gt + 1;
            if (tag.empty() || tag[0] == '!' || tag[0] == '?') continue;

            bool closing = (tag[0] == '/');
            if (closing) tag.remove_prefix(1);
            tag = detail::TrimAscii(tag);
            size_t nameEnd = tag.find_first_of(" \t\r\n/");
            auto name = tag.substr(0, nameEnd == std::string_view::npos ? tag.size() : nameEnd);

            auto eqCI = [](std::string_view a, std::string_view b) {
                if (a.size() != b.size()) return false;
                for (size_t i = 0; i < a.size(); ++i) {
                    unsigned char ca = (unsigned char)a[i], cb = (unsigned char)b[i];
                    if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + 32);
                    if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + 32);
                    if (ca != cb) return false;
                }
                return true;
            };

            if (!closing && eqCI(name, "h3")) {
                size_t close = detail::FindCaseInsensitiveAscii(html, "</h3", pos);
                if (close != std::string_view::npos) {
                    std::wstring fName = detail::HtmlUnescapeToWide(detail::TrimAscii(html.substr(pos, close - pos)));
                    if (!fName.empty()) {
                        folderStack.push_back(std::move(fName));
                        pendingFolderPush = true;
                        std::wstring path;
                        for (size_t i = 0; i < folderStack.size(); ++i) {
                            if (i) path += L" / ";
                            path += folderStack[i];
                        }
                        ensureFolderPath(path);
                    }
                    size_t endClose = html.find('>', close);
                    pos = endClose == std::string_view::npos ? html.size() : endClose + 1;
                }
            } else if (!closing && eqCI(name, "dl")) {
                pendingFolderPush = false;
            } else if (closing && eqCI(name, "dl")) {
                if (!folderStack.empty()) folderStack.pop_back();
                pendingFolderPush = false;
            } else if (!closing && eqCI(name, "a")) {
                if (pendingFolderPush && !folderStack.empty()) {
                    folderStack.pop_back();
                    pendingFolderPush = false;
                }
                std::string_view hrefRaw;
                bool hasHref = detail::ExtractHtmlAttr(tag, "href", hrefRaw);
                size_t close = detail::FindCaseInsensitiveAscii(html, "</a", pos);
                if (hasHref && close != std::string_view::npos) {
                    std::wstring url = detail::HtmlUnescapeToWide(detail::TrimAscii(hrefRaw));
                    std::wstring title = detail::HtmlUnescapeToWide(detail::TrimAscii(html.substr(pos, close - pos)));
                    if (StartsWithIgnoreCaseAscii(url, L"http://") || StartsWithIgnoreCaseAscii(url, L"https://")) {
                        std::wstring fPath;
                        for (size_t i = 0; i < folderStack.size(); ++i) {
                            if (i) fPath += L" / ";
                            fPath += folderStack[i];
                        }
                        if (add(title, url, fPath)) ++added;
                    }
                    size_t endClose = html.find('>', close);
                    pos = endClose == std::string_view::npos ? html.size() : endClose + 1;
                }
            }
        }
        return added;
    }

    int importNetscapeHtmlFile(const std::filesystem::path& path) {
        std::string txt;
        if (!ReadFileAll(path, txt)) return 0;
        return importNetscapeHtml(txt);
    }

    // Export Chromium-format Bookmarks JSON (Edge / Chrome / Brave compatible)
    std::string exportChromiumJson() const {
        auto buildFolder = [&](auto& self, const std::wstring& parentId, const std::wstring& folderTitle, int depth) -> Json {
            Json node = Json::makeObj();
            node.obj["type"] = Json::makeStr("folder");
            node.obj["name"] = Json::makeWStr(folderTitle);
            Json ch = Json::makeArr();
            if (depth < 16) {
                for (const auto& b : items) {
                    if (b.folderId == parentId) {
                        Json u = Json::makeObj();
                        u.obj["type"] = Json::makeStr("url");
                        u.obj["name"] = Json::makeWStr(b.title);
                        u.obj["url"] = Json::makeWStr(b.url);
                        ch.arr.push_back(std::move(u));
                    }
                }
                for (const auto& f : folders) {
                    if (f.parentId == parentId) ch.arr.push_back(self(self, f.id, f.name, depth + 1));
                }
            }
            node.obj["children"] = std::move(ch);
            return node;
        };
        Json roots = Json::makeObj();
        roots.obj["bookmark_bar"] = buildFolder(buildFolder, L"", L"Bookmarks bar", 0);
        Json other = Json::makeObj();
        other.obj["type"] = Json::makeStr("folder");
        other.obj["name"] = Json::makeStr("Other bookmarks");
        other.obj["children"] = Json::makeArr();
        roots.obj["other"] = std::move(other);
        Json root = Json::makeObj();
        root.obj["version"] = Json::makeNum(1);
        root.obj["roots"] = std::move(roots);
        return root.dump();
    }

    bool saveChromiumJson(const std::filesystem::path& path) const {
        return WriteFileAtomic(path, exportChromiumJson());
    }

    // Import Chromium-format Bookmarks JSON (Edge / Chrome / Brave)
    int importChromiumJson(const std::filesystem::path& path, const std::wstring& sourceName) {
        std::string txt;
        if (!ReadFileAll(path, txt)) return 0;
        Json j;
        if (!Json::parse(txt, j) || j.type != Json::Obj) return 0;
        auto* roots = j.get("roots");
        if (!roots || roots->type != Json::Obj) return 0;
        int added = 0;
        auto walk = [&](auto& self, const Json& node, const std::wstring& folder, int depth) -> void {
            if (depth > 16 || node.type != Json::Obj) return;
            std::string type = node.getStr("type");
            if (type == "url") {
                std::wstring u = node.getWStr("url");
                if (StartsWithIgnoreCaseAscii(u, L"http://") || StartsWithIgnoreCaseAscii(u, L"https://")) {
                    if (add(node.getWStr("name"), u, folder)) ++added;
                }
            } else if (auto* ch = node.get("children"); ch && ch->type == Json::Arr) {
                std::wstring name = node.getWStr("name");
                std::wstring nextFolder = name.empty() ? folder : (folder.empty() ? sourceName + L" / " + name : folder + L" / " + name);
                for (const auto& c : ch->arr) self(self, c, nextFolder, depth + 1);
            }
        };
        for (const char* rootName : {"bookmark_bar", "other", "synced"}) {
            if (auto* r = roots->get(rootName)) walk(walk, *r, sourceName, 0);
        }
        return added;
    }
};

// ------------------------------------------------------------------ History (History.swift)
struct HistoryEntry {
    std::wstring url;
    std::wstring title;
    int count = 1;
    int64_t last = 0;

    Json toJson() const {
        Json j = Json::makeObj();
        j.obj["url"] = Json::makeWStr(url);
        j.obj["title"] = Json::makeWStr(title);
        j.obj["count"] = Json::makeNum(count);
        j.obj["last"] = Json::makeNum((double)last);
        return j;
    }
};

struct HistoryStore {
    std::vector<HistoryEntry> entries;
    static constexpr size_t kMaxEntries = 2000; // Matches upstream History.swift cap = 2_000
    static constexpr size_t kSlack = 250;       // Matches upstream History.swift slack = 250
    size_t cap = kMaxEntries;

    static double frecency(const HistoryEntry& e, int64_t nowEpoch) noexcept {
        double ageSec = (double)(nowEpoch > e.last ? (nowEpoch - e.last) : 0);
        constexpr double kMonthSec = 30.0 * 86400.0;
        return std::log(2.0 + (double)(std::max)(0, e.count)) * std::exp(-ageSec / kMonthSec);
    }

    void setCap(size_t newCap) {
        cap = std::clamp(newCap, (size_t)100, (size_t)20000);
        if (entries.size() > cap) pruneNow(NowEpoch());
    }

    void record(const std::wstring& url, const std::wstring& title, int64_t nowEpoch = 0) {
        if (url.empty() || url == L"about:blank" || IsInternalUrl(url)) return;
        std::wstring cleanUrl = detail::StripUrlCredsAndFragment(url);
        if (!StartsWithIgnoreCaseAscii(cleanUrl, L"http://") && !StartsWithIgnoreCaseAscii(cleanUrl, L"https://"))
            return;
        std::wstring key = detail::CanonicalHistoryKey(cleanUrl);
        int64_t now = nowEpoch > 0 ? nowEpoch : NowEpoch();

        ensureIndex();
        auto it = urlIndex_.find(key);
        if (it != urlIndex_.end() && it->second < entries.size()) {
            auto& e = entries[it->second];
            e.url = std::move(cleanUrl);
            if (!title.empty()) e.title = title;
            e.count = (std::min)(1000000000, e.count + 1);
            e.last = (std::max)(e.last, now);
            return;
        }
        urlIndex_[std::move(key)] = entries.size();
        entries.push_back({std::move(cleanUrl), title.empty() ? PrettyUrl(url) : title, 1, now});
        if (entries.size() > cap + kSlack) pruneNow(now);
    }

    void removeUrl(const std::wstring& url) {
        std::wstring key = detail::CanonicalHistoryKey(url);
        entries.erase(std::remove_if(entries.begin(), entries.end(),
                      [&](const auto& e) { return e.url == url || detail::CanonicalHistoryKey(e.url) == key; }),
                      entries.end());
        rebuildIndex();
    }

    // Late-arriving document titles (DocumentTitleChanged fires after the
    // NavigationCompleted record) update the stored entry in place.
    bool updateTitle(const std::wstring& url, const std::wstring& title) {
        if (url.empty() || title.empty()) return false;
        ensureIndex();
        auto it = urlIndex_.find(detail::CanonicalHistoryKey(url));
        if (it == urlIndex_.end() || it->second >= entries.size()) return false;
        auto& e = entries[it->second];
        if (e.title == title) return false;
        e.title = title;
        return true;
    }

    // Full-history CSV export (not capped like the page's 500-row view),
    // newest first, with local date+time for every visit record.
    std::string dumpCsv() const {
        auto copy = entries;
        std::sort(copy.begin(), copy.end(), [](const HistoryEntry& a, const HistoryEntry& b) { return a.last > b.last; });
        std::string out = "Title,URL,Visits,Last visited\r\n";
        char stamp[32]{};
        for (const auto& e : copy) {
            std::time_t t = (std::time_t)e.last;
            std::tm tmv{};
            stamp[0] = '\0';
            if (localtime_s(&tmv, &t) == 0) std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &tmv);
            auto esc = [](const std::wstring& v) {
                std::string s = WideToUtf8(v);
                std::string r;
                r.reserve(s.size() + 2);
                if (s.find_first_of(",\"\r\n") != std::string::npos) r.push_back('"');
                for (char c : s) { if (c == '"') r += "\"\""; else r.push_back(c); }
                if (r.size() > 0 && r.front() == '"') r.push_back('"');
                return r;
            };
            out += esc(e.title); out.push_back(',');
            out += esc(e.url); out.push_back(',');
            out += std::to_string(e.count); out.push_back(',');
            out += stamp; out += "\r\n";
        }
        return out;
    }

    // Bulk removal in one pass (history multi-select delete).
    void removeUrls(const std::vector<std::wstring>& urls) {
        if (urls.empty()) return;
        std::set<std::wstring> exact(urls.begin(), urls.end());
        std::set<std::wstring> keys;
        for (const auto& u : urls) keys.insert(detail::CanonicalHistoryKey(u));
        entries.erase(std::remove_if(entries.begin(), entries.end(),
                      [&](const HistoryEntry& e) {
                          return exact.count(e.url) || keys.count(detail::CanonicalHistoryKey(e.url));
                      }),
                      entries.end());
        rebuildIndex();
    }

    void clearSince(int64_t cutoffEpoch) {
        if (cutoffEpoch <= 0) { clear(); return; }
        entries.erase(std::remove_if(entries.begin(), entries.end(),
                      [&](const auto& e) { return e.last >= cutoffEpoch; }),
                      entries.end());
        rebuildIndex();
    }

    void clear() {
        entries.clear();
        urlIndex_.clear();
    }

    std::vector<const HistoryEntry*> search(std::wstring_view query, size_t limit = 12, int64_t nowEpoch = 0) const {
        int64_t now = nowEpoch > 0 ? nowEpoch : NowEpoch();
        auto words = detail::SplitWords(query);
        std::vector<std::pair<double, const HistoryEntry*>> ranked;
        for (const auto& e : entries) {
            if (!words.empty()) {
                bool ok = true;
                for (auto w : words) {
                    if (!detail::AsciiContainsTokenCI(e.url, w) && !detail::AsciiContainsTokenCI(e.title, w)) {
                        ok = false;
                        break;
                    }
                }
                if (!ok) continue;
            }
            ranked.push_back({frecency(e, now), &e});
        }
        size_t keep = (std::min)(limit, ranked.size());
        std::partial_sort(ranked.begin(), ranked.begin() + keep, ranked.end(),
                          [](const auto& a, const auto& b) { return a.first > b.first; });
        std::vector<const HistoryEntry*> out;
        out.reserve(keep);
        for (size_t i = 0; i < keep; ++i) out.push_back(ranked[i].second);
        return out;
    }

    void load(const std::filesystem::path& file) {
        std::string txt;
        if (!ReadFileAll(file, txt)) return;
        entries.clear();
        // Auto-detect JSON array vs compact TSV journal (ts\tcount\turl\ttitle)
        auto trimmed = detail::TrimAscii(txt);
        if (!trimmed.empty() && trimmed.front() == '[') {
            Json j;
            if (!Json::parse(txt, j) || j.type != Json::Arr) return;
            entries.reserve((std::min)(j.arr.size(), cap + kSlack));
            for (const auto& x : j.arr) {
                if (x.type == Json::Obj) {
                    entries.push_back({x.getWStr("url"), x.getWStr("title"),
                                       (std::max)(1, x.getInt("count", 1)), x.getInt64("last", 0)});
                }
            }
        } else {
            loadCompactFromText(txt);
        }
        if (entries.size() > cap) pruneNow(NowEpoch());
        else rebuildIndex();
    }

    std::string dumpCompact() const {
        std::string out;
        out.reserve(entries.size() * 72);
        for (const auto& e : entries) {
            out += std::to_string(e.last);
            out.push_back('\t');
            out += std::to_string(e.count);
            out.push_back('\t');
            out += detail::CompactEscape(e.url);
            out.push_back('\t');
            out += detail::CompactEscape(e.title);
            out.push_back('\n');
        }
        return out;
    }

    bool saveCompact(const std::filesystem::path& file) const {
        return WriteFileAtomic(file, dumpCompact());
    }
    void saveCompactAsync(AsyncWriter& writer, const std::filesystem::path& file, uint32_t delayMs = 350) const {
        writer.schedule(file, dumpCompact(), delayMs);
    }

    std::string dumpJsonCompact() const {
        auto copy = entries;
        std::sort(copy.begin(), copy.end(), [](const auto& a, const auto& b) { return a.last > b.last; });
        if (copy.size() > cap) copy.resize(cap);
        Json arr = Json::makeArr();
        arr.arr.reserve(copy.size());
        for (const auto& e : copy) arr.arr.push_back(e.toJson());
        return arr.dump();
    }

    Json toJson() const {
        auto copy = entries;
        std::sort(copy.begin(), copy.end(), [](const auto& a, const auto& b) { return a.last > b.last; });
        Json arr = Json::makeArr();
        for (size_t i = 0; i < copy.size() && i < 500; ++i) arr.arr.push_back(copy[i].toJson());
        return arr;
    }

    bool save(const std::filesystem::path& file) const {
        return WriteFileAtomic(file, dumpJsonCompact());
    }
    void saveAsync(AsyncWriter& writer, const std::filesystem::path& file, uint32_t delayMs = 350) const {
        writer.schedule(file, dumpJsonCompact(), delayMs);
    }

    void pruneNow(int64_t nowEpoch) {
        if (entries.size() <= cap) { rebuildIndex(); return; }
        size_t keepNewest = (std::min)(kSlack, cap / 4);
        std::vector<size_t> order(entries.size());
        for (size_t i = 0; i < entries.size(); ++i) order[i] = i;
        std::partial_sort(order.begin(), order.begin() + keepNewest, order.end(),
                          [&](size_t a, size_t b) { return entries[a].last > entries[b].last; });
        std::sort(order.begin() + keepNewest, order.end(),
                  [&](size_t a, size_t b) { return frecency(entries[a], nowEpoch) > frecency(entries[b], nowEpoch); });
        std::vector<HistoryEntry> kept;
        kept.reserve(cap);
        for (size_t i = 0; i < cap; ++i) kept.push_back(std::move(entries[order[i]]));
        entries = std::move(kept);
        rebuildIndex();
    }

private:
    mutable std::unordered_map<std::wstring, size_t> urlIndex_;

    void ensureIndex() {
        if (urlIndex_.size() != entries.size()) rebuildIndex();
    }
    void rebuildIndex() {
        urlIndex_.clear();
        urlIndex_.reserve(entries.size());
        for (size_t i = 0; i < entries.size(); ++i) {
            urlIndex_[detail::CanonicalHistoryKey(entries[i].url)] = i;
        }
    }
    void loadCompactFromText(std::string_view txt) {
        size_t pos = 0;
        while (pos < txt.size()) {
            size_t nl = txt.find('\n', pos);
            auto line = txt.substr(pos, nl == std::string_view::npos ? txt.size() - pos : nl - pos);
            pos = nl == std::string_view::npos ? txt.size() : nl + 1;
            if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
            if (line.empty()) continue;
            size_t t1 = line.find('\t');
            if (t1 == std::string_view::npos) continue;
            size_t t2 = line.find('\t', t1 + 1);
            if (t2 == std::string_view::npos) continue;
            size_t t3 = line.find('\t', t2 + 1);
            if (t3 == std::string_view::npos) continue;
            std::string tsStr(line.substr(0, t1));
            std::string cntStr(line.substr(t1 + 1, t2 - t1 - 1));
            int64_t ts = std::strtoll(tsStr.c_str(), nullptr, 10);
            int cnt = (std::max)(1, (int)std::strtol(cntStr.c_str(), nullptr, 10));
            std::wstring url = detail::CompactUnescape(line.substr(t2 + 1, t3 - t2 - 1));
            std::wstring title = detail::CompactUnescape(line.substr(t3 + 1));
            if (!url.empty()) entries.push_back({std::move(url), std::move(title), cnt, ts});
        }
    }
};

// ------------------------------------------------------------------ Autocomplete Engine
enum class SuggestionKind {
    OpenTab,
    Bookmark,
    History,
    Command,
    DirectUrl,
    SearchQuery
};

struct SuggestionItem {
    SuggestionKind kind = SuggestionKind::SearchQuery;
    std::wstring title;
    std::wstring subtitle;
    std::wstring target;   // URL, command ID, or tab ID string
    int tabId = -1;
    bool pinned = false;
    int score = 0;
};

struct OpenTabEntry {
    int tabId = 0;
    std::wstring_view title;
    std::wstring_view url;
    bool pinned = false;
    bool isPrivate = false;
};

struct CommandEntry {
    std::wstring_view id;
    std::wstring_view title;
    std::wstring_view keywords;
};

inline std::vector<SuggestionItem> buildSuggestions(
    std::wstring_view query,
    const std::vector<OpenTabEntry>& openTabs,
    const BookmarkStore& bookmarks,
    const HistoryStore& history,
    const std::vector<CommandEntry>& commands,
    size_t limit = 8,
    const std::wstring& engineId = L"google",
    const std::wstring& customTemplate = L"",
    const std::vector<CustomEngineDef>& customEngines = {},
    int64_t nowEpoch = 0)
{
    while (!query.empty() && std::iswspace(query.front())) query.remove_prefix(1);
    while (!query.empty() && std::iswspace(query.back())) query.remove_suffix(1);
    if (query.empty() || limit == 0) return {};

    int64_t now = nowEpoch > 0 ? nowEpoch : NowEpoch();
    auto words = detail::SplitWords(query);
    std::vector<SuggestionItem> candidates;
    candidates.reserve(32);

    auto matchScore = [&](std::wstring_view title, std::wstring_view urlOrSub, int baseScore) -> int {
        std::wstring_view bare = urlOrSub;
        if (StartsWithIgnoreCaseAscii(bare, L"https://")) bare.remove_prefix(8);
        else if (StartsWithIgnoreCaseAscii(bare, L"http://")) bare.remove_prefix(7);
        if (StartsWithIgnoreCaseAscii(bare, L"www.")) bare.remove_prefix(4);

        if (!detail::AllWordsMatchCI(title, words)) {
            if (!detail::AllWordsMatchCI(bare, words)) {
                // Allow mixed words spanning title + address
                for (auto w : words) {
                    if (!detail::AsciiContainsTokenCI(title, w) && !detail::AsciiContainsTokenCI(bare, w))
                        return 0;
                }
            }
        }
        int bonus = 0;
        if (StartsWithIgnoreCaseAscii(bare, query)) bonus += 180;
        else if (StartsWithIgnoreCaseAscii(title, query)) bonus += 140;
        else if (detail::AsciiContainsTokenCI(bare, query)) bonus += 70;
        else if (detail::AsciiContainsTokenCI(title, query)) bonus += 50;
        return baseScore + bonus;
    };

    // Custom engine bang/keyword shortcut (e.g. "!gh search browser")
    bool hasKeywordMatch = false;
    if (!customEngines.empty()) {
        std::wstring_view kw = words[0];
        if (!kw.empty() && kw.front() == L'!') kw.remove_prefix(1);
        size_t sp = query.find_first_of(L" \t");
        if (!kw.empty() && sp != std::wstring_view::npos) {
            std::wstring_view rest = query.substr(sp + 1);
            while (!rest.empty() && std::iswspace(rest.front())) rest.remove_prefix(1);
            if (!rest.empty()) {
                for (const auto& eng : customEngines) {
                    if (!eng.keyword.empty() && EqualsIgnoreCaseAscii(kw, eng.keyword)) {
                        std::wstring tmpl = NormalizeEngineTemplate(eng.urlTemplate);
                        if (!tmpl.empty()) {
                            candidates.push_back({SuggestionKind::SearchQuery,
                                L"Search " + eng.name + L" for \"" + std::wstring(rest) + L"\"",
                                eng.name, ApplySearchTemplate(tmpl, rest), -1, false, 1200});
                            hasKeywordMatch = true;
                        }
                    }
                }
            }
        }
    }

    // Direct URL candidate (never promotes unsafe schemes like javascript:a.b())
    bool isDirect = !hasKeywordMatch && !IsUnsafePseudoScheme(query) && IsLikelyDirectUrl(query);
    if (isDirect) {
        std::wstring normalized = NormalizeAddress(query, engineId, customTemplate, true);
        candidates.push_back({SuggestionKind::DirectUrl, PrettyUrl(normalized), normalized, normalized, -1, false, 1100});
    }

    // Open tabs
    for (const auto& t : openTabs) {
        if (t.url.empty() || t.url == L"about:blank") continue;
        int sc = matchScore(t.title, t.url, 650 + (t.pinned ? 30 : 0));
        if (sc > 0) {
            candidates.push_back({SuggestionKind::OpenTab,
                t.title.empty() ? PrettyUrl(t.url) : std::wstring(t.title),
                std::wstring(t.url), std::wstring(t.url), t.tabId, t.pinned, sc});
        }
    }

    // Bookmarks
    for (const auto& b : bookmarks.items) {
        int sc = matchScore(b.title, b.url, 520);
        if (sc > 0) {
            candidates.push_back({SuggestionKind::Bookmark,
                b.title.empty() ? PrettyUrl(b.url) : b.title,
                b.folder.empty() ? b.url : (b.folder + L" · " + PrettyUrl(b.url)),
                b.url, -1, false, sc});
        }
    }

    // History (frecency-boosted)
    for (const auto& h : history.entries) {
        int sc = matchScore(h.title, h.url, 320);
        if (sc > 0) {
            double frec = HistoryStore::frecency(h, now);
            int boost = (int)std::llround((std::min)(180.0, frec * 60.0));
            candidates.push_back({SuggestionKind::History,
                h.title.empty() ? PrettyUrl(h.url) : h.title,
                h.url, h.url, -1, false, sc + boost});
        }
    }

    // Commands
    for (const auto& c : commands) {
        int sc = matchScore(c.title, c.keywords, 460);
        if (sc > 0) {
            candidates.push_back({SuggestionKind::Command,
                std::wstring(c.title), L"Command", std::wstring(c.id), -1, false, sc});
        }
    }

    // Search fallback
    if (!isDirect && !hasKeywordMatch) {
        std::wstring engTitle = L"Google";
        for (const auto& e : kEngines) {
            if (engineId == e.id) { engTitle = e.title; break; }
        }
        std::wstring searchUrl = ApplySearchTemplate(EngineTemplate(engineId, customTemplate), query);
        candidates.push_back({SuggestionKind::SearchQuery,
            std::wstring(query), L"Search with " + engTitle, searchUrl, -1, false, 400});
    }

    std::stable_sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.target.size() < b.target.size();
    });

    // Deduplicate by canonical URL (or command ID) keeping highest-ranked entry
    std::vector<SuggestionItem> out;
    out.reserve((std::min)(limit, candidates.size()));
    std::unordered_map<std::wstring, bool> seen;
    for (auto& item : candidates) {
        if (out.size() >= limit) break;
        std::wstring key;
        if (item.kind == SuggestionKind::Command) {
            key = L"cmd:" + item.target;
        } else if (item.kind == SuggestionKind::SearchQuery) {
            key = L"q:" + ToLowerCopy(item.target);
        } else {
            key = L"u:" + detail::CanonicalHistoryKey(item.target);
        }
        if (seen.find(key) != seen.end()) continue;
        seen[key] = true;
        out.push_back(std::move(item));
    }
    return out;
}

// ------------------------------------------------------------------ Curtain (hidden.json)
struct VeilRule {
    std::wstring selector;
    std::wstring label;
    int64_t date = 0;

    Json toJson() const {
        Json j = Json::makeObj();
        j.obj["selector"] = Json::makeWStr(selector);
        j.obj["label"] = Json::makeWStr(label);
        j.obj["date"] = Json::makeNum((double)date);
        return j;
    }
};

struct CurtainStore {
    std::map<std::wstring, std::vector<VeilRule>> byHost;

    static std::wstring normalizeHost(std::wstring_view url) {
        std::wstring h = HostOfUrl(url);
        if (h.starts_with(L"www.")) h.erase(0, 4);
        return h;
    }

    // Defense-in-depth CSS selector validation (BUG-02). Rejects rule-breakout / dangerous tokens.
    static bool isSafeSelector(std::wstring_view sel) noexcept {
        if (sel.empty() || sel.size() > 256) return false;
        if (EqualsIgnoreCaseAscii(sel, L"body") || EqualsIgnoreCaseAscii(sel, L"html") ||
            EqualsIgnoreCaseAscii(sel, L"*") || EqualsIgnoreCaseAscii(sel, L":root"))
            return false;
        for (wchar_t c : sel) {
            if (c < 0x20 || c == L'{' || c == L'}' || c == L';' || c == L'<' || c == L'\\')
                return false;
        }
        if (sel.find(L"/*") != std::wstring_view::npos || sel.find(L"*/") != std::wstring_view::npos)
            return false;
        if (detail::AsciiContainsTokenCI(sel, L"@import") ||
            detail::AsciiContainsTokenCI(sel, L"expression(") ||
            detail::AsciiContainsTokenCI(sel, L"url(") ||
            detail::AsciiContainsTokenCI(sel, L"javascript:"))
            return false;
        return true;
    }

    bool add(const std::wstring& host, const std::wstring& selector, const std::wstring& label) {
        if (host.empty() || !isSafeSelector(selector)) return false;
        auto& list = byHost[ToLowerCopy(host)];
        for (const auto& v : list) if (v.selector == selector) return false;
        list.push_back({selector, label.empty() ? selector : label, NowEpoch()});
        return true;
    }
    void remove(const std::wstring& host, const std::wstring& selector) {
        auto it = byHost.find(ToLowerCopy(host));
        if (it == byHost.end()) return;
        auto& list = it->second;
        list.erase(std::remove_if(list.begin(), list.end(), [&](const auto& v) { return v.selector == selector; }), list.end());
        if (list.empty()) byHost.erase(it);
    }
    void clearHost(const std::wstring& host) { byHost.erase(ToLowerCopy(host)); }
    std::wstring cssForHost(const std::wstring& host) const {
        auto it = byHost.find(ToLowerCopy(host));
        if (it == byHost.end() || it->second.empty()) return {};
        std::wstring css;
        for (const auto& v : it->second) {
            if (!isSafeSelector(v.selector)) continue;
            css += L":is(" + v.selector + L"):not(#office-veiled):not(#office-veiled):not(#office-veiled) { display: none !important; }\n";
        }
        return css;
    }
    void load(const std::filesystem::path& file) {
        std::string txt;
        if (!ReadFileAll(file, txt)) return;
        Json j;
        if (!Json::parse(txt, j) || j.type != Json::Obj) return;
        byHost.clear();
        for (const auto& [host, arr] : j.obj) {
            if (arr.type != Json::Arr) continue;
            std::vector<VeilRule> rules;
            for (const auto& x : arr.arr) {
                if (x.type == Json::Obj) {
                    std::wstring sel = x.getWStr("selector");
                    if (isSafeSelector(sel))
                        rules.push_back({std::move(sel), x.getWStr("label"), x.getInt64("date", 0)});
                }
            }
            if (!rules.empty()) byHost[ToLowerCopy(Utf8ToWide(host))] = std::move(rules);
        }
    }
    bool save(const std::filesystem::path& file) const {
        Json j = Json::makeObj();
        for (const auto& [host, list] : byHost) {
            Json arr = Json::makeArr();
            for (const auto& v : list) arr.arr.push_back(v.toJson());
            j.obj[WideToUtf8(host)] = std::move(arr);
        }
        return WriteFileAtomic(file, j.dump());
    }
};

// ------------------------------------------------------------------ Downloads (legacy compat)
struct DownloadEntry {
    int id = 0;
    std::wstring fileName;
    std::wstring path;
    std::wstring url;
    std::wstring state = L"downloading"; // downloading, completed, interrupted, cancelled
    int64_t received = 0;
    int64_t total = 0;

    Json toJson() const {
        Json j = Json::makeObj();
        j.obj["id"] = Json::makeNum(id);
        j.obj["fileName"] = Json::makeWStr(fileName);
        j.obj["path"] = Json::makeWStr(path);
        j.obj["url"] = Json::makeWStr(url);
        j.obj["state"] = Json::makeWStr(state);
        j.obj["received"] = Json::makeNum((double)received);
        j.obj["total"] = Json::makeNum((double)total);
        return j;
    }
};

// ------------------------------------------------------------------ Archived tabs
struct ArchiveEntry {
    std::wstring title;
    std::wstring url;
    std::wstring groupId;
    std::wstring spaceId;
    int64_t closedAt = 0;

    Json toJson() const {
        Json j = Json::makeObj();
        j.obj["title"] = Json::makeWStr(title);
        j.obj["url"] = Json::makeWStr(url);
        if (!groupId.empty()) j.obj["groupId"] = Json::makeWStr(groupId);
        if (!spaceId.empty()) j.obj["spaceId"] = Json::makeWStr(spaceId);
        j.obj["closedAt"] = Json::makeNum((double)closedAt);
        return j;
    }
};

// ------------------------------------------------------------------ Legacy DPAPI Password Vault (Vault.swift)
// NOTE: Kept intentionally intact/compilable until host-integrator swaps in search_vault.h (HardenedVaultStore).
struct VaultEntry {
    std::wstring id;
    std::wstring host;
    std::wstring username;
    std::wstring password; // held only inside encrypted vault.dpapi on disk
    int64_t used = 0;

    Json toMetaJson() const {
        Json j = Json::makeObj();
        j.obj["id"] = Json::makeWStr(id);
        j.obj["host"] = Json::makeWStr(host);
        j.obj["username"] = Json::makeWStr(username);
        j.obj["used"] = Json::makeNum((double)used);
        return j;
    }
};

struct VaultStore {
    std::vector<VaultEntry> entries;

    static bool isHelloAvailable() {
        BOOL avail = FALSE;
        HRESULT hr = WebAuthNIsUserVerifyingPlatformAuthenticatorAvailable(&avail);
        return SUCCEEDED(hr) && avail != FALSE;
    }

    static bool protectBlob(const std::string& plain, std::string& outCipher) {
        DATA_BLOB in{};
        in.pbData = (BYTE*)plain.data();
        in.cbData = (DWORD)plain.size();
        DATA_BLOB out{};
        if (!CryptProtectData(&in, L"Search Browser Vault", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
            return false;
        outCipher.assign((const char*)out.pbData, out.cbData);
        LocalFree(out.pbData);
        return true;
    }

    static bool unprotectBlob(const std::string& cipher, std::string& outPlain) {
        DATA_BLOB in{};
        in.pbData = (BYTE*)cipher.data();
        in.cbData = (DWORD)cipher.size();
        DATA_BLOB out{};
        if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
            return false;
        outPlain.assign((const char*)out.pbData, out.cbData);
        SecureZeroMemory(out.pbData, out.cbData);
        LocalFree(out.pbData);
        return true;
    }

    void load(const std::filesystem::path& file) {
        std::string cipher;
        if (!ReadFileAll(file, cipher) || cipher.empty()) return;
        std::string plain;
        if (!unprotectBlob(cipher, plain)) return;
        Json j;
        if (!Json::parse(plain, j) || j.type != Json::Arr) {
            SecureZeroMemory(plain.data(), plain.size());
            return;
        }
        entries.clear();
        for (const auto& x : j.arr) {
            if (x.type == Json::Obj) {
                entries.push_back({
                    x.getWStr("id", NewUuid()),
                    x.getWStr("host"),
                    x.getWStr("username"),
                    x.getWStr("password"),
                    (int64_t)x.getNum("used", 0)
                });
            }
        }
        SecureZeroMemory(plain.data(), plain.size());
    }

    bool save(const std::filesystem::path& file) const {
        Json arr = Json::makeArr();
        for (const auto& e : entries) {
            Json j = Json::makeObj();
            j.obj["id"] = Json::makeWStr(e.id);
            j.obj["host"] = Json::makeWStr(e.host);
            j.obj["username"] = Json::makeWStr(e.username);
            j.obj["password"] = Json::makeWStr(e.password);
            j.obj["used"] = Json::makeNum((double)e.used);
            arr.arr.push_back(std::move(j));
        }
        std::string plain = arr.dump();
        std::string cipher;
        bool ok = protectBlob(plain, cipher);
        SecureZeroMemory(plain.data(), plain.size());
        if (!ok) return false;
        return WriteFileAtomic(file, cipher);
    }

    void upsert(const std::wstring& host, const std::wstring& user, const std::wstring& pass) {
        std::wstring h = host;
        if (h.find(L"://") != std::wstring::npos) h = HostOfUrl(h);
        if (h.starts_with(L"www.")) h.erase(0, 4);
        if (h.empty() || user.empty() || pass.empty()) return;
        for (auto& e : entries) {
            if (e.host == h && e.username == user) {
                e.password = pass;
                e.used = NowEpoch();
                return;
            }
        }
        entries.push_back({NewUuid(), h, user, pass, NowEpoch()});
    }

    void remove(const std::wstring& id) {
        entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const auto& e) { return e.id == id; }), entries.end());
    }

    const VaultEntry* findById(const std::wstring& id) const {
        for (const auto& e : entries) if (e.id == id) return &e;
        return nullptr;
    }

    std::vector<const VaultEntry*> matchingHost(const std::wstring& urlOrHost) const {
        std::wstring h = urlOrHost.find(L"://") != std::wstring::npos ? HostOfUrl(urlOrHost) : urlOrHost;
        if (h.starts_with(L"www.")) h.erase(0, 4);
        std::vector<const VaultEntry*> out;
        for (const auto& e : entries) {
            if (e.host == h || (e.host.find(L'.') != std::wstring::npos && h.ends_with(L"." + e.host)))
                out.push_back(&e);
        }
        return out;
    }

    Json toMetaJson() const {
        Json arr = Json::makeArr();
        for (const auto& e : entries) arr.arr.push_back(e.toMetaJson());
        return arr;
    }

    // Minimal CSV import supporting Chrome/Edge/Brave/Firefox password export: name,url,username,password
    int importCsv(std::string_view csv) {
        auto splitRow = [](std::string_view line) {
            std::vector<std::string> cols;
            std::string cur;
            bool inQ = false;
            for (size_t i = 0; i < line.size(); ++i) {
                char c = line[i];
                if (inQ) {
                    if (c == '"') {
                        if (i + 1 < line.size() && line[i + 1] == '"') { cur.push_back('"'); ++i; }
                        else inQ = false;
                    } else cur.push_back(c);
                } else {
                    if (c == '"') inQ = true;
                    else if (c == ',') { cols.push_back(std::move(cur)); cur.clear(); }
                    else if (c != '\r') cur.push_back(c);
                }
            }
            cols.push_back(std::move(cur));
            return cols;
        };
        size_t pos = 0;
        bool header = true;
        int urlCol = 1, userCol = 2, passCol = 3, added = 0;
        while (pos < csv.size()) {
            size_t nl = csv.find('\n', pos);
            auto line = csv.substr(pos, nl == std::string_view::npos ? csv.size() - pos : nl - pos);
            pos = nl == std::string_view::npos ? csv.size() : nl + 1;
            if (line.empty()) continue;
            auto cols = splitRow(line);
            if (header) {
                header = false;
                for (size_t i = 0; i < cols.size(); ++i) {
                    std::string low = cols[i];
                    for (auto& c : low) c = (char)std::tolower((unsigned char)c);
                    if (low == "url" || low == "origin") urlCol = (int)i;
                    else if (low == "username" || low == "user") userCol = (int)i;
                    else if (low == "password") passCol = (int)i;
                }
                continue;
            }
            int need = (std::max)({urlCol, userCol, passCol});
            if ((int)cols.size() <= need) continue;
            std::wstring host = Utf8ToWide(cols[urlCol]);
            std::wstring user = Utf8ToWide(cols[userCol]);
            std::wstring pass = Utf8ToWide(cols[passCol]);
            if (!host.empty() && !user.empty() && !pass.empty()) {
                upsert(host, user, pass);
                ++added;
            }
        }
        return added;
    }
};

} // namespace search
