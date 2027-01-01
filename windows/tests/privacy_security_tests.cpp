// Unit & integration tests for search_shield.h, search_permissions.h, and search_vault.h.
// Also verifies clean coexistence with search_data.h under strict C++20 /W4.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include "../src/search_prefs.h"
#include "../src/search_data.h"
#include "../src/search_shield.h"
#include "../src/search_permissions.h"
#include "../src/search_vault.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;

static int g_passed = 0;
static int g_failed = 0;

static void Check(bool cond, const char* expr, int line) {
    if (cond) {
        ++g_passed;
    } else {
        ++g_failed;
        std::fprintf(stderr, "[FAIL] line %d: %s\n", line, expr);
    }
}
#define EXPECT(expr) Check((expr), #expr, __LINE__)

static fs::path MakeTempDir(const wchar_t* tag) {
    auto p = fs::temp_directory_path() / (std::wstring(L"search_privsec_test_") + tag + L"_" +
             std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p, ec);
    return p;
}

static void TestShield() {
    search::Shield shield;
    std::printf("Shield built-in rules: %zu\n", shield.builtInRuleCount());
    EXPECT(shield.builtInRuleCount() >= 300);
    EXPECT(shield.ruleCount() == shield.builtInRuleCount());

    // Curated categories: ads, trackers, fingerprinting, cryptominers, popunders
    EXPECT(shield.shouldBlock(L"https://doubleclick.net/pagead/ads.js", L"news.example.com"));
    EXPECT(shield.shouldBlock(L"https://sub.DOUBLECLICK.NET/ad", L"news.example.com")); // case-insensitive
    EXPECT(shield.shouldBlock(L"https://www.google-analytics.com/analytics.js", L"example.org"));
    EXPECT(shield.shouldBlock(L"https://fpjs.io/v3/script.js", L"bank.example.com"));
    EXPECT(shield.shouldBlock(L"https://coinhive.com/lib/coinhive.min.js", L"blog.example.com"));
    EXPECT(shield.shouldBlock(L"https://popads.net/pop.js", L"media.example.com"));

    // First-party never blocked by built-in list
    EXPECT(!shield.shouldBlock(L"https://doubleclick.net/api", L"doubleclick.net"));
    EXPECT(!shield.shouldBlock(L"https://cdn.doubleclick.net/app.js", L"www.doubleclick.net"));
    EXPECT(!shield.shouldBlock(L"https://example.com/app.js", L"example.com"));
    EXPECT(!shield.shouldBlock(L"https://static.example.co.uk/a.js", L"www.example.co.uk"));

    // Multi-label public suffix & IP separation
    EXPECT(search::Shield::isThirdPartyRequest(L"https://ads.b.co.uk/x", L"https://a.co.uk/page"));
    EXPECT(!search::Shield::isThirdPartyRequest(L"https://cdn.a.co.uk/x", L"https://www.a.co.uk/page"));
    EXPECT(search::Shield::isThirdPartyRequest(L"http://198.51.100.2/a", L"http://203.0.113.1/b"));
    EXPECT(!search::Shield::isThirdPartyRequest(L"about:blank", L"https://example.com"));
    EXPECT(!search::Shield::isThirdPartyRequest(L"data:image/png;base64,abc", L"https://example.com"));
    EXPECT(!search::Shield::isThirdPartyRequest(L"search://settings", L"https://example.com"));
    EXPECT(shield.shouldStripThirdPartyCookies(L"https://doubleclick.net/px", L"https://site.com", false));
    EXPECT(!shield.shouldStripThirdPartyCookies(L"https://cdn.other.com/img.png", L"https://site.com", false));
    EXPECT(shield.shouldStripThirdPartyCookies(L"https://cdn.other.com/img.png", L"https://site.com", true));
    EXPECT(!shield.shouldStripThirdPartyCookies(L"https://sub.site.com/api", L"https://www.site.com", true));

    // Custom Adblock / EasyList rules
    auto tmp = MakeTempDir(L"shield");
    auto rulesFile = tmp / L"filters.txt";
    {
        std::ofstream f(rulesFile, std::ios::binary);
        f << "! Comment line\n"
          << "[Adblock Plus 2.0]\n"
          << "||customtracker.test^\n"
          << "@@||doubleclick.net^$domain=allowads.example\n"
          << "||scoped.test^$domain=news.example|~free.news.example\n"
          << "||firstpartyblock.test^$first-party\n"
          << "0.0.0.0 hostsad.test\n"
          << "example.com##.cosmetic-ignored\n";
    }
    size_t loaded = shield.loadCustomRulesFile(rulesFile);
    EXPECT(loaded == 5);
    EXPECT(shield.customRuleCount() == 5);
    EXPECT(shield.ruleCount() == shield.builtInRuleCount() + 4); // 4 block + 1 exception

    EXPECT(shield.shouldBlock(L"https://sub.customtracker.test/t.js", L"site.example"));
    EXPECT(!shield.shouldBlock(L"https://doubleclick.net/ad.js", L"allowads.example"));
    EXPECT(shield.shouldBlock(L"https://doubleclick.net/ad.js", L"other.example"));
    EXPECT(shield.shouldBlock(L"https://scoped.test/x.js", L"news.example"));
    EXPECT(!shield.shouldBlock(L"https://scoped.test/x.js", L"free.news.example"));
    EXPECT(!shield.shouldBlock(L"https://scoped.test/x.js", L"sports.example"));
    EXPECT(shield.shouldBlock(L"https://firstpartyblock.test/beacon", L"firstpartyblock.test"));
    EXPECT(!shield.shouldBlock(L"https://firstpartyblock.test/beacon", L"other.test"));
    EXPECT(shield.shouldBlock(L"https://hostsad.test/ad", L"site.example"));

    // Clear custom rules
    shield.clearCustomRules();
    EXPECT(shield.customRuleCount() == 0);
    EXPECT(!shield.shouldBlock(L"https://customtracker.test/t.js", L"site.example"));

    // Local phishing / malicious-site checks
    EXPECT(shield.checkUrl(L"https://malware.testing.google.test/testing/malware/").isThreat);
    EXPECT(shield.checkUrl(L"https://testsafebrowsing.appspot.com/s/phishing.html").kind == search::ThreatKind::KnownMalicious);
    EXPECT(shield.checkUrl(L"https://ianfette.org/").isThreat);

    // Punycode & IDN homograph checks
    auto cyrApple = shield.checkUrl(L"https://xn--80ak6aa92e.com/"); // Cyrillic "аррӏе.com"
    EXPECT(cyrApple.isThreat && cyrApple.kind == search::ThreatKind::PunycodeHomograph);
    auto mixed = shield.checkUrl(L"https://p\u0430ypal.com/login"); // Cyrillic 'а' inside Latin paypal
    EXPECT(mixed.isThreat && mixed.kind == search::ThreatKind::PunycodeHomograph);
    auto legitIdn = shield.checkUrl(L"https://xn--mnchen-3ya.de/"); // münchen.de
    EXPECT(!legitIdn.isThreat);
    auto badPuny = shield.checkUrl(L"https://xn--%%%.com/");
    EXPECT(badPuny.isThreat && badPuny.kind == search::ThreatKind::PunycodeHomograph);

    // Lookalike brand & leetspeak
    EXPECT(shield.checkUrl(L"https://g00gle.com/signin").kind == search::ThreatKind::LookalikeBrand);
    EXPECT(shield.checkUrl(L"https://micros0ft.com/").kind == search::ThreatKind::LookalikeBrand);
    EXPECT(shield.checkUrl(L"https://paypa1.com/").kind == search::ThreatKind::LookalikeBrand);
    EXPECT(shield.checkUrl(L"https://arnazon.com/").kind == search::ThreatKind::LookalikeBrand);
    EXPECT(shield.checkUrl(L"https://paypal-verify.xyz/").kind == search::ThreatKind::LookalikeBrand);
    EXPECT(!shield.checkUrl(L"https://www.google.com/search?q=test").isThreat);
    EXPECT(!shield.checkUrl(L"https://www.google.co.uk/").isThreat);
    EXPECT(!shield.checkUrl(L"https://www.microsoft.com/en-us").isThreat);
    EXPECT(!shield.checkUrl(L"https://github.com/openai").isThreat);

    // Authority confusion & subdomain spoofing
    EXPECT(shield.checkUrl(L"https://google.com@evil.example/login").kind == search::ThreatKind::AuthorityConfusion);
    EXPECT(shield.checkUrl(L"https://paypal.com.evil.xyz/signin").kind == search::ThreatKind::SubdomainSpoof);
    EXPECT(shield.checkUrl(L"https://accounts.google.com.phish.net/").kind == search::ThreatKind::SubdomainSpoof);
    EXPECT(!shield.checkUrl(L"https://accounts.google.com/signin").isThreat);

    // IP credential harvest (public vs loopback/LAN)
    EXPECT(shield.checkUrl(L"http://203.0.113.10/login").kind == search::ThreatKind::IpCredentialHarvest);
    EXPECT(shield.checkUrl(L"http://0x7f000001/signin").kind == search::ThreatKind::IpCredentialHarvest);
    EXPECT(!shield.checkUrl(L"http://127.0.0.1:8080/login").isThreat);
    EXPECT(!shield.checkUrl(L"http://192.168.1.1/login").isThreat);
    EXPECT(!shield.checkUrl(L"http://203.0.113.10/about.html").isThreat);

    // Dangerous schemes & data URIs
    EXPECT(shield.checkUrl(L"data:text/html,<script>alert(1)</script>").kind == search::ThreatKind::SuspiciousDataUri);
    EXPECT(shield.checkUrl(L"data:image/svg+xml;base64,PHN2Zz4=").kind == search::ThreatKind::SuspiciousDataUri);
    EXPECT(shield.checkUrl(L"data:application/x-msdownload;base64,TVqQ").kind == search::ThreatKind::SuspiciousDataUri);
    EXPECT(shield.checkUrl(L"vbscript:msgbox(1)").kind == search::ThreatKind::DangerousScheme);
    EXPECT(!shield.checkUrl(L"data:image/png;base64,iVBORw0KGgo=").isThreat);
    EXPECT(!shield.checkUrl(L"data:text/plain,hello").isThreat);

    // Click ID stripping
    std::wstring dirty = L"https://example.com/item?id=42&fbclid=abc&UTM_SOURCE=news&gclid=1&msclkid=2&ttclid=3&igshid=4&mc_eid=5&_hsmi=6&keep=yes#sec";
    EXPECT(search::Shield::stripClickIds(dirty) == L"https://example.com/item?id=42&keep=yes#sec");
    std::wstring onlyBad = L"https://example.com/page?fbclid=xyz&utm_medium=email#top";
    EXPECT(search::Shield::stripClickIds(onlyBad) == L"https://example.com/page#top");
    std::wstring clean = L"https://example.com/page?id=7&sort=asc";
    EXPECT(search::Shield::stripClickIds(clean) == clean);

    // Hot-path perf sanity (100,000 checks)
    auto t0 = std::chrono::steady_clock::now();
    size_t blocked = 0;
    for (int i = 0; i < 50000; ++i) {
        blocked += shield.shouldBlock(L"https://pagead2.googlesyndication.com/pagead/js/adsbygoogle.js", L"news.example.com") ? 1 : 0;
        blocked += shield.shouldBlock(L"https://cdn.example.net/static/app.bundle.js", L"news.example.com") ? 1 : 0;
    }
    auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    EXPECT(blocked == 50000);
    std::printf("Shield 100k lookups: %lld us (%.1f ns/call)\n", (long long)us, (us * 1000.0) / 100000.0);

    std::error_code ec;
    fs::remove_all(tmp, ec);
}

static void TestPermissions() {
    search::PermissionStore store;
    EXPECT(store.get(L"https://www.Example.COM:8443/app", search::PermissionKind::Camera) == search::PermissionDecision::Ask);
    EXPECT(store.get(L"https://www.example.com:8443", search::PermissionKind::Camera, search::PermissionDecision::Deny) == search::PermissionDecision::Deny);

    store.set(L"https://www.Example.COM:8443/app", search::PermissionKind::Camera, search::PermissionDecision::Allow);
    store.set(L"https://example.com", search::PermissionKind::Notifications, search::PermissionDecision::Deny);
    store.set(L"https://example.com", search::PermissionKind::ThirdPartyCookies, search::PermissionDecision::Allow);
    store.set(L"https://example.com", search::PermissionKind::Shield, search::PermissionDecision::Deny);
    store.allowHttpForHost(L"http://intranet.local:8080/status", true);

    EXPECT(store.get(L"https://www.example.com:8443", search::PermissionKind::Camera) == search::PermissionDecision::Allow);
    EXPECT(store.get(L"https://example.com", search::PermissionKind::Notifications) == search::PermissionDecision::Deny);
    EXPECT(store.get(L"https://other.example.com", search::PermissionKind::Camera) == search::PermissionDecision::Ask); // exact host!
    EXPECT(store.isHttpAllowed(L"intranet.local"));
    EXPECT(!store.isHttpAllowed(L"other.local"));
    EXPECT(store.hostCount() == 2);
    EXPECT(store.ruleCount() == 4);
    EXPECT(store.listForHost(L"https://example.com:443").size() == 3);

    using search::perm_detail::NormalizeOrigin;
    using search::PermissionKind;
    using search::PermissionDecision;
    for (auto other : {L"https://example.com:8443", L"https://www.example.com",
                       L"http://www.example.com:8443", L"https://www.example.com.:8443",
                       L"https://www.example.com:8444", L"www.example.com:8443"}) {
        EXPECT(store.get(other, PermissionKind::Camera) == PermissionDecision::Ask);
    }
    EXPECT(store.get(L"HTTPS://example.com:443/path?x", PermissionKind::Notifications) == PermissionDecision::Deny);
    EXPECT(NormalizeOrigin(L"http://Example.com:080/") == L"http://example.com");
    EXPECT(NormalizeOrigin(L"https://[0:0:0:0:0:0:0:1]:8080/page") == L"https://[::1]:8080");
    EXPECT(NormalizeOrigin(L"Example.com:443", true) == L"https://example.com");
    for (auto bad : {L"file:///foo", L"data:text/html,hi", L"null", L"https://", L"https://a@b",
                     L"https://a\\b", L"https://a:0", L"https://a:65536", L"https://a:1x",
                     L"https://a:", L"https://[::1]xyz", L"https://[not-an-ip]", L"https://a b"}) {
        EXPECT(!store.set(bad, PermissionKind::Camera, PermissionDecision::Allow));
    }
    search::PermissionStore migrated;
    search::Json old;
    EXPECT(search::Json::parse(R"({"version":1,"sites":{"example.com":{"camera":"allow","notifications":"deny"}},"httpAllowed":["intranet.local"]})", old));
    EXPECT(migrated.fromJson(old));
    EXPECT(migrated.get(L"https://example.com", PermissionKind::Camera) == PermissionDecision::Ask);
    EXPECT(migrated.get(L"https://example.com", PermissionKind::Notifications) == PermissionDecision::Deny);
    EXPECT(migrated.isHttpAllowed(L"intranet.local"));
    EXPECT(migrated.toJson().getNum("version", 0) == 2);

    // WebView2 enum numeric mapping check
    EXPECT(search::PermissionKindFromWebView2Int(1) == search::PermissionKind::Microphone);
    EXPECT(search::PermissionKindFromWebView2Int(2) == search::PermissionKind::Camera);
    EXPECT(search::PermissionKindFromWebView2Int(3) == search::PermissionKind::Geolocation);
    EXPECT(search::PermissionKindFromWebView2Int(4) == search::PermissionKind::Notifications);
    EXPECT(search::PermissionKindFromWebView2Int(6) == search::PermissionKind::ClipboardRead);
    EXPECT(search::PermissionKindFromWebView2Int(9) == search::PermissionKind::Autoplay);
    EXPECT(search::PermissionKindFromWebView2Int(11) == search::PermissionKind::Midi);
    EXPECT(!search::PermissionKindFromWebView2Int(12).has_value());
    EXPECT(!search::PermissionKindFromWebView2Int(5).has_value());
    EXPECT(search::PermissionDecisionToWebView2StateInt(search::PermissionDecision::Ask) == 0);
    EXPECT(search::PermissionDecisionToWebView2StateInt(search::PermissionDecision::Allow) == 1);
    EXPECT(search::PermissionDecisionToWebView2StateInt(search::PermissionDecision::Deny) == 2);

    // Atomic save/load round-trip
    auto tmp = MakeTempDir(L"perms");
    auto file = tmp / L"permissions.json";
    EXPECT(store.save(file));

    search::PermissionStore loaded;
    EXPECT(loaded.load(file));
    EXPECT(loaded.get(L"https://www.example.com:8443", search::PermissionKind::Camera) == search::PermissionDecision::Allow);
    EXPECT(loaded.get(L"https://example.com", search::PermissionKind::Notifications) == search::PermissionDecision::Deny);
    EXPECT(loaded.get(L"https://example.com", search::PermissionKind::ThirdPartyCookies) == search::PermissionDecision::Allow);
    EXPECT(loaded.isHttpAllowed(L"intranet.local"));
    EXPECT(loaded.toJson().dump().find("camera") != std::string::npos);

    // Reset & remove
    EXPECT(loaded.reset(L"https://www.example.com:8443", search::PermissionKind::Camera));
    EXPECT(loaded.get(L"https://www.example.com:8443", search::PermissionKind::Camera) == search::PermissionDecision::Ask);
    EXPECT(loaded.removeHost(L"https://example.com"));
    EXPECT(loaded.hostCount() == 0);
    EXPECT(loaded.removeHost(L"intranet.local"));
    EXPECT(!loaded.isHttpAllowed(L"intranet.local"));
    loaded.clearAll();
    EXPECT(loaded.listAll().empty());

    // Multi-threaded read/write safety stress test
    std::atomic<bool> stop{false};
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&, t]() {
            for (int i = 0; i < 250; ++i) {
                std::wstring h = L"https://site" + std::to_wstring((i + t) % 20) + L".example";
                store.set(h, search::PermissionKind::Notifications,
                          (i % 2 == 0) ? search::PermissionDecision::Allow : search::PermissionDecision::Deny);
                (void)store.get(h, search::PermissionKind::Notifications);
                store.allowHttpForHost(h, (i % 3 == 0));
                (void)store.isHttpAllowed(h);
            }
        });
    }
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&]() {
            while (!stop.load()) {
                (void)store.listAll();
                (void)store.toJson();
            }
        });
    }
    for (int t = 0; t < 4; ++t) threads[t].join();
    stop.store(true);
    for (int t = 4; t < 8; ++t) threads[t].join();
    EXPECT(store.hostCount() >= 20);

    std::error_code ec;
    fs::remove_all(tmp, ec);
}

static void TestVault() {
    auto tmp = MakeTempDir(L"vault");

    // 1. DPAPI blob round-trip with & without entropy
    std::string cipher, plain;
    EXPECT(search::PasswordVault::protectBlob("top-secret-payload", cipher));
    EXPECT(!cipher.empty() && cipher.find("top-secret") == std::string::npos);
    EXPECT(search::PasswordVault::unprotectBlob(cipher, plain));
    EXPECT(plain == "top-secret-payload");

    std::string entCipher, entPlain;
    EXPECT(search::PasswordVault::protectBlob("entropy-secret", entCipher, "search-entropy-v2"));
    EXPECT(!search::PasswordVault::unprotectBlob(entCipher, entPlain, "wrong-entropy"));
    EXPECT(!search::PasswordVault::unprotectBlob(entCipher, entPlain));
    EXPECT(search::PasswordVault::unprotectBlob(entCipher, entPlain, "search-entropy-v2"));
    EXPECT(entPlain == "entropy-secret");

    // 2. Vault CRUD, metadata isolation, registrable matching & HTTPS->HTTP downgrade guard
    search::PasswordVault vault;
    vault.setEntropy("test-vault-entropy");
    EXPECT(vault.upsert(L"https://www.example.com/login", L"alice", L"S3cretHttps!", false));
    EXPECT(vault.upsert(L"https://accounts.example.com", L"alice-sub", L"SubS3cret!", false));
    EXPECT(vault.upsert(L"http://legacy.example.com", L"legacy", L"ClearHttpPass", true));
    EXPECT(!vault.upsert(L"android://hash@com.vendor.app/", L"bob", L"Nope"));
    EXPECT(vault.upsert(L"https://other.co.uk", L"uk1", L"UkPass1"));
    EXPECT(vault.upsert(L"https://shop.other2.co.uk", L"uk2", L"UkPass2"));
    EXPECT(vault.count() == 5);

    // Metadata JSON NEVER leaks plaintext passwords
    std::string metaDump = vault.toMetaJson().dump();
    EXPECT(metaDump.find("S3cretHttps!") == std::string::npos);
    EXPECT(metaDump.find("ClearHttpPass") == std::string::npos);
    EXPECT(metaDump.find("alice") != std::string::npos);

    // Registrable domain matching: exact host first, siblings second; multi-label suffix isolation
    auto httpsMatches = vault.matchingHost(L"https://example.com");
    EXPECT(httpsMatches.size() == 3);
    EXPECT(httpsMatches[0].host == L"example.com"); // exact match first!

    // Plain HTTP page MUST ONLY receive httpClearOnly == true entries!
    auto httpMatches = vault.matchingHost(L"http://legacy.example.com");
    EXPECT(httpMatches.size() == 1);
    EXPECT(httpMatches[0].username == L"legacy" && httpMatches[0].httpClearOnly);
    EXPECT(vault.matchingHost(L"http://example.com", false).empty());
    auto httpWide = vault.matchingHost(L"http://example.com", true);
    EXPECT(httpWide.size() == 1 && httpWide[0].username == L"legacy" && httpWide[0].httpClearOnly);

    // Enforce downgrade block in getEntryForFill too!
    std::wstring httpsId = httpsMatches[0].id;
    EXPECT(vault.getEntryForFill(httpsId, L"https://example.com").has_value());
    EXPECT(vault.getEntryForFill(httpsId, L"https://sub.example.com").has_value());
    EXPECT(!vault.getEntryForFill(httpsId, L"http://example.com").has_value());
    EXPECT(!vault.getEntryForFill(httpsId, L"https://evil.com").has_value());

    // Multi-label public suffix: other.co.uk must NOT match shop.other2.co.uk
    auto ukMatches = vault.matchingHost(L"https://other.co.uk");
    EXPECT(ukMatches.size() == 1 && ukMatches[0].username == L"uk1");

    // Exact code-unit comparison (never Unicode-normalized)
    EXPECT(search::PasswordVault::isSamePassword(L"\u00e9", L"\u00e9"));
    EXPECT(!search::PasswordVault::isSamePassword(L"\u00e9", L"e\u0301"));

    // 3. Save & reload with entropy + wrong-entropy failure
    auto vaultFile = tmp / L"vault.dpapi";
    EXPECT(vault.save(vaultFile));
    search::PasswordVault wrongVault;
    wrongVault.setEntropy("bad");
    EXPECT(!wrongVault.load(vaultFile));

    search::PasswordVault reloaded;
    reloaded.setEntropy("test-vault-entropy");
    EXPECT(reloaded.load(vaultFile));
    EXPECT(reloaded.count() == 5);
    auto found = reloaded.findEntryCopy(httpsId);
    EXPECT(found.has_value() && found->password == L"S3cretHttps!" && !found->httpClearOnly);

    // 4. Legacy v1 JSON (missing httpClearOnly) defaults safely to HTTPS-only (false)
    auto legacyFile = tmp / L"legacy.dpapi";
    std::string legacyJson = R"([{"id":"leg1","host":"bank.example","username":"u","password":"p","used":10}])";
    std::string legacyCipher;
    EXPECT(search::PasswordVault::protectBlob(legacyJson, legacyCipher));
    EXPECT(search::WriteFileAtomic(legacyFile, legacyCipher));
    search::PasswordVault legacyVault;
    EXPECT(legacyVault.load(legacyFile));
    EXPECT(legacyVault.matchingHost(L"http://bank.example").empty());
    EXPECT(legacyVault.matchingHost(L"https://bank.example").size() == 1);

    // 5. CSPRNG password generator (BCryptGenRandom)
    search::PasswordGenOptions opts;
    opts.length = 24;
    opts.avoidAmbiguous = true;
    std::unordered_set<std::wstring> seen;
    for (int i = 0; i < 40; ++i) {
        std::wstring pw = search::PasswordVault::generatePassword(opts);
        EXPECT(pw.size() == 24);
        bool up = false, lo = false, dg = false, sy = false, amb = false;
        for (wchar_t c : pw) {
            if (c >= L'A' && c <= L'Z') up = true;
            else if (c >= L'a' && c <= L'z') lo = true;
            else if (c >= L'0' && c <= L'9') dg = true;
            else sy = true;
            if (c == L'O' || c == L'0' || c == L'I' || c == L'l' || c == L'1') amb = true;
        }
        EXPECT(up && lo && dg && sy && !amb);
        seen.insert(pw);
    }
    EXPECT(seen.size() == 40);

    // 6. Safe CSV import & export (Chrome/Edge/Brave/Firefox formats)
    const char* sampleCsv =
        "name,url,username,password,note\r\n"
        "GitHub,https://github.com/login,octo,\"p@ss,with\"\"quotes\"\"\",line1\r\n"
        "Multi,https://multi.example/,u2,\"lineA\nlineB\",ok\r\n"
        "Android,android://xyz@com.vendor.app/,droid,skipme,\r\n"
        "AccessCode,https://code.example/,,onlypass123,\r\n"
        "PlainHttp,http://old.example/,olduser,oldpass,\r\n";
    search::PasswordVault csvVault;
    auto imp = csvVault.importCsv(sampleCsv);
    EXPECT(imp.kept == 4 && imp.skipped == 1);
    EXPECT(csvVault.matchingHost(L"http://old.example").size() == 1);
    EXPECT(csvVault.matchingHost(L"https://code.example").size() == 1);

    std::string exported = csvVault.exportCsv();
    search::PasswordVault csvRoundTrip;
    auto imp2 = csvRoundTrip.importCsv(exported);
    EXPECT(imp2.kept == 4 && imp2.skipped == 0);
    auto ghList = csvRoundTrip.matchingHost(L"https://github.com");
    EXPECT(ghList.size() == 1);
    auto ghSecret = csvRoundTrip.findEntryCopy(ghList[0].id);
    EXPECT(ghSecret.has_value() && ghSecret->password == L"p@ss,with\"quotes\"");
    auto mlList = csvRoundTrip.matchingHost(L"https://multi.example");
    auto mlSecret = csvRoundTrip.findEntryCopy(mlList[0].id);
    EXPECT(mlSecret.has_value() && mlSecret->password == L"lineA\nlineB");

    // UTF-8 BOM-prefixed CSV (common in Chrome/Edge/Firefox exports)
    search::PasswordVault bomVault;
    auto bomImp = bomVault.importCsv("\xEF\xBB\xBFurl,username,password\r\nhttps://bom.example,u,p\r\n");
    EXPECT(bomImp.kept == 1 && bomImp.skipped == 0);
    EXPECT(bomVault.matchingHost(L"https://bom.example").size() == 1);

    // 7. Never-save domain list (passwords.never)
    auto neverFile = tmp / L"passwords.never";
    csvVault.addNeverHost(L"https://www.nosave.example/login");
    EXPECT(csvVault.isNeverHost(L"nosave.example"));
    EXPECT(csvVault.isNeverHost(L"auth.nosave.example")); // registrable match
    EXPECT(!csvVault.isNeverHost(L"save.example"));
    EXPECT(csvVault.saveNeverList(neverFile));
    search::PasswordVault neverReloaded;
    EXPECT(neverReloaded.loadNeverList(neverFile));
    EXPECT(neverReloaded.isNeverHost(L"sub.nosave.example"));
    EXPECT(neverReloaded.removeNeverHost(L"nosave.example"));
    EXPECT(!neverReloaded.isNeverHost(L"nosave.example"));

    // 8. Windows Hello probe (non-interactive; never pops modal UI in automated test)
    bool helloAvail = search::PasswordVault::isHelloAvailable();
    std::printf("Windows Hello platform authenticator available: %s\n", helloAvail ? "true" : "false");
    EXPECT(std::wstring_view(search::HelloStatusLabel(search::HelloStatus::Verified)) == L"Verified");
    EXPECT(std::wstring_view(search::HelloStatusLabel(search::HelloStatus::Cancelled)) == L"Cancelled");
    EXPECT(std::wstring_view(search::HelloStatusLabel(search::HelloStatus::Unavailable)) == L"Unavailable");
    EXPECT(std::wstring_view(search::HelloStatusLabel(search::HelloStatus::Error)) == L"Error");

    // Ensure legacy search_data.h VaultStore coexists cleanly with zero collisions
    search::VaultStore legacyStore;
    EXPECT(legacyStore.entries.empty());

    std::error_code ec;
    fs::remove_all(tmp, ec);
}

int main() {
    TestShield();
    TestPermissions();
    TestVault();
    std::printf("Privacy/Security Tests: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
