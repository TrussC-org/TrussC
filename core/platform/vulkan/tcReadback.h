#pragma once
// TrussC owns staging, mapping, format conversion and async lifetime. The sokol
// bridge only supplies ordered command recording and synchronous prefix waits.
#include <vulkan/vulkan.h>
#include "../tcFboConversion.h"
#include "../tcWindowCaptureAlpha.h"

namespace trussc::internal {
class VulkanDownload {
public:
    VulkanDownload() {
        const auto env = sapp_get_environment().vulkan;
        device = (VkDevice)env.device;
        physical = (VkPhysicalDevice)env.physical_device;
        queue = (VkQueue)env.queue;
    }
    ~VulkanDownload() {
        if (staging) vkDestroyBuffer(device, staging, nullptr);
        if (memory) vkFreeMemory(device, memory, nullptr);
    }
    VulkanDownload(const VulkanDownload&) = delete;
    VulkanDownload& operator=(const VulkanDownload&) = delete;
    bool allocate(size_t bytes) {
        if (!device || !physical || !bytes) return false;
        VkBufferCreateInfo desc{};
        desc.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        desc.size = bytes;
        desc.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        if (vkCreateBuffer(device, &desc, nullptr, &staging) != VK_SUCCESS) return false;
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device, staging, &requirements);
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(physical, &properties);
        for (uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
            const auto flags = properties.memoryTypes[i].propertyFlags;
            if (!(requirements.memoryTypeBits & (1u << i)) || !(flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) continue;
            VkMemoryAllocateInfo alloc{};
            alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            alloc.allocationSize = requirements.size;
            alloc.memoryTypeIndex = i;
            if (vkAllocateMemory(device, &alloc, nullptr, &memory) != VK_SUCCESS) continue;
            coherent = (flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
            return vkBindBufferMemory(device, staging, memory, 0) == VK_SUCCESS;
        }
        return false;
    }
    bool read(void* destination, size_t bytes) {
        void* mapped = nullptr;
        if (vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS) return false;
        bool okay = true;
        if (!coherent) {
            // Whole allocation honors nonCoherentAtomSize, including its tail.
            VkMappedMemoryRange range{};
            range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
            range.memory = memory;
            range.size = VK_WHOLE_SIZE;
            okay = vkInvalidateMappedMemoryRanges(device, 1, &range) == VK_SUCCESS;
        }
        if (okay) std::memcpy(destination, mapped, bytes);
        vkUnmapMemory(device, memory);
        return okay;
    }
    void hostBarrier(VkCommandBuffer command) {
        VkMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                             0, 1, &barrier, 0, nullptr, 0, nullptr);
    }
    VkDevice device{};
    VkPhysicalDevice physical{};
    VkQueue queue{};
    VkBuffer staging{};
    VkDeviceMemory memory{};
    bool coherent = false;
};

struct VulkanImageDownload {
    VulkanDownload& download;
    int width, height;
    VkImage windowImage{};
    static void record(const void* nativeCommand, const void* nativeSource, void* user) {
        auto& copy = *static_cast<VulkanImageDownload*>(user);
        const auto command = (VkCommandBuffer)nativeCommand;
        const auto image = copy.windowImage ? copy.windowImage : (VkImage)nativeSource;
        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (copy.windowImage) {
            barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            barrier.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
            barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
        }
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {uint32_t(copy.width), uint32_t(copy.height), 1};
        vkCmdCopyImageToBuffer(command, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                              copy.download.staging, 1, &region);
        copy.download.hostBarrier(command);
        if (copy.windowImage) {
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            barrier.dstAccessMask = 0;
            barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
            vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
        }
    }
};

inline bool vulkanReadImage(sg_image image, int width, int height, void* output, size_t bytes) {
    VulkanDownload download;
    if (!download.allocate(bytes)) return false;
    CapturePrefixScope scope(CaptureSource::Target);
    VulkanImageDownload copy{download, width, height};
    return sg_tc_vk_readback(image, {}, VulkanImageDownload::record, &copy) &&
           sg_tc_vk_flush() && download.read(output, bytes);
}

inline bool vulkanCaptureWindow(Pixels& output) {
    if (!sg_isvalid() || hasPublicFboActivation()) return false;
    CapturePrefixScope scope;
    const auto source = windowCaptureSource();
    const auto format = source.swapchain.color_format;
    size_t rowBytes = 0, bytes = 0;
    if (!sapp_tc_vulkan_swapchain_copyable() || source.swapchain.invalid ||
        (format != SG_PIXELFORMAT_BGRA8 && format != SG_PIXELFORMAT_RGBA8) ||
        !captureLayout(source.width, source.height, 4, rowBytes, bytes)) return false;
    const auto image = (VkImage)(source.swapchain.vulkan.resolve_image
        ? source.swapchain.vulkan.resolve_image : source.swapchain.vulkan.render_image);
    if (!image) return false;
    VulkanDownload download;
    if (!download.allocate(bytes)) return false;
    Pixels pixels;
    pixels.allocate(source.width, source.height, 4);
    VulkanImageDownload copy{download, source.width, source.height, image};
    if (!sg_tc_vk_readback({}, {}, VulkanImageDownload::record, &copy) ||
        !sg_tc_vk_flush() || !download.read(pixels.getData(), bytes)) return false;
    if (format == SG_PIXELFORMAT_BGRA8) {
        auto* data = pixels.getData();
        for (size_t i = 0; i < bytes; i += 4) std::swap(data[i], data[i + 2]);
    }
    normalizeWindowCaptureAlpha(pixels.getData(), bytes / 4, false);
    output = std::move(pixels);
    return true;
}
// The shared deferred capture queue still uses the synchronous Vulkan transfer.
// Completion and file encoding follow the ordinary later-update delivery path.
class VulkanWindowCapture final : public WindowCaptureBackend {
public:
    bool start(int, const std::shared_ptr<WindowCaptureBuffer>& image,
               const std::vector<WindowCaptureCrop>& crops,
               const std::shared_ptr<void>&) override {
        if (!vulkanCaptureWindow(*image->pixels)) return false;
        std::call_once(image->prepared, [] {}); // bytes are already normalized
        cropWindowCapture(*image, crops);
        return true;
    }
    PollState poll() override { return PollState::Complete; }
};
} // namespace trussc::internal
