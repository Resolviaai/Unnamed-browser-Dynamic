#pragma once

#include <string>
#include <string_view>

// Convert a bounded host list to data-only WebKit content extension rules.
// No user-provided JSON, regular expressions, JavaScript or CSS is accepted.
namespace dynamic_browser {
inline constexpr int filter_input_limit = 4096;
inline constexpr int filter_host_limit = 64;

inline std::string blocking_rules(std::string_view input) {
    using std::string_view;
    if (input.empty() || input.size() > filter_input_limit) return {};
    std::string rules = "[";
    int count = 0;
    for (;;) {
        const auto comma = input.find(',');
        auto host = input.substr(0, comma);
        while (!host.empty() && host.front() == ' ') host.remove_prefix(1);
        while (!host.empty() && host.back() == ' ') host.remove_suffix(1);
        if (++count > filter_host_limit || host.empty() || host.size() > 253 ||
            host.find('.') == string_view::npos) return {};
        if (count > 1) rules += ',';
        rules += R"({"trigger":{"load-type":["third-party"],"url-filter":"^https?://)";
        int label = 0;
        bool dash = false;
        for (char c : host) {
            if (c == '.') {
                if (!label || dash) return {};
                label = 0;
                // Two backslashes in JSON correspond to one in the regular expression.
                rules += R"(\\.)";
                continue;
            }
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
            dash = c == '-';
            if ((dash && !label) || ++label > 63 ||
                !(dash || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) return {};
            rules += c;
        }
        if (!label || dash) return {};
        rules += R"([:/]"},"action":{"type":"block"}})";
        if (comma == string_view::npos) break;
        input.remove_prefix(comma + 1);
    }
    rules += ']';
    return rules;
}
} // namespace dynamic_browser
