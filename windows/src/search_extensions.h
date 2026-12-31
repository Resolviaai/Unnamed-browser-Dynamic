// Chrome ecosystem extension support for Search for Windows (header-only C++20).
// Provides:
//   - ExtensionMeta & ExtensionRegistry (persisted atomically in %LOCALAPPDATA%\Search\extensions.json)
//   - Chrome Web Store ID/URL parsing (bare 32-char [a-p] IDs, chromewebstore.google.com, chrome.google.com/webstore)
//   - manifest.json validation (MV3 clean, MV2 flagged with honest warning, themes rejected)
//   - CRX3 header stripping + path-traversal-hardened ZIP extraction via built-in Windows tar.exe
//   - WinHTTP public CRX3 download helper from clients2.google.com (UNVERIFIED — see warning below)
//   - ExtensionHealth circuit breaker (3 fails / 60 s -> 2 s -> 8 s -> 30 s backoff -> TRIPPED)
//   - Thin WebView2 COM wrappers (gated on __ICoreWebView2EnvironmentOptions6_INTERFACE_DEFINED__
//     and __ICoreWebView2Profile7_INTERFACE_DEFINED__ from WebView2.h)
//
// ============================================================================
// WebView2 159 / SDK 1.0.4443.33 Verified Extension Surface & Limitations
// ============================================================================
// Verified in windows/.sdk/webview2-1.0.4443.33/build/native/include/:
//   - WebView2EnvironmentOptions.h: CoreWebView2EnvironmentOptions implements
//     ICoreWebView2EnvironmentOptions6::put_AreBrowserExtensionsEnabled(BOOL)
//     (IID {57d29cc3-c84f-42a0-b0e2-effbd5e179de}; defaults to FALSE!).
//     MUST be set to TRUE BEFORE CreateCoreWebView2EnvironmentWithOptions().
//   - WebView2.h: ICoreWebView2Profile7 (IID {7b4c7906-a1aa-4cb4-b723-db09f813d541})
//       AddBrowserExtension(LPCWSTR extensionFolderPath,
//                           ICoreWebView2ProfileAddBrowserExtensionCompletedHandler*)
//       GetBrowserExtensions(ICoreWebView2ProfileGetBrowserExtensionsCompletedHandler*)
//   - WebView2.h: ICoreWebView2BrowserExtension (IID {7EF7FFA0-FAC5-462C-B189-3D9EDBE575DA})
//       get_Id(LPWSTR*), get_Name(LPWSTR*), get_IsEnabled(BOOL*),
//       Enable(BOOL, ICoreWebView2BrowserExtensionEnableCompletedHandler*),
//       Remove(ICoreWebView2BrowserExtensionRemoveCompletedHandler*)
//   - WebView2.h: ICoreWebView2BrowserExtensionList (IID {2ef3d2dc-bd5f-4f4d-90af-fd67798f0c2f})
//       get_Count(UINT32*), GetValueAtIndex(UINT32, ICoreWebView2BrowserExtension**)
//
// Honest Chrome / MV3 limitations in WebView2 159:
//   1. No built-in toolbar action icons, badges, or popup chrome; the host shell must
//      render pinned actions and host popupUrl() / optionsUrl() in its own surface.
//   2. AreBrowserExtensionsEnabled is immutable after environment creation.
//   3. AddBrowserExtension loads unpacked extension directories only (not .crx files)
//      and provides no automatic Chrome Web Store update loop.
//   4. SECURITY WARNING: CRX3 cryptographic signature verification (RSA-SHA256 / ECDSA-SHA256
//      proof against the SHA-256-derived extension ID) is NOT yet implemented in
//      downloadCrxFromStore() or stripCrx3HeaderAndExtract(). Treat store downloads as
//      unverified and require explicit user confirmation before loading.
//   5. Native Messaging hosts (chrome.runtime.connectNative), side panels, Chrome theme
//      packs ("theme" manifests), and full MV3 API parity (e.g. 1Password/Bitwarden native
//      unlock, DNR parity) are unsupported or unverified in WebView2 159.
//   6. Manifest V2 is deprecated/restricted in Chromium/WebView2 159; MV2 manifests return
//      true from validateManifest() with an explicit warning in err / out.lastError.
// ============================================================================
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "search_prefs.h"

#include <winhttp.h>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <functional>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#if defined(__ICoreWebView2EnvironmentOptions6_INTERFACE_DEFINED__) || defined(__ICoreWebView2Profile7_INTERFACE_DEFINED__)
#include <wrl/client.h>
#include <wrl/event.h>
#endif

#pragma comment(lib, "winhttp.lib")

namespace search {

inline constexpr const wchar_t* kDefaultChromeStoreVersion = L"159.0.0.0";
inline constexpr size_t kMaxCrxFileBytes = 128ULL * 1024 * 1024;      // 128 MiB CRX download/read cap
inline constexpr uint32_t kMaxCrxHeaderBytes = 16U * 1024 * 1024;    // 16 MiB CRX3 protobuf header cap
inline constexpr uint64_t kMaxExtractedBytes = 512ULL * 1024 * 1024; // 512 MiB zip-bomb cap
inline constexpr size_t kMaxArchiveEntries = 20000;                  // entry count cap
inline constexpr size_t kMaxManifestBytes = 4ULL * 1024 * 1024;      // 4 MiB manifest.json cap
inline constexpr DWORD kTarTimeoutMs = 30'000;                       // 30 s tar.exe safeguard

enum class CrxStatus {
    Ok,
    InvalidHeader,
    UnsupportedVersion,
    PathTraversalBlocked,
    ExtractFailed,
    InvalidManifest,
    NetworkFailed,
};

inline const wchar_t* crxStatusToString(CrxStatus s) noexcept {
    switch (s) {
    case CrxStatus::Ok: return L"Ok";
    case CrxStatus::InvalidHeader: return L"InvalidHeader";
    case CrxStatus::UnsupportedVersion: return L"UnsupportedVersion";
    case CrxStatus::PathTraversalBlocked: return L"PathTraversalBlocked";
    case CrxStatus::ExtractFailed: return L"ExtractFailed";
    case CrxStatus::InvalidManifest: return L"InvalidManifest";
    case CrxStatus::NetworkFailed: return L"NetworkFailed";
    }
    return L"Unknown";
}

struct ExtensionMeta {
    std::wstring id;
    std::wstring name;
    std::wstring version;
    std::wstring description;
    std::wstring folderPath;
    std::wstring popupPage;    // action.default_popup (MV2 fallback: browser_action/page_action)
    std::wstring optionsPage;  // options_ui.page or options_page
    int manifestVersion = 0;
    bool enabled = true;
    bool pinned = false;
    std::vector<std::wstring> permissions; // deduplicated permissions + host_permissions
    bool isStoreInstall = false;
    std::wstring lastError;

    Json toJson() const {
        Json j = Json::makeObj();
        j.obj["id"] = Json::makeWStr(id);
        j.obj["name"] = Json::makeWStr(name);
        j.obj["version"] = Json::makeWStr(version);
        if (!description.empty()) j.obj["description"] = Json::makeWStr(description);
        j.obj["folderPath"] = Json::makeWStr(folderPath);
        if (!popupPage.empty()) j.obj["popupPage"] = Json::makeWStr(popupPage);
        if (!optionsPage.empty()) j.obj["optionsPage"] = Json::makeWStr(optionsPage);
        j.obj["manifestVersion"] = Json::makeNum(manifestVersion);
        j.obj["enabled"] = Json::makeBool(enabled);
        j.obj["pinned"] = Json::makeBool(pinned);
        Json perms = Json::makeArr();
        for (const auto& p : permissions) perms.arr.push_back(Json::makeWStr(p));
        j.obj["permissions"] = std::move(perms);
        j.obj["isStoreInstall"] = Json::makeBool(isStoreInstall);
        if (!lastError.empty()) j.obj["lastError"] = Json::makeWStr(lastError);
        return j;
    }

    static bool fromJson(const Json& j, ExtensionMeta& out) {
        if (j.type != Json::Obj) return false;
        ExtensionMeta m;
        m.id = j.getWStr("id");
        m.name = j.getWStr("name");
        m.version = j.getWStr("version");
        m.description = j.getWStr("description");
        m.folderPath = j.getWStr("folderPath");
        m.popupPage = j.getWStr("popupPage");
        m.optionsPage = j.getWStr("optionsPage");
        m.manifestVersion = j.getInt("manifestVersion", 0);
        m.enabled = j.getBool("enabled", true);
        m.pinned = j.getBool("pinned", false);
        if (const auto* arr = j.get("permissions"); arr && arr->type == Json::Arr) {
            for (const auto& item : arr->arr) {
                if (item.type == Json::Str) m.permissions.push_back(Utf8ToWide(item.str));
            }
        }
        m.isStoreInstall = j.getBool("isStoreInstall", false);
        m.lastError = j.getWStr("lastError");
        if (m.id.empty() || m.name.empty()) return false;
        out = std::move(m);
        return true;
    }
};

// ------------------------------------------------------------------ Internal helpers
namespace ext_detail {

inline bool isAsciiExtIdChar(wchar_t c) noexcept {
    return (c >= L'a' && c <= L'p') || (c >= L'A' && c <= L'P');
}

inline bool isValidExtensionId(std::wstring_view s) noexcept {
    if (s.size() != 32) return false;
    for (wchar_t c : s) {
        if (!isAsciiExtIdChar(c)) return false;
    }
    return true;
}

inline std::wstring toLowerAscii(std::wstring_view s) {
    std::wstring out(s);
    for (auto& c : out) {
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c + (L'a' - L'A'));
    }
    return out;
}

inline std::wstring_view trimAsciiWhitespace(std::wstring_view s) noexcept {
    while (!s.empty() && (s.front() == L' ' || s.front() == L'\t' || s.front() == L'\r' || s.front() == L'\n'))
        s.remove_prefix(1);
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t' || s.back() == L'\r' || s.back() == L'\n'))
        s.remove_suffix(1);
    return s;
}

inline bool isValidChromeVersion(std::wstring_view v) noexcept {
    if (v.empty() || v.size() > 32) return false;
    bool hasDigit = false;
    for (wchar_t c : v) {
        if (c >= L'0' && c <= L'9') {
            hasDigit = true;
        } else if (c != L'.') {
            return false;
        }
    }
    return hasDigit && v.front() != L'.' && v.back() != L'.';
}

inline bool isReservedWindowsStem(std::wstring_view seg) noexcept {
    auto dot = seg.find(L'.');
    std::wstring_view stem = (dot == std::wstring_view::npos) ? seg : seg.substr(0, dot);
    std::wstring low = toLowerAscii(stem);
    if (low == L"con" || low == L"prn" || low == L"aux" || low == L"nul") return true;
    if (low.size() == 4 && (low.starts_with(L"com") || low.starts_with(L"lpt")) &&
        low[3] >= L'1' && low[3] <= L'9')
        return true;
    return false;
}

inline bool isSafeArchiveEntry(std::wstring_view entry) noexcept {
    if (entry.empty()) return false;
    // Reject embedded NUL or control characters
    for (wchar_t c : entry) {
        if (c < 0x20 || c == 0x7F) return false;
    }
    // Reject absolute paths, UNC prefixes, drive letters, and NTFS ADS (':')
    if (entry.front() == L'/' || entry.front() == L'\\') return false;
    if (entry.find(L':') != std::wstring_view::npos) return false;

    size_t i = 0;
    bool hasSegment = false;
    while (i < entry.size()) {
        size_t sep = entry.find_first_of(L"/\\", i);
        std::wstring_view seg = (sep == std::wstring_view::npos)
                                    ? entry.substr(i)
                                    : entry.substr(i, sep - i);
        if (!seg.empty()) {
            if (seg == L"..") return false;
            if (isReservedWindowsStem(seg)) return false;
            if (seg != L".") hasSegment = true;
        }
        if (sep == std::wstring_view::npos) break;
        i = sep + 1;
    }
    return hasSegment;
}

inline bool isSafeArchiveEntryUtf8(std::string_view entry) noexcept {
    if (entry.empty()) return false;
    for (unsigned char c : entry) {
        if (c < 0x20 || c == 0x7F) return false;
    }
    std::wstring wide = Utf8ToWide(entry);
    if (wide.empty()) return false;
    return isSafeArchiveEntry(wide);
}

inline std::wstring normalizeRelativeExtensionPage(std::wstring_view raw) {
    raw = trimAsciiWhitespace(raw);
    if (raw.empty()) return {};
    if (raw.find(L"://") != std::wstring_view::npos) return {};
    std::wstring norm(raw);
    for (auto& c : norm) {
        if (c == L'\\') c = L'/';
    }
    while (!norm.empty() && norm.front() == L'/') norm.erase(norm.begin());
    if (norm.starts_with(L"./")) norm.erase(0, 2);
    if (norm.empty() || !isSafeArchiveEntry(norm)) return {};
    return norm;
}

inline uint16_t readLe16(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
}

inline uint32_t readLe32(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline bool readExactAt(HANDLE hFile, uint64_t offset, void* dst, size_t len) noexcept {
    LARGE_INTEGER pos{};
    pos.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(hFile, pos, nullptr, FILE_BEGIN)) return false;
    uint8_t* ptr = static_cast<uint8_t*>(dst);
    size_t remaining = len;
    while (remaining > 0) {
        DWORD chunk = static_cast<DWORD>((std::min)(remaining, static_cast<size_t>(16ULL * 1024 * 1024)));
        DWORD got = 0;
        if (!ReadFile(hFile, ptr, chunk, &got, nullptr) || got == 0) return false;
        ptr += got;
        remaining -= got;
    }
    return true;
}

struct ScopedWinHandle {
    HANDLE h = INVALID_HANDLE_VALUE;
    ScopedWinHandle() = default;
    explicit ScopedWinHandle(HANDLE handle) noexcept : h(handle) {}
    ~ScopedWinHandle() { reset(); }
    ScopedWinHandle(const ScopedWinHandle&) = delete;
    ScopedWinHandle& operator=(const ScopedWinHandle&) = delete;
    ScopedWinHandle(ScopedWinHandle&& o) noexcept : h(o.h) { o.h = INVALID_HANDLE_VALUE; }
    ScopedWinHandle& operator=(ScopedWinHandle&& o) noexcept {
        if (this != &o) { reset(); h = o.h; o.h = INVALID_HANDLE_VALUE; }
        return *this;
    }
    void reset(HANDLE next = INVALID_HANDLE_VALUE) noexcept {
        if (h != INVALID_HANDLE_VALUE && h != nullptr) CloseHandle(h);
        h = next;
    }
    bool valid() const noexcept { return h != INVALID_HANDLE_VALUE && h != nullptr; }
};

struct ScopedWinHttpHandle {
    HINTERNET h = nullptr;
    ScopedWinHttpHandle() = default;
    explicit ScopedWinHttpHandle(HINTERNET handle) noexcept : h(handle) {}
    ~ScopedWinHttpHandle() { reset(); }
    ScopedWinHttpHandle(const ScopedWinHttpHandle&) = delete;
    ScopedWinHttpHandle& operator=(const ScopedWinHttpHandle&) = delete;
    void reset(HINTERNET next = nullptr) noexcept {
        if (h) WinHttpCloseHandle(h);
        h = next;
    }
    explicit operator bool() const noexcept { return h != nullptr; }
};

// Direct ZIP Central Directory inspection (catches unsafe paths, Unix symlinks,
// device nodes, entry-count bombs, and uncompressed size bombs even before tar.exe runs).
inline CrxStatus inspectZipCentralDirectory(const std::filesystem::path& zipPath, std::wstring& err) {
    ScopedWinHandle hFile(CreateFileW(zipPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!hFile.valid()) {
        err = L"Failed to open extracted ZIP payload for safety inspection.";
        return CrxStatus::ExtractFailed;
    }
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(hFile.h, &sz) || sz.QuadPart < 22) {
        err = L"ZIP payload is truncated or too small.";
        return CrxStatus::InvalidHeader;
    }
    const uint64_t fileSize = static_cast<uint64_t>(sz.QuadPart);

    // Search backwards for End of Central Directory (PK\x05\x06) within the max comment window.
    const size_t tailLen = static_cast<size_t>((std::min)(fileSize, static_cast<uint64_t>(65535 + 22)));
    std::vector<uint8_t> tail(tailLen);
    if (!readExactAt(hFile.h, fileSize - tailLen, tail.data(), tailLen)) {
        err = L"Failed to read ZIP trailer.";
        return CrxStatus::ExtractFailed;
    }

    size_t eocdOffsetInTail = std::string::npos;
    for (size_t i = tailLen - 22 + 1; i-- > 0;) {
        if (tail[i] == 0x50 && tail[i + 1] == 0x4B && tail[i + 2] == 0x05 && tail[i + 3] == 0x06) {
            uint16_t commentLen = readLe16(&tail[i + 20]);
            if (i + 22 + commentLen == tailLen) {
                eocdOffsetInTail = i;
                break;
            }
        }
    }
    if (eocdOffsetInTail == std::string::npos) {
        err = L"ZIP end-of-central-directory record not found.";
        return CrxStatus::InvalidHeader;
    }

    const uint8_t* eocd = &tail[eocdOffsetInTail];
    const uint16_t diskNum = readLe16(eocd + 4);
    const uint16_t cdDisk = readLe16(eocd + 6);
    const uint16_t totalEntries = readLe16(eocd + 10);
    const uint32_t cdSize = readLe32(eocd + 12);
    const uint32_t cdOffset = readLe32(eocd + 16);

    if (diskNum != 0 || cdDisk != 0 || totalEntries == 0xFFFF || cdSize == 0xFFFFFFFF || cdOffset == 0xFFFFFFFF) {
        err = L"Multi-disk or ZIP64 archives are not supported.";
        return CrxStatus::ExtractFailed;
    }
    if (totalEntries > kMaxArchiveEntries) {
        err = L"Archive exceeds maximum allowed entry count.";
        return CrxStatus::ExtractFailed;
    }
    if (static_cast<uint64_t>(cdOffset) > fileSize || static_cast<uint64_t>(cdSize) > fileSize - cdOffset) {
        err = L"ZIP central directory extends past end of file.";
        return CrxStatus::InvalidHeader;
    }

    std::vector<uint8_t> cd(cdSize);
    if (cdSize > 0 && !readExactAt(hFile.h, cdOffset, cd.data(), cdSize)) {
        err = L"Failed to read ZIP central directory.";
        return CrxStatus::ExtractFailed;
    }

    size_t pos = 0;
    uint64_t totalUncompressed = 0;
    for (uint16_t idx = 0; idx < totalEntries; ++idx) {
        if (pos + 46 > cd.size()) {
            err = L"Truncated ZIP central directory entry.";
            return CrxStatus::InvalidHeader;
        }
        const uint8_t* hdr = &cd[pos];
        if (hdr[0] != 0x50 || hdr[1] != 0x4B || hdr[2] != 0x01 || hdr[3] != 0x02) {
            err = L"Invalid ZIP central directory entry signature.";
            return CrxStatus::InvalidHeader;
        }
        const uint16_t verMadeBy = readLe16(hdr + 4);
        const uint32_t uncompSize = readLe32(hdr + 24);
        const uint16_t nameLen = readLe16(hdr + 28);
        const uint16_t extraLen = readLe16(hdr + 30);
        const uint16_t commentLen = readLe16(hdr + 32);
        const uint32_t extAttr = readLe32(hdr + 38);

        const size_t entrySpan = 46ULL + nameLen + extraLen + commentLen;
        if (entrySpan > cd.size() - pos) {
            err = L"ZIP central directory entry exceeds directory bounds.";
            return CrxStatus::InvalidHeader;
        }

        // Check Unix file mode bits when created by Unix (3) or macOS (19)
        const uint8_t hostOs = static_cast<uint8_t>(verMadeBy >> 8);
        if (hostOs == 3 || hostOs == 19) {
            const uint32_t modeType = (extAttr >> 16) & 0xF000U;
            if (modeType == 0xA000U || modeType == 0x1000U || modeType == 0x2000U || modeType == 0x6000U) {
                err = L"Blocked unsafe archive entry (symlink or special device node).";
                return CrxStatus::PathTraversalBlocked;
            }
        }

        std::string_view name(reinterpret_cast<const char*>(hdr + 46), nameLen);
        if (!isSafeArchiveEntryUtf8(name)) {
            err = L"Blocked unsafe archive path: " + Utf8ToWide(name);
            return CrxStatus::PathTraversalBlocked;
        }

        if (uncompSize > kMaxExtractedBytes || totalUncompressed > kMaxExtractedBytes - uncompSize) {
            err = L"Archive exceeds maximum allowed uncompressed size.";
            return CrxStatus::ExtractFailed;
        }
        totalUncompressed += uncompSize;
        pos += entrySpan;
    }

    // Also inspect local file header names wouldn't disagree with central directory in a crafted polyglot
    return CrxStatus::Ok;
}

inline std::filesystem::path systemTarExePath() {
    wchar_t sysDir[MAX_PATH]{};
    UINT len = GetSystemDirectoryW(sysDir, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        return std::filesystem::path(sysDir) / L"tar.exe";
    }
    return L"C:\\Windows\\System32\\tar.exe";
}

inline bool runTarCommand(const std::wstring& args, std::string& outStdout, DWORD& outExitCode, std::wstring& err) {
    outStdout.clear();
    outExitCode = 1;

    const std::filesystem::path tarPath = systemTarExePath();
    if (!std::filesystem::exists(tarPath)) {
        err = L"Windows built-in tar.exe not found at " + tarPath.wstring();
        return false;
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE readRaw = nullptr, writeRaw = nullptr;
    if (!CreatePipe(&readRaw, &writeRaw, &sa, 0)) {
        err = L"CreatePipe failed while invoking tar.exe.";
        return false;
    }
    ScopedWinHandle readPipe(readRaw);
    ScopedWinHandle writePipe(writeRaw);
    SetHandleInformation(readPipe.h, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = writePipe.h;
    si.hStdError = writePipe.h;
    si.hStdInput = nullptr;

    PROCESS_INFORMATION pi{};
    std::wstring cmdLine = L"\"" + tarPath.wstring() + L"\" " + args;
    if (!CreateProcessW(tarPath.c_str(), cmdLine.data(), nullptr, nullptr, TRUE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        err = L"Failed to launch tar.exe (Win32 error " + std::to_wstring(GetLastError()) + L").";
        return false;
    }
    ScopedWinHandle hProcess(pi.hProcess);
    ScopedWinHandle hThread(pi.hThread);
    writePipe.reset(); // Close parent's write end so ReadFile reaches EOF when child exits.

    constexpr size_t kMaxStdoutBytes = 4ULL * 1024 * 1024;
    char buf[8192];
    DWORD got = 0;
    const ULONGLONG deadline = GetTickCount64() + kTarTimeoutMs;
    bool overflow = false;
    while (true) {
        DWORD avail = 0;
        if (!PeekNamedPipe(readPipe.h, nullptr, 0, nullptr, &avail, nullptr)) break;
        if (avail > 0) {
            DWORD toRead = (std::min)(avail, static_cast<DWORD>(sizeof(buf)));
            if (!ReadFile(readPipe.h, buf, toRead, &got, nullptr) || got == 0) break;
            if (outStdout.size() + got > kMaxStdoutBytes) {
                overflow = true;
                TerminateProcess(hProcess.h, 1);
                break;
            }
            outStdout.append(buf, got);
        } else {
            DWORD wait = WaitForSingleObject(hProcess.h, 25);
            if (wait == WAIT_OBJECT_0) {
                // Drain any remaining bytes after process exit.
                while (ReadFile(readPipe.h, buf, sizeof(buf), &got, nullptr) && got > 0) {
                    if (outStdout.size() + got > kMaxStdoutBytes) { overflow = true; break; }
                    outStdout.append(buf, got);
                }
                break;
            }
            if (GetTickCount64() > deadline) {
                TerminateProcess(hProcess.h, 1);
                WaitForSingleObject(hProcess.h, 2000);
                err = L"tar.exe timed out.";
                return false;
            }
        }
    }

    if (overflow) {
        WaitForSingleObject(hProcess.h, 2000);
        err = L"tar.exe output exceeded safety cap.";
        return false;
    }

    WaitForSingleObject(hProcess.h, 2000);
    if (!GetExitCodeProcess(hProcess.h, &outExitCode)) {
        err = L"Failed to query tar.exe exit code.";
        return false;
    }
    return true;
}

inline bool verifyNoReparsePointsAndSize(const std::filesystem::path& root,
                                         uint64_t& totalBytes,
                                         std::wstring& err) {
    WIN32_FIND_DATAW fd{};
    const std::filesystem::path pattern = root / L"*";
    HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) return true;
    struct Guard {
        HANDLE h;
        ~Guard() { FindClose(h); }
    } guard{hFind};

    do {
        const std::wstring_view name(fd.cFileName);
        if (name == L"." || name == L"..") continue;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            err = L"Blocked symlink/reparse point inside extracted extension.";
            return false;
        }
        const std::filesystem::path child = root / fd.cFileName;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            if (!verifyNoReparsePointsAndSize(child, totalBytes, err)) return false;
        } else {
            const uint64_t fileSize = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
            if (fileSize > kMaxExtractedBytes || totalBytes > kMaxExtractedBytes - fileSize) {
                err = L"Extracted extension exceeds maximum allowed size.";
                return false;
            }
            totalBytes += fileSize;
        }
    } while (FindNextFileW(hFind, &fd));
    return true;
}

inline std::filesystem::path makeUniqueTempPath(const std::filesystem::path& parentDir,
                                                std::wstring_view prefix,
                                                std::wstring_view suffix) {
    static std::atomic<uint64_t> s_seq{0};
    const uint64_t seq = s_seq.fetch_add(1, std::memory_order_relaxed);
    std::wstring name(prefix);
    name += std::to_wstring(GetCurrentProcessId());
    name += L"-";
    name += std::to_wstring(GetTickCount64());
    name += L"-";
    name += std::to_wstring(seq);
    name += suffix;
    return parentDir / name;
}

inline bool isQuoteSafePath(const std::filesystem::path& p) noexcept {
    const std::wstring& s = p.native();
    if (s.empty()) return false;
    return s.find(L'"') == std::wstring::npos && s.find(L'\0') == std::wstring::npos;
}

inline std::wstring localAppDataDir() {
    wchar_t buf[MAX_PATH * 2]{};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, static_cast<DWORD>(std::size(buf)));
    if (n > 0 && n < std::size(buf)) return std::wstring(buf, n);
    n = GetEnvironmentVariableW(L"USERPROFILE", buf, static_cast<DWORD>(std::size(buf)));
    if (n > 0 && n < std::size(buf)) return (std::filesystem::path(std::wstring(buf, n)) / L"AppData" / L"Local").wstring();
    return std::filesystem::temp_directory_path().wstring();
}

} // namespace ext_detail

// ------------------------------------------------------------------ Chrome Web Store ID Parser
// Parses 32-char [a-p] Chrome extension IDs from:
//   - Bare IDs (case-insensitive, surrounding whitespace ignored)
//   - https://chromewebstore.google.com/detail/[<slug>/]<id>[/...][?...][#...]
//   - https://chrome.google.com/webstore/detail/[<slug>/]<id>[/...][?...][#...]
// Rejects non-https store URLs, userinfo (@), foreign hosts, query-only IDs, and invalid IDs.
inline std::wstring parseChromeStoreId(std::wstring_view urlOrId) {
    urlOrId = ext_detail::trimAsciiWhitespace(urlOrId);
    if (urlOrId.empty()) return {};

    if (ext_detail::isValidExtensionId(urlOrId)) {
        return ext_detail::toLowerAscii(urlOrId);
    }

    if (!StartsWithIgnoreCaseAscii(urlOrId, L"https://")) return {};
    std::wstring_view rest = urlOrId.substr(8);

    // Authority ends at '/', '?', or '#'
    size_t authEnd = rest.find_first_of(L"/?#");
    std::wstring_view authority = (authEnd == std::wstring_view::npos) ? rest : rest.substr(0, authEnd);
    if (authority.find(L'@') != std::wstring_view::npos) return {}; // Reject userinfo spoofing

    // Strip optional :443 port only
    std::wstring_view host = authority;
    size_t colon = authority.find(L':');
    if (colon != std::wstring_view::npos) {
        if (authority.substr(colon) != L":443") return {};
        host = authority.substr(0, colon);
    }

    const std::wstring hostLow = ext_detail::toLowerAscii(host);
    std::wstring_view requiredPrefix;
    if (hostLow == L"chromewebstore.google.com") {
        requiredPrefix = L"/detail/";
    } else if (hostLow == L"chrome.google.com") {
        requiredPrefix = L"/webstore/detail/";
    } else {
        return {};
    }

    if (authEnd == std::wstring_view::npos || rest[authEnd] != L'/') return {};
    std::wstring_view pathAndRest = rest.substr(authEnd);
    size_t pathEnd = pathAndRest.find_first_of(L"?#");
    std::wstring_view path = (pathEnd == std::wstring_view::npos) ? pathAndRest : pathAndRest.substr(0, pathEnd);

    if (!path.starts_with(requiredPrefix)) return {};
    std::wstring_view tail = path.substr(requiredPrefix.size());
    if (tail.empty()) return {};

    // Split up to two path segments after /detail/: [<slug>/]<id>[/...]
    size_t slash1 = tail.find(L'/');
    std::wstring_view seg1 = (slash1 == std::wstring_view::npos) ? tail : tail.substr(0, slash1);
    std::wstring_view seg2;
    if (slash1 != std::wstring_view::npos) {
        std::wstring_view after1 = tail.substr(slash1 + 1);
        size_t slash2 = after1.find(L'/');
        seg2 = (slash2 == std::wstring_view::npos) ? after1 : after1.substr(0, slash2);
    }

    // Prefer seg2 (matches /detail/<slug>/<id>); otherwise check seg1 (matches /detail/<id>).
    if (!seg2.empty() && ext_detail::isValidExtensionId(seg2)) {
        return ext_detail::toLowerAscii(seg2);
    }
    if (ext_detail::isValidExtensionId(seg1)) {
        return ext_detail::toLowerAscii(seg1);
    }
    return {};
}

// ------------------------------------------------------------------ Manifest Validation
// Validates folder/manifest.json using search::Json.
//   - MV3 (manifest_version == 3): returns true with err cleared.
//   - MV2 (manifest_version == 2): returns true with honest deprecation warning in err & out.lastError.
//   - Chrome themes ("theme" key) and missing name/version: returns false with err set.
inline bool validateManifest(const std::filesystem::path& folder, ExtensionMeta& out, std::wstring& err) {
    err.clear();
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec)) {
        err = L"Extension folder does not exist.";
        return false;
    }
    const std::filesystem::path manifestPath = folder / L"manifest.json";
    if (!std::filesystem::is_regular_file(manifestPath, ec)) {
        err = L"Missing manifest.json in extension folder.";
        return false;
    }

    std::string text;
    if (!ReadFileAll(manifestPath, text, kMaxManifestBytes)) {
        err = L"Failed to read manifest.json (unreadable or exceeds 4 MiB cap).";
        return false;
    }
    // Strip optional UTF-8 BOM.
    if (text.size() >= 3 &&
        static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
        text.erase(0, 3);
    }

    Json root;
    if (!Json::parse(text, root) || root.type != Json::Obj) {
        err = L"manifest.json is not a valid JSON object.";
        return false;
    }

    if (root.hasNonNull("theme")) {
        err = L"Chrome themes are not supported as extensions in Search.";
        return false;
    }

    const Json* mvNode = root.get("manifest_version");
    if (!mvNode || mvNode->type != Json::Num ||
        (mvNode->num != 2.0 && mvNode->num != 3.0)) {
        err = L"Unsupported or missing manifest_version (expected 3, or legacy 2).";
        return false;
    }
    const int mv = static_cast<int>(mvNode->num);

    const std::wstring name = root.getWStr("name");
    const std::wstring version = root.getWStr("version");
    if (name.empty()) {
        err = L"manifest.json is missing required non-empty 'name'.";
        return false;
    }
    if (version.empty()) {
        err = L"manifest.json is missing required non-empty 'version'.";
        return false;
    }

    out.name = name;
    out.version = version;
    out.description = root.getWStr("description");
    out.folderPath = folder.wstring();
    out.manifestVersion = mv;

    // Popup page: action.default_popup (MV3), with MV2 fallback to browser_action / page_action
    std::wstring popupRaw;
    if (const auto* action = root.get("action"); action && action->type == Json::Obj) {
        popupRaw = action->getWStr("default_popup");
    }
    if (popupRaw.empty() && mv == 2) {
        if (const auto* ba = root.get("browser_action"); ba && ba->type == Json::Obj) {
            popupRaw = ba->getWStr("default_popup");
        }
        if (popupRaw.empty()) {
            if (const auto* pa = root.get("page_action"); pa && pa->type == Json::Obj) {
                popupRaw = pa->getWStr("default_popup");
            }
        }
    }
    out.popupPage = ext_detail::normalizeRelativeExtensionPage(popupRaw);

    // Options page: options_ui.page or legacy options_page
    std::wstring optionsRaw;
    if (const auto* optionsUi = root.get("options_ui"); optionsUi && optionsUi->type == Json::Obj) {
        optionsRaw = optionsUi->getWStr("page");
    }
    if (optionsRaw.empty()) {
        optionsRaw = root.getWStr("options_page");
    }
    out.optionsPage = ext_detail::normalizeRelativeExtensionPage(optionsRaw);

    // Include content-script and optional grants in the native consent prompt.
    // Bound the review so an oversized manifest cannot hide a later permission.
    out.permissions.clear();
    auto appendPerms = [&](const Json* arr) {
        if (!arr) return true;
        if (arr->type != Json::Arr || arr->arr.size() > 256) return false;
        for (const auto& item : arr->arr) {
            if (item.type != Json::Str || item.str.empty() || item.str.size() > 512) return false;
            auto p = Utf8ToWide(item.str);
            if (p.empty()) return false;
            if (std::find(out.permissions.begin(), out.permissions.end(), p) == out.permissions.end()) {
                if (out.permissions.size() >= 64) return false;
                out.permissions.push_back(std::move(p));
            }
        }
        return true;
    };
    for (const auto* key : {"permissions", "host_permissions", "optional_permissions", "optional_host_permissions"}) {
        if (!appendPerms(root.get(key))) { err = L"Invalid or oversized permission list."; return false; }
    }
    if (auto scripts = root.get("content_scripts")) {
        if (scripts->type != Json::Arr || scripts->arr.size() > 128) return false;
        for (const auto& script : scripts->arr) {
            if (script.type != Json::Obj || !script.get("matches") || !appendPerms(script.get("matches"))) {
                err = L"Invalid or oversized content script scope.";
                return false;
            }
        }
    }

    if (mv == 2) {
        err = L"Warning: Manifest V2 extension. Chromium/WebView2 159 deprecates and restricts MV2; prefer MV3.";
        out.lastError = err;
    } else {
        out.lastError.clear();
    }
    return true;
}

// Only this policy is used by the interactive installer. Archive parsing remains
// separate from the production install path. Never interpret a selected filename
// as code or use the legacy global registry to sideload into other profiles.
inline bool isLocalManifest(const std::filesystem::path& file) {
    if (!file.is_absolute() || !EqualsIgnoreCaseAscii(file.filename().wstring(), L"manifest.json") ||
        file.root_name().wstring().size() != 2 ||
        GetDriveTypeW(file.root_path().c_str()) != DRIVE_FIXED) return false;
    auto part = file;
    while (part != part.root_path()) {
        const DWORD attrs = GetFileAttributesW(part.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
        part = part.parent_path();
    }
    return true;
}

inline bool reviewableExtension(const ExtensionMeta& m, std::wstring& grants) {
    grants.clear();
    auto safeLabel = [](std::wstring_view label) {
        if (label.empty() || label.size() > 128) return false;
        for (auto c : label) {
            if (c < 0x20 || (c >= 0x7f && c <= 0x9f) ||
                (c >= 0x200b && c <= 0x200f) || (c >= 0x2028 && c <= 0x202e) ||
                (c >= 0x2066 && c <= 0x2069)) return false;
        }
        return true;
    };
    if (m.manifestVersion != 3 || !safeLabel(m.name) || !ext_detail::isValidChromeVersion(m.version) ||
        m.permissions.size() > 24) return false;
    for (const auto& p : m.permissions) {
        if (!safeLabel(p) || p == L"nativeMessaging" || p == L"debugger" || p == L"management" ||
            p == L"proxy" || p == L"browsingData" || p == L"cookies") return false;
        if (!grants.empty()) grants += L", ";
        grants += p;
        if (grants.size() > 900) return false;
    }
    if (grants.empty()) grants = L"None declared";
    return true;
}

// ------------------------------------------------------------------ CRX3 Strip & Safe Extract
// Strips the signed CRX3 header (Cr24 + version 3 + bounded headerLen) and extracts the
// inner ZIP via Windows built-in tar.exe ONLY after:
//   1. Verifying PK\x03\x04 ZIP magic
//   2. Inspecting the ZIP central directory directly for traversal, symlinks, device nodes,
//      entry count, and uncompressed size caps
//   3. Listing entries via `tar.exe -tf` and verifying every path passes isSafeArchiveEntry()
//   4. Extracting into a fresh staging directory, checking no reparse points were created,
//      validating manifest.json, and moving into destFolder.
//
// SECURITY WARNING: CRX3 RSA-SHA256 / ECDSA-SHA256 signature verification is NOT yet
// implemented in this helper. Callers must warn the user that the archive is unverified.
inline CrxStatus stripCrx3HeaderAndExtract(const std::filesystem::path& crxPath,
                                           const std::filesystem::path& destFolder,
                                           std::wstring& err) {
    err.clear();
    if (!ext_detail::isQuoteSafePath(destFolder)) {
        err = L"Destination folder path is empty or contains unsupported quote characters.";
        return CrxStatus::ExtractFailed;
    }

    ext_detail::ScopedWinHandle hCrx(CreateFileW(crxPath.c_str(), GENERIC_READ, FILE_SHARE_READ,
                                                 nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!hCrx.valid()) {
        err = L"Failed to open CRX3 file.";
        return CrxStatus::InvalidHeader;
    }

    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(hCrx.h, &sz) || sz.QuadPart < 16) {
        err = L"CRX file is missing or too small to contain a valid CRX3 header.";
        return CrxStatus::InvalidHeader;
    }
    const uint64_t totalSize = static_cast<uint64_t>(sz.QuadPart);
    if (totalSize > kMaxCrxFileBytes) {
        err = L"CRX file exceeds maximum allowed size (128 MiB).";
        return CrxStatus::InvalidHeader;
    }

    uint8_t headerPrefix[12]{};
    if (!ext_detail::readExactAt(hCrx.h, 0, headerPrefix, sizeof(headerPrefix))) {
        err = L"Failed to read CRX header.";
        return CrxStatus::InvalidHeader;
    }

    if (headerPrefix[0] != 'C' || headerPrefix[1] != 'r' ||
        headerPrefix[2] != '2' || headerPrefix[3] != '4') {
        err = L"Invalid CRX magic (expected 'Cr24').";
        return CrxStatus::InvalidHeader;
    }

    const uint32_t version = ext_detail::readLe32(headerPrefix + 4);
    if (version != 3U) {
        err = L"Unsupported CRX version " + std::to_wstring(version) + L" (only CRX3 is supported).";
        return CrxStatus::UnsupportedVersion;
    }

    const uint32_t headerSize = ext_detail::readLe32(headerPrefix + 8);
    if (headerSize > kMaxCrxHeaderBytes || static_cast<uint64_t>(headerSize) > totalSize - 12ULL) {
        err = L"CRX3 protobuf header length is out of bounds.";
        return CrxStatus::InvalidHeader;
    }

    const uint64_t zipOffset = 12ULL + static_cast<uint64_t>(headerSize);
    if (totalSize - zipOffset < 4ULL) {
        err = L"CRX3 file contains no ZIP payload.";
        return CrxStatus::InvalidHeader;
    }

    uint8_t zipMagic[4]{};
    if (!ext_detail::readExactAt(hCrx.h, zipOffset, zipMagic, sizeof(zipMagic))) {
        err = L"Failed to read ZIP payload magic.";
        return CrxStatus::InvalidHeader;
    }
    if (zipMagic[0] != 0x50 || zipMagic[1] != 0x4B || zipMagic[2] != 0x03 || zipMagic[3] != 0x04) {
        err = L"CRX3 payload is not a valid ZIP archive (expected PK\\x03\\x04).";
        return CrxStatus::InvalidHeader;
    }

    // Stream ZIP payload into a unique temp file.
    const std::filesystem::path tempRoot = std::filesystem::temp_directory_path();
    const std::filesystem::path tempZip = ext_detail::makeUniqueTempPath(tempRoot, L"search-crx-", L".zip");
    struct TempFileCleanup {
        std::filesystem::path path;
        ~TempFileCleanup() {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
    } zipGuard{tempZip};

    if (!ext_detail::isQuoteSafePath(tempZip)) {
        err = L"Temporary ZIP path contains unsupported quote characters.";
        return CrxStatus::ExtractFailed;
    }

    {
        ext_detail::ScopedWinHandle hZip(CreateFileW(tempZip.c_str(), GENERIC_WRITE, 0, nullptr,
                                                     CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!hZip.valid()) {
            err = L"Failed to create temporary ZIP file for extraction.";
            return CrxStatus::ExtractFailed;
        }
        LARGE_INTEGER startPos{};
        startPos.QuadPart = static_cast<LONGLONG>(zipOffset);
        if (!SetFilePointerEx(hCrx.h, startPos, nullptr, FILE_BEGIN)) {
            err = L"Failed to seek to CRX3 ZIP payload.";
            return CrxStatus::ExtractFailed;
        }
        std::vector<uint8_t> buf(64 * 1024);
        uint64_t remaining = totalSize - zipOffset;
        while (remaining > 0) {
            DWORD toRead = static_cast<DWORD>((std::min)(remaining, static_cast<uint64_t>(buf.size())));
            DWORD got = 0;
            if (!ReadFile(hCrx.h, buf.data(), toRead, &got, nullptr) || got == 0) {
                err = L"Failed reading CRX3 ZIP payload.";
                return CrxStatus::ExtractFailed;
            }
            DWORD written = 0;
            if (!WriteFile(hZip.h, buf.data(), got, &written, nullptr) || written != got) {
                err = L"Failed writing temporary ZIP payload.";
                return CrxStatus::ExtractFailed;
            }
            remaining -= got;
        }
        FlushFileBuffers(hZip.h);
    }

    // Gate 1: Inspect ZIP central directory directly before invoking tar.exe.
    if (CrxStatus cdStatus = ext_detail::inspectZipCentralDirectory(tempZip, err); cdStatus != CrxStatus::Ok) {
        return cdStatus;
    }

    // Gate 2: Run `tar.exe -tf` and validate every entry libarchive reports.
    std::string listing;
    DWORD exitCode = 1;
    if (!ext_detail::runTarCommand(L"-tf \"" + tempZip.wstring() + L"\"", listing, exitCode, err)) {
        return CrxStatus::ExtractFailed;
    }
    if (exitCode != 0) {
        err = L"tar.exe failed to list archive entries (exit code " + std::to_wstring(exitCode) + L").";
        return CrxStatus::InvalidHeader;
    }

    size_t entryCount = 0;
    size_t lineStart = 0;
    while (lineStart < listing.size()) {
        size_t lineEnd = listing.find('\n', lineStart);
        std::string_view line = (lineEnd == std::string::npos)
                                    ? std::string_view(listing).substr(lineStart)
                                    : std::string_view(listing).substr(lineStart, lineEnd - lineStart);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (!line.empty()) {
            ++entryCount;
            if (entryCount > kMaxArchiveEntries) {
                err = L"Archive exceeds maximum allowed entry count.";
                return CrxStatus::ExtractFailed;
            }
            if (!ext_detail::isSafeArchiveEntryUtf8(line)) {
                err = L"Blocked unsafe archive path from tar listing: " + Utf8ToWide(line);
                return CrxStatus::PathTraversalBlocked;
            }
        }
        if (lineEnd == std::string::npos) break;
        lineStart = lineEnd + 1;
    }
    if (entryCount == 0) {
        err = L"Archive contains no entries.";
        return CrxStatus::InvalidHeader;
    }

    // Create staging directory as a sibling of destFolder for atomic same-volume swap.
    std::error_code ec;
    const std::filesystem::path parentDir = destFolder.parent_path().empty()
                                                ? std::filesystem::current_path(ec)
                                                : destFolder.parent_path();
    std::filesystem::create_directories(parentDir, ec);
    if (ec) {
        err = L"Failed to create parent directory for extension.";
        return CrxStatus::ExtractFailed;
    }

    const std::filesystem::path stagingDir = ext_detail::makeUniqueTempPath(parentDir, L".search-stage-", L"");
    if (!ext_detail::isQuoteSafePath(stagingDir)) {
        err = L"Staging folder path contains unsupported quote characters.";
        return CrxStatus::ExtractFailed;
    }
    std::filesystem::create_directories(stagingDir, ec);
    if (ec) {
        err = L"Failed to create extension staging directory.";
        return CrxStatus::ExtractFailed;
    }
    struct StageCleanup {
        std::filesystem::path path;
        bool committed = false;
        ~StageCleanup() {
            if (!committed) {
                std::error_code rmEc;
                std::filesystem::remove_all(path, rmEc);
            }
        }
    } stageGuard{stagingDir, false};

    // Extract with Windows built-in tar.exe.
    std::string extractOut;
    if (!ext_detail::runTarCommand(L"-xf \"" + tempZip.wstring() + L"\" -C \"" + stagingDir.wstring() + L"\"",
                                   extractOut, exitCode, err)) {
        return CrxStatus::ExtractFailed;
    }
    if (exitCode != 0) {
        err = L"tar.exe extraction failed (exit code " + std::to_wstring(exitCode) + L").";
        return CrxStatus::ExtractFailed;
    }

    // Gate 3: Ensure no reparse points / symlinks and enforce uncompressed byte cap.
    uint64_t extractedBytes = 0;
    if (!ext_detail::verifyNoReparsePointsAndSize(stagingDir, extractedBytes, err)) {
        return CrxStatus::PathTraversalBlocked;
    }

    // Gate 4: Validate manifest.json inside the extracted package.
    ExtensionMeta meta;
    std::wstring manifestMsg;
    if (!validateManifest(stagingDir, meta, manifestMsg)) {
        err = manifestMsg;
        return CrxStatus::InvalidManifest;
    }

    // Replace destFolder cleanly using a sibling backup for rollback safety.
    std::filesystem::path backupDir;
    const bool hadExisting = std::filesystem::exists(destFolder, ec);
    if (hadExisting) {
        backupDir = ext_detail::makeUniqueTempPath(parentDir, L".search-bak-", L"");
        std::filesystem::rename(destFolder, backupDir, ec);
        if (ec) {
            err = L"Failed to replace existing extension folder.";
            return CrxStatus::ExtractFailed;
        }
    }
    std::filesystem::rename(stagingDir, destFolder, ec);
    if (ec) {
        if (hadExisting) {
            std::error_code rbEc;
            std::filesystem::rename(backupDir, destFolder, rbEc);
        }
        err = L"Failed to move extracted extension into destination folder.";
        return CrxStatus::ExtractFailed;
    }
    stageGuard.committed = true;
    if (hadExisting) {
        std::error_code rmEc;
        std::filesystem::remove_all(backupDir, rmEc);
    }

    // Propagate any non-fatal warning (e.g., MV2 deprecation notice).
    err = manifestMsg;
    return CrxStatus::Ok;
}

// ------------------------------------------------------------------ Chrome Web Store CRX3 Download
// Fetches public CRX3 over HTTPS from Google's public update endpoint:
//   https://clients2.google.com/service/update2/crx?response=redirect&prodversion=<ver>&acceptformat=crx3&x=id%3D<id>%26uc
//
// SECURITY WARNING: CRX3 RSA-SHA256 / ECDSA-SHA256 signature verification is NOT yet
// implemented in this helper. Downloaded files MUST be treated as unverified until
// signature verification is added (see Sources/Search/Crx.swift for the full proof check).
// On success (return true), `err` is populated with an explicit unverified-signature warning.
inline bool downloadCrxFromStore(const std::wstring& extId,
                                 const std::filesystem::path& outCrxPath,
                                 const std::wstring& chromeVersion,
                                 std::wstring& err) {
    err.clear();
    const std::wstring cleanId = parseChromeStoreId(extId);
    if (cleanId.empty() || !ext_detail::isValidExtensionId(cleanId)) {
        err = L"Invalid Chrome extension ID (expected 32 lowercase characters in [a-p]).";
        return false;
    }
    const std::wstring ver = chromeVersion.empty() ? std::wstring(kDefaultChromeStoreVersion) : chromeVersion;
    if (!ext_detail::isValidChromeVersion(ver)) {
        err = L"Invalid Chrome version string (expected digits and dots, e.g. 159.0.0.0).";
        return false;
    }

    const std::wstring path =
        L"/service/update2/crx?response=redirect&prodversion=" + ver +
        L"&acceptformat=crx3&x=id%3D" + cleanId + L"%26uc";

    ext_detail::ScopedWinHttpHandle hSession(WinHttpOpen(
        L"SearchWindows/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!hSession) {
        err = L"WinHttpOpen failed (error " + std::to_wstring(GetLastError()) + L").";
        return false;
    }
    WinHttpSetTimeouts(hSession.h, 15000, 15000, 15000, 30000);

    ext_detail::ScopedWinHttpHandle hConnect(
        WinHttpConnect(hSession.h, L"clients2.google.com", INTERNET_DEFAULT_HTTPS_PORT, 0));
    if (!hConnect) {
        err = L"WinHttpConnect failed (error " + std::to_wstring(GetLastError()) + L").";
        return false;
    }

    ext_detail::ScopedWinHttpHandle hRequest(WinHttpOpenRequest(
        hConnect.h, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!hRequest) {
        err = L"WinHttpOpenRequest failed (error " + std::to_wstring(GetLastError()) + L").";
        return false;
    }

    // Disallow HTTPS -> HTTP downgrade on redirect.
    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(hRequest.h, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

    if (!WinHttpSendRequest(hRequest.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(hRequest.h, nullptr)) {
        err = L"Failed to download CRX3 from Chrome Web Store (WinHTTP error " +
              std::to_wstring(GetLastError()) + L").";
        return false;
    }

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    if (!WinHttpQueryHeaders(hRequest.h,
                             WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize,
                             WINHTTP_NO_HEADER_INDEX)) {
        err = L"Failed to query HTTP status code from Chrome Web Store.";
        return false;
    }
    if (statusCode < 200 || statusCode >= 300) {
        err = L"Chrome Web Store returned HTTP " + std::to_wstring(statusCode) + L".";
        return false;
    }

    std::string payload;
    payload.reserve(64 * 1024);
    std::vector<char> chunk(64 * 1024);
    while (true) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hRequest.h, &avail)) {
            err = L"WinHttpQueryDataAvailable failed (error " + std::to_wstring(GetLastError()) + L").";
            return false;
        }
        if (avail == 0) break;
        const DWORD toRead = (std::min)(avail, static_cast<DWORD>(chunk.size()));
        DWORD got = 0;
        if (!WinHttpReadData(hRequest.h, chunk.data(), toRead, &got)) {
            err = L"WinHttpReadData failed (error " + std::to_wstring(GetLastError()) + L").";
            return false;
        }
        if (got == 0) break;
        if (payload.size() + got > kMaxCrxFileBytes) {
            err = L"Downloaded CRX3 exceeded maximum allowed size (128 MiB).";
            return false;
        }
        payload.append(chunk.data(), got);
    }

    if (payload.empty()) {
        err = L"Chrome Web Store returned an empty response for extension ID " + cleanId + L".";
        return false;
    }

    if (!WriteFileAtomic(outCrxPath, payload)) {
        err = L"Failed to write downloaded CRX3 atomically to disk.";
        return false;
    }

    err = L"Warning: CRX3 RSA-SHA256 signature verification is not yet implemented; package is UNVERIFIED.";
    return true;
}

// ------------------------------------------------------------------ Extension Registry
// Persisted atomically in %LOCALAPPDATA%\Search\extensions.json.
class ExtensionRegistry {
public:
    explicit ExtensionRegistry(std::filesystem::path filePath = defaultRegistryPath())
        : path_(std::move(filePath)) {}

    static std::filesystem::path defaultExtensionsDir() {
        return std::filesystem::path(ext_detail::localAppDataDir()) / L"Search" / L"Extensions";
    }

    static std::filesystem::path defaultRegistryPath() {
        return std::filesystem::path(ext_detail::localAppDataDir()) / L"Search" / L"extensions.json";
    }

    const std::filesystem::path& storagePath() const noexcept { return path_; }
    void setStoragePath(std::filesystem::path filePath) { path_ = std::move(filePath); }

    bool load() {
        std::error_code ec;
        if (!std::filesystem::exists(path_, ec)) {
            items_.clear();
            return true;
        }
        std::string text;
        if (!ReadFileAll(path_, text)) return false;
        Json root;
        if (!Json::parse(text, root)) return false;

        const Json* arr = nullptr;
        if (root.type == Json::Obj) {
            arr = root.get("extensions");
            if (!arr || arr->type != Json::Arr) return false;
        } else if (root.type == Json::Arr) {
            arr = &root;
        } else {
            return false;
        }

        std::vector<ExtensionMeta> parsed;
        parsed.reserve(arr->arr.size());
        for (const auto& entry : arr->arr) {
            ExtensionMeta m;
            if (ExtensionMeta::fromJson(entry, m)) {
                parsed.push_back(std::move(m));
            }
        }
        items_ = std::move(parsed);
        return true;
    }

    bool save() const {
        return WriteFileAtomic(path_, toJson().dump());
    }

    void upsert(const ExtensionMeta& meta) {
        if (meta.id.empty()) return;
        for (auto& existing : items_) {
            if (EqualsIgnoreCaseAscii(existing.id, meta.id)) {
                existing = meta;
                return;
            }
        }
        items_.push_back(meta);
    }

    bool remove(std::wstring_view id) {
        auto it = std::find_if(items_.begin(), items_.end(), [&](const ExtensionMeta& m) {
            return EqualsIgnoreCaseAscii(m.id, id);
        });
        if (it == items_.end()) return false;
        items_.erase(it);
        return true;
    }

    bool setEnabled(std::wstring_view id, bool enabled) {
        auto* m = findByIdMutable(id);
        if (!m) return false;
        m->enabled = enabled;
        return true;
    }

    bool setPinned(std::wstring_view id, bool pinned) {
        auto* m = findByIdMutable(id);
        if (!m) return false;
        m->pinned = pinned;
        return true;
    }

    bool setLastError(std::wstring_view id, const std::wstring& error) {
        auto* m = findByIdMutable(id);
        if (!m) return false;
        m->lastError = error;
        return true;
    }

    void clear() { items_.clear(); }

    const std::vector<ExtensionMeta>& list() const noexcept { return items_; }

    const ExtensionMeta* findById(std::wstring_view id) const noexcept {
        for (const auto& m : items_) {
            if (EqualsIgnoreCaseAscii(m.id, id)) return &m;
        }
        return nullptr;
    }

    ExtensionMeta* findByIdMutable(std::wstring_view id) noexcept {
        for (auto& m : items_) {
            if (EqualsIgnoreCaseAscii(m.id, id)) return &m;
        }
        return nullptr;
    }

    static std::wstring popupUrl(const ExtensionMeta& ext) {
        return buildExtensionResourceUrl(ext.id, ext.popupPage);
    }

    static std::wstring optionsUrl(const ExtensionMeta& ext) {
        return buildExtensionResourceUrl(ext.id, ext.optionsPage);
    }

    Json toJson() const {
        Json root = Json::makeObj();
        root.obj["schemaVersion"] = Json::makeNum(1);
        Json arr = Json::makeArr();
        for (const auto& m : items_) {
            arr.arr.push_back(m.toJson());
        }
        root.obj["extensions"] = std::move(arr);
        return root;
    }

private:
    static std::wstring buildExtensionResourceUrl(std::wstring_view id, std::wstring_view page) {
        if (id.empty() || page.empty()) return {};
        std::wstring cleanPage = ext_detail::normalizeRelativeExtensionPage(page);
        if (cleanPage.empty()) return {};
        return L"chrome-extension://" + ext_detail::toLowerAscii(id) + L"/" + cleanPage;
    }

    std::filesystem::path path_;
    std::vector<ExtensionMeta> items_;
};

// ------------------------------------------------------------------ Circuit Breaker
// Matches WINDOWS11-PLAN.md §5:
//   - Tracks failures within a sliding 60 s window
//   - 3 failures / 60 s -> BackingOff stage 1 (2 s) -> stage 2 (8 s) -> stage 3 (30 s) -> TRIPPED
//   - TRIPPED stays blocked until manualRestart() is called
struct ExtensionHealth {
    enum class State {
        Healthy,
        BackingOff,
        Tripped,
    };

    static constexpr size_t kFailureThreshold = 3;
    static constexpr int64_t kWindowMs = 60'000;
    static constexpr int64_t kBackoffStage1Ms = 2'000;
    static constexpr int64_t kBackoffStage2Ms = 8'000;
    static constexpr int64_t kBackoffStage3Ms = 30'000;

    State state = State::Healthy;
    int backoffStage = 0; // 0 = healthy, 1 = 2 s, 2 = 8 s, 3 = 30 s
    int64_t retryAfterMs = 0;
    std::vector<int64_t> failureTimestampsMs;
    int totalFailures = 0;
    std::wstring lastReason;

    static const wchar_t* stateName(State s) noexcept {
        switch (s) {
        case State::Healthy: return L"HEALTHY";
        case State::BackingOff: return L"BACKING_OFF";
        case State::Tripped: return L"TRIPPED";
        }
        return L"UNKNOWN";
    }

    static int64_t backoffDurationForStage(int stage) noexcept {
        switch (stage) {
        case 1: return kBackoffStage1Ms;
        case 2: return kBackoffStage2Ms;
        case 3: return kBackoffStage3Ms;
        default: return 0;
        }
    }

    int64_t currentBackoffMs() const noexcept {
        return state == State::BackingOff ? backoffDurationForStage(backoffStage) : 0;
    }

    bool isTripped() const noexcept { return state == State::Tripped; }

    bool canRun(int64_t nowMs) const noexcept {
        switch (state) {
        case State::Healthy: return true;
        case State::BackingOff: return nowMs >= retryAfterMs;
        case State::Tripped: return false;
        }
        return false;
    }

    size_t failuresInWindow(int64_t nowMs) const noexcept {
        size_t count = 0;
        for (int64_t ts : failureTimestampsMs) {
            if (nowMs >= ts && (nowMs - ts) <= kWindowMs) ++count;
        }
        return count;
    }

    void recordFailure(int64_t nowMs, std::wstring reason = {}) {
        ++totalFailures;
        if (!reason.empty()) lastReason = std::move(reason);

        if (state == State::Tripped) return;

        if (state == State::BackingOff) {
            if (backoffStage < 3) {
                ++backoffStage;
                retryAfterMs = nowMs + backoffDurationForStage(backoffStage);
            } else {
                state = State::Tripped;
                retryAfterMs = 0;
            }
            return;
        }

        // Healthy: prune expired entries outside the 60 s window and record this failure.
        std::erase_if(failureTimestampsMs, [&](int64_t ts) {
            return nowMs >= ts && (nowMs - ts) > kWindowMs;
        });
        failureTimestampsMs.push_back(nowMs);
        if (failureTimestampsMs.size() >= kFailureThreshold) {
            failureTimestampsMs.clear();
            state = State::BackingOff;
            backoffStage = 1;
            retryAfterMs = nowMs + kBackoffStage1Ms;
        }
    }

    void recordSuccess(int64_t /*nowMs*/) noexcept {
        if (state == State::Tripped) return; // Requires manualRestart()
        state = State::Healthy;
        backoffStage = 0;
        retryAfterMs = 0;
        failureTimestampsMs.clear();
    }

    void manualRestart() noexcept {
        state = State::Healthy;
        backoffStage = 0;
        retryAfterMs = 0;
        failureTimestampsMs.clear();
        lastReason.clear();
    }
};

// ------------------------------------------------------------------ WebView2 Thin COM Wrappers
#ifdef __ICoreWebView2EnvironmentOptions6_INTERFACE_DEFINED__
// Must be called on the environment options BEFORE CreateCoreWebView2EnvironmentWithOptions().
// WebView2 defaults AreBrowserExtensionsEnabled to FALSE and makes it immutable afterward.
inline HRESULT enableExtensionsOnEnvOptions(ICoreWebView2EnvironmentOptions* envOptions) {
    if (!envOptions) return E_POINTER;
    Microsoft::WRL::ComPtr<ICoreWebView2EnvironmentOptions6> opts6;
    HRESULT hr = envOptions->QueryInterface(IID_PPV_ARGS(&opts6));
    if (FAILED(hr) || !opts6) return FAILED(hr) ? hr : E_NOINTERFACE;
    return opts6->put_AreBrowserExtensionsEnabled(TRUE);
}
#endif // __ICoreWebView2EnvironmentOptions6_INTERFACE_DEFINED__

#ifdef __ICoreWebView2Profile7_INTERFACE_DEFINED__
inline std::wstring wv2TakeCoMemString(LPWSTR raw) {
    if (!raw) return {};
    std::wstring out(raw);
    CoTaskMemFree(raw);
    return out;
}

inline HRESULT addExtensionAsync(
    ICoreWebView2Profile* profile,
    const std::filesystem::path& folderPath,
    std::function<void(HRESULT, std::wstring id, std::wstring name)> callback = {}) {
    if (!profile) return E_POINTER;
    Microsoft::WRL::ComPtr<ICoreWebView2Profile7> profile7;
    HRESULT hr = profile->QueryInterface(IID_PPV_ARGS(&profile7));
    if (FAILED(hr) || !profile7) return FAILED(hr) ? hr : E_NOINTERFACE;

    return profile7->AddBrowserExtension(
        folderPath.c_str(),
        Microsoft::WRL::Callback<ICoreWebView2ProfileAddBrowserExtensionCompletedHandler>(
            [cb = std::move(callback)](HRESULT errorCode, ICoreWebView2BrowserExtension* result) -> HRESULT {
                std::wstring id, name;
                if (SUCCEEDED(errorCode) && result) {
                    LPWSTR rawId = nullptr;
                    LPWSTR rawName = nullptr;
                    if (SUCCEEDED(result->get_Id(&rawId))) id = wv2TakeCoMemString(rawId);
                    if (SUCCEEDED(result->get_Name(&rawName))) name = wv2TakeCoMemString(rawName);
                }
                if (cb) cb(errorCode, std::move(id), std::move(name));
                return S_OK;
            }).Get());
}

inline HRESULT setExtensionEnabledAsync(
    ICoreWebView2Profile* profile,
    std::wstring_view extId,
    bool enabled,
    std::function<void(HRESULT)> callback = {}) {
    if (!profile) return E_POINTER;
    Microsoft::WRL::ComPtr<ICoreWebView2Profile7> profile7;
    HRESULT hr = profile->QueryInterface(IID_PPV_ARGS(&profile7));
    if (FAILED(hr) || !profile7) return FAILED(hr) ? hr : E_NOINTERFACE;

    return profile7->GetBrowserExtensions(
        Microsoft::WRL::Callback<ICoreWebView2ProfileGetBrowserExtensionsCompletedHandler>(
            [targetId = std::wstring(extId), enabled, cb = std::move(callback)](
                HRESULT errorCode, ICoreWebView2BrowserExtensionList* list) -> HRESULT {
                if (FAILED(errorCode) || !list) {
                    if (cb) cb(FAILED(errorCode) ? errorCode : E_FAIL);
                    return S_OK;
                }
                UINT32 count = 0;
                list->get_Count(&count);
                for (UINT32 i = 0; i < count; ++i) {
                    Microsoft::WRL::ComPtr<ICoreWebView2BrowserExtension> ext;
                    if (FAILED(list->GetValueAtIndex(i, &ext)) || !ext) continue;
                    LPWSTR rawId = nullptr;
                    if (FAILED(ext->get_Id(&rawId))) continue;
                    std::wstring curId = wv2TakeCoMemString(rawId);
                    if (!EqualsIgnoreCaseAscii(curId, targetId)) continue;
                    HRESULT ehr = ext->Enable(
                        enabled ? TRUE : FALSE,
                        Microsoft::WRL::Callback<ICoreWebView2BrowserExtensionEnableCompletedHandler>(
                            [cb](HRESULT enableHr) -> HRESULT {
                                if (cb) cb(enableHr);
                                return S_OK;
                            }).Get());
                    if (FAILED(ehr) && cb) cb(ehr);
                    return S_OK;
                }
                if (cb) cb(HRESULT_FROM_WIN32(ERROR_NOT_FOUND));
                return S_OK;
            }).Get());
}

inline HRESULT removeExtensionAsync(
    ICoreWebView2Profile* profile,
    std::wstring_view extId,
    std::function<void(HRESULT)> callback = {}) {
    if (!profile) return E_POINTER;
    Microsoft::WRL::ComPtr<ICoreWebView2Profile7> profile7;
    HRESULT hr = profile->QueryInterface(IID_PPV_ARGS(&profile7));
    if (FAILED(hr) || !profile7) return FAILED(hr) ? hr : E_NOINTERFACE;

    return profile7->GetBrowserExtensions(
        Microsoft::WRL::Callback<ICoreWebView2ProfileGetBrowserExtensionsCompletedHandler>(
            [targetId = std::wstring(extId), cb = std::move(callback)](
                HRESULT errorCode, ICoreWebView2BrowserExtensionList* list) -> HRESULT {
                if (FAILED(errorCode) || !list) {
                    if (cb) cb(FAILED(errorCode) ? errorCode : E_FAIL);
                    return S_OK;
                }
                UINT32 count = 0;
                list->get_Count(&count);
                for (UINT32 i = 0; i < count; ++i) {
                    Microsoft::WRL::ComPtr<ICoreWebView2BrowserExtension> ext;
                    if (FAILED(list->GetValueAtIndex(i, &ext)) || !ext) continue;
                    LPWSTR rawId = nullptr;
                    if (FAILED(ext->get_Id(&rawId))) continue;
                    std::wstring curId = wv2TakeCoMemString(rawId);
                    if (!EqualsIgnoreCaseAscii(curId, targetId)) continue;
                    HRESULT rhr = ext->Remove(
                        Microsoft::WRL::Callback<ICoreWebView2BrowserExtensionRemoveCompletedHandler>(
                            [cb](HRESULT removeHr) -> HRESULT {
                                if (cb) cb(removeHr);
                                return S_OK;
                            }).Get());
                    if (FAILED(rhr) && cb) cb(rhr);
                    return S_OK;
                }
                if (cb) cb(HRESULT_FROM_WIN32(ERROR_NOT_FOUND));
                return S_OK;
            }).Get());
}

// Reconciles the WebView2 profile with a snapshot of `registry`:
//   - Existing loaded extensions present in `registry` have Enable(meta.enabled) applied if mismatched.
//   - Enabled entries in `registry` missing from the profile whose folderPath exists are added.
// Unregistered extensions already in the profile are left untouched.
inline HRESULT syncExtensionsWithProfileAsync(
    ICoreWebView2Profile* profile,
    const ExtensionRegistry& registry,
    std::function<void(HRESULT, size_t syncedCount)> callback = {}) {
    if (!profile) return E_POINTER;
    Microsoft::WRL::ComPtr<ICoreWebView2Profile7> profile7;
    HRESULT hr = profile->QueryInterface(IID_PPV_ARGS(&profile7));
    if (FAILED(hr) || !profile7) return FAILED(hr) ? hr : E_NOINTERFACE;

    // Snapshot registry entries so the async callback never holds a dangling reference.
    std::vector<ExtensionMeta> snapshot = registry.list();
    Microsoft::WRL::ComPtr<ICoreWebView2Profile7> keepProfile = profile7;

    return profile7->GetBrowserExtensions(
        Microsoft::WRL::Callback<ICoreWebView2ProfileGetBrowserExtensionsCompletedHandler>(
            [keepProfile, snapshot = std::move(snapshot), cb = std::move(callback)](
                HRESULT errorCode, ICoreWebView2BrowserExtensionList* list) -> HRESULT {
                if (FAILED(errorCode) || !list) {
                    if (cb) cb(FAILED(errorCode) ? errorCode : E_FAIL, 0);
                    return S_OK;
                }

                UINT32 count = 0;
                list->get_Count(&count);
                std::vector<std::wstring> loadedIds;
                loadedIds.reserve(count);
                size_t synced = 0;

                for (UINT32 i = 0; i < count; ++i) {
                    Microsoft::WRL::ComPtr<ICoreWebView2BrowserExtension> ext;
                    if (FAILED(list->GetValueAtIndex(i, &ext)) || !ext) continue;
                    LPWSTR rawId = nullptr;
                    if (FAILED(ext->get_Id(&rawId))) continue;
                    std::wstring curId = wv2TakeCoMemString(rawId);
                    loadedIds.push_back(curId);

                    for (const auto& meta : snapshot) {
                        if (!EqualsIgnoreCaseAscii(curId, meta.id)) continue;
                        BOOL isEnabled = FALSE;
                        if (SUCCEEDED(ext->get_IsEnabled(&isEnabled)) &&
                            (isEnabled != FALSE) != meta.enabled) {
                            ext->Enable(
                                meta.enabled ? TRUE : FALSE,
                                Microsoft::WRL::Callback<ICoreWebView2BrowserExtensionEnableCompletedHandler>(
                                    [](HRESULT) -> HRESULT { return S_OK; }).Get());
                        }
                        ++synced;
                        break;
                    }
                }

                for (const auto& meta : snapshot) {
                    if (!meta.enabled || meta.folderPath.empty()) continue;
                    bool found = false;
                    for (const auto& loaded : loadedIds) {
                        if (EqualsIgnoreCaseAscii(loaded, meta.id)) {
                            found = true;
                            break;
                        }
                    }
                    if (found) continue;
                    std::error_code ec;
                    if (!std::filesystem::is_directory(meta.folderPath, ec)) continue;
                    if (SUCCEEDED(keepProfile->AddBrowserExtension(
                            meta.folderPath.c_str(),
                            Microsoft::WRL::Callback<ICoreWebView2ProfileAddBrowserExtensionCompletedHandler>(
                                [](HRESULT, ICoreWebView2BrowserExtension*) -> HRESULT {
                                    return S_OK;
                                }).Get()))) {
                        ++synced;
                    }
                }

                if (cb) cb(S_OK, synced);
                return S_OK;
            }).Get());
}
#endif // __ICoreWebView2Profile7_INTERFACE_DEFINED__

} // namespace search
