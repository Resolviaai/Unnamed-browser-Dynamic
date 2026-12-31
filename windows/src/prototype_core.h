#pragma once

namespace search {

// active and closed refer to the list before erase. remaining is its size
// afterwards. CloseTab handles the optional previously active tab separately.
[[nodiscard]] constexpr int SelectionAfterClose(int active, int closed, int remaining) noexcept {
    if (remaining <= 0) return -1;
    if (active < 0) return 0;
    // Preserve a surviving tab by identity. If it was closed, the right
    // neighbour moves into its slot, or the previous tab wins at the end.
    const int candidate = active - (closed >= 0 && closed < active ? 1 : 0);
    return candidate < remaining ? candidate : remaining - 1;
}

} // namespace search
