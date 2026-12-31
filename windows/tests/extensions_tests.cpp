// Standalone unit tests for search_extensions.h.
// Compile & run with:
//   cl.exe /nologo /std:c++20 /O2 /EHsc /W4 /utf-8 /DNOMINMAX /DUNICODE /D_UNICODE extensions_tests.cpp /link winhttp.lib ole32.lib
#include "../src/search_extensions.h"

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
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
    auto dir = fs::temp_directory_path() /
               (L"search_ext_tests_" + std::to_wstring(GetCurrentProcessId()) +
                L"_" + std::to_wstring(GetTickCount64()));
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

static void AppendLe16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

static void AppendLe32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

static uint32_t Crc32(const std::string& data) {
    uint32_t crc = 0xFFFFFFFFU;
    for (unsigned char ch : data) {
        crc ^= ch;
        for (int i = 0; i < 8; ++i) {
            crc = (crc & 1U) ? ((crc >> 1) ^ 0xEDB88320U) : (crc >> 1);
        }
    }
    return ~crc;
}

// Builds an uncompressed (STORE method 0) ZIP archive with exact entry names (including traversal names).
struct ZipEntryInput {
    std::string name;
    std::string content;
    uint32_t unixExternalAttr = 0; // set (0xA000U << 16) + verMadeBy=3<<8 to simulate symlink
    uint16_t versionMadeBy = 20;   // DOS default
};

static std::vector<uint8_t> BuildStoreZip(const std::vector<ZipEntryInput>& entries) {
    std::vector<uint8_t> zip;
    struct CdRecord {
        std::string name;
        uint32_t crc;
        uint32_t size;
        uint32_t localOffset;
        uint16_t verMadeBy;
        uint32_t extAttr;
    };
    std::vector<CdRecord> cdRecords;

    for (const auto& e : entries) {
        const uint32_t localOffset = static_cast<uint32_t>(zip.size());
        const uint32_t crc = Crc32(e.content);
        const uint32_t sz = static_cast<uint32_t>(e.content.size());

        // Local file header (PK\x03\x04)
        AppendLe32(zip, 0x04034B50U);
        AppendLe16(zip, 20); // version needed
        AppendLe16(zip, 0);  // flags
        AppendLe16(zip, 0);  // compression: STORE
        AppendLe16(zip, 0);  // mod time
        AppendLe16(zip, 0);  // mod date
        AppendLe32(zip, crc);
        AppendLe32(zip, sz);
        AppendLe32(zip, sz);
        AppendLe16(zip, static_cast<uint16_t>(e.name.size()));
        AppendLe16(zip, 0);  // extra len
        zip.insert(zip.end(), e.name.begin(), e.name.end());
        zip.insert(zip.end(), e.content.begin(), e.content.end());

        cdRecords.push_back({e.name, crc, sz, localOffset, e.versionMadeBy, e.unixExternalAttr});
    }

    const uint32_t cdOffset = static_cast<uint32_t>(zip.size());
    for (const auto& r : cdRecords) {
        // Central directory header (PK\x01\x02)
        AppendLe32(zip, 0x02014B50U);
        AppendLe16(zip, r.verMadeBy);
        AppendLe16(zip, 20);
        AppendLe16(zip, 0);
        AppendLe16(zip, 0);
        AppendLe16(zip, 0);
        AppendLe16(zip, 0);
        AppendLe32(zip, r.crc);
        AppendLe32(zip, r.size);
        AppendLe32(zip, r.size);
        AppendLe16(zip, static_cast<uint16_t>(r.name.size()));
        AppendLe16(zip, 0); // extra len
        AppendLe16(zip, 0); // comment len
        AppendLe16(zip, 0); // disk start
        AppendLe16(zip, 0); // internal attr
        AppendLe32(zip, r.extAttr);
        AppendLe32(zip, r.localOffset);
        zip.insert(zip.end(), r.name.begin(), r.name.end());
    }
    const uint32_t cdSize = static_cast<uint32_t>(zip.size()) - cdOffset;

    // End of central directory (PK\x05\x06)
    AppendLe32(zip, 0x06054B50U);
    AppendLe16(zip, 0);
    AppendLe16(zip, 0);
    AppendLe16(zip, static_cast<uint16_t>(cdRecords.size()));
    AppendLe16(zip, static_cast<uint16_t>(cdRecords.size()));
    AppendLe32(zip, cdSize);
    AppendLe32(zip, cdOffset);
    AppendLe16(zip, 0);
    return zip;
}

static std::vector<uint8_t> WrapCrx(uint32_t version, const std::vector<uint8_t>& header, const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> crx;
    crx.push_back('C'); crx.push_back('r'); crx.push_back('2'); crx.push_back('4');
    AppendLe32(crx, version);
    AppendLe32(crx, static_cast<uint32_t>(header.size()));
    crx.insert(crx.end(), header.begin(), header.end());
    crx.insert(crx.end(), payload.begin(), payload.end());
    return crx;
}

static void WriteBytes(const fs::path& p, const std::vector<uint8_t>& bytes) {
    std::string_view view(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    CHECK(search::WriteFileAtomic(p, view));
}

int main() {
    const fs::path tmp = MakeTempDir();
    const std::wstring validId = L"cjpalhdlnbpafiamejdnhcphjbkeiagm"; // uBlock Origin

    // 1. parseChromeStoreId
    {
        CHECK(search::parseChromeStoreId(validId) == validId);
        CHECK(search::parseChromeStoreId(L"  CJPALHDLNBPafiamejdnhcphjbkeiagm \r\n") == validId);
        CHECK(search::parseChromeStoreId(
                  L"https://chromewebstore.google.com/detail/ublock-origin/cjpalhdlnbpafiamejdnhcphjbkeiagm") == validId);
        CHECK(search::parseChromeStoreId(
                  L"https://chromewebstore.google.com/detail/cjpalhdlnbpafiamejdnhcphjbkeiagm?hl=en&utm_source=test") == validId);
        CHECK(search::parseChromeStoreId(
                  L"https://chrome.google.com/webstore/detail/ublock-origin/cjpalhdlnbpafiamejdnhcphjbkeiagm/reviews#top") == validId);
        CHECK(search::parseChromeStoreId(
                  L"https://chrome.google.com/webstore/detail/cjpalhdlnbpafiamejdnhcphjbkeiagm") == validId);
        CHECK(search::parseChromeStoreId(
                  L"https://chromewebstore.google.com:443/detail/test/cjpalhdlnbpafiamejdnhcphjbkeiagm") == validId);

        // Invalid cases
        CHECK(search::parseChromeStoreId(L"").empty());
        CHECK(search::parseChromeStoreId(L"cjpalhdlnbpafiamejdnhcphjbkeiag").empty());   // 31 chars
        CHECK(search::parseChromeStoreId(L"cjpalhdlnbpafiamejdnhcphjbkeiagma").empty()); // 33 chars
        CHECK(search::parseChromeStoreId(L"qjpalhdlnbpafiamejdnhcphjbkeiagm").empty());  // 'q' outside [a-p]
        CHECK(search::parseChromeStoreId(L"http://chromewebstore.google.com/detail/cjpalhdlnbpafiamejdnhcphjbkeiagm").empty());
        CHECK(search::parseChromeStoreId(L"https://evil.com/detail/cjpalhdlnbpafiamejdnhcphjbkeiagm").empty());
        CHECK(search::parseChromeStoreId(L"https://chromewebstore.google.com.evil.com/detail/cjpalhdlnbpafiamejdnhcphjbkeiagm").empty());
        CHECK(search::parseChromeStoreId(L"https://user@chromewebstore.google.com/detail/cjpalhdlnbpafiamejdnhcphjbkeiagm").empty());
        CHECK(search::parseChromeStoreId(L"https://chromewebstore.google.com/search?id=cjpalhdlnbpafiamejdnhcphjbkeiagm").empty());
    }

    // 2. validateManifest
    {
        // Valid MV3
        const fs::path mv3Dir = tmp / L"mv3";
        fs::create_directories(mv3Dir);
        CHECK(search::WriteFileAtomic(mv3Dir / L"manifest.json", R"({
            "manifest_version": 3,
            "name": "Sample MV3",
            "version": "1.2.3",
            "description": "Test extension",
            "action": { "default_popup": "popup/index.html" },
            "options_ui": { "page": "options.html" },
            "permissions": ["storage", "tabs", "storage"],
            "host_permissions": ["https://*.example.com/*", "tabs"]
        })"));
        search::ExtensionMeta meta;
        std::wstring err;
        CHECK(search::validateManifest(mv3Dir, meta, err));
        CHECK(err.empty());
        CHECK(meta.lastError.empty());
        CHECK(meta.manifestVersion == 3);
        CHECK(meta.name == L"Sample MV3");
        CHECK(meta.version == L"1.2.3");
        CHECK(meta.description == L"Test extension");
        CHECK(meta.popupPage == L"popup/index.html");
        CHECK(meta.optionsPage == L"options.html");
        CHECK(meta.permissions.size() == 3);
        CHECK(meta.permissions[0] == L"storage");
        CHECK(meta.permissions[1] == L"tabs");
        CHECK(meta.permissions[2] == L"https://*.example.com/*");

        // Installer accepts bounded, readable MV3 reviews, never CRX or hidden scopes.
        std::wstring grants;
        CHECK(search::reviewableExtension(meta, grants));
        CHECK(grants.find(L"https://*.example.com/*") != std::wstring::npos);
        CHECK(!search::isLocalManifest(mv3Dir / L"addon.crx"));
        CHECK(!search::isLocalManifest(fs::path(L"manifest.json")));
        CHECK(!search::isLocalManifest(fs::path(L"\\\\server\\share\\manifest.json")));
        const auto scopes = tmp / L"scopes";
        fs::create_directories(scopes);
        CHECK(search::WriteFileAtomic(scopes / L"manifest.json", R"({
            "manifest_version":3, "name":"Scope test", "version":"1.0",
            "content_scripts":[{"matches":["https://example.org/*"],"js":["code.js"]}],
            "optional_permissions":["storage"], "optional_host_permissions":["https://other.org/*"]
        })"));
        search::ExtensionMeta review;
        CHECK(search::validateManifest(scopes, review, err));
        CHECK(search::reviewableExtension(review, grants));
        CHECK(grants.find(L"https://example.org/*") != std::wstring::npos);
        CHECK(grants.find(L"https://other.org/*") != std::wstring::npos);
        CHECK(grants.find(L"storage") != std::wstring::npos);
        review.permissions.push_back(L"nativeMessaging");
        CHECK(!search::reviewableExtension(review, grants));
        review.permissions = {L"cookies"};
        CHECK(!search::reviewableExtension(review, grants));
        review.permissions = {L"storage\nAllow"};
        CHECK(!search::reviewableExtension(review, grants));
        review.permissions.assign(25, L"tabs");
        CHECK(!search::reviewableExtension(review, grants));
        review.permissions.clear();
        review.name = L"ok\u202Ebad";
        CHECK(!search::reviewableExtension(review, grants));

        // Valid MV2 with honest deprecation warning + legacy browser_action / options_page
        const fs::path mv2Dir = tmp / L"mv2";
        fs::create_directories(mv2Dir);
        CHECK(search::WriteFileAtomic(mv2Dir / L"manifest.json", "\xEF\xBB\xBF" R"({
            "manifest_version": 2,
            "name": "Legacy MV2",
            "version": "0.9",
            "browser_action": { "default_popup": "popup.html" },
            "options_page": "opts.html"
        })"));
        search::ExtensionMeta mv2Meta;
        CHECK(search::validateManifest(mv2Dir, mv2Meta, err));
        CHECK(mv2Meta.manifestVersion == 2);
        CHECK(!search::reviewableExtension(mv2Meta, grants));
        CHECK(mv2Meta.popupPage == L"popup.html");
        CHECK(mv2Meta.optionsPage == L"opts.html");
        CHECK(!err.empty());
        CHECK(err.find(L"MV2") != std::wstring::npos);
        CHECK(!mv2Meta.lastError.empty());

        // Missing name
        const fs::path noNameDir = tmp / L"noname";
        fs::create_directories(noNameDir);
        CHECK(search::WriteFileAtomic(noNameDir / L"manifest.json", R"({"manifest_version":3,"version":"1.0"})"));
        CHECK(!search::validateManifest(noNameDir, meta, err));
        CHECK(!err.empty());

        // Missing version
        const fs::path noVerDir = tmp / L"nover";
        fs::create_directories(noVerDir);
        CHECK(search::WriteFileAtomic(noVerDir / L"manifest.json", R"({"manifest_version":3,"name":"NoVer"})"));
        CHECK(!search::validateManifest(noVerDir, meta, err));
        CHECK(!err.empty());

        // Theme rejected
        const fs::path themeDir = tmp / L"theme";
        fs::create_directories(themeDir);
        CHECK(search::WriteFileAtomic(themeDir / L"manifest.json", R"({"manifest_version":3,"name":"Dark","version":"1.0","theme":{}})"));
        CHECK(!search::validateManifest(themeDir, meta, err));
        CHECK(err.find(L"theme") != std::wstring::npos);

        // Unsafe popup path stripped cleanly
        const fs::path unsafePopupDir = tmp / L"unsafepopup";
        fs::create_directories(unsafePopupDir);
        CHECK(search::WriteFileAtomic(unsafePopupDir / L"manifest.json", R"({
            "manifest_version": 3,
            "name": "BadPopup",
            "version": "1.0",
            "action": { "default_popup": "../secret.html" },
            "options_ui": { "page": "https://evil.example/opt" }
        })"));
        search::ExtensionMeta safeMeta;
        CHECK(search::validateManifest(unsafePopupDir, safeMeta, err));
        CHECK(safeMeta.popupPage.empty());
        CHECK(safeMeta.optionsPage.empty());
    }

    // 3. stripCrx3HeaderAndExtract
    {
        const std::vector<uint8_t> dummyHeader = {0x0A, 0x03, 'a', 'b', 'c'};

        // Valid CRX3
        const auto goodZip = BuildStoreZip({
            {"manifest.json", R"({"manifest_version":3,"name":"CrxExt","version":"2.0.0","action":{"default_popup":"p.html"}})"},
            {"p.html", "<!doctype html><title>Popup</title>"},
            {"icons/icon.txt", "icon"},
        });
        const fs::path goodCrx = tmp / L"good.crx";
        const fs::path goodDest = tmp / L"extracted_good";
        WriteBytes(goodCrx, WrapCrx(3, dummyHeader, goodZip));
        std::wstring err;
        CHECK(search::stripCrx3HeaderAndExtract(goodCrx, goodDest, err) == search::CrxStatus::Ok);
        CHECK(err.empty());
        CHECK(fs::exists(goodDest / L"manifest.json"));
        CHECK(fs::exists(goodDest / L"p.html"));
        CHECK(fs::exists(goodDest / L"icons" / L"icon.txt"));

        // Bad magic -> InvalidHeader
        const fs::path badMagic = tmp / L"bad_magic.crx";
        WriteBytes(badMagic, {'N', 'O', 'P', 'E', 3, 0, 0, 0, 0, 0, 0, 0, 'P', 'K', 3, 4});
        CHECK(search::stripCrx3HeaderAndExtract(badMagic, tmp / L"out_badmagic", err) == search::CrxStatus::InvalidHeader);

        // CRX version 2 -> UnsupportedVersion
        const fs::path v2Crx = tmp / L"v2.crx";
        WriteBytes(v2Crx, WrapCrx(2, dummyHeader, goodZip));
        CHECK(search::stripCrx3HeaderAndExtract(v2Crx, tmp / L"out_v2", err) == search::CrxStatus::UnsupportedVersion);

        // Header length out of bounds -> InvalidHeader
        const fs::path oobCrx = tmp / L"oob.crx";
        std::vector<uint8_t> oobBytes = {'C', 'r', '2', '4', 3, 0, 0, 0, 0xFF, 0xFF, 0x00, 0x00, 'P', 'K', 3, 4};
        WriteBytes(oobCrx, oobBytes);
        CHECK(search::stripCrx3HeaderAndExtract(oobCrx, tmp / L"out_oob", err) == search::CrxStatus::InvalidHeader);

        // Non-ZIP payload after valid CRX3 header -> InvalidHeader
        const fs::path badPayload = tmp / L"bad_payload.crx";
        WriteBytes(badPayload, WrapCrx(3, dummyHeader, {'N', 'O', 'T', 'Z', 'I', 'P'}));
        CHECK(search::stripCrx3HeaderAndExtract(badPayload, tmp / L"out_badpayload", err) == search::CrxStatus::InvalidHeader);

        // Path traversal `../evil` -> PathTraversalBlocked and dest NOT created
        const auto traversalZip = BuildStoreZip({
            {"manifest.json", R"({"manifest_version":3,"name":"Evil","version":"1.0"})"},
            {"../evil.txt", "pwned"},
        });
        const fs::path traversalCrx = tmp / L"traversal.crx";
        const fs::path traversalDest = tmp / L"out_traversal";
        WriteBytes(traversalCrx, WrapCrx(3, dummyHeader, traversalZip));
        CHECK(search::stripCrx3HeaderAndExtract(traversalCrx, traversalDest, err) == search::CrxStatus::PathTraversalBlocked);
        CHECK(!fs::exists(traversalDest));
        CHECK(!fs::exists(tmp / L"evil.txt"));

        // Absolute Windows path `C:\evil.txt` -> PathTraversalBlocked
        const auto driveZip = BuildStoreZip({
            {"manifest.json", R"({"manifest_version":3,"name":"DriveEvil","version":"1.0"})"},
            {"C:\\evil.txt", "pwned"},
        });
        const fs::path driveCrx = tmp / L"drive.crx";
        WriteBytes(driveCrx, WrapCrx(3, dummyHeader, driveZip));
        CHECK(search::stripCrx3HeaderAndExtract(driveCrx, tmp / L"out_drive", err) == search::CrxStatus::PathTraversalBlocked);

        // Unix symlink entry -> PathTraversalBlocked
        ZipEntryInput symEntry;
        symEntry.name = "link.html";
        symEntry.content = "/etc/passwd";
        symEntry.versionMadeBy = static_cast<uint16_t>((3U << 8) | 20U);
        symEntry.unixExternalAttr = 0xA1FF0000U;
        const auto symZip = BuildStoreZip({
            {"manifest.json", R"({"manifest_version":3,"name":"SymEvil","version":"1.0"})"},
            symEntry,
        });
        const fs::path symCrx = tmp / L"sym.crx";
        WriteBytes(symCrx, WrapCrx(3, dummyHeader, symZip));
        CHECK(search::stripCrx3HeaderAndExtract(symCrx, tmp / L"out_sym", err) == search::CrxStatus::PathTraversalBlocked);

        // Valid zip missing manifest.json -> InvalidManifest
        const auto noManifestZip = BuildStoreZip({{"hello.txt", "hi"}});
        const fs::path noManifestCrx = tmp / L"no_manifest.crx";
        const fs::path noManifestDest = tmp / L"out_nomanifest";
        WriteBytes(noManifestCrx, WrapCrx(3, dummyHeader, noManifestZip));
        CHECK(search::stripCrx3HeaderAndExtract(noManifestCrx, noManifestDest, err) == search::CrxStatus::InvalidManifest);
        CHECK(!fs::exists(noManifestDest));
    }

    // 4. ExtensionRegistry persistence & popup/options URL builders
    {
        const fs::path regFile = tmp / L"extensions.json";
        search::ExtensionRegistry reg(regFile);
        CHECK(reg.load()); // missing file is ok & empty
        CHECK(reg.list().empty());

        search::ExtensionMeta m;
        m.id = validId;
        m.name = L"uBlock Origin";
        m.version = L"1.60.0";
        m.description = L"Content blocker";
        m.folderPath = (tmp / L"extracted_good").wstring();
        m.popupPage = L"/popup.html";
        m.optionsPage = L"dashboard.html";
        m.manifestVersion = 3;
        m.enabled = true;
        m.pinned = false;
        m.permissions = {L"storage", L"declarativeNetRequest"};
        m.isStoreInstall = true;

        CHECK(search::ExtensionRegistry::popupUrl(m) == L"chrome-extension://" + validId + L"/popup.html");
        CHECK(search::ExtensionRegistry::optionsUrl(m) == L"chrome-extension://" + validId + L"/dashboard.html");

        search::ExtensionMeta emptyPages = m;
        emptyPages.popupPage.clear();
        emptyPages.optionsPage = L"../escape.html";
        CHECK(search::ExtensionRegistry::popupUrl(emptyPages).empty());
        CHECK(search::ExtensionRegistry::optionsUrl(emptyPages).empty());

        reg.upsert(m);
        CHECK(reg.setPinned(validId, true));
        CHECK(reg.setEnabled(validId, false));
        CHECK(reg.save());

        search::ExtensionRegistry reloaded(regFile);
        CHECK(reloaded.load());
        CHECK(reloaded.list().size() == 1);
        const auto* found = reloaded.findById(validId);
        CHECK(found != nullptr);
        CHECK(found->name == L"uBlock Origin");
        CHECK(found->pinned == true);
        CHECK(found->enabled == false);
        CHECK(found->isStoreInstall == true);
        CHECK(found->permissions.size() == 2);

        const auto json = reloaded.toJson();
        CHECK(json.getInt("schemaVersion") == 1);
        CHECK(json.get("extensions") != nullptr && json.get("extensions")->arr.size() == 1);

        CHECK(reloaded.remove(validId));
        CHECK(!reloaded.remove(validId));
        CHECK(reloaded.list().empty());
        CHECK(reloaded.save());

        // Corrupt JSON fails cleanly without crashing
        CHECK(search::WriteFileAtomic(regFile, "{corrupt json"));
        CHECK(!reloaded.load());
    }

    // 5. ExtensionHealth circuit breaker transitions
    {
        search::ExtensionHealth h;
        CHECK(h.state == search::ExtensionHealth::State::Healthy);
        CHECK(h.canRun(0));
        CHECK(h.currentBackoffMs() == 0);

        // Failures spaced > 60 s do NOT trigger backoff
        h.recordFailure(0, L"e1");
        CHECK(h.failuresInWindow(0) == 1);
        h.recordFailure(61'000, L"e2");
        CHECK(h.state == search::ExtensionHealth::State::Healthy);
        CHECK(h.failuresInWindow(61'000) == 1);

        // 3 failures inside 60 s -> BackingOff stage 1 (2 s)
        h.recordFailure(70'000, L"e3");
        CHECK(h.state == search::ExtensionHealth::State::Healthy);
        CHECK(h.failuresInWindow(70'000) == 2);
        h.recordFailure(80'000, L"e4");
        CHECK(h.state == search::ExtensionHealth::State::BackingOff);
        CHECK(h.backoffStage == 1);
        CHECK(h.currentBackoffMs() == 2'000);
        CHECK(!h.canRun(81'999));
        CHECK(h.canRun(82'000));

        // Failure escalates stage 1 (2 s) -> stage 2 (8 s)
        h.recordFailure(82'000, L"e5");
        CHECK(h.state == search::ExtensionHealth::State::BackingOff);
        CHECK(h.backoffStage == 2);
        CHECK(h.currentBackoffMs() == 8'000);
        CHECK(!h.canRun(89'999));
        CHECK(h.canRun(90'000));

        // Failure escalates stage 2 (8 s) -> stage 3 (30 s)
        h.recordFailure(90'000, L"e6");
        CHECK(h.state == search::ExtensionHealth::State::BackingOff);
        CHECK(h.backoffStage == 3);
        CHECK(h.currentBackoffMs() == 30'000);
        CHECK(!h.canRun(119'999));
        CHECK(h.canRun(120'000));

        // Failure after stage 3 -> TRIPPED (stays blocked even after recordSuccess)
        h.recordFailure(120'000, L"fatal");
        CHECK(h.isTripped());
        CHECK(std::wstring(search::ExtensionHealth::stateName(h.state)) == L"TRIPPED");
        CHECK(!h.canRun(999'999));
        h.recordSuccess(999'999);
        CHECK(h.isTripped());
        CHECK(!h.canRun(999'999));

        // Manual restart clears TRIPPED
        h.manualRestart();
        CHECK(h.state == search::ExtensionHealth::State::Healthy);
        CHECK(h.canRun(1'000'000));
        CHECK(h.currentBackoffMs() == 0);
        CHECK(h.lastReason.empty());
    }

    // 6. downloadCrxFromStore input validation (no network call)
    {
        std::wstring err;
        CHECK(!search::downloadCrxFromStore(L"not-an-id", tmp / L"x.crx", L"159.0.0.0", err));
        CHECK(!err.empty());
        CHECK(!search::downloadCrxFromStore(validId, tmp / L"x.crx", L"159.0&evil=1", err));
        CHECK(!err.empty());
    }

    std::error_code ec;
    fs::remove_all(tmp, ec);
    std::cout << "PASS: " << g_passed << " extension checks passed.\n";
    return 0;
}
