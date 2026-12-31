// Fast domain-indexed native ad/tracker blocker, Adblock custom rule engine,
// local phishing/homograph detector, third-party cookie classifier, and click-ID stripper.
// Zero heap allocations and zero disk I/O on the WebView2 WebResourceRequested hot path.
#pragma once
#include "search_prefs.h"
#include <array>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace search {

namespace shield_detail {

constexpr wchar_t AsciiLower(wchar_t c) noexcept {
    return (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c + 32) : c;
}

constexpr bool AsciiEqualIgnoreCase(std::wstring_view a, std::wstring_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (AsciiLower(a[i]) != AsciiLower(b[i])) return false;
    }
    return true;
}

constexpr bool AsciiStartsWithIgnoreCase(std::wstring_view s, std::wstring_view prefix) noexcept {
    if (s.size() < prefix.size()) return false;
    return AsciiEqualIgnoreCase(s.substr(0, prefix.size()), prefix);
}

constexpr bool AsciiEndsWithIgnoreCase(std::wstring_view s, std::wstring_view suffix) noexcept {
    if (s.size() < suffix.size()) return false;
    return AsciiEqualIgnoreCase(s.substr(s.size() - suffix.size()), suffix);
}

constexpr bool IsAsciiAlpha(wchar_t c) noexcept {
    return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z');
}

constexpr bool IsAsciiDigit(wchar_t c) noexcept {
    return c >= L'0' && c <= L'9';
}

constexpr bool IsAsciiAlnum(wchar_t c) noexcept {
    return IsAsciiAlpha(c) || IsAsciiDigit(c);
}

struct TransparentLowerHash {
    using is_transparent = void;
    size_t operator()(std::wstring_view sv) const noexcept {
        // 64-bit FNV-1a over ASCII-lowercased code units (zero allocation)
        uint64_t h = 14695981039346656037ULL;
        for (wchar_t c : sv) {
            h ^= static_cast<uint64_t>(AsciiLower(c));
            h *= 1099511628211ULL;
        }
        return static_cast<size_t>(h);
    }
    size_t operator()(const std::wstring& s) const noexcept {
        return (*this)(std::wstring_view(s));
    }
    size_t operator()(const wchar_t* s) const noexcept {
        return (*this)(std::wstring_view(s));
    }
};

struct TransparentLowerEqual {
    using is_transparent = void;
    bool operator()(std::wstring_view a, std::wstring_view b) const noexcept {
        return AsciiEqualIgnoreCase(a, b);
    }
};

inline std::wstring ToAsciiLower(std::wstring_view s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) out.push_back(AsciiLower(c));
    return out;
}

inline std::wstring_view TrimView(std::wstring_view s) noexcept {
    while (!s.empty() && (s.front() == L' ' || s.front() == L'\t' || s.front() == L'\r' || s.front() == L'\n'))
        s.remove_prefix(1);
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t' || s.back() == L'\r' || s.back() == L'\n'))
        s.remove_suffix(1);
    return s;
}

inline std::wstring_view StripTrailingDots(std::wstring_view h) noexcept {
    while (!h.empty() && h.back() == L'.') h.remove_suffix(1);
    return h;
}

inline std::wstring_view StripLeadingWww(std::wstring_view h) noexcept {
    if (AsciiStartsWithIgnoreCase(h, L"www.")) h.remove_prefix(4);
    return h;
}

inline std::wstring_view SchemeOfUrl(std::wstring_view url) noexcept {
    auto s = url.find(L":");
    if (s == std::wstring_view::npos || s == 0) return {};
    for (size_t i = 0; i < s; ++i) {
        wchar_t c = url[i];
        if (!IsAsciiAlnum(c) && c != L'+' && c != L'-' && c != L'.') return {};
    }
    return url.substr(0, s);
}

// Extracts raw authority (between "://" and "/?#"), keeping optional userinfo before '@'.
inline std::wstring_view AuthorityOfUrl(std::wstring_view url) noexcept {
    auto s = url.find(L"://");
    if (s == std::wstring_view::npos) return {};
    auto start = s + 3;
    auto end = url.find_first_of(L"/?#", start);
    return url.substr(start, end == std::wstring_view::npos ? url.size() - start : end - start);
}

// Extracts host without userinfo, port, trailing dots, or leading "www.".
inline std::wstring_view HostSpanOfUrl(std::wstring_view url) noexcept {
    std::wstring_view auth;
    if (url.find(L"://") != std::wstring_view::npos) {
        auth = AuthorityOfUrl(url);
    } else if (url.find(L':') != std::wstring_view::npos && url.find(L'[') == std::wstring_view::npos &&
               url.find(L'/') == std::wstring_view::npos) {
        // Bare "host:port"
        auth = url;
    } else if (url.find(L'/') == std::wstring_view::npos && url.find(L'?') == std::wstring_view::npos &&
               url.find(L'#') == std::wstring_view::npos && !url.empty()) {
        // Bare host
        auth = url;
    } else {
        return {};
    }
    if (auth.empty()) return {};
    auto at = auth.rfind(L'@');
    if (at != std::wstring_view::npos) auth.remove_prefix(at + 1);
    if (auth.empty()) return {};
    if (auth.front() == L'[') {
        auto close = auth.find(L']');
        if (close != std::wstring_view::npos) return auth.substr(1, close - 1);
        return auth.substr(1);
    }
    auto colon = auth.find(L':');
    if (colon != std::wstring_view::npos) auth = auth.substr(0, colon);
    return StripLeadingWww(StripTrailingDots(auth));
}

inline std::wstring_view PathAndQueryOfUrl(std::wstring_view url) noexcept {
    auto s = url.find(L"://");
    if (s == std::wstring_view::npos) return {};
    auto start = url.find_first_of(L"/?", s + 3);
    if (start == std::wstring_view::npos) return {};
    auto hash = url.find(L'#', start);
    return url.substr(start, hash == std::wstring_view::npos ? url.size() - start : hash - start);
}

inline bool IsIpv4Literal(std::wstring_view host) noexcept {
    if (host.empty()) return false;
    int dots = 0;
    int octet = 0;
    int digits = 0;
    for (wchar_t c : host) {
        if (c == L'.') {
            if (digits == 0 || octet > 255) return false;
            ++dots;
            octet = 0;
            digits = 0;
        } else if (IsAsciiDigit(c)) {
            octet = octet * 10 + (c - L'0');
            ++digits;
            if (digits > 3 || octet > 255) return false;
        } else {
            return false;
        }
    }
    return dots == 3 && digits > 0 && octet <= 255;
}

inline bool ParseIpv4(std::wstring_view host, std::array<int, 4>& out) noexcept {
    if (host.empty()) return false;
    int idx = 0, octet = 0, digits = 0;
    for (wchar_t c : host) {
        if (c == L'.') {
            if (idx >= 3 || digits == 0 || octet > 255) return false;
            out[idx++] = octet;
            octet = 0;
            digits = 0;
        } else if (IsAsciiDigit(c)) {
            octet = octet * 10 + (c - L'0');
            ++digits;
            if (digits > 3 || octet > 255) return false;
        } else {
            return false;
        }
    }
    if (idx != 3 || digits == 0 || octet > 255) return false;
    out[3] = octet;
    return true;
}

// Detects decimal integer (e.g. 2130706433) or hex (e.g. 0x7f000001) obfuscated IPv4 literals.
inline bool IsObfuscatedIpLiteral(std::wstring_view host) noexcept {
    if (host.size() < 3) return false;
    if (AsciiStartsWithIgnoreCase(host, L"0x")) {
        for (size_t i = 2; i < host.size(); ++i) {
            wchar_t c = host[i];
            if (!IsAsciiDigit(c) && !(c >= L'a' && c <= L'f') && !(c >= L'A' && c <= L'F')) return false;
        }
        return host.size() > 2;
    }
    for (wchar_t c : host) if (!IsAsciiDigit(c)) return false;
    return true;
}

inline bool IsIpv6Literal(std::wstring_view host) noexcept {
    return host.find(L':') != std::wstring_view::npos;
}

inline bool IsPrivateOrLoopbackIp(std::wstring_view host) noexcept {
    if (AsciiEqualIgnoreCase(host, L"localhost") || host == L"::1" || host == L"0:0:0:0:0:0:0:1") return true;
    std::array<int, 4> ip{};
    if (!ParseIpv4(host, ip)) return false;
    if (ip[0] == 127 || ip[0] == 10 || ip[0] == 0) return true;
    if (ip[0] == 192 && ip[1] == 168) return true;
    if (ip[0] == 172 && ip[1] >= 16 && ip[1] <= 31) return true;
    if (ip[0] == 169 && ip[1] == 254) return true;
    return false;
}

inline bool IsMultiLabelPublicSuffix(std::wstring_view suffix) noexcept {
    static constexpr const wchar_t* kSuffixes[] = {
        L"ac.in", L"ac.jp", L"ac.kr", L"ac.nz", L"ac.uk", L"ac.za",
        L"amazonaws.com", L"appspot.com", L"azurewebsites.net", L"blogspot.com",
        L"cloudfront.net", L"co.at", L"co.hu", L"co.id", L"co.il", L"co.in",
        L"co.jp", L"co.ke", L"co.kr", L"co.nz", L"co.th", L"co.tz", L"co.uk",
        L"co.za", L"com.ar", L"com.au", L"com.bd", L"com.br", L"com.cl",
        L"com.cn", L"com.co", L"com.ec", L"com.eg", L"com.es", L"com.fr",
        L"com.gr", L"com.hk", L"com.lk", L"com.mx", L"com.my", L"com.ng",
        L"com.pe", L"com.ph", L"com.pk", L"com.pl", L"com.pt", L"com.ro",
        L"com.ru", L"com.sa", L"com.sg", L"com.tr", L"com.tw", L"com.ua",
        L"com.ve", L"com.vn", L"edu.au", L"edu.cn", L"eu.org", L"firebaseapp.com",
        L"gc.ca", L"github.io", L"gitlab.io", L"go.jp", L"gov.au", L"gov.ca",
        L"gov.cn", L"gov.in", L"gov.uk", L"herokuapp.com", L"ltd.uk", L"me.uk",
        L"myshopify.com", L"ne.jp", L"ne.kr", L"net.au", L"net.br", L"net.cn",
        L"net.in", L"net.nz", L"net.uk", L"netlify.app", L"or.at", L"or.jp",
        L"or.kr", L"org.au", L"org.br", L"org.cn", L"org.in", L"org.nz",
        L"org.uk", L"org.za", L"pages.dev", L"plc.uk", L"r2.dev", L"s3.amazonaws.com",
        L"vercel.app", L"web.app", L"wordpress.com", L"workers.dev"
    };
    return std::binary_search(std::begin(kSuffixes), std::end(kSuffixes), suffix,
        [](std::wstring_view a, std::wstring_view b) {
            size_t n = (std::min)(a.size(), b.size());
            for (size_t i = 0; i < n; ++i) {
                wchar_t ca = AsciiLower(a[i]), cb = AsciiLower(b[i]);
                if (ca != cb) return ca < cb;
            }
            return a.size() < b.size();
        });
}

// Zero-allocation registrable domain span (e.g. a.b.bbc.co.uk -> bbc.co.uk).
inline std::wstring_view RegistrableDomainSpan(std::wstring_view host) noexcept {
    host = StripTrailingDots(host);
    if (host.empty()) return {};
    if (IsIpv4Literal(host) || IsIpv6Literal(host) || IsObfuscatedIpLiteral(host)) return host;
    auto d1 = host.rfind(L'.');
    if (d1 == std::wstring_view::npos || d1 == 0) return host;
    auto d2 = host.rfind(L'.', d1 - 1);
    if (d2 == std::wstring_view::npos) return host;
    auto last2 = host.substr(d2 + 1);
    if (IsMultiLabelPublicSuffix(last2)) {
        if (d2 == 0) return host;
        auto d3 = host.rfind(L'.', d2 - 1);
        return d3 == std::wstring_view::npos ? host : host.substr(d3 + 1);
    }
    return last2;
}

inline bool HostMatchesDomain(std::wstring_view host, std::wstring_view domain) noexcept {
    host = StripTrailingDots(host);
    domain = StripTrailingDots(domain);
    if (host.empty() || domain.empty()) return false;
    if (AsciiEqualIgnoreCase(host, domain)) return true;
    if (host.size() <= domain.size() + 1) return false;
    if (host[host.size() - domain.size() - 1] != L'.') return false;
    return AsciiEndsWithIgnoreCase(host, domain);
}

inline bool IsSameSiteHost(std::wstring_view a, std::wstring_view b) noexcept {
    a = StripLeadingWww(StripTrailingDots(a));
    b = StripLeadingWww(StripTrailingDots(b));
    if (a.empty() || b.empty()) return false;
    if (AsciiEqualIgnoreCase(a, b)) return true;
    if (IsIpv4Literal(a) || IsIpv6Literal(a) || IsIpv4Literal(b) || IsIpv6Literal(b)) return false;
    auto ra = RegistrableDomainSpan(a);
    auto rb = RegistrableDomainSpan(b);
    return ra.find(L'.') != std::wstring_view::npos && AsciiEqualIgnoreCase(ra, rb);
}

// RFC 3492 Punycode decoder for a single "xn--" label (without the "xn--" prefix).
inline bool DecodePunycodeLabel(std::wstring_view input, std::vector<uint32_t>& outCodePoints) {
    outCodePoints.clear();
    constexpr uint32_t base = 36, tmin = 1, tmax = 26, skew = 38, damp = 700, initialBias = 72, initialN = 128;
    auto adapt = [](uint32_t delta, uint32_t numPoints, bool firstTime) -> uint32_t {
        delta = firstTime ? delta / damp : delta >> 1;
        delta += delta / numPoints;
        uint32_t k = 0;
        while (delta > ((base - tmin) * tmax) / 2) {
            delta /= (base - tmin);
            k += base;
        }
        return k + (((base - tmin + 1) * delta) / (delta + skew));
    };
    auto decodeDigit = [](wchar_t cp) -> uint32_t {
        if (cp >= L'a' && cp <= L'z') return static_cast<uint32_t>(cp - L'a');
        if (cp >= L'A' && cp <= L'Z') return static_cast<uint32_t>(cp - L'A');
        if (cp >= L'0' && cp <= L'9') return static_cast<uint32_t>(cp - L'0' + 26);
        return base;
    };

    size_t delim = input.rfind(L'-');
    size_t basicEnd = (delim == std::wstring_view::npos) ? 0 : delim;
    for (size_t i = 0; i < basicEnd; ++i) {
        if (input[i] >= 0x80) return false;
        outCodePoints.push_back(static_cast<uint32_t>(AsciiLower(input[i])));
    }

    uint32_t n = initialN;
    uint32_t i = 0;
    uint32_t bias = initialBias;
    size_t pos = (delim == std::wstring_view::npos) ? 0 : delim + 1;
    while (pos < input.size()) {
        uint32_t oldi = i;
        uint32_t w = 1;
        for (uint32_t k = base;; k += base) {
            if (pos >= input.size()) return false;
            uint32_t digit = decodeDigit(input[pos++]);
            if (digit >= base) return false;
            if (digit > (UINT32_MAX - i) / w) return false;
            i += digit * w;
            uint32_t t = (k <= bias) ? tmin : (k >= bias + tmax ? tmax : k - bias);
            if (digit < t) break;
            if (w > UINT32_MAX / (base - t)) return false;
            w *= (base - t);
        }
        uint32_t outLen = static_cast<uint32_t>(outCodePoints.size() + 1);
        bias = adapt(i - oldi, outLen, oldi == 0);
        if (i / outLen > UINT32_MAX - n) return false;
        n += i / outLen;
        i %= outLen;
        if (n > 0x10FFFF || (n >= 0xD800 && n <= 0xDFFF)) return false;
        outCodePoints.insert(outCodePoints.begin() + static_cast<ptrdiff_t>(i), n);
        ++i;
    }
    return true;
}

inline void DecodeUtf16ToCodePoints(std::wstring_view s, std::vector<uint32_t>& out) {
    out.clear();
    for (size_t i = 0; i < s.size(); ++i) {
        uint32_t c = static_cast<uint16_t>(s[i]);
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.size()) {
            uint32_t lo = static_cast<uint16_t>(s[i + 1]);
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                out.push_back(0x10000 + (((c - 0xD800) << 10) | (lo - 0xDC00)));
                ++i;
                continue;
            }
        }
        out.push_back(c);
    }
}

enum class ScriptMask : uint32_t {
    None = 0,
    Latin = 1u << 0,
    Cyrillic = 1u << 1,
    Greek = 1u << 2,
    Armenian = 1u << 3,
    Hebrew = 1u << 4,
    Arabic = 1u << 5,
    Cherokee = 1u << 6,
    OtherNonAscii = 1u << 7
};

inline uint32_t ClassifyCodePointScript(uint32_t cp) noexcept {
    if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z')) return static_cast<uint32_t>(ScriptMask::Latin);
    if ((cp >= 0x00C0 && cp <= 0x024F) || (cp >= 0x1E00 && cp <= 0x1EFF)) return static_cast<uint32_t>(ScriptMask::Latin);
    if (cp >= 0x0400 && cp <= 0x052F) return static_cast<uint32_t>(ScriptMask::Cyrillic);
    if (cp >= 0x0370 && cp <= 0x03FF) return static_cast<uint32_t>(ScriptMask::Greek);
    if (cp >= 0x0530 && cp <= 0x058F) return static_cast<uint32_t>(ScriptMask::Armenian);
    if (cp >= 0x0590 && cp <= 0x05FF) return static_cast<uint32_t>(ScriptMask::Hebrew);
    if (cp >= 0x0600 && cp <= 0x06FF) return static_cast<uint32_t>(ScriptMask::Arabic);
    if (cp >= 0x13A0 && cp <= 0x13FF) return static_cast<uint32_t>(ScriptMask::Cherokee);
    if (cp >= 0x0080) return static_cast<uint32_t>(ScriptMask::OtherNonAscii);
    return 0;
}

inline bool IsZeroWidthOrBidiControl(uint32_t cp) noexcept {
    return cp == 0x200B || cp == 0x200C || cp == 0x200D || cp == 0x200E || cp == 0x200F ||
           cp == 0xFEFF || (cp >= 0x202A && cp <= 0x202E) || (cp >= 0x2066 && cp <= 0x2069);
}

// Maps common Cyrillic, Greek, Cherokee, and Latin confusables to ASCII skeleton characters.
inline char ConfusableToAscii(uint32_t cp) noexcept {
    if (cp >= 'A' && cp <= 'Z') return static_cast<char>(cp + 32);
    if (cp < 0x80) return static_cast<char>(cp);
    switch (cp) {
    // Cyrillic lowercase/uppercase lookalikes
    case 0x0430: case 0x0410: return 'a'; // а А
    case 0x0432: case 0x0412: return 'b'; // в В
    case 0x0441: case 0x0421: return 'c'; // с С
    case 0x0435: case 0x0415: case 0x0451: return 'e'; // е Е ё
    case 0x043D: case 0x041D: return 'h'; // н Н
    case 0x0456: case 0x0406: case 0x04CF: return 'i'; // і І ӏ
    case 0x0458: case 0x0408: return 'j'; // ј Ј
    case 0x043A: case 0x041A: return 'k'; // к К
    case 0x043C: case 0x041C: return 'm'; // м М
    case 0x043E: case 0x041E: return 'o'; // о О
    case 0x0440: case 0x0420: return 'p'; // р Р
    case 0x0455: case 0x0405: return 's'; // ѕ Ѕ
    case 0x0442: case 0x0422: return 't'; // т Т
    case 0x0443: case 0x0423: return 'y'; // у У
    case 0x0445: case 0x0425: return 'x'; // х Х
    case 0x0450: case 0x0454: return 'e';
    case 0x04BB: return 'h';
    case 0x04C0: return 'l';
    case 0x0501: return 'd';
    case 0x051B: return 'q';
    case 0x051D: return 'w';
    // Greek lookalikes
    case 0x03B1: case 0x0391: return 'a'; // α Α
    case 0x03B2: case 0x0392: return 'b'; // β Β
    case 0x03B5: case 0x0395: return 'e'; // ε Ε
    case 0x03B7: case 0x0397: return 'h'; // η Η
    case 0x03B9: case 0x0399: return 'i'; // ι Ι
    case 0x03BA: case 0x039A: return 'k'; // κ Κ
    case 0x03BC: case 0x039C: return 'm'; // μ Μ
    case 0x03BD: case 0x039D: return 'n'; // ν Ν
    case 0x03BF: case 0x039F: return 'o'; // ο Ο
    case 0x03C1: case 0x03A1: return 'p'; // ρ Ρ
    case 0x03C4: case 0x03A4: return 't'; // τ Τ
    case 0x03C5: case 0x03A5: return 'u'; // υ Υ
    case 0x03C7: case 0x03A7: return 'x'; // χ Χ
    case 0x0396: return 'z';
    // Latin lookalikes (dotless i, fullwidth, etc.)
    case 0x0131: return 'i';
    case 0x0261: return 'g';
    case 0x0585: return 'o'; // Armenian o
    case 0x0570: return 'h'; // Armenian h
    case 0x0578: return 'n'; // Armenian n
    case 0x057D: return 'u';
    case 0x0561: return 'a';
    case 0x0581: return 'g';
    case 0x0582: return 'u';
    default:
        if (cp >= 0xFF01 && cp <= 0xFF5E) return static_cast<char>(std::tolower(static_cast<int>(cp - 0xFEE0)));
        return '\0';
    }
}

inline std::string FoldLeetspeak(std::string_view asciiLower) {
    std::string out;
    out.reserve(asciiLower.size());
    for (size_t i = 0; i < asciiLower.size(); ++i) {
        char c = asciiLower[i];
        if (c == 'r' && i + 1 < asciiLower.size() && asciiLower[i + 1] == 'n') {
            out.push_back('m');
            ++i;
        } else if (c == 'v' && i + 1 < asciiLower.size() && asciiLower[i + 1] == 'v') {
            out.push_back('w');
            ++i;
        } else if (c == 'c' && i + 1 < asciiLower.size() && asciiLower[i + 1] == 'l') {
            out.push_back('d');
            ++i;
        } else {
            switch (c) {
            case '0': out.push_back('o'); break;
            case '1': out.push_back('l'); break;
            case '3': out.push_back('e'); break;
            case '4': out.push_back('a'); break;
            case '5': out.push_back('s'); break;
            case '7': out.push_back('t'); break;
            default: out.push_back(c); break;
            }
        }
    }
    return out;
}

inline std::string NormalizeSkeletonForBrand(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == 'i' || c == '1' || c == '|') out.push_back('l');
        else if (c == '0') out.push_back('o');
        else if (c == '3') out.push_back('e');
        else if (c == '4') out.push_back('a');
        else if (c == '5') out.push_back('s');
        else if (c == '7') out.push_back('t');
        else out.push_back(c);
    }
    return out;
}

inline constexpr const char* kProtectedBrands[] = {
    "paypal", "google", "microsoft", "apple", "amazon", "facebook",
    "instagram", "netflix", "github", "chase", "bankofamerica",
    "wellsfargo", "citibank", "coinbase", "binance", "steam",
    "discord", "dropbox", "linkedin", "adobe", "outlook", "icloud",
    "office365", "stripe", "shopify", "whatsapp", "telegram",
    "twitter", "yahoo", "proton"
};

inline bool IsProtectedBrandExact(std::string_view label) noexcept {
    for (const char* b : kProtectedBrands) {
        if (label == b) return true;
    }
    return false;
}

inline bool MatchesProtectedBrandSkeleton(std::string_view rawLabel, std::string& matchedBrand) {
    std::string folded = FoldLeetspeak(rawLabel);
    std::string normRaw = NormalizeSkeletonForBrand(rawLabel);
    std::string normFold = NormalizeSkeletonForBrand(folded);
    for (const char* b : kProtectedBrands) {
        std::string_view brand(b);
        if (rawLabel == brand) return false; // exact authentic spelling
        std::string normBrand = NormalizeSkeletonForBrand(brand);
        if (folded == brand || normRaw == normBrand || normFold == normBrand) {
            matchedBrand.assign(brand);
            return true;
        }
    }
    return false;
}

inline bool ContainsPhishingKeyword(std::wstring_view text) noexcept {
    static constexpr const wchar_t* kKeywords[] = {
        L"login", L"signin", L"sign-in", L"log-in", L"verify", L"verification",
        L"secure", L"account", L"update", L"billing", L"password", L"passwd",
        L"wallet", L"webscr", L"credential", L"oauth", L"2fa", L"mfa", L"otp",
        L"confirm", L"unlock", L"reset", L"suspend", L"alert", L"bank", L"checkout"
    };
    for (const wchar_t* kw : kKeywords) {
        std::wstring_view k(kw);
        if (text.size() < k.size()) continue;
        for (size_t i = 0; i + k.size() <= text.size(); ++i) {
            if (AsciiEqualIgnoreCase(text.substr(i, k.size()), k)) return true;
        }
    }
    return false;
}

inline bool ContainsDangerousExtension(std::wstring_view path) noexcept {
    auto q = path.find(L'?');
    if (q != std::wstring_view::npos) path = path.substr(0, q);
    static constexpr const wchar_t* kExts[] = {
        L".exe", L".msi", L".bat", L".cmd", L".scr", L".ps1", L".vbs", L".hta", L".apk", L".jar"
    };
    for (const wchar_t* ext : kExts) {
        if (AsciiEndsWithIgnoreCase(path, ext)) return true;
    }
    return false;
}

inline std::vector<std::wstring_view> SplitLabels(std::wstring_view host) {
    std::vector<std::wstring_view> out;
    size_t pos = 0;
    while (pos <= host.size()) {
        auto dot = host.find(L'.', pos);
        auto part = host.substr(pos, dot == std::wstring_view::npos ? host.size() - pos : dot - pos);
        if (!part.empty()) out.push_back(part);
        if (dot == std::wstring_view::npos) break;
        pos = dot + 1;
    }
    return out;
}

inline std::wstring_view PrimaryLabel(std::wstring_view registrableDomain) noexcept {
    auto dot = registrableDomain.find(L'.');
    return dot == std::wstring_view::npos ? registrableDomain : registrableDomain.substr(0, dot);
}

inline bool IsTrackingParamKey(std::wstring_view key) noexcept {
    static constexpr const wchar_t* kExact[] = {
        L"fbclid", L"fb_action_ids", L"fb_action_types", L"fb_source", L"fb_ref",
        L"igshid", L"igsh",
        L"gclid", L"gclsrc", L"dclid", L"gbraid", L"wbraid", L"srsltid", L"gad_source",
        L"msclkid",
        L"ttclid", L"tt_medium", L"tt_content",
        L"twclid", L"yclid", L"rdt_cid", L"epik", L"li_fat_id", L"sccid", L"s_kwcid",
        L"mkt_tok", L"oly_anon_id", L"oly_enc_id", L"vero_id", L"wickedid",
        L"ref_src", L"ref_url", L"_openstat", L"s_cid", L"zanpid", L"ndclid",
        L"ck_subscriber_id", L"rb_clickid", L"guce_referrer", L"guce_referrer_sig",
        L"_bta_tid", L"_bta_c",
        L"trk_contact", L"trk_msg", L"trk_module", L"trk_sid",
        L"pk_campaign", L"pk_kwd", L"pk_source", L"pk_medium", L"pk_content"
    };
    for (const wchar_t* k : kExact) {
        if (AsciiEqualIgnoreCase(key, k)) return true;
    }
    static constexpr const wchar_t* kPrefixes[] = {
        L"utm_", L"mc_", L"_hs", L"mtm_", L"hsa_"
    };
    for (const wchar_t* p : kPrefixes) {
        if (AsciiStartsWithIgnoreCase(key, p)) return true;
    }
    return false;
}

} // namespace shield_detail

enum class ThreatKind {
    None = 0,
    KnownMalicious,
    PunycodeHomograph,
    LookalikeBrand,
    AuthorityConfusion,
    SubdomainSpoof,
    IpCredentialHarvest,
    SuspiciousDataUri,
    DangerousScheme
};

enum class ThreatSeverity {
    None = 0,
    Low,
    Warning,
    High
};

struct ThreatCheckResult {
    bool isThreat = false;
    ThreatKind kind = ThreatKind::None;
    ThreatSeverity severity = ThreatSeverity::None;
    std::wstring reason;
    std::wstring matchedIndicator;
};

class Shield {
public:
    Shield() {
        static constexpr const wchar_t* kDomains[] = {
            // Ad networks, exchanges & SSPs
            L"doubleclick.net", L"googlesyndication.com", L"googleadservices.com",
            L"adservice.google.com", L"pagead2.googlesyndication.com",
            L"adnxs.com", L"adsrvr.org", L"advertising.com", L"rubiconproject.com",
            L"pubmatic.com", L"openx.net", L"casalemedia.com", L"criteo.com",
            L"criteo.net", L"taboola.com", L"outbrain.com", L"mgid.com",
            L"revcontent.com", L"amazon-adsystem.com", L"media.net",
            L"moatads.com", L"admob.com", L"unityads.unity3d.com",
            L"bidswitch.net", L"indexww.com", L"smartadserver.com",
            L"sovrn.com", L"lijit.com", L"triplelift.com", L"sharethrough.com",
            L"teads.tv", L"yieldmo.com", L"zedo.com", L"popads.net", L"popcash.net",
            L"propellerads.com", L"adsterra.com", L"exoclick.com", L"juicyads.com",
            L"adcolony.com", L"applovin.com", L"chartboost.com", L"vungle.com",
            L"ironsrc.com", L"inmobi.com", L"tapjoy.com", L"fyber.com",
            L"smaato.net", L"mopub.com", L"flurry.com", L"adtech.de",
            L"adtechus.com", L"advertising.apple.com", L"iadsdk.apple.com",
            L"ads.pubmatic.com", L"ib.adnxs.com", L"secure.adnxs.com",
            L"prebid.org", L"adition.com", L"adkernel.com", L"admantx.com",
            L"admixer.net", L"adotmob.com", L"adriver.ru", L"adscale.de",
            L"adskeeper.com", L"adtrue.com", L"advangelists.com", L"adverticum.net",
            L"adzerk.net", L"afp.ai", L"an.yandex.ru", L"bidvertiser.com",
            L"chitika.net", L"clicksor.com", L"conversantmedia.com", L"dianomi.com",
            L"districtm.io", L"emxdgt.com", L"epom.com", L"erol.com",
            L"exponential.com", L"fastclick.net", L"hilltopads.com", L"improvedigital.com",
            L"infowarsads.com", L"infolinks.com", L"intentiq.com", L"kiosked.com",
            L"liveintent.com", L"loopme.me", L"madvertise.com", L"mgid.net",
            L"mobfox.com", L"monetate.net", L"nobid.io", L"onclasrv.com",
            L"outbrainimg.com", L"pgamssp.com", L"propellerclick.com", L"quantcast.com",
            L"r1.ace.advertising.com", L"richaudience.com", L"rtbhouse.com",
            L"rubiconproject.net", L"seedtag.com", L"serving-sys.net", L"sitescout.com",
            L"skimlinks.com", L"sonobi.net", L"spotx.tv", L"springserve.net",
            L"tribalfusion.com", L"turn.com", L"undertone.net", L"valueclick.com",
            L"verticalscope.com", L"vidoomy.com", L"yabidos.com", L"yieldlab.net",
            L"yieldmanager.com", L"zemanta.com", L"trafficjunky.net", L"trafficfactory.biz",
            L"clickadu.com", L"adcash.com", L"bidvertiser.net", L"popunder.net",

            // Trackers, analytics beacons & session replay
            L"google-analytics.com", L"analytics.google.com", L"googletagmanager.com",
            L"connect.facebook.net", L"pixel.facebook.com", L"an.facebook.com",
            L"analytics.tiktok.com", L"ads.tiktok.com", L"business-api.tiktok.com",
            L"tr.snapchat.com", L"sc-static.net", L"ads-twitter.com",
            L"analytics.twitter.com", L"bat.bing.com", L"clarity.ms",
            L"hotjar.com", L"mouseflow.com", L"fullstory.com", L"logrocket.io",
            L"mixpanel.com", L"amplitude.com", L"segment.io", L"segment.com",
            L"heapanalytics.com", L"branch.io", L"appsflyer.com", L"adjust.com",
            L"scorecardresearch.com", L"quantserve.com", L"quantcount.com",
            L"chartbeat.com", L"chartbeat.net", L"parsely.com", L"omtrdc.net",
            L"demdex.net", L"krxd.net", L"bluekai.com", L"rlcdn.com",
            L"liveramp.com", L"tapad.com", L"agkn.com", L"exelator.com",
            L"mathtag.com", L"mediamath.com", L"adform.net", L"flashtalking.com",
            L"serving-sys.com", L"eyeota.net", L"bidr.io", L"imrworldwide.com",
            L"newrelic.com", L"nr-data.net", L"bugsnag.com", L"sentry.io",
            L"braze.com", L"onesignal.com", L"intercom.io", L"kissmetrics.com",
            L"crazyegg.com", L"luckyorange.com", L"inspectlet.com", L"optinmonster.com",
            L"sumo.com", L"bounceexchange.com", L"bouncex.net", L"adroll.com",
            L"steelhousemedia.com", L"perfectaudience.com", L"skimresources.com",
            L"viglink.com", L"narrative.io", L"lotame.com", L"crwdcntrl.net",
            L"pippio.com", L"adsafeprotected.com", L"doubleverify.com",
            L"integralads.com", L"innovid.com", L"spotxchange.com", L"springserve.com",
            L"stickyadstv.com", L"gumgum.com", L"nativo.com", L"33across.com",
            L"contextweb.com", L"pulsepoint.com", L"rhythmone.com", L"tremorhub.com",
            L"sonobi.com", L"undertone.com", L"verve.com", L"kargo.com",
            L"connatix.com", L"primis.tech", L"aniview.com", L"playwire.com",
            L"ezoic.net", L"mediavine.com", L"adthrive.com", L"cafemedia.com",
            L"freestar.com", L"snigelweb.com", L"nitropay.com", L"buysellads.com",
            L"carbonads.net", L"syndication.twitter.com", L"events.reddit.com",
            L"alb.reddit.com", L"ads.linkedin.com", L"px.ads.linkedin.com",
            L"ct.pinterest.com", L"log.pinterest.com", L"ads.yahoo.com",
            L"analytics.yahoo.com", L"gemini.yahoo.com", L"beap.gemini.yahoo.com",
            L"smetrics.cnn.com", L"tags.tiqcdn.com", L"cdn.segment.com",
            L"mc.yandex.ru", L"statcounter.com", L"histats.com", L"clicky.com",
            L"getclicky.com", L"woopra.com", L"piwik.pro", L"matomo.cloud",
            L"plausible.io", L"pendo.io", L"walkme.com", L"smartlook.com",
            L"sessioncam.com", L"quantummetric.com", L"glassboxdigital.io",
            L"decibelinsight.net", L"contentsquare.net", L"heap.io", L"mparticle.com",
            L"tealiumiq.com", L"ensighten.com", L"commandersact.com", L"eulerian.net",
            L"at-o.net", L"atinternet.com", L"xiti.com", L"webtrekk.net", L"etracker.de",
            L"c.bing.com", L"browser.events.data.microsoft.com",
            L"vortex.data.microsoft.com", L"settings-win.data.microsoft.com",
            L"telemetry.mozilla.org", L"incoming.telemetry.mozilla.org",
            L"metrics.icloud.com", L"metrics.mzstatic.com", L"events.mzstatic.com",
            L"analytics.edgekey.net", L"app-measurement.com", L"firebase-settings.crashlytics.com",
            L"firebaselogging.googleapis.com", L"crashlytics.com", L"rollbar.com",
            L"datadoghq.com", L"browser-intake-datadoghq.com", L"dynatrace.com",
            L"bam.nr-data.net", L"js-agent.newrelic.com", L"rum-static.pingdom.net",
            L"speedcurve.com", L"raygun.io", L"loggly.com", L"sumologic.com",
            L"trackjs.com", L"airbrake.io", L"kochava.com", L"singular.net",
            L"tenjin.io", L"attributionapp.com", L"leanplum.com", L"clevertap.com",
            L"moengage.com", L"iterable.com", L"klaviyo.com", L"hubspot.com",
            L"hs-analytics.net", L"hs-scripts.com", L"hsadspixel.net", L"hsforms.net",
            L"marketo.net", L"mktoresp.com", L"munchkin.marketo.net", L"pardot.com",
            L"eloqua.com", L"bkrtx.com", L"dotomi.com", L"evidon.com",
            L"owneriq.net", L"rfihub.com", L"simpli.fi", L"stackpathdns.com",
            L"stat.media", L"t.co", L"tagmanager.google.com", L"tid.al",
            L"tracking-protection.cdn.mozilla.net", L"trustarc.com", L"tynt.com",
            L"userzoom.com", L"visualwebsiteoptimizer.com", L"vwo.com",
            L"optimizely.com", L"cdn.optimizely.com", L"abtasty.com", L"kameleoon.io",

            // Data brokers, DMPs, sync pixels & attribution
            L"acxiom.com", L"addthis.com", L"addthisedge.com", L"sharethis.com",
            L"adadvisor.net", L"adsymptotic.com", L"aggregateknowledge.com",
            L"amgdgt.com", L"atdmt.com", L"audienceiq.com", L"betrad.com",
            L"bizo.com", L"bluecava.com", L"brilig.com", L"casalemedia.net",
            L"chango.com", L"cognitiv.ai", L"company-target.com", L"connexity.net",
            L"coremetrics.com", L"crosspixel.net", L"cxl.com", L"demandbase.com",
            L"dlqm.net", L"drawbridge.com", L"drift.com", L"dsp.io",
            L"everesttech.net", L"extend.tv", L"eyeviewads.com", L"f5.ad",
            L"fwmrm.net", L"globalsign.net", L"grapeshot.co.uk", L"id5-sync.com",
            L"idio.co", L"imonomy.com", L"ipredictive.com", L"ispot.tv",
            L"js.adsrvr.org", L"leadsrx.com", L"liadm.com", L"linksynergy.com",
            L"ljtrck.com", L"m6r.eu", L"marchex.com", L"maxpointinteractive.com",
            L"mookie1.com", L"mxpnl.com", L"navegg.com", L"nextroll.com",
            L"nielsen.com", L"openxenterprise.com", L"oracleinfinity.io",
            L"peer39.com", L"perimeterx.net", L"pg.ad", L"postrelease.com",
            L"pro-market.net", L"pub.network", L"pwidget.com", L"q1media.com",
            L"reson8.com", L"retargetly.com", L"rkdms.com", L"sailthru.com",
            L"samba.tv", L"semasio.net", L"sitescout.net", L"smartclip.net",
            L"sociomantic.com", L"sportradarserving.com", L"spotim.market",
            L"stackadapt.com", L"steelhouse.com", L"swrve.com", L"tailtarget.com",
            L"tidaltv.com", L"truste.com", L"uidapi.com", L"unrulymedia.com",
            L"w55c.net", L"weborama.fr", L"xplosion.de", L"yahoo.net",

            // Fingerprinting & cross-site identity scripts
            L"fpjs.io", L"fingerprintjs.com", L"api.fpjs.io", L"openfpcdn.io",
            L"iovation.com", L"mpsnare.iesnare.com", L"threatmetrix.com",
            L"h.online-metrix.net", L"siftscience.com", L"sift.com",
            L"perimeterx.com", L"datadome.co", L"deviceinfo.org", L"augur.io",
            L"bluecava.net", L"crossdevice.io", L"exactag.com", L"fingerprint.com",
            L"fpnpmcdn.net", L"fraudmetrix.cn", L"maxmind.com", L"seon.io",
            L"shield.com", L"trustev.com", L"whiteops.com", L"humansecurity.com",

            // Cryptominers
            L"coinhive.com", L"coin-hive.com", L"cnhv.co", L"authedmine.com",
            L"cryptoloot.pro", L"crypto-loot.com", L"jsecoin.com", L"minero.cc",
            L"webminepool.com", L"webminerpool.com", L"coinimp.com", L"deepminer.com",
            L"miner.pr0gramm.com", L"ppoi.org", L"projectpoi.com", L"minexmr.com",
            L"monerominer.rocks", L"xmrpool.eu", L"supportxmr.com", L"coinerra.com",
            L"cryptonoter.com", L"hashunited.com", L"hostingcloud.racing",
            L"minemytraffic.com", L"papoto.com", L"reasedoper.pw", L"static-cnt.bid",
            L"ad-miner.com", L"browsermine.com", L"webmine.cz",

            // Aggressive popunder / redirector / hijack domains
            L"acscdn.com", L"a-ads.com", L"admaven.com", L"adreactor.com",
            L"adrunnr.com", L"adsco.re", L"adshostnet.com", L"adtng.com",
            L"bebi.com", L"bongacams.com", L"clicktripz.com", L"dtscout.com",
            L"exosrv.com", L"go.oclasrv.com", L"mobpush.com", L"onclickmax.com",
            L"onclickmega.com", L"onclickperformance.com", L"onclickrev.com",
            L"outbrain.org", L"popmyads.com", L"pushame.com", L"pushcrew.com",
            L"pushwoosh.com", L"revjet.com", L"shorte.st", L"trafficstars.com",
            L"traffichaus.com", L"tsyndicate.com", L"wpncdn.com", L"zero-click.net"
        };
        blockedDomains_.reserve(sizeof(kDomains) / sizeof(kDomains[0]) + 64);
        for (const wchar_t* d : kDomains) {
            blockedDomains_.emplace(shield_detail::ToAsciiLower(d));
        }

        // Known phishing / malware test domains (100% local, zero telemetry)
        static constexpr const wchar_t* kKnownThreatDomains[] = {
            L"malware.testing.google.test",
            L"testsafebrowsing.appspot.com",
            L"ianfette.org",
            L"phishing.testcategory.com",
            L"malware.testcategory.com",
            L"malware.wicar.org",
            L"malicious.example.test",
            L"phishing.example.test"
        };
        threatDomains_.reserve(32);
        for (const wchar_t* d : kKnownThreatDomains) {
            threatDomains_.emplace(shield_detail::ToAsciiLower(d));
        }
    }

    size_t builtInRuleCount() const noexcept { return blockedDomains_.size(); }

    size_t customRuleCount() const {
        std::shared_lock lock(mtx_);
        return customRules_.size();
    }

    size_t ruleCount() const {
        std::shared_lock lock(mtx_);
        return blockedDomains_.size() + customBlockCount_;
    }

    // Add one Adblock/EasyList or hosts-file rule.
    // Supports:
    //   ||domain.com^
    //   @@||domain.com^
    //   ||domain.com^$domain=a.com|~b.com,third-party
    //   @@||domain.com^$domain=a.com
    //   0.0.0.0 ad.example.com / 127.0.0.1 ad.example.com / ad.example.com
    static constexpr size_t kMaxCustomRules = 150000;

    bool addCustomRule(std::wstring_view rawLine) {
        Rule rule;
        if (!parseRuleLine(rawLine, rule)) return false;
        std::unique_lock lock(mtx_);
        if (customRules_.size() >= kMaxCustomRules) return false;
        insertRuleLocked(std::move(rule));
        return true;
    }

    size_t loadCustomRules(std::wstring_view text) {
        std::vector<Rule> parsed;
        size_t pos = 0;
        while (pos < text.size() && parsed.size() < kMaxCustomRules) {
            size_t nl = text.find(L'\n', pos);
            auto line = text.substr(pos, nl == std::wstring_view::npos ? text.size() - pos : nl - pos);
            pos = nl == std::wstring_view::npos ? text.size() : nl + 1;
            Rule r;
            if (parseRuleLine(line, r)) parsed.push_back(std::move(r));
        }
        std::unique_lock lock(mtx_);
        size_t added = 0;
        for (auto& r : parsed) {
            if (customRules_.size() >= kMaxCustomRules) break;
            insertRuleLocked(std::move(r));
            ++added;
        }
        return added;
    }

    size_t loadCustomRules(std::string_view utf8Text) {
        return loadCustomRules(Utf8ToWide(utf8Text));
    }

    // Loads user/EasyList domain rules from %LOCALAPPDATA%\Search\filters.txt (or custom path).
    size_t loadCustomRulesFile(const std::filesystem::path& path) {
        std::string txt;
        if (!ReadFileAll(path, txt) || txt.empty()) return 0;
        return loadCustomRules(std::string_view(txt));
    }

    void clearCustomRules() {
        std::unique_lock lock(mtx_);
        customRules_.clear();
        customBlockByDomain_.clear();
        customAllowByDomain_.clear();
        customBlockCount_ = 0;
    }

    void addThreatDomain(std::wstring_view domain) {
        auto clean = shield_detail::StripLeadingWww(shield_detail::StripTrailingDots(shield_detail::TrimView(domain)));
        if (clean.empty()) return;
        std::unique_lock lock(mtx_);
        threatDomains_.emplace(shield_detail::ToAsciiLower(clean));
    }

    size_t loadThreatListFile(const std::filesystem::path& path) {
        std::string txt;
        if (!ReadFileAll(path, txt) || txt.empty()) return 0;
        std::wstring wide = Utf8ToWide(txt);
        std::vector<std::wstring> hosts;
        size_t pos = 0;
        while (pos < wide.size()) {
            size_t nl = wide.find(L'\n', pos);
            auto line = shield_detail::TrimView(wide.substr(pos, nl == std::wstring_view::npos ? wide.size() - pos : nl - pos));
            pos = nl == std::wstring_view::npos ? wide.size() : nl + 1;
            if (line.empty() || line.front() == L'#' || line.front() == L'!') continue;
            auto clean = shield_detail::HostSpanOfUrl(line);
            if (!clean.empty()) hosts.push_back(shield_detail::ToAsciiLower(clean));
        }
        std::unique_lock lock(mtx_);
        for (auto& h : hosts) threatDomains_.emplace(std::move(h));
        return hosts.size();
    }

    // Zero-allocation hot-path blocker for WebView2 WebResourceRequested.
    bool shouldBlock(std::wstring_view requestUrl, std::wstring_view pageHost) const {
        auto reqHost = shield_detail::HostSpanOfUrl(requestUrl);
        if (reqHost.empty()) return false;
        auto normPage = shield_detail::HostSpanOfUrl(pageHost);
        const bool hasPage = !normPage.empty();
        const bool thirdParty = hasPage ? !shield_detail::IsSameSiteHost(reqHost, normPage) : true;

        std::shared_lock lock(mtx_);
        const bool hasCustom = !customRules_.empty();
        if (hasCustom && !customAllowByDomain_.empty()) {
            if (matchesCustomSetLocked(reqHost, normPage, thirdParty, /*allowlist=*/true)) {
                return false;
            }
        }
        if (hasCustom && !customBlockByDomain_.empty()) {
            if (matchesCustomSetLocked(reqHost, normPage, thirdParty, /*allowlist=*/false)) {
                return true;
            }
        }

        // Built-in list never blocks first-party requests
        if (hasPage && !thirdParty) return false;

        // Walk domain suffixes against built-in set using transparent hash (zero allocation)
        std::wstring_view cur = reqHost;
        while (!cur.empty()) {
            if (blockedDomains_.find(cur) != blockedDomains_.end()) return true;
            auto dot = cur.find(L'.');
            if (dot == std::wstring_view::npos) break;
            cur.remove_prefix(dot + 1);
        }
        return false;
    }

    // Classifies whether a request URL is third-party relative to the page URL/host.
    // Returns false for same registrable domain, internal schemes, or missing hosts.
    static bool isThirdPartyRequest(std::wstring_view reqUrl, std::wstring_view pageUrl) noexcept {
        auto reqScheme = shield_detail::SchemeOfUrl(reqUrl);
        if (!reqScheme.empty()) {
            if (shield_detail::AsciiEqualIgnoreCase(reqScheme, L"about") ||
                shield_detail::AsciiEqualIgnoreCase(reqScheme, L"data") ||
                shield_detail::AsciiEqualIgnoreCase(reqScheme, L"blob") ||
                shield_detail::AsciiEqualIgnoreCase(reqScheme, L"search") ||
                shield_detail::AsciiEqualIgnoreCase(reqScheme, L"javascript")) {
                return false;
            }
        }
        auto reqHost = shield_detail::HostSpanOfUrl(reqUrl);
        auto pageHost = shield_detail::HostSpanOfUrl(pageUrl);
        if (reqHost.empty() || pageHost.empty()) return false;
        return !shield_detail::IsSameSiteHost(reqHost, pageHost);
    }

    // Convenience helper for WebView2 WebResourceRequested Cookie-header stripping.
    bool shouldStripThirdPartyCookies(std::wstring_view reqUrl, std::wstring_view pageUrl, bool blockAllThirdParty) const {
        if (!isThirdPartyRequest(reqUrl, pageUrl)) return false;
        if (blockAllThirdParty) return true;
        return shouldBlock(reqUrl, pageUrl);
    }

    // Local phishing / malicious-site URL check (100% offline, zero network leak).
    ThreatCheckResult checkUrl(std::wstring_view url) const {
        ThreatCheckResult res = checkUrlHeuristics(url);
        if (res.isThreat) return res;

        auto reqHost = shield_detail::HostSpanOfUrl(url);
        if (!reqHost.empty()) {
            std::shared_lock lock(mtx_);
            std::wstring_view cur = reqHost;
            while (!cur.empty()) {
                if (threatDomains_.find(cur) != threatDomains_.end()) {
                    res.isThreat = true;
                    res.kind = ThreatKind::KnownMalicious;
                    res.severity = ThreatSeverity::High;
                    res.matchedIndicator.assign(cur);
                    res.reason = L"Site matches the local phishing/malware blocklist (" + res.matchedIndicator + L").";
                    return res;
                }
                auto dot = cur.find(L'.');
                if (dot == std::wstring_view::npos) break;
                cur.remove_prefix(dot + 1);
            }
        }
        return res;
    }

    static ThreatCheckResult checkUrlHeuristics(std::wstring_view url) {
        ThreatCheckResult res;
        url = shield_detail::TrimView(url);
        if (url.empty()) return res;

        auto scheme = shield_detail::SchemeOfUrl(url);

        // 1. Suspicious script/executable data: or vbscript: URIs
        if (shield_detail::AsciiEqualIgnoreCase(scheme, L"vbscript")) {
            res.isThreat = true;
            res.kind = ThreatKind::DangerousScheme;
            res.severity = ThreatSeverity::High;
            res.matchedIndicator = L"vbscript:";
            res.reason = L"Blocked dangerous script navigation scheme (vbscript:).";
            return res;
        }
        if (shield_detail::AsciiEqualIgnoreCase(scheme, L"data")) {
            auto comma = url.find(L',');
            auto meta = url.substr(5, comma == std::wstring_view::npos ? url.size() - 5 : comma - 5);
            auto semi = meta.find(L';');
            auto mime = shield_detail::TrimView(semi == std::wstring_view::npos ? meta : meta.substr(0, semi));
            bool dangerousMime =
                shield_detail::AsciiEqualIgnoreCase(mime, L"text/html") ||
                shield_detail::AsciiEqualIgnoreCase(mime, L"application/xhtml+xml") ||
                shield_detail::AsciiEqualIgnoreCase(mime, L"text/javascript") ||
                shield_detail::AsciiEqualIgnoreCase(mime, L"application/javascript") ||
                shield_detail::AsciiEqualIgnoreCase(mime, L"image/svg+xml") ||
                shield_detail::AsciiEqualIgnoreCase(mime, L"application/octet-stream") ||
                shield_detail::AsciiEqualIgnoreCase(mime, L"application/x-msdownload") ||
                shield_detail::AsciiEqualIgnoreCase(mime, L"application/x-executable") ||
                shield_detail::AsciiEqualIgnoreCase(mime, L"application/vnd.microsoft.portable-executable") ||
                shield_detail::AsciiEqualIgnoreCase(mime, L"application/x-msdos-program");
            if (dangerousMime) {
                res.isThreat = true;
                res.kind = ThreatKind::SuspiciousDataUri;
                res.severity = ThreatSeverity::High;
                res.matchedIndicator.assign(mime);
                res.reason = L"Suspicious executable or script data URI (" + res.matchedIndicator + L").";
                return res;
            }
            return res;
        }

        // Only inspect authority/host heuristics for http/https (skip internal search://, file://, about:)
        if (!shield_detail::AsciiEqualIgnoreCase(scheme, L"http") &&
            !shield_detail::AsciiEqualIgnoreCase(scheme, L"https")) {
            return res;
        }

        // 2. '@' URL authority confusion (e.g. https://google.com@evil.com/login)
        auto auth = shield_detail::AuthorityOfUrl(url);
        auto at = auth.rfind(L'@');
        if (at != std::wstring_view::npos) {
            auto userInfo = auth.substr(0, at);
            auto realHost = shield_detail::HostSpanOfUrl(url);
            bool looksSpoofed = userInfo.find(L'.') != std::wstring_view::npos ||
                                shield_detail::ContainsPhishingKeyword(userInfo);
            if (!looksSpoofed) {
                std::string uiLower = WideToUtf8(shield_detail::ToAsciiLower(userInfo));
                for (const char* b : shield_detail::kProtectedBrands) {
                    if (uiLower.find(b) != std::string::npos) { looksSpoofed = true; break; }
                }
            }
            res.isThreat = true;
            res.kind = ThreatKind::AuthorityConfusion;
            res.severity = looksSpoofed ? ThreatSeverity::High : ThreatSeverity::Warning;
            res.matchedIndicator.assign(realHost.empty() ? userInfo : realHost);
            res.reason = L"URL uses '@' authority syntax to obscure the real destination (" + res.matchedIndicator + L").";
            return res;
        }

        auto host = shield_detail::HostSpanOfUrl(url);
        if (host.empty()) return res;

        // 3. IP-literal credential harvesting (exclude loopback and private RFC1918 LAN)
        auto pathQuery = shield_detail::PathAndQueryOfUrl(url);
        const bool isIp = shield_detail::IsIpv4Literal(host) || shield_detail::IsObfuscatedIpLiteral(host) ||
                          shield_detail::IsIpv6Literal(host);
        if (isIp && !shield_detail::IsPrivateOrLoopbackIp(host)) {
            if (shield_detail::ContainsPhishingKeyword(pathQuery) ||
                shield_detail::ContainsDangerousExtension(pathQuery)) {
                res.isThreat = true;
                res.kind = ThreatKind::IpCredentialHarvest;
                res.severity = ThreatSeverity::High;
                res.matchedIndicator.assign(host);
                res.reason = L"Direct IP address URL requests sensitive credentials or executable content (" + res.matchedIndicator + L").";
                return res;
            }
        }

        // 4. Punycode / IDN homograph & mixed-script spoofing
        auto labels = shield_detail::SplitLabels(host);
        std::vector<uint32_t> cps;
        for (auto label : labels) {
            uint32_t scriptMask = 0;
            bool hasNonAscii = false;
            bool hasInvisible = false;
            bool isPunycode = shield_detail::AsciiStartsWithIgnoreCase(label, L"xn--");

            if (isPunycode) {
                if (!shield_detail::DecodePunycodeLabel(label.substr(4), cps)) {
                    res.isThreat = true;
                    res.kind = ThreatKind::PunycodeHomograph;
                    res.severity = ThreatSeverity::Warning;
                    res.matchedIndicator.assign(label);
                    res.reason = L"Malformed internationalized domain name (punycode): " + res.matchedIndicator + L".";
                    return res;
                }
                hasNonAscii = true;
            } else {
                shield_detail::DecodeUtf16ToCodePoints(label, cps);
            }

            std::string skeleton;
            skeleton.reserve(cps.size());
            bool hasConfusableNonAscii = false;
            for (uint32_t cp : cps) {
                if (shield_detail::IsZeroWidthOrBidiControl(cp)) hasInvisible = true;
                if (cp >= 0x80) hasNonAscii = true;
                scriptMask |= shield_detail::ClassifyCodePointScript(cp);
                char mapped = shield_detail::ConfusableToAscii(cp);
                if (mapped != '\0') {
                    skeleton.push_back(mapped);
                    if (cp >= 0x80) hasConfusableNonAscii = true;
                } else if (cp < 0x80) {
                    skeleton.push_back(static_cast<char>(cp));
                }
            }

            if (hasInvisible) {
                res.isThreat = true;
                res.kind = ThreatKind::PunycodeHomograph;
                res.severity = ThreatSeverity::High;
                res.matchedIndicator.assign(label);
                res.reason = L"Domain contains invisible or bidirectional control characters (" + res.matchedIndicator + L").";
                return res;
            }

            if (hasNonAscii) {
                // Mixed Latin + Cyrillic/Greek/Armenian/Cherokee inside a single label is a classic homograph attack.
                const bool latin = (scriptMask & static_cast<uint32_t>(shield_detail::ScriptMask::Latin)) != 0;
                const bool cyr = (scriptMask & static_cast<uint32_t>(shield_detail::ScriptMask::Cyrillic)) != 0;
                const bool grk = (scriptMask & static_cast<uint32_t>(shield_detail::ScriptMask::Greek)) != 0;
                const bool arm = (scriptMask & static_cast<uint32_t>(shield_detail::ScriptMask::Armenian)) != 0;
                const bool chr = (scriptMask & static_cast<uint32_t>(shield_detail::ScriptMask::Cherokee)) != 0;
                if (latin && (cyr || grk || arm || chr)) {
                    res.isThreat = true;
                    res.kind = ThreatKind::PunycodeHomograph;
                    res.severity = ThreatSeverity::High;
                    res.matchedIndicator.assign(label);
                    res.reason = L"Domain mixes Latin and lookalike scripts (possible IDN homograph spoof): " + res.matchedIndicator + L".";
                    return res;
                }
                // Pure non-ASCII label (e.g. Cyrillic xn--80ak6aa92e.com -> "аррӏе.com") matching a protected brand!
                if (hasConfusableNonAscii) {
                    if (shield_detail::IsProtectedBrandExact(skeleton)) {
                        res.isThreat = true;
                        res.kind = ThreatKind::PunycodeHomograph;
                        res.severity = ThreatSeverity::High;
                        res.matchedIndicator.assign(label);
                        res.reason = L"Internationalized domain impersonates brand '" + Utf8ToWide(skeleton) + L"'.";
                        return res;
                    }
                    std::string brand;
                    if (shield_detail::MatchesProtectedBrandSkeleton(skeleton, brand)) {
                        res.isThreat = true;
                        res.kind = ThreatKind::PunycodeHomograph;
                        res.severity = ThreatSeverity::High;
                        res.matchedIndicator.assign(label);
                        res.reason = L"Internationalized domain closely imitates '" + Utf8ToWide(brand) + L"'.";
                        return res;
                    }
                }
            }
        }

        // 5. Leetspeak / brand-lookalike check on the registrable domain's primary label
        auto regDomain = shield_detail::RegistrableDomainSpan(host);
        auto primary = shield_detail::PrimaryLabel(regDomain);
        if (!primary.empty()) {
            std::string primAscii;
            primAscii.reserve(primary.size());
            bool allAscii = true;
            for (wchar_t c : primary) {
                if (c < 0x80) primAscii.push_back(static_cast<char>(shield_detail::AsciiLower(c)));
                else { allAscii = false; break; }
            }
            if (allAscii) {
                std::string matchedBrand;
                if (shield_detail::MatchesProtectedBrandSkeleton(primAscii, matchedBrand)) {
                    res.isThreat = true;
                    res.kind = ThreatKind::LookalikeBrand;
                    res.severity = ThreatSeverity::High;
                    res.matchedIndicator.assign(regDomain);
                    res.reason = L"Domain looks like a spoofed version of '" + Utf8ToWide(matchedBrand) + L"' (" + res.matchedIndicator + L").";
                    return res;
                }
                // Hyphenated brand + urgency/credential keyword (e.g. paypal-verify.xyz)
                if (!shield_detail::IsProtectedBrandExact(primAscii) &&
                    primAscii.find('-') != std::string::npos &&
                    shield_detail::ContainsPhishingKeyword(primary)) {
                    for (const char* b : shield_detail::kProtectedBrands) {
                        std::string_view bv(b);
                        if (primAscii.find(bv) != std::string::npos) {
                            res.isThreat = true;
                            res.kind = ThreatKind::LookalikeBrand;
                            res.severity = ThreatSeverity::Warning;
                            res.matchedIndicator.assign(regDomain);
                            res.reason = L"Domain combines brand '" + Utf8ToWide(bv) + L"' with sign-in/verification wording.";
                            return res;
                        }
                    }
                }
            }
        }

        // 6. Excessive subdomain spoofing (e.g. paypal.com.evil.xyz or login.microsoft.com.phish.net)
        if (host.size() > regDomain.size() + 1) {
            auto subPart = host.substr(0, host.size() - regDomain.size() - 1);
            auto subLabels = shield_detail::SplitLabels(subPart);
            std::string regPrimUtf8 = WideToUtf8(shield_detail::ToAsciiLower(primary));
            if (!shield_detail::IsProtectedBrandExact(regPrimUtf8)) {
                for (size_t i = 0; i < subLabels.size(); ++i) {
                    std::wstring lowLbl = shield_detail::ToAsciiLower(subLabels[i]);
                    std::string lblUtf8 = WideToUtf8(lowLbl);
                    if (shield_detail::IsProtectedBrandExact(lblUtf8)) {
                        // Brand followed by a TLD-like token (e.g. paypal.com.evil.xyz) or deep subdomain chain
                        bool followedByTld = (i + 1 < subLabels.size()) &&
                            (shield_detail::AsciiEqualIgnoreCase(subLabels[i + 1], L"com") ||
                             shield_detail::AsciiEqualIgnoreCase(subLabels[i + 1], L"net") ||
                             shield_detail::AsciiEqualIgnoreCase(subLabels[i + 1], L"org") ||
                             shield_detail::AsciiEqualIgnoreCase(subLabels[i + 1], L"co") ||
                             shield_detail::AsciiEqualIgnoreCase(subLabels[i + 1], L"io") ||
                             shield_detail::AsciiEqualIgnoreCase(subLabels[i + 1], L"gov") ||
                             shield_detail::AsciiEqualIgnoreCase(subLabels[i + 1], L"bank"));
                        if (followedByTld || labels.size() >= 5 || shield_detail::ContainsPhishingKeyword(subPart)) {
                            res.isThreat = true;
                            res.kind = ThreatKind::SubdomainSpoof;
                            res.severity = ThreatSeverity::High;
                            res.matchedIndicator.assign(host);
                            res.reason = L"Subdomain impersonates '" + lowLbl + L"' while hosted on '" + std::wstring(regDomain) + L"'.";
                            return res;
                        }
                    }
                }
            }
        }

        return res;
    }

    // Strip known click-tracking query params (privacy.clickIDs) with zero extra allocs if clean.
    static std::wstring stripClickIds(const std::wstring& url) {
        auto q = url.find(L'?');
        if (q == std::wstring::npos) return url;
        auto hash = url.find(L'#', q);
        std::wstring_view query(url.data() + q + 1,
            (hash == std::wstring::npos ? url.size() : hash) - (q + 1));

        // Fast pass: check whether any parameter needs stripping before allocating
        bool anyStrip = false;
        size_t pos = 0;
        while (pos <= query.size()) {
            auto amp = query.find(L'&', pos);
            auto pair = query.substr(pos, amp == std::wstring_view::npos ? query.size() - pos : amp - pos);
            if (!pair.empty()) {
                auto eq = pair.find(L'=');
                auto key = pair.substr(0, eq);
                if (shield_detail::IsTrackingParamKey(key)) { anyStrip = true; break; }
            }
            if (amp == std::wstring_view::npos) break;
            pos = amp + 1;
        }
        if (!anyStrip) return url;

        std::wstring out;
        out.reserve(url.size());
        out.append(url, 0, q);
        std::wstring kept;
        kept.reserve(query.size());
        pos = 0;
        while (pos <= query.size()) {
            auto amp = query.find(L'&', pos);
            auto pair = query.substr(pos, amp == std::wstring_view::npos ? query.size() - pos : amp - pos);
            if (!pair.empty()) {
                auto eq = pair.find(L'=');
                auto key = pair.substr(0, eq);
                if (!shield_detail::IsTrackingParamKey(key)) {
                    if (!kept.empty()) kept.push_back(L'&');
                    kept.append(pair);
                }
            }
            if (amp == std::wstring_view::npos) break;
            pos = amp + 1;
        }
        if (!kept.empty()) {
            out.push_back(L'?');
            out += kept;
        }
        if (hash != std::wstring::npos) out.append(url, hash, url.size() - hash);
        return out;
    }

private:
    enum class ThirdPartyMode : uint8_t { Any = 0, ThirdPartyOnly = 1, FirstPartyOnly = 2 };

    struct Rule {
        bool isException = false;
        std::wstring domain;
        ThirdPartyMode thirdPartyMode = ThirdPartyMode::Any;
        std::vector<std::wstring> includeDomains;
        std::vector<std::wstring> excludeDomains;
    };

    mutable std::shared_mutex mtx_;
    std::unordered_set<std::wstring, shield_detail::TransparentLowerHash, shield_detail::TransparentLowerEqual> blockedDomains_;
    std::unordered_set<std::wstring, shield_detail::TransparentLowerHash, shield_detail::TransparentLowerEqual> threatDomains_;
    std::vector<Rule> customRules_;
    std::unordered_multimap<std::wstring, size_t, shield_detail::TransparentLowerHash, shield_detail::TransparentLowerEqual> customBlockByDomain_;
    std::unordered_multimap<std::wstring, size_t, shield_detail::TransparentLowerHash, shield_detail::TransparentLowerEqual> customAllowByDomain_;
    size_t customBlockCount_ = 0;

    void insertRuleLocked(Rule rule) {
        size_t idx = customRules_.size();
        if (rule.isException) {
            customAllowByDomain_.emplace(rule.domain, idx);
        } else {
            customBlockByDomain_.emplace(rule.domain, idx);
            ++customBlockCount_;
        }
        customRules_.push_back(std::move(rule));
    }

    bool matchesCustomSetLocked(std::wstring_view reqHost, std::wstring_view pageHost, bool thirdParty, bool allowlist) const {
        const auto& index = allowlist ? customAllowByDomain_ : customBlockByDomain_;
        std::wstring_view cur = reqHost;
        while (!cur.empty()) {
            auto [begin, end] = index.equal_range(cur);
            for (auto it = begin; it != end; ++it) {
                const Rule& r = customRules_[it->second];
                if (ruleMatchesContext(r, pageHost, thirdParty)) return true;
            }
            auto dot = cur.find(L'.');
            if (dot == std::wstring_view::npos) break;
            cur.remove_prefix(dot + 1);
        }
        return false;
    }

    static bool ruleMatchesContext(const Rule& r, std::wstring_view pageHost, bool thirdParty) noexcept {
        if (r.thirdPartyMode == ThirdPartyMode::ThirdPartyOnly && !thirdParty) return false;
        if (r.thirdPartyMode == ThirdPartyMode::FirstPartyOnly && thirdParty) return false;
        if (!r.includeDomains.empty()) {
            if (pageHost.empty()) return false;
            bool ok = false;
            for (const auto& inc : r.includeDomains) {
                if (shield_detail::HostMatchesDomain(pageHost, inc)) { ok = true; break; }
            }
            if (!ok) return false;
        }
        if (!r.excludeDomains.empty() && !pageHost.empty()) {
            for (const auto& exc : r.excludeDomains) {
                if (shield_detail::HostMatchesDomain(pageHost, exc)) return false;
            }
        }
        return true;
    }

    static bool parseRuleLine(std::wstring_view rawLine, Rule& out) {
        out = Rule{};
        auto line = shield_detail::TrimView(rawLine);
        if (line.empty()) return false;
        if (line.front() == L'!' || line.front() == L'#' || line.front() == L'[') return false;
        // Skip cosmetic/element-hiding rules
        if (line.find(L"##") != std::wstring_view::npos || line.find(L"#@#") != std::wstring_view::npos) return false;

        if (line.starts_with(L"@@")) {
            out.isException = true;
            line.remove_prefix(2);
        }

        // Split options after '$'
        std::wstring_view opts;
        auto dollar = line.find(L'$');
        if (dollar != std::wstring_view::npos) {
            opts = line.substr(dollar + 1);
            line = line.substr(0, dollar);
        }

        // Hosts file format: "0.0.0.0 domain.com" or "127.0.0.1 domain.com"
        if (!out.isException && opts.empty() && !line.starts_with(L"||")) {
            auto sp = line.find_first_of(L" \t");
            if (sp != std::wstring_view::npos) {
                auto first = line.substr(0, sp);
                if (first == L"0.0.0.0" || first == L"127.0.0.1" || first == L"::") {
                    line = shield_detail::TrimView(line.substr(sp + 1));
                    // Drop inline trailing comment
                    auto hash = line.find(L'#');
                    if (hash != std::wstring_view::npos) line = shield_detail::TrimView(line.substr(0, hash));
                } else {
                    return false;
                }
            }
        }

        // Adblock domain anchor "||domain.com^"
        if (line.starts_with(L"||")) line.remove_prefix(2);
        // Strip leading scheme if present
        if (auto sch = line.find(L"://"); sch != std::wstring_view::npos) line.remove_prefix(sch + 3);
        // Only domain-level rules are indexed in this hot-path engine
        auto end = line.find_first_of(L"^/?#*");
        if (end != std::wstring_view::npos) {
            wchar_t stop = line[end];
            if (stop == L'*') return false;
            line = line.substr(0, end);
        }
        line = shield_detail::StripLeadingWww(shield_detail::StripTrailingDots(shield_detail::TrimView(line)));
        if (line.empty() || line.find(L'.') == std::wstring_view::npos) return false;
        for (wchar_t c : line) {
            if (!shield_detail::IsAsciiAlnum(c) && c != L'.' && c != L'-' && c != L'_') return false;
        }
        out.domain = shield_detail::ToAsciiLower(line);

        // Parse modifiers
        if (!opts.empty()) {
            size_t pos = 0;
            while (pos <= opts.size()) {
                auto comma = opts.find(L',', pos);
                auto tok = shield_detail::TrimView(opts.substr(pos, comma == std::wstring_view::npos ? opts.size() - pos : comma - pos));
                if (shield_detail::AsciiEqualIgnoreCase(tok, L"third-party") || shield_detail::AsciiEqualIgnoreCase(tok, L"3p")) {
                    out.thirdPartyMode = ThirdPartyMode::ThirdPartyOnly;
                } else if (shield_detail::AsciiEqualIgnoreCase(tok, L"~third-party") || shield_detail::AsciiEqualIgnoreCase(tok, L"~3p") ||
                           shield_detail::AsciiEqualIgnoreCase(tok, L"first-party") || shield_detail::AsciiEqualIgnoreCase(tok, L"1p")) {
                    out.thirdPartyMode = ThirdPartyMode::FirstPartyOnly;
                } else if (shield_detail::AsciiStartsWithIgnoreCase(tok, L"domain=")) {
                    auto list = tok.substr(7);
                    size_t dp = 0;
                    while (dp <= list.size()) {
                        auto pipe = list.find(L'|', dp);
                        auto d = shield_detail::TrimView(list.substr(dp, pipe == std::wstring_view::npos ? list.size() - dp : pipe - dp));
                        if (!d.empty()) {
                            if (d.front() == L'~') {
                                d.remove_prefix(1);
                                d = shield_detail::StripLeadingWww(shield_detail::StripTrailingDots(d));
                                if (!d.empty()) out.excludeDomains.push_back(shield_detail::ToAsciiLower(d));
                            } else {
                                d = shield_detail::StripLeadingWww(shield_detail::StripTrailingDots(d));
                                if (!d.empty()) out.includeDomains.push_back(shield_detail::ToAsciiLower(d));
                            }
                        }
                        if (pipe == std::wstring_view::npos) break;
                        dp = pipe + 1;
                    }
                }
                if (comma == std::wstring_view::npos) break;
                pos = comma + 1;
            }
        } else if (!out.isException) {
            // Default bare ||domain^ rule blocks third-party requests unless explicitly scoped.
            out.thirdPartyMode = ThirdPartyMode::ThirdPartyOnly;
        }
        return true;
    }
};

} // namespace search
