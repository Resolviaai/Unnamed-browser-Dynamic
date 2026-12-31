#include "../src/prototype_core.h"
#include "../src/window_bounds.h"
#include "../src/search_prefs.h"

#include <cstdio>
#include <numeric>
#include <vector>

int main() {
    int checks = 0;
    int failures = 0;
    auto check = [&](bool ok, const char* name) {
        ++checks;
        if (!ok) {
            if (!failures) std::fprintf(stderr, "First failure in %s\n", name);
            ++failures;
        }
    };

    MONITORINFO monitor{sizeof(MONITORINFO)};
    monitor.rcMonitor = {-1920, -90, 0, 990};
    auto workArea = [&](RECT work, bool full, LONG x, LONG y, LONG width, LONG height, const char* name) {
        MINMAXINFO sizes{};
        monitor.rcWork = work;
        search::window::SetMaxBounds(sizes, monitor, full);
        check(sizes.ptMaxPosition.x == x && sizes.ptMaxPosition.y == y &&
              sizes.ptMaxSize.x == width && sizes.ptMaxSize.y == height, name);
    };
    workArea({-1920,-90,0,930}, false, 0,0,1920,1020, "bottom taskbar");
    workArea({-1920,-30,0,990}, false, 0,60,1920,1020, "top taskbar");
    workArea({-1860,-90,0,990}, false, 60,0,1860,1080, "left taskbar");
    workArea({-1920,-90,-60,990}, false, 0,0,1860,1080, "right taskbar");
    workArea({-1920,-90,0,930}, true, 0,0,1920,1080, "explicit fullscreen");
    workArea(monitor.rcMonitor, false, 0,0,1920,1080, "no reserved space");

    using search::SelectionAfterClose;
    check(SelectionAfterClose(0, 0, 0) == -1, "empty list");
    check(SelectionAfterClose(-1, 0, 1) == 0, "no previous selection");
    check(SelectionAfterClose(399, 127, 399) == 398, "many unloaded tabs");
    for (int count = 2; count <= 20; ++count) {
        for (int close = 0; close < count; ++close) {
            std::vector<int> survivors(count);
            std::iota(survivors.begin(), survivors.end(), 0);
            survivors.erase(survivors.begin() + close);
            for (int active = 0; active < count; ++active) {
                const int result = SelectionAfterClose(active, close, count - 1);
                const int neighbour = close + 1 < count ? close + 1 : close - 1;
                check(result >= 0 && result < count - 1 &&
                      survivors[result] == (active == close ? neighbour : active),
                      "tab identity after erase");
            }
        }
    }

    // Test the actual address implementation. Keep URL policy in search_prefs.h.
    using search::NormalizeAddress;
    check(NormalizeAddress(L"  ") == L"about:blank", "empty address");
    check(NormalizeAddress(L"  example.org/path  ") == L"https://example.org/path", "trim and default scheme");
    check(NormalizeAddress(L"http://example.org/") == L"https://example.org/", "HTTPS first");
    check(NormalizeAddress(L"localhost:8080") == L"http://localhost:8080", "loopback");
    check(NormalizeAddress(L"two words") == L"https://www.google.com/search?q=two%20words", "space encoding");
    check(NormalizeAddress(L"javascript:a.b()") == L"https://www.google.com/search?q=javascript%3Aa.b%28%29", "pseudo scheme");
    check(search::ApplySearchTemplate(L"https://example.org/?q=%s", L"a+b & \u00e9") ==
          L"https://example.org/?q=a%2Bb%20%26%20%C3%A9", "UTF-8 query");
    std::printf("Windows core: %d passed, %d failed\n", checks - failures, failures);
    return failures ? 1 : 0;
}
