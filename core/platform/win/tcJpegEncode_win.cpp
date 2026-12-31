#include "impl/tcJpegEncode.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdint>
#include <limits>
#include <new>

namespace trussc::internal {
namespace {
using Microsoft::WRL::ComPtr;

struct ComApartment {
    const HRESULT status = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ComApartment() {
        if (status == S_OK || status == S_FALSE) CoUninitialize();
    }
};

bool encodeNative(const unsigned char* pixels, int width, int height, int channels,
                  int quality, std::vector<unsigned char>& output, bool& allocationFailed) noexcept {
    // WIC's stride and input buffer size are UINT, even on 64-bit Windows.
    const auto stride = uint64_t(width) * unsigned(channels);
    const auto byteCount = stride * unsigned(height);
    if (stride > (std::numeric_limits<UINT>::max)() ||
        byteCount > (std::numeric_limits<UINT>::max)()) return false;

    // Destroy every COM object before balancing this call's initialization.
    // RPC_E_CHANGED_MODE preserves a caller's existing (e.g. STA) apartment.
    ComApartment apartment;
    if (FAILED(apartment.status) && apartment.status != RPC_E_CHANGED_MODE) return false;
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                               IID_PPV_ARGS(factory.GetAddressOf())))) return false;
    ComPtr<IStream> stream;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, stream.GetAddressOf()))) return false;
    ComPtr<IWICBitmapEncoder> encoder;
    if (FAILED(factory->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, encoder.GetAddressOf())) ||
        FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) return false;

    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> properties;
    if (FAILED(encoder->CreateNewFrame(frame.GetAddressOf(), properties.GetAddressOf())) ||
        !properties) return false;
    PROPBAG2 option{};
    option.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
    VARIANT value{};
    value.vt = VT_R4;
    value.fltVal = float(std::clamp(quality == 0 ? 90 : quality, 1, 100)) / 100.0f;
    if (FAILED(properties->Write(1, &option, &value)) ||
        FAILED(frame->Initialize(properties.Get())) ||
        FAILED(frame->SetSize(UINT(width), UINT(height)))) return false;

    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    if (FAILED(frame->SetPixelFormat(&format)) ||
        !IsEqualGUID(format, GUID_WICPixelFormat24bppBGR)) return false;
    ComPtr<IWICBitmap> bitmap;
    if (FAILED(factory->CreateBitmapFromMemory(UINT(width), UINT(height),
            channels == 4 ? GUID_WICPixelFormat32bppRGBA : GUID_WICPixelFormat24bppRGB,
            UINT(stride), UINT(byteCount), const_cast<BYTE*>(pixels), bitmap.GetAddressOf()))) return false;
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(converter.GetAddressOf())) ||
        FAILED(converter->Initialize(bitmap.Get(), format, WICBitmapDitherTypeNone,
                                    nullptr, 0.0, WICBitmapPaletteTypeCustom)) ||
        FAILED(frame->WriteSource(converter.Get(), nullptr)) ||
        FAILED(frame->Commit()) || FAILED(encoder->Commit())) return false;

    STATSTG stat{};
    LARGE_INTEGER beginning{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart == 0 ||
        stat.cbSize.QuadPart > output.max_size() ||
        FAILED(stream->Seek(beginning, STREAM_SEEK_SET, nullptr))) return false;
    try { output.resize(size_t(stat.cbSize.QuadPart)); }
    catch (...) { allocationFailed = true; return false; }
    size_t offset = 0;
    while (offset < output.size()) {
        const ULONG count = ULONG((std::min)(output.size() - offset,
                                             size_t((std::numeric_limits<ULONG>::max)())));
        ULONG received = 0;
        if (FAILED(stream->Read(output.data() + offset, count, &received)) || received != count) return false;
        offset += received;
    }
    return true;
}
}

bool encodeJpegWindows(const unsigned char* pixels, int width, int height, int channels,
                       int quality, std::vector<unsigned char>& output) {
    output.clear();
    if (!pixels || width <= 0 || height <= 0 || (channels != 3 && channels != 4)) return false;
    bool allocationFailed = false;
    const bool result = encodeNative(pixels, width, height, channels, quality, output, allocationFailed);
    if (!result) output.clear();
    // Propagate allocation failure only after native calls and COM cleanup return.
    if (allocationFailed) throw std::bad_alloc();
    return result;
}
} // namespace trussc::internal
#endif
