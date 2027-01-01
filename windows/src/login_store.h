#pragma once
#include "search_permissions.h"
#include "search_vault.h"

// Explicitly added or imported logins only. No connection to page scripts,
// WebView2's password database, the legacy vault, or the Windows credential store.
namespace search::logins {
struct Login {
    std::wstring origin, user;
    std::string sealed;
};

class Store {
    static constexpr size_t maxLogins = 5000;
    static constexpr size_t maxFile = 32 * 1024 * 1024;
    std::string scope_;
    std::vector<Login> logins_;

    static bool validField(std::wstring_view field, size_t limit) {
        return field.size() <= limit && std::none_of(field.begin(),field.end(),[](wchar_t c){
            return c < 32 || (c >= 0x202a && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069);
        });
    }
    std::string binding(const Login& entry) const {
        return scope_ + "/" + WideToUtf8(entry.origin) + "/" + WideToUtf8(entry.user);
    }
    static void pack(std::string& out, const std::string& value) {
        auto n = (uint32_t)value.size();
        out.append(reinterpret_cast<const char*>(&n), sizeof(n));
        out.append(value);
    }
    static bool unpack(std::string_view& bytes, std::string& field) {
        uint32_t n = 0;
        if (bytes.size()<sizeof(n)) return false;
        memcpy(&n,bytes.data(),sizeof(n));
        bytes.remove_prefix(sizeof(n));
        if (n>bytes.size()) return false;
        field.assign(bytes.substr(0,n));
        bytes.remove_prefix(n);
        return true;
    }
public:
    explicit Store(std::wstring_view profile) : scope_("SAPPION/logins/v1/"+WideToUtf8(profile)) {}
    const std::vector<Login>& entries() const { return logins_; }
    bool read(const std::filesystem::path& file) {
        std::error_code ec;
        if (!std::filesystem::exists(file,ec)) {
            if (ec) return false;
            logins_.clear();
            return true;
        }
        std::string data, plain;
        vault_detail::ScopedZeroStr guard{plain};
        if (!ReadFileAll(file,data,maxFile) || !PasswordVault::unprotectBlob(data,plain,scope_) ||
            !plain.starts_with("SLG1")) return false;
        std::string_view bytes(plain);
        bytes.remove_prefix(4);
        std::vector<Login> loaded;
        while (!bytes.empty()) {
            std::string origin,user;
            Login e;
            if (loaded.size()>=maxLogins || !unpack(bytes,origin) || !unpack(bytes,user) ||
                !unpack(bytes,e.sealed) || e.sealed.empty()) return false;
            e.origin=Utf8ToWide(origin);
            e.user=Utf8ToWide(user);
            if (e.origin.empty() || perm_detail::NormalizeOrigin(e.origin)!=e.origin ||
                !validField(e.user,512) || WideToUtf8(e.user)!=user) return false;
            loaded.push_back(std::move(e));
        }
        logins_=std::move(loaded);
        return true;
    }
    bool save(const std::filesystem::path& file) const {
        std::string plain="SLG1", cipher;
        vault_detail::ScopedZeroStr guard{plain};
        for (const auto& e : logins_) {
            pack(plain,WideToUtf8(e.origin)); pack(plain,WideToUtf8(e.user)); pack(plain,e.sealed);
            if (plain.size()>maxFile) return false;
        }
        return PasswordVault::protectBlob(plain,cipher,scope_) && cipher.size()<=maxFile && WriteFileAtomic(file,cipher);
    }
    bool reveal(size_t i, std::wstring& password) const {
        vault_detail::SecureZeroWStr(password);
        if (i>=logins_.size()) return false;
        std::string plain;
        vault_detail::ScopedZeroStr guard{plain};
        if (!PasswordVault::unprotectBlob(logins_[i].sealed,plain,binding(logins_[i]))) return false;
        password=Utf8ToWide(plain);
        return !password.empty();
    }
    bool put(int index, std::wstring_view site, std::wstring_view user, std::wstring_view pass) {
        if (index < -1 || (index>=0 && (size_t)index>=logins_.size()) ||
            (index<0 && logins_.size()>=maxLogins)) return false;
        auto origin=perm_detail::NormalizeOrigin(site,true);
        if (origin.empty() || pass.empty() || !validField(user,512) ||
            pass.size()>2048 || pass.find_first_of(L"\r\n\0",0,3)!=pass.npos ||
            (!user.empty() && WideToUtf8(user).empty())) return false;
        for (size_t n=0;n<logins_.size();++n)
            if ((int)n!=index && logins_[n].origin==origin && logins_[n].user==user) return false;
        Login e{origin,std::wstring(user),{}};
        auto plain=WideToUtf8(pass);
        vault_detail::ScopedZeroStr guard{plain};
        if (plain.empty() || !PasswordVault::protectBlob(plain,e.sealed,binding(e))) return false;
        if (index<0) logins_.push_back(std::move(e));
        else logins_[index]=std::move(e);
        return true;
    }
    bool remove(size_t i) {
        if(i>=logins_.size()) return false;
        logins_.erase(logins_.begin()+i);
        return true;
    }
    void clear() { logins_.clear(); }

    // Parse bounded UTF-8 CSV into a candidate store. An invalid document
    // leaves the current file and all existing records untouched.
    bool importCsv(std::string_view csv, CsvImportResult& result) {
        result={};
        if(csv.size()>2*1024*1024 || csv.find('\0')!=csv.npos) return false;
        if(csv.starts_with("\xef\xbb\xbf")) csv.remove_prefix(3);
        if(csv.empty() || !MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,csv.data(),(int)csv.size(),nullptr,0)) return false;
        Store next=*this;
        int url=-1,user=-1,pass=-1,width=0;
        size_t pos=0, rows=0;
        while(pos<csv.size()) {
            if (++rows>10001) return false;
            std::vector<std::string> fields;
            fields.reserve(32);
            struct Wipe {
                std::vector<std::string>& row;
                ~Wipe(){ for(auto& f:row) vault_detail::SecureZeroStr(f); }
            } wipe{fields};
            for (;;) {
                if(fields.size()>=32) return false;
                auto& field=fields.emplace_back();
                const bool quoted=pos<csv.size() && csv[pos]=='"';
                const size_t start=pos+(quoted?1:0);
                pos=start;
                bool closed=!quoted;
                while(pos<csv.size()) {
                    const char c=csv[pos];
                    if(!quoted && (c==','||c=='\r'||c=='\n')) break;
                    if(c=='"') {
                        if(!quoted) return false;
                        if(pos+1==csv.size() || csv[pos+1]!='"'){closed=true;break;}
                        ++pos;
                    }
                    ++pos;
                    if(pos-start>32768) return false;
                }
                if(!closed) return false;
                field.reserve(pos-start);
                for(size_t i=start;i<pos;++i) {
                    if(csv[i]=='"') ++i;
                    field.push_back(csv[i]);
                }
                if(quoted) ++pos;
                if(pos==csv.size()) break;
                char delim=csv[pos++];
                if(delim==',') continue;
                if(delim!='\r' && delim!='\n') return false;
                if(delim=='\r' && pos<csv.size() && csv[pos]=='\n') ++pos;
                break;
            }
            if(fields.size()==1 && fields.front().empty()) continue;
            if(!width) {
                width=(int)fields.size();
                for(int n=0;n<width;++n){
                    auto key=ToLowerCopy(Utf8ToWide(fields[n]));
                    int* target = key==L"url" || key==L"website" || key==L"origin" || key==L"login_uri" ? &url :
                        key==L"username" || key==L"user" || key==L"login_username" ? &user :
                        key==L"password" || key==L"login_password" ? &pass : nullptr;
                    if (target) { if(*target!=-1) return false; *target=n; }
                }
                if(url<0 || user<0 || pass<0) return false;
                continue;
            }
            if((int)fields.size()!=width){ ++result.skipped; continue; }
            auto secret=Utf8ToWide(fields[pass]);
            vault_detail::ScopedZeroWStr guard{secret};
            if(next.put(-1,Utf8ToWide(fields[url]),Utf8ToWide(fields[user]),secret)) ++result.kept;
            else ++result.skipped;
        }
        if(!width) return false;
        *this=std::move(next);
        return true;
    }

    // Emit one row at a time. Do not normalize or prefix password characters.
    template<class Sink> bool exportCsv(Sink write) const {
        if (!write("name,url,username,password,note\r\n")) return false;
        for(size_t i=0;i<logins_.size();++i) {
            const auto& e=logins_[i];
            std::string password;
            vault_detail::ScopedZeroStr wipe{password};
            if (!PasswordVault::unprotectBlob(e.sealed,password,binding(e))) return false;
            const auto url=WideToUtf8(e.origin);
            auto prefix=vault_detail::CsvEscape(url.substr(url.find("://")+3))+","+
                vault_detail::CsvEscape(url)+","+vault_detail::CsvEscape(WideToUtf8(e.user))+",\"";
            if(!write(prefix)) return false;
            size_t start=0;
            for(size_t k=0;k<password.size();++k) if(password[k]=='"'){
                if(!write(std::string_view(password).substr(start,k-start))||!write("\"\"")) return false;
                start=k+1;
            }
            if (!write(std::string_view(password).substr(start)) || !write("\",\r\n")) return false;
        }
        return true;
    }
};
} // namespace search::logins
