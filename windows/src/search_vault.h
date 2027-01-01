// Hardened DPAPI-encrypted password vault, CSPRNG password generator, never-save list,
// safe Chrome/Edge/Brave/Firefox CSV import/export, and OS-verified Windows Hello helper.
//
// Phase 2 swap contract (replacing search_data.h's legacy VaultEntry / VaultStore):
//   1. Remove lines 362-553 of windows/src/search_data.h (struct VaultEntry & struct VaultStore).
//   2. #include "search_vault.h" in windows/src/main.cpp (optionally define SEARCH_VAULT_REPLACE_LEGACY
//      before including to alias search::VaultEntry = PasswordEntry and search::VaultStore = PasswordVault).
//   3. In main.cpp:
//        - g_vault.toMetaJson() / load() / save() / remove() / importCsv() keep identical signatures.
//        - g_vault.upsert(host, user, pass, /*httpClearOnly=*/false) accepts optional 4th arg.
//        - Replace direct pointer access `g_vault.findById(id)` with thread-safe
//          `std::optional<search::PasswordEntry> e = g_vault.findEntryCopy(id)` (or `getEntryForFill(id, pageUrl)`
//          when autofilling into a page, enforcing the HTTPS -> HTTP downgrade block!).
//        - Replace `PromptWindowsHelloIfNeeded(reason)` with
//          `search::PasswordVault::verifyUserWithHello(g_hwnd, reason) == search::HelloStatus::Verified`.
//        - Load/save never-save list via `g_vault.loadNeverList(g_dataDir / L"passwords.never")`.
//   4. Ensure bcrypt.lib and runtimeobject.lib are linked (auto-linked via #pragma comment(lib, ...) below).
//
// Windows Hello note:
//   Uses IUserConsentVerifierInterop::RequestVerificationForWindowAsync (Windows.Security.Credentials.UI)
//   for genuine OS-brokered verification (PIN / fingerprint / face / Windows account password), rather than
//   CredUIPromptForWindowsCredentialsW alone (which only collects credentials unless manually checked via LSA).
#pragma once
#include "search_prefs.h"
#include <objbase.h>
#include <wincrypt.h>
#include <bcrypt.h>
#include <webauthn.h>
#include <roapi.h>
#include <winstring.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <UserConsentVerifierInterop.h>

#pragma warning(push, 3)
#include <windows.security.credentials.ui.h>
#pragma warning(pop)

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <ctime>
#include <cwctype>
#include <filesystem>
#include <limits>
#include <mutex>
#include <optional>
#include <set>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "webauthn.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "runtimeobject.lib")

namespace search {

namespace vault_detail {

inline void SecureZeroStr(std::string& s) noexcept {
    if (!s.empty()) {
        SecureZeroMemory(s.data(), s.size());
    }
    s.clear();
}

inline void SecureZeroWStr(std::wstring& s) noexcept {
    if (!s.empty()) {
        SecureZeroMemory(s.data(), s.size() * sizeof(wchar_t));
    }
    s.clear();
}

struct ScopedZeroStr {
    std::string& s;
    ~ScopedZeroStr() noexcept { SecureZeroStr(s); }
};

struct ScopedZeroWStr {
    std::wstring& s;
    ~ScopedZeroWStr() noexcept { SecureZeroWStr(s); }
};

inline std::wstring NewGuidString() {
    GUID g{};
    if (FAILED(CoCreateGuid(&g))) return L"00000000-0000-0000-0000-000000000000";
    wchar_t buf[64]{};
    swprintf_s(buf, L"%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
               g.Data1, g.Data2, g.Data3, g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
               g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return buf;
}

inline int64_t NowEpoch() noexcept {
    return static_cast<int64_t>(std::time(nullptr));
}

inline wchar_t AsciiLower(wchar_t c) noexcept {
    return (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c + 32) : c;
}

inline std::wstring ToLowerTrimmed(std::wstring_view s) {
    while (!s.empty() && std::iswspace(s.front())) s.remove_prefix(1);
    while (!s.empty() && std::iswspace(s.back())) s.remove_suffix(1);
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) out.push_back(AsciiLower(c));
    return out;
}

inline bool IsMultiLabelSuffix(std::wstring_view suffix) noexcept {
    static constexpr const wchar_t* kSuffixes[] = {
        L"ac.in", L"ac.jp", L"ac.kr", L"ac.nz", L"ac.uk", L"ac.za",
        L"amazonaws.com", L"appspot.com", L"azurewebsites.net", L"blogspot.com",
        L"cloudfront.net", L"co.at", L"co.hu", L"co.id", L"co.il", L"co.in",
        L"co.jp", L"co.ke", L"co.kr", L"co.nz", L"co.th", L"co.tz", L"co.uk",
        L"co.za", L"com.ar", L"com.au", L"com.bd", L"com.br", L"com.cl",
        L"com.cn", L"com.co", L"com.ec", L"com.eg", L"com.es", L"com.fr",
        L"com.gr", L"com.hk", L"com.lk", L"com.mx", L"com.my", L"com.ng",
        L"com.pe", L"com.ph", L"com.pk", L"com.pl", L"com.pt", L"com.ro",
        L"com.ru", L"com.sa", L"com.sg", L"com.tr", L"com.tw", L"com.ua",
        L"com.ve", L"com.vn", L"edu.au", L"edu.cn", L"eu.org", L"firebaseapp.com",
        L"gc.ca", L"github.io", L"gitlab.io", L"go.jp", L"gov.au", L"gov.ca",
        L"gov.cn", L"gov.in", L"gov.uk", L"herokuapp.com", L"ltd.uk", L"me.uk",
        L"myshopify.com", L"ne.jp", L"ne.kr", L"net.au", L"net.br", L"net.cn",
        L"net.in", L"net.nz", L"net.uk", L"netlify.app", L"or.at", L"or.jp",
        L"or.kr", L"org.au", L"org.br", L"org.cn", L"org.in", L"org.nz",
        L"org.uk", L"org.za", L"pages.dev", L"plc.uk", L"r2.dev", L"s3.amazonaws.com",
        L"vercel.app", L"web.app", L"wordpress.com", L"workers.dev"
    };
    return std::binary_search(std::begin(kSuffixes), std::end(kSuffixes), suffix);
}

inline bool IsIpAddress(std::wstring_view host) noexcept {
    if (host.find(L':') != std::wstring_view::npos) return true;
    bool allDotDigit = !host.empty();
    for (wchar_t c : host) {
        if (c != L'.' && (c < L'0' || c > L'9')) { allDotDigit = false; break; }
    }
    return allDotDigit;
}

// Mirrors Vault.swift host(of:): rejects non-http/https schemes (e.g. android://, file://, javascript:).
inline std::wstring NormalizeHostStrict(std::wstring_view urlOrHost, bool* outIsHttpScheme = nullptr) {
    if (outIsHttpScheme) *outIsHttpScheme = false;
    while (!urlOrHost.empty() && std::iswspace(urlOrHost.front())) urlOrHost.remove_prefix(1);
    while (!urlOrHost.empty() && std::iswspace(urlOrHost.back())) urlOrHost.remove_suffix(1);
    if (urlOrHost.empty()) return {};

    std::wstring_view work = urlOrHost;
    auto schemeSep = work.find(L"://");
    if (schemeSep != std::wstring_view::npos) {
        std::wstring sch = ToLowerTrimmed(work.substr(0, schemeSep));
        if (sch != L"http" && sch != L"https") return {};
        if (outIsHttpScheme && sch == L"http") *outIsHttpScheme = true;
        work.remove_prefix(schemeSep + 3);
    }
    auto end = work.find_first_of(L"/?#");
    std::wstring_view auth = work.substr(0, end == std::wstring_view::npos ? work.size() : end);
    auto at = auth.rfind(L'@');
    if (at != std::wstring_view::npos) auth.remove_prefix(at + 1);
    std::wstring host;
    if (!auth.empty() && auth.front() == L'[') {
        auto close = auth.find(L']');
        host.assign(close == std::wstring_view::npos ? auth.substr(1) : auth.substr(1, close - 1));
    } else {
        auto colon = auth.find(L':');
        host.assign(colon == std::wstring_view::npos ? auth : auth.substr(0, colon));
    }
    host = ToLowerTrimmed(host);
    while (!host.empty() && host.back() == L'.') host.pop_back();
    if (host.starts_with(L"www.")) host.erase(0, 4);
    return host;
}

// Mirrors Registrable.swift domain(of:) with compact public suffix table.
inline std::wstring RegistrableDomain(std::wstring_view host) {
    std::wstring name = ToLowerTrimmed(host);
    while (!name.empty() && name.back() == L'.') name.pop_back();
    if (name.empty() || IsIpAddress(name)) return name;
    auto d1 = name.rfind(L'.');
    if (d1 == std::wstring::npos || d1 == 0) return name;
    auto d2 = name.rfind(L'.', d1 - 1);
    if (d2 == std::wstring::npos) return name;
    std::wstring_view last2(name.data() + d2 + 1, name.size() - d2 - 1);
    if (IsMultiLabelSuffix(last2)) {
        if (d2 == 0) return name;
        auto d3 = name.rfind(L'.', d2 - 1);
        return d3 == std::wstring::npos ? name : name.substr(d3 + 1);
    }
    return std::wstring(last2);
}

inline bool CryptRandomU32(uint32_t& out) noexcept {
    return BCRYPT_SUCCESS(BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&out), sizeof(out),
                                          BCRYPT_USE_SYSTEM_PREFERRED_RNG));
}

// Unbiased uniform integer in [0, upperBound) via rejection sampling.
inline bool CryptRandomBounded(uint32_t upperBound, uint32_t& out) noexcept {
    if (upperBound == 0) return false;
    if (upperBound == 1) { out = 0; return true; }
    uint32_t threshold = (0u - upperBound) % upperBound;
    for (int tries = 0; tries < 64; ++tries) {
        uint32_t r = 0;
        if (!CryptRandomU32(r)) return false;
        if (r >= threshold) {
            out = r % upperBound;
            return true;
        }
    }
    return false;
}

inline std::string CsvEscape(std::string_view field) {
    bool needQuote = false;
    for (char c : field) {
        if (c == ',' || c == '"' || c == '\n' || c == '\r') { needQuote = true; break; }
    }
    if (!needQuote) return std::string(field);
    std::string out;
    out.reserve(field.size() + 4);
    out.push_back('"');
    for (char c : field) {
        if (c == '"') out += "\"\"";
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
}

// RFC 4180 CSV parser supporting quoted fields, doubled quotes, and embedded newlines.
inline std::vector<std::vector<std::string>> ParseCsvRows(std::string_view csv) {
    std::vector<std::vector<std::string>> rows;
    std::vector<std::string> row;
    std::string field;
    bool quoted = false;

    for (size_t i = 0; i < csv.size(); ++i) {
        char c = csv[i];
        if (quoted) {
            if (c == '"') {
                if (i + 1 < csv.size() && csv[i + 1] == '"') {
                    field.push_back('"');
                    ++i;
                } else {
                    quoted = false;
                }
            } else {
                field.push_back(c);
            }
        } else {
            if (c == '"') {
                quoted = true;
            } else if (c == ',') {
                row.push_back(std::move(field));
                field.clear();
            } else if (c == '\r' || c == '\n') {
                if (c == '\r' && i + 1 < csv.size() && csv[i + 1] == '\n') ++i;
                row.push_back(std::move(field));
                field.clear();
                bool nonEmpty = false;
                for (const auto& cell : row) if (!cell.empty()) { nonEmpty = true; break; }
                if (nonEmpty) rows.push_back(std::move(row));
                row.clear();
            } else {
                field.push_back(c);
            }
        }
    }
    row.push_back(std::move(field));
    bool nonEmpty = false;
    for (const auto& cell : row) if (!cell.empty()) { nonEmpty = true; break; }
    if (nonEmpty) rows.push_back(std::move(row));
    return rows;
}

inline void WipeCsvRows(std::vector<std::vector<std::string>>& rows) noexcept {
    for (auto& row : rows) {
        for (auto& cell : row) SecureZeroStr(cell);
    }
    rows.clear();
}

} // namespace vault_detail

// ------------------------------------------------------------------ Windows Hello status
enum class HelloStatus {
    Verified = 0,
    Cancelled,
    Unavailable,
    Error
};

inline constexpr const wchar_t* HelloStatusLabel(HelloStatus s) noexcept {
    switch (s) {
    case HelloStatus::Verified:    return L"Verified";
    case HelloStatus::Cancelled:   return L"Cancelled";
    case HelloStatus::Unavailable: return L"Unavailable";
    case HelloStatus::Error:       return L"Error";
    }
    return L"Error";
}

// ------------------------------------------------------------------ Password generator options
struct PasswordGenOptions {
    size_t length = 20;
    bool uppercase = true;
    bool lowercase = true;
    bool digits = true;
    bool symbols = true;
    bool avoidAmbiguous = false;
    std::wstring customSymbols = L"!@#$%^&*()-_=+[]{}.,;:?";
};

// ------------------------------------------------------------------ PasswordMeta (no secrets!)
// Safe for UI lists, WebMessage payloads, and autocomplete dropdowns.
struct PasswordMeta {
    std::wstring id;
    std::wstring host;
    std::wstring username;
    int64_t used = 0;
    bool httpClearOnly = false; // Saved from plain http://; never handed to another scheme's downgrade.

    Json toJson() const {
        Json j = Json::makeObj();
        j.obj["id"] = Json::makeWStr(id);
        j.obj["host"] = Json::makeWStr(host);
        j.obj["username"] = Json::makeWStr(username);
        j.obj["used"] = Json::makeNum(static_cast<double>(used));
        j.obj["httpClearOnly"] = Json::makeBool(httpClearOnly);
        return j;
    }
};

// ------------------------------------------------------------------ PasswordEntry (wipes password on destroy/assign/move)
struct PasswordEntry {
    std::wstring id;
    std::wstring host;
    std::wstring username;
    std::wstring password;
    int64_t used = 0;
    bool httpClearOnly = false;

    PasswordEntry() = default;
    PasswordEntry(std::wstring id_, std::wstring host_, std::wstring username_, std::wstring password_,
                  int64_t used_ = 0, bool httpClearOnly_ = false)
        : id(std::move(id_)), host(std::move(host_)), username(std::move(username_)),
          password(std::move(password_)), used(used_), httpClearOnly(httpClearOnly_) {}

    PasswordEntry(const PasswordEntry&) = default;
    PasswordEntry& operator=(const PasswordEntry& other) {
        if (this != &other) {
            vault_detail::SecureZeroWStr(password);
            id = other.id;
            host = other.host;
            username = other.username;
            password = other.password;
            used = other.used;
            httpClearOnly = other.httpClearOnly;
        }
        return *this;
    }

    PasswordEntry(PasswordEntry&& other) noexcept
        : id(std::move(other.id)), host(std::move(other.host)), username(std::move(other.username)),
          used(other.used), httpClearOnly(other.httpClearOnly) {
        password = other.password;
        vault_detail::SecureZeroWStr(other.password);
    }

    PasswordEntry& operator=(PasswordEntry&& other) noexcept {
        if (this != &other) {
            vault_detail::SecureZeroWStr(password);
            id = std::move(other.id);
            host = std::move(other.host);
            username = std::move(other.username);
            password = other.password;
            vault_detail::SecureZeroWStr(other.password);
            used = other.used;
            httpClearOnly = other.httpClearOnly;
        }
        return *this;
    }

    ~PasswordEntry() noexcept {
        vault_detail::SecureZeroWStr(password);
    }

    PasswordMeta toMeta() const {
        return PasswordMeta{id, host, username, used, httpClearOnly};
    }

    Json toMetaJson() const {
        return toMeta().toJson();
    }
};

struct CsvImportResult {
    int kept = 0;
    int skipped = 0;
};

// ------------------------------------------------------------------ Hardened DPAPI Password Vault
class PasswordVault {
public:
    PasswordVault() = default;
    ~PasswordVault() noexcept { clearAllSensitive(); }

    PasswordVault(const PasswordVault&) = delete;
    PasswordVault& operator=(const PasswordVault&) = delete;

    // Optional DPAPI entropy (must match between save and load).
    void setEntropy(std::string_view entropy) {
        std::unique_lock lock(mtx_);
        vault_detail::SecureZeroStr(entropy_);
        entropy_.assign(entropy);
    }

    void clearEntropy() noexcept {
        std::unique_lock lock(mtx_);
        vault_detail::SecureZeroStr(entropy_);
    }

    void clear() noexcept {
        std::unique_lock lock(mtx_);
        for (auto& e : entries_) vault_detail::SecureZeroWStr(e.password);
        entries_.clear();
    }

    size_t count() const {
        std::shared_lock lock(mtx_);
        return entries_.size();
    }

    // Exact code-unit comparison (never Unicode-normalized, matching Vault.swift same()).
    static bool isSamePassword(std::wstring_view a, std::wstring_view b) noexcept {
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin());
    }

    static std::wstring registrableDomain(std::wstring_view host) {
        return vault_detail::RegistrableDomain(host);
    }

    static std::wstring normalizeHost(std::wstring_view urlOrHost, bool* outIsHttpScheme = nullptr) {
        return vault_detail::NormalizeHostStrict(urlOrHost, outIsHttpScheme);
    }

    // ---- Windows Hello probe & OS-verified prompt ----
    static bool isHelloAvailable() {
        BOOL avail = FALSE;
        HRESULT hr = WebAuthNIsUserVerifyingPlatformAuthenticatorAvailable(&avail);
        return SUCCEEDED(hr) && avail != FALSE;
    }

    // Genuine OS-brokered verification via IUserConsentVerifierInterop::RequestVerificationForWindowAsync.
    // Guards against re-entrant prompts and handles STA/MTA safely via CoWaitForMultipleHandles.
    static HelloStatus verifyUserWithHello(HWND hwnd, std::wstring_view reason) {
        static std::atomic<bool> s_busy{false};
        bool expected = false;
        if (!s_busy.compare_exchange_strong(expected, true)) {
            return HelloStatus::Cancelled;
        }
        struct ResetBusy {
            std::atomic<bool>& flag;
            ~ResetBusy() noexcept { flag.store(false); }
        } reset{s_busy};

        using namespace ABI::Windows::Foundation;
        using namespace ABI::Windows::Security::Credentials::UI;
        using Microsoft::WRL::ComPtr;
        using ResultOp = IAsyncOperation<UserConsentVerificationResult>;
        using ResultHandler = IAsyncOperationCompletedHandler<UserConsentVerificationResult>;

        HRESULT initHr = RoInitialize(RO_INIT_SINGLETHREADED);
        const bool shouldUninit = SUCCEEDED(initHr);
        if (FAILED(initHr) && initHr != RPC_E_CHANGED_MODE) {
            return HelloStatus::Unavailable;
        }
        struct UninitGuard {
            bool active;
            ~UninitGuard() noexcept { if (active) RoUninitialize(); }
        } uninit{shouldUninit};

        HSTRING classId = nullptr;
        HSTRING_HEADER classHdr{};
        const wchar_t* kClassName = L"Windows.Security.Credentials.UI.UserConsentVerifier";
        if (FAILED(WindowsCreateStringReference(kClassName, static_cast<UINT32>(wcslen(kClassName)), &classHdr, &classId))) {
            return HelloStatus::Error;
        }

        ComPtr<IUserConsentVerifierInterop> interop;
        HRESULT hr = RoGetActivationFactory(classId, IID_PPV_ARGS(&interop));
        if (FAILED(hr) || !interop) {
            return HelloStatus::Unavailable;
        }

        HSTRING msgStr = nullptr;
        std::wstring msgOwned(reason.empty() ? L"Verify your identity to access saved passwords." : reason);
        if (FAILED(WindowsCreateString(msgOwned.c_str(), static_cast<UINT32>(msgOwned.size()), &msgStr))) {
            return HelloStatus::Error;
        }
        struct MsgGuard {
            HSTRING s;
            ~MsgGuard() noexcept { if (s) WindowsDeleteString(s); }
        } msgGuard{msgStr};

        ComPtr<ResultOp> op;
        hr = interop->RequestVerificationForWindowAsync(hwnd, msgStr, IID_PPV_ARGS(&op));
        if (FAILED(hr) || !op) {
            return HelloStatus::Unavailable;
        }

        HANDLE doneEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!doneEvent) return HelloStatus::Error;
        struct HandleGuard {
            HANDLE h;
            ~HandleGuard() noexcept { if (h) CloseHandle(h); }
        };

        struct CompletionHandler final : Microsoft::WRL::RuntimeClass<
            Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
            ResultHandler,
            Microsoft::WRL::FtmBase> {
            explicit CompletionHandler(HANDLE ev) : ev_{ev} {}
            HRESULT STDMETHODCALLTYPE Invoke(ResultOp*, AsyncStatus) override {
                SetEvent(ev_.h);
                return S_OK;
            }
        private:
            HandleGuard ev_; // A late completion can outlive the synchronous wait.
        };

        auto handler = Microsoft::WRL::Make<CompletionHandler>(doneEvent);
        if (!handler) { CloseHandle(doneEvent); return HelloStatus::Error; }
        hr = op->put_Completed(handler.Get());
        if (FAILED(hr)) return HelloStatus::Error;

        DWORD waitIdx = 0;
        hr = CoWaitForMultipleHandles(0, 120000, 1, &doneEvent, &waitIdx);
        if (FAILED(hr)) return HelloStatus::Error;

        UserConsentVerificationResult result = UserConsentVerificationResult_Canceled;
        hr = op->GetResults(&result);
        if (FAILED(hr)) return HelloStatus::Error;

        switch (result) {
        case UserConsentVerificationResult_Verified:
            return HelloStatus::Verified;
        case UserConsentVerificationResult_Canceled:
            return HelloStatus::Cancelled;
        case UserConsentVerificationResult_DeviceNotPresent:
        case UserConsentVerificationResult_NotConfiguredForUser:
        case UserConsentVerificationResult_DisabledByPolicy:
            return HelloStatus::Unavailable;
        default:
            return HelloStatus::Error;
        }
    }

    // ---- Hardened DPAPI blob helpers (with optional entropy & SecureZeroMemory) ----
    static bool protectBlob(const std::string& plain, std::string& outCipher, std::string_view entropy = {}) {
        outCipher.clear();
        DATA_BLOB in{};
        in.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(plain.data()));
        in.cbData = static_cast<DWORD>(plain.size());
        DATA_BLOB ent{};
        DATA_BLOB* pEnt = nullptr;
        if (!entropy.empty()) {
            ent.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(entropy.data()));
            ent.cbData = static_cast<DWORD>(entropy.size());
            pEnt = &ent;
        }
        DATA_BLOB out{};
        if (!CryptProtectData(&in, L"Search Browser Vault", pEnt, nullptr, nullptr,
                              CRYPTPROTECT_UI_FORBIDDEN, &out)) {
            return false;
        }
        outCipher.assign(reinterpret_cast<const char*>(out.pbData), out.cbData);
        SecureZeroMemory(out.pbData, out.cbData);
        LocalFree(out.pbData);
        return true;
    }

    static bool unprotectBlob(const std::string& cipher, std::string& outPlain, std::string_view entropy = {}) {
        vault_detail::SecureZeroStr(outPlain);
        if (cipher.empty()) return false;
        DATA_BLOB in{};
        in.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(cipher.data()));
        in.cbData = static_cast<DWORD>(cipher.size());
        DATA_BLOB ent{};
        DATA_BLOB* pEnt = nullptr;
        if (!entropy.empty()) {
            ent.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(entropy.data()));
            ent.cbData = static_cast<DWORD>(entropy.size());
            pEnt = &ent;
        }
        DATA_BLOB out{};
        if (!CryptUnprotectData(&in, nullptr, pEnt, nullptr, nullptr,
                                CRYPTPROTECT_UI_FORBIDDEN, &out)) {
            return false;
        }
        outPlain.assign(reinterpret_cast<const char*>(out.pbData), out.cbData);
        SecureZeroMemory(out.pbData, out.cbData);
        LocalFree(out.pbData);
        return true;
    }

    // ---- Vault persistence (atomic write, full plaintext zeroing on all paths) ----
    bool load(const std::filesystem::path& file) {
        std::string cipher;
        if (!ReadFileAll(file, cipher) || cipher.empty()) return false;

        std::string entropyCopy;
        {
            std::shared_lock lock(mtx_);
            entropyCopy = entropy_;
        }
        vault_detail::ScopedZeroStr entGuard{entropyCopy};

        std::string plain;
        vault_detail::ScopedZeroStr plainGuard{plain};
        if (!unprotectBlob(cipher, plain, entropyCopy)) return false;

        Json j;
        if (!Json::parse(plain, j) || j.type != Json::Arr) return false;

        std::vector<PasswordEntry> loaded;
        loaded.reserve(j.arr.size());
        for (const auto& x : j.arr) {
            if (x.type != Json::Obj) continue;
            std::wstring host = vault_detail::NormalizeHostStrict(x.getWStr("host"));
            std::wstring pass = x.getWStr("password");
            if (host.empty() || pass.empty()) {
                vault_detail::SecureZeroWStr(pass);
                continue;
            }
            PasswordEntry entry(
                x.getWStr("id", vault_detail::NewGuidString()),
                std::move(host),
                x.getWStr("username"),
                std::move(pass),
                static_cast<int64_t>(x.getNum("used", 0)),
                x.getBool("httpClearOnly", false) // Legacy entries default to HTTPS-only!
            );
            loaded.push_back(std::move(entry));
        }

        // Wipe password strings cached inside parsed Json DOM
        for (auto& x : j.arr) {
            if (auto it = x.obj.find("password"); it != x.obj.end()) {
                vault_detail::SecureZeroStr(it->second.str);
            }
        }

        std::unique_lock lock(mtx_);
        for (auto& e : entries_) vault_detail::SecureZeroWStr(e.password);
        entries_ = std::move(loaded);
        return true;
    }

    bool save(const std::filesystem::path& file) const {
        Json arr = Json::makeArr();
        std::string entropyCopy;
        {
            std::shared_lock lock(mtx_);
            entropyCopy = entropy_;
            arr.arr.reserve(entries_.size());
            for (const auto& e : entries_) {
                Json j = Json::makeObj();
                j.obj["id"] = Json::makeWStr(e.id);
                j.obj["host"] = Json::makeWStr(e.host);
                j.obj["username"] = Json::makeWStr(e.username);
                j.obj["password"] = Json::makeWStr(e.password);
                j.obj["used"] = Json::makeNum(static_cast<double>(e.used));
                j.obj["httpClearOnly"] = Json::makeBool(e.httpClearOnly);
                arr.arr.push_back(std::move(j));
            }
        }
        vault_detail::ScopedZeroStr entGuard{entropyCopy};

        std::string plain = arr.dump();
        vault_detail::ScopedZeroStr plainGuard{plain};
        for (auto& x : arr.arr) {
            if (auto it = x.obj.find("password"); it != x.obj.end()) {
                vault_detail::SecureZeroStr(it->second.str);
            }
        }

        std::string cipher;
        if (!protectBlob(plain, cipher, entropyCopy)) return false;
        return WriteFileAtomic(file, cipher);
    }

    // ---- CRUD ----
    bool upsert(std::wstring_view hostOrUrl, std::wstring_view user, std::wstring_view pass,
                bool httpClearOnly = false) {
        bool urlIsHttp = false;
        std::wstring h = vault_detail::NormalizeHostStrict(hostOrUrl, &urlIsHttp);
        if (h.empty() || pass.empty()) return false;
        bool clear = httpClearOnly || urlIsHttp;

        std::unique_lock lock(mtx_);
        for (auto& e : entries_) {
            if (e.host == h && e.username == user) {
                vault_detail::SecureZeroWStr(e.password);
                e.password.assign(pass);
                e.used = vault_detail::NowEpoch();
                e.httpClearOnly = clear;
                return true;
            }
        }
        entries_.emplace_back(vault_detail::NewGuidString(), std::move(h), std::wstring(user),
                              std::wstring(pass), vault_detail::NowEpoch(), clear);
        return true;
    }

    bool remove(std::wstring_view id) {
        std::unique_lock lock(mtx_);
        bool removed = false;
        for (auto it = entries_.begin(); it != entries_.end();) {
            if (it->id == id) {
                vault_detail::SecureZeroWStr(it->password);
                it = entries_.erase(it);
                removed = true;
            } else {
                ++it;
            }
        }
        return removed;
    }

    void touch(std::wstring_view id) {
        std::unique_lock lock(mtx_);
        for (auto& e : entries_) {
            if (e.id == id) { e.used = vault_detail::NowEpoch(); return; }
        }
    }

    // ---- Secret-free UI listings (PasswordMeta only!) ----
    std::vector<PasswordMeta> listMeta() const {
        std::shared_lock lock(mtx_);
        std::vector<PasswordMeta> out;
        out.reserve(entries_.size());
        for (const auto& e : entries_) out.push_back(e.toMeta());
        std::sort(out.begin(), out.end(), [](const PasswordMeta& a, const PasswordMeta& b) {
            if (a.used != b.used) return a.used > b.used;
            if (a.host != b.host) return a.host < b.host;
            return a.username < b.username;
        });
        return out;
    }

    Json toMetaJson() const {
        auto meta = listMeta();
        Json arr = Json::makeArr();
        arr.arr.reserve(meta.size());
        for (const auto& m : meta) arr.arr.push_back(m.toJson());
        return arr;
    }

    // Exact host + registrable-domain match returning metadata ONLY (never plaintext passwords).
    // Strictly enforces the Vault.swift `clear` rule:
    //   - On plain http:// URLs, ONLY entries with httpClearOnly == true are returned!
    //   - Exact host matches come first (newest used first), then registrable-domain siblings.
    std::vector<PasswordMeta> matchingHost(std::wstring_view urlOrHost, bool wide = true) const {
        bool isHttpPage = false;
        std::wstring host = vault_detail::NormalizeHostStrict(urlOrHost, &isHttpPage);
        if (host.empty()) return {};
        std::wstring targetReg = vault_detail::RegistrableDomain(host);

        std::vector<PasswordMeta> exact;
        std::vector<PasswordMeta> wider;
        {
            std::shared_lock lock(mtx_);
            for (const auto& e : entries_) {
                // Never leak an HTTPS-saved (or legacy unknown) credential to a plain HTTP page!
                if (isHttpPage && !e.httpClearOnly) continue;
                if (e.host == host) {
                    exact.push_back(e.toMeta());
                } else if (wide && !targetReg.empty() && targetReg.find(L'.') != std::wstring::npos &&
                           vault_detail::RegistrableDomain(e.host) == targetReg) {
                    wider.push_back(e.toMeta());
                }
            }
        }
        auto newest = [](const PasswordMeta& a, const PasswordMeta& b) {
            return a.used > b.used;
        };
        std::sort(exact.begin(), exact.end(), newest);
        std::sort(wider.begin(), wider.end(), newest);
        exact.insert(exact.end(), wider.begin(), wider.end());
        return exact;
    }

    // Returns a zero-on-destroy copy of one entry (call only AFTER Windows Hello verification in UI!).
    std::optional<PasswordEntry> findEntryCopy(std::wstring_view id) const {
        std::shared_lock lock(mtx_);
        for (const auto& e : entries_) {
            if (e.id == id) return e;
        }
        return std::nullopt;
    }

    // Enforces BOTH host/registrable-domain match AND HTTPS->HTTP downgrade protection before autofill.
    std::optional<PasswordEntry> getEntryForFill(std::wstring_view id, std::wstring_view pageUrl,
                                                 bool wide = true) const {
        bool isHttpPage = false;
        std::wstring pageHost = vault_detail::NormalizeHostStrict(pageUrl, &isHttpPage);
        if (pageHost.empty()) return std::nullopt;
        std::wstring pageReg = vault_detail::RegistrableDomain(pageHost);

        std::shared_lock lock(mtx_);
        for (const auto& e : entries_) {
            if (e.id != id) continue;
            if (isHttpPage && !e.httpClearOnly) return std::nullopt;
            if (e.host == pageHost) return e;
            if (wide && pageReg.find(L'.') != std::wstring::npos &&
                vault_detail::RegistrableDomain(e.host) == pageReg) {
                return e;
            }
            return std::nullopt;
        }
        return std::nullopt;
    }

    // ---- CSPRNG password generator (BCryptGenRandom, unbiased rejection sampling + Fisher-Yates) ----
    static std::wstring generatePassword(const PasswordGenOptions& opts = {}) {
        const size_t len = std::clamp<size_t>(opts.length, 8, 128);
        constexpr std::wstring_view kUpperAll = L"ABCDEFGHIJKLMNOPQRSTUVWXYZ";
        constexpr std::wstring_view kUpperClean = L"ABCDEFGHJKLMNPQRSTUVWXYZ";
        constexpr std::wstring_view kLowerAll = L"abcdefghijklmnopqrstuvwxyz";
        constexpr std::wstring_view kLowerClean = L"abcdefghijkmnopqrstuvwxyz";
        constexpr std::wstring_view kDigitsAll = L"0123456789";
        constexpr std::wstring_view kDigitsClean = L"23456789";

        std::vector<std::wstring> pools;
        if (opts.uppercase) pools.emplace_back(opts.avoidAmbiguous ? kUpperClean : kUpperAll);
        if (opts.lowercase) pools.emplace_back(opts.avoidAmbiguous ? kLowerClean : kLowerAll);
        if (opts.digits)    pools.emplace_back(opts.avoidAmbiguous ? kDigitsClean : kDigitsAll);
        if (opts.symbols && !opts.customSymbols.empty()) pools.emplace_back(opts.customSymbols);
        if (pools.empty()) pools.emplace_back(kLowerAll);

        std::wstring combined;
        for (const auto& p : pools) combined += p;

        std::wstring out;
        out.reserve(len);

        // Guarantee at least one character from each enabled class
        for (const auto& p : pools) {
            if (out.size() >= len) break;
            uint32_t idx = 0;
            if (!vault_detail::CryptRandomBounded(static_cast<uint32_t>(p.size()), idx)) {
                vault_detail::SecureZeroWStr(out);
                return {};
            }
            out.push_back(p[idx]);
        }
        while (out.size() < len) {
            uint32_t idx = 0;
            if (!vault_detail::CryptRandomBounded(static_cast<uint32_t>(combined.size()), idx)) {
                vault_detail::SecureZeroWStr(out);
                return {};
            }
            out.push_back(combined[idx]);
        }

        // Fisher-Yates shuffle
        for (size_t i = out.size() - 1; i > 0; --i) {
            uint32_t j = 0;
            if (!vault_detail::CryptRandomBounded(static_cast<uint32_t>(i + 1), j)) {
                vault_detail::SecureZeroWStr(out);
                return {};
            }
            std::swap(out[i], out[j]);
        }
        return out;
    }

    // ---- Safe CSV import/export (Chrome / Edge / Brave / Firefox) ----
    CsvImportResult importCsv(std::string_view csv) {
        // Strip UTF-8 BOM if present (common in Chrome/Excel/Firefox exports)
        if (csv.size() >= 3 &&
            static_cast<unsigned char>(csv[0]) == 0xEF &&
            static_cast<unsigned char>(csv[1]) == 0xBB &&
            static_cast<unsigned char>(csv[2]) == 0xBF) {
            csv.remove_prefix(3);
        }
        CsvImportResult res{};
        auto rows = vault_detail::ParseCsvRows(csv);
        struct RowWiper {
            std::vector<std::vector<std::string>>& r;
            ~RowWiper() noexcept { vault_detail::WipeCsvRows(r); }
        } wiper{rows};

        if (rows.empty()) return res;
        auto& header = rows.front();
        int urlCol = -1, userCol = -1, passCol = -1;
        for (size_t i = 0; i < header.size(); ++i) {
            std::string low = header[i];
            for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (low == "url" || low == "login_uri" || low == "website" || low == "site" || low == "origin")
                urlCol = static_cast<int>(i);
            else if (low == "username" || low == "login_username" || low == "user" || low == "email")
                userCol = static_cast<int>(i);
            else if (low == "password" || low == "login_password")
                passCol = static_cast<int>(i);
        }
        if (urlCol < 0 || userCol < 0 || passCol < 0) {
            res.skipped = static_cast<int>(rows.size() - 1);
            return res;
        }
        const int needed = (std::max)({urlCol, userCol, passCol});
        for (size_t i = 1; i < rows.size(); ++i) {
            const auto& row = rows[i];
            if (static_cast<int>(row.size()) <= needed) { ++res.skipped; continue; }
            std::wstring rawUrl = Utf8ToWide(row[static_cast<size_t>(urlCol)]);
            std::wstring user = Utf8ToWide(row[static_cast<size_t>(userCol)]);
            std::wstring pass = Utf8ToWide(row[static_cast<size_t>(passCol)]);
            vault_detail::ScopedZeroWStr passGuard{pass};

            bool isHttp = false;
            std::wstring host = vault_detail::NormalizeHostStrict(rawUrl, &isHttp);
            if (host.empty() || pass.empty()) { ++res.skipped; continue; }
            if (upsert(host, user, pass, isHttp)) ++res.kept;
            else ++res.skipped;
        }
        return res;
    }

    // Exports RFC 4180 CSV compatible with Chrome/Edge/Brave/Firefox password importers.
    // Preserves literal password characters (no formula prefixing, which would corrupt real passwords).
    std::string exportCsv() const {
        std::string out = "name,url,username,password,note\r\n";
        std::shared_lock lock(mtx_);
        for (const auto& e : entries_) {
            std::string hostUtf8 = WideToUtf8(e.host);
            std::string urlUtf8 = (e.httpClearOnly ? "http://" : "https://") + hostUtf8;
            std::string userUtf8 = WideToUtf8(e.username);
            std::string passUtf8 = WideToUtf8(e.password);
            vault_detail::ScopedZeroStr pGuard{passUtf8};
            out += vault_detail::CsvEscape(hostUtf8);
            out.push_back(',');
            out += vault_detail::CsvEscape(urlUtf8);
            out.push_back(',');
            out += vault_detail::CsvEscape(userUtf8);
            out.push_back(',');
            out += vault_detail::CsvEscape(passUtf8);
            out += ",\r\n";
        }
        return out;
    }

    // ---- Never-save domain list (passwords.never) ----
    bool loadNeverList(const std::filesystem::path& file) {
        std::string txt;
        if (!ReadFileAll(file, txt)) return false;
        std::set<std::wstring> loaded;
        // Support JSON array or newline-delimited host text
        std::string_view sv(txt);
        while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
        if (!sv.empty() && sv.front() == '[') {
            Json j;
            if (!Json::parse(sv, j) || j.type != Json::Arr) return false;
            for (const auto& item : j.arr) {
                if (item.type == Json::Str) {
                    std::wstring h = vault_detail::NormalizeHostStrict(Utf8ToWide(item.str));
                    if (!h.empty()) loaded.insert(std::move(h));
                }
            }
        } else {
            size_t pos = 0;
            while (pos < sv.size()) {
                size_t nl = sv.find('\n', pos);
                auto line = sv.substr(pos, nl == std::string_view::npos ? sv.size() - pos : nl - pos);
                pos = nl == std::string_view::npos ? sv.size() : nl + 1;
                std::wstring h = vault_detail::NormalizeHostStrict(Utf8ToWide(line));
                if (!h.empty()) loaded.insert(std::move(h));
            }
        }
        std::unique_lock lock(mtx_);
        neverHosts_ = std::move(loaded);
        return true;
    }

    bool saveNeverList(const std::filesystem::path& file) const {
        std::string out;
        {
            std::shared_lock lock(mtx_);
            for (const auto& h : neverHosts_) {
                out += WideToUtf8(h);
                out += "\n";
            }
        }
        return WriteFileAtomic(file, out);
    }

    void addNeverHost(std::wstring_view urlOrHost) {
        std::wstring h = vault_detail::NormalizeHostStrict(urlOrHost);
        if (h.empty()) return;
        std::unique_lock lock(mtx_);
        neverHosts_.insert(std::move(h));
    }

    bool removeNeverHost(std::wstring_view urlOrHost) {
        std::wstring h = vault_detail::NormalizeHostStrict(urlOrHost);
        if (h.empty()) return false;
        std::unique_lock lock(mtx_);
        return neverHosts_.erase(h) > 0;
    }

    bool isNeverHost(std::wstring_view urlOrHost) const {
        std::wstring h = vault_detail::NormalizeHostStrict(urlOrHost);
        if (h.empty()) return false;
        std::wstring reg = vault_detail::RegistrableDomain(h);
        std::shared_lock lock(mtx_);
        return neverHosts_.contains(h) || (!reg.empty() && neverHosts_.contains(reg));
    }

    std::vector<std::wstring> listNeverHosts() const {
        std::shared_lock lock(mtx_);
        return std::vector<std::wstring>(neverHosts_.begin(), neverHosts_.end());
    }

    void clearNeverList() {
        std::unique_lock lock(mtx_);
        neverHosts_.clear();
    }

private:
    mutable std::shared_mutex mtx_;
    std::vector<PasswordEntry> entries_;
    std::set<std::wstring> neverHosts_;
    std::string entropy_;

    void clearAllSensitive() noexcept {
        for (auto& e : entries_) vault_detail::SecureZeroWStr(e.password);
        entries_.clear();
        vault_detail::SecureZeroStr(entropy_);
    }
};

#if defined(SEARCH_VAULT_REPLACE_LEGACY)
using VaultEntry = PasswordEntry;
using VaultStore = PasswordVault;
#endif

} // namespace search
