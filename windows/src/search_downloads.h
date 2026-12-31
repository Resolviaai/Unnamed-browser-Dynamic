// High-speed unthrottled WinHTTP parallel segmented download manager for Search for Windows.
// Standalone C++20 header-only module. Zero UI-thread blocking, zero RAM buffering bloat,
// crash-safe direct-offset .searchpart writes with atomic .searchdl JSON resume sidecars.
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <winhttp.h>
#include <shellapi.h>
#include <shlobj.h>
#include <winioctl.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "shell32.lib")

namespace search {

enum class DownloadState : uint8_t {
    Queued = 0,
    Probing,
    Downloading,
    Paused,
    Completed,
    Failed,
    Cancelled
};

struct DownloadSegment {
    int index = 0;
    int64_t start = 0;        // inclusive byte offset
    int64_t end = -1;         // inclusive byte offset (-1 if unknown total length)
    int64_t downloaded = 0;   // bytes safely written starting from `start`
    bool completed = false;
};

struct DownloadSnapshot {
    int64_t id = 0;
    std::wstring url;
    std::wstring finalUrl;
    std::wstring fileName;
    std::wstring destDir;
    std::wstring destPath;
    std::wstring contentType;
    std::wstring error;
    DownloadState state = DownloadState::Queued;
    int64_t totalBytes = -1;      // -1 if unknown
    int64_t receivedBytes = 0;
    double speedBytesPerSec = 0.0;
    int64_t etaSeconds = -1;      // -1 if unknown
    int activeConnections = 0;
    int totalSegments = 0;
    bool supportsRanges = false;
    bool resumable = false;
    bool isPrivate = false;
    int64_t createdAtEpoch = 0;
    int64_t updatedAtEpoch = 0;

    static const wchar_t* stateToString(DownloadState s) noexcept {
        switch (s) {
        case DownloadState::Queued:      return L"queued";
        case DownloadState::Probing:     return L"probing";
        case DownloadState::Downloading: return L"downloading";
        case DownloadState::Paused:      return L"paused";
        case DownloadState::Completed:   return L"completed";
        case DownloadState::Failed:      return L"failed";
        case DownloadState::Cancelled:   return L"cancelled";
        }
        return L"failed";
    }
};

namespace dl_detail {

inline std::wstring Utf8ToWide(std::string_view s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

inline std::string WideToUtf8(std::wstring_view s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}

inline std::wstring ToLower(std::wstring_view s) {
    std::wstring out(s);
    for (wchar_t& ch : out) {
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    return out;
}

inline std::wstring Trim(std::wstring_view s) {
    size_t a = 0;
    size_t b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) ++a;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) --b;
    return std::wstring(s.substr(a, b - a));
}

inline std::wstring SanitizeHeaderValue(std::wstring_view s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s) {
        if (ch == L'\r' || ch == L'\n' || ch == L'\0') continue;
        out.push_back(ch);
    }
    return out;
}

inline int64_t NowEpochSec() noexcept {
    return static_cast<int64_t>(std::time(nullptr));
}

inline std::string PercentDecodeBytes(std::string_view input) {
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    std::string out;
    out.reserve(input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '%' && i + 2 < input.size()) {
            int hi = hexVal(input[i + 1]);
            int lo = hexVal(input[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(input[i]);
    }
    return out;
}

struct ParsedUrl {
    std::wstring scheme;
    std::wstring host;
    std::wstring pathAndQuery;
    INTERNET_SCHEME internetScheme = 0;
    INTERNET_PORT port = 0;
    bool secure = false;
};

inline bool CrackHttpUrl(std::wstring_view url, ParsedUrl& out) {
    if (url.empty() || url.size() > 32768) return false;
    std::wstring copy(url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.dwSchemeLength = static_cast<DWORD>(-1);
    uc.dwHostNameLength = static_cast<DWORD>(-1);
    uc.dwUrlPathLength = static_cast<DWORD>(-1);
    uc.dwExtraInfoLength = static_cast<DWORD>(-1);

    if (!WinHttpCrackUrl(copy.c_str(), static_cast<DWORD>(copy.size()), 0, &uc)) {
        return false;
    }
    if (uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS) {
        return false;
    }
    if (!uc.lpszHostName || uc.dwHostNameLength == 0) {
        return false;
    }
    out.internetScheme = uc.nScheme;
    out.secure = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    out.port = uc.nPort;
    out.scheme.assign(uc.lpszScheme, uc.dwSchemeLength);
    out.host.assign(uc.lpszHostName, uc.dwHostNameLength);
    out.pathAndQuery.clear();
    if (uc.lpszUrlPath && uc.dwUrlPathLength > 0) {
        out.pathAndQuery.append(uc.lpszUrlPath, uc.dwUrlPathLength);
    } else {
        out.pathAndQuery = L"/";
    }
    if (uc.lpszExtraInfo && uc.dwExtraInfoLength > 0) {
        out.pathAndQuery.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }
    return true;
}

inline bool IsSameOrigin(const ParsedUrl& a, const ParsedUrl& b) {
    return a.internetScheme == b.internetScheme &&
           a.port == b.port &&
           ToLower(a.host) == ToLower(b.host);
}

inline std::wstring FileNameFromUrl(std::wstring_view url) {
    ParsedUrl pu;
    if (!CrackHttpUrl(url, pu)) return L"download";
    std::wstring path = pu.pathAndQuery;
    size_t q = path.find_first_of(L"?#");
    if (q != std::wstring::npos) path.resize(q);
    size_t slash = path.find_last_of(L"/\\");
    std::wstring base = (slash == std::wstring::npos) ? path : path.substr(slash + 1);
    if (base.empty()) return L"download";
    std::string decoded = PercentDecodeBytes(WideToUtf8(base));
    return Utf8ToWide(decoded);
}

inline std::wstring QueryHeaderStr(HINTERNET hReq, DWORD infoLevel, DWORD index = WINHTTP_NO_HEADER_INDEX) {
    DWORD bytes = 0;
    if (WinHttpQueryHeaders(hReq, infoLevel, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &bytes, &index)) {
        return {};
    }
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || bytes == 0) return {};
    std::wstring buf(bytes / sizeof(wchar_t) + 1, L'\0');
    if (!WinHttpQueryHeaders(hReq, infoLevel, WINHTTP_HEADER_NAME_BY_INDEX, buf.data(), &bytes, &index)) {
        return {};
    }
    size_t chars = bytes / sizeof(wchar_t);
    while (chars > 0 && buf[chars - 1] == L'\0') --chars;
    buf.resize(chars);
    return buf;
}

inline std::wstring QueryFinalUrl(HINTERNET hReq) {
    DWORD bytes = 0;
    if (WinHttpQueryOption(hReq, WINHTTP_OPTION_URL, nullptr, &bytes)) {
        return {};
    }
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || bytes == 0) return {};
    std::wstring buf(bytes / sizeof(wchar_t) + 1, L'\0');
    if (!WinHttpQueryOption(hReq, WINHTTP_OPTION_URL, buf.data(), &bytes)) {
        return {};
    }
    size_t chars = bytes / sizeof(wchar_t);
    while (chars > 0 && buf[chars - 1] == L'\0') --chars;
    buf.resize(chars);
    return buf;
}

inline bool QueryStatusCode(HINTERNET hReq, DWORD& outCode) {
    DWORD size = sizeof(outCode);
    outCode = 0;
    return WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                               WINHTTP_HEADER_NAME_BY_INDEX, &outCode, &size, WINHTTP_NO_HEADER_INDEX) != FALSE;
}

inline bool ParseInt64Strict(std::wstring_view s, int64_t& out) {
    std::wstring t = Trim(s);
    if (t.empty()) return false;
    int64_t val = 0;
    for (wchar_t ch : t) {
        if (ch < L'0' || ch > L'9') return false;
        int digit = ch - L'0';
        if (val > (std::numeric_limits<int64_t>::max() - digit) / 10) return false;
        val = val * 10 + digit;
    }
    out = val;
    return true;
}

inline std::string JsonEscape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8]{};
                std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
    }
    out.push_back('"');
    return out;
}

// Lightweight exact-int64 JSON DOM for .searchdl sidecars (zero precision loss past 2^53).
struct MiniJson {
    enum class Type : uint8_t { Null, Bool, Int, Str, Arr, Obj };
    Type type = Type::Null;
    bool b = false;
    int64_t i = 0;
    std::string s;
    std::vector<MiniJson> arr;
    std::map<std::string, MiniJson> obj;

    static MiniJson makeBool(bool v) { MiniJson j; j.type = Type::Bool; j.b = v; return j; }
    static MiniJson makeInt(int64_t v) { MiniJson j; j.type = Type::Int; j.i = v; return j; }
    static MiniJson makeStr(std::string v) { MiniJson j; j.type = Type::Str; j.s = std::move(v); return j; }
    static MiniJson makeWStr(std::wstring_view v) { return makeStr(WideToUtf8(v)); }
    static MiniJson makeArr() { MiniJson j; j.type = Type::Arr; return j; }
    static MiniJson makeObj() { MiniJson j; j.type = Type::Obj; return j; }

    bool getBool(const std::string& k, bool def = false) const {
        if (type != Type::Obj) return def;
        auto it = obj.find(k);
        return (it != obj.end() && it->second.type == Type::Bool) ? it->second.b : def;
    }
    int64_t getInt(const std::string& k, int64_t def = 0) const {
        if (type != Type::Obj) return def;
        auto it = obj.find(k);
        return (it != obj.end() && it->second.type == Type::Int) ? it->second.i : def;
    }
    std::wstring getWStr(const std::string& k, const std::wstring& def = L"") const {
        if (type != Type::Obj) return def;
        auto it = obj.find(k);
        return (it != obj.end() && it->second.type == Type::Str) ? Utf8ToWide(it->second.s) : def;
    }
    const MiniJson* get(const std::string& k) const {
        if (type != Type::Obj) return nullptr;
        auto it = obj.find(k);
        return it == obj.end() ? nullptr : &it->second;
    }

    void dumpTo(std::string& out) const {
        switch (type) {
        case Type::Null: out += "null"; break;
        case Type::Bool: out += (b ? "true" : "false"); break;
        case Type::Int:  out += std::to_string(i); break;
        case Type::Str:  out += JsonEscape(s); break;
        case Type::Arr:
            out.push_back('[');
            for (size_t idx = 0; idx < arr.size(); ++idx) {
                if (idx) out.push_back(',');
                arr[idx].dumpTo(out);
            }
            out.push_back(']');
            break;
        case Type::Obj: {
            out.push_back('{');
            bool first = true;
            for (const auto& [k, v] : obj) {
                if (!first) out.push_back(',');
                first = false;
                out += JsonEscape(k);
                out.push_back(':');
                v.dumpTo(out);
            }
            out.push_back('}');
            break;
        }
        }
    }

    std::string dump() const {
        std::string out;
        dumpTo(out);
        return out;
    }

    static bool parse(std::string_view src, MiniJson& out) {
        size_t pos = 0;
        auto skip = [&]() {
            while (pos < src.size() && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\r' || src[pos] == '\n')) ++pos;
        };
        auto hex4 = [&](uint32_t& code) -> bool {
            if (pos + 4 > src.size()) return false;
            code = 0;
            for (int k = 0; k < 4; ++k) {
                char c = src[pos++];
                code <<= 4;
                if (c >= '0' && c <= '9') code |= static_cast<uint32_t>(c - '0');
                else if (c >= 'a' && c <= 'f') code |= static_cast<uint32_t>(c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') code |= static_cast<uint32_t>(c - 'A' + 10);
                else return false;
            }
            return true;
        };
        auto appendUtf8 = [](std::string& dst, uint32_t cp) {
            if (cp < 0x80) dst.push_back(static_cast<char>(cp));
            else if (cp < 0x800) {
                dst.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else if (cp < 0x10000) {
                dst.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                dst.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else {
                dst.push_back(static_cast<char>(0xF0 | (cp >> 18)));
                dst.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
                dst.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
        };
        auto parseStr = [&](std::string& dst) -> bool {
            skip();
            if (pos >= src.size() || src[pos++] != '"') return false;
            dst.clear();
            while (pos < src.size()) {
                char c = src[pos++];
                if (c == '"') return true;
                if (c == '\\') {
                    if (pos >= src.size()) return false;
                    char e = src[pos++];
                    switch (e) {
                    case '"':  dst.push_back('"'); break;
                    case '\\': dst.push_back('\\'); break;
                    case '/':  dst.push_back('/'); break;
                    case 'b':  dst.push_back('\b'); break;
                    case 'f':  dst.push_back('\f'); break;
                    case 'n':  dst.push_back('\n'); break;
                    case 'r':  dst.push_back('\r'); break;
                    case 't':  dst.push_back('\t'); break;
                    case 'u': {
                        uint32_t hi = 0;
                        if (!hex4(hi)) return false;
                        if (hi >= 0xD800 && hi <= 0xDBFF && pos + 2 <= src.size() && src[pos] == '\\' && src[pos + 1] == 'u') {
                            pos += 2;
                            uint32_t lo = 0;
                            if (!hex4(lo)) return false;
                            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                                hi = 0x10000 + (((hi - 0xD800) << 10) | (lo - 0xDC00));
                            }
                        }
                        appendUtf8(dst, hi);
                        break;
                    }
                    default: dst.push_back(e); break;
                    }
                } else {
                    dst.push_back(c);
                }
            }
            return false;
        };
        auto parseVal = [&](auto& self, MiniJson& node, int depth) -> bool {
            if (depth > 32) return false;
            skip();
            if (pos >= src.size()) return false;
            char c = src[pos];
            if (c == '{') {
                ++pos;
                node = makeObj();
                skip();
                if (pos < src.size() && src[pos] == '}') { ++pos; return true; }
                while (pos < src.size()) {
                    std::string k;
                    if (!parseStr(k)) return false;
                    skip();
                    if (pos >= src.size() || src[pos++] != ':') return false;
                    MiniJson v;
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
                node = makeArr();
                skip();
                if (pos < src.size() && src[pos] == ']') { ++pos; return true; }
                while (pos < src.size()) {
                    MiniJson v;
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
                node.type = Type::Str;
                return parseStr(node.s);
            }
            if (src.substr(pos, 4) == "true") { pos += 4; node = makeBool(true); return true; }
            if (src.substr(pos, 5) == "false") { pos += 5; node = makeBool(false); return true; }
            if (src.substr(pos, 4) == "null") { pos += 4; node.type = Type::Null; return true; }
            if (c == '-' || (c >= '0' && c <= '9')) {
                size_t start = pos;
                if (src[pos] == '-') ++pos;
                size_t digitsStart = pos;
                while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9') ++pos;
                if (pos == digitsStart) return false;
                std::string numStr(src.substr(start, pos - start));
                try {
                    node = makeInt(std::stoll(numStr));
                    return true;
                } catch (...) {
                    return false;
                }
            }
            return false;
        };
        if (!parseVal(parseVal, out, 0)) return false;
        skip();
        return pos == src.size();
    }
};

inline bool WriteFileAtomicBytes(const std::filesystem::path& path, std::string_view data) {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    auto tmp = path;
    tmp += L".tmp";
    {
        HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        const char* p = data.data();
        size_t rem = data.size();
        while (rem > 0) {
            DWORD chunk = static_cast<DWORD>(std::min<size_t>(rem, 1024 * 1024));
            DWORD written = 0;
            if (!WriteFile(h, p, chunk, &written, nullptr) || written == 0) {
                CloseHandle(h);
                DeleteFileW(tmp.c_str());
                return false;
            }
            p += written;
            rem -= written;
        }
        FlushFileBuffers(h);
        CloseHandle(h);
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

inline bool ReadFileAllBytes(const std::filesystem::path& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return f.good() || f.eof();
}

struct ScopedWinHttp {
    HINTERNET h = nullptr;
    ScopedWinHttp() = default;
    explicit ScopedWinHttp(HINTERNET handle) noexcept : h(handle) {}
    ~ScopedWinHttp() { reset(); }
    ScopedWinHttp(const ScopedWinHttp&) = delete;
    ScopedWinHttp& operator=(const ScopedWinHttp&) = delete;
    ScopedWinHttp(ScopedWinHttp&& o) noexcept : h(o.h) { o.h = nullptr; }
    ScopedWinHttp& operator=(ScopedWinHttp&& o) noexcept {
        if (this != &o) { reset(); h = o.h; o.h = nullptr; }
        return *this;
    }
    void reset(HINTERNET next = nullptr) noexcept {
        if (h) WinHttpCloseHandle(h);
        h = next;
    }
    explicit operator bool() const noexcept { return h != nullptr; }
};

struct ScopedHandle {
    HANDLE h = INVALID_HANDLE_VALUE;
    ScopedHandle() = default;
    explicit ScopedHandle(HANDLE handle) noexcept : h(handle) {}
    ~ScopedHandle() { reset(); }
    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;
    void reset(HANDLE next = INVALID_HANDLE_VALUE) noexcept {
        if (h != INVALID_HANDLE_VALUE && h != nullptr) CloseHandle(h);
        h = next;
    }
    explicit operator bool() const noexcept { return h != INVALID_HANDLE_VALUE && h != nullptr; }
};

inline bool SetSparseFlag(HANDLE h, bool enable) {
    FILE_SET_SPARSE_BUFFER buf{};
    buf.SetSparse = enable ? TRUE : FALSE;
    DWORD ret = 0;
    return DeviceIoControl(h, FSCTL_SET_SPARSE, &buf, sizeof(buf), nullptr, 0, &ret, nullptr) != FALSE;
}

inline bool PreallocateFile(const std::filesystem::path& path, int64_t totalBytes) {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    ScopedHandle h(CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_RANDOM_ACCESS, nullptr));
    if (!h) return false;
    if (totalBytes > 0) {
        // Mark sparse on NTFS so parallel offset writes never stall zero-filling earlier clusters.
        (void)SetSparseFlag(h.h, true);
        LARGE_INTEGER li{};
        li.QuadPart = totalBytes;
        if (!SetFilePointerEx(h.h, li, nullptr, FILE_BEGIN)) return false;
        if (!SetEndOfFile(h.h)) return false;
    }
    return true;
}

inline std::wstring FormatWinHttpError(DWORD err) {
    switch (err) {
    case ERROR_WINHTTP_TIMEOUT: return L"Connection timed out";
    case ERROR_WINHTTP_NAME_NOT_RESOLVED: return L"Host could not be resolved";
    case ERROR_WINHTTP_CANNOT_CONNECT: return L"Could not connect to server";
    case ERROR_WINHTTP_CONNECTION_ERROR: return L"Connection reset by server";
    case ERROR_WINHTTP_SECURE_FAILURE: return L"TLS certificate or handshake error";
    case ERROR_WINHTTP_REDIRECT_FAILED: return L"Too many redirects or redirect failed";
    case ERROR_WINHTTP_INVALID_URL: return L"Invalid URL";
    default: break;
    }
    wchar_t buf[64]{};
    std::swprintf(buf, 64, L"Network error (%lu)", static_cast<unsigned long>(err));
    return buf;
}

inline std::wstring FormatWin32Error(DWORD err) {
    wchar_t buf[64]{};
    std::swprintf(buf, 64, L"Disk error (%lu)", static_cast<unsigned long>(err));
    return buf;
}

} // namespace dl_detail

class DownloadManager {
public:
    static constexpr int kDefaultMaxConnections = 8;
    static constexpr int kMinConnections = 1;
    static constexpr int kMaxConnectionsLimit = 16;
    static constexpr int64_t kMinSegmentedBytes = 2LL * 1024 * 1024;   // 2 MB
    static constexpr int64_t kMinBytesPerSegment = 1LL * 1024 * 1024;  // 1 MB
    static constexpr size_t kReadChunkBytes = 256 * 1024;              // 256 KB per worker (low RAM bloat)

    explicit DownloadManager(int maxConnections = kDefaultMaxConnections,
                             std::filesystem::path sidecarDir = {})
        : m_maxConnections(std::clamp(maxConnections, kMinConnections, kMaxConnectionsLimit)),
          m_sidecarDir(std::move(sidecarDir)) {}

    ~DownloadManager() {
        shutdown();
    }

    DownloadManager(const DownloadManager&) = delete;
    DownloadManager& operator=(const DownloadManager&) = delete;
    DownloadManager(DownloadManager&&) = delete;
    DownloadManager& operator=(DownloadManager&&) = delete;

    // Gracefully pauses all active downloads (persisting .searchdl sidecars) and joins all threads.
    void shutdown() {
        bool expected = false;
        if (!m_shuttingDown.compare_exchange_strong(expected, true)) {
            return;
        }
        std::vector<std::shared_ptr<Item>> toJoin;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            for (auto& it : m_items) {
                if (isActiveState(it->state)) {
                    it->stopMode.store(StopMode::Pause, std::memory_order_release);
                    it->stopRequested.store(true, std::memory_order_release);
                }
                toJoin.push_back(it);
            }
        }
        for (auto& it : toJoin) {
            joinItemThread(it);
        }
        m_cv.notify_all();
    }

    void setMaxConnections(int maxConnections) noexcept {
        m_maxConnections.store(std::clamp(maxConnections, kMinConnections, kMaxConnectionsLimit),
                               std::memory_order_release);
    }

    int maxConnections() const noexcept {
        return m_maxConnections.load(std::memory_order_acquire);
    }

    void setSidecarDir(const std::filesystem::path& dir) {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_sidecarDir = dir;
    }

    // Callback invoked OUTSIDE internal mutex whenever download state or metadata changes.
    void setOnChange(std::function<void()> cb) {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_onChange = std::move(cb);
    }

    // Returns true for eligible http/https GET downloads; keeps blob/data/POST/etc. on WebView2 native.
    static bool canHandleUrl(std::wstring_view url, std::wstring_view method = L"GET") {
        std::wstring m = dl_detail::ToLower(dl_detail::Trim(method));
        if (!m.empty() && m != L"get") return false;
        dl_detail::ParsedUrl pu;
        return dl_detail::CrackHttpUrl(url, pu);
    }

    // Pure adaptive segmentation planner (exposed for unit tests).
    static std::vector<DownloadSegment> planSegments(
        int64_t totalBytes,
        bool acceptRanges,
        int maxConnections,
        int64_t minSegmentThreshold = kMinSegmentedBytes) {
        std::vector<DownloadSegment> segs;
        int clampedMax = std::clamp(maxConnections, kMinConnections, kMaxConnectionsLimit);
        if (!acceptRanges || totalBytes < minSegmentThreshold || totalBytes <= 0 || clampedMax <= 1) {
            DownloadSegment s;
            s.index = 0;
            s.start = 0;
            s.end = (totalBytes > 0) ? (totalBytes - 1) : -1;
            s.downloaded = 0;
            s.completed = false;
            segs.push_back(s);
            return segs;
        }
        int64_t bySize = std::max<int64_t>(1, totalBytes / kMinBytesPerSegment);
        int count = static_cast<int>(std::min<int64_t>(clampedMax, bySize));
        count = std::clamp(count, 1, clampedMax);
        int64_t base = totalBytes / count;
        int64_t rem = totalBytes % count;
        int64_t cursor = 0;
        segs.reserve(static_cast<size_t>(count));
        for (int i = 0; i < count; ++i) {
            int64_t len = base + (i < rem ? 1 : 0);
            DownloadSegment s;
            s.index = i;
            s.start = cursor;
            s.end = cursor + len - 1;
            s.downloaded = 0;
            s.completed = false;
            segs.push_back(s);
            cursor += len;
        }
        return segs;
    }

    // Parses RFC 6266 / RFC 5987 Content-Disposition filename (prefers filename*=UTF-8''...).
    static bool parseContentDisposition(std::wstring_view header, std::wstring& outFileName) {
        outFileName.clear();
        if (header.empty()) return false;
        std::wstring lower = dl_detail::ToLower(header);

        auto extractParamValue = [&](std::wstring_view src, size_t startPos) -> std::wstring {
            while (startPos < src.size() && (src[startPos] == L' ' || src[startPos] == L'\t')) ++startPos;
            if (startPos >= src.size()) return {};
            if (src[startPos] == L'"') {
                ++startPos;
                std::wstring val;
                while (startPos < src.size()) {
                    wchar_t c = src[startPos++];
                    if (c == L'\\' && startPos < src.size()) {
                        val.push_back(src[startPos++]);
                    } else if (c == L'"') {
                        break;
                    } else {
                        val.push_back(c);
                    }
                }
                return val;
            }
            size_t end = src.find(L';', startPos);
            if (end == std::wstring_view::npos) end = src.size();
            return dl_detail::Trim(src.substr(startPos, end - startPos));
        };

        // 1. Prefer RFC 5987 filename*=
        size_t pos = 0;
        while ((pos = lower.find(L"filename*", pos)) != std::wstring::npos) {
            bool validStart = (pos == 0 || lower[pos - 1] == L';' || lower[pos - 1] == L' ' || lower[pos - 1] == L'\t');
            size_t eq = pos + 9;
            while (eq < lower.size() && (lower[eq] == L' ' || lower[eq] == L'\t')) ++eq;
            if (validStart && eq < lower.size() && lower[eq] == L'=') {
                std::wstring raw = extractParamValue(header, eq + 1);
                size_t q1 = raw.find(L'\'');
                size_t q2 = (q1 != std::wstring::npos) ? raw.find(L'\'', q1 + 1) : std::wstring::npos;
                if (q2 != std::wstring::npos) {
                    std::wstring charset = dl_detail::ToLower(raw.substr(0, q1));
                    std::wstring encoded = raw.substr(q2 + 1);
                    if (charset.empty() || charset == L"utf-8" || charset == L"utf8" || charset == L"iso-8859-1") {
                        std::string bytes = dl_detail::PercentDecodeBytes(dl_detail::WideToUtf8(encoded));
                        std::wstring decoded = dl_detail::Utf8ToWide(bytes);
                        if (!decoded.empty()) {
                            outFileName = sanitizeFileName(decoded);
                            return !outFileName.empty();
                        }
                    }
                }
            }
            pos += 9;
        }

        // 2. Fallback to filename=
        pos = 0;
        while ((pos = lower.find(L"filename", pos)) != std::wstring::npos) {
            bool validStart = (pos == 0 || lower[pos - 1] == L';' || lower[pos - 1] == L' ' || lower[pos - 1] == L'\t');
            size_t eq = pos + 8;
            while (eq < lower.size() && (lower[eq] == L' ' || lower[eq] == L'\t')) ++eq;
            if (validStart && eq < lower.size() && lower[eq] == L'=') {
                std::wstring raw = extractParamValue(header, eq + 1);
                if (!raw.empty()) {
                    outFileName = sanitizeFileName(raw);
                    return !outFileName.empty();
                }
            }
            pos += 8;
        }
        return false;
    }

    // Parses "bytes <start>-<end>/<total>" (returns false for invalid or unsatisfied ranges).
    static bool parseContentRange(std::wstring_view header, int64_t& outStart, int64_t& outEnd, int64_t& outTotal) {
        outStart = 0;
        outEnd = -1;
        outTotal = -1;
        std::wstring s = dl_detail::Trim(header);
        if (s.size() < 6) return false;
        std::wstring lower = dl_detail::ToLower(s);
        if (!lower.starts_with(L"bytes")) return false;
        size_t sp = 5;
        if (sp >= s.size() || (s[sp] != L' ' && s[sp] != L'\t')) return false;
        while (sp < s.size() && (s[sp] == L' ' || s[sp] == L'\t')) ++sp;
        std::wstring_view rest(s.data() + sp, s.size() - sp);
        size_t slash = rest.find(L'/');
        if (slash == std::wstring_view::npos) return false;
        std::wstring_view rangePart = rest.substr(0, slash);
        std::wstring_view totalPart = rest.substr(slash + 1);
        std::wstring rangeTrim = dl_detail::Trim(rangePart);
        if (rangeTrim == L"*") return false;
        size_t dash = rangeTrim.find(L'-');
        if (dash == std::wstring::npos) return false;
        if (!dl_detail::ParseInt64Strict(rangeTrim.substr(0, dash), outStart)) return false;
        if (!dl_detail::ParseInt64Strict(rangeTrim.substr(dash + 1), outEnd)) return false;
        if (outStart < 0 || outEnd < outStart) return false;
        std::wstring totalTrim = dl_detail::Trim(totalPart);
        if (totalTrim == L"*") {
            outTotal = -1;
            return true;
        }
        if (!dl_detail::ParseInt64Strict(totalTrim, outTotal)) return false;
        return outTotal > outEnd;
    }

    // Strict Windows filename sanitizer (prevents traversal, illegal chars, reserved device names).
    static std::wstring sanitizeFileName(std::wstring_view raw) {
        std::wstring s = dl_detail::Trim(raw);
        // Strip any directory components supplied by remote servers.
        size_t sep = s.find_last_of(L"/\\");
        if (sep != std::wstring::npos) s = s.substr(sep + 1);
        std::wstring out;
        out.reserve(s.size());
        for (wchar_t ch : s) {
            if (ch < 0x20 || ch == L'<' || ch == L'>' || ch == L':' || ch == L'"' ||
                ch == L'/' || ch == L'\\' || ch == L'|' || ch == L'?' || ch == L'*') {
                out.push_back(L'_');
            } else {
                out.push_back(ch);
            }
        }
        while (!out.empty() && (out.back() == L'.' || out.back() == L' ')) out.pop_back();
        while (!out.empty() && out.front() == L' ') out.erase(out.begin());
        if (out.empty() || out == L"." || out == L"..") return L"download";
        if (out.size() > 180) {
            size_t dot = out.find_last_of(L'.');
            if (dot != std::wstring::npos && out.size() - dot <= 16) {
                std::wstring ext = out.substr(dot);
                out = out.substr(0, 180 - ext.size()) + ext;
            } else {
                out.resize(180);
            }
        }
        // Prefix Windows reserved device names.
        size_t dot = out.find(L'.');
        std::wstring stem = dl_detail::ToLower(dot == std::wstring::npos ? out : out.substr(0, dot));
        bool reserved = (stem == L"con" || stem == L"prn" || stem == L"aux" || stem == L"nul");
        if (!reserved && stem.size() == 4 &&
            (stem.starts_with(L"com") || stem.starts_with(L"lpt")) &&
            stem[3] >= L'1' && stem[3] <= L'9') {
            reserved = true;
        }
        if (reserved) out.insert(out.begin(), L'_');
        return out;
    }

    // Enqueues an eligible download on a background coordinator thread. Never blocks UI thread.
    // Returns positive download ID on success, or 0 if URL/destDir is invalid or manager is shutting down.
    int64_t enqueue(
        const std::wstring& url,
        const std::filesystem::path& destDir,
        const std::wstring& suggestedName = L"",
        const std::wstring& cookieHeader = L"",
        const std::wstring& userAgent = L"",
        const std::wstring& referer = L"",
        bool isPrivate = false) {
        if (m_shuttingDown.load(std::memory_order_acquire)) return 0;
        if (!canHandleUrl(url) || destDir.empty()) return 0;

        std::shared_ptr<Item> item;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            if (m_shuttingDown.load(std::memory_order_relaxed)) return 0;
            item = std::make_shared<Item>();
            item->id = m_nextId++;
            item->url = url;
            item->finalUrl = url;
            item->destDir = destDir;
            item->suggestedName = suggestedName.empty() ? L"" : sanitizeFileName(suggestedName);
            item->fileName = item->suggestedName.empty()
                ? sanitizeFileName(dl_detail::FileNameFromUrl(url))
                : item->suggestedName;
            item->cookieHeader = dl_detail::SanitizeHeaderValue(cookieHeader);
            item->userAgent = userAgent.empty() ? L"SearchBrowser/1.0 (Windows NT 10.0; Win64; x64)" : dl_detail::SanitizeHeaderValue(userAgent);
            item->referer = dl_detail::SanitizeHeaderValue(referer);
            item->isPrivate = isPrivate;
            item->state = DownloadState::Queued;
            item->createdAtEpoch = dl_detail::NowEpochSec();
            item->updatedAtEpoch = item->createdAtEpoch;
            if (!isPrivate) {
                item->sidecarPath = makeSidecarPathLocked(item->id, destDir, item->fileName);
            }
            m_items.insert(m_items.begin(), item);
            startItemThreadLocked(item, /*isResume=*/false);
        }
        notifyChange();
        return item->id;
    }

    // Loads unfinished `.searchdl` sidecars as Paused downloads so restarts survive cleanly.
    size_t loadPendingSidecars(const std::filesystem::path& sidecarDir = {}) {
        std::filesystem::path dir;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            dir = sidecarDir.empty() ? m_sidecarDir : sidecarDir;
            if (!sidecarDir.empty()) m_sidecarDir = sidecarDir;
        }
        if (dir.empty()) return 0;
        std::error_code ec;
        if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec)) return 0;

        size_t loaded = 0;
        for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
            if (ec) break;
            if (!entry.is_regular_file(ec)) continue;
            if (dl_detail::ToLower(entry.path().extension().wstring()) != L".searchdl") continue;

            std::shared_ptr<Item> item;
            if (!loadSidecarFile(entry.path(), item)) continue;
            if (!canHandleUrl(item->url) || item->destPath.empty() || item->partPath.empty()) continue;

            std::lock_guard<std::mutex> lk(m_mutex);
            bool dup = false;
            for (const auto& existing : m_items) {
                if (existing->sidecarPath == entry.path() || existing->destPath == item->destPath) {
                    dup = true;
                    break;
                }
            }
            if (dup) continue;
            if (item->id >= m_nextId) m_nextId = item->id + 1;
            else if (item->id <= 0) item->id = m_nextId++;
            item->state = DownloadState::Paused;
            item->activeConnections.store(0, std::memory_order_release);
            item->sidecarPath = entry.path();
            m_items.push_back(item);
            ++loaded;
        }
        if (loaded > 0) notifyChange();
        return loaded;
    }

    bool pause(int64_t id) {
        std::shared_ptr<Item> item;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            item = findItemLocked(id);
            if (!item || !isActiveState(item->state)) return false;
            item->stopMode.store(StopMode::Pause, std::memory_order_release);
            item->stopRequested.store(true, std::memory_order_release);
        }
        joinItemThread(item);
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            if (item->state != DownloadState::Completed && item->state != DownloadState::Cancelled) {
                item->state = DownloadState::Paused;
                item->updatedAtEpoch = dl_detail::NowEpochSec();
                if (item->supportsRanges && !item->partPath.empty()) {
                    saveSidecarLocked(*item);
                }
            }
        }
        notifyChange();
        return true;
    }

    bool resume(int64_t id) {
        if (m_shuttingDown.load(std::memory_order_acquire)) return false;
        std::shared_ptr<Item> item;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            item = findItemLocked(id);
            if (!item) return false;
            if (item->state != DownloadState::Paused && item->state != DownloadState::Failed) return false;
        }
        joinItemThread(item);
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            if (m_shuttingDown.load(std::memory_order_relaxed)) return false;
            if (item->state != DownloadState::Paused && item->state != DownloadState::Failed) return false;
            item->error.clear();
            item->stopMode.store(StopMode::None, std::memory_order_release);
            item->stopRequested.store(false, std::memory_order_release);
            item->state = DownloadState::Queued;
            item->updatedAtEpoch = dl_detail::NowEpochSec();
            startItemThreadLocked(item, /*isResume=*/true);
        }
        notifyChange();
        return true;
    }

    bool cancel(int64_t id) {
        std::shared_ptr<Item> item;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            item = findItemLocked(id);
            if (!item) return false;
            if (item->state == DownloadState::Completed) return false;
            item->stopMode.store(StopMode::Cancel, std::memory_order_release);
            item->stopRequested.store(true, std::memory_order_release);
        }
        joinItemThread(item);
        std::filesystem::path partPath, sidecarPath;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            partPath = item->partPath;
            sidecarPath = item->sidecarPath;
            item->state = DownloadState::Cancelled;
            item->activeConnections.store(0, std::memory_order_release);
            item->updatedAtEpoch = dl_detail::NowEpochSec();
        }
        std::error_code ec;
        if (!partPath.empty()) std::filesystem::remove(partPath, ec);
        if (!sidecarPath.empty()) std::filesystem::remove(sidecarPath, ec);
        notifyChange();
        return true;
    }

    bool retry(int64_t id) {
        if (m_shuttingDown.load(std::memory_order_acquire)) return false;
        std::shared_ptr<Item> item;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            item = findItemLocked(id);
            if (!item) return false;
            if (item->state != DownloadState::Failed && item->state != DownloadState::Cancelled) return false;
            item->stopMode.store(StopMode::Cancel, std::memory_order_release);
            item->stopRequested.store(true, std::memory_order_release);
        }
        joinItemThread(item);
        std::filesystem::path oldPart, oldSidecar;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            if (m_shuttingDown.load(std::memory_order_relaxed)) return false;
            oldPart = item->partPath;
            oldSidecar = item->sidecarPath;
            item->segments.clear();
            item->destPath.clear();
            item->partPath.clear();
            item->etag.clear();
            item->lastModified.clear();
            item->contentType.clear();
            item->error.clear();
            item->totalBytes = -1;
            item->receivedBytes.store(0, std::memory_order_release);
            item->speedSamples.clear();
            item->supportsRanges = false;
            item->stopMode.store(StopMode::None, std::memory_order_release);
            item->stopRequested.store(false, std::memory_order_release);
            item->state = DownloadState::Queued;
            item->updatedAtEpoch = dl_detail::NowEpochSec();
            startItemThreadLocked(item, /*isResume=*/false);
        }
        std::error_code ec;
        if (!oldPart.empty()) std::filesystem::remove(oldPart, ec);
        if (!oldSidecar.empty()) std::filesystem::remove(oldSidecar, ec);
        notifyChange();
        return true;
    }

    bool openFile(int64_t id) const {
        std::filesystem::path path;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            auto item = findItemLocked(id);
            if (!item || item->state != DownloadState::Completed || item->destPath.empty()) return false;
            path = item->destPath;
        }
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) return false;
        INT_PTR rc = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
        return rc > 32;
    }

    bool showInFolder(int64_t id) const {
        std::filesystem::path path;
        std::filesystem::path dir;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            auto item = findItemLocked(id);
            if (!item) return false;
            path = item->destPath;
            dir = item->destDir;
        }
        std::error_code ec;
        if (!path.empty() && std::filesystem::exists(path, ec)) {
            PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(path.c_str());
            if (pidl) {
                HRESULT hr = SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
                ILFree(pidl);
                if (SUCCEEDED(hr)) return true;
            }
        }
        if (!dir.empty() && std::filesystem::exists(dir, ec)) {
            INT_PTR rc = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
            return rc > 32;
        }
        return false;
    }

    bool remove(int64_t id) {
        std::shared_ptr<Item> item;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            item = findItemLocked(id);
            if (!item) return false;
            item->stopMode.store(StopMode::Pause, std::memory_order_release);
            item->stopRequested.store(true, std::memory_order_release);
        }
        joinItemThread(item);
        std::filesystem::path partPath, sidecarPath;
        bool deletePart = false;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            auto it = std::find_if(m_items.begin(), m_items.end(),
                                   [id](const std::shared_ptr<Item>& p) { return p->id == id; });
            if (it == m_items.end()) return false;
            deletePart = ((*it)->state != DownloadState::Completed);
            partPath = (*it)->partPath;
            sidecarPath = (*it)->sidecarPath;
            m_items.erase(it);
        }
        std::error_code ec;
        if (deletePart && !partPath.empty()) std::filesystem::remove(partPath, ec);
        if (!sidecarPath.empty()) std::filesystem::remove(sidecarPath, ec);
        notifyChange();
        return true;
    }

    size_t clearCompleted() {
        std::vector<std::shared_ptr<Item>> removedItems;
        std::vector<std::filesystem::path> sidecarsToDelete;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            auto it = std::remove_if(m_items.begin(), m_items.end(), [&](const std::shared_ptr<Item>& p) {
                if (p->state == DownloadState::Completed || p->state == DownloadState::Cancelled) {
                    if (!p->sidecarPath.empty()) sidecarsToDelete.push_back(p->sidecarPath);
                    removedItems.push_back(p);
                    return true;
                }
                return false;
            });
            m_items.erase(it, m_items.end());
        }
        for (auto& p : removedItems) {
            joinItemThread(p);
        }
        std::error_code ec;
        for (const auto& sc : sidecarsToDelete) std::filesystem::remove(sc, ec);
        if (!removedItems.empty()) notifyChange();
        return removedItems.size();
    }

    // Waits deterministically until download reaches a terminal/paused state or timeout expires.
    bool waitForDownload(int64_t id, uint32_t timeoutMs = 30000) const {
        std::unique_lock<std::mutex> lk(m_mutex);
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        return m_cv.wait_until(lk, deadline, [&]() {
            auto item = findItemLocked(id);
            return !item || !isActiveState(item->state);
        });
    }

    std::vector<DownloadSnapshot> snapshot() const {
        std::lock_guard<std::mutex> lk(m_mutex);
        std::vector<DownloadSnapshot> out;
        out.reserve(m_items.size());
        auto now = std::chrono::steady_clock::now();
        for (const auto& item : m_items) {
            out.push_back(makeSnapshotLocked(*item, now));
        }
        return out;
    }

    bool getSnapshot(int64_t id, DownloadSnapshot& out) const {
        std::lock_guard<std::mutex> lk(m_mutex);
        auto item = findItemLocked(id);
        if (!item) return false;
        out = makeSnapshotLocked(*item, std::chrono::steady_clock::now());
        return true;
    }

private:
    enum class StopMode : uint8_t { None = 0, Pause = 1, Cancel = 2 };

    struct SpeedSample {
        std::chrono::steady_clock::time_point t;
        int64_t bytes = 0;
    };

    struct Item {
        int64_t id = 0;
        std::wstring url;
        std::wstring finalUrl;
        std::wstring suggestedName;
        std::wstring fileName;
        std::filesystem::path destDir;
        std::filesystem::path destPath;
        std::filesystem::path partPath;
        std::filesystem::path sidecarPath;
        std::wstring cookieHeader; // kept in memory only; never persisted to disk
        std::wstring userAgent;
        std::wstring referer;
        std::wstring contentType;
        std::wstring etag;
        std::wstring lastModified;
        std::wstring error;
        DownloadState state = DownloadState::Queued;
        int64_t totalBytes = -1;
        bool supportsRanges = false;
        bool isPrivate = false;
        int64_t createdAtEpoch = 0;
        int64_t updatedAtEpoch = 0;
        std::vector<DownloadSegment> segments;
        std::deque<SpeedSample> speedSamples;

        std::atomic<int64_t> receivedBytes{0};
        std::atomic<int> activeConnections{0};
        std::atomic<bool> stopRequested{false};
        std::atomic<StopMode> stopMode{StopMode::None};

        std::mutex threadMutex;
        std::thread worker;
    };

    static bool isActiveState(DownloadState s) noexcept {
        return s == DownloadState::Queued || s == DownloadState::Probing || s == DownloadState::Downloading;
    }

    void notifyChange() const {
        std::function<void()> cb;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            cb = m_onChange;
        }
        if (cb) cb();
    }

    std::shared_ptr<Item> findItemLocked(int64_t id) const {
        for (const auto& p : m_items) {
            if (p->id == id) return p;
        }
        return nullptr;
    }

    void joinItemThread(const std::shared_ptr<Item>& item) {
        std::thread t;
        {
            std::lock_guard<std::mutex> lk(item->threadMutex);
            if (item->worker.joinable() && item->worker.get_id() != std::this_thread::get_id()) {
                t = std::move(item->worker);
            }
        }
        if (t.joinable()) t.join();
    }

    std::filesystem::path makeSidecarPathLocked(int64_t id, const std::filesystem::path& destDir, const std::wstring& fileName) const {
        if (!m_sidecarDir.empty()) {
            return m_sidecarDir / (L"dl_" + std::to_wstring(id) + L".searchdl");
        }
        return destDir / (fileName + L".searchdl");
    }

    std::filesystem::path allocateUniqueDestPathLocked(int64_t selfId, const std::filesystem::path& destDir, const std::wstring& baseName) const {
        std::wstring clean = sanitizeFileName(baseName);
        std::filesystem::path raw(clean);
        std::wstring stem = raw.stem().wstring();
        std::wstring ext = raw.extension().wstring();
        if (stem.empty()) { stem = L"download"; }

        auto isClaimed = [&](const std::filesystem::path& candidate) -> bool {
            std::error_code ec;
            if (std::filesystem::exists(candidate, ec)) return true;
            auto partCandidate = candidate;
            partCandidate += L".searchpart";
            if (std::filesystem::exists(partCandidate, ec)) return true;
            for (const auto& it : m_items) {
                if (it->id == selfId) continue;
                if (!it->destPath.empty() && it->destPath == candidate) return true;
            }
            return false;
        };

        std::filesystem::path candidate = destDir / clean;
        if (!isClaimed(candidate)) return candidate;
        for (int n = 1; n < 10000; ++n) {
            std::wstring numbered = stem + L" (" + std::to_wstring(n) + L")" + ext;
            candidate = destDir / numbered;
            if (!isClaimed(candidate)) return candidate;
        }
        return destDir / (stem + L"_" + std::to_wstring(selfId) + ext);
    }

    void recordSpeedSampleLocked(Item& item, std::chrono::steady_clock::time_point now, int64_t bytes) const {
        if (!item.speedSamples.empty()) {
            auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - item.speedSamples.back().t).count();
            if (elapsedMs < 100) return;
        }
        item.speedSamples.push_back({now, bytes});
        constexpr auto kWindow = std::chrono::milliseconds(3000);
        while (item.speedSamples.size() > 2 && (now - item.speedSamples.front().t) > kWindow) {
            item.speedSamples.pop_front();
        }
    }

    static double computeSpeedLocked(const Item& item, std::chrono::steady_clock::time_point now) noexcept {
        if (item.state != DownloadState::Downloading || item.speedSamples.size() < 2) return 0.0;
        const auto& last = item.speedSamples.back();
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last.t).count() > 2000) return 0.0;
        const auto& first = item.speedSamples.front();
        double dt = std::chrono::duration<double>(last.t - first.t).count();
        if (dt <= 0.001) return 0.0;
        int64_t db = last.bytes - first.bytes;
        if (db <= 0) return 0.0;
        return static_cast<double>(db) / dt;
    }

    static DownloadSnapshot makeSnapshotLocked(const Item& item, std::chrono::steady_clock::time_point now) {
        DownloadSnapshot s;
        s.id = item.id;
        s.url = item.url;
        s.finalUrl = item.finalUrl;
        s.fileName = item.fileName;
        s.destDir = item.destDir.wstring();
        s.destPath = item.destPath.wstring();
        s.contentType = item.contentType;
        s.error = item.error;
        s.state = item.state;
        s.totalBytes = item.totalBytes;
        s.receivedBytes = item.receivedBytes.load(std::memory_order_acquire);
        s.speedBytesPerSec = computeSpeedLocked(item, now);
        if (s.state == DownloadState::Downloading && s.totalBytes > 0 && s.speedBytesPerSec > 1.0) {
            int64_t rem = std::max<int64_t>(0, s.totalBytes - s.receivedBytes);
            s.etaSeconds = static_cast<int64_t>(std::ceil(static_cast<double>(rem) / s.speedBytesPerSec));
        } else {
            s.etaSeconds = -1;
        }
        s.activeConnections = item.activeConnections.load(std::memory_order_acquire);
        s.totalSegments = static_cast<int>(item.segments.size());
        s.supportsRanges = item.supportsRanges;
        s.resumable = !item.isPrivate && item.supportsRanges && item.totalBytes > 0 && !item.partPath.empty();
        s.isPrivate = item.isPrivate;
        s.createdAtEpoch = item.createdAtEpoch;
        s.updatedAtEpoch = item.updatedAtEpoch;
        return s;
    }

    // Persists segment progress atomically to .searchdl (explicitly excludes cookieHeader & private downloads!).
    void saveSidecarLocked(const Item& item) const {
        if (item.isPrivate || item.sidecarPath.empty()) return;
        dl_detail::MiniJson j = dl_detail::MiniJson::makeObj();
        j.obj["version"] = dl_detail::MiniJson::makeInt(1);
        j.obj["id"] = dl_detail::MiniJson::makeInt(item.id);
        j.obj["url"] = dl_detail::MiniJson::makeWStr(item.url);
        j.obj["finalUrl"] = dl_detail::MiniJson::makeWStr(item.finalUrl);
        j.obj["fileName"] = dl_detail::MiniJson::makeWStr(item.fileName);
        j.obj["destDir"] = dl_detail::MiniJson::makeWStr(item.destDir.wstring());
        j.obj["destPath"] = dl_detail::MiniJson::makeWStr(item.destPath.wstring());
        j.obj["partPath"] = dl_detail::MiniJson::makeWStr(item.partPath.wstring());
        j.obj["contentType"] = dl_detail::MiniJson::makeWStr(item.contentType);
        j.obj["etag"] = dl_detail::MiniJson::makeWStr(item.etag);
        j.obj["lastModified"] = dl_detail::MiniJson::makeWStr(item.lastModified);
        j.obj["userAgent"] = dl_detail::MiniJson::makeWStr(item.userAgent);
        j.obj["error"] = dl_detail::MiniJson::makeWStr(item.error);
        j.obj["totalBytes"] = dl_detail::MiniJson::makeInt(item.totalBytes);
        j.obj["supportsRanges"] = dl_detail::MiniJson::makeBool(item.supportsRanges);
        j.obj["state"] = dl_detail::MiniJson::makeWStr(DownloadSnapshot::stateToString(item.state));
        j.obj["createdAt"] = dl_detail::MiniJson::makeInt(item.createdAtEpoch);
        j.obj["updatedAt"] = dl_detail::MiniJson::makeInt(item.updatedAtEpoch);
        dl_detail::MiniJson segs = dl_detail::MiniJson::makeArr();
        for (const auto& s : item.segments) {
            dl_detail::MiniJson sj = dl_detail::MiniJson::makeObj();
            sj.obj["index"] = dl_detail::MiniJson::makeInt(s.index);
            sj.obj["start"] = dl_detail::MiniJson::makeInt(s.start);
            sj.obj["end"] = dl_detail::MiniJson::makeInt(s.end);
            sj.obj["downloaded"] = dl_detail::MiniJson::makeInt(s.downloaded);
            sj.obj["completed"] = dl_detail::MiniJson::makeBool(s.completed);
            segs.arr.push_back(std::move(sj));
        }
        j.obj["segments"] = std::move(segs);
        (void)dl_detail::WriteFileAtomicBytes(item.sidecarPath, j.dump());
    }

    static bool loadSidecarFile(const std::filesystem::path& path, std::shared_ptr<Item>& out) {
        std::string txt;
        if (!dl_detail::ReadFileAllBytes(path, txt) || txt.empty()) return false;
        dl_detail::MiniJson j;
        if (!dl_detail::MiniJson::parse(txt, j) || j.type != dl_detail::MiniJson::Type::Obj) return false;
        if (j.getInt("version", 0) != 1) return false;
        auto item = std::make_shared<Item>();
        item->id = j.getInt("id", 0);
        item->url = j.getWStr("url");
        item->finalUrl = j.getWStr("finalUrl", item->url);
        item->fileName = sanitizeFileName(j.getWStr("fileName", L"download"));
        item->destDir = j.getWStr("destDir");
        item->destPath = j.getWStr("destPath");
        item->partPath = j.getWStr("partPath");
        item->contentType = j.getWStr("contentType");
        item->etag = j.getWStr("etag");
        item->lastModified = j.getWStr("lastModified");
        item->userAgent = j.getWStr("userAgent", L"SearchBrowser/1.0 (Windows NT 10.0; Win64; x64)");
        item->error = j.getWStr("error");
        item->totalBytes = j.getInt("totalBytes", -1);
        item->supportsRanges = j.getBool("supportsRanges", false);
        item->createdAtEpoch = j.getInt("createdAt", dl_detail::NowEpochSec());
        item->updatedAtEpoch = j.getInt("updatedAt", item->createdAtEpoch);

        int64_t totalRx = 0;
        if (const auto* segArr = j.get("segments"); segArr && segArr->type == dl_detail::MiniJson::Type::Arr) {
            for (const auto& sj : segArr->arr) {
                if (sj.type != dl_detail::MiniJson::Type::Obj) continue;
                DownloadSegment seg;
                seg.index = static_cast<int>(sj.getInt("index", static_cast<int64_t>(item->segments.size())));
                seg.start = sj.getInt("start", 0);
                seg.end = sj.getInt("end", -1);
                seg.downloaded = std::max<int64_t>(0, sj.getInt("downloaded", 0));
                if (seg.end >= seg.start) {
                    int64_t segLen = seg.end - seg.start + 1;
                    seg.downloaded = std::min(seg.downloaded, segLen);
                    seg.completed = sj.getBool("completed", false) || (seg.downloaded >= segLen);
                } else {
                    seg.completed = sj.getBool("completed", false);
                }
                totalRx += seg.downloaded;
                item->segments.push_back(seg);
            }
        }
        item->receivedBytes.store(totalRx, std::memory_order_release);
        out = std::move(item);
        return true;
    }

    void startItemThreadLocked(const std::shared_ptr<Item>& item, bool isResume) {
        std::lock_guard<std::mutex> tlk(item->threadMutex);
        item->worker = std::thread([this, item, isResume]() {
            runCoordinator(item, isResume);
        });
    }

    struct ProbeResult {
        bool ok = false;
        DWORD statusCode = 0;
        std::wstring finalUrl;
        std::wstring contentType;
        std::wstring etag;
        std::wstring lastModified;
        std::wstring contentDispositionFile;
        int64_t totalBytes = -1;
        bool supportsRanges = false;
        std::wstring error;
    };

    static void applyRequestHeaders(
        HINTERNET hReq,
        const dl_detail::ParsedUrl& origOrigin,
        const dl_detail::ParsedUrl& targetOrigin,
        const std::wstring& cookieHeader,
        const std::wstring& referer,
        const std::wstring& rangeHeader) {
        std::wstring headers = L"Accept-Encoding: identity\r\n";
        // Only send caller cookies when staying on the same origin (avoid cross-origin redirect leakage).
        if (!cookieHeader.empty() && dl_detail::IsSameOrigin(origOrigin, targetOrigin)) {
            headers += L"Cookie: " + cookieHeader + L"\r\n";
        }
        if (!referer.empty()) {
            headers += L"Referer: " + referer + L"\r\n";
        }
        if (!rangeHeader.empty()) {
            headers += L"Range: " + rangeHeader + L"\r\n";
        }
        WinHttpAddRequestHeaders(hReq, headers.c_str(), static_cast<DWORD>(headers.size()),
                                 WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    }

    static ProbeResult executeProbe(
        HINTERNET hSession,
        const std::wstring& url,
        const dl_detail::ParsedUrl& origOrigin,
        const std::wstring& cookieHeader,
        const std::wstring& referer,
        bool useRangeGet) {
        ProbeResult res;
        dl_detail::ParsedUrl pu;
        if (!dl_detail::CrackHttpUrl(url, pu)) {
            res.error = L"Invalid URL";
            return res;
        }
        dl_detail::ScopedWinHttp hConn(WinHttpConnect(hSession, pu.host.c_str(), pu.port, 0));
        if (!hConn) {
            res.error = dl_detail::FormatWinHttpError(GetLastError());
            return res;
        }
        DWORD flags = pu.secure ? WINHTTP_FLAG_SECURE : 0;
        const wchar_t* verb = useRangeGet ? L"GET" : L"HEAD";
        dl_detail::ScopedWinHttp hReq(WinHttpOpenRequest(
            hConn.h, verb, pu.pathAndQuery.c_str(), nullptr, WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
        if (!hReq) {
            res.error = dl_detail::FormatWinHttpError(GetLastError());
            return res;
        }
        DWORD maxRedir = 10;
        WinHttpSetOption(hReq.h, WINHTTP_OPTION_MAX_HTTP_AUTOMATIC_REDIRECTS, &maxRedir, sizeof(maxRedir));
        WinHttpSetTimeouts(hReq.h, 10000, 10000, 15000, 5000);
        applyRequestHeaders(hReq.h, origOrigin, pu, cookieHeader, referer, useRangeGet ? L"bytes=0-0" : L"");

        if (!WinHttpSendRequest(hReq.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !WinHttpReceiveResponse(hReq.h, nullptr)) {
            res.error = dl_detail::FormatWinHttpError(GetLastError());
            return res;
        }
        if (!dl_detail::QueryStatusCode(hReq.h, res.statusCode)) {
            res.error = L"Failed to read HTTP status";
            return res;
        }
        std::wstring effUrl = dl_detail::QueryFinalUrl(hReq.h);
        res.finalUrl = effUrl.empty() ? url : effUrl;
        res.contentType = dl_detail::QueryHeaderStr(hReq.h, WINHTTP_QUERY_CONTENT_TYPE);
        res.etag = dl_detail::QueryHeaderStr(hReq.h, WINHTTP_QUERY_ETAG);
        res.lastModified = dl_detail::QueryHeaderStr(hReq.h, WINHTTP_QUERY_LAST_MODIFIED);
        std::wstring disp = dl_detail::QueryHeaderStr(hReq.h, WINHTTP_QUERY_CONTENT_DISPOSITION);
        if (!disp.empty()) {
            (void)parseContentDisposition(disp, res.contentDispositionFile);
        }

        if (res.statusCode == 206) {
            std::wstring cr = dl_detail::QueryHeaderStr(hReq.h, WINHTTP_QUERY_CONTENT_RANGE);
            int64_t rStart = 0, rEnd = -1, rTotal = -1;
            if (parseContentRange(cr, rStart, rEnd, rTotal) && rStart == 0 && rTotal > 0) {
                res.supportsRanges = true;
                res.totalBytes = rTotal;
            }
            res.ok = true;
            return res;
        }
        if (res.statusCode >= 200 && res.statusCode < 300) {
            std::wstring clStr = dl_detail::QueryHeaderStr(hReq.h, WINHTTP_QUERY_CONTENT_LENGTH);
            int64_t cl = -1;
            if (!clStr.empty() && dl_detail::ParseInt64Strict(clStr, cl)) {
                res.totalBytes = cl;
            }
            std::wstring ar = dl_detail::ToLower(dl_detail::QueryHeaderStr(hReq.h, WINHTTP_QUERY_ACCEPT_RANGES));
            if (ar.find(L"bytes") != std::wstring::npos && res.totalBytes > 0) {
                res.supportsRanges = true;
            }
            res.ok = true;
            return res;
        }
        res.error = L"HTTP " + std::to_wstring(res.statusCode);
        return res;
    }

    static ProbeResult probeUrl(
        HINTERNET hSession,
        const std::wstring& url,
        const dl_detail::ParsedUrl& origOrigin,
        const std::wstring& cookieHeader,
        const std::wstring& referer) {
        ProbeResult head = executeProbe(hSession, url, origOrigin, cookieHeader, referer, /*useRangeGet=*/false);
        if (head.ok && head.supportsRanges && head.totalBytes > 0) {
            return head;
        }
        // Fallback GET Range: bytes=0-0 catches servers that reject HEAD (403/405/501) or omit Accept-Ranges on HEAD.
        ProbeResult ranged = executeProbe(hSession, head.finalUrl.empty() ? url : head.finalUrl,
                                          origOrigin, cookieHeader, referer, /*useRangeGet=*/true);
        if (ranged.ok) {
            if (ranged.contentDispositionFile.empty() && !head.contentDispositionFile.empty()) {
                ranged.contentDispositionFile = head.contentDispositionFile;
            }
            return ranged;
        }
        if (head.ok) return head;
        return ranged;
    }

    dl_detail::ScopedWinHttp createSession(const std::wstring& userAgent) const {
        dl_detail::ScopedWinHttp hSession(WinHttpOpen(
            userAgent.c_str(),
            WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0));
        if (!hSession) return {};
        DWORD maxPerServer = static_cast<DWORD>(std::max(16, maxConnections() * 2));
        WinHttpSetOption(hSession.h, WINHTTP_OPTION_MAX_CONNS_PER_SERVER, &maxPerServer, sizeof(maxPerServer));
#ifdef WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL
        DWORD proto = WINHTTP_PROTOCOL_FLAG_HTTP2;
        WinHttpSetOption(hSession.h, WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, &proto, sizeof(proto));
#endif
        return hSession;
    }

    struct WorkerOutcome {
        bool ok = false;
        bool stopped = false;
        bool rangeRejected = false;
        std::wstring error;
    };

    WorkerOutcome downloadSegment(
        HINTERNET hSession,
        const std::shared_ptr<Item>& item,
        const dl_detail::ParsedUrl& origOrigin,
        const std::wstring& targetUrl,
        const std::filesystem::path& partPath,
        size_t segIndex,
        bool rangedRequest,
        const std::string& ifRangeValidator) {
        WorkerOutcome out;
        struct ActiveConnGuard {
            std::atomic<int>& counter;
            explicit ActiveConnGuard(std::atomic<int>& c) : counter(c) { counter.fetch_add(1, std::memory_order_acq_rel); }
            ~ActiveConnGuard() { counter.fetch_sub(1, std::memory_order_acq_rel); }
        } connGuard(item->activeConnections);

        int64_t startOffset = 0;
        int64_t endOffset = -1;
        int64_t alreadyDone = 0;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            if (segIndex >= item->segments.size()) {
                out.error = L"Invalid segment index";
                return out;
            }
            const auto& seg = item->segments[segIndex];
            if (seg.completed) {
                out.ok = true;
                return out;
            }
            startOffset = seg.start;
            endOffset = seg.end;
            alreadyDone = seg.downloaded;
        }
        int64_t writePos = startOffset + alreadyDone;
        if (rangedRequest && endOffset >= 0 && writePos > endOffset) {
            std::lock_guard<std::mutex> lk(m_mutex);
            item->segments[segIndex].completed = true;
            out.ok = true;
            return out;
        }

        dl_detail::ParsedUrl pu;
        if (!dl_detail::CrackHttpUrl(targetUrl, pu)) {
            out.error = L"Invalid download URL";
            return out;
        }
        dl_detail::ScopedWinHttp hConn(WinHttpConnect(hSession, pu.host.c_str(), pu.port, 0));
        if (!hConn) {
            out.error = dl_detail::FormatWinHttpError(GetLastError());
            return out;
        }
        DWORD flags = pu.secure ? WINHTTP_FLAG_SECURE : 0;
        dl_detail::ScopedWinHttp hReq(WinHttpOpenRequest(
            hConn.h, L"GET", pu.pathAndQuery.c_str(), nullptr, WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
        if (!hReq) {
            out.error = dl_detail::FormatWinHttpError(GetLastError());
            return out;
        }
        DWORD maxRedir = 10;
        WinHttpSetOption(hReq.h, WINHTTP_OPTION_MAX_HTTP_AUTOMATIC_REDIRECTS, &maxRedir, sizeof(maxRedir));
        // Short 2s receive timeout lets Pause/Cancel interrupt stalled sockets cleanly with zero cross-thread WinHttpCloseHandle races.
        WinHttpSetTimeouts(hReq.h, 10000, 10000, 15000, 2000);

        std::wstring rangeHeader;
        if (rangedRequest && endOffset >= 0) {
            rangeHeader = L"bytes=" + std::to_wstring(writePos) + L"-" + std::to_wstring(endOffset);
        }
        applyRequestHeaders(hReq.h, origOrigin, pu, item->cookieHeader, item->referer, rangeHeader);
        if (rangedRequest && !ifRangeValidator.empty()) {
            std::wstring ifRange = L"If-Range: " + dl_detail::Utf8ToWide(ifRangeValidator) + L"\r\n";
            WinHttpAddRequestHeaders(hReq.h, ifRange.c_str(), static_cast<DWORD>(ifRange.size()),
                                     WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
        }

        if (!WinHttpSendRequest(hReq.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !WinHttpReceiveResponse(hReq.h, nullptr)) {
            if (item->stopRequested.load(std::memory_order_acquire)) { out.stopped = true; return out; }
            out.error = dl_detail::FormatWinHttpError(GetLastError());
            return out;
        }

        DWORD status = 0;
        if (!dl_detail::QueryStatusCode(hReq.h, status)) {
            out.error = L"Failed to read HTTP status";
            return out;
        }
        if (rangedRequest) {
            if (status == 200) {
                // Server ignored Range header (or If-Range invalidated): never corrupt file offset!
                out.rangeRejected = true;
                out.error = L"Server ignored byte range";
                return out;
            }
            if (status != 206) {
                out.error = L"HTTP " + std::to_wstring(status);
                return out;
            }
            std::wstring cr = dl_detail::QueryHeaderStr(hReq.h, WINHTTP_QUERY_CONTENT_RANGE);
            int64_t rStart = 0, rEnd = -1, rTotal = -1;
            if (!parseContentRange(cr, rStart, rEnd, rTotal) || rStart != writePos) {
                out.rangeRejected = true;
                out.error = L"Unexpected Content-Range response";
                return out;
            }
        } else {
            if (status < 200 || status >= 300) {
                out.error = L"HTTP " + std::to_wstring(status);
                return out;
            }
            // Update unknown totalBytes if GET provided Content-Length.
            std::wstring clStr = dl_detail::QueryHeaderStr(hReq.h, WINHTTP_QUERY_CONTENT_LENGTH);
            int64_t cl = -1;
            if (!clStr.empty() && dl_detail::ParseInt64Strict(clStr, cl) && cl >= 0) {
                std::lock_guard<std::mutex> lk(m_mutex);
                if (item->totalBytes < 0) item->totalBytes = cl;
            }
        }

        // Open independent file handle for disjoint offset writes (zero RAM bloat, zero merge copy!).
        DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE;
        DWORD creation = rangedRequest ? OPEN_EXISTING : CREATE_ALWAYS;
        dl_detail::ScopedHandle hFile(CreateFileW(partPath.c_str(), GENERIC_WRITE, share, nullptr,
                                                  creation, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_RANDOM_ACCESS, nullptr));
        if (!hFile) {
            out.error = dl_detail::FormatWin32Error(GetLastError());
            return out;
        }
        if (rangedRequest) {
            LARGE_INTEGER li{};
            li.QuadPart = writePos;
            if (!SetFilePointerEx(hFile.h, li, nullptr, FILE_BEGIN)) {
                out.error = dl_detail::FormatWin32Error(GetLastError());
                return out;
            }
        }

        std::vector<char> buffer(kReadChunkBytes);
        int consecutiveTimeouts = 0;
        constexpr int kMaxConsecutiveTimeouts = 15; // 30s idle stall tolerance
        auto lastCheckpoint = std::chrono::steady_clock::now();

        while (true) {
            if (item->stopRequested.load(std::memory_order_acquire)) {
                out.stopped = true;
                return out;
            }
            int64_t remaining = std::numeric_limits<int64_t>::max();
            if (rangedRequest && endOffset >= 0) {
                remaining = (endOffset - writePos) + 1;
                if (remaining <= 0) break;
            }
            DWORD reqBytes = static_cast<DWORD>(std::min<int64_t>(static_cast<int64_t>(buffer.size()), remaining));
            DWORD readBytes = 0;
            if (!WinHttpReadData(hReq.h, buffer.data(), reqBytes, &readBytes)) {
                DWORD err = GetLastError();
                if (item->stopRequested.load(std::memory_order_acquire)) {
                    out.stopped = true;
                    return out;
                }
                if (err == ERROR_WINHTTP_TIMEOUT && ++consecutiveTimeouts < kMaxConsecutiveTimeouts) {
                    continue;
                }
                out.error = dl_detail::FormatWinHttpError(err);
                return out;
            }
            consecutiveTimeouts = 0;
            if (readBytes == 0) break;

            DWORD totalWritten = 0;
            while (totalWritten < readBytes) {
                DWORD written = 0;
                if (!WriteFile(hFile.h, buffer.data() + totalWritten, readBytes - totalWritten, &written, nullptr) || written == 0) {
                    out.error = dl_detail::FormatWin32Error(GetLastError());
                    return out;
                }
                totalWritten += written;
            }

            writePos += readBytes;
            int64_t totalRx = item->receivedBytes.fetch_add(readBytes, std::memory_order_acq_rel) + readBytes;
            auto now = std::chrono::steady_clock::now();
            bool shouldSave = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastCheckpoint).count() >= 500;
            {
                std::lock_guard<std::mutex> lk(m_mutex);
                item->segments[segIndex].downloaded += readBytes;
                item->updatedAtEpoch = dl_detail::NowEpochSec();
                recordSpeedSampleLocked(*item, now, totalRx);
                if (shouldSave && item->supportsRanges) {
                    saveSidecarLocked(*item);
                }
            }
            if (shouldSave) {
                lastCheckpoint = now;
                notifyChange();
            }
        }

        if (rangedRequest && endOffset >= 0 && writePos <= endOffset) {
            out.error = L"Incomplete segment received";
            return out;
        }
        FlushFileBuffers(hFile.h);
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            item->segments[segIndex].completed = true;
            if (item->supportsRanges) saveSidecarLocked(*item);
        }
        out.ok = true;
        return out;
    }

    void runCoordinator(const std::shared_ptr<Item>& item, bool isResume) {
        std::wstring url, origFinalUrl, userAgent, cookie, referer, prevEtag, prevLastMod;
        std::filesystem::path destDir, destPath, partPath;
        std::wstring suggestedName;
        int64_t prevTotal = -1;
        bool prevRanges = false;
        bool hasSavedSegments = false;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            url = item->url;
            origFinalUrl = item->finalUrl;
            userAgent = item->userAgent;
            cookie = item->cookieHeader;
            referer = item->referer;
            prevEtag = item->etag;
            prevLastMod = item->lastModified;
            prevTotal = item->totalBytes;
            prevRanges = item->supportsRanges;
            destDir = item->destDir;
            destPath = item->destPath;
            partPath = item->partPath;
            suggestedName = item->suggestedName;
            hasSavedSegments = !item->segments.empty();
            item->state = DownloadState::Probing;
            item->speedSamples.clear();
            item->updatedAtEpoch = dl_detail::NowEpochSec();
        }
        notifyChange();

        dl_detail::ParsedUrl origOrigin;
        if (!dl_detail::CrackHttpUrl(url, origOrigin)) {
            finishFailure(item, L"Invalid URL", /*keepSidecar=*/false);
            return;
        }

        auto hSession = createSession(userAgent);
        if (!hSession) {
            finishFailure(item, dl_detail::FormatWinHttpError(GetLastError()), /*keepSidecar=*/isResume);
            return;
        }

        if (item->stopRequested.load(std::memory_order_acquire)) {
            finishStopped(item);
            return;
        }

        ProbeResult probe = probeUrl(hSession.h, url, origOrigin, cookie, referer);
        if (item->stopRequested.load(std::memory_order_acquire)) {
            finishStopped(item);
            return;
        }
        if (!probe.ok) {
            finishFailure(item, probe.error.empty() ? L"Probe failed" : probe.error, /*keepSidecar=*/isResume && prevRanges);
            return;
        }

        std::error_code ec;
        std::filesystem::create_directories(destDir, ec);

        // Determine if existing partial segments can be resumed safely.
        bool canResumeExisting = false;
        if (isResume && prevRanges && hasSavedSegments && probe.supportsRanges &&
            probe.totalBytes == prevTotal && !partPath.empty() && std::filesystem::exists(partPath, ec)) {
            bool etagOk = prevEtag.empty() || probe.etag.empty() || (prevEtag == probe.etag);
            bool modOk = prevLastMod.empty() || probe.lastModified.empty() || (prevLastMod == probe.lastModified);
            if (etagOk && modOk) {
                canResumeExisting = true;
            }
        }

        std::wstring chosenUrl = probe.finalUrl.empty() ? url : probe.finalUrl;
        bool useRanged = false;
        std::string validatorUtf8;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            item->finalUrl = chosenUrl;
            item->contentType = probe.contentType;
            item->etag = probe.etag;
            item->lastModified = probe.lastModified;
            if (!probe.etag.empty()) validatorUtf8 = dl_detail::WideToUtf8(probe.etag);
            else if (!probe.lastModified.empty()) validatorUtf8 = dl_detail::WideToUtf8(probe.lastModified);

            if (!canResumeExisting) {
                std::wstring name = !probe.contentDispositionFile.empty()
                    ? probe.contentDispositionFile
                    : (!suggestedName.empty() ? suggestedName : sanitizeFileName(dl_detail::FileNameFromUrl(chosenUrl)));
                if (item->destPath.empty() || !isResume) {
                    item->destPath = allocateUniqueDestPathLocked(item->id, destDir, name);
                    item->fileName = item->destPath.filename().wstring();
                    item->partPath = item->destPath;
                    item->partPath += L".searchpart";
                }
                item->totalBytes = probe.totalBytes;
                item->supportsRanges = probe.supportsRanges;
                item->segments = planSegments(probe.totalBytes, probe.supportsRanges, maxConnections());
                item->receivedBytes.store(0, std::memory_order_release);
                destPath = item->destPath;
                partPath = item->partPath;
            }
            useRanged = item->supportsRanges && item->totalBytes >= kMinSegmentedBytes;
            // Also keep single-segment ranged resume when totalBytes > 0 and server supports ranges.
            if (canResumeExisting && item->supportsRanges && item->totalBytes > 0) {
                useRanged = true;
            }
            item->state = DownloadState::Downloading;
            item->updatedAtEpoch = dl_detail::NowEpochSec();
            item->speedSamples.push_back({std::chrono::steady_clock::now(), item->receivedBytes.load(std::memory_order_acquire)});
            if (item->supportsRanges) saveSidecarLocked(*item);
        }
        notifyChange();

        // Zero-byte completed file fast path.
        if (probe.totalBytes == 0) {
            if (!dl_detail::PreallocateFile(partPath, 0)) {
                finishFailure(item, dl_detail::FormatWin32Error(GetLastError()), false);
                return;
            }
            finalizeComplete(item, partPath, destPath);
            return;
        }

        if (!canResumeExisting && useRanged) {
            if (!dl_detail::PreallocateFile(partPath, probe.totalBytes)) {
                finishFailure(item, dl_detail::FormatWin32Error(GetLastError()), false);
                return;
            }
        }

        bool needSingleFallback = false;
        if (useRanged) {
            size_t segCount = 0;
            {
                std::lock_guard<std::mutex> lk(m_mutex);
                segCount = item->segments.size();
            }
            std::vector<WorkerOutcome> outcomes(segCount);
            std::vector<std::thread> workers;
            workers.reserve(segCount);
            for (size_t i = 0; i < segCount; ++i) {
                workers.emplace_back([&, i]() {
                    outcomes[i] = downloadSegment(hSession.h, item, origOrigin, chosenUrl,
                                                  partPath, i, /*rangedRequest=*/true, validatorUtf8);
                });
            }
            for (auto& w : workers) {
                if (w.joinable()) w.join();
            }

            if (item->stopRequested.load(std::memory_order_acquire)) {
                finishStopped(item);
                return;
            }
            bool allOk = true;
            std::wstring firstErr;
            for (const auto& o : outcomes) {
                if (o.rangeRejected) {
                    needSingleFallback = true;
                    allOk = false;
                    break;
                }
                if (!o.ok && !o.stopped) {
                    allOk = false;
                    if (firstErr.empty()) firstErr = o.error;
                }
            }
            if (allOk) {
                finalizeComplete(item, partPath, destPath);
                return;
            }
            if (!needSingleFallback) {
                finishFailure(item, firstErr.empty() ? L"Segment download failed" : firstErr, /*keepSidecar=*/true);
                return;
            }
        }

        // Single-stream fallback (server lacks Range support, file < 2 MB, or server rejected Range).
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            item->supportsRanges = false;
            item->segments = planSegments(item->totalBytes, /*acceptRanges=*/false, 1);
            item->receivedBytes.store(0, std::memory_order_release);
            item->speedSamples.clear();
            item->speedSamples.push_back({std::chrono::steady_clock::now(), 0});
        }
        WorkerOutcome single = downloadSegment(hSession.h, item, origOrigin, chosenUrl,
                                               partPath, 0, /*rangedRequest=*/false, "");
        if (item->stopRequested.load(std::memory_order_acquire) || single.stopped) {
            finishStopped(item);
            return;
        }
        if (!single.ok) {
            finishFailure(item, single.error.empty() ? L"Download failed" : single.error, /*keepSidecar=*/false);
            return;
        }
        finalizeComplete(item, partPath, destPath);
    }

    void finalizeComplete(
        const std::shared_ptr<Item>& item,
        const std::filesystem::path& partPath,
        const std::filesystem::path& destPath) {
        // Attempt to clear NTFS sparse attribute now that all segments are written.
        {
            dl_detail::ScopedHandle h(CreateFileW(partPath.c_str(), GENERIC_WRITE,
                                                  FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
            if (h) (void)dl_detail::SetSparseFlag(h.h, false);
        }
        if (!MoveFileExW(partPath.c_str(), destPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            finishFailure(item, dl_detail::FormatWin32Error(GetLastError()), /*keepSidecar=*/true);
            return;
        }
        std::filesystem::path sidecar;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            sidecar = item->sidecarPath;
            item->state = DownloadState::Completed;
            item->error.clear();
            if (item->totalBytes < 0) item->totalBytes = item->receivedBytes.load(std::memory_order_acquire);
            item->updatedAtEpoch = dl_detail::NowEpochSec();
        }
        std::error_code ec;
        if (!sidecar.empty()) std::filesystem::remove(sidecar, ec);
        m_cv.notify_all();
        notifyChange();
    }

    void finishStopped(const std::shared_ptr<Item>& item) {
        StopMode mode = item->stopMode.load(std::memory_order_acquire);
        std::filesystem::path partPath, sidecar;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            if (mode == StopMode::Cancel) {
                item->state = DownloadState::Cancelled;
                partPath = item->partPath;
                sidecar = item->sidecarPath;
            } else {
                item->state = DownloadState::Paused;
                if (item->supportsRanges) saveSidecarLocked(*item);
            }
            item->updatedAtEpoch = dl_detail::NowEpochSec();
        }
        if (mode == StopMode::Cancel) {
            std::error_code ec;
            if (!partPath.empty()) std::filesystem::remove(partPath, ec);
            if (!sidecar.empty()) std::filesystem::remove(sidecar, ec);
        }
        m_cv.notify_all();
        notifyChange();
    }

    void finishFailure(const std::shared_ptr<Item>& item, const std::wstring& err, bool keepSidecar) {
        std::filesystem::path sidecar;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            item->state = DownloadState::Failed;
            item->error = err;
            item->updatedAtEpoch = dl_detail::NowEpochSec();
            if (keepSidecar && item->supportsRanges) {
                saveSidecarLocked(*item);
            } else {
                sidecar = item->sidecarPath;
            }
        }
        if (!keepSidecar && !sidecar.empty()) {
            std::error_code ec;
            std::filesystem::remove(sidecar, ec);
        }
        m_cv.notify_all();
        notifyChange();
    }

    std::atomic<int> m_maxConnections{kDefaultMaxConnections};
    std::atomic<bool> m_shuttingDown{false};
    mutable std::mutex m_mutex;
    mutable std::condition_variable m_cv;
    std::filesystem::path m_sidecarDir;
    std::function<void()> m_onChange;
    std::vector<std::shared_ptr<Item>> m_items;
    int64_t m_nextId = 1;
};

} // namespace search
