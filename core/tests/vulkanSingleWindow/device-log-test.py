"""Run the production device picker with deterministic Vulkan stubs, without a GPU.

Run through tcbuild.sh. Both native platform defines use the same startup log.
"""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
source = (root / 'core/include/tc/app/backend/tc_app_vulkan.h').read_text(encoding='utf-8')
start = source.index('static void _sapp_tc_vk_pick_physical_device(void)')
picker = source[start:source.index('static void _sapp_tc_vk_create_device(void)', start)]
code = r'''
#include <cassert>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#define SOKOL_ASSERT assert
#define _SAPP_TC_VK_STRUCT(type, name) type name = {}
#define _SAPP_VK_ZERO_COUNT_AND_ARRAY(n, type, count, array) uint32_t count = 0; type array[n] = {}
#define _SAPP_VK_MAX_COUNT_AND_ARRAY(n, type, count, array) uint32_t count = n; type array[n] = {}
#define _SAPP_TC_VK_PANIC(code) assert(false && #code)
using VkPhysicalDevice = unsigned;
using VkResult = unsigned;
using VkQueueFlags = unsigned;
using VkBool32 = unsigned;
constexpr unsigned VK_SUCCESS = 0, VK_INCOMPLETE = 1, VK_API_VERSION_1_3 = 13;
constexpr unsigned VK_QUEUE_GRAPHICS_BIT = 1, VK_QUEUE_COMPUTE_BIT = 2, VK_QUEUE_TRANSFER_BIT = 4;
constexpr unsigned SAPP_LOGITEM_OK = 0;
struct VkPhysicalDeviceProperties { unsigned apiVersion; char deviceName[64]; };
struct VkQueueFamilyProperties { VkQueueFlags queueFlags; };
struct {
    struct { unsigned instance = 1, surface = 1, physical_device = 0, queue_family_index = 0; } vk;
    struct { struct { int logger = 0; } desc; } app;
} _sapp_tc;
std::vector<std::string> logs;
void _sapp_tc_log(int* logger, unsigned level, uint32_t item, int, const char* prefix,
                  const char* format, ...) {
    assert(logger == &_sapp_tc.app.desc.logger && level == 3 && item == SAPP_LOGITEM_OK);
    assert(std::strcmp(prefix, "") == 0);
    char message[128];
    va_list args;
    va_start(args, format);
    std::vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    logs.emplace_back(message);
}
VkResult vkEnumeratePhysicalDevices(unsigned, uint32_t* count, VkPhysicalDevice* devices) {
    assert(*count >= 2);
    *count = 2;
    devices[0] = 1;
    devices[1] = 2;
    return VK_SUCCESS;
}
void vkGetPhysicalDeviceProperties(VkPhysicalDevice device, VkPhysicalDeviceProperties* properties) {
    properties->apiVersion = device == 1 ? 12 : 13;
    std::strcpy(properties->deviceName, device == 1 ? "Rejected GPU" : "Selected GPU");
}
unsigned _sapp_tc_vk_required_device_extensions(const char** names, unsigned) {
    names[0] = "mock-extension";
    return 1;
}
bool _sapp_tc_vk_check_device_extensions(VkPhysicalDevice, const char**, unsigned) { return true; }
void vkGetPhysicalDeviceQueueFamilyProperties(VkPhysicalDevice device, uint32_t* count,
                                             VkQueueFamilyProperties* properties) {
    assert(device == 2 && *count >= 2);
    *count = 2;
    properties[0].queueFlags = VK_QUEUE_GRAPHICS_BIT;
    properties[1].queueFlags = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;
}
VkResult vkGetPhysicalDeviceSurfaceSupportKHR(VkPhysicalDevice device, unsigned queue, unsigned,
                                            VkBool32* supported) {
    assert(device == 2 && queue == 1);
    *supported = true;
    return VK_SUCCESS;
}
''' + picker + r'''
int main() {
    _sapp_tc_vk_pick_physical_device();
    assert(_sapp_tc.vk.physical_device == 2 && _sapp_tc.vk.queue_family_index == 1);
    assert(logs.size() == 1 && logs[0] == "Vulkan host: device=Selected GPU");
    std::puts("Vulkan selected device startup log: PASS");
}
'''
with tempfile.TemporaryDirectory(prefix='tc-vulkan-device-log-') as directory:
    path = Path(directory)
    cpp = path / 'test.cpp'
    cpp.write_text(code, encoding='utf-8')
    for platform in ('VK_USE_PLATFORM_XLIB_KHR', 'VK_USE_PLATFORM_WIN32_KHR'):
        print(platform, flush=True)
        binary = path / platform
        subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++20', '-Wall', '-Wextra', '-Werror',
                        f'-D{platform}', str(cpp), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
