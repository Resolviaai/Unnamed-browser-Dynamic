// Minimal, zero-dependency UTF-8 JSON serializer/parser + Search Preferences & Engine.
// Mirrors Sources/Search/Prefs.swift and Sources/Search/Engine.swift.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "shortcuts.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cwctype>
#include <filesystem>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace search {

inline constexpr size_t kMaxReadFileBytes = 64ULL * 1024 * 1024; // 64 MiB safety cap

inline std::wstring Utf8ToWide(std::string_view s) {
    if (s.empty()) return {};
    if (s.size() > (size_t)(std::numeric_limits<int>::max)()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(n, L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), out.data(), n) <= 0)
        return {};
    return out;
}

inline std::string WideToUtf8(std::wstring_view s) {
    if (s.empty()) return {};
    if (s.size() > (size_t)(std::numeric_limits<int>::max)()) return {};
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(n, '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), (int)s.size(), out.data(), n, nullptr, nullptr) <= 0)
        return {};
    return out;
}

inline std::wstring ToLowerCopy(std::wstring_view s) {
    std::wstring out(s);
    for (auto& ch : out) ch = (wchar_t)std::towlower(ch);
    return out;
}

inline bool EqualsIgnoreCaseAscii(std::wstring_view a, std::wstring_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        wchar_t ca = a[i];
        wchar_t cb = b[i];
        if (ca >= L'A' && ca <= L'Z') ca = (wchar_t)(ca + (L'a' - L'A'));
        if (cb >= L'A' && cb <= L'Z') cb = (wchar_t)(cb + (L'a' - L'A'));
        if (ca != cb) return false;
    }
    return true;
}

inline bool StartsWithIgnoreCaseAscii(std::wstring_view s, std::wstring_view prefix) noexcept {
    return s.size() >= prefix.size() && EqualsIgnoreCaseAscii(s.substr(0, prefix.size()), prefix);
}

inline bool IsValidOneOf(std::wstring_view val, std::initializer_list<std::wstring_view> allowed) noexcept {
    for (auto a : allowed) {
        if (val == a) return true;
    }
    return false;
}

// ------------------------------------------------------------------ Tiny JSON
struct Json {
    enum Type { Null, Bool, Num, Str, Arr, Obj };
    Type type = Null;
    bool b = false;
    double num = 0.0;
    std::string str;
    std::vector<Json> arr;
    std::map<std::string, Json> obj;

    static Json makeNull() { return {}; }
    static Json makeBool(bool v) { Json j; j.type = Bool; j.b = v; return j; }
    static Json makeNum(double v) { Json j; j.type = Num; j.num = v; return j; }
    static Json makeStr(std::string v) { Json j; j.type = Str; j.str = std::move(v); return j; }
    static Json makeWStr(std::wstring_view v) { return makeStr(WideToUtf8(v)); }
    static Json makeArr() { Json j; j.type = Arr; return j; }
    static Json makeObj() { Json j; j.type = Obj; return j; }

    bool hasNonNull(const std::string& k) const {
        if (type != Obj) return false;
        auto it = obj.find(k);
        return it != obj.end() && it->second.type != Null;
    }
    bool isMissingOrNull(const std::string& k) const {
        return !hasNonNull(k);
    }
    bool getBool(const std::string& k, bool def = false) const {
        if (type != Obj) return def;
        auto it = obj.find(k);
        return (it != obj.end() && it->second.type == Bool) ? it->second.b : def;
    }
    double getNum(const std::string& k, double def = 0.0) const {
        if (type != Obj) return def;
        auto it = obj.find(k);
        return (it != obj.end() && it->second.type == Num) ? it->second.num : def;
    }
    int getInt(const std::string& k, int def = 0) const {
        return (int)std::llround(getNum(k, def));
    }
    int64_t getInt64(const std::string& k, int64_t def = 0) const {
        if (type != Obj) return def;
        auto it = obj.find(k);
        return (it != obj.end() && it->second.type == Num) ? (int64_t)std::llround(it->second.num) : def;
    }
    std::string getStr(const std::string& k, const std::string& def = "") const {
        if (type != Obj) return def;
        auto it = obj.find(k);
        return (it != obj.end() && it->second.type == Str) ? it->second.str : def;
    }
    std::wstring getWStr(const std::string& k, const std::wstring& def = L"") const {
        if (type != Obj) return def;
        auto it = obj.find(k);
        return (it != obj.end() && it->second.type == Str) ? Utf8ToWide(it->second.str) : def;
    }
    const Json* get(const std::string& k) const {
        if (type != Obj) return nullptr;
        auto it = obj.find(k);
        return it == obj.end() ? nullptr : &it->second;
    }

    static std::string escape(std::string_view s) {
        std::string out;
        out.reserve(s.size() + 2);
        out.push_back('"');
        for (unsigned char c : s) {
            switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back((char)c);
                }
            }
        }
        out.push_back('"');
        return out;
    }

    std::string dump() const {
        std::string out;
        dumpTo(out);
        return out;
    }
    void dumpTo(std::string& out) const {
        switch (type) {
        case Null: out += "null"; break;
        case Bool: out += (b ? "true" : "false"); break;
        case Num: {
            if (!std::isfinite(num)) { out += "0"; break; }
            double ip = 0;
            if (std::modf(num, &ip) == 0.0 && std::fabs(num) < 1e15) {
                char buf[48]; snprintf(buf, sizeof(buf), "%.0f", num); out += buf;
            } else {
                char buf[48]; snprintf(buf, sizeof(buf), "%.10g", num); out += buf;
            }
            break;
        }
        case Str: out += escape(str); break;
        case Arr:
            out.push_back('[');
            for (size_t i = 0; i < arr.size(); ++i) {
                if (i) out.push_back(',');
                arr[i].dumpTo(out);
            }
            out.push_back(']');
            break;
        case Obj: {
            out.push_back('{');
            bool first = true;
            for (const auto& [k, v] : obj) {
                if (!first) out.push_back(',');
                first = false;
                out += escape(k);
                out.push_back(':');
                v.dumpTo(out);
            }
            out.push_back('}');
            break;
        }
        }
    }

    static bool parse(std::string_view src, Json& out) {
        size_t pos = 0;
        auto skip = [&]() {
            while (pos < src.size() && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\r' || src[pos] == '\n')) ++pos;
        };
        auto parseHex4 = [&](uint32_t& code) -> bool {
            if (pos + 4 > src.size()) return false;
            code = 0;
            for (int i = 0; i < 4; ++i) {
                char c = src[pos++];
                code <<= 4;
                if (c >= '0' && c <= '9') code |= (uint32_t)(c - '0');
                else if (c >= 'a' && c <= 'f') code |= (uint32_t)(c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') code |= (uint32_t)(c - 'A' + 10);
                else return false;
            }
            return true;
        };
        auto appendUtf8 = [](std::string& dst, uint32_t cp) {
            if (cp < 0x80) dst.push_back((char)cp);
            else if (cp < 0x800) {
                dst.push_back((char)(0xC0 | (cp >> 6)));
                dst.push_back((char)(0x80 | (cp & 0x3F)));
            } else if (cp < 0x10000) {
                dst.push_back((char)(0xE0 | (cp >> 12)));
                dst.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                dst.push_back((char)(0x80 | (cp & 0x3F)));
            } else {
                dst.push_back((char)(0xF0 | (cp >> 18)));
                dst.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
                dst.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                dst.push_back((char)(0x80 | (cp & 0x3F)));
            }
        };
        auto parseStr = [&](std::string& dst) -> bool {
            skip();
            if (pos >= src.size() || src[pos++] != '"') return false;
            dst.clear();
            while (pos < src.size()) {
                unsigned char uc = (unsigned char)src[pos++];
                if (uc == '"') return true;
                if (uc < 0x20) return false; // RFC 8259 forbids unescaped control characters
                if (uc == '\\') {
                    if (pos >= src.size()) return false;
                    char e = src[pos++];
                    switch (e) {
                    case '"': dst.push_back('"'); break;
                    case '\\': dst.push_back('\\'); break;
                    case '/': dst.push_back('/'); break;
                    case 'b': dst.push_back('\b'); break;
                    case 'f': dst.push_back('\f'); break;
                    case 'n': dst.push_back('\n'); break;
                    case 'r': dst.push_back('\r'); break;
                    case 't': dst.push_back('\t'); break;
                    case 'u': {
                        uint32_t hi = 0;
                        if (!parseHex4(hi)) return false;
                        if (hi >= 0xD800 && hi <= 0xDBFF) {
                            if (pos + 2 > src.size() || src[pos] != '\\' || src[pos + 1] != 'u')
                                return false;
                            pos += 2;
                            uint32_t lo = 0;
                            if (!parseHex4(lo) || lo < 0xDC00 || lo > 0xDFFF) return false;
                            hi = 0x10000 + (((hi - 0xD800) << 10) | (lo - 0xDC00));
                        } else if (hi >= 0xDC00 && hi <= 0xDFFF) {
                            return false;
                        }
                        appendUtf8(dst, hi);
                        break;
                    }
                    default: return false;
                    }
                } else {
                    dst.push_back((char)uc);
                }
            }
            return false;
        };
        auto parseNum = [&](Json& node) -> bool {
            size_t start = pos;
            if (pos < src.size() && src[pos] == '-') ++pos;
            if (pos >= src.size()) return false;
            if (src[pos] == '0') {
                ++pos;
            } else if (src[pos] >= '1' && src[pos] <= '9') {
                while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9') ++pos;
            } else {
                return false;
            }
            if (pos < src.size() && src[pos] == '.') {
                ++pos;
                if (pos >= src.size() || src[pos] < '0' || src[pos] > '9') return false;
                while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9') ++pos;
            }
            if (pos < src.size() && (src[pos] == 'e' || src[pos] == 'E')) {
                ++pos;
                if (pos < src.size() && (src[pos] == '+' || src[pos] == '-')) ++pos;
                if (pos >= src.size() || src[pos] < '0' || src[pos] > '9') return false;
                while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9') ++pos;
            }
            std::string numStr(src.substr(start, pos - start));
            char* endPtr = nullptr;
            errno = 0;
            double v = std::strtod(numStr.c_str(), &endPtr);
            if (errno == ERANGE || endPtr != numStr.c_str() + numStr.size() || !std::isfinite(v))
                return false;
            node = Json::makeNum(v);
            return true;
        };
        auto parseVal = [&](auto& self, Json& node, int depth) -> bool {
            if (depth > 64) return false;
            skip();
            if (pos >= src.size()) return false;
            char c = src[pos];
            if (c == '{') {
                ++pos;
                node = Json::makeObj();
                skip();
                if (pos < src.size() && src[pos] == '}') { ++pos; return true; }
                while (pos < src.size()) {
                    std::string k;
                    if (!parseStr(k)) return false;
                    skip();
                    if (pos >= src.size() || src[pos++] != ':') return false;
                    Json v;
                    if (!self(self, v, depth + 1)) return false;
                    node.obj[std::move(k)] = std::move(v);
                    skip();
                    if (pos < src.size() && src[pos] == ',') { ++pos; continue; }
                    if (pos < src.size() && src[pos] == '}') { ++pos; return true; }
                    return false;
                }
                return false;
            }
            if (c == '[') {
                ++pos;
                node = Json::makeArr();
                skip();
                if (pos < src.size() && src[pos] == ']') { ++pos; return true; }
                while (pos < src.size()) {
                    Json v;
                    if (!self(self, v, depth + 1)) return false;
                    node.arr.push_back(std::move(v));
                    skip();
                    if (pos < src.size() && src[pos] == ',') { ++pos; continue; }
                    if (pos < src.size() && src[pos] == ']') { ++pos; return true; }
                    return false;
                }
                return false;
            }
            if (c == '"') {
                node = Json::makeStr("");
                return parseStr(node.str);
            }
            if (src.substr(pos, 4) == "true") { pos += 4; node = Json::makeBool(true); return true; }
            if (src.substr(pos, 5) == "false") { pos += 5; node = Json::makeBool(false); return true; }
            if (src.substr(pos, 4) == "null") { pos += 4; node = Json::makeNull(); return true; }
            if (c == '-' || (c >= '0' && c <= '9')) return parseNum(node);
            return false;
        };
        Json parsed;
        if (!parseVal(parseVal, parsed, 0)) return false;
        skip();
        if (pos != src.size()) return false; // strict trailing-EOF check (BUG-31)
        out = std::move(parsed);
        return true;
    }
};

// Durable atomic file writer (BUG-09): unique PID/TID/tick/counter temp filename,
// OS-level FlushFileBuffers, atomic MoveFileExW with MOVEFILE_WRITE_THROUGH, cleanup on error.
inline bool WriteFileAtomic(const std::filesystem::path& path, std::string_view data) {
    if (path.empty()) return false;
    std::error_code ec;
    auto parent = path.parent_path();
    if (!parent.empty()) std::filesystem::create_directories(parent, ec);

    static std::atomic<uint64_t> s_tempCounter{0};
    DWORD pid = GetCurrentProcessId();
    DWORD tid = GetCurrentThreadId();
    ULONGLONG tick = GetTickCount64();
    HANDLE hFile = INVALID_HANDLE_VALUE;
    std::filesystem::path tmp;

    for (int attempt = 0; attempt < 8; ++attempt) {
        uint64_t seq = s_tempCounter.fetch_add(1, std::memory_order_relaxed);
        wchar_t suffix[96]{};
        swprintf_s(suffix, L".%lu.%lu.%llu.%llu.tmp",
                   (unsigned long)pid, (unsigned long)tid,
                   (unsigned long long)tick, (unsigned long long)seq);
        tmp = path;
        tmp += suffix;
        hFile = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hFile != INVALID_HANDLE_VALUE) break;
        if (GetLastError() != ERROR_FILE_EXISTS) return false;
    }
    if (hFile == INVALID_HANDLE_VALUE) return false;

    const char* ptr = data.data();
    size_t remaining = data.size();
    bool ok = true;
    while (remaining > 0) {
        DWORD chunk = (DWORD)(std::min)(remaining, (size_t)(16ULL * 1024 * 1024));
        DWORD written = 0;
        if (!WriteFile(hFile, ptr, chunk, &written, nullptr) || written == 0) {
            ok = false;
            break;
        }
        ptr += written;
        remaining -= written;
    }
    if (ok && !FlushFileBuffers(hFile)) ok = false;
    CloseHandle(hFile);

    if (!ok) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    bool moved = false;
    for (int attempt = 0; attempt < 16; ++attempt) {
        if (MoveFileExW(tmp.c_str(), path.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            moved = true;
            break;
        }
        DWORD err = GetLastError();
        if (err != ERROR_ACCESS_DENIED && err != ERROR_SHARING_VIOLATION && err != ERROR_LOCK_VIOLATION)
            break;
        Sleep((DWORD)(1 + (attempt < 8 ? attempt : 8)));
    }
    if (!moved) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

// Bounded single-pass Win32 file reader (BUG-31). Rejects files larger than maxBytes.
inline bool ReadFileAll(const std::filesystem::path& path, std::string& out, size_t maxBytes = kMaxReadFileBytes) {
    out.clear();
    if (path.empty()) return false;
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(hFile, &sz) || sz.QuadPart < 0 || (uint64_t)sz.QuadPart > (uint64_t)maxBytes) {
        CloseHandle(hFile);
        return false;
    }
    size_t total = (size_t)sz.QuadPart;
    out.resize(total);
    size_t offset = 0;
    bool ok = true;
    while (offset < total) {
        DWORD chunk = (DWORD)(std::min)(total - offset, (size_t)(16ULL * 1024 * 1024));
        DWORD got = 0;
        if (!ReadFile(hFile, out.data() + offset, chunk, &got, nullptr)) {
            ok = false;
            break;
        }
        if (got == 0) {
            out.resize(offset);
            break;
        }
        offset += got;
    }
    CloseHandle(hFile);
    if (!ok) {
        out.clear();
        return false;
    }
    return true;
}

// ------------------------------------------------------------------ Search Engines (Engine.swift)
struct EngineDef {
    const wchar_t* id;
    const wchar_t* title;
    const wchar_t* urlTemplate;
    const wchar_t* suggestTemplate;
};

struct CustomEngineDef {
    std::wstring id;
    std::wstring name;
    std::wstring keyword;        // optional bang/shortcut e.g. "gh", "w", "yt"
    std::wstring urlTemplate;    // must contain %s or {searchTerms}
    std::wstring suggestTemplate;

    Json toJson() const {
        Json j = Json::makeObj();
        j.obj["id"] = Json::makeWStr(id);
        j.obj["name"] = Json::makeWStr(name);
        if (!keyword.empty()) j.obj["keyword"] = Json::makeWStr(keyword);
        j.obj["urlTemplate"] = Json::makeWStr(urlTemplate);
        if (!suggestTemplate.empty()) j.obj["suggestTemplate"] = Json::makeWStr(suggestTemplate);
        return j;
    }
    static bool fromJson(const Json& j, CustomEngineDef& out) {
        if (j.type != Json::Obj) return false;
        out.id = j.getWStr("id");
        out.name = j.getWStr("name");
        out.keyword = j.getWStr("keyword");
        out.urlTemplate = j.getWStr("urlTemplate");
        out.suggestTemplate = j.getWStr("suggestTemplate");
        return !out.name.empty() && !out.urlTemplate.empty();
    }
};

inline constexpr EngineDef kEngines[] = {
    {L"google",     L"Google",       L"https://www.google.com/search?q=%s",            L"https://suggestqueries.google.com/complete/search?client=firefox&q=%s"},
    {L"duckduckgo", L"DuckDuckGo",   L"https://duckduckgo.com/?q=%s",                  L"https://duckduckgo.com/ac/?q=%s&type=list"},
    {L"bing",       L"Bing",         L"https://www.bing.com/search?q=%s",              L"https://www.bing.com/osjson.aspx?query=%s"},
    {L"ecosia",     L"Ecosia",       L"https://www.ecosia.org/search?q=%s",            L"https://ac.ecosia.org/autocomplete?q=%s&type=list"},
    {L"startpage",  L"Startpage",    L"https://www.startpage.com/sp/search?query=%s",  L"https://www.startpage.com/osuggestions?q=%s"},
    {L"kagi",       L"Kagi",         L"https://kagi.com/search?q=%s",                  L"https://kagi.com/api/autosuggest?q=%s"},
    {L"brave",      L"Brave Search", L"https://search.brave.com/search?q=%s",          L"https://search.brave.com/api/suggest?q=%s"},
    {L"qwant",      L"Qwant",        L"https://www.qwant.com/?q=%s",                   L"https://api.qwant.com/api/suggest/?q=%s&client=opensearch"},
    {L"custom",     L"Custom",       L"",                                              L""},
};

inline std::wstring PercentEncodeQuery(std::wstring_view s) {
    std::string bytes = WideToUtf8(s);
    std::wstring out;
    out.reserve(bytes.size() * 2);
    constexpr wchar_t hex[] = L"0123456789ABCDEF";
    for (unsigned char b : bytes) {
        if ((b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z') ||
            (b >= '0' && b <= '9') || b == '-' || b == '.' || b == '_' || b == '~') {
            out.push_back((wchar_t)b);
        } else {
            out.push_back(L'%');
            out.push_back(hex[b >> 4]);
            out.push_back(hex[b & 15]);
        }
    }
    return out;
}

inline std::wstring NormalizeEngineTemplate(std::wstring_view raw) {
    std::wstring c(raw);
    while (!c.empty() && std::iswspace(c.front())) c.erase(c.begin());
    while (!c.empty() && std::iswspace(c.back())) c.pop_back();
    size_t p = 0;
    while ((p = c.find(L"{searchTerms}", p)) != std::wstring::npos) { c.replace(p, 13, L"%s"); p += 2; }
    if (!c.empty() && c.find(L"://") == std::wstring::npos) c = L"https://" + c;
    if (c.find(L"%s") != std::wstring::npos &&
        (StartsWithIgnoreCaseAscii(c, L"http://") || StartsWithIgnoreCaseAscii(c, L"https://")))
        return c;
    return {};
}

inline std::wstring EngineTemplate(const std::wstring& id, const std::wstring& custom) {
    if (id == L"custom") {
        auto normalized = NormalizeEngineTemplate(custom);
        return normalized.empty() ? kEngines[0].urlTemplate : normalized;
    }
    for (const auto& e : kEngines) {
        if (id == e.id && e.urlTemplate[0]) return e.urlTemplate;
    }
    return kEngines[0].urlTemplate;
}

inline std::wstring ApplySearchTemplate(std::wstring_view tmpl, std::wstring_view query) {
    std::wstring out(tmpl);
    std::wstring encoded = PercentEncodeQuery(query);
    size_t pos = out.find(L"%s");
    if (pos == std::wstring::npos) return L"https://www.google.com/search?q=" + encoded;
    out.replace(pos, 2, encoded);
    return out;
}

inline std::wstring HostOfUrl(std::wstring_view url) {
    auto schemeEnd = url.find(L"://");
    size_t start = schemeEnd == std::wstring_view::npos ? 0 : schemeEnd + 3;
    size_t end = url.find_first_of(L"/?#", start);
    auto host = url.substr(start, end == std::wstring_view::npos ? url.size() - start : end - start);
    auto at = host.rfind(L'@');
    if (at != std::wstring_view::npos) host = host.substr(at + 1);
    if (!host.empty() && host.front() == L'[') {
        auto closeBracket = host.find(L']');
        if (closeBracket != std::wstring_view::npos) host = host.substr(0, closeBracket + 1);
    } else {
        auto colon = host.find(L':');
        if (colon != std::wstring_view::npos) host = host.substr(0, colon);
    }
    return ToLowerCopy(host);
}

inline std::wstring PrettyUrl(std::wstring_view url) {
    if (url.empty() || url == L"about:blank") return L"";
    if (StartsWithIgnoreCaseAscii(url, L"search://")) return std::wstring(url);
    auto h = HostOfUrl(url);
    if (h.starts_with(L"www.")) h.erase(0, 4);
    return h.empty() ? std::wstring(url) : h;
}

inline bool IsInternalUrl(std::wstring_view url) {
    return StartsWithIgnoreCaseAscii(url, L"search://") || StartsWithIgnoreCaseAscii(url, L"sappion://") ||
           EqualsIgnoreCaseAscii(url, L"chrome://extensions");
}

inline bool IsLoopbackHost(std::wstring_view host) noexcept {
    std::wstring low = ToLowerCopy(host);
    return low == L"localhost" || low == L"127.0.0.1" || low == L"::1" || low == L"[::1]" ||
           low.ends_with(L".localhost");
}

// Rejects pseudo-schemes (javascript:, data:, vbscript:, etc.) so NormalizeAddress never promotes them to URLs (BUG-31).
inline bool IsUnsafePseudoScheme(std::wstring_view input) noexcept {
    auto colon = input.find(L':');
    if (colon == std::wstring_view::npos || colon == 0) return false;
    auto slash = input.find(L'/');
    if (slash != std::wstring_view::npos && slash < colon) return false;
    std::wstring_view scheme = input.substr(0, colon);
    if (!((scheme[0] >= L'a' && scheme[0] <= L'z') || (scheme[0] >= L'A' && scheme[0] <= L'Z')))
        return false;
    for (wchar_t c : scheme) {
        bool ok = (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
                  (c >= L'0' && c <= L'9') || c == L'+' || c == L'-' || c == L'.';
        if (!ok) return false;
    }
    constexpr std::wstring_view kBlocked[] = {
        L"javascript", L"vbscript", L"data", L"blob", L"jscript", L"livescript",
        L"mocha", L"filesystem", L"about", L"mailto", L"tel", L"sms", L"ftp",
        L"chrome", L"edge", L"view-source"
    };
    for (auto b : kBlocked) {
        if (EqualsIgnoreCaseAscii(scheme, b)) return true;
    }
    return false;
}

inline bool IsValidPortDigits(std::wstring_view s) noexcept {
    if (s.empty() || s.size() > 5) return false;
    unsigned val = 0;
    for (wchar_t c : s) {
        if (c < L'0' || c > L'9') return false;
        val = val * 10u + (unsigned)(c - L'0');
    }
    return val >= 1u && val <= 65535u;
}

// HTTPS-first upgrade helper (BUG-32). Leaves loopback, non-http, and excepted hosts unchanged.
inline std::wstring upgradeToHttps(std::wstring_view url, bool skipLocal = true) {
    if (!StartsWithIgnoreCaseAscii(url, L"http://")) return std::wstring(url);
    if (skipLocal && IsLoopbackHost(HostOfUrl(url))) return std::wstring(url);
    return L"https://" + std::wstring(url.substr(7));
}

// True when host (or a parent domain of it, ignoring a leading www.) is on the
// never-upgrade-to-https list (#671: hosts that only work over plain http).
inline bool IsHttpExceptionHost(std::wstring_view host,
                                const std::vector<std::wstring>& httpExceptions) {
    std::wstring bare = ToLowerCopy(host);
    if (bare.starts_with(L"www.")) bare.erase(0, 4);
    for (const auto& ex : httpExceptions) {
        std::wstring exLow = ToLowerCopy(ex);
        if (exLow.starts_with(L"www.")) exLow.erase(0, 4);
        if (!exLow.empty() && (bare == exLow || bare.ends_with(L"." + exLow)))
            return true;
    }
    return false;
}

inline std::wstring upgradeToHttps(std::wstring_view url,
                                   const std::vector<std::wstring>& httpExceptions,
                                   bool skipLocal = true) {
    if (!StartsWithIgnoreCaseAscii(url, L"http://")) return std::wstring(url);
    std::wstring host = HostOfUrl(url);
    if (skipLocal && IsLoopbackHost(host)) return std::wstring(url);
    if (IsHttpExceptionHost(host, httpExceptions)) return std::wstring(url);
    return L"https://" + std::wstring(url.substr(7));
}

inline std::wstring downgradeToHttp(std::wstring_view url) {
    if (!StartsWithIgnoreCaseAscii(url, L"https://")) return std::wstring(url);
    return L"http://" + std::wstring(url.substr(8));
}

inline bool isHttpsUpgradeCandidate(std::wstring_view url, bool skipLocal = true) noexcept {
    if (!StartsWithIgnoreCaseAscii(url, L"http://")) return false;
    return !(skipLocal && IsLoopbackHost(HostOfUrl(url)));
}

inline bool isHttpsUpgradeCandidate(std::wstring_view url,
                                    const std::vector<std::wstring>& httpExceptions,
                                    bool skipLocal = true) {
    if (!StartsWithIgnoreCaseAscii(url, L"http://")) return false;
    std::wstring host = HostOfUrl(url);
    if (skipLocal && IsLoopbackHost(host)) return false;
    return !IsHttpExceptionHost(host, httpExceptions);
}

inline bool IsLikelyDirectUrl(std::wstring_view input) {
    while (!input.empty() && std::iswspace(input.front())) input.remove_prefix(1);
    while (!input.empty() && std::iswspace(input.back())) input.remove_suffix(1);
    if (input.empty() || input == L"about:blank") return true;
    if (EqualsIgnoreCaseAscii(input, L"chrome://extensions")) return true;
    if (IsInternalUrl(input)) return true;
    if (StartsWithIgnoreCaseAscii(input, L"http://") ||
        StartsWithIgnoreCaseAscii(input, L"https://") ||
        StartsWithIgnoreCaseAscii(input, L"file://")) return true;
    if (IsUnsafePseudoScheme(input)) return false;
    if (input.find_first_of(L" \t\r\n") != std::wstring_view::npos) return false;
    if (input.find(L"://") != std::wstring_view::npos) return false;

    const auto slash = input.find(L'/');
    auto host = input.substr(0, slash);
    if (host.empty()) return false;

    // Bracketed IPv6 host e.g. [::1] or [::1]:8080
    if (host.front() == L'[') {
        auto close = host.find(L']');
        if (close == std::wstring_view::npos) return false;
        if (close + 1 < host.size()) {
            if (host[close + 1] != L':') return false;
            return IsValidPortDigits(host.substr(close + 2));
        }
        return true;
    }

    auto colon = host.find(L':');
    std::wstring_view hostOnly = host;
    if (colon != std::wstring_view::npos) {
        // Must be host:validPort (never scheme:payload like javascript:a.b()!)
        if (!IsValidPortDigits(host.substr(colon + 1))) return false;
        hostOnly = host.substr(0, colon);
    }
    if (hostOnly.empty()) return false;
    if (EqualsIgnoreCaseAscii(hostOnly, L"localhost") || hostOnly == L"127.0.0.1")
        return true;
    if (hostOnly.find(L'.') == std::wstring_view::npos) return false;
    if (hostOnly.front() == L'.' || hostOnly.back() == L'.') return false;
    return true;
}

inline std::wstring NormalizeAddress(std::wstring_view input,
                                     const std::wstring& engineId = L"google",
                                     const std::wstring& customTemplate = L"",
                                     bool httpsFirst = true,
                                     const std::vector<std::wstring>& httpExceptions = {}) {
    while (!input.empty() && std::iswspace(input.front())) input.remove_prefix(1);
    while (!input.empty() && std::iswspace(input.back())) input.remove_suffix(1);
    if (input.empty() || EqualsIgnoreCaseAscii(input, L"about:blank")) return L"about:blank";
    std::wstring s(input);
    if (EqualsIgnoreCaseAscii(s, L"chrome://extensions")) return L"search://settings/extensions";
    if (StartsWithIgnoreCaseAscii(s, L"sappion://")) return L"search://" + s.substr(10);
    if (StartsWithIgnoreCaseAscii(s, L"search://")) return s;
    if (StartsWithIgnoreCaseAscii(s, L"http://"))
        return httpsFirst ? upgradeToHttps(s, httpExceptions, true) : s;
    if (StartsWithIgnoreCaseAscii(s, L"https://") || StartsWithIgnoreCaseAscii(s, L"file://"))
        return s;

    if (!IsUnsafePseudoScheme(s) && IsLikelyDirectUrl(s)) {
        std::wstring host = HostOfUrl(s);
        bool stayHttp = IsLoopbackHost(host) || IsHttpExceptionHost(host, httpExceptions);
        return (stayHttp ? L"http://" : L"https://") + s;
    }

    return ApplySearchTemplate(EngineTemplate(engineId, customTemplate), s);
}

// ------------------------------------------------------------------ Preferences (Prefs.swift)
struct HomeLink {
    std::wstring name, url;
};

inline bool ValidThemeColor(std::wstring_view color) {
    return color.size() == 7 && color.front() == L'#' &&
        color.find_first_not_of(L"0123456789abcdefABCDEF", 1) == color.npos;
}

inline bool ReadHomeLinks(const Json& list, std::vector<HomeLink>& links) {
    if (list.type != Json::Arr || list.arr.size() > 6) return false;
    std::vector<HomeLink> clean;
    for (auto& entry : list.arr) {
        HomeLink link{entry.getWStr("name"), entry.getWStr("url")};
        if (link.name.empty() || link.name.size() > 24 || link.url.size() > 2048 ||
            !link.url.starts_with(L"https://") || HostOfUrl(link.url).empty() ||
            link.url.find_first_of(L"\\@") != link.url.npos ||
            std::any_of(link.url.begin(), link.url.end(), [](wchar_t c) { return c <= 32 || c == 127; }) ||
            std::any_of(link.name.begin(), link.name.end(), [](wchar_t c) { return c < 32; })) return false;
        clean.push_back(std::move(link));
    }
    links = std::move(clean);
    return true;
}

struct Preferences {
    // Appearance
    std::wstring look = L"system";            // light, dark, system
    bool sidebar = true;                      // true = left/right column, false = top tab strip
    std::wstring sidebarPosition = L"left";   // left, right
    int columnWidth = 232;                    // 120..420 (120 enables narrow icon-strip mode)
    bool sidebarFolded = false;
    bool sidebarIcons = false;
    bool sidebarRoomy = false;
    bool layoutCards = true;
    bool compactStrip = false;
    bool tabsHighContrast = false;
    bool tabsAddress = true;
    bool tabsMemory = false;
    bool tabsDimSleeping = true;
    std::wstring glyph = L"icons";            // icons, letters
    std::wstring pinCorner = L"rounded";      // sharp, boxy, rounded, round
    std::wstring homeTheme = L"off";
    std::wstring colorStart = L"#112638", colorEnd = L"#336a73", gradientDirection = L"diagonal";
    bool showBrand = true;
    std::vector<HomeLink> homeLinks;
    keys::Overrides keyEdits;
    const wchar_t* shortcut(const wchar_t* original) const { return keys::label(keyEdits, original); }
    bool homeGrid = true;
    bool bookmarksBar = false;
    bool pagesDusk = false;

    // Motion & High-refresh
    bool animationsEnabled = true;            // high-refresh micro-animations toggle
    bool reduceMotion = false;                // accessibility override

    // General / Downloads / Startup / Window placement
    bool startFresh = false;
    bool startupSessionRestore = true;        // true = restore previous session on startup
    bool quitConfirm = false;
    std::wstring downloadsDir;
    bool downloadsAsk = false;
    std::wstring downloadsOpen = L"tab";      // tab, panel
    int downloadMaxConnections = 8;           // 1..16 parallel WinHTTP range connections
    bool spacesEnabled = true;
    std::wstring activeProfileId = L"Default";
    std::wstring splitLayout = L"vertical";   // vertical, horizontal, grid3, grid4
    bool windowMaximized = false;
    int windowX = 0;
    int windowY = 0;
    int windowW = 0;
    int windowH = 0;

    // Tabs / Memory / History
    bool tabsSleep = true;
    std::wstring tabsSleepPace = L"normal";   // later, normal, sooner
    int autoSuspendTimeoutSec = 1800;         // 60..86400 seconds (default 30 min)
    int liveTabBudgetOverride = 0;            // 0 = auto RAM tier, else 1..64
    int historyCap = 2000;                    // upstream History.swift cap = 2000 (100..20000)
    std::wstring tabsNewPlace = L"next";      // next, top, end
    bool tabsCloseGoesBack = false;
    bool tabsKeepWindow = false;
    bool tabsDropOnto = true;

    // Browsing / Search / Reading / PDF / Screenshot / Video
    std::wstring searchEngine = L"google";
    std::wstring searchCustom;
    std::wstring searchCustomSuggest;
    std::vector<CustomEngineDef> customEngines;
    bool searchSuggest = false;
    double pageZoom = 1.0;
    bool readerFollows = true;
    bool pdfToolbarEnabled = true;
    bool pdfOpenInTab = false; // open PDF downloads in a tab instead of saving (#672)
    std::wstring screenshotMode = L"save_and_copy"; // save, copy, save_and_copy
    bool hidingShapes = false;
    bool wheelZoom = false;
    bool keysBackspaceBack = false;
    bool linksPeek = true;

    // Passwords & Hello
    bool passwordsSave = false; // Explicit opt-in on new profiles.
    bool passwordsFill = false; // WebView2 general form autofill only.
    bool passwordsHelloPrompt = true;         // Require Windows Hello before revealing/copying secrets
    bool passkeysEnabled = true;

    // Privacy, Security & Shield
    bool shieldEnabled = true;
    std::vector<std::wstring> shieldPaused;
    bool privacyClickIds = true;
    bool privacyGpc = true;
    bool privacyHttpsFirst = true;
    std::wstring thirdPartyCookiesMode = L"block"; // allow, block_trackers, block
    std::wstring trackingPrevention = L"balanced"; // none, basic, balanced, strict
    bool blockThirdPartyCookies = true;
    bool phishingProtection = true;           // local homograph/phishing check (zero telemetry)
    bool smartScreenEnabled = false;          // opt-in WebView2 SmartScreen/reputation check (off by default)
    bool notificationsAsk = true;
    bool notificationsPaused = false;

    // Updates / Dev
    bool updateAuto = true;
    bool devToolsEnabled = true;
    std::wstring lastSettingsPage = L"general";

    bool shouldAnimate() const noexcept { return animationsEnabled && !reduceMotion; }

    static int timeoutForPace(std::wstring_view pace) noexcept {
        if (pace == L"sooner") return 600;   // 10 min
        if (pace == L"later") return 7200;   // 2 h
        return 1800;                         // 30 min
    }

    void load(const std::filesystem::path& file) {
        std::string text;
        if (!ReadFileAll(file, text)) return;
        Json j;
        if (!Json::parse(text, j) || j.type != Json::Obj) return;

        auto assignEnum = [&](const char* k, std::wstring& dst, std::initializer_list<std::wstring_view> allowed) {
            if (j.hasNonNull(k)) {
                auto v = j.getWStr(k, dst);
                if (IsValidOneOf(v, allowed)) dst = std::move(v);
            }
        };

        assignEnum("look", look, {L"light", L"dark", L"system"});
        sidebar = j.getBool("sidebar", sidebar);
        assignEnum("sidebar.position", sidebarPosition, {L"left", L"right"});
        columnWidth = std::clamp(j.getInt("sidebar.width", columnWidth), 120, 420);
        sidebarFolded = j.getBool("sidebar.folded", sidebarFolded);
        sidebarIcons = j.getBool("sidebar.icons", sidebarIcons);
        sidebarRoomy = j.getBool("sidebar.roomy", sidebarRoomy);
        layoutCards = j.getBool("layout.cards", layoutCards);
        compactStrip = j.getBool("tabs.compact", compactStrip);
        tabsHighContrast = j.getBool("tabs.highContrast", tabsHighContrast);
        tabsAddress = j.getBool("tabs.address", tabsAddress);
        tabsMemory = j.getBool("tabs.memory", tabsMemory);
        tabsDimSleeping = j.getBool("tabs.sleep.dim", tabsDimSleeping);
        assignEnum("glyph", glyph, {L"icons", L"letters"});
        assignEnum("pins.corner", pinCorner, {L"sharp", L"boxy", L"rounded", L"round"});
        assignEnum("home.theme", homeTheme, {L"off", L"minimal", L"aurora", L"dusk", L"paper", L"forest", L"grid", L"ocean", L"rose", L"graphite", L"amber", L"custom", L"image"});
        if (ValidThemeColor(j.getWStr("home.start"))) colorStart = j.getWStr("home.start");
        if (ValidThemeColor(j.getWStr("home.end"))) colorEnd = j.getWStr("home.end");
        assignEnum("home.direction", gradientDirection, {L"diagonal", L"horizontal", L"vertical"});
        showBrand = j.getBool("home.brand", showBrand);
        if (const auto* links = j.get("home.links")) ReadHomeLinks(*links, homeLinks);
        if (const auto* keysJson = j.get("keyboard.bindings"); keysJson && keysJson->type == Json::Obj) {
            keys::Overrides edits;
            for (const auto& [original, v] : keysJson->obj)
                edits.emplace(Utf8ToWide(original), Utf8ToWide(v.str));
            if (keys::valid(edits)) keyEdits = std::move(edits);
        }
        homeGrid = j.getBool("home.grid", homeGrid);
        bookmarksBar = j.getBool("bookmarks.bar", bookmarksBar);
        pagesDusk = j.getBool("pages.dusk", pagesDusk);

        animationsEnabled = j.getBool("ui.animations", animationsEnabled);
        reduceMotion = j.getBool("ui.reduceMotion", reduceMotion);

        startFresh = j.getBool("start.fresh", startFresh);
        if (j.hasNonNull("startup.restore")) {
            startupSessionRestore = j.getBool("startup.restore", startupSessionRestore);
        } else {
            startupSessionRestore = !startFresh;
        }
        quitConfirm = j.getBool("quit.confirm", quitConfirm);
        downloadsDir = j.getWStr("downloads", downloadsDir);
        downloadsAsk = j.getBool("downloads.ask", downloadsAsk);
        assignEnum("downloads.open", downloadsOpen, {L"tab", L"panel"});
        downloadMaxConnections = std::clamp(j.getInt("downloads.maxConnections", downloadMaxConnections), 1, 16);
        spacesEnabled = j.getBool("spaces", spacesEnabled);
        activeProfileId = j.getWStr("profile.active", activeProfileId);
        if (activeProfileId.empty()) activeProfileId = L"Default";
        assignEnum("split.layout", splitLayout, {L"vertical", L"horizontal", L"grid3", L"grid4"});
        windowMaximized = j.getBool("window.maximized", windowMaximized);
        windowX = j.getInt("window.x", windowX);
        windowY = j.getInt("window.y", windowY);
        windowW = std::max(0, j.getInt("window.w", windowW));
        windowH = std::max(0, j.getInt("window.h", windowH));

        tabsSleep = j.getBool("tabs.sleep", tabsSleep);
        assignEnum("tabs.sleep.pace", tabsSleepPace, {L"later", L"normal", L"sooner"});
        if (j.hasNonNull("tabs.sleep.timeoutSec")) {
            autoSuspendTimeoutSec = std::clamp(j.getInt("tabs.sleep.timeoutSec", autoSuspendTimeoutSec), 60, 86400);
        } else {
            autoSuspendTimeoutSec = timeoutForPace(tabsSleepPace);
        }
        liveTabBudgetOverride = std::clamp(j.getInt("tabs.liveBudgetOverride", liveTabBudgetOverride), 0, 64);
        historyCap = std::clamp(j.getInt("history.cap", historyCap), 100, 20000);
        assignEnum("tabs.newPlace", tabsNewPlace, {L"next", L"top", L"end"});
        tabsCloseGoesBack = j.getBool("tabs.closeGoesBack", tabsCloseGoesBack);
        tabsKeepWindow = j.getBool("tabs.keepWindow", tabsKeepWindow);
        tabsDropOnto = j.getBool("tabs.dropOnto", tabsDropOnto);

        searchEngine = j.getWStr("search.engine", searchEngine);
        searchCustom = j.getWStr("search.custom", searchCustom);
        searchCustomSuggest = j.getWStr("search.customSuggest", searchCustomSuggest);
        customEngines.clear();
        if (auto* arr = j.get("search.customEngines"); arr && arr->type == Json::Arr) {
            for (const auto& item : arr->arr) {
                CustomEngineDef def;
                if (CustomEngineDef::fromJson(item, def)) customEngines.push_back(std::move(def));
            }
        }
        searchSuggest = j.getBool("search.suggest", searchSuggest);
        pageZoom = std::clamp(j.getNum("pageZoom", pageZoom), 0.5, 3.0);
        readerFollows = j.getBool("reader.follows", readerFollows);
        pdfToolbarEnabled = j.getBool("pdf.toolbar", pdfToolbarEnabled);
        pdfOpenInTab = j.getBool("pdf.openInTab", pdfOpenInTab);
        assignEnum("screenshot.mode", screenshotMode, {L"save", L"copy", L"save_and_copy"});
        hidingShapes = j.getBool("hiding.shapes", hidingShapes);
        wheelZoom = j.getBool("wheel.zoom", wheelZoom);
        keysBackspaceBack = j.getBool("keys.backspaceBack", keysBackspaceBack);
        linksPeek = j.getBool("links.peek", linksPeek);

        passwordsSave = j.getBool("passwords.save", passwordsSave);
        passwordsFill = j.getBool("passwords.fill", passwordsFill);
        passwordsHelloPrompt = j.getBool("passwords.helloPrompt", passwordsHelloPrompt);
        passkeysEnabled = j.getBool("passkeys", passkeysEnabled);

        shieldEnabled = j.getBool("shield", shieldEnabled);
        shieldPaused.clear();
        if (auto* arr = j.get("shield.paused"); arr && arr->type == Json::Arr) {
            for (const auto& item : arr->arr)
                if (item.type == Json::Str) shieldPaused.push_back(Utf8ToWide(item.str));
        }
        privacyClickIds = j.getBool("privacy.clickIDs", privacyClickIds);
        privacyGpc = j.getBool("privacy.gpc", privacyGpc);
        privacyHttpsFirst = j.getBool("privacy.httpsFirst", privacyHttpsFirst);
        assignEnum("privacy.thirdPartyCookies", thirdPartyCookiesMode, {L"allow", L"block_trackers", L"block", L"off", L"trackers", L"all"});
        if (thirdPartyCookiesMode == L"off") thirdPartyCookiesMode = L"allow";
        else if (thirdPartyCookiesMode == L"trackers") thirdPartyCookiesMode = L"block_trackers";
        else if (thirdPartyCookiesMode == L"all") thirdPartyCookiesMode = L"block";
        assignEnum("privacy.trackingPrevention", trackingPrevention, {L"none", L"basic", L"balanced", L"strict"});
        if (j.hasNonNull("privacy.blockThirdPartyCookies")) {
            blockThirdPartyCookies = j.getBool("privacy.blockThirdPartyCookies", blockThirdPartyCookies);
            if (!j.hasNonNull("privacy.thirdPartyCookies"))
                thirdPartyCookiesMode = blockThirdPartyCookies ? L"block" : L"allow";
        } else {
            blockThirdPartyCookies = (thirdPartyCookiesMode != L"allow");
        }
        phishingProtection = j.getBool("privacy.phishingProtection", phishingProtection);
        smartScreenEnabled = j.getBool("privacy.smartScreen", smartScreenEnabled);
        notificationsPaused = j.getBool("notifications.paused", notificationsPaused);
        notificationsAsk = j.getBool("notifications.ask", notificationsAsk);

        updateAuto = j.getBool("update.install", updateAuto);
        devToolsEnabled = j.getBool("devtools", devToolsEnabled);
        lastSettingsPage = j.getWStr("settings.page", lastSettingsPage);
    }

    Json toJson() const {
        Json j = Json::makeObj();
        j.obj["look"] = Json::makeWStr(look);
        j.obj["sidebar"] = Json::makeBool(sidebar);
        j.obj["sidebar.position"] = Json::makeWStr(sidebarPosition);
        j.obj["sidebar.width"] = Json::makeNum(columnWidth);
        j.obj["sidebar.folded"] = Json::makeBool(sidebarFolded);
        j.obj["sidebar.icons"] = Json::makeBool(sidebarIcons);
        j.obj["sidebar.roomy"] = Json::makeBool(sidebarRoomy);
        j.obj["layout.cards"] = Json::makeBool(layoutCards);
        j.obj["tabs.compact"] = Json::makeBool(compactStrip);
        j.obj["tabs.highContrast"] = Json::makeBool(tabsHighContrast);
        j.obj["tabs.address"] = Json::makeBool(tabsAddress);
        j.obj["tabs.memory"] = Json::makeBool(tabsMemory);
        j.obj["tabs.sleep.dim"] = Json::makeBool(tabsDimSleeping);
        j.obj["glyph"] = Json::makeWStr(glyph);
        j.obj["pins.corner"] = Json::makeWStr(pinCorner);
        j.obj["home.theme"] = Json::makeWStr(homeTheme);
        j.obj["home.start"] = Json::makeWStr(colorStart);
        j.obj["home.end"] = Json::makeWStr(colorEnd);
        j.obj["home.direction"] = Json::makeWStr(gradientDirection);
        j.obj["home.brand"] = Json::makeBool(showBrand);
        auto& links = j.obj["home.links"] = Json::makeArr();
        for (const auto& link : homeLinks) {
            auto item = Json::makeObj();
            item.obj["name"] = Json::makeWStr(link.name);
            item.obj["url"] = Json::makeWStr(link.url);
            links.arr.push_back(std::move(item));
        }
        auto& edits = j.obj["keyboard.bindings"] = Json::makeObj();
        for (const auto& [original, key] : keyEdits) edits.obj[WideToUtf8(original)] = Json::makeWStr(key);
        j.obj["home.grid"] = Json::makeBool(homeGrid);
        j.obj["bookmarks.bar"] = Json::makeBool(bookmarksBar);
        j.obj["pages.dusk"] = Json::makeBool(pagesDusk);

        j.obj["ui.animations"] = Json::makeBool(animationsEnabled);
        j.obj["ui.reduceMotion"] = Json::makeBool(reduceMotion);

        j.obj["start.fresh"] = Json::makeBool(startFresh);
        j.obj["startup.restore"] = Json::makeBool(startupSessionRestore);
        j.obj["quit.confirm"] = Json::makeBool(quitConfirm);
        j.obj["downloads"] = Json::makeWStr(downloadsDir);
        j.obj["downloads.ask"] = Json::makeBool(downloadsAsk);
        j.obj["downloads.open"] = Json::makeWStr(downloadsOpen);
        j.obj["downloads.maxConnections"] = Json::makeNum(downloadMaxConnections);
        j.obj["spaces"] = Json::makeBool(spacesEnabled);
        j.obj["profile.active"] = Json::makeWStr(activeProfileId);
        j.obj["split.layout"] = Json::makeWStr(splitLayout);
        j.obj["window.maximized"] = Json::makeBool(windowMaximized);
        j.obj["window.x"] = Json::makeNum(windowX);
        j.obj["window.y"] = Json::makeNum(windowY);
        j.obj["window.w"] = Json::makeNum(windowW);
        j.obj["window.h"] = Json::makeNum(windowH);

        j.obj["tabs.sleep"] = Json::makeBool(tabsSleep);
        j.obj["tabs.sleep.pace"] = Json::makeWStr(tabsSleepPace);
        j.obj["tabs.sleep.timeoutSec"] = Json::makeNum(autoSuspendTimeoutSec);
        j.obj["tabs.liveBudgetOverride"] = Json::makeNum(liveTabBudgetOverride);
        j.obj["history.cap"] = Json::makeNum(historyCap);
        j.obj["tabs.newPlace"] = Json::makeWStr(tabsNewPlace);
        j.obj["tabs.closeGoesBack"] = Json::makeBool(tabsCloseGoesBack);
        j.obj["tabs.keepWindow"] = Json::makeBool(tabsKeepWindow);
        j.obj["tabs.dropOnto"] = Json::makeBool(tabsDropOnto);

        j.obj["search.engine"] = Json::makeWStr(searchEngine);
        j.obj["search.custom"] = Json::makeWStr(searchCustom);
        j.obj["search.customSuggest"] = Json::makeWStr(searchCustomSuggest);
        Json ceArr = Json::makeArr();
        for (const auto& ce : customEngines) ceArr.arr.push_back(ce.toJson());
        j.obj["search.customEngines"] = std::move(ceArr);
        j.obj["search.suggest"] = Json::makeBool(searchSuggest);
        j.obj["pageZoom"] = Json::makeNum(pageZoom);
        j.obj["reader.follows"] = Json::makeBool(readerFollows);
        j.obj["pdf.toolbar"] = Json::makeBool(pdfToolbarEnabled);
        j.obj["pdf.openInTab"] = Json::makeBool(pdfOpenInTab);
        j.obj["screenshot.mode"] = Json::makeWStr(screenshotMode);
        j.obj["hiding.shapes"] = Json::makeBool(hidingShapes);
        j.obj["wheel.zoom"] = Json::makeBool(wheelZoom);
        j.obj["keys.backspaceBack"] = Json::makeBool(keysBackspaceBack);
        j.obj["links.peek"] = Json::makeBool(linksPeek);

        j.obj["passwords.save"] = Json::makeBool(passwordsSave);
        j.obj["passwords.fill"] = Json::makeBool(passwordsFill);
        j.obj["passwords.helloPrompt"] = Json::makeBool(passwordsHelloPrompt);
        j.obj["passkeys"] = Json::makeBool(passkeysEnabled);

        j.obj["shield"] = Json::makeBool(shieldEnabled);
        Json paused = Json::makeArr();
        for (const auto& h : shieldPaused) paused.arr.push_back(Json::makeWStr(h));
        j.obj["shield.paused"] = std::move(paused);
        j.obj["privacy.clickIDs"] = Json::makeBool(privacyClickIds);
        j.obj["privacy.gpc"] = Json::makeBool(privacyGpc);
        j.obj["privacy.httpsFirst"] = Json::makeBool(privacyHttpsFirst);
        j.obj["privacy.thirdPartyCookies"] = Json::makeWStr(thirdPartyCookiesMode);
        j.obj["privacy.trackingPrevention"] = Json::makeWStr(trackingPrevention);
        j.obj["privacy.blockThirdPartyCookies"] = Json::makeBool(blockThirdPartyCookies);
        j.obj["privacy.phishingProtection"] = Json::makeBool(phishingProtection);
        j.obj["privacy.smartScreen"] = Json::makeBool(smartScreenEnabled);
        j.obj["notifications.paused"] = Json::makeBool(notificationsPaused);
        j.obj["notifications.ask"] = Json::makeBool(notificationsAsk);

        j.obj["update.install"] = Json::makeBool(updateAuto);
        j.obj["devtools"] = Json::makeBool(devToolsEnabled);
        j.obj["settings.page"] = Json::makeWStr(lastSettingsPage);
        return j;
    }

    // Extends toJson() with the UI key aliases expected by search_internal_pages.h.
    Json toHydrateJson() const {
        Json j = toJson();
        j.obj["motion.reduce"] = Json::makeBool(reduceMotion);
        j.obj["tabs.liveBudget"] = Json::makeNum(liveTabBudgetOverride);
        j.obj["tabs.sleep.minutes"] = Json::makeNum((double)(std::max)(1, autoSuspendTimeoutSec / 60));
        j.obj["privacy.phishing"] = Json::makeBool(phishingProtection);
        if (thirdPartyCookiesMode == L"allow") j.obj["privacy.thirdPartyCookies"] = Json::makeStr("off");
        else if (thirdPartyCookiesMode == L"block_trackers") j.obj["privacy.thirdPartyCookies"] = Json::makeStr("trackers");
        else j.obj["privacy.thirdPartyCookies"] = Json::makeStr("all");
        return j;
    }

    bool save(const std::filesystem::path& file) const {
        return WriteFileAtomic(file, toJson().dump());
    }

    bool applyKey(const std::string& key, const Json& val) {
        auto applyEnum = [&](std::wstring& dst, std::initializer_list<std::wstring_view> allowed) -> bool {
            if (val.type != Json::Str) return false;
            std::wstring w = Utf8ToWide(val.str);
            if (!IsValidOneOf(w, allowed)) return false;
            dst = std::move(w);
            return true;
        };

        if (key == "look") return applyEnum(look, {L"light", L"dark", L"system"});
        else if (key == "sidebar" && val.type == Json::Bool) sidebar = val.b;
        else if (key == "sidebar.position") return applyEnum(sidebarPosition, {L"left", L"right"});
        else if (key == "sidebar.width" && val.type == Json::Num) columnWidth = std::clamp((int)std::llround(val.num), 120, 420);
        else if (key == "sidebar.folded" && val.type == Json::Bool) sidebarFolded = val.b;
        else if (key == "sidebar.icons" && val.type == Json::Bool) sidebarIcons = val.b;
        else if (key == "sidebar.roomy" && val.type == Json::Bool) sidebarRoomy = val.b;
        else if (key == "layout.cards" && val.type == Json::Bool) layoutCards = val.b;
        else if (key == "tabs.compact" && val.type == Json::Bool) compactStrip = val.b;
        else if (key == "tabs.highContrast" && val.type == Json::Bool) tabsHighContrast = val.b;
        else if (key == "tabs.address" && val.type == Json::Bool) tabsAddress = val.b;
        else if (key == "tabs.memory" && val.type == Json::Bool) tabsMemory = val.b;
        else if (key == "tabs.sleep.dim" && val.type == Json::Bool) tabsDimSleeping = val.b;
        else if (key == "glyph") return applyEnum(glyph, {L"icons", L"letters"});
        else if (key == "pins.corner") return applyEnum(pinCorner, {L"sharp", L"boxy", L"rounded", L"round"});
        else if (key == "home.theme") return applyEnum(homeTheme, {L"off", L"minimal", L"aurora", L"dusk", L"paper", L"forest", L"grid", L"ocean", L"rose", L"graphite", L"amber", L"custom", L"image"});
        else if (key == "home.start" || key == "home.end") {
            auto color = Utf8ToWide(val.str);
            if (!ValidThemeColor(color)) return false;
            (key == "home.start" ? colorStart : colorEnd) = color;
        }
        else if (key == "home.direction") return applyEnum(gradientDirection, {L"diagonal", L"horizontal", L"vertical"});
        else if (key == "home.brand" && val.type == Json::Bool) showBrand = val.b;
        else if (key == "home.links") return ReadHomeLinks(val, homeLinks);
        else if (key == "home.grid" && val.type == Json::Bool) homeGrid = val.b;
        else if (key == "bookmarks.bar" && val.type == Json::Bool) bookmarksBar = val.b;
        else if (key == "pages.dusk" && val.type == Json::Bool) pagesDusk = val.b;
        else if (key == "ui.animations" && val.type == Json::Bool) animationsEnabled = val.b;
        else if ((key == "ui.reduceMotion" || key == "motion.reduce") && val.type == Json::Bool) {
            reduceMotion = val.b;
            if (key == "motion.reduce") animationsEnabled = !val.b;
        }
        else if (key == "start.fresh" && val.type == Json::Bool) {
            startFresh = val.b;
            startupSessionRestore = !val.b;
        }
        else if (key == "startup.restore" && val.type == Json::Bool) {
            startupSessionRestore = val.b;
            startFresh = !val.b;
        }
        else if (key == "quit.confirm" && val.type == Json::Bool) quitConfirm = val.b;
        else if (key == "downloads" && val.type == Json::Str) downloadsDir = Utf8ToWide(val.str);
        else if (key == "downloads.ask" && val.type == Json::Bool) downloadsAsk = val.b;
        else if (key == "downloads.open") return applyEnum(downloadsOpen, {L"tab", L"panel"});
        else if (key == "downloads.maxConnections" && val.type == Json::Num)
            downloadMaxConnections = std::clamp((int)std::llround(val.num), 1, 16);
        else if (key == "spaces" && val.type == Json::Bool) spacesEnabled = val.b;
        else if (key == "profile.active" && val.type == Json::Str) {
            auto w = Utf8ToWide(val.str);
            if (w.empty()) return false;
            activeProfileId = std::move(w);
        }
        else if (key == "split.layout") return applyEnum(splitLayout, {L"vertical", L"horizontal", L"grid3", L"grid4"});
        else if (key == "tabs.sleep" && val.type == Json::Bool) tabsSleep = val.b;
        else if (key == "tabs.sleep.pace") {
            if (!applyEnum(tabsSleepPace, {L"later", L"normal", L"sooner"})) return false;
            autoSuspendTimeoutSec = timeoutForPace(tabsSleepPace);
        }
        else if (key == "tabs.sleep.timeoutSec" && val.type == Json::Num)
            autoSuspendTimeoutSec = std::clamp((int)std::llround(val.num), 60, 86400);
        else if (key == "tabs.sleep.minutes" && val.type == Json::Num)
            autoSuspendTimeoutSec = std::clamp((int)std::llround(val.num), 1, 1440) * 60;
        else if ((key == "tabs.liveBudgetOverride" || key == "tabs.liveBudget") && val.type == Json::Num)
            liveTabBudgetOverride = std::clamp((int)std::llround(val.num), 0, 64);
        else if (key == "history.cap" && val.type == Json::Num)
            historyCap = std::clamp((int)std::llround(val.num), 100, 20000);
        else if (key == "tabs.newPlace") return applyEnum(tabsNewPlace, {L"next", L"top", L"end"});
        else if (key == "tabs.closeGoesBack" && val.type == Json::Bool) tabsCloseGoesBack = val.b;
        else if (key == "tabs.keepWindow" && val.type == Json::Bool) tabsKeepWindow = val.b;
        else if (key == "tabs.dropOnto" && val.type == Json::Bool) tabsDropOnto = val.b;
        else if (key == "search.engine" && val.type == Json::Str) searchEngine = Utf8ToWide(val.str);
        else if (key == "search.custom" && val.type == Json::Str) searchCustom = Utf8ToWide(val.str);
        else if (key == "search.customSuggest" && val.type == Json::Str) searchCustomSuggest = Utf8ToWide(val.str);
        else if (key == "search.suggest" && val.type == Json::Bool) searchSuggest = val.b;
        else if (key == "pageZoom" && val.type == Json::Num) pageZoom = std::clamp(val.num, 0.5, 3.0);
        else if (key == "reader.follows" && val.type == Json::Bool) readerFollows = val.b;
        else if (key == "pdf.toolbar" && val.type == Json::Bool) pdfToolbarEnabled = val.b;
        else if (key == "pdf.openInTab" && val.type == Json::Bool) pdfOpenInTab = val.b;
        else if (key == "screenshot.mode") return applyEnum(screenshotMode, {L"save", L"copy", L"save_and_copy"});
        else if (key == "hiding.shapes" && val.type == Json::Bool) hidingShapes = val.b;
        else if (key == "wheel.zoom" && val.type == Json::Bool) wheelZoom = val.b;
        else if (key == "keys.backspaceBack" && val.type == Json::Bool) keysBackspaceBack = val.b;
        else if (key == "links.peek" && val.type == Json::Bool) linksPeek = val.b;
        else if (key == "passwords.save" && val.type == Json::Bool) passwordsSave = val.b;
        else if (key == "passwords.fill" && val.type == Json::Bool) passwordsFill = val.b;
        else if (key == "passwords.helloPrompt" && val.type == Json::Bool) passwordsHelloPrompt = val.b;
        else if (key == "passkeys" && val.type == Json::Bool) passkeysEnabled = val.b;
        else if (key == "shield" && val.type == Json::Bool) shieldEnabled = val.b;
        else if (key == "privacy.clickIDs" && val.type == Json::Bool) privacyClickIds = val.b;
        else if (key == "privacy.gpc" && val.type == Json::Bool) privacyGpc = val.b;
        else if (key == "privacy.httpsFirst" && val.type == Json::Bool) privacyHttpsFirst = val.b;
        else if (key == "privacy.thirdPartyCookies") {
            if (val.type != Json::Str) return false;
            std::wstring w = Utf8ToWide(val.str);
            if (w == L"off" || w == L"allow") thirdPartyCookiesMode = L"allow";
            else if (w == L"trackers" || w == L"block_trackers") thirdPartyCookiesMode = L"block_trackers";
            else if (w == L"all" || w == L"block") thirdPartyCookiesMode = L"block";
            else return false;
            blockThirdPartyCookies = (thirdPartyCookiesMode != L"allow");
        }
        else if (key == "privacy.trackingPrevention")
            return applyEnum(trackingPrevention, {L"none", L"basic", L"balanced", L"strict"});
        else if (key == "privacy.blockThirdPartyCookies" && val.type == Json::Bool) {
            blockThirdPartyCookies = val.b;
            thirdPartyCookiesMode = val.b ? L"block" : L"allow";
        }
        else if ((key == "privacy.phishingProtection" || key == "privacy.phishing") && val.type == Json::Bool) phishingProtection = val.b;
        else if (key == "privacy.smartScreen" && val.type == Json::Bool) smartScreenEnabled = val.b;
        else if (key == "notifications.paused" && val.type == Json::Bool) notificationsPaused = val.b;
        else if (key == "notifications.ask" && val.type == Json::Bool) notificationsAsk = val.b;
        else if (key == "update.install" && val.type == Json::Bool) updateAuto = val.b;
        else if (key == "devtools" && val.type == Json::Bool) devToolsEnabled = val.b;
        else if (key == "settings.page" && val.type == Json::Str) lastSettingsPage = Utf8ToWide(val.str);
        else return false;
        return true;
    }

    bool isShieldPaused(const std::wstring& host) const {
        if (host.empty()) return false;
        std::wstring h = ToLowerCopy(host);
        for (const auto& raw : shieldPaused) {
            std::wstring p = ToLowerCopy(raw);
            if (p == h) return true;
            if (p.find(L'.') != std::wstring::npos && h.size() > p.size() + 1 &&
                h.ends_with(L"." + p)) return true;
        }
        return false;
    }
    void setShieldPaused(const std::wstring& host, bool paused) {
        if (host.empty()) return;
        std::wstring h = ToLowerCopy(host);
        auto it = std::find_if(shieldPaused.begin(), shieldPaused.end(),
                               [&](const auto& p) { return ToLowerCopy(p) == h; });
        if (paused && it == shieldPaused.end()) shieldPaused.push_back(h);
        else if (!paused && it != shieldPaused.end()) shieldPaused.erase(it);
    }
};

} // namespace search
