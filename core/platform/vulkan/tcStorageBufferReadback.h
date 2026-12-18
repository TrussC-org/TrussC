#pragma once
#include "tcReadback.h"

namespace trussc {
namespace internal {
class VulkanBufferReadback final : public BufferReadbackRequest {
public:
    explicit VulkanBufferReadback(size_t size) : bytes_(size) {}
    ~VulkanBufferReadback() override {
        if (listening_) sg_remove_commit_listener({onCommit, this});
        // Shutdown can drop a request before its first commit. Finish recorded
        // copies before releasing staging, even when callbacks are canceled.
        if (recorded_ && !submitted_) {
            parkWindowPass();
            sg_tc_vk_flush();
        }
        if (submitted_ && status_ == VK_SUCCESS)
            vkWaitForFences(download_.device, 1, &fence_, VK_TRUE, UINT64_MAX);
        if (fence_) vkDestroyFence(download_.device, fence_, nullptr);
    }
    bool start(sg_buffer source) {
        if (!download_.allocate(bytes_.size())) return false;
        VkFenceCreateInfo desc{};
        desc.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        if (vkCreateFence(download_.device, &desc, nullptr, &fence_) != VK_SUCCESS) return false;
        listening_ = sg_add_commit_listener({onCommit, this});
        if (!listening_) return false;
        // Register native work with TrussC's no-draw frame tracking, as Metal does.
        sg_pass pass{};
        pass.compute = true;
        sg_begin_pass(&pass);
        sg_end_pass();
        recorded_ = sg_tc_vk_readback({}, source, record, this);
        return recorded_;
    }
    bool poll() override {
        if (!submitted_) return false;
        if (status_ != VK_SUCCESS) return true;
        const auto status = vkGetFenceStatus(download_.device, fence_);
        if (status == VK_NOT_READY) return false;
        if (status == VK_SUCCESS && download_.read(bytes_.data(), bytes_.size()))
            result = ReadbackResult(std::move(bytes_));
        return true;
    }
private:
    static void record(const void* nativeCommand, const void* nativeSource, void* user) {
        auto& request = *static_cast<VulkanBufferReadback*>(user);
        const auto command = (VkCommandBuffer)nativeCommand;
        const VkBufferCopy copy{0, 0, request.bytes_.size()};
        vkCmdCopyBuffer(command, (VkBuffer)nativeSource, request.download_.staging, 1, &copy);
        request.download_.hostBarrier(command);
    }
    static void onCommit(void* user) {
        auto& request = *static_cast<VulkanBufferReadback*>(user);
        if (request.submitted_) return;
        // Listeners run after sokol submits the copy. A later empty submission
        // fences all earlier work on this queue without borrowing its frame fence.
        VkSubmitInfo submit{};
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        request.status_ = vkQueueSubmit(request.download_.queue, 1, &submit, request.fence_);
        request.submitted_ = true;
    }
    VulkanDownload download_;
    VkFence fence_{};
    VkResult status_ = VK_SUCCESS;
    std::vector<unsigned char> bytes_;
    bool listening_ = false, recorded_ = false, submitted_ = false;
};
} // namespace internal

std::unique_ptr<internal::BufferReadbackRequest> StorageBuffer::readAsyncPlatform() {
    auto request = std::make_unique<internal::VulkanBufferReadback>(size_);
    if (!request->start(buffer_)) return {};
    return request;
}

bool StorageBuffer::readPlatform(void* destination, size_t bytes) {
    internal::VulkanDownload download;
    // Vulkan buffer-copy sizes are multiples of four; public reads may request
    // an arbitrary byte prefix. Allocation size is already a multiple of four.
    const size_t copyBytes = (bytes + 3) & ~size_t(3);
    if (!download.allocate(copyBytes)) return false;
    struct Copy { internal::VulkanDownload& download; size_t size; } copy{download, copyBytes};
    const auto record = [](const void* nativeCommand, const void* nativeSource, void* user) {
        auto& copy = *static_cast<Copy*>(user);
        const auto command = (VkCommandBuffer)nativeCommand;
        const VkBufferCopy region{0, 0, copy.size};
        vkCmdCopyBuffer(command, (VkBuffer)nativeSource, copy.download.staging, 1, &region);
        copy.download.hostBarrier(command);
    };
    return sg_tc_vk_readback({}, buffer_, record, &copy) && sg_tc_vk_flush() && download.read(destination, bytes);
}
} // namespace trussc
