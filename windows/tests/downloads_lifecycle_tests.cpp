// Unit + integration tests for windows/src/search_downloads.h and windows/src/search_lifecycle.h.
// Pass optional base URL as argv[1] (e.g. http://127.0.0.1:PORT) to run live WinHTTP Range server tests.
#include "../src/search_downloads.h"
#include "../src/search_lifecycle.h"

#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

static int g_passed = 0;
static int g_failed = 0;

static void Check(bool cond, const char* expr, int line) {
    if (cond) {
        ++g_passed;
    } else {
        ++g_failed;
        std::cerr << "FAIL line " << line << ": " << expr << "\n";
    }
}
#define EXPECT(x) Check((x), #x, __LINE__)

static std::vector<uint8_t> ExpectedPattern(size_t size, uint32_t seed) {
    std::vector<uint8_t> out(size);
    uint32_t x = seed;
    for (size_t i = 0; i < size; ++i) {
        x = x * 1664525u + 1013904223u;
        out[i] = static_cast<uint8_t>((x >> 16) & 0xFF);
    }
    return out;
}

static bool FileMatchesBytes(const fs::path& p, const std::vector<uint8_t>& expected) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    std::vector<uint8_t> actual((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return actual == expected;
}

static void TestDownloadPureHelpers() {
    using search::DownloadManager;

    // canHandleUrl
    EXPECT(DownloadManager::canHandleUrl(L"https://example.com/file.zip"));
    EXPECT(DownloadManager::canHandleUrl(L"http://127.0.0.1:8080/a/b.bin"));
    EXPECT(DownloadManager::canHandleUrl(L"HTTPS://EXAMPLE.COM/x.iso", L"GET"));
    EXPECT(!DownloadManager::canHandleUrl(L"https://example.com/file.zip", L"POST"));
    EXPECT(!DownloadManager::canHandleUrl(L"blob:https://example.com/1234"));
    EXPECT(!DownloadManager::canHandleUrl(L"data:text/plain;base64,SGVsbG8="));
    EXPECT(!DownloadManager::canHandleUrl(L"file:///C:/Windows/win.ini"));
    EXPECT(!DownloadManager::canHandleUrl(L"ftp://example.com/a.bin"));
    EXPECT(!DownloadManager::canHandleUrl(L"javascript:alert(1)"));
    EXPECT(!DownloadManager::canHandleUrl(L""));

    // planSegments
    {
        auto s = DownloadManager::planSegments(1024 * 1024, true, 8);
        EXPECT(s.size() == 1 && s[0].start == 0 && s[0].end == 1024 * 1024 - 1);
    }
    {
        int64_t sz = 2LL * 1024 * 1024;
        auto s = DownloadManager::planSegments(sz, true, 8);
        EXPECT(s.size() == 2);
        EXPECT(s[0].start == 0 && s[1].end == sz - 1 && s[0].end + 1 == s[1].start);
    }
    {
        int64_t sz = 100LL * 1024 * 1024 + 137;
        auto s = DownloadManager::planSegments(sz, true, 16);
        EXPECT(s.size() == 16);
        int64_t cursor = 0;
        for (const auto& seg : s) {
            EXPECT(seg.start == cursor);
            EXPECT(seg.end >= seg.start);
            cursor = seg.end + 1;
        }
        EXPECT(cursor == sz);
    }
    {
        auto s = DownloadManager::planSegments(50LL * 1024 * 1024, false, 8);
        EXPECT(s.size() == 1 && s[0].start == 0 && s[0].end == 50LL * 1024 * 1024 - 1);
    }
    {
        auto s = DownloadManager::planSegments(-1, true, 8);
        EXPECT(s.size() == 1 && s[0].start == 0 && s[0].end == -1);
    }
    {
        auto s = DownloadManager::planSegments(50LL * 1024 * 1024, true, 99);
        EXPECT(s.size() == 16); // clamped to 16
    }

    // parseContentDisposition
    {
        std::wstring name;
        EXPECT(DownloadManager::parseContentDisposition(L"attachment; filename=\"hello world.zip\"", name));
        EXPECT(name == L"hello world.zip");
        EXPECT(DownloadManager::parseContentDisposition(L"attachment; filename=plain.tar.gz; size=42", name));
        EXPECT(name == L"plain.tar.gz");
        EXPECT(DownloadManager::parseContentDisposition(L"attachment; filename=\"fallback.txt\"; filename*=UTF-8''my%20caf%C3%A9.txt", name));
        EXPECT(name == L"my caf\u00E9.txt");
        EXPECT(!DownloadManager::parseContentDisposition(L"inline", name));
    }

    // parseContentRange
    {
        int64_t a = 0, b = 0, t = 0;
        EXPECT(DownloadManager::parseContentRange(L"bytes 0-0/1000", a, b, t));
        EXPECT(a == 0 && b == 0 && t == 1000);
        EXPECT(DownloadManager::parseContentRange(L"bytes 500-999/1000", a, b, t));
        EXPECT(a == 500 && b == 999 && t == 1000);
        EXPECT(DownloadManager::parseContentRange(L"bytes 0-9/*", a, b, t));
        EXPECT(a == 0 && b == 9 && t == -1);
        EXPECT(!DownloadManager::parseContentRange(L"bytes */1000", a, b, t));
        EXPECT(!DownloadManager::parseContentRange(L"bytes 500-100/1000", a, b, t));
        EXPECT(!DownloadManager::parseContentRange(L"bytes 0-1000/1000", a, b, t));
        EXPECT(!DownloadManager::parseContentRange(L"items 0-5/10", a, b, t));
    }

    // sanitizeFileName
    EXPECT(DownloadManager::sanitizeFileName(L"../../evil.exe") == L"evil.exe");
    EXPECT(DownloadManager::sanitizeFileName(L"a<b>c:d\"e|f?g*h.txt") == L"a_b_c_d_e_f_g_h.txt");
    EXPECT(DownloadManager::sanitizeFileName(L"CON") == L"_CON");
    EXPECT(DownloadManager::sanitizeFileName(L"nul.txt") == L"_nul.txt");
    EXPECT(DownloadManager::sanitizeFileName(L"COM1.log") == L"_COM1.log");
    EXPECT(DownloadManager::sanitizeFileName(L"trailing...   ") == L"trailing");
    EXPECT(DownloadManager::sanitizeFileName(L"   ") == L"download");
    std::wstring veryLong(300, L'a');
    veryLong += L".zip";
    std::wstring sanLong = DownloadManager::sanitizeFileName(veryLong);
    EXPECT(sanLong.size() <= 180 && sanLong.ends_with(L".zip"));
}

static void TestDownloadLiveServer(const std::wstring& baseUrl) {
    using namespace search;
    fs::path tmpRoot = fs::temp_directory_path() / L"search_dl_unit_tests";
    std::error_code ec;
    fs::remove_all(tmpRoot, ec);
    fs::path destDir = tmpRoot / L"downloads";
    fs::path sidecarDir = tmpRoot / L"sidecars";
    fs::create_directories(destDir, ec);
    fs::create_directories(sidecarDir, ec);

    // 1. Segmented parallel download (6 MB, maxConnections=6) + Content-Disposition + duplicate filename
    std::cerr << "[STEP 1] ranged6m\n" << std::flush;
    {
        DownloadManager mgr(6, sidecarDir);
        EXPECT(mgr.maxConnections() == 6);
        mgr.setMaxConnections(99);
        EXPECT(mgr.maxConnections() == 16);
        mgr.setMaxConnections(6);

        std::atomic<int> changes{0};
        mgr.setOnChange([&]() { changes.fetch_add(1, std::memory_order_relaxed); });

        int64_t id1 = mgr.enqueue(baseUrl + L"/ranged6m", destDir, L"", L"", L"SearchTest/1.0", L"");
        EXPECT(id1 > 0);
        EXPECT(mgr.waitForDownload(id1, 20000));
        DownloadSnapshot s1;
        EXPECT(mgr.getSnapshot(id1, s1));
        EXPECT(s1.state == DownloadState::Completed);
        EXPECT(s1.supportsRanges);
        EXPECT(s1.totalSegments == 6);
        EXPECT(s1.fileName == L"bundle-6m.bin");
        EXPECT(s1.totalBytes == 6LL * 1024 * 1024);
        EXPECT(s1.receivedBytes == s1.totalBytes);
        EXPECT(changes.load() > 0);
        auto expect6m = ExpectedPattern(6 * 1024 * 1024, 0x12345678u);
        EXPECT(FileMatchesBytes(s1.destPath, expect6m));

        // Second download of same file picks unique "(1)" name
        int64_t id2 = mgr.enqueue(baseUrl + L"/ranged6m", destDir);
        EXPECT(mgr.waitForDownload(id2, 20000));
        DownloadSnapshot s2;
        EXPECT(mgr.getSnapshot(id2, s2));
        EXPECT(s2.state == DownloadState::Completed);
        EXPECT(s2.fileName == L"bundle-6m (1).bin");
        EXPECT(FileMatchesBytes(s2.destPath, expect6m));

        // clearCompleted removes both
        EXPECT(mgr.clearCompleted() == 2);
        EXPECT(mgr.snapshot().empty());
    }

    // 2. Single-stream fallback (server lacks Range support)
    std::cerr << "[STEP 2] norange\n" << std::flush;
    {
        DownloadManager mgr(8, sidecarDir);
        int64_t id = mgr.enqueue(baseUrl + L"/norange", destDir, L"single.bin");
        EXPECT(mgr.waitForDownload(id, 20000));
        DownloadSnapshot s;
        EXPECT(mgr.getSnapshot(id, s));
        EXPECT(s.state == DownloadState::Completed);
        EXPECT(!s.supportsRanges);
        EXPECT(s.totalSegments == 1);
        EXPECT(FileMatchesBytes(s.destPath, ExpectedPattern(3 * 1024 * 1024, 0x87654321u)));
    }

    // 3. Small file (<2 MB) with Range support still uses 1 segment
    std::cerr << "[STEP 3] small512k\n" << std::flush;
    {
        DownloadManager mgr(8, sidecarDir);
        int64_t id = mgr.enqueue(baseUrl + L"/small512k", destDir, L"small.bin");
        EXPECT(mgr.waitForDownload(id, 15000));
        DownloadSnapshot s;
        EXPECT(mgr.getSnapshot(id, s));
        EXPECT(s.state == DownloadState::Completed);
        EXPECT(s.totalSegments == 1);
        EXPECT(FileMatchesBytes(s.destPath, ExpectedPattern(512 * 1024, 0xCAFEBABEu)));
    }

    // 4. HEAD 405 -> fallback GET Range: bytes=0-0 -> segmented download
    std::cerr << "[STEP 4] nohead4m\n" << std::flush;
    {
        DownloadManager mgr(4, sidecarDir);
        int64_t id = mgr.enqueue(baseUrl + L"/nohead4m", destDir, L"nohead.bin");
        EXPECT(mgr.waitForDownload(id, 20000));
        DownloadSnapshot s;
        EXPECT(mgr.getSnapshot(id, s));
        EXPECT(s.state == DownloadState::Completed);
        EXPECT(s.supportsRanges);
        EXPECT(s.totalSegments == 4);
        EXPECT(FileMatchesBytes(s.destPath, ExpectedPattern(4 * 1024 * 1024, 0x0F0E0D0Cu)));
    }

    // 5. Pause + sidecar security (no cookies leaked!) + destroy manager + restart + loadPendingSidecars + resume
    std::cerr << "[STEP 5] pause-resume\n" << std::flush;
    {
        int64_t pausedRx = 0;
        std::wstring sidecarFileContent;
        {
            DownloadManager mgr(4, sidecarDir);
            int64_t id = mgr.enqueue(baseUrl + L"/slow4m", destDir, L"resumed.bin",
                                     L"session=COOKIE_SECRET_DO_NOT_PERSIST");
            EXPECT(id > 0);
            bool sawProgress = false;
            bool sawSpeed = false;
            for (int i = 0; i < 120; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                DownloadSnapshot s;
                if (mgr.getSnapshot(id, s)) {
                    if (s.speedBytesPerSec > 0.0) sawSpeed = true;
                    if (s.receivedBytes >= 128 * 1024 && s.receivedBytes < 3 * 1024 * 1024) {
                        sawProgress = true;
                        break;
                    }
                }
            }
            EXPECT(sawProgress);
            EXPECT(sawSpeed);
            EXPECT(mgr.pause(id));
            DownloadSnapshot sPaused;
            EXPECT(mgr.getSnapshot(id, sPaused));
            EXPECT(sPaused.state == DownloadState::Paused);
            EXPECT(sPaused.receivedBytes > 0 && sPaused.receivedBytes < 4LL * 1024 * 1024);
            pausedRx = sPaused.receivedBytes;

            // Verify sidecar exists and does NOT contain cookie secret.
            bool foundSidecar = false;
            for (const auto& entry : fs::directory_iterator(sidecarDir, ec)) {
                if (entry.path().extension() == L".searchdl") {
                    foundSidecar = true;
                    std::ifstream sf(entry.path(), std::ios::binary);
                    std::string raw((std::istreambuf_iterator<char>(sf)), std::istreambuf_iterator<char>());
                    EXPECT(raw.find("COOKIE_SECRET_DO_NOT_PERSIST") == std::string::npos);
                    EXPECT(raw.find("\"segments\"") != std::string::npos);
                }
            }
            EXPECT(foundSidecar);
        } // mgr destroyed here — must join threads cleanly without crash

        // New manager simulates process restart!
        DownloadManager mgr2(4, sidecarDir);
        EXPECT(mgr2.loadPendingSidecars(sidecarDir) == 1);
        auto list = mgr2.snapshot();
        EXPECT(list.size() == 1);
        EXPECT(list[0].state == DownloadState::Paused);
        EXPECT(list[0].receivedBytes == pausedRx);
        EXPECT(mgr2.resume(list[0].id));
        EXPECT(mgr2.waitForDownload(list[0].id, 30000));
        DownloadSnapshot sDone;
        EXPECT(mgr2.getSnapshot(list[0].id, sDone));
        EXPECT(sDone.state == DownloadState::Completed);
        EXPECT(FileMatchesBytes(sDone.destPath, ExpectedPattern(4 * 1024 * 1024, 0x55AA55AAu)));
    }

    // 6. Zero-byte file & 404 failure & retry & cancel
    std::cerr << "[STEP 6] empty-404-retry-cancel\n" << std::flush;
    {
        DownloadManager mgr(4, sidecarDir);
        int64_t zId = mgr.enqueue(baseUrl + L"/empty", destDir, L"empty.txt");
        EXPECT(mgr.waitForDownload(zId, 10000));
        DownloadSnapshot zs;
        EXPECT(mgr.getSnapshot(zId, zs));
        EXPECT(zs.state == DownloadState::Completed && zs.totalBytes == 0 && fs::exists(zs.destPath));

        int64_t fId = mgr.enqueue(baseUrl + L"/missing404", destDir, L"nope.bin");
        EXPECT(mgr.waitForDownload(fId, 10000));
        DownloadSnapshot fsSnap;
        EXPECT(mgr.getSnapshot(fId, fsSnap));
        EXPECT(fsSnap.state == DownloadState::Failed && !fsSnap.error.empty());
        EXPECT(mgr.retry(fId));
        EXPECT(mgr.waitForDownload(fId, 10000));
        EXPECT(mgr.remove(fId));

        int64_t cId = mgr.enqueue(baseUrl + L"/slow4m", destDir, L"cancelme.bin");
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        EXPECT(mgr.cancel(cId));
        DownloadSnapshot cs;
        EXPECT(mgr.getSnapshot(cId, cs));
        EXPECT(cs.state == DownloadState::Cancelled);
        EXPECT(!fs::exists(destDir / L"cancelme.bin.searchpart"));
    }

    // 7. Range-ignoring server with Accept-Ranges lie -> graceful fallback to single-stream
    std::cerr << "[STEP 7] lierange\n" << std::flush;
    {
        DownloadManager mgr(4, sidecarDir);
        int64_t id = mgr.enqueue(baseUrl + L"/lierange", destDir, L"lie.bin");
        EXPECT(mgr.waitForDownload(id, 20000));
        DownloadSnapshot s;
        EXPECT(mgr.getSnapshot(id, s));
        EXPECT(s.state == DownloadState::Completed);
        EXPECT(!s.supportsRanges);
        EXPECT(FileMatchesBytes(s.destPath, ExpectedPattern(3 * 1024 * 1024, 0x13579BDFu)));
    }

    // 8. Private download never writes .searchdl sidecar to disk
    std::cerr << "[STEP 8] private-no-sidecar\n" << std::flush;
    {
        fs::path privSidecars = tmpRoot / L"priv_sidecars";
        fs::create_directories(privSidecars, ec);
        DownloadManager mgr(4, privSidecars);
        int64_t id = mgr.enqueue(baseUrl + L"/slow4m", destDir, L"priv.bin", L"tok=secret", L"", L"", /*isPrivate=*/true);
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        EXPECT(mgr.pause(id));
        DownloadSnapshot s;
        EXPECT(mgr.getSnapshot(id, s));
        EXPECT(s.isPrivate && !s.resumable);
        bool anySidecar = false;
        for (const auto& entry : fs::directory_iterator(privSidecars, ec)) {
            if (entry.path().extension() == L".searchdl") anySidecar = true;
        }
        EXPECT(!anySidecar);
        EXPECT(mgr.cancel(id));
    }

    fs::remove_all(tmpRoot, ec);
}

static void TestLifecycleManager() {
    using namespace search;

    constexpr uint64_t GiB = 1024ULL * 1024ULL * 1024ULL;
    // Exact RAM tier mapping from WINDOWS11-PLAN.md / brief
    EXPECT(TabLifecycleManager::computeLiveBudget(2ULL * GiB) == 4);
    EXPECT(TabLifecycleManager::computeLiveBudget(4ULL * GiB) == 4);
    EXPECT(TabLifecycleManager::computeLiveBudget(6ULL * GiB) == 7);
    EXPECT(TabLifecycleManager::computeLiveBudget(8ULL * GiB) == 7);
    EXPECT(TabLifecycleManager::computeLiveBudget(16ULL * GiB) == 10);
    EXPECT(TabLifecycleManager::computeLiveBudget(32ULL * GiB) == 16);
    EXPECT(TabLifecycleManager::computeLiveBudget(64ULL * GiB) == 20);
    EXPECT(TabLifecycleManager::computeLiveBudget(16ULL * GiB, 14) == 14);
    EXPECT(TabLifecycleManager::computeLiveBudget(16ULL * GiB, 999) == 256);
    EXPECT(TabLifecycleManager::computeLiveBudget(16ULL * GiB, 0, 88, true) == 7);
    EXPECT(TabLifecycleManager::computeLiveBudget(16ULL * GiB, 0, 95, true) == 5);

    auto mem = TabLifecycleManager::detectMemoryInfo();
    EXPECT(mem.totalPhysBytes > 0);

    // Budget eviction + protection + pinned priority (not blind exemption!)
    LifecycleConfig cfg;
    cfg.userLiveBudgetOverride = 3;
    cfg.pinnedRetentionBonusMs = 30ULL * 60 * 1000;
    cfg.lowMemoryAfterMs = 5000;
    cfg.suspendAfterMs = 60000;
    cfg.watchdogDiscardBytes = 2ULL * GiB;
    cfg.watchdogMinIdleMs = 10000;

    TabLifecycleManager mgr(cfg);
    uint64_t now = 100ULL * 60 * 1000; // 100 min

    auto add = [&](int64_t id, TabLifecycleState st, uint64_t lastActive, bool pinned = false, uint64_t ram = 100 * 1024 * 1024) {
        TabLifecycleEntry e;
        e.tabId = id;
        e.state = st;
        e.lastActiveTickMs = lastActive;
        e.isPinned = pinned;
        e.estimatedPrivateBytes = ram;
        mgr.upsertTab(e);
        return e;
    };

    // 7 live tabs with budget=3 -> must evict 4 unprotected tabs!
    add(1, TabLifecycleState::Active, now); // protected
    { auto e = add(2, TabLifecycleState::Background, 1000); e.isPlayingAudio = true; mgr.upsertTab(e); } // protected
    { auto e = add(3, TabLifecycleState::Background, 2000); e.hasActiveDownload = true; mgr.upsertTab(e); } // protected
    { auto e = add(4, TabLifecycleState::Background, 3000); e.hasUnsavedForm = true; mgr.upsertTab(e); } // protected
    { auto e = add(5, TabLifecycleState::Background, 4000); e.isScreenSharing = true; mgr.upsertTab(e); } // protected
    { auto e = add(6, TabLifecycleState::Background, 5000); e.isKeepAwake = true; mgr.upsertTab(e); } // protected
    add(7, TabLifecycleState::Background, now - 40ULL * 60 * 1000, /*pinned=*/true);  // eff = now - 10m
    add(8, TabLifecycleState::Background, now - 20ULL * 60 * 1000, /*pinned=*/false); // eff = now - 20m (evicted BEFORE 7!)
    add(9, TabLifecycleState::Background, now - 80ULL * 60 * 1000, /*pinned=*/true);  // eff = now - 50m (evicted FIRST, proving pinned is NOT blindly exempt!)
    add(10, TabLifecycleState::Background, now - 5ULL * 60 * 1000, /*pinned=*/false); // eff = now - 5m

    auto acts = mgr.evaluate(now, 50);
    std::vector<int64_t> discarded;
    for (const auto& a : acts) {
        if (a.kind == LifecycleActionKind::DiscardController) {
            discarded.push_back(a.tabId);
        }
        mgr.applyAction(a);
    }
    // Protected tabs 1..6 MUST never be discarded!
    for (int64_t pid : {1, 2, 3, 4, 5, 6}) {
        TabLifecycleEntry t;
        EXPECT(mgr.getTab(pid, t));
        EXPECT(t.state != TabLifecycleState::Discarded);
        EXPECT(t.state != TabLifecycleState::Suspended);
    }
    // Eviction order among unprotected (9, 8, 7, 10): 9 (eff -50m), 8 (eff -20m), 7 (eff -10m), 10 (eff -5m)
    EXPECT(discarded.size() == 4);
    EXPECT(discarded[0] == 9 && discarded[1] == 8 && discarded[2] == 7 && discarded[3] == 10);

    // Watchdog >2 GB inactive discard trigger even when under budget
    TabLifecycleManager wd(cfg);
    TabLifecycleEntry activeBig;
    activeBig.tabId = 1; activeBig.state = TabLifecycleState::Active;
    activeBig.lastActiveTickMs = now; activeBig.estimatedPrivateBytes = 3ULL * GiB;
    wd.upsertTab(activeBig);

    TabLifecycleEntry bgBig;
    bgBig.tabId = 2; bgBig.state = TabLifecycleState::Background;
    bgBig.lastActiveTickMs = now - 20000; bgBig.estimatedPrivateBytes = 2ULL * GiB + 1;
    wd.upsertTab(bgBig);

    auto wdActs = wd.evaluate(now, 50);
    EXPECT(wdActs.size() == 1 && wdActs[0].tabId == 2 && wdActs[0].kind == LifecycleActionKind::DiscardController);

    // Protected resume from Suspended
    TabLifecycleManager resMgr(cfg);
    TabLifecycleEntry susAudio;
    susAudio.tabId = 10; susAudio.state = TabLifecycleState::Suspended;
    susAudio.lastActiveTickMs = now - 120000; susAudio.isPlayingAudio = true;
    resMgr.upsertTab(susAudio);
    auto rActs = resMgr.evaluate(now, 40);
    EXPECT(rActs.size() == 1 && rActs[0].tabId == 10 && rActs[0].kind == LifecycleActionKind::RestoreNormal);
    resMgr.applyAction(rActs[0]);

    // Progressive SetMemoryLow -> TrySuspend + idempotency
    TabLifecycleManager prog(cfg);
    TabLifecycleEntry bg;
    bg.tabId = 42; bg.state = TabLifecycleState::Background; bg.lastActiveTickMs = 10000;
    prog.upsertTab(bg);

    auto aLow = prog.evaluate(16000, 40);
    EXPECT(aLow.size() == 1 && aLow[0].kind == LifecycleActionKind::SetMemoryLow);
    prog.applyAction(aLow[0]);
    EXPECT(prog.evaluate(16000, 40).empty()); // idempotent!

    auto aSus = prog.evaluate(80000, 40);
    EXPECT(aSus.size() == 1 && aSus[0].kind == LifecycleActionKind::TrySuspend);
    prog.applyAction(aSus[0]);
    EXPECT(prog.evaluate(80000, 40).empty()); // idempotent!

    // 400-tab scale sanity test (16 GB -> budget 10)
    LifecycleConfig scaleCfg;
    scaleCfg.userLiveBudgetOverride = 0;
    TabLifecycleManager scale(scaleCfg);
    scale.setSimulatedTotalPhysBytes(16ULL * GiB);
    scale.upsertTab({1, TabLifecycleState::Active, now});
    for (int i = 2; i <= 400; ++i) {
        TabLifecycleEntry e;
        e.tabId = i;
        e.state = (i <= 50) ? TabLifecycleState::Background : TabLifecycleState::Unloaded;
        e.lastActiveTickMs = now - static_cast<uint64_t>(i) * 1000;
        scale.upsertTab(e);
    }
    auto sActs = scale.evaluate(now, 50);
    for (const auto& a : sActs) scale.applyAction(a);
    EXPECT(scale.liveControllerCount() == 10);
}

static void TestStoragePrunerAndFramePacer() {
    using namespace search;

    // StoragePruner directory TTL + size cap
    fs::path dir = fs::temp_directory_path() / L"search_pruner_unit_tests";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);

    auto writeBytes = [&](const wchar_t* name, size_t n, int ageSeconds) {
        fs::path p = dir / name;
        std::ofstream f(p, std::ios::binary);
        std::string payload(n, 'x');
        f.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        f.close();
        auto wt = fs::file_time_type::clock::now() - std::chrono::seconds(ageSeconds);
        fs::last_write_time(p, wt, ec);
    };

    writeBytes(L"old.cache", 1000, 3600);
    writeBytes(L"mid.cache", 1000, 300);
    writeBytes(L"new.cache", 1000, 10);
    EXPECT(StoragePruner::directorySizeBytes(dir) == 3000);

    auto res = StoragePruner::pruneDirectory(dir, 1200, 1800);
    EXPECT(res.filesRemoved == 2); // old.cache by TTL, mid.cache by size cap
    EXPECT(res.bytesFreed == 2000);
    EXPECT(fs::exists(dir / L"new.cache"));
    EXPECT(!fs::exists(dir / L"old.cache"));
    EXPECT(!fs::exists(dir / L"mid.cache"));
    fs::remove_all(dir, ec);

    // History entry pruning
    struct Hist { int id; int64_t ts; };
    std::vector<Hist> hist = {{1, 100}, {2, 950}, {3, 980}, {4, 990}, {5, 995}};
    size_t removed = StoragePruner::pruneHistoryEntries(hist, 2, 100, [](const Hist& h) { return h.ts; }, 1000);
    EXPECT(removed == 3);
    EXPECT(hist.size() == 2 && hist[0].id == 4 && hist[1].id == 5);

    // FramePacer + AnimatedValue (headless mode, zero timers when idle)
    FramePacer pacer(nullptr, 1);
    EXPECT(!pacer.isActive());
    EXPECT(pacer.refreshRateHz() >= 30 && pacer.refreshRateHz() <= 360);
    pacer.requestFrame();
    EXPECT(pacer.isActive());
    double dt = pacer.beginFrame();
    EXPECT(dt >= 0.0 && dt <= FramePacer::kMaxFrameDtSeconds);
    pacer.endFrame(false);
    EXPECT(!pacer.isActive()); // killed when settled!

    // Frame-rate independence: 60 Hz vs 144 Hz converge to same value after 0.25 s
    AnimatedValue a60(0.0, 0.0005), a144(0.0, 0.0005);
    a60.setTarget(100.0);
    a144.setTarget(100.0);
    for (int i = 0; i < 15; ++i) a60.step(1.0 / 60.0, 12.0);
    for (int i = 0; i < 36; ++i) a144.step(1.0 / 144.0, 12.0);
    EXPECT(std::fabs(a60.value - a144.value) < 0.05);
    for (int i = 0; i < 200; ++i) a60.step(1.0 / 60.0, 12.0);
    EXPECT(a60.isSettled() && a60.value == 100.0);
}

int wmain(int argc, wchar_t** argv) {
    TestDownloadPureHelpers();
    TestLifecycleManager();
    TestStoragePrunerAndFramePacer();
    if (argc >= 2 && argv[1][0] != L'\0') {
        TestDownloadLiveServer(argv[1]);
    }
    std::cout << "SUMMARY: passed=" << g_passed << " failed=" << g_failed << "\n";
    return g_failed == 0 ? 0 : 1;
}
