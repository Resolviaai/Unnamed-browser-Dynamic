#pragma once
#include "search_prefs.h"
#include <shlwapi.h>
#include <wincrypt.h>
#include <wincodec.h>
#include <wrl/client.h>

#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "crypt32.lib")

namespace search::home_image {
using Microsoft::WRL::ComPtr;
constexpr size_t maxBytes = 16 * 1024 * 1024;

// Read through a bounded stream. Never expose the name or the original
// bytes to the settings WebView, including embedded camera metadata.
inline ComPtr<IWICBitmapSource> load(IWICImagingFactory* factory, const std::filesystem::path& file, UINT limit) {
    std::string data;
    if (!factory || !limit || !ReadFileAll(file,data,maxBytes) || data.size()<8) return {};
    const auto* bytes = reinterpret_cast<const BYTE*>(data.data());
    const bool jpeg = bytes[0]==0xff && bytes[1]==0xd8 && bytes[2]==0xff;
    if (!jpeg && std::memcmp(bytes,"\x89PNG\r\n\x1a\n",8)) return {};
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(bytes,static_cast<UINT>(data.size())));
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    UINT w=0,h=0;
    if (!stream || FAILED(factory->CreateDecoder(jpeg ? GUID_ContainerFormatJpeg : GUID_ContainerFormatPng,
            &GUID_VendorMicrosoft,&decoder)) ||
        FAILED(decoder->Initialize(stream.Get(),WICDecodeMetadataCacheOnDemand)) ||
        FAILED(decoder->GetFrame(0,&frame)) || FAILED(frame->GetSize(&w,&h)) ||
        !w || !h || w>16384 || h>16384 || uint64_t(w)*h > 40'000'000) return {};
    ComPtr<IWICBitmapSource> source=frame;
    const UINT edge=(std::max)(w,h);
    if (edge>limit) {
        ComPtr<IWICBitmapScaler> scaler;
        if (FAILED(factory->CreateBitmapScaler(&scaler)) ||
            FAILED(scaler->Initialize(source.Get(),(std::max)(1u,w*limit/edge),
                (std::max)(1u,h*limit/edge),WICBitmapInterpolationModeFant))) return {};
        source=scaler;
    }
    if (jpeg) {
        ComPtr<IWICMetadataQueryReader> metadata;
        PROPVARIANT value{};
        if (SUCCEEDED(frame->GetMetadataQueryReader(&metadata)) &&
            SUCCEEDED(metadata->GetMetadataByName(L"/app1/ifd/{ushort=274}",&value)) &&
            value.vt==VT_UI2 && value.uiVal>=2 && value.uiVal<=8) {
            constexpr DWORD transforms[] = {0,0,8,2,16,9,1,11,3};
            auto transform=static_cast<WICBitmapTransformOptions>(transforms[value.uiVal]);
            ComPtr<IWICBitmapFlipRotator> rotate;
            if (FAILED(factory->CreateBitmapFlipRotator(&rotate)) ||
                FAILED(rotate->Initialize(source.Get(),transform))) return {};
            source=rotate;
        }
        PropVariantClear(&value);
    }
    return source;
}

inline bool encode(const std::filesystem::path& path, UINT limit, std::string& result) {
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))) return false;
    auto source=load(factory.Get(),path,limit);
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    UINT w=0,h=0;
    WICPixelFormatGUID format=GUID_WICPixelFormat24bppBGR;
    if (!source || FAILED(source->GetSize(&w,&h)) || FAILED(CreateStreamOnHGlobal(nullptr,TRUE,&stream)) ||
        FAILED(factory->CreateEncoder(GUID_ContainerFormatJpeg,&GUID_VendorMicrosoft,&encoder)) ||
        FAILED(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(&frame,nullptr)) || FAILED(frame->Initialize(nullptr)) ||
        FAILED(frame->SetSize(w,h)) || FAILED(frame->SetPixelFormat(&format)) ||
        FAILED(frame->WriteSource(source.Get(),nullptr)) || FAILED(frame->Commit()) || FAILED(encoder->Commit())) return false;
    STATSTG stat{};
    if (FAILED(stream->Stat(&stat,STATFLAG_NONAME)) || !stat.cbSize.QuadPart ||
        stat.cbSize.QuadPart>maxBytes || FAILED(stream->Seek({},STREAM_SEEK_SET,nullptr))) return false;
    result.resize(stat.cbSize.LowPart);
    ULONG got=0;
    return SUCCEEDED(stream->Read(result.data(),stat.cbSize.LowPart,&got)) && got==result.size();
}

inline std::string preview(const std::filesystem::path& path) {
    std::string bytes;
    if (!encode(path,480,bytes)) return {};
    DWORD chars=0;
    auto toBase64=[&](char* p) {
        return CryptBinaryToStringA(reinterpret_cast<const BYTE*>(bytes.data()),static_cast<DWORD>(bytes.size()),
            CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,p,&chars);
    };
    if (!toBase64(nullptr) || !chars) return {};
    std::string result(chars,'\0');
    if (!toBase64(result.data())) return {};
    result.resize(chars);
    return result;
}
} // namespace search::home_image
