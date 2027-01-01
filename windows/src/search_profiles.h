// Multi-profile management and per-profile data isolation for Search for Windows.
// Shares a single WebView2 environment via put_ProfileName (sanitized alphanumeric IDs).
// Mirrors Sources/Search/Profiles.swift with strict local-only isolation.
#pragma once
#include "search_prefs.h"
#include <algorithm>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace search {

inline bool IsReservedDosName(std::wstring_view name) noexcept {
    constexpr std::wstring_view kReserved[] = {
        L"CON", L"PRN", L"AUX", L"NUL",
        L"COM1", L"COM2", L"COM3", L"COM4", L"COM5", L"COM6", L"COM7", L"COM8", L"COM9",
        L"LPT1", L"LPT2", L"LPT3", L"LPT4", L"LPT5", L"LPT6", L"LPT7", L"LPT8", L"LPT9"
    };
    for (auto r : kReserved) {
        if (EqualsIgnoreCaseAscii(name, r)) return true;
    }
    return false;
}

// Sanitizes arbitrary user text into a safe WebView2 put_ProfileName / NTFS folder name:
// ASCII [A-Za-z0-9_-] only, max 48 chars, no path traversal, no reserved DOS device names.
inline std::wstring SanitizeProfileFolderName(std::wstring_view raw) {
    std::wstring out;
    out.reserve((std::min)(raw.size(), (size_t)48));
    bool lastSep = false;
    for (wchar_t ch : raw) {
        if ((ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z') || (ch >= L'0' && ch <= L'9')) {
            out.push_back(ch);
            lastSep = false;
        } else if (ch == L'-' || ch == L'_') {
            if (!out.empty() && !lastSep) {
                out.push_back(ch);
                lastSep = true;
            }
        } else if (ch == L' ' || ch == L'\t') {
            if (!out.empty() && !lastSep) {
                out.push_back(L'_');
                lastSep = true;
            }
        }
        if (out.size() >= 48) break;
    }
    while (!out.empty() && (out.back() == L'_' || out.back() == L'-')) out.pop_back();
    if (out.empty()) return L"Profile";
    if (IsReservedDosName(out)) out = L"p_" + out;
    return out;
}

struct Profile {
    std::wstring id = L"Default";          // stable unique profile ID
    std::wstring name = L"Personal";       // display label in UI
    std::wstring profileName = L"Default"; // sanitized folder & WebView2 put_ProfileName value
    int colour = 0;                        // 0..5 matching kSpaceColours
    bool isDefault = false;
    int64_t createdEpoch = 0;
    std::wstring downloadsDir;             // optional per-profile downloads folder override

    Json toJson() const {
        Json j = Json::makeObj();
        j.obj["id"] = Json::makeWStr(id);
        j.obj["name"] = Json::makeWStr(name);
        j.obj["profileName"] = Json::makeWStr(profileName);
        j.obj["colour"] = Json::makeNum(colour);
        j.obj["isDefault"] = Json::makeBool(isDefault);
        if (createdEpoch > 0) j.obj["created"] = Json::makeNum((double)createdEpoch);
        if (!downloadsDir.empty()) j.obj["downloads"] = Json::makeWStr(downloadsDir);
        return j;
    }

    static Profile fromJson(const Json& j) {
        Profile p;
        p.id = j.getWStr("id", L"");
        p.name = j.getWStr("name", L"Profile");
        std::wstring rawPn = j.getWStr("profileName", p.id.empty() ? p.name : p.id);
        p.profileName = SanitizeProfileFolderName(rawPn);
        p.colour = std::clamp(j.getInt("colour", 0), 0, 5);
        p.isDefault = j.getBool("isDefault", false);
        p.createdEpoch = j.getInt64("created", 0);
        p.downloadsDir = j.getWStr("downloads", L"");
        if (p.id.empty()) p.id = p.isDefault ? L"Default" : p.profileName;
        return p;
    }
};

struct ProfilePaths {
    std::filesystem::path baseDir;
    std::filesystem::path profileDir;
    bool isDefault = false;

    std::filesystem::path resolveRead(const wchar_t* fileName) const {
        auto scoped = profileDir / fileName;
        std::error_code ec;
        if (std::filesystem::exists(scoped, ec)) return scoped;
        if (isDefault) {
            auto legacy = baseDir / fileName;
            if (std::filesystem::exists(legacy, ec)) return legacy;
        }
        return scoped;
    }

    std::filesystem::path prefsFile() const { return profileDir / L"prefs.json"; }
    std::filesystem::path bookmarksFile() const { return profileDir / L"bookmarks.json"; }
    std::filesystem::path historyFile() const { return profileDir / L"history.json"; }
    std::filesystem::path historyLogFile() const { return profileDir / L"history.log"; }
    std::filesystem::path spacesFile() const { return profileDir / L"spaces.json"; }
    std::filesystem::path tabGroupsFile() const { return profileDir / L"tab_groups.json"; }
    std::filesystem::path sessionFile() const { return profileDir / L"session.json"; }
    std::filesystem::path curtainFile() const { return profileDir / L"hidden.json"; }
    std::filesystem::path permissionsFile() const { return profileDir / L"permissions.json"; }
    std::filesystem::path downloadsFile() const { return profileDir / L"downloads.json"; }
    std::filesystem::path archiveFile() const { return profileDir / L"archive.json"; }
    std::filesystem::path vaultFile() const { return profileDir / L"vault.dpapi"; }
    std::filesystem::path loginsFile() const { return profileDir / L"logins.dpapi"; }
    std::filesystem::path neverSaveFile() const { return profileDir / L"passwords.never"; }
    std::filesystem::path filtersFile() const { return baseDir / L"filters.txt"; }

    // Backward-compatible read paths for legacy root files belonging to Default profile.
    std::filesystem::path readBookmarksFile() const { return resolveRead(L"bookmarks.json"); }
    std::filesystem::path readHistoryFile() const { return resolveRead(L"history.json"); }
    std::filesystem::path readSpacesFile() const { return resolveRead(L"spaces.json"); }
    std::filesystem::path readSessionFile() const { return resolveRead(L"session.json"); }
    std::filesystem::path readCurtainFile() const { return resolveRead(L"hidden.json"); }
    std::filesystem::path readPermissionsFile() const { return resolveRead(L"permissions.json"); }

    bool ensureDirectories() const {
        std::error_code ec;
        if (profileDir.empty()) return false;
        std::filesystem::create_directories(profileDir, ec);
        return !ec;
    }
};

struct ProfileStore {
    std::vector<Profile> profiles;
    std::wstring activeProfileId = L"Default";

    void ensureDefault() {
        bool hasDefault = false;
        for (auto& p : profiles) {
            p.profileName = SanitizeProfileFolderName(p.profileName.empty() ? p.name : p.profileName);
            if (p.isDefault || p.id == L"Default") {
                p.isDefault = true;
                if (p.id.empty()) p.id = L"Default";
                hasDefault = true;
            }
        }
        if (!hasDefault) {
            Profile def;
            def.id = L"Default";
            def.name = L"Personal";
            def.profileName = L"Default";
            def.colour = 0;
            def.isDefault = true;
            def.createdEpoch = (int64_t)std::time(nullptr);
            profiles.insert(profiles.begin(), std::move(def));
        }
        if (!findById(activeProfileId)) {
            activeProfileId = defaultProfile().id;
        }
    }

    bool several() const noexcept { return profiles.size() > 1; }

    const Profile& defaultProfile() const {
        for (const auto& p : profiles) if (p.isDefault) return p;
        return profiles.front();
    }

    Profile* findById(std::wstring_view id) {
        for (auto& p : profiles) if (p.id == id) return &p;
        return nullptr;
    }
    const Profile* findById(std::wstring_view id) const {
        for (const auto& p : profiles) if (p.id == id) return &p;
        return nullptr;
    }
    const Profile* findByProfileName(std::wstring_view pn) const {
        for (const auto& p : profiles) if (EqualsIgnoreCaseAscii(p.profileName, pn)) return &p;
        return nullptr;
    }

    const Profile* active() const {
        if (auto* p = findById(activeProfileId)) return p;
        return profiles.empty() ? nullptr : &profiles.front();
    }

    std::wstring makeUniqueProfileName(std::wstring_view desired) const {
        std::wstring base = SanitizeProfileFolderName(desired);
        if (!findByProfileName(base)) return base;
        for (int n = 2; n < 10000; ++n) {
            std::wstring candidate = base;
            std::wstring suffix = L"_" + std::to_wstring(n);
            if (candidate.size() + suffix.size() > 64)
                candidate.resize(64 - suffix.size());
            candidate += suffix;
            if (!findByProfileName(candidate)) return candidate;
        }
        return base + L"_" + std::to_wstring((unsigned long long)GetTickCount64());
    }

    Profile& create(std::wstring_view displayName, int colour = 1) {
        ensureDefault();
        std::wstring trimmed(displayName);
        while (!trimmed.empty() && std::iswspace(trimmed.front())) trimmed.erase(trimmed.begin());
        while (!trimmed.empty() && std::iswspace(trimmed.back())) trimmed.pop_back();
        if (trimmed.empty()) trimmed = L"Profile " + std::to_wstring(profiles.size() + 1);

        Profile p;
        p.profileName = makeUniqueProfileName(trimmed);
        p.id = p.profileName;
        p.name = std::move(trimmed);
        p.colour = std::clamp(colour, 0, 5);
        p.isDefault = false;
        p.createdEpoch = (int64_t)std::time(nullptr);
        profiles.push_back(std::move(p));
        return profiles.back();
    }

    bool rename(std::wstring_view id, std::wstring_view newName) {
        auto* p = findById(id);
        if (!p) return false;
        std::wstring trimmed(newName);
        while (!trimmed.empty() && std::iswspace(trimmed.front())) trimmed.erase(trimmed.begin());
        while (!trimmed.empty() && std::iswspace(trimmed.back())) trimmed.pop_back();
        if (trimmed.empty()) return false;
        p->name = std::move(trimmed);
        return true;
    }

    bool setColour(std::wstring_view id, int colour) {
        auto* p = findById(id);
        if (!p) return false;
        p->colour = std::clamp(colour, 0, 5);
        return true;
    }

    bool setActive(std::wstring_view id) {
        if (!findById(id)) return false;
        activeProfileId = std::wstring(id);
        return true;
    }

    bool move(std::wstring_view id, int step) {
        for (size_t i = 0; i < profiles.size(); ++i) {
            if (profiles[i].id == id) {
                ptrdiff_t dst = (ptrdiff_t)i + step;
                if (dst < 0 || dst >= (ptrdiff_t)profiles.size()) return false;
                std::swap(profiles[i], profiles[(size_t)dst]);
                return true;
            }
        }
        return false;
    }

    bool remove(std::wstring_view id) {
        auto it = std::find_if(profiles.begin(), profiles.end(),
                               [&](const Profile& p) { return p.id == id; });
        if (it == profiles.end() || it->isDefault) return false;
        profiles.erase(it);
        ensureDefault();
        return true;
    }

    static ProfilePaths pathsFor(const std::filesystem::path& baseDir, const Profile& profile) {
        std::wstring safeFolder = SanitizeProfileFolderName(
            profile.profileName.empty() ? profile.id : profile.profileName);
        return ProfilePaths{baseDir, baseDir / L"profiles" / safeFolder, profile.isDefault};
    }

    ProfilePaths pathsForId(const std::filesystem::path& baseDir, std::wstring_view id) const {
        if (const auto* p = findById(id)) return pathsFor(baseDir, *p);
        Profile fallback;
        fallback.id = L"Default";
        fallback.profileName = L"Default";
        fallback.isDefault = true;
        return pathsFor(baseDir, fallback);
    }

    ProfilePaths activePaths(const std::filesystem::path& baseDir) const {
        return pathsForId(baseDir, activeProfileId);
    }

    bool deleteProfileData(const std::filesystem::path& baseDir, std::wstring_view id) const {
        const auto* p = findById(id);
        if (!p || p->isDefault) return false;
        auto profilesRoot = baseDir / L"profiles";
        auto target = pathsFor(baseDir, *p).profileDir;
        std::error_code ec;
        auto normRoot = std::filesystem::weakly_canonical(profilesRoot, ec);
        auto normTarget = std::filesystem::weakly_canonical(target, ec);
        if (ec || normRoot.empty() || normTarget.empty() || normTarget == normRoot) return false;
        // Safety guard: ensure target strictly resides inside <baseDir>/profiles
        auto rootStr = normRoot.wstring();
        auto tgtStr = normTarget.wstring();
        if (!rootStr.empty() && rootStr.back() != L'\\' && rootStr.back() != L'/') rootStr.push_back(L'\\');
        if (!StartsWithIgnoreCaseAscii(tgtStr, rootStr)) return false;
        if (std::filesystem::exists(normTarget, ec)) {
            std::filesystem::remove_all(normTarget, ec);
            return !ec;
        }
        return true;
    }

    void load(const std::filesystem::path& file) {
        std::string txt;
        if (ReadFileAll(file, txt)) {
            Json j;
            if (Json::parse(txt, j) && j.type == Json::Obj) {
                activeProfileId = j.getWStr("active", activeProfileId);
                if (auto* arr = j.get("profiles"); arr && arr->type == Json::Arr) {
                    profiles.clear();
                    for (const auto& item : arr->arr) {
                        if (item.type == Json::Obj) {
                            profiles.push_back(Profile::fromJson(item));
                        }
                    }
                }
            }
        }
        ensureDefault();
    }

    Json toJson() const {
        Json j = Json::makeObj();
        j.obj["active"] = Json::makeWStr(activeProfileId);
        Json arr = Json::makeArr();
        for (const auto& p : profiles) arr.arr.push_back(p.toJson());
        j.obj["profiles"] = std::move(arr);
        return j;
    }

    bool save(const std::filesystem::path& file) const {
        return WriteFileAtomic(file, toJson().dump());
    }
};

} // namespace search
