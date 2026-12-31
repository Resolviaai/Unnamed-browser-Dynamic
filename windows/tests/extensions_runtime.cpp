// Real WebView2 API smoke test. No network navigation, site data or user extensions.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <wrl.h>
#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>
#include "../src/search_extensions.h"
#include <cstdio>
#include <fstream>
using namespace Microsoft::WRL;
namespace fs = std::filesystem;

static void require(bool value, int line, HRESULT hr = E_FAIL) {
    if (!value) {
        std::fprintf(stderr,"WebView2 smoke failed at line %d (0x%08lx)\n",line,hr);
        std::exit(1);
    }
}
#define OK(x) do { HRESULT result_ = (x); require(SUCCEEDED(result_),__LINE__,result_); } while(0)
#define EXPECT(x) require(!!(x),__LINE__)
struct Pending {
    HRESULT status = E_PENDING;
    void wait() {
        UINT_PTR deadline = SetTimer(nullptr,0,20000,nullptr);
        EXPECT(deadline);
        MSG msg{};
        while (status == E_PENDING) {
            EXPECT(GetMessageW(&msg,nullptr,0,0)>0);
            EXPECT(msg.message != WM_TIMER || msg.hwnd || msg.wParam != deadline);
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        KillTimer(nullptr,deadline);
        OK(status);
    }
};
struct View {
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2Profile> profile;
    ~View() { if (controller) controller->Close(); }
    void open(HWND hwnd, ICoreWebView2Environment10* env, PCWSTR name, BOOL priv) {
        ComPtr<ICoreWebView2ControllerOptions> opts;
        OK(env->CreateCoreWebView2ControllerOptions(&opts));
        OK(opts->put_ProfileName(name));
        OK(opts->put_IsInPrivateModeEnabled(priv));
        Pending done;
        OK(env->CreateCoreWebView2ControllerWithOptions(hwnd,opts.Get(),
            Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                [&](HRESULT hr, ICoreWebView2Controller* c){controller=c; done.status=hr; return S_OK;}).Get()));
        done.wait();
        EXPECT(controller);
        ComPtr<ICoreWebView2> web;
        ComPtr<ICoreWebView2_13> v13;
        OK(controller->get_CoreWebView2(&web));
        OK(web.As(&v13));
        OK(v13->get_Profile(&profile));
        BOOL actual = FALSE;
        OK(profile->get_IsInPrivateModeEnabled(&actual));
        EXPECT(actual == priv);
    }
    int state(const std::wstring& key) {
        ComPtr<ICoreWebView2Profile7> v7;
        OK(profile.As(&v7));
        ComPtr<ICoreWebView2BrowserExtensionList> items;
        Pending done;
        OK(v7->GetBrowserExtensions(Callback<ICoreWebView2ProfileGetBrowserExtensionsCompletedHandler>(
            [&](HRESULT hr, ICoreWebView2BrowserExtensionList* list){items=list; done.status=hr; return S_OK;}).Get()));
        done.wait();
        UINT count=0;
        OK(items->get_Count(&count));
        for(UINT i=0;i<count;i++){
            ComPtr<ICoreWebView2BrowserExtension> ext;
            OK(items->GetValueAtIndex(i,&ext));
            LPWSTR id=nullptr;
            OK(ext->get_Id(&id));
            if(search::wv2TakeCoMemString(id) != key) continue;
            BOOL enabled=FALSE;
            OK(ext->get_IsEnabled(&enabled));
            return !!enabled;
        }
        return -1;
    }
};
int wmain(int argc,wchar_t** argv) {
    EXPECT(argc==2);
    fs::path root=fs::absolute(argv[1]);
    EXPECT(fs::create_directory(root));
    const auto folder=root/L"fixture";
    EXPECT(fs::create_directory(folder));
    std::ofstream(folder/L"manifest.json") << R"({"manifest_version":3,"name":"Dynamic offline smoke","version":"1.0","permissions":["storage"]})";
    search::ExtensionMeta meta;
    std::wstring error,grants;
    EXPECT(search::isLocalManifest(folder/L"manifest.json"));
    EXPECT(search::validateManifest(folder,meta,error) && search::reviewableExtension(meta,grants));
    OK(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED));
    HWND hwnd=CreateWindowW(L"STATIC",L"Dynamic test",WS_POPUP,0,0,600,400,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    EXPECT(hwnd);
    {
        auto options=Make<CoreWebView2EnvironmentOptions>();
        OK(search::enableExtensionsOnEnvOptions(options.Get()));
        Pending ready;
        ComPtr<ICoreWebView2Environment> env;
        OK(CreateCoreWebView2EnvironmentWithOptions(nullptr,(root/L"isolated").c_str(),options.Get(),
            Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
                [&](HRESULT hr,ICoreWebView2Environment* e){env=e;ready.status=hr;return S_OK;}).Get()));
        ready.wait();
        ComPtr<ICoreWebView2Environment10> env10;
        OK(env.As(&env10));
        View normal,settings,priv;
        normal.open(hwnd,env10.Get(),L"Default",FALSE);
        Pending installed;
        std::wstring key;
        OK(search::addExtensionAsync(normal.profile.Get(),folder,[&](HRESULT hr,std::wstring id,std::wstring){
            key=id;installed.status=hr;
        }));
        installed.wait();
        EXPECT(!key.empty() && normal.state(key)==1);
        settings.open(hwnd,env10.Get(),L"Search--WebUI",FALSE);
        priv.open(hwnd,env10.Get(),L"Search--Private",TRUE);
        EXPECT(settings.state(key)==-1);
        EXPECT(priv.state(key)!=1);
        for(bool enable : {false,true}) {
            Pending updated;
            OK(search::setExtensionEnabledAsync(normal.profile.Get(),key,enable,[&](HRESULT hr){updated.status=hr;}));
            updated.wait();
            EXPECT(normal.state(key)==static_cast<int>(enable));
        }
        Pending removed;
        OK(search::removeExtensionAsync(normal.profile.Get(),key,[&](HRESULT hr){removed.status=hr;}));
        removed.wait();
        EXPECT(normal.state(key)==-1);
    }
    DestroyWindow(hwnd);
    CoUninitialize();
    std::puts("PASS: opted-in MV3 install, isolated Settings/private profiles, disable, enable and remove");
}
