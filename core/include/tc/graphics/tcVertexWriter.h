#pragma once

// =============================================================================
// tcVertexWriter.h - Vertex writing abstraction for shader integration
// =============================================================================
//
// This file defines the VertexWriter interface that allows draw functions
// to work with both sokol_gl (normal mode) and custom shaders.
//
// =============================================================================

#include "../gpu/tcShaderStream.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace trussc {

// Forward declaration
class Shader;

// The writer classes and shader-stack plumbing below are framework
// internals. Draw functions reach them via internal::getActiveWriter();
// ShaderVertex / PrimitiveType above stay public (shader-authoring API).
namespace internal {

// ---------------------------------------------------------------------------
// VertexWriter interface - abstraction for sokol_gl vs shader drawing
// ---------------------------------------------------------------------------
class VertexWriter {
public:
    virtual ~VertexWriter() = default;
    virtual void begin(PrimitiveType type) = 0;
    virtual void vertex(float x, float y, float z) = 0;
    virtual void texCoord(float u, float v) = 0;
    virtual void color(float r, float g, float b, float a) = 0;
    virtual void end() = 0;
};

// ---------------------------------------------------------------------------
// SglWriter - writes to sokol_gl (default mode)
// ---------------------------------------------------------------------------
class SuppressedWriter : public VertexWriter {
public:
    void begin(PrimitiveType) override {}
    void vertex(float, float, float) override {}
    void texCoord(float, float) override {}
    void color(float, float, float, float) override {}
    void end() override {}
};
VertexWriter& suppressedWriter();

class SglWriter : public VertexWriter {
public:
    void begin(PrimitiveType type) override {
        if (currentTarget().passKind == TargetPassKind::Swapchain && !admitRootSwapchainPass()) return;
        switch (type) {
            case PrimitiveType::Points:        sgl_begin_points(); break;
            case PrimitiveType::Lines:         sgl_begin_lines(); break;
            case PrimitiveType::LineStrip:     sgl_begin_line_strip(); break;
            case PrimitiveType::Triangles:     sgl_begin_triangles(); break;
            case PrimitiveType::TriangleStrip: sgl_begin_triangle_strip(); break;
            case PrimitiveType::Quads:         sgl_begin_quads(); break;
        }
    }

    void vertex(float x, float y, float z) override {
        sgl_v3f(x, y, z);
    }

    void texCoord(float u, float v) override {
        sgl_t2f(u, v);
    }

    void color(float r, float g, float b, float a) override {
        sgl_c4f(r, g, b, a);
    }

    void end() override {
        sgl_end();
    }
};

// ---------------------------------------------------------------------------
// ShaderWriter - writes to custom shader pipeline
// ---------------------------------------------------------------------------
class ShaderWriter : public VertexWriter {
public:
    void begin(PrimitiveType type) override {
        vertices.clear();
        failed = false;
        currentType = type;
        currentU = 0;
        currentV = 0;
        currentR = 1;
        currentG = 1;
        currentB = 1;
        currentA = 1;
    }

    // Preflight expanded geometry before staging or transforming any vertices.
    bool prepare(size_t count, size_t expansion = 1) {
        // Bound (GPU ABI): vertex bytes and worst-case triangle-strip index bytes must fit signed buffer sizes.
        constexpr size_t limit = size_t((std::numeric_limits<int>::max)()) / sizeof(ShaderVertex);
        if (expansion == 0 || count > limit / expansion) {
            reportImportError("Shader", "shader staging size cannot be represented");
            return false;
        }
        try {
            vertices.reserve(count * expansion);
            return true;
        } catch (const std::bad_alloc&) {
            reportImportError("Shader", "shader staging allocation failed");
        } catch (const std::length_error&) {
            reportImportError("Shader", "shader staging size cannot be represented");
        }
        return false;
    }

    void vertex(float x, float y, float z) override {
        if (failed) return;
        ShaderVertex v;
        v.x = x; v.y = y; v.z = z;
        v.u = currentU; v.v = currentV;
        v.r = currentR; v.g = currentG; v.b = currentB; v.a = currentA;
        try {
            // Also bound callers whose vertex count is not known up front.
            constexpr size_t limit = size_t((std::numeric_limits<int>::max)()) / sizeof(ShaderVertex);
            if (vertices.size() >= limit) {
                failed = true;
                reportImportError("Shader", "shader staging size cannot be represented");
                return;
            }
            vertices.push_back(v);
        } catch (const std::bad_alloc&) {
            failed = true;
            reportImportError("Shader", "shader staging allocation failed");
        } catch (const std::length_error&) {
            failed = true;
            reportImportError("Shader", "shader staging size cannot be represented");
        }
    }

    void texCoord(float u, float v) override {
        currentU = u;
        currentV = v;
    }

    void color(float r, float g, float b, float a) override {
        currentR = r;
        currentG = g;
        currentB = b;
        currentA = a;
    }

    void end() override;  // Implemented in tcShader.h (needs Shader class)

    std::vector<ShaderVertex> vertices;
    bool failed = false;
    PrimitiveType currentType = PrimitiveType::Triangles;

private:
    float currentU = 0, currentV = 0;
    float currentR = 1, currentG = 1, currentB = 1, currentA = 1;
};

// ---------------------------------------------------------------------------
// Vertex writers (shared scratch — stateless singletons) and the per-window
// shader-stack / layer-counter / deferred-draw accessors.
// ---------------------------------------------------------------------------
    // A per-module copy is harmless: SglWriter has no state, and ShaderWriter's
    // vertices are scratch that one draw call fills and flushes (begin() to
    // end()) inside a single function.
    inline SglWriter sglWriter;
    inline ShaderWriter shaderWriter;

    // The shader stack, sokol_gl layer counter (sglLayerNext), and the deferred
    // swapchain/FBO draw queues are now PER-WINDOW: they live in WindowContext
    // (tc/app/tcWindowContext.h) and are reached through currentWindowContext().
    // They used to be process globals here — moved so no per-frame draw/record
    // state is shared between windows (each window ticks serially, populating
    // and draining its own queues within one tick).

    inline Shader* getCurrentShader() {
        auto& window = currentWindowContext();
        if (window.shaderStack.empty()) return nullptr;
        const auto& targets = window.shaderScopeTargets;
        if (targets.empty()) return nullptr;
        const auto& scope = targets.back();
        return scope.target == &currentTarget() && scope.token == currentTarget().activation ? window.shaderStack.back() : nullptr;
    }

    inline bool isShaderActive() {
        return getCurrentShader() != nullptr;
    }

    inline void resetShaderStack() {
        auto& window = currentWindowContext();
        for (const auto& scope : window.shaderScopeTargets)
            if (scope.target->activation == scope.token && scope.target->openShaderScopes)
                --scope.target->openShaderScopes;
        window.shaderScopeTargets.clear();
        window.shaderStack.clear();
    }

    inline VertexWriter& getActiveWriter() {
        if (isAutomaticShadowReplay()) return suppressedWriter();
        return isShaderActive() ? static_cast<VertexWriter&>(shaderWriter)
                                : static_cast<VertexWriter&>(sglWriter);
    }
}

} // namespace trussc
