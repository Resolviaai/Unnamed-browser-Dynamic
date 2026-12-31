#include "policy.hpp"
#include "blocking_rules.hpp"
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
        "https://user%3Asample%40example.com/"sv, "bearer example-token"sv,
        "access_token=example-value"sv, "password=example-value"sv,
    }) {
        check(input_uri(input).empty(), "reject unsafe address input");
    }
    check(dynamic_browser::url_contains_credentials("https://user%3Asample%40example.com/"),
          "encoded userinfo detected");
    check(dynamic_browser::sensitive_url("https://example.com/oauth2callback?code=abc"),
          "OAuth callback omitted from persistent stores");
    check(dynamic_browser::sensitive_url("https://example.com/?x=%253Faccess_token%253Dabc"),
          "double-encoded secret detected");
    check(dynamic_browser::sensitive_search("Bearer example-token"),
          "bearer token blocked from search");
    check(!dynamic_browser::sensitive_search("two words"),
          "ordinary search allowed");
    check(allow_navigation("https://example.com/oauth2callback?code=abc"),
          "OAuth callback navigation remains allowed in engine");
    check(input_uri("https://example.com/oauth2callback?code=abc") ==
              "https://example.com/oauth2callback?code=abc",
          "direct OAuth callback URL not redirected to search");
    using dynamic_browser::blocking_rules;
    check(blocking_rules("  Ads.Example.org ") ==
        R"([{"trigger":{"load-type":["third-party"],"url-filter":"^https?://ads\\.example\\.org[:/]"},"action":{"type":"block"}}])",
        "only match third-party HTTP(S) on the exact host");
    check(blocking_rules("a.test, b.test").find("},{") != std::string::npos,
          "compile multiple hosts");
    for (const auto invalid : {
        ""sv, "localhost"sv, "a.test,"sv, ",a.test"sv, "a..test"sv, "a.test."sv,
        "-a.test"sv, "a-.test"sv, ".a.test"sv, "a.test-"sv, "a.test/path"sv,
        "a.test:80"sv, "https://a.test"sv, "x@y.test"sv, "*.test"sv,
        "a.test\nb.test"sv, "a.test\0b.test"sv, "a.test\"}"sv, "a\\.test"sv,
    }) check(blocking_rules(invalid).empty(), "reject ambiguous or executable filter data");
    check(blocking_rules(std::string(64,'a')+".test").empty(), "bound DNS label");
    check(blocking_rules(std::string(4096,' ')+ "a.test").empty(), "bound source size");
    std::string hosts = "ads.test";
    for (int i = 1; i < dynamic_browser::filter_host_limit; ++i) hosts += ",ads.test";
    check(!blocking_rules(hosts).empty(), "accept maximum rule count");
    check(blocking_rules(hosts+",ads.test").empty(), "bound rule count");
    std::cout << checks - failures << " of " << checks << " checks passed\n";
    return failures ? 1 : 0;
}
