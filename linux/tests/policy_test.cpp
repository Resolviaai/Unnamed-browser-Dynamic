#include "policy.hpp"
#include <initializer_list>
#include <iostream>
#include <string>
#include <string_view>

int main() {
    // Always exercise checks in optimized builds. Never log supplied URLs.
    using dynamic_browser::allow_navigation;
    using dynamic_browser::input_uri;
    using namespace std::literals;
    int checks = 0, failures = 0;
    auto check = [&](bool passed, const char* description) {
        ++checks;
        if (!passed) {
            ++failures;
            std::cerr << "Failure " << checks << " (" << description << ")\n";
        }
    };
    check(allow_navigation("about:blank"), "local blank tab");
    check(allow_navigation("https://example.com"), "HTTPS origin");
    check(allow_navigation("https://example.com:8443/path?x=1#test"), "HTTPS with query and anchor");
    check(allow_navigation("http://localhost:8080"), "explicit loopback HTTP");
    check(allow_navigation("http://127.0.0.1:8080/"), "numeric loopback");
    check(allow_navigation("http://[::1]:8080/"), "IPv6 loopback");
    check(allow_navigation("https://example.com/path?x=a%20b"), "escaped query");
    check(input_uri("  https://example.com/path  ") == "https://example.com/path",
          "trim outer spaces before navigation");
    check(input_uri("two words") == "https://www.google.com/search?q=two%20words",
          "search query encoding");
    check(input_uri("example.com/test") == "https://example.com/test", "HTTPS default");
    check(input_uri("a & b+c") == "https://www.google.com/search?q=a%20%26%20b%2Bc",
          "search delimiter escaping");
    check(input_uri(std::string(32769, 'a')).empty(), "bounded input size");
    check(input_uri("   ").empty(), "ignore empty search");

    for (const auto uri : {
        ""sv, "https://"sv, "example.com"sv, "//example.com"sv,
        " https://example.com"sv, "https://example.com\r\n"sv,
        "https://example.com\0/path"sv, "https://example.com/\tpath"sv,
        "http://example.com"sv, "http://localhost.example.com/"sv,
        "http://127.0.0.1.example.com"sv, "http://[::1].example.com/"sv,
        "https://example.com:0"sv, "https://example.com:65536"sv,
        "https://example.com:bad"sv, "https://example.com:"sv,
        "https://ex%40ample.com/"sv, "https://ex\\ample.com"sv,
        "https://example..com"sv, "https://.example.com"sv,
        "https://user@example.com/"sv, "https://user:sample@example.com/"sv,
        "file:///example"sv, "data:text/plain,example"sv, "javascript:void(0)"sv,
        "about:config"sv, "mailto:example@example.com"sv,
    }) {
        check(!allow_navigation(uri), "disallowed navigation");
    }
    // A blocked address or malformed URL must not leak into a search query.
    for (const auto input : {
        "https://user:sample@example.com/"sv, "https://example.com\0/path"sv,
        "https://example.com/\npath"sv, "javascript:void(0)"sv, "file:///example"sv,
        "user@example.com"sv, "http://example.com/"sv, "data:text/plain,example"sv,
    }) {
        check(input_uri(input).empty(), "reject unsafe address input");
    }
    std::cout << checks - failures << " of " << checks << " checks passed\n";
    return failures ? 1 : 0;
}
