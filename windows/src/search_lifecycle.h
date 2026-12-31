// Adaptive 5-state RAM-aware tab lifecycle manager, compact storage pruner,
// and high-precision display-refresh FramePacer for Search for Windows.
// Standalone C++20 header-only module. Zero timers when idle.
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <limits>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#pragma comment(lib, "user32.lib")

namespace search {

enum class TabLifecycleState : uint8_t {
    Unloaded = 0,
    Active,
    Background,
    Suspended,
    Discarded
};

enum class LifecycleActionKind : uint8_t {
    SetMemoryLow = 0,
    TrySuspend,
    DiscardController,
    RestoreNormal
};

inline const wchar_t* TabLifecycleStateName(TabLifecycleState s) noexcept {
    switch (s) {
    case TabLifecycleState::Unloaded:   return L"unloaded";
    case TabLifecycleState::Active:     return L"active";
    case TabLifecycleState::Background: return L"background";
    case TabLifecycleState::Suspended:  return L"suspended";
    case TabLifecycleState::Discarded:  return L"discarded";
    }
    return L"unloaded";
}

inline const wchar_t* LifecycleActionName(LifecycleActionKind k) noexcept {
    switch (k) {
    case LifecycleActionKind::SetMemoryLow:      return L"SetMemoryLow";
    case LifecycleActionKind::TrySuspend:        return L"TrySuspend";
    case LifecycleActionKind::DiscardController: return L"DiscardController";
    case LifecycleActionKind::RestoreNormal:     return L"RestoreNormal";
    }
    return L"";
}

struct MemoryInfo {
    uint64_t totalPhysBytes = 0;
    uint64_t availPhysBytes = 0;
    uint32_t memoryLoadPercent = 0;
};

struct TabLifecycleEntry {
    int64_t tabId = 0;
    TabLifecycleState state = TabLifecycleState::Unloaded;
    uint64_t lastActiveTickMs = 0;
    bool isPinned = false;
    bool isPlayingAudio = false;
    bool hasActiveDownload = false;
    bool hasUnsavedForm = false;
    bool isScreenSharing = false;
    bool isKeepAwake = false;
    bool isPrivate = false;
    bool isVisibleInSplit = false;
    bool lowMemoryRequested = false;
    uint64_t estimatedPrivateBytes = 0;

    bool hasLiveController() const noexcept {
        return state == TabLifecycleState::Active ||
               state == TabLifecycleState::Background ||
               state == TabLifecycleState::Suspended;
    }

    bool isProtected() const noexcept {
        return state == TabLifecycleState::Active ||
               isVisibleInSplit ||
               isPlayingAudio ||
               hasActiveDownload ||
               hasUnsavedForm ||
               isScreenSharing ||
               isKeepAwake;
    }
};

struct LifecycleConfig {
    int userLiveBudgetOverride = 0; // 0 = auto from installed physical RAM
    uint64_t lowMemoryAfterMs = 5ULL * 1000;
    uint64_t suspendAfterMs = 60ULL * 1000;
    uint64_t discardAfterMs = 0; // 0 = rely on RAM budget + watchdog only
    uint64_t pinnedRetentionBonusMs = 30ULL * 60 * 1000; // higher priority, NOT blind exemption
    uint64_t watchdogDiscardBytes = 2ULL * 1024 * 1024 * 1024; // > 2 GB inactive renderer watchdog
    uint64_t watchdogMinIdleMs = 10ULL * 1000;
    bool enablePressureTightening = true;
    uint32_t highPressurePercent = 85;
    uint32_t criticalPressurePercent = 92;
};

struct LifecycleAction {
    int64_t tabId = 0;
    LifecycleActionKind kind = LifecycleActionKind::SetMemoryLow;
    TabLifecycleState targetState = TabLifecycleState::Background;
    const wchar_t* reason = L"";
    uint64_t estimatedPrivateBytes = 0;
};

class TabLifecycleManager {
public:
    static constexpr uint64_t kGiB = 1024ULL * 1024ULL * 1024ULL;

    explicit TabLifecycleManager(LifecycleConfig cfg = {})
        : m_config(cfg), m_detectedMemory(detectMemoryInfo()) {}

    static MemoryInfo detectMemoryInfo() noexcept {
        MEMORYSTATUSEX ms{};
        ms.dwLength = sizeof(ms);
        MemoryInfo info;
        if (GlobalMemoryStatusEx(&ms)) {
            info.totalPhysBytes = ms.ullTotalPhys;
            info.availPhysBytes = ms.ullAvailPhys;
            info.memoryLoadPercent = ms.dwMemoryLoad;
        }
        return info;
    }

    // Adaptive live-controller budget matching WINDOWS11-PLAN.md:
    // <=4 GB -> 4, <=8 GB -> 7, <=16 GB -> 10, <=32 GB -> 16, >32 GB -> 20 (plus user override).
    static int computeLiveBudget(
        uint64_t totalPhysBytes,
        int userOverride = 0,
        uint32_t memoryLoadPercent = 0,
        bool enablePressureTightening = false,
        uint32_t highPressurePercent = 85,
        uint32_t criticalPressurePercent = 92) noexcept {
        if (userOverride > 0) {
            return std::clamp(userOverride, 1, 256);
        }
        int base = 20;
        if (totalPhysBytes <= 4ULL * kGiB)       base = 4;
        else if (totalPhysBytes <= 8ULL * kGiB)  base = 7;
        else if (totalPhysBytes <= 16ULL * kGiB) base = 10;
        else if (totalPhysBytes <= 32ULL * kGiB) base = 16;
        else                                     base = 20;

        if (enablePressureTightening) {
            if (memoryLoadPercent >= criticalPressurePercent) {
                base = std::max(2, base / 2);
            } else if (memoryLoadPercent >= highPressurePercent) {
                base = std::max(3, (base * 3) / 4);
            }
        }
        return base;
    }

    void setConfig(const LifecycleConfig& cfg) {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_config = cfg;
    }

    LifecycleConfig config() const {
        std::lock_guard<std::mutex> lk(m_mutex);
        return m_config;
    }

    void setUserBudgetOverride(int limit) {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_config.userLiveBudgetOverride = std::max(0, limit);
    }

    void setSimulatedTotalPhysBytes(uint64_t bytes) {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_simulatedTotalPhysBytes = bytes;
    }

    uint64_t totalPhysBytes() const {
        std::lock_guard<std::mutex> lk(m_mutex);
        return m_simulatedTotalPhysBytes > 0 ? m_simulatedTotalPhysBytes : m_detectedMemory.totalPhysBytes;
    }

    int liveBudget(std::optional<uint32_t> memoryLoadPercentOverride = std::nullopt) const {
        std::lock_guard<std::mutex> lk(m_mutex);
        uint64_t total = m_simulatedTotalPhysBytes > 0 ? m_simulatedTotalPhysBytes : m_detectedMemory.totalPhysBytes;
        uint32_t load = memoryLoadPercentOverride.has_value()
            ? *memoryLoadPercentOverride
            : detectMemoryInfo().memoryLoadPercent;
        return computeLiveBudget(total, m_config.userLiveBudgetOverride, load,
                                 m_config.enablePressureTightening,
                                 m_config.highPressurePercent,
                                 m_config.criticalPressurePercent);
    }

    void upsertTab(const TabLifecycleEntry& entry) {
        std::lock_guard<std::mutex> lk(m_mutex);
        auto it = m_tabs.find(entry.tabId);
        if (it != m_tabs.end()) {
            bool prevLow = it->second.lowMemoryRequested;
            it->second = entry;
            if (entry.state == TabLifecycleState::Active ||
                entry.state == TabLifecycleState::Unloaded ||
                entry.state == TabLifecycleState::Discarded) {
                it->second.lowMemoryRequested = false;
            } else if (!entry.lowMemoryRequested && prevLow && entry.state == TabLifecycleState::Background) {
                it->second.lowMemoryRequested = prevLow;
            }
        } else {
            m_tabs[entry.tabId] = entry;
        }
    }

    void removeTab(int64_t tabId) {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_tabs.erase(tabId);
    }

    void clear() {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_tabs.clear();
    }

    bool getTab(int64_t tabId, TabLifecycleEntry& out) const {
        std::lock_guard<std::mutex> lk(m_mutex);
        auto it = m_tabs.find(tabId);
        if (it == m_tabs.end()) return false;
        out = it->second;
        return true;
    }

    size_t tabCount() const {
        std::lock_guard<std::mutex> lk(m_mutex);
        return m_tabs.size();
    }

    size_t liveControllerCount() const {
        std::lock_guard<std::mutex> lk(m_mutex);
        size_t count = 0;
        for (const auto& [_, t] : m_tabs) {
            if (t.hasLiveController()) ++count;
        }
        return count;
    }

    void activateTab(int64_t tabId, uint64_t nowMs) {
        std::lock_guard<std::mutex> lk(m_mutex);
        for (auto& [id, t] : m_tabs) {
            if (id == tabId) {
                t.state = TabLifecycleState::Active;
                t.lastActiveTickMs = nowMs;
                t.lowMemoryRequested = false;
            } else if (t.state == TabLifecycleState::Active) {
                t.state = TabLifecycleState::Background;
            }
        }
    }

    void setState(int64_t tabId, TabLifecycleState state) {
        std::lock_guard<std::mutex> lk(m_mutex);
        auto it = m_tabs.find(tabId);
        if (it == m_tabs.end()) return;
        it->second.state = state;
        if (state != TabLifecycleState::Background) {
            it->second.lowMemoryRequested = false;
        }
    }

    void setFlags(
        int64_t tabId,
        bool isPinned,
        bool isPlayingAudio,
        bool hasActiveDownload,
        bool hasUnsavedForm,
        bool isScreenSharing,
        bool isKeepAwake,
        bool isPrivate,
        bool isVisibleInSplit = false) {
        std::lock_guard<std::mutex> lk(m_mutex);
        auto it = m_tabs.find(tabId);
        if (it == m_tabs.end()) return;
        auto& t = it->second;
        t.isPinned = isPinned;
        t.isPlayingAudio = isPlayingAudio;
        t.hasActiveDownload = hasActiveDownload;
        t.hasUnsavedForm = hasUnsavedForm;
        t.isScreenSharing = isScreenSharing;
        t.isKeepAwake = isKeepAwake;
        t.isPrivate = isPrivate;
        t.isVisibleInSplit = isVisibleInSplit;
    }

    void setEstimatedPrivateBytes(int64_t tabId, uint64_t bytes) {
        std::lock_guard<std::mutex> lk(m_mutex);
        auto it = m_tabs.find(tabId);
        if (it == m_tabs.end()) return;
        it->second.estimatedPrivateBytes = bytes;
    }

    // Call after host executes an action returned by evaluate() so repeated evaluations remain idempotent.
    void applyAction(const LifecycleAction& action) {
        std::lock_guard<std::mutex> lk(m_mutex);
        auto it = m_tabs.find(action.tabId);
        if (it == m_tabs.end()) return;
        switch (action.kind) {
        case LifecycleActionKind::SetMemoryLow:
            it->second.lowMemoryRequested = true;
            break;
        case LifecycleActionKind::TrySuspend:
            it->second.state = TabLifecycleState::Suspended;
            it->second.lowMemoryRequested = true;
            break;
        case LifecycleActionKind::DiscardController:
            it->second.state = TabLifecycleState::Discarded;
            it->second.lowMemoryRequested = false;
            it->second.estimatedPrivateBytes = 0;
            break;
        case LifecycleActionKind::RestoreNormal:
            it->second.lowMemoryRequested = false;
            it->second.state = action.targetState;
            break;
        }
    }

    // Evaluates desired lifecycle transitions without mutating tab state until applyAction() is called.
    std::vector<LifecycleAction> evaluate(
        uint64_t nowMs,
        std::optional<uint32_t> memoryLoadPercentOverride = std::nullopt) const {
        std::lock_guard<std::mutex> lk(m_mutex);
        std::vector<LifecycleAction> actions;

        uint64_t totalPhys = m_simulatedTotalPhysBytes > 0
            ? m_simulatedTotalPhysBytes
            : m_detectedMemory.totalPhysBytes;
        uint32_t memLoad = memoryLoadPercentOverride.has_value()
            ? *memoryLoadPercentOverride
            : detectMemoryInfo().memoryLoadPercent;
        int budget = computeLiveBudget(totalPhys, m_config.userLiveBudgetOverride, memLoad,
                                       m_config.enablePressureTightening,
                                       m_config.highPressurePercent,
                                       m_config.criticalPressurePercent);

        std::unordered_map<int64_t, bool> scheduledDiscard;
        std::unordered_map<int64_t, bool> scheduledRestore;
        int liveCount = 0;

        // 1. Protect active / audio / download / unsaved-form / screen-share / keep-awake / split tabs.
        //    Restore any protected tab that had been put into Low memory or Suspended.
        for (const auto& [id, t] : m_tabs) {
            if (t.hasLiveController()) ++liveCount;
            if (!t.isProtected()) continue;
            if (t.state == TabLifecycleState::Suspended) {
                actions.push_back({id, LifecycleActionKind::RestoreNormal,
                                   TabLifecycleState::Background, L"protected-resume", t.estimatedPrivateBytes});
                scheduledRestore[id] = true;
            } else if ((t.state == TabLifecycleState::Active || t.state == TabLifecycleState::Background) &&
                       t.lowMemoryRequested) {
                actions.push_back({id, LifecycleActionKind::RestoreNormal, t.state, L"protected-normal-mem", t.estimatedPrivateBytes});
                scheduledRestore[id] = true;
            }
        }

        // 2. Inactive renderer watchdog (>2 GB default) discards runaway unprotected background/suspended tabs.
        for (const auto& [id, t] : m_tabs) {
            if (t.isProtected()) continue;
            if (t.state != TabLifecycleState::Background && t.state != TabLifecycleState::Suspended) continue;
            uint64_t idleMs = (nowMs >= t.lastActiveTickMs) ? (nowMs - t.lastActiveTickMs) : 0;
            if (m_config.watchdogDiscardBytes > 0 &&
                t.estimatedPrivateBytes > m_config.watchdogDiscardBytes &&
                idleMs >= m_config.watchdogMinIdleMs) {
                actions.push_back({id, LifecycleActionKind::DiscardController,
                                   TabLifecycleState::Discarded, L"watchdog-ram-limit", t.estimatedPrivateBytes});
                scheduledDiscard[id] = true;
                --liveCount;
            }
        }

        // 3. Optional idle-time discard threshold (disabled when discardAfterMs == 0).
        if (m_config.discardAfterMs > 0) {
            for (const auto& [id, t] : m_tabs) {
                if (t.isProtected() || scheduledDiscard.count(id)) continue;
                if (t.state != TabLifecycleState::Background && t.state != TabLifecycleState::Suspended) continue;
                uint64_t idleMs = (nowMs >= t.lastActiveTickMs) ? (nowMs - t.lastActiveTickMs) : 0;
                uint64_t threshold = m_config.discardAfterMs + (t.isPinned ? m_config.pinnedRetentionBonusMs : 0);
                if (idleMs >= threshold) {
                    actions.push_back({id, LifecycleActionKind::DiscardController,
                                       TabLifecycleState::Discarded, L"idle-discard", t.estimatedPrivateBytes});
                    scheduledDiscard[id] = true;
                    --liveCount;
                }
            }
        }

        // 4. Adaptive live-controller budget enforcement (lowest effective recency evicted first).
        //    Pinned tabs receive a retention bonus (higher priority), never blind exemption.
        struct Candidate {
            int64_t tabId = 0;
            uint64_t effectiveTick = 0;
            uint64_t privateBytes = 0;
            TabLifecycleState state = TabLifecycleState::Background;
            bool isPinned = false;
        };
        std::vector<Candidate> candidates;
        if (liveCount > budget) {
            candidates.reserve(m_tabs.size());
            for (const auto& [id, t] : m_tabs) {
                if (t.isProtected() || scheduledDiscard.count(id)) continue;
                if (t.state != TabLifecycleState::Background && t.state != TabLifecycleState::Suspended) continue;
                uint64_t bonus = t.isPinned ? m_config.pinnedRetentionBonusMs : 0;
                uint64_t eff = (std::numeric_limits<uint64_t>::max() - t.lastActiveTickMs < bonus)
                    ? std::numeric_limits<uint64_t>::max()
                    : (t.lastActiveTickMs + bonus);
                candidates.push_back({id, eff, t.estimatedPrivateBytes, t.state, t.isPinned});
            }
            std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
                if (a.effectiveTick != b.effectiveTick) return a.effectiveTick < b.effectiveTick;
                if (a.privateBytes != b.privateBytes) return a.privateBytes > b.privateBytes; // bigger renderer first on tie
                return a.tabId < b.tabId;
            });
            for (const auto& c : candidates) {
                if (liveCount <= budget) break;
                actions.push_back({c.tabId, LifecycleActionKind::DiscardController,
                                   TabLifecycleState::Discarded,
                                   c.isPinned ? L"budget-evict-pinned" : L"budget-evict",
                                   c.privateBytes});
                scheduledDiscard[c.tabId] = true;
                --liveCount;
            }
        }

        // 5. Progressive downgrade for surviving unprotected Background tabs: Low memory -> TrySuspend.
        for (const auto& [id, t] : m_tabs) {
            if (t.isProtected() || scheduledDiscard.count(id) || scheduledRestore.count(id)) continue;
            if (t.state != TabLifecycleState::Background) continue;
            uint64_t idleMs = (nowMs >= t.lastActiveTickMs) ? (nowMs - t.lastActiveTickMs) : 0;
            uint64_t bonus = t.isPinned ? m_config.pinnedRetentionBonusMs : 0;
            uint64_t effectiveIdle = (idleMs > bonus) ? (idleMs - bonus) : 0;

            if (m_config.suspendAfterMs > 0 && effectiveIdle >= m_config.suspendAfterMs) {
                actions.push_back({id, LifecycleActionKind::TrySuspend,
                                   TabLifecycleState::Suspended,
                                   t.isPinned ? L"idle-suspend-pinned" : L"idle-suspend",
                                   t.estimatedPrivateBytes});
            } else if (m_config.lowMemoryAfterMs > 0 &&
                       effectiveIdle >= m_config.lowMemoryAfterMs &&
                       !t.lowMemoryRequested) {
                actions.push_back({id, LifecycleActionKind::SetMemoryLow,
                                   TabLifecycleState::Background,
                                   L"idle-low-memory",
                                   t.estimatedPrivateBytes});
            }
        }

        return actions;
    }

private:
    mutable std::mutex m_mutex;
    LifecycleConfig m_config;
    MemoryInfo m_detectedMemory;
    uint64_t m_simulatedTotalPhysBytes = 0;
    std::unordered_map<int64_t, TabLifecycleEntry> m_tabs;
};

// ------------------------------------------------------------------ Compact Storage Pruner
class StoragePruner {
public:
    struct PruneResult {
        size_t filesRemoved = 0;
        uint64_t bytesFreed = 0;
        size_t entriesRemoved = 0;
    };

    static uint64_t directorySizeBytes(const std::filesystem::path& dir, bool recursive = true) {
        std::error_code ec;
        if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec)) return 0;
        uint64_t total = 0;
        auto addEntry = [&](const std::filesystem::directory_entry& e) {
            std::error_code eec;
            if (e.is_symlink(eec)) return;
            if (e.is_regular_file(eec)) {
                uint64_t sz = e.file_size(eec);
                if (!eec) total += sz;
            }
        };
        if (recursive) {
            for (const auto& e : std::filesystem::recursive_directory_iterator(
                     dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
                if (ec) break;
                addEntry(e);
            }
        } else {
            for (const auto& e : std::filesystem::directory_iterator(
                     dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
                if (ec) break;
                addEntry(e);
            }
        }
        return total;
    }

    // Prunes files exceeding maxAgeSeconds first, then oldest-modified files until <= maxTotalBytes.
    static PruneResult pruneDirectory(
        const std::filesystem::path& dir,
        uint64_t maxTotalBytes,
        uint64_t maxAgeSeconds = 0,
        bool recursive = true,
        int64_t nowEpoch = 0) {
        PruneResult res;
        std::error_code ec;
        if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec)) return res;
        if (nowEpoch <= 0) nowEpoch = static_cast<int64_t>(std::time(nullptr));

        struct FileRec {
            std::filesystem::path path;
            uint64_t size = 0;
            int64_t mtimeEpoch = 0;
        };
        std::vector<FileRec> files;
        uint64_t totalBytes = 0;

        auto toEpoch = [](std::filesystem::file_time_type ftime) -> int64_t {
            auto sys = std::chrono::time_point_cast<std::chrono::seconds>(
                std::chrono::clock_cast<std::chrono::system_clock>(ftime));
            return static_cast<int64_t>(sys.time_since_epoch().count());
        };

        auto collect = [&](const std::filesystem::directory_entry& e) {
            std::error_code eec;
            if (e.is_symlink(eec) || !e.is_regular_file(eec)) return;
            uint64_t sz = e.file_size(eec);
            if (eec) return;
            auto wt = e.last_write_time(eec);
            int64_t ep = eec ? nowEpoch : toEpoch(wt);
            files.push_back({e.path(), sz, ep});
            totalBytes += sz;
        };

        if (recursive) {
            for (const auto& e : std::filesystem::recursive_directory_iterator(
                     dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
                if (ec) break;
                collect(e);
            }
        } else {
            for (const auto& e : std::filesystem::directory_iterator(
                     dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
                if (ec) break;
                collect(e);
            }
        }

        // 1. TTL pass.
        std::vector<FileRec> survivors;
        survivors.reserve(files.size());
        if (maxAgeSeconds > 0) {
            int64_t cutoff = nowEpoch - static_cast<int64_t>(maxAgeSeconds);
            for (auto& f : files) {
                if (f.mtimeEpoch < cutoff) {
                    std::error_code rec;
                    if (std::filesystem::remove(f.path, rec) && !rec) {
                        ++res.filesRemoved;
                        res.bytesFreed += f.size;
                        totalBytes = (totalBytes >= f.size) ? (totalBytes - f.size) : 0;
                        continue;
                    }
                }
                survivors.push_back(std::move(f));
            }
        } else {
            survivors = std::move(files);
        }

        // 2. Size-cap pass (oldest modified first).
        if (totalBytes > maxTotalBytes) {
            std::sort(survivors.begin(), survivors.end(), [](const FileRec& a, const FileRec& b) {
                if (a.mtimeEpoch != b.mtimeEpoch) return a.mtimeEpoch < b.mtimeEpoch;
                return a.path < b.path;
            });
            for (const auto& f : survivors) {
                if (totalBytes <= maxTotalBytes) break;
                std::error_code rec;
                if (std::filesystem::remove(f.path, rec) && !rec) {
                    ++res.filesRemoved;
                    res.bytesFreed += f.size;
                    totalBytes = (totalBytes >= f.size) ? (totalBytes - f.size) : 0;
                }
            }
        }
        return res;
    }

    // Prunes in-memory history vector by TTL and maximum entry count (retains newest entries).
    template <typename Entry, typename TimestampFn>
    static size_t pruneHistoryEntries(
        std::vector<Entry>& entries,
        size_t maxEntries,
        int64_t maxAgeSeconds,
        TimestampFn&& getTimestampEpoch,
        int64_t nowEpoch = 0) {
        if (entries.empty()) return 0;
        if (nowEpoch <= 0) nowEpoch = static_cast<int64_t>(std::time(nullptr));
        size_t initial = entries.size();

        if (maxAgeSeconds > 0) {
            int64_t cutoff = nowEpoch - maxAgeSeconds;
            entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const Entry& e) {
                return static_cast<int64_t>(getTimestampEpoch(e)) < cutoff;
            }), entries.end());
        }

        if (maxEntries > 0 && entries.size() > maxEntries) {
            std::vector<size_t> order(entries.size());
            for (size_t i = 0; i < order.size(); ++i) order[i] = i;
            std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
                int64_t ta = static_cast<int64_t>(getTimestampEpoch(entries[a]));
                int64_t tb = static_cast<int64_t>(getTimestampEpoch(entries[b]));
                if (ta != tb) return ta > tb; // newest first
                return a < b;
            });
            std::vector<bool> keep(entries.size(), false);
            for (size_t i = 0; i < maxEntries; ++i) keep[order[i]] = true;
            std::vector<Entry> kept;
            kept.reserve(maxEntries);
            for (size_t i = 0; i < entries.size(); ++i) {
                if (keep[i]) kept.push_back(std::move(entries[i]));
            }
            entries = std::move(kept);
        }
        return initial - entries.size();
    }
};

// ------------------------------------------------------------------ High-Precision FramePacer
// Smooth, frame-rate-independent animation pacer. Arms ONE timer only while animating;
// immediately kills it once all animated values settle (literally zero timers & zero CPU at rest).
struct AnimatedValue {
    double value = 0.0;
    double target = 0.0;
    double epsilon = 0.002;

    AnimatedValue() = default;
    explicit AnimatedValue(double initial, double eps = 0.002) noexcept
        : value(initial), target(initial), epsilon(eps) {}

    void reset(double v) noexcept { value = v; target = v; }
    void setTarget(double t) noexcept { target = t; }
    bool isSettled() const noexcept { return std::fabs(target - value) <= epsilon; }

    // Frame-rate-independent exponential smoothing; returns true if still animating.
    bool step(double dtSeconds, double responsiveness = 16.0) noexcept {
        if (isSettled()) {
            value = target;
            return false;
        }
        double alpha = 1.0 - std::exp(-std::max(0.0, responsiveness) * std::max(0.0, dtSeconds));
        value += (target - value) * alpha;
        if (isSettled()) {
            value = target;
            return false;
        }
        return true;
    }
};

class FramePacer {
public:
    static constexpr int kMinRefreshHz = 30;
    static constexpr int kMaxRefreshHz = 360;
    static constexpr double kMaxFrameDtSeconds = 0.05; // clamps stall/debugger jumps cleanly

    explicit FramePacer(HWND hwnd = nullptr, UINT_PTR timerId = 0x5E4C) noexcept
        : m_hwnd(hwnd), m_timerId(timerId) {
        QueryPerformanceFrequency(&m_qpcFreq);
        refreshDisplayRate(hwnd);
    }

    ~FramePacer() {
        stop();
    }

    FramePacer(const FramePacer&) = delete;
    FramePacer& operator=(const FramePacer&) = delete;

    void attach(HWND hwnd, UINT_PTR timerId) noexcept {
        if (m_timerArmed && m_hwnd && (m_hwnd != hwnd || m_timerId != timerId)) {
            KillTimer(m_hwnd, m_timerId);
            m_timerArmed = false;
        }
        m_hwnd = hwnd;
        m_timerId = timerId;
        refreshDisplayRate(hwnd);
    }

    void refreshDisplayRate(HWND hwnd = nullptr) noexcept {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        DWORD hz = 0;
        if (hwnd) {
            HMONITOR hmon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
            if (hmon) {
                MONITORINFOEXW mi{};
                mi.cbSize = sizeof(mi);
                if (GetMonitorInfoW(hmon, &mi) &&
                    EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm)) {
                    hz = dm.dmDisplayFrequency;
                }
            }
        }
        if (hz == 0) {
            if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm)) {
                hz = dm.dmDisplayFrequency;
            }
        }
        if (hz < static_cast<DWORD>(kMinRefreshHz) || hz > static_cast<DWORD>(kMaxRefreshHz)) {
            hz = 60;
        }
        m_refreshHz = static_cast<int>(hz);
        if (m_timerArmed && m_hwnd) {
            armTimer();
        }
    }

    int refreshRateHz() const noexcept { return m_refreshHz; }
    double frameIntervalMs() const noexcept { return 1000.0 / static_cast<double>(m_refreshHz); }
    bool isActive() const noexcept { return m_timerArmed; }
    UINT_PTR timerId() const noexcept { return m_timerId; }

    // Call whenever any animated value diverges from its target.
    void requestFrame() noexcept {
        if (!m_timerArmed) {
            m_lastQpc.QuadPart = 0;
            m_timerArmed = true;
            if (m_hwnd) armTimer();
        }
    }

    // Call at the start of the WM_TIMER / render tick; returns clamped frame dt in seconds.
    double beginFrame() noexcept {
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        double dt = 1.0 / static_cast<double>(m_refreshHz);
        if (m_lastQpc.QuadPart != 0 && m_qpcFreq.QuadPart > 0 && now.QuadPart >= m_lastQpc.QuadPart) {
            dt = static_cast<double>(now.QuadPart - m_lastQpc.QuadPart) /
                 static_cast<double>(m_qpcFreq.QuadPart);
        }
        m_lastQpc = now;
        return std::clamp(dt, 0.0, kMaxFrameDtSeconds);
    }

    // Call at the end of the render tick. Kills timer immediately when all animations settle.
    void endFrame(bool stillAnimating) noexcept {
        if (!stillAnimating) {
            stop();
        } else if (!m_timerArmed) {
            m_timerArmed = true;
            if (m_hwnd) armTimer();
        }
    }

    void stop() noexcept {
        if (m_timerArmed) {
            if (m_hwnd) KillTimer(m_hwnd, m_timerId);
            m_timerArmed = false;
        }
        m_lastQpc.QuadPart = 0;
    }

private:
    void armTimer() noexcept {
        UINT intervalMs = static_cast<UINT>(std::max(1, static_cast<int>(std::floor(frameIntervalMs()))));
        SetTimer(m_hwnd, m_timerId, intervalMs, nullptr);
    }

    HWND m_hwnd = nullptr;
    UINT_PTR m_timerId = 0x5E4C;
    int m_refreshHz = 60;
    bool m_timerArmed = false;
    LARGE_INTEGER m_qpcFreq{};
    LARGE_INTEGER m_lastQpc{};
};

} // namespace search
