#include "tc/utils/internal/tcBrowser.h"
#include "tc/utils/tcLog.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <objbase.h>
#include <limits>

namespace trussc::internal {

bool openBrowserUrl(const std::string& url) {
    if (url.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)())) {
        logWarning("launchBrowser") << "URL is too long for Windows UTF-16 conversion";
        return false;
    }
    const int size = static_cast<int>(url.size());
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, url.data(), size, nullptr, 0);
    if (count == 0) {
        logWarning("launchBrowser") << "UTF-8 to UTF-16 conversion failed";
        return false;
    }
    std::wstring wideUrl(count, L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, url.data(), size, wideUrl.data(), count)) {
        logWarning("launchBrowser") << "UTF-8 to UTF-16 conversion failed";
        return false;
    }
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(com) && com != RPC_E_CHANGED_MODE) {
        logWarning("launchBrowser") << "COM initialization failed with HRESULT " << com;
        return false;
    }
    const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(
        nullptr, L"open", wideUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    if (SUCCEEDED(com)) {
        CoUninitialize();
    }
    if (result <= 32) {
        logWarning("launchBrowser") << "ShellExecuteW failed with code " << result;
        return false;
    }
    return true;
}

} // namespace trussc::internal
