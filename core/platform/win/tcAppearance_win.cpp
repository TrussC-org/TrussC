#include <TrussC.h>
#include "tc/app/internal/tcAppearance.h"
#include <windows.h>
#include <dwmapi.h>
#include <thread>

namespace trussc::internal {
namespace {
HKEY themeKey = nullptr;
HANDLE stopEvent = nullptr;
HANDLE changedEvent = nullptr;
std::thread watcher;
Appearance readAppearance() {
    DWORD value = 1;
    DWORD size = sizeof(value);
    if (!themeKey || RegGetValueW(themeKey, nullptr, L"AppsUseLightTheme",
            RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS) return Appearance::Light;
    return value == 0 ? Appearance::Dark : Appearance::Light;
}
}
Appearance startNativeAppearanceWatcher(AppearanceToken token) {
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            0, KEY_QUERY_VALUE | KEY_NOTIFY, &themeKey) != ERROR_SUCCESS) return Appearance::Light;
    stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    changedEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!stopEvent || !changedEvent) {
        auto result = readAppearance();
        stopNativeAppearanceWatcher();
        return result;
    }
    // Arm before the initial read so changes cannot fall between read and watch.
    if (RegNotifyChangeKeyValue(themeKey, FALSE, REG_NOTIFY_CHANGE_LAST_SET | REG_NOTIFY_THREAD_AGNOSTIC,
            changedEvent, TRUE) != ERROR_SUCCESS) {
        auto result = readAppearance();
        stopNativeAppearanceWatcher();
        return result;
    }
    auto result = readAppearance();
    watcher = std::thread([token] {
        HANDLE events[] = {stopEvent, changedEvent};
        while (WaitForMultipleObjects(2, events, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
            const auto armed = RegNotifyChangeKeyValue(themeKey, FALSE,
                REG_NOTIFY_CHANGE_LAST_SET | REG_NOTIFY_THREAD_AGNOSTIC, changedEvent, TRUE);
            postSystemAppearance(readAppearance(), token);
            if (armed != ERROR_SUCCESS) break;
        }
    });
    return result;
}
void stopNativeAppearanceWatcher() noexcept {
    if (stopEvent) SetEvent(stopEvent);
    if (watcher.joinable()) watcher.join();
    if (themeKey) RegCloseKey(themeKey);
    if (changedEvent) CloseHandle(changedEvent);
    if (stopEvent) CloseHandle(stopEvent);
    themeKey = nullptr;
    changedEvent = nullptr;
    stopEvent = nullptr;
}
void applyNativeWindowAppearance(Window& window) {
    auto handle = WindowRequestAccess::binding(window).handle;
    auto hwnd = (HWND)sapp_tc_window_win32_get_hwnd(handle);
    if (!hwnd) return;
    auto appearance = window.getAppearance();
    if (appearance == Appearance::Auto) appearance = getSystemAppearance();
    BOOL dark = appearance == Appearance::Dark;
    if (FAILED(DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark))))
        DwmSetWindowAttribute(hwnd, 19, &dark, sizeof(dark));
}
} // namespace trussc::internal
