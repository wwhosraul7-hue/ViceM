// WIC encoding runs only on the capture worker.
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include "shot.h"

namespace shot {
// The JPEG of `bgr` (w x h, 24-bit BGR rows) with WIC. On the encoding thread.
bool jpeg(const std::vector<uint8_t>& bgr, uint32_t w, uint32_t h, float quality, std::vector<uint8_t>& out, std::string& why) {
    struct Apartment {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ~Apartment() { if (SUCCEEDED(hr)) CoUninitialize(); }
    } co;
    if (FAILED(co.hr)) return why = "cannot initialize COM", false;
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> f;
    ComPtr<IStream> st;
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> bag;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f));
    const char* step = "CoCreateInstance (WIC)";
    if (SUCCEEDED(hr)) step = "CreateStreamOnHGlobal", hr = CreateStreamOnHGlobal(nullptr, TRUE, &st);
    if (SUCCEEDED(hr)) step = "CreateEncoder (JPEG)", hr = f->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &enc);
    if (SUCCEEDED(hr)) step = "IWICBitmapEncoder::Initialize", hr = enc->Initialize(st.Get(), WICBitmapEncoderNoCache);
    if (SUCCEEDED(hr)) step = "CreateNewFrame", hr = enc->CreateNewFrame(&frame, &bag);
    if (SUCCEEDED(hr)) {
        PROPBAG2 opt{};
        opt.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
        VARIANT v{};
        v.vt = VT_R4;
        v.fltVal = quality;
        bag->Write(1, &opt, &v);  // a quality it refuses leaves the encoder's own
        step = "IWICBitmapFrameEncode::Initialize", hr = frame->Initialize(bag.Get());
    }
    if (SUCCEEDED(hr)) step = "SetSize", hr = frame->SetSize(w, h);
    WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR;
    if (SUCCEEDED(hr)) step = "SetPixelFormat", hr = frame->SetPixelFormat(&pf);
    if (SUCCEEDED(hr) && pf != GUID_WICPixelFormat24bppBGR) step = "SetPixelFormat (not 24-bit BGR)", hr = E_FAIL;
    if (SUCCEEDED(hr))
        step = "WritePixels", hr = frame->WritePixels(h, w * 3, static_cast<UINT>(bgr.size()), const_cast<BYTE*>(bgr.data()));
    if (SUCCEEDED(hr)) step = "IWICBitmapFrameEncode::Commit", hr = frame->Commit();
    if (SUCCEEDED(hr)) step = "IWICBitmapEncoder::Commit", hr = enc->Commit();
    STATSTG stat{};
    if (SUCCEEDED(hr)) step = "IStream::Stat", hr = st->Stat(&stat, STATFLAG_NONAME);
    if (SUCCEEDED(hr)) {
        LARGE_INTEGER zero{};
        step = "IStream::Seek", hr = st->Seek(zero, STREAM_SEEK_SET, nullptr);
    }
    if (SUCCEEDED(hr)) {
        out.resize(static_cast<size_t>(stat.cbSize.QuadPart));
        ULONG got = 0;
        step = "IStream::Read", hr = st->Read(out.data(), static_cast<ULONG>(out.size()), &got);
        if (SUCCEEDED(hr) && (!got || got != out.size())) hr = E_FAIL;
    }

    if (FAILED(hr)) why = std::string(step) + " failed (" + std::to_string(hr) + ")";
    return SUCCEEDED(hr);
}
}  // namespace shot
