#pragma once

#include "../utils/tcAnnotations.h"
#include "../utils/tcOnceGate.h"
#include <climits>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace trussc {

class Shader;

// Immutable GPU index buffer for Shader::drawVertices(indices, instanceCount).
// The index type (UInt16 / UInt32) follows the data passed to allocate().
// All operations and destruction belong on the main thread.
class TC_LUA_SKIP IndexBuffer {
public:
    IndexBuffer() = default;
    ~IndexBuffer() { clear(); }
    IndexBuffer(const IndexBuffer&) = delete;
    IndexBuffer& operator=(const IndexBuffer&) = delete;
    IndexBuffer(IndexBuffer&& other) noexcept : warnings_(other.warnings_) { moveFrom(std::move(other)); }
    IndexBuffer& operator=(IndexBuffer&& other) noexcept {
        if (this != &other) { clear(); moveFrom(std::move(other)); }
        return *this;
    }

    bool allocate(const std::vector<uint16_t>& indices) {
        return upload_(indices.data(), indices.size(), sizeof(uint16_t), SG_INDEXTYPE_UINT16);
    }
    bool allocate(const std::vector<uint32_t>& indices) {
        return upload_(indices.data(), indices.size(), sizeof(uint32_t), SG_INDEXTYPE_UINT32);
    }

    // Releases the buffer. Draws already enqueued keep it until the frame is presented.
    void clear() noexcept {
        internal::deferGpuDestroy(buffer_);
        buffer_ = {};
        count_ = 0;
        type_ = SG_INDEXTYPE_NONE;
    }

    bool isAllocated() const { return sg_isvalid() && buffer_.id && sg_query_buffer_state(buffer_) == SG_RESOURCESTATE_VALID; }
    int getCount() const { return count_; }

private:
    friend class Shader; // reads the sokol handle and index type at draw submission
    sg_buffer buffer_ = {};
    int count_ = 0;
    sg_index_type type_ = SG_INDEXTYPE_NONE;
    std::shared_ptr<OnceGate> warnings_ = std::make_shared<OnceGate>(5.0);

    bool upload_(const void* data, size_t count, size_t stride, sg_index_type type) {
        clear();
        if (!sg_isvalid()) { warn("Index buffers are unavailable without an initialized GPU (including headless apps)"); return false; }
        // Bound (representation): sokol counts elements and bytes as int.
        if (!count || count > size_t(INT_MAX) / stride) { warn("Index count must be positive and representable by sokol (INT_MAX bytes)"); return false; }
        sg_buffer_desc desc = {};
        desc.size = count * stride;
        desc.usage.index_buffer = true;
        desc.data = {data, count * stride};
        buffer_ = sg_make_buffer(&desc);
        if (!isAllocated()) { warn("Failed to create index buffer"); clear(); return false; }
        count_ = int(count);
        type_ = type;
        return true;
    }
    void warn(const char* message) {
        if (warnings_->isFirstTime()) logWarning("IndexBuffer") << message;
    }
    void moveFrom(IndexBuffer&& other) {
        warnings_ = other.warnings_;
        buffer_ = std::exchange(other.buffer_, {});
        count_ = std::exchange(other.count_, 0);
        type_ = std::exchange(other.type_, SG_INDEXTYPE_NONE);
    }
};

} // namespace trussc
