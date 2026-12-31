#pragma once

#include <cstddef>
#include <string_view>

// Storage and submission policy only. The engine still validates navigations.
namespace dynamic_browser {
namespace privacy_detail {
using std::string_view;
constexpr std::size_t limit = 32768;

inline int hex(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

// Inspect ASCII delimiters and parameter names, leaving the original navigation
// untouched. A second pass covers an escaped callback inside a redirect value.
template<class Predicate>
inline bool inspect(string_view input, Predicate predicate) noexcept {
    if (input.size() > limit) return true;
    if (input.find('%') == input.npos) return predicate(input);
    char decoded[limit];
    for (int pass = 0; pass < 2; ++pass) {
        std::size_t out = 0;
        bool escaped = false;
        for (std::size_t i = 0; i < input.size(); ++i) {
            char c = input[i];
            if (c == '%' && i + 2 < input.size()) {
                const int a = hex(input[i + 1]), b = hex(input[i + 2]);
                if (a >= 0 && b >= 0) {
                    c = static_cast<char>(a * 16 + b);
                    i += 2;
                    if (c == '%') escaped = true;
                }
            }
            decoded[out++] = c;
        }
        input = string_view(decoded, out);
        if (!escaped) break;
    }
    const bool result = predicate(input);
    volatile char* wipe = decoded;
    for (std::size_t i = 0; i < input.size(); ++i) wipe[i] = 0;
    return result;
}

inline bool same(string_view value, string_view lower) noexcept {
    if (value.size() != lower.size()) return false;
    for (std::size_t i = 0; i < value.size(); ++i) {
        char c = value[i];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
        if (c != lower[i]) return false;
    }
    return true;
}

inline bool userinfo(string_view text) noexcept {
    const auto start = text.find_first_not_of(" \t\r\n");
    if (start == text.npos) return false;
    text.remove_prefix(start);
    if (same(text.substr(0, 6), "https:")) text.remove_prefix(6);
    else if (same(text.substr(0, 5), "http:")) text.remove_prefix(5);
    else if (const auto scheme = text.find("://"); scheme != text.npos &&
             scheme < text.find_first_of(" /?#")) text.remove_prefix(scheme + 3);
    const auto host = text.find_first_not_of("/\\");
    if (host == text.npos) return false;
    text.remove_prefix(host);
    const auto authority = text.substr(0, text.find_first_of("/\\?#"));
    const auto at = authority.find('@');
    return at != authority.npos && (authority.find(' ') > at || authority.find(':') < at);
}

inline bool secret_name(string_view name) noexcept {
    constexpr string_view keys[] = {
        "code", "access_token", "id_token", "refresh_token", "token", "oauth_token",
        "oauth_verifier", "code_verifier", "client_secret", "assertion", "samlresponse",
        "samlrequest", "relaystate", "password", "passwd", "pwd", "passcode", "otp",
        "session", "session_id", "sessionid", "sid", "ticket", "reset_token", "auth",
        "authorization", "api_key", "apikey", "api-key", "signature", "sig",
        "x-amz-signature", "x-amz-credential", "x-amz-security-token", "x-goog-signature"
    };
    for (auto key : keys) if (same(name, key)) return true;
    return false;
}

inline bool has_secret(string_view text) noexcept {
    // Segment boundaries include fragment routers, form data and path parameters.
    constexpr string_view boundaries = "?#&;/= \t\r\n";
    while (!text.empty()) {
        const auto end = text.find_first_of(boundaries);
        const auto part = text.substr(0, end);
        if (end != text.npos && text[end] == '=' && secret_name(part)) return true;
        if (same(part, "callback") || same(part, "oauth_callback") || same(part, "signin-oidc") ||
            same(part, "oauth2callback") || same(part, "reset-password") ||
            same(part, "magic-link") || same(part, "password-reset")) return true;
        if (end == text.npos) break;
        text.remove_prefix(end + 1);
    }
    return false;
}
} // namespace privacy_detail

// Block userinfo before URL normalization can turn pasted credentials into a search.
inline bool url_contains_credentials(std::string_view text) noexcept {
    if (text.find_first_of("@%") == text.npos) return false;
    return privacy_detail::userinfo(text) ||
           privacy_detail::inspect(text, privacy_detail::userinfo);
}

// Omit these addresses from application-owned persistent stores. A callback can
// still complete in the engine without being recorded by the shell.
inline bool sensitive_url(std::string_view url) noexcept {
    if (url.size() > privacy_detail::limit || url.find('\0') != url.npos) return true;
    if (privacy_detail::userinfo(url)) return true;
    return privacy_detail::inspect(url, [](std::string_view text) noexcept {
        return privacy_detail::userinfo(text) || privacy_detail::has_secret(text);
    });
}

// Use only for input that would otherwise be forwarded to a search provider.
inline bool sensitive_search(std::string_view text) noexcept {
    return sensitive_url(text) || privacy_detail::same(text.substr(0, 7), "bearer ");
}
} // namespace dynamic_browser
