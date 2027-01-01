// Standalone unit tests for search_prefs.h, search_profiles.h, search_data.h, search_scripts.h.
// Compile with: cl.exe /nologo /std:c++20 /O2 /EHsc /W4 /utf-8 /DNOMINMAX /DUNICODE /D_UNICODE data_profiles_tests.cpp /link ole32.lib crypt32.lib webauthn.lib
#include <winsock2.h> // must precede ws2tcpip.h (pulled in via search_permissions.h)
#include "../src/search_prefs.h"
#include "../src/search_profiles.h"
#include "../src/search_data.h"
#include "../src/search_scripts.h"
#include "../src/login_store.h"
#include "../src/home_image.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

static int g_passed = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::cerr << "FAIL line " << __LINE__ << ": " #cond "\n"; \
        std::exit(1); \
    } \
    ++g_passed; \
} while (0)

static fs::path MakeTempDir() {
    auto dir = fs::temp_directory_path() / (L"search_dp_tests_" + std::to_wstring(GetCurrentProcessId()) +
               L"_" + std::to_wstring(GetTickCount64()));
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

int main() {
    const fs::path tmp = MakeTempDir();
    {
        CHECK(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)));
        const auto photo = tmp / "new-tab.jpg";
        const auto logo = fs::path(__FILE__).parent_path().parent_path() / "resources" / "search-logo.png";
        std::string jpg;
        CHECK(search::home_image::encode(logo,128,jpg));
        CHECK(jpg.size() > 3 && jpg.substr(0,2) == "\xff\xd8");
        CHECK(search::WriteFileAtomic(photo,jpg));
        CHECK(search::home_image::preview(photo).starts_with("/9j/"));
        {
            Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
            CHECK(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))));
            auto scaled = search::home_image::load(factory.Get(),photo,96);
            UINT w=0,h=0;
            CHECK(scaled && SUCCEEDED(scaled->GetSize(&w,&h)) && w==96 && h==96);
        }
        CHECK(search::WriteFileAtomic(photo,"not an image"));
        CHECK(!search::home_image::encode(photo,128,jpg));
        CHECK(search::home_image::preview(photo).empty());
        search::Preferences prefs;
        CHECK(prefs.applyKey("home.theme",search::Json::makeStr("image")));
        CHECK(prefs.save(tmp / "photo-prefs.json"));
        search::Preferences loaded;
        loaded.load(tmp / "photo-prefs.json");
        CHECK(loaded.homeTheme == L"image");
        CoUninitialize();
    }

    // 1. UTF-8 strict conversion
    {
        std::wstring hi = L"Search \u092D\u093E\u0930\u0924 \U0001F50D";
        std::string u8 = search::WideToUtf8(hi);
        CHECK(!u8.empty());
        CHECK(search::Utf8ToWide(u8) == hi);
        // Invalid UTF-8 byte sequence rejected cleanly
        std::string badUtf8 = "\xFF\xFE\x80";
        CHECK(search::Utf8ToWide(badUtf8).empty());
    }

    // 2. Json strict parsing & EOF & number validation (BUG-31)
    {
        search::Json j;
        CHECK(search::Json::parse(R"({"a":1,"b":"ok","c":null,"d":[true,false,-2.5e2]})", j));
        CHECK(j.type == search::Json::Obj);
        CHECK(j.getInt("a") == 1);
        CHECK(j.getStr("b") == "ok");
        CHECK(j.isMissingOrNull("c"));
        CHECK(j.isMissingOrNull("missing"));
        CHECK(j.hasNonNull("a"));
        CHECK(!j.hasNonNull("c"));
        CHECK(j.get("d")->arr[2].num == -250.0);

        // Trailing garbage MUST fail
        CHECK(!search::Json::parse(R"({"a":1} garbage)", j));
        CHECK(!search::Json::parse(R"(123 456)", j));
        CHECK(!search::Json::parse(R"("ok"x)", j));
        // Invalid numbers MUST fail
        CHECK(!search::Json::parse(R"(1-2-3)", j));
        CHECK(!search::Json::parse(R"(01)", j));
        CHECK(!search::Json::parse(R"(1.)", j));
        CHECK(!search::Json::parse(R"(1e)", j));
        CHECK(!search::Json::parse(R"({"a":1e9999})", j));
        // Invalid escapes / control chars / lone surrogate
        CHECK(!search::Json::parse("\"a\nb\"", j));
        CHECK(!search::Json::parse("\"\\q\"", j));
        CHECK(!search::Json::parse("\"\\uD800\"", j));
        // Valid surrogate pair roundtrip
        CHECK(search::Json::parse("\"\\uD83D\\uDD0D\"", j));
        CHECK(search::Utf8ToWide(j.str) == L"\U0001F50D");
        // Compact JSON output (no extra whitespace)
        std::string dumped = search::Json::makeObj().dump();
        CHECK(dumped == "{}");
    }

    // 3. WriteFileAtomic (concurrent unique .tmp, FlushFileBuffers) + ReadFileAll cap (BUG-09, BUG-31)
    {
        fs::path atomicFile = tmp / L"atomic.json";
        std::vector<std::thread> writers;
        for (int t = 0; t < 4; ++t) {
            writers.emplace_back([&, t]() {
                for (int i = 0; i < 20; ++i) {
                    std::string payload = R"({"t":)" + std::to_string(t) + R"(,"i":)" + std::to_string(i) + "}";
                    CHECK(search::WriteFileAtomic(atomicFile, payload));
                }
            });
        }
        for (auto& th : writers) th.join();

        std::string content;
        CHECK(search::ReadFileAll(atomicFile, content));
        search::Json parsed;
        CHECK(search::Json::parse(content, parsed));

        // Verify no leftover .tmp files
        int tmpCount = 0;
        for (const auto& entry : fs::directory_iterator(tmp)) {
            if (entry.path().extension() == L".tmp") ++tmpCount;
        }
        CHECK(tmpCount == 0);

        // ReadFileAll max size cap
        fs::path bigFile = tmp / L"big.bin";
        std::string bigData(2048, 'X');
        CHECK(search::WriteFileAtomic(bigFile, bigData));
        std::string rejected;
        CHECK(!search::ReadFileAll(bigFile, rejected, 1024));
        CHECK(rejected.empty());
        CHECK(search::ReadFileAll(bigFile, rejected, 4096));
        CHECK(rejected.size() == 2048);
    }

    // 4. NormalizeAddress & unsafe scheme rejection & HTTPS-first (BUG-31, BUG-32)
    {
        using search::NormalizeAddress;
        CHECK(NormalizeAddress(L"javascript:a.b()") == L"https://www.google.com/search?q=javascript%3Aa.b%28%29");
        CHECK(NormalizeAddress(L"JAVASCRIPT:alert(1.2)") == L"https://www.google.com/search?q=JAVASCRIPT%3Aalert%281.2%29");
        CHECK(NormalizeAddress(L"data:text/html,foo.bar") == L"https://www.google.com/search?q=data%3Atext%2Fhtml%2Cfoo.bar");
        CHECK(NormalizeAddress(L"vbscript:msgbox(1.0)") == L"https://www.google.com/search?q=vbscript%3Amsgbox%281.0%29");
        CHECK(NormalizeAddress(L"example.com") == L"https://example.com");
        CHECK(NormalizeAddress(L"example.com:8443/api") == L"https://example.com:8443/api");
        CHECK(NormalizeAddress(L"localhost:9876") == L"http://localhost:9876");
        CHECK(NormalizeAddress(L"127.0.0.1:8080/test") == L"http://127.0.0.1:8080/test");
        CHECK(NormalizeAddress(L"http://example.com/a", L"google", L"", true) == L"https://example.com/a");
        CHECK(NormalizeAddress(L"http://example.com/a", L"google", L"", false) == L"http://example.com/a");
        CHECK(NormalizeAddress(L"http://localhost:3000/a", L"google", L"", true) == L"http://localhost:3000/a");
        CHECK(NormalizeAddress(L"foo:bar.baz") == L"https://www.google.com/search?q=foo%3Abar.baz");

        CHECK(search::upgradeToHttps(L"http://example.org/x") == L"https://example.org/x");
        CHECK(search::upgradeToHttps(L"http://127.0.0.1:8080/") == L"http://127.0.0.1:8080/");
        std::vector<std::wstring> exceptions = {L"legacy.example.org"};
        CHECK(search::upgradeToHttps(L"http://legacy.example.org/page", exceptions) == L"http://legacy.example.org/page");
        CHECK(search::upgradeToHttps(L"http://sub.legacy.example.org/", exceptions) == L"http://sub.legacy.example.org/");
        CHECK(search::upgradeToHttps(L"http://other.example.org/", exceptions) == L"https://other.example.org/");
        CHECK(search::downgradeToHttp(L"https://example.org/p") == L"http://example.org/p");

        // #671: exception hosts stay on http through BOTH typed-address normalization paths.
        CHECK(NormalizeAddress(L"http://legacy.example.org/page", L"google", L"", true, exceptions) == L"http://legacy.example.org/page");
        CHECK(NormalizeAddress(L"legacy.example.org/page", L"google", L"", true, exceptions) == L"http://legacy.example.org/page");
        CHECK(NormalizeAddress(L"sub.legacy.example.org/", L"google", L"", true, exceptions) == L"http://sub.legacy.example.org/");
        CHECK(NormalizeAddress(L"other.example.org/", L"google", L"", true, exceptions) == L"https://other.example.org/");
        CHECK(!search::isHttpsUpgradeCandidate(L"http://legacy.example.org/", exceptions));
        CHECK(search::isHttpsUpgradeCandidate(L"http://other.example.org/", exceptions));
        CHECK(search::IsHttpExceptionHost(L"WWW.Legacy.Example.Org", exceptions));
        CHECK(!search::IsHttpExceptionHost(L"notlegacy.example.org", exceptions));
    }

    // 4b. SpaceStore activation (spaces must switch deterministically; unknown ids never strand the UI)
    {
        search::SpaceStore spaces;
        spaces.ensureDefault();
        CHECK(spaces.spaces.size() == 2);
        CHECK(spaces.activate(L"00000000-0000-0000-0000-000000000002"));
        CHECK(spaces.activeSpaceId == L"00000000-0000-0000-0000-000000000002");
        CHECK(!spaces.activate(L"no-such-space"));
        CHECK(spaces.activeSpaceId == L"00000000-0000-0000-0000-000000000002");
        CHECK(spaces.findById(L"00000000-0000-0000-0000-000000000001") != nullptr);
        CHECK(spaces.findById(L"nope") == nullptr);
        CHECK(spaces.removeById(L"00000000-0000-0000-0000-000000000002"));
        CHECK(spaces.activeSpaceId == L"00000000-0000-0000-0000-000000000001");
    }

    // 5. Preferences roundtrip, validation, clamping
    {
        search::Preferences p;
        p.thirdPartyCookiesMode = L"block_trackers";
        p.smartScreenEnabled = true;
        p.phishingProtection = true;
        p.downloadMaxConnections = 16;
        CHECK(search::IsInternalUrl(L"sappion://settings/themes"));
        CHECK(search::NormalizeAddress(L"sappion://settings/themes") == L"search://settings/themes");
        CHECK(p.applyKey("home.theme", search::Json::makeStr("forest")));
        CHECK(p.applyKey("home.theme", search::Json::makeStr("custom")));
        CHECK(p.applyKey("home.start", search::Json::makeStr("#aBC123")));
        CHECK(!p.applyKey("home.start", search::Json::makeStr("#xyz123")));
        CHECK(p.applyKey("home.direction", search::Json::makeStr("vertical")));
        CHECK(!p.applyKey("home.direction", search::Json::makeStr("up")));
        CHECK(p.applyKey("home.brand", search::Json::makeBool(false)));
        auto links = search::Json::makeArr(), link = search::Json::makeObj();
        link.obj["name"] = search::Json::makeStr("Docs");
        link.obj["url"] = search::Json::makeStr("https://example.org/");
        links.arr.push_back(link);
        CHECK(p.applyKey("home.links", links));
        links.arr.front().obj["url"] = search::Json::makeStr("javascript:alert(1)");
        CHECK(!p.applyKey("home.links", links));
        links.arr.assign(7,link);
        CHECK(!p.applyKey("home.links", links));
        CHECK(!search::keys::valid({{L"Ctrl+T",L"Ctrl+L"}}));
        CHECK(!search::keys::valid({{L"Ctrl+T",L"Ctrl+S"}}));
        CHECK(!search::keys::valid({{L"Bogus",L"F2"}}));
        for (const auto& b : search::keys::bindings) {
            CHECK(search::keys::valid({{b.original,b.original}}));
        }
        p.keyEdits[L"Ctrl+T"] = L"F2";
        CHECK(search::keys::valid(p.keyEdits));
        p.autoSuspendTimeoutSec = 900;
        p.historyCap = 1500;
        p.animationsEnabled = false;
        p.reduceMotion = true;
        p.pdfToolbarEnabled = false;
        p.pdfOpenInTab = true;
        p.screenshotMode = L"copy";
        p.activeProfileId = L"Work";
        p.startupSessionRestore = false;
        p.privacyHttpsFirst = true;
        p.columnWidth = 128;
        p.customEngines.push_back({L"gh", L"GitHub", L"gh", L"https://github.com/search?q=%s", L""});

        fs::path pf = tmp / L"prefs.json";
        CHECK(p.save(pf));

        search::Preferences q;
        q.load(pf);
        CHECK(q.thirdPartyCookiesMode == L"block_trackers");
        CHECK(q.blockThirdPartyCookies == true);
        CHECK(q.smartScreenEnabled == true);
        CHECK(q.phishingProtection == true);
        CHECK(q.downloadMaxConnections == 16);
        CHECK(q.homeTheme == L"custom" && q.colorStart == L"#aBC123" && q.gradientDirection == L"vertical");
        CHECK(!q.showBrand && q.homeLinks.size() == 1 && q.homeLinks.front().url == L"https://example.org/");
        CHECK(q.keyEdits == p.keyEdits);
        CHECK(search::keys::command(q.keyEdits,VK_F2,false,false,false) == CMD_NEW_TAB);
        CHECK(search::keys::command(q.keyEdits,'T',true,false,false) == 0);
        CHECK(search::keys::command(q.keyEdits,'T',true,true,false) == CMD_REOPEN_TAB);
        CHECK(search::keys::command(q.keyEdits,'L',true,false,false) == CMD_FOCUS_ADDR);
        CHECK(search::keys::command(q.keyEdits,'L',false,false,false) == 0);
        CHECK(q.autoSuspendTimeoutSec == 900);
        CHECK(q.historyCap == 1500);
        CHECK(q.animationsEnabled == false);
        CHECK(q.reduceMotion == true);
        CHECK(!q.shouldAnimate());
        CHECK(q.pdfToolbarEnabled == false);
        CHECK(q.pdfOpenInTab == true);
        CHECK(q.applyKey("pdf.openInTab", search::Json::makeBool(false)));
        CHECK(q.pdfOpenInTab == false);
        CHECK(q.screenshotMode == L"copy");
        CHECK(q.activeProfileId == L"Work");
        CHECK(q.startupSessionRestore == false);
        CHECK(q.columnWidth == 128);
        CHECK(q.customEngines.size() == 1);
        CHECK(q.customEngines[0].keyword == L"gh");

        // Invalid enum & out-of-range clamp
        CHECK(!q.applyKey("look", search::Json::makeStr("neon")));
        CHECK(!q.applyKey("privacy.thirdPartyCookies", search::Json::makeStr("invalid")));
        CHECK(!q.applyKey("screenshot.mode", search::Json::makeStr("fax")));
        CHECK(q.applyKey("downloads.maxConnections", search::Json::makeNum(99)));
        CHECK(q.downloadMaxConnections == 16);
        CHECK(q.applyKey("downloads.maxConnections", search::Json::makeNum(0)));
        CHECK(q.downloadMaxConnections == 1);
        CHECK(q.applyKey("privacy.thirdPartyCookies", search::Json::makeStr("allow")));
        CHECK(!q.blockThirdPartyCookies);
        CHECK(q.applyKey("privacy.thirdPartyCookies", search::Json::makeStr("trackers")));
        CHECK(q.thirdPartyCookiesMode == L"block_trackers");
        CHECK(q.blockThirdPartyCookies);
        CHECK(q.applyKey("privacy.thirdPartyCookies", search::Json::makeStr("all")));
        CHECK(q.thirdPartyCookiesMode == L"block");
        CHECK(q.applyKey("privacy.thirdPartyCookies", search::Json::makeStr("off")));
        CHECK(!q.blockThirdPartyCookies);
        CHECK(q.applyKey("motion.reduce", search::Json::makeBool(false)));
        CHECK(!q.reduceMotion);
        CHECK(q.applyKey("tabs.liveBudget", search::Json::makeNum(12)));
        CHECK(q.liveTabBudgetOverride == 12);
        CHECK(q.applyKey("tabs.sleep.minutes", search::Json::makeNum(15)));
        CHECK(q.autoSuspendTimeoutSec == 900);
        CHECK(q.applyKey("privacy.phishing", search::Json::makeBool(false)));
        CHECK(!q.phishingProtection);
        CHECK(q.toHydrateJson().getStr("privacy.thirdPartyCookies") == "off");
        CHECK(q.toHydrateJson().getInt("tabs.sleep.minutes") == 15);
        CHECK(q.applyKey("sidebar.width", search::Json::makeNum(80)));
        CHECK(q.columnWidth == 120);
        CHECK(q.applyKey("history.cap", search::Json::makeNum(50000)));
        CHECK(q.historyCap == 20000);
        CHECK(q.applyKey("tabs.sleep.pace", search::Json::makeStr("sooner")));
        CHECK(q.autoSuspendTimeoutSec == 600);
    }

    // 6. Multi-Profile store & WebView2 folder sanitization & isolation
    {
        CHECK(search::SanitizeProfileFolderName(L"Work / Dev:2026!") == L"Work_Dev2026");
        CHECK(search::SanitizeProfileFolderName(L"../..\\evil") == L"evil");
        CHECK(search::SanitizeProfileFolderName(L"CON") == L"p_CON");
        CHECK(search::SanitizeProfileFolderName(L"nul") == L"p_nul");
        CHECK(search::SanitizeProfileFolderName(L"   ") == L"Profile");

        search::ProfileStore ps;
        ps.ensureDefault();
        CHECK(ps.profiles.size() == 1);
        CHECK(ps.defaultProfile().isDefault);
        CHECK(!ps.several());

        auto& w1 = ps.create(L"Work Space", 2);
        std::wstring w1Id = w1.id;
        std::wstring w1Name = w1.profileName;
        auto& w2 = ps.create(L"Work Space", 3);
        std::wstring w2Id = w2.id;
        std::wstring w2Name = w2.profileName;
        CHECK(ps.several());
        CHECK(w1Name == L"Work_Space");
        CHECK(w2Name == L"Work_Space_2");
        CHECK(w1Name != w2Name);

        CHECK(ps.setActive(w1Id));
        fs::path pfile = tmp / L"profiles.json";
        CHECK(ps.save(pfile));

        search::ProfileStore ps2;
        ps2.load(pfile);
        CHECK(ps2.profiles.size() == 3);
        CHECK(ps2.activeProfileId == w1Id);

        auto defPaths = ps2.pathsForId(tmp, L"Default");
        auto w1Paths = ps2.pathsForId(tmp, w1Id);
        CHECK(defPaths.bookmarksFile() != w1Paths.bookmarksFile());
        CHECK(defPaths.historyFile() != w1Paths.historyFile());
        CHECK(defPaths.spacesFile() != w1Paths.spacesFile());
        CHECK(defPaths.sessionFile() != w1Paths.sessionFile());
        CHECK(w1Paths.ensureDirectories());
        CHECK(search::WriteFileAtomic(w1Paths.bookmarksFile(), "[]"));

        // Legacy fallback for Default profile when scoped file doesn't exist yet
        CHECK(search::WriteFileAtomic(tmp / L"bookmarks.json", "[]"));
        CHECK(defPaths.readBookmarksFile() == (tmp / L"bookmarks.json"));
        // Non-default profile must NEVER fall back to root legacy file!
        auto w2Paths = ps2.pathsForId(tmp, w2Id);
        CHECK(w2Paths.readBookmarksFile() == w2Paths.bookmarksFile());

        // Safe delete (refuses Default; removes Work_Space directory)
        CHECK(!ps2.remove(L"Default"));
        CHECK(ps2.deleteProfileData(tmp, w1Id));
        CHECK(!fs::exists(w1Paths.profileDir));
        CHECK(ps2.remove(w1Id));
        CHECK(ps2.activeProfileId == L"Default");
    }

    // 7. Tab Groups & SessionSnapshot persistence
    {
        search::SessionSnapshot snap;
        auto& grp = snap.groups.create(L"space-1", L"Research", 3);
        std::wstring gid = grp.id;
        CHECK(search::TabGroup::chromeNumber(gid) > 0);
        snap.tabs.push_back({L"https://example.com", L"Example", false, L"space-1", gid, 1000});
        snap.tabs.push_back({L"https://openai.com", L"OpenAI", true, L"space-1", L"", 1001});
        snap.activeIndex = 0;
        snap.splitLayout = L"grid4";
        snap.splitTabIndices = {0, 1};

        fs::path sfile = tmp / L"session.json";
        CHECK(snap.save(sfile));

        search::SessionSnapshot loaded;
        CHECK(loaded.load(sfile));
        CHECK(loaded.groups.groups.size() == 1);
        CHECK(loaded.groups.groups[0].name == L"Research");
        CHECK(loaded.groups.groups[0].colour == 3);
        CHECK(!loaded.groups.groups[0].collapsed);
        CHECK(loaded.groups.toggleCollapsed(gid));
        CHECK(loaded.groups.groups[0].collapsed);
        CHECK(loaded.tabs.size() == 2);
        CHECK(loaded.tabs[0].groupId == gid);
        CHECK(loaded.splitLayout == L"grid4");
        CHECK(loaded.splitTabIndices.size() == 2);
    }

    // 8. AsyncWriter coalescing background writes (BUG-06)
    {
        fs::path hfile = tmp / L"async_hist.json";
        {
            search::AsyncWriter writer;
            for (int i = 0; i < 50; ++i) {
                writer.schedule(hfile, R"({"v":)" + std::to_string(i) + "}", 30);
            }
            writer.flushNow();
            CHECK(writer.completedWrites() == 1); // coalesced 50 schedules into 1 atomic write!
            CHECK(writer.failedWrites() == 0);
        }
        std::string txt;
        CHECK(search::ReadFileAll(hfile, txt));
        CHECK(txt == R"({"v":49})");
    }

    // 9. History frecency cap = 2000 & compact NDJSON storage
    {
        search::HistoryStore hist;
        CHECK(hist.cap == 2000);
        int64_t t0 = 1700000000;
        hist.record(L"https://user:secret@example.com/path#frag", L"Example Page", t0);
        CHECK(hist.entries.size() == 1);
        CHECK(hist.entries[0].url == L"https://example.com/path"); // creds & fragment stripped
        hist.record(L"https://example.com/path/", L"Example Updated", t0 + 10);
        CHECK(hist.entries.size() == 1);
        CHECK(hist.entries[0].count == 2);
        CHECK(hist.entries[0].title == L"Example Updated");

        for (int i = 0; i < 2300; ++i) {
            hist.record(L"https://site" + std::to_wstring(i) + L".example/", L"Site " + std::to_wstring(i), t0 + 100 + i);
        }
        CHECK(hist.entries.size() <= hist.cap + search::HistoryStore::kSlack);
        hist.pruneNow(t0 + 5000);
        CHECK(hist.entries.size() == 2000);

        // Compact TSV roundtrip
        fs::path logFile = tmp / L"history.log";
        CHECK(hist.saveCompact(logFile));
        search::HistoryStore hist2;
        hist2.load(logFile);
        CHECK(hist2.entries.size() == 2000);

        // Search & clearSince
        auto found = hist2.search(L"site2299", 5, t0 + 5000);
        CHECK(!found.empty());
        CHECK(found[0]->title == L"Site 2299");
        hist2.clearSince(t0 + 2350);
        CHECK(hist2.entries.size() < 2000);
    }

    // 10. Bookmarks folder tree + Netscape HTML import/export + Chromium JSON export/import
    {
        search::BookmarkStore bm;
        CHECK(bm.add(L"Docs & \"Guides\"", L"https://docs.example.com/a?x=1&y=2", L"Dev / Reference"));
        CHECK(bm.add(L"Home", L"https://example.com/"));
        CHECK(!bm.add(L"Evil", L"javascript:alert(1)")); // rejected
        CHECK(bm.folders.size() == 2); // Dev, Reference

        fs::path htmlFile = tmp / L"bookmarks.html";
        CHECK(bm.saveNetscapeHtml(htmlFile));

        search::BookmarkStore bmFromHtml;
        int nHtml = bmFromHtml.importNetscapeHtmlFile(htmlFile);
        CHECK(nHtml == 2);
        CHECK(bmFromHtml.contains(L"https://docs.example.com/a?x=1&y=2"));
        CHECK(bmFromHtml.contains(L"https://example.com/"));
        bool foundNested = false;
        for (const auto& b : bmFromHtml.items) {
            if (b.url == L"https://docs.example.com/a?x=1&y=2") {
                CHECK(b.title == L"Docs & \"Guides\"");
                CHECK(b.folder == L"Dev / Reference");
                foundNested = true;
            }
        }
        CHECK(foundNested);

        // Ensure javascript: links inside imported HTML are rejected
        CHECK(bmFromHtml.importNetscapeHtml("<DT><A HREF=\"javascript:alert(1)\">XSS</A>") == 0);

        // Chromium JSON export -> import roundtrip
        fs::path chrFile = tmp / L"chrome_bm.json";
        CHECK(bm.saveChromiumJson(chrFile));
        search::BookmarkStore bmFromChr;
        CHECK(bmFromChr.importChromiumJson(chrFile, L"Chrome") == 2);
        CHECK(bmFromChr.contains(L"https://docs.example.com/a?x=1&y=2"));

        // Save/load JSON with folders
        fs::path bmJson = tmp / L"bookmarks.json";
        CHECK(bm.save(bmJson));
        search::BookmarkStore bmReload;
        bmReload.load(bmJson);
        CHECK(bmReload.folders.size() == 2);
        CHECK(bmReload.items.size() == 2);
    }

    // 11. Curtain selector safety (BUG-02 defense-in-depth)
    {
        search::CurtainStore c;
        CHECK(!c.add(L"example.com", L"body", L"body"));
        CHECK(!c.add(L"example.com", L"* { display:none!important }", L"bad"));
        CHECK(!c.add(L"example.com", L".a { background:url(javascript:1) }", L"bad"));
        CHECK(!c.add(L"example.com", L".a; @import 'x'", L"bad"));
        CHECK(c.add(L"example.com", L"#cookie-banner", L"Banner"));
        CHECK(c.add(L"example.com", L"div.ad-slot > span:nth-of-type(2)", L"Ad"));
        CHECK(!c.cssForHost(L"example.com").empty());
    }

    // 12. Autocomplete ranking & deduplication
    {
        search::BookmarkStore bm;
        bm.add(L"GitHub Search", L"https://github.com/search", L"Dev");
        search::HistoryStore hist;
        hist.record(L"https://github.com/trending", L"Trending GitHub", 1700000000);
        hist.record(L"https://github.com/trending", L"Trending GitHub", 1700000010);
        hist.record(L"https://github.com/trending", L"Trending GitHub", 1700000020);
        // Bulk removal (history multi-select) + late title update + CSV dump
        CHECK(hist.updateTitle(L"https://github.com/trending", L"Trending GitHub Daily"));
        CHECK(hist.entries.size() == 1 && hist.entries[0].title == L"Trending GitHub Daily");
        hist.record(L"https://example.org/a", L"A", 1700000100);
        hist.record(L"https://example.net/b", L"B", 1700000200);
        hist.removeUrls({L"https://github.com/trending", L"https://example.net/b"});
        CHECK(hist.entries.size() == 1 && hist.entries[0].url == L"https://example.org/a");
        const std::string csvDump = hist.dumpCsv();
        CHECK(csvDump.rfind("Title,URL,Visits,Last visited\r\n", 0) == 0);
        CHECK(csvDump.find("example.org/a") != std::string::npos);
        CHECK(csvDump.find("2023-") != std::string::npos); // 1700000100 = Nov 2023, local stamp

        std::vector<search::OpenTabEntry> tabs = {
            {7, L"GitHub Issues", L"https://github.com/issues", true, false}
        };
        std::vector<search::CommandEntry> cmds = {
            {L"settings", L"Open Settings", L"preferences config"},
            {L"downloads", L"Downloads", L"files history"}
        };
        std::vector<search::CustomEngineDef> custom = {
            {L"gh", L"GitHub", L"gh", L"https://github.com/search?q=%s", L""}
        };

        auto empty = search::buildSuggestions(L"   ", tabs, bm, hist, cmds, 8);
        CHECK(empty.empty());

        auto res = search::buildSuggestions(L"github", tabs, bm, hist, cmds, 8, L"google", L"", custom, 1700000030);
        CHECK(!res.empty());
        CHECK(res[0].kind == search::SuggestionKind::OpenTab);
        CHECK(res[0].tabId == 7);

        auto bang = search::buildSuggestions(L"!gh search browser", tabs, bm, hist, cmds, 5, L"google", L"", custom, 1700000030);
        CHECK(!bang.empty());
        CHECK(bang[0].kind == search::SuggestionKind::SearchQuery);
        CHECK(bang[0].target == L"https://github.com/search?q=search%20browser");

        auto cmdRes = search::buildSuggestions(L"config", tabs, bm, hist, cmds, 5);
        bool sawCmd = false;
        for (const auto& s : cmdRes) if (s.kind == search::SuggestionKind::Command && s.target == L"settings") sawCmd = true;
        CHECK(sawCmd);
    }

    // 13. search_scripts.h security & extraction checks (BUG-02, BUG-10, BUG-11)
    {
        std::string_view sheet(search_js::kReaderSheet);
        CHECK(sheet.find(":root[data-office-look=dark]{color-scheme:dark;--r-ground:#1c1c1c") != std::string_view::npos);
        CHECK(sheet.find(":root[data-office-look=dark]{}") == std::string_view::npos);

        std::string_view marks(search_js::kCurtainMarks);
        CHECK(marks.find("\\\\s+") == std::string_view::npos);
        CHECK(marks.find("\\\\n") == std::string_view::npos);
        CHECK(marks.find("\\/\\\\*") == std::string_view::npos);
        CHECK(marks.find("/\\/\\*office-guard (.*?)\\*\\//g") != std::string_view::npos);

        std::string_view pattern(search_js::kCurtainPattern);
        CHECK(pattern.find("\\\\w-") == std::string_view::npos);
        CHECK(pattern.find("\\\\d{3,}") == std::string_view::npos);
        CHECK(pattern.find("\\\\s+") == std::string_view::npos);

        std::string_view picker(search_js::kCurtainPicker);
        CHECK(picker.find("__SEARCH_HIDE__") == std::string_view::npos);
        CHECK(picker.find("document.title") == std::string_view::npos);
        CHECK(picker.find("__searchPollHidden") != std::string_view::npos);
        CHECK(picker.find("__searchPickerArm") != std::string_view::npos);

        std::string startJs = search_js::makePickerStartScript(R"("tok-123")");
        CHECK(startJs.find("__searchPickerArm(\"tok-123\")") != std::string::npos);
        std::string pollJs = search_js::makePickerPollScript(R"("tok-123")");
        CHECK(pollJs.find("__searchPollHidden(\"tok-123\")") != std::string::npos);

        CHECK(!search_js::kReaderScriptStr().empty());
    }

    // 14. Legacy VaultStore still compiles & works
    {
        search::VaultStore v;
        v.upsert(L"https://example.com/login", L"alice", L"s3cr3t");
        CHECK(v.matchingHost(L"https://www.example.com").size() == 1);
        CHECK(v.toMetaJson().dump().find("s3cr3t") == std::string::npos);
        v.remove(v.entries[0].id);
        CHECK(v.entries.empty());
    }

    // 15. SAPPION Password Manager store: sealed roundtrip, CSV in/out
    {
        search::logins::Store store(L"test-profile-15");
        CHECK(store.entries().empty());
        CHECK(store.put(-1, L"https://example.com", L"alice", L"s3cret,with\"quote"));
        CHECK(!store.put(-1, L"https://example.com", L"alice", L"other")); // duplicate rejected
        CHECK(!store.put(-1, L"https://example.com", L"bob", L""));        // empty password rejected
        CHECK(store.put(-1, L"wikipedia.org", L"", L"bare-host-pw"));      // bare host -> https origin
        CHECK(store.entries().size() == 2);
        std::wstring pw;
        CHECK(store.reveal(0, pw) && pw == L"s3cret,with\"quote");
        CHECK(store.put(0, L"https://example.com", L"alice", L"rotated"));
        CHECK(store.reveal(0, pw) && pw == L"rotated");

        const fs::path file = tmp / L"logins.dpapi";
        CHECK(store.save(file));
        search::logins::Store loaded(L"test-profile-15");
        CHECK(loaded.read(file));
        CHECK(loaded.entries().size() == 2);
        CHECK(loaded.reveal(1, pw) && pw == L"bare-host-pw");
        search::logins::Store wrongScope(L"someone-else");
        CHECK(!wrongScope.read(file)); // DPAPI scope binding rejects other profiles

        std::string csvOut;
        CHECK(store.exportCsv([&](std::string_view chunk) { csvOut.append(chunk); return true; }));
        CHECK(csvOut.rfind("name,url,username,password,note\r\n", 0) == 0);
        CHECK(csvOut.find("alice,") != std::string::npos);
        CHECK(csvOut.find("rotated") != std::string::npos);

        search::logins::Store imported(L"test-profile-15");
        search::CsvImportResult res;
        const std::string csvIn =
            "name,url,username,password,note\r\n"
            "Example,https://example.com,carol,\"p,w\"\"x\",\r\n"
            "Bad,https://example.com,carol,dupe,\r\n"
            "short,row\r\n";
        CHECK(imported.importCsv(csvIn, res));
        CHECK(res.kept == 1 && res.skipped == 2);
        CHECK(imported.entries().size() == 1);
        CHECK(imported.reveal(0, pw) && pw == L"p,w\"x");
        CHECK(!imported.importCsv("no,headers,here\r\n1,2,3\r\n", res)); // invalid doc leaves store untouched
        CHECK(imported.entries().size() == 1);
    }

    std::error_code ec;
    fs::remove_all(tmp, ec);
    std::cout << "data_profiles_tests: " << g_passed << " assertions passed\n";
    return 0;
}
