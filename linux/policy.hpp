#pragma once
#include "shared/privacy.hpp"
#include <algorithm>
#include <charconv>
#include <string>
#include <string_view>

namespace dynamic_browser {
using std::string_view;
inline bool ascii_alnum(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}
inline bool bad_text(string_view s) {
    return s.empty() || s.size() > 32768 ||
        std::any_of(s.begin(), s.end(), [](unsigned char c) { return c < 32 || c == 127 || c == '\\'; });
}
inline bool allow_navigation(string_view url) {
    if (url == "about:blank") return true;
    if (bad_text(url) || url.find(' ') != url.npos) return false;
    const bool tls = url.starts_with("https://");
    if (!tls && !url.starts_with("http://")) return false;
    auto rest = url.substr(tls ? 8 : 7);
    auto host = rest.substr(0, rest.find_first_of("/?#"));
    if (host.empty() || host.find_first_of("@%") != host.npos) return false;
    const auto colon = host.find(':', host.starts_with("[::1]") ? 5 : 0);
    if (colon != host.npos) {
        const auto port = host.substr(colon + 1);
        unsigned n = 0;
        auto [end, err] = std::from_chars(port.data(), port.data()+port.size(), n);
        if (err != std::errc{} || end != port.data()+port.size() || !n || n > 65535) return false;
        host = host.substr(0, colon);
    }
    if (host == "localhost" || host == "127.0.0.1" || host == "[::1]") return true;
    if (!tls || host.empty() || host.size() > 253 || host.front() == '.' || host.find("..") != host.npos) return false;
    // WebKit supplies canonical ASCII hosts. Reject ambiguous authorities before dispatch.
    return std::all_of(host.begin(),host.end(),[](unsigned char c){ return ascii_alnum(c) || c == '.' || c == '-'; });
}

inline std::string input_uri(string_view text) {
    if (bad_text(text)) return {};
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    if (text.empty() || url_contains_credentials(text)) return {};
    if (allow_navigation(text)) return std::string(text);
    const auto first = text.substr(0, text.find_first_of(" /?#"));
    if (first.empty() || first.find('@') != first.npos || text.find("://") != text.npos) return {};
    if (first.find('.') != first.npos || first == "localhost" || first.starts_with("localhost:")) {
        auto candidate = "https://" + std::string(text);
        if (allow_navigation(candidate)) return candidate;
        if (text.find(' ') == text.npos) return {};
    }
    if (first.find(':') != first.npos || text.find('@') != text.npos || sensitive_search(text)) return {};
    // Only a submitted search goes to the provider. Never send edits for completion.
    std::string dest = "https://www.google.com/search?q=";
    constexpr char hex[] = "0123456789ABCDEF";
    for (unsigned char c : text) {
        if (ascii_alnum(c) || c == '-' || c == '.' || c == '_' || c == '~') dest += c;
        else { dest += '%'; dest += hex[c >> 4]; dest += hex[c & 15]; }
    }
    return dest;
}
} // namespace dynamic_browser
