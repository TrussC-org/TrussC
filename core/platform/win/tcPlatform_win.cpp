// =============================================================================
// Windows プラットフォーム固有機能
// =============================================================================

#include "TrussC.h"
#include "../tcWindowCaptureAlpha.h"

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <shellscalingapi.h>
#include <shellapi.h>
#include <d3d11.h>
#include <wrl/client.h>

// sokol_app のウィンドウ取得
#include "tc/app/backend/tc_app.h"

// stb_image_write（スクリーンショット保存用）
#include "stb/stb_image_write.h"

#pragma comment(lib, "shcore.lib")

#if defined(SOKOL_VULKAN)
#include "../vulkan/tcReadback.h"
#endif

namespace trussc {

std::vector<std::string> getCommandLineArgs() {
    int count = 0;
    auto* argv = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!argv) return {};
    struct ReleaseArgs {
        wchar_t** value;
        ~ReleaseArgs() { LocalFree(value); }
    } release{argv};
    std::vector<std::string> args;
    // Bound (platform): CommandLineToArgvW supplies an int count and Windows
    // limits the command line to 32767 UTF-16 units including its terminator.
    // The OS rejects oversized launch commands; conversion never truncates.
    for (int i = 0; i < count; ++i)
        args.push_back(internal::utf16ToUtf8Lossy(std::wstring_view(argv[i])));
    return args;
}

namespace internal {
namespace {
LRESULT CALLBACK sessionAuthorityProc(HWND hwnd, UINT message, WPARAM value, LPARAM flags) {
    if (message == WM_QUERYENDSESSION) {
        if (querySessionEnd()) { ShutdownBlockReasonDestroy(hwnd); return TRUE; }
        // Preserve C2's first nonempty veto explanation. Optional text failure
        // cannot remove the veto and never escapes the native callback.
        try {
            const auto reason = exitBlockReason();
            if (reason.empty()) ShutdownBlockReasonCreate(hwnd, L"The app is still busy.");
            else {
                const int count = MultiByteToWideChar(CP_UTF8, 0, reason.c_str(), -1, nullptr, 0);
                if (count > 0) {
                    std::wstring wide(static_cast<size_t>(count), L'\0');
                    MultiByteToWideChar(CP_UTF8, 0, reason.c_str(), -1, wide.data(), count);
                    ShutdownBlockReasonCreate(hwnd, wide.c_str());
                } else ShutdownBlockReasonCreate(hwnd, L"The app is still busy.");
            }
        } catch (...) { ShutdownBlockReasonCreate(hwnd, L"The app is still busy."); }
        return FALSE;
    }
    if (message == WM_ENDSESSION) {
        ShutdownBlockReasonDestroy(hwnd);
        if (value) commitSessionEnd();
        cancelSessionEnd();
        return 0;
    }
    return DefWindowProcW(hwnd, message, value, flags);
}
}
void* createSessionAuthority() {
    WNDCLASSW type{};
    type.lpfnWndProc = sessionAuthorityProc;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"TrussC.Runtime.Session";
    if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        throw std::runtime_error("Unable to register Runtime session authority");
    // HWND_MESSAGE does not receive WM_QUERYENDSESSION broadcasts. This is an
    // unshown top-level control window, owned for the whole Runtime run.
    HWND hwnd = CreateWindowExW(0, type.lpszClassName, L"TrussC", WS_OVERLAPPED,
        0, 0, 0, 0, nullptr, nullptr, type.hInstance, nullptr);
    if (!hwnd) throw std::runtime_error("Unable to create Runtime session authority");
    return hwnd;
}
void pollSessionAuthority(void* authority) noexcept {
    // Headless has no user-window pump. Sent session messages are dispatched
    // by PeekMessage on the Runtime main thread as well.
    MSG message;
    while (authority && PeekMessageW(&message, static_cast<HWND>(authority), 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}
void destroySessionAuthority(void* authority) noexcept {
    if (authority) DestroyWindow(static_cast<HWND>(authority));
}
}

void bringWindowToFront() {
    if (auto* target = internal::resolveWindow(true)) target->bringToFront();
}

// ---------------------------------------------------------------------------
// getDisplayScaleFactor - DPIスケールを取得
// ---------------------------------------------------------------------------
float getDisplayScaleFactor() {
    // Windows 10 Anniversary Update (1607) 以降
    // GetDpiForSystem() を使用
    static bool initialized = false;
    static float scaleFactor = 1.0f;

    if (!initialized) {
        initialized = true;

        // SetProcessDpiAwarenessContext は sokol_app が行うはずなので
        // ここでは単にDPIを取得する

        // Display scale is process-wide; no Window is selected here.
        typedef UINT (WINAPI *GetDpiForSystemFunc)();
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        if (user32) {
            auto getDpiForSystem = (GetDpiForSystemFunc)GetProcAddress(user32, "GetDpiForSystem");
            if (getDpiForSystem) {
                UINT dpi = getDpiForSystem();
                scaleFactor = dpi / 96.0f;
                return scaleFactor;
            }
        }

        // 最終フォールバック: GetDeviceCaps
        HDC hdc = GetDC(nullptr);
        if (hdc) {
            int dpiX = GetDeviceCaps(hdc, LOGPIXELSX);
            scaleFactor = dpiX / 96.0f;
            ReleaseDC(nullptr, hdc);
        }
    }

    return scaleFactor;
}

// Immersive mode (no-op on desktop)
void setImmersiveMode(bool enabled) { (void)enabled; }
bool getImmersiveMode() { return false; }

// Orientation (no-op on desktop)
void setOrientation(Orientation mask) { (void)mask; }

// SetThreadExecutionState belongs to the host main thread, including release.
namespace internal {
void applyKeepScreenOn(bool enabled, bool headless) {
    (void)headless;
    sapp_tc_win32_set_keep_screen_on(enabled);
    SetThreadExecutionState(enabled
        ? ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED | ES_CONTINUOUS
        : ES_CONTINUOUS);
}
} // namespace internal

// ---------------------------------------------------------------------------
// setWindowSize - ウィンドウサイズを変更
// ---------------------------------------------------------------------------
IVec2 internal::windowPositionNative(const void* handle) {
    HWND hwnd = (HWND)handle;
    RECT rect;
    if (hwnd && GetWindowRect(hwnd, &rect)) {
        return IVec2(rect.left, rect.top);
    }
    logWarning("Platform") << "getWindowPos() could not read the native window position";
    return IVec2(-1, -1);
}

void internal::setWindowPositionNative(const void* handle, int x, int y) {
    HWND hwnd = (HWND)handle;
    if (!hwnd) return;
    SetWindowPos(hwnd, nullptr, x, y, 0, 0, SWP_NOZORDER | SWP_NOSIZE | SWP_NOACTIVATE);
}

IVec2 internal::singleWindowPosition() { return windowPositionNative(sapp_win32_get_hwnd()); }
void internal::setSingleWindowPosition(int x, int y) { setWindowPositionNative(sapp_win32_get_hwnd(), x, y); }

void setWindowDecorated(bool decorated) {
    auto* target = internal::resolveWindow(true);
    if (!target) return;
    sapp_tc_window_set_decorated(internal::WindowRequestAccess::binding(*target).handle, decorated);
}

void internal::setWindowSizeWin32(const void* handle, double logicalWidth, double logicalHeight) {
    HWND hwnd = (HWND)handle;
    if (!hwnd) {
        logWarning() << "[Platform] Failed to get window handle";
        return;
    }

    // Resolve the Windows 10 APIs dynamically so older systems still load.
    // Cache only the entry points: DPI must be read again after monitor moves.
    using GetWindowDpi = UINT (WINAPI*)(HWND);
    using AdjustRectForDpi = BOOL (WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static const HMODULE user32 = GetModuleHandleW(L"user32.dll");
    static const auto getWindowDpi = user32
        ? (GetWindowDpi)GetProcAddress(user32, "GetDpiForWindow") : nullptr;
    static const auto adjustRectForDpi = user32
        ? (AdjustRectForDpi)GetProcAddress(user32, "AdjustWindowRectExForDpi") : nullptr;
    // Match sokol's effective window scale when GetDpiForWindow is absent.
    UINT dpi = getWindowDpi ? getWindowDpi(hwnd) : 96;
    if (!dpi) dpi = 96;

    // Bound (abi): client and frame extents must fit SetWindowPos's positive int sizes. Overflow rejects the resize with one Warning and is counted.
    const auto rejectSize = [] {
        static std::uint64_t rejectedResizeCount = 0;
        if (rejectedResizeCount != (std::numeric_limits<std::uint64_t>::max)()) ++rejectedResizeCount;
        logWarning() << "[Platform] Window resize size is invalid or unrepresentable; rejected=" << rejectedResizeCount;
    };
    const int clientWidth = windowClientExtentPixels(logicalWidth, dpi);
    const int clientHeight = windowClientExtentPixels(logicalHeight, dpi);
    if (!clientWidth || !clientHeight) {
        rejectSize();
        return;
    }

    const DWORD style = (DWORD)GetWindowLongPtrW(hwnd, GWL_STYLE);
    const DWORD exStyle = (DWORD)GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    // Measure the frame on an empty client rect so native LONG arithmetic
    // cannot overflow while adding it to a large requested client extent.
    RECT rect = {0, 0, 0, 0};
    if (!adjustRectForDpi || !adjustRectForDpi(&rect, style, FALSE, exStyle, dpi)) {
        AdjustWindowRectEx(&rect, style, FALSE, exStyle);
    }
    const int windowWidth = windowOuterExtentPixels(clientWidth, std::int64_t(rect.right) - rect.left);
    const int windowHeight = windowOuterExtentPixels(clientHeight, std::int64_t(rect.bottom) - rect.top);
    if (!windowWidth || !windowHeight) {
        rejectSize();
        return;
    }
    SetWindowPos(hwnd, nullptr, 0, 0, windowWidth, windowHeight,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void internal::setSingleWindowSizeLogical(int width, int height) {
    internal::setWindowSizeWin32(sapp_win32_get_hwnd(), width, height);
}

// ---------------------------------------------------------------------------
// getExecutablePath - 実行ファイルの絶対パスを取得
// ---------------------------------------------------------------------------
fs::path getExecutablePath() {
    // Native UTF-16 straight into fs::path — no UTF-8 round trip, so
    // non-ASCII install paths survive intact.
    // Bound (platform): the OS executable path uses MAX_PATH storage. Overflow returns the truncated path from GetModuleFileNameW.
    wchar_t path[MAX_PATH] = { 0 };
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    return fs::path(path);
}

// ---------------------------------------------------------------------------
// getExecutableDir - 実行ファイルがあるディレクトリを取得
// ---------------------------------------------------------------------------
fs::path getExecutableDir() {
    fs::path path = getExecutablePath();
    if (path.empty()) return {};
    return path.parent_path();
}

// ---------------------------------------------------------------------------
// User data / temp folders (getUserDataPath / getTempPath)
// ---------------------------------------------------------------------------
namespace {
// The executable name (without .exe) names the app's folder.
fs::path appFolderName() {
    fs::path name = getExecutablePath().stem();
    return name.empty() ? fs::path(L"TrussC") : name;
}

// An environment variable as a path (wide, so non-ASCII names survive)
fs::path envPath(const wchar_t* name) {
    DWORD cap = GetEnvironmentVariableW(name, nullptr, 0);
    while (cap > 0) {
        std::vector<wchar_t> buf(cap);
        const DWORD n = GetEnvironmentVariableW(name, buf.data(), cap);
        if (n == 0) return {};
        if (n < cap) return fs::path(buf.data());
        cap = n;   // the variable grew between the size query and the read
    }
    return {};
}
} // namespace

fs::path internal::platformUserDataRoot() {
    fs::path base = envPath(L"LOCALAPPDATA");
    if (base.empty()) {
        fs::path profile = envPath(L"USERPROFILE");
        if (profile.empty()) return platformTempRoot();
        base = profile / L"AppData" / L"Local";
    }
    return base / appFolderName();
}

fs::path internal::platformTempRoot() {
    DWORD cap = GetTempPathW(0, nullptr);   // %TMP%, else %TEMP%, ...
    while (cap > 0) {
        std::vector<wchar_t> buf(cap);
        const DWORD n = GetTempPathW(cap, buf.data());
        if (n == 0) break;
        if (n < cap) return fs::path(buf.data()) / appFolderName();
        cap = n + 1;
    }
    return fs::path(L"C:\\Windows\\Temp") / appFolderName();
}

fs::path internal::platformAppBundlePath() {
    return {};
}

// ---------------------------------------------------------------------------
// captureWindow - 現在のウィンドウをキャプチャ
// ---------------------------------------------------------------------------
std::pair<size_t, size_t> internal::captureWindowSize(const internal::WindowContext& ctx) {
    const auto dimensions = windowDimensions(ctx);
    return {size_t(std::max(0, dimensions.fbWidth)), size_t(std::max(0, dimensions.fbHeight))};
}

#if !defined(SOKOL_VULKAN)
namespace internal {
namespace {
using Microsoft::WRL::ComPtr;
class D3DWindowCapture final : public WindowCaptureBackend {
    struct CropTarget {
        ComPtr<ID3D11Texture2D> staging;
        std::shared_ptr<WindowCaptureBuffer> image;
        int width = 0, height = 0;
    };
    std::vector<CropTarget> crops_;
    ComPtr<ID3D11Query> fence_;
    ComPtr<ID3D11Texture2D> mips_, staging_;
    ComPtr<ID3D11ShaderResourceView> view_;
    ID3D11Device* device_ = nullptr; // textures retain the device
    D3D11_TEXTURE2D_DESC source_{};
    unsigned mip_ = ~0u;
    std::shared_ptr<WindowCaptureBuffer> image_;
    std::shared_ptr<void> lease_;
public:
    bool start(int requested, const std::shared_ptr<WindowCaptureBuffer>& image,
               const std::vector<WindowCaptureCrop>& crops,
               const std::shared_ptr<void>& lease) override {
        if (!sg_isvalid() || hasPublicFboActivation()) return false;
        CapturePrefixScope phase;
        auto* rtv = (ID3D11RenderTargetView*)windowCaptureSource().swapchain.d3d11.render_view;
        auto* device = (ID3D11Device*)sg_d3d11_device();
        auto* context = (ID3D11DeviceContext*)sg_d3d11_device_context();
        if (!rtv || !device || !context) return false;
        ComPtr<ID3D11Resource> resource;
        rtv->GetResource(resource.GetAddressOf());
        ComPtr<ID3D11Texture2D> back;
        if (!resource || FAILED(resource.As(&back))) return false;
        D3D11_TEXTURE2D_DESC desc{};
        back->GetDesc(&desc);
        if (!desc.Width || !desc.Height || desc.Width > INT_MAX || desc.Height > INT_MAX ||
            (desc.Format != DXGI_FORMAT_R10G10B10A2_UNORM && desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM &&
             desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM_SRGB)) return false;
        mcp::internal::reconcileWindowCapture(desc.Width, desc.Height);
        for (const auto& crop : crops) {
            const auto& r = crop.region;
            if (r.x < 0 || r.y < 0 || r.width <= 0 || r.height <= 0 ||
                size_t(r.x)+r.width > desc.Width || size_t(r.y)+r.height > desc.Height) return false;
        }
        const unsigned mip = windowCaptureMip(int(desc.Width), requested);
        if (device_ != device || source_.Width != desc.Width || source_.Height != desc.Height || source_.Format != desc.Format ||
            source_.SampleDesc.Count != desc.SampleDesc.Count) {
            mips_.Reset(); staging_.Reset(); view_.Reset(); mip_ = ~0u;
            crops_.clear(); fence_.Reset();
            source_ = desc; device_ = device;
        }
        if ((mip || desc.SampleDesc.Count > 1) && !mips_) {
            auto texture = desc;
            texture.MipLevels = 0; texture.ArraySize = 1;
            texture.SampleDesc = {1, 0}; texture.Usage = D3D11_USAGE_DEFAULT;
            texture.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            texture.CPUAccessFlags = 0; texture.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
            if (FAILED(device->CreateTexture2D(&texture, nullptr, mips_.GetAddressOf())) ||
                FAILED(device->CreateShaderResourceView(mips_.Get(), nullptr, view_.GetAddressOf()))) return false;
        }
        const int width = int(desc.Width >> mip), height = (std::max)(1, int(desc.Height >> mip));
        if (mip != mip_) {
            staging_.Reset();
            auto texture = desc;
            texture.Width = width; texture.Height = height; texture.MipLevels = 1; texture.ArraySize = 1;
            texture.SampleDesc = {1, 0}; texture.Usage = D3D11_USAGE_STAGING;
            texture.BindFlags = 0; texture.CPUAccessFlags = D3D11_CPU_ACCESS_READ; texture.MiscFlags = 0;
            if (FAILED(device->CreateTexture2D(&texture, nullptr, staging_.GetAddressOf()))) return false;
            mip_ = mip;
        }
        allocateWindowCapture(*image, width, height);
        if (mip || desc.SampleDesc.Count > 1) {
            if (desc.SampleDesc.Count > 1) context->ResolveSubresource(mips_.Get(), 0, back.Get(), 0, desc.Format);
            else context->CopySubresourceRegion(mips_.Get(), 0, 0, 0, 0, back.Get(), 0, nullptr);
            if (mip) context->GenerateMips(view_.Get());
            context->CopySubresourceRegion(staging_.Get(), 0, 0, 0, 0, mips_.Get(), mip, nullptr);
        } else {
            // Full-resolution single-sample requests need no intermediate copy.
            context->CopySubresourceRegion(staging_.Get(), 0, 0, 0, 0, back.Get(), 0, nullptr);
        }
        image->layout = desc.Format == DXGI_FORMAT_R10G10B10A2_UNORM
            ? WindowCaptureBuffer::Layout::RGB10A2 : WindowCaptureBuffer::Layout::BGRA8;
        crops_.resize(crops.size());
        for (size_t i = 0; i < crops.size(); ++i) {
            auto& output = crops_[i];
            const auto& crop = crops[i];
            const auto& r = crop.region;
            if (!output.staging || output.width != r.width || output.height != r.height) {
                output.staging.Reset();
                auto texture = desc;
                texture.Width = r.width; texture.Height = r.height; texture.MipLevels = 1; texture.ArraySize = 1;
                texture.SampleDesc = {1, 0}; texture.Usage = D3D11_USAGE_STAGING;
                texture.BindFlags = 0; texture.CPUAccessFlags = D3D11_CPU_ACCESS_READ; texture.MiscFlags = 0;
                if (FAILED(device->CreateTexture2D(&texture, nullptr, output.staging.GetAddressOf()))) return false;
                output.width = r.width; output.height = r.height;
            }
            allocateWindowCapture(*crop.image, r.width, r.height);
            crop.image->layout = image->layout;
            output.image = crop.image;
            const D3D11_BOX box{UINT(r.x), UINT(r.y), 0, UINT(r.x+r.width), UINT(r.y+r.height), 1};
            context->CopySubresourceRegion(output.staging.Get(), 0, 0, 0, 0,
                desc.SampleDesc.Count > 1 ? mips_.Get() : back.Get(), 0, &box);
        }
        if (!fence_) {
            const D3D11_QUERY_DESC query{D3D11_QUERY_EVENT, 0};
            if (FAILED(device->CreateQuery(&query, fence_.GetAddressOf()))) return false;
        }
        context->End(fence_.Get());
        image_ = image; lease_ = lease;
        return true;
    }
    PollState poll() override {
        auto* context = (ID3D11DeviceContext*)sg_d3d11_device_context();
        if (!context || !image_) return PollState::Failed;
        const HRESULT status = context->GetData(fence_.Get(), nullptr, 0, 0);
        if (status == S_FALSE) return PollState::Pending;
        auto read = [context](ID3D11Texture2D* texture, WindowCaptureBuffer& image) {
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (FAILED(context->Map(texture, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped))) return false;
            auto& pixels = *image.pixels;
            const size_t stride = size_t(pixels.getWidth())*4;
            const bool ok = mapped.pData && mapped.RowPitch >= stride;
            if (ok) for (int y = 0; y < pixels.getHeight(); ++y)
                std::memcpy(pixels.getData() + size_t(y)*stride, (const char*)mapped.pData + size_t(y)*mapped.RowPitch, stride);
            context->Unmap(texture, 0);
            return ok;
        };
        bool ok = SUCCEEDED(status) && read(staging_.Get(), *image_);
        for (auto& crop : crops_) {
            if (ok && !read(crop.staging.Get(), *crop.image)) ok = false;
            crop.image.reset();
        }
        image_.reset(); lease_.reset();
        return ok ? PollState::Complete : PollState::Failed;
    }
};
}
std::shared_ptr<WindowCaptureBackend> makeWindowCaptureBackend() { return std::make_shared<D3DWindowCapture>(); }
}
#else
std::shared_ptr<internal::WindowCaptureBackend> internal::makeWindowCaptureBackend() { return std::make_shared<internal::VulkanWindowCapture>(); }
#endif

bool captureWindow(Pixels& outPixels) {
#if defined(SOKOL_VULKAN)
    return internal::vulkanCaptureWindow(outPixels);
#else
    if (!sg_isvalid()) return false;
    if (internal::hasPublicFboActivation()) return false;
    internal::CapturePrefixScope capturePhase;
    const auto source = internal::windowCaptureSource();
    const void* renderView = source.swapchain.d3d11.render_view;
    if (!renderView) {
        logError() << "[Screenshot] D3D11 render target view is null";
        return false;
    }

    // RenderTargetView からテクスチャを取得
    ID3D11RenderTargetView* rtv = (ID3D11RenderTargetView*)renderView;
    ID3D11Resource* resource = nullptr;
    rtv->GetResource(&resource);

    if (!resource) {
        logError() << "[Screenshot] Failed to get D3D11 resource";
        return false;
    }

    ID3D11Texture2D* backBuffer = nullptr;
    HRESULT hr = resource->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&backBuffer);
    resource->Release();

    if (FAILED(hr) || !backBuffer) {
        logError() << "[Screenshot] Failed to get back buffer texture";
        return false;
    }

    // テクスチャの情報を取得
    D3D11_TEXTURE2D_DESC desc;
    backBuffer->GetDesc(&desc);
    try {
        mcp::internal::reconcileWindowCapture(desc.Width, desc.Height);
    } catch (...) {
        backBuffer->Release();
        throw;
    }

    const auto layout = internal::recorderPackedLayout(desc.Width, desc.Height,
                                                      internal::RecorderPixelFormat::RGBA8);
    // Bound (abi): D3D11 capture extent and format must fit the pixel layout. Overflow drops the recorder frame and is counted.
    if (!layout.byteSize || desc.Width > (UINT)std::numeric_limits<int>::max() ||
        desc.Height > (UINT)std::numeric_limits<int>::max() ||
        (desc.Format != DXGI_FORMAT_R10G10B10A2_UNORM &&
         desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM && desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM_SRGB)) {
        backBuffer->Release();
        return false;
    }
    int width = (int)desc.Width;
    int height = (int)desc.Height;

    // sokol の D3D11 デバイスとコンテキストを取得
    ID3D11Device* device = (ID3D11Device*)sg_d3d11_device();
    ID3D11DeviceContext* context = (ID3D11DeviceContext*)sg_d3d11_device_context();

    if (!device || !context) {
        backBuffer->Release();
        logError() << "[Screenshot] Failed to get D3D11 device/context";
        return false;
    }

    // MSAA テクスチャかどうかをチェック
    bool isMSAA = (desc.SampleDesc.Count > 1);

    ID3D11Texture2D* sourceTexture = backBuffer;
    ID3D11Texture2D* resolvedTexture = nullptr;

    // MSAA の場合、まず非 MSAA テクスチャに解決する必要がある
    if (isMSAA) {
        D3D11_TEXTURE2D_DESC resolveDesc = desc;
        resolveDesc.SampleDesc.Count = 1;
        resolveDesc.SampleDesc.Quality = 0;
        resolveDesc.Usage = D3D11_USAGE_DEFAULT;
        resolveDesc.BindFlags = 0;
        resolveDesc.CPUAccessFlags = 0;
        resolveDesc.MiscFlags = 0;

        hr = device->CreateTexture2D(&resolveDesc, nullptr, &resolvedTexture);
        if (FAILED(hr) || !resolvedTexture) {
            backBuffer->Release();
            logError() << "[Screenshot] Failed to create resolve texture";
            return false;
        }

        // MSAA → 非 MSAA に解決
        context->ResolveSubresource(resolvedTexture, 0, backBuffer, 0, desc.Format);
        sourceTexture = resolvedTexture;
    }

    // CPU 読み取り可能なステージングテクスチャを作成
    D3D11_TEXTURE2D_DESC stagingDesc = desc;
    stagingDesc.SampleDesc.Count = 1;
    stagingDesc.SampleDesc.Quality = 0;
    stagingDesc.Usage = D3D11_USAGE_STAGING;
    stagingDesc.BindFlags = 0;
    stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    stagingDesc.MiscFlags = 0;

    ID3D11Texture2D* stagingTexture = nullptr;
    hr = device->CreateTexture2D(&stagingDesc, nullptr, &stagingTexture);
    if (FAILED(hr) || !stagingTexture) {
        if (resolvedTexture) resolvedTexture->Release();
        backBuffer->Release();
        logError() << "[Screenshot] Failed to create staging texture";
        return false;
    }

    // ソーステクスチャをステージングテクスチャにコピー
    context->CopyResource(stagingTexture, sourceTexture);

    // リソース解放
    if (resolvedTexture) resolvedTexture->Release();
    backBuffer->Release();


    // ステージングテクスチャをマップしてピクセルデータを読み取る
    D3D11_MAPPED_SUBRESOURCE mapped;
    hr = context->Map(stagingTexture, 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) {
        stagingTexture->Release();
        logError() << "[Screenshot] Failed to map staging texture";
        return false;
    }

    // Pixels allocation may fail after Map; always release that native lease.
    // Capture overwrites every byte; preserve a matching RGBA8 buffer.
    try {
        if (!outPixels.isAllocated() || outPixels.getWidth() != width ||
            outPixels.getHeight() != height || outPixels.getChannels() != 4 ||
            outPixels.getFormat() != PixelFormat::U8) {
            outPixels.allocate(width, height, 4);
        }
    }
    catch (const std::bad_alloc&) {
        context->Unmap(stagingTexture, 0); stagingTexture->Release();
        logError("Screenshot") << "pixel allocation failed";
        return false;
    }
    unsigned char* dst = outPixels.getData();
    size_t mappedBytes = 0;
    // Bound (abi): mapped D3D11 rows and destination capacity must cover the capture. Overflow drops the recorder frame and is counted.
    if (!dst || outPixels.getTotalBytes() < layout.byteSize || !mapped.pData ||
        mapped.RowPitch < layout.rowBytes ||
        !internal::recorderByteSize(mapped.RowPitch, height, mappedBytes)) {
        context->Unmap(stagingTexture, 0);
        stagingTexture->Release();
        return false;
    }

    bool isRGB10A2 = (desc.Format == DXGI_FORMAT_R10G10B10A2_UNORM);

    unsigned char* src = (unsigned char*)mapped.pData;
    for (int y = 0; y < height; y++) {
        unsigned char* srcRow = src + (size_t)y * mapped.RowPitch;
        unsigned char* dstRow = dst + (size_t)y * layout.rowBytes;
        if (isRGB10A2) {
            // R10G10B10A2: [A:2 (31-30)][B:10 (29-20)][G:10 (19-10)][R:10 (9-0)]
            const uint32_t* srcPixels = (const uint32_t*)srcRow;
            for (size_t x = 0; x < (size_t)width; x++) {
                uint32_t pixel = srcPixels[x];
                uint32_t r10 = (pixel >>  0) & 0x3FF;
                uint32_t g10 = (pixel >> 10) & 0x3FF;
                uint32_t b10 = (pixel >> 20) & 0x3FF;
                uint32_t a2  = (pixel >> 30) & 0x3;
                dstRow[x * 4 + 0] = (uint8_t)(r10 >> 2);
                dstRow[x * 4 + 1] = (uint8_t)(g10 >> 2);
                dstRow[x * 4 + 2] = (uint8_t)(b10 >> 2);
                dstRow[x * 4 + 3] = (uint8_t)(a2 * 85);
            }
        } else {
            // BGRA8 fallback
            for (size_t x = 0; x < (size_t)width; x++) {
                dstRow[x * 4 + 0] = srcRow[x * 4 + 2];  // R <- B
                dstRow[x * 4 + 1] = srcRow[x * 4 + 1];  // G <- G
                dstRow[x * 4 + 2] = srcRow[x * 4 + 0];  // B <- R
                dstRow[x * 4 + 3] = srcRow[x * 4 + 3];  // A <- A
            }
        }
    }

    context->Unmap(stagingTexture, 0);
    stagingTexture->Release();

    internal::normalizeWindowCaptureAlpha(outPixels.getData(),
        outPixels.getTotalBytes() / 4, false);
    return true;
#endif
}

// ---------------------------------------------------------------------------
// saveScreenshot - スクリーンショットをファイルに保存
// ---------------------------------------------------------------------------

bool internal::saveScreenshotPixels(const Pixels& pixels, const std::filesystem::path& requestedPath) {
    return writeScreenshotPixels(pixels, requestedPath).ok();
}

SaveResult internal::writeScreenshotPixels(const Pixels& pixels, const std::filesystem::path& requestedPath) {
    const auto path = internal::resolveScreenshotPath(requestedPath);
    return internal::atomicWrite(path, [&](std::FILE* file) {
        return internal::writePixelsEncoded(file, pixels, toLower(getFileExtension(path)), path);
    }, "Screenshot", true);
}

// ---------------------------------------------------------------------------
// System sensors (stubs)
// ---------------------------------------------------------------------------
namespace internal {
void installAppMenu() {}  // macOS-only
} // namespace internal

float getSystemVolume() { return -1.0f; }
void setSystemVolume(float volume) { (void)volume; }
float getSystemBrightness() { return -1.0f; }
void setSystemBrightness(float brightness) { (void)brightness; }
ThermalState getThermalState() { return ThermalState::Nominal; }
float getThermalTemperature() { return -1.0f; }
float getBatteryLevel() { return -1.0f; }
bool isBatteryCharging() { return false; }
Vec3 getAccelerometer() { return Vec3(0, 0, 0); }
Vec3 getGyroscope() { return Vec3(0, 0, 0); }
Quaternion getDeviceOrientation() { return Quaternion(1, 0, 0, 0); }
float getCompassHeading() { return 0.0f; }
bool isProximityClose() { return false; }
Location getLocation() { return Location(); }

} // namespace trussc

#endif // _WIN32
