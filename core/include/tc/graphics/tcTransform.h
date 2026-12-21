#pragma once

// =============================================================================
// tcTransform.h - global transform / matrix / style stack free functions
// =============================================================================
// Thin free-function wrappers over the default RenderContext's matrix and style
// stack (pushMatrix / translate / rotate / scale / ...). Extracted from TrussC.h
// so lower-level headers (e.g. tcNode.h) can depend on these directly, in
// dependency order, instead of pulling the whole umbrella. Apps include
// <TrussC.h>; this is an internal piece of it.
// =============================================================================

#include "tcMath.h"                        // Vec3, Quaternion, Mat4
#include "tc/graphics/tcRenderContext.h"   // RenderContext + ::trussc::internal::getDefaultContext()
#include "tc/utils/tcAnnotations.h"

namespace trussc {

// ---------------------------------------------------------------------------
// Transformations (delegated to RenderContext)
// ---------------------------------------------------------------------------

// Save matrix to stack
inline void pushMatrix() {
    ::trussc::internal::getDefaultContext().pushMatrix();
}

// Restore matrix from stack
inline void popMatrix() {
    ::trussc::internal::getDefaultContext().popMatrix();
}

// Save style to stack (color, fill/stroke, textAlign, etc.)
inline void pushStyle() {
    ::trussc::internal::getDefaultContext().pushStyle();
}

// Restore style from stack
inline void popStyle() {
    ::trussc::internal::getDefaultContext().popStyle();
}

// ---------------------------------------------------------------------------
// Scoped push / pop (RAII guards)
// ---------------------------------------------------------------------------
// auto m = scopedMatrix();  pushes now and pops at the end of the scope (also
// on an early return); scopedStyle() does the same for pushStyle()/popStyle().
// The guard pops on the RenderContext it pushed on. It can't be copied or
// moved; `auto m = scopedMatrix();` works through guaranteed copy elision.
// pushMatrix()/popMatrix() remain the main form.

class MatrixScope;
class StyleScope;
TC_LUA_SKIP [[nodiscard]] inline MatrixScope scopedMatrix();
TC_LUA_SKIP [[nodiscard]] inline StyleScope scopedStyle();

class [[nodiscard]] TC_LUA_SKIP MatrixScope {
public:
    ~MatrixScope() { if (!internal::frameworkShutdown()) ctx_.popMatrix(); }
    MatrixScope(const MatrixScope&) = delete;
    MatrixScope& operator=(const MatrixScope&) = delete;
    MatrixScope(MatrixScope&&) = delete;
    MatrixScope& operator=(MatrixScope&&) = delete;

private:
    explicit MatrixScope(internal::RenderContext& ctx) : ctx_(ctx) { ctx_.pushMatrix(); }
    friend MatrixScope scopedMatrix();
    internal::RenderContext& ctx_;
};

class [[nodiscard]] TC_LUA_SKIP StyleScope {
public:
    ~StyleScope() { if (!internal::frameworkShutdown()) ctx_.popStyle(); }
    StyleScope(const StyleScope&) = delete;
    StyleScope& operator=(const StyleScope&) = delete;
    StyleScope(StyleScope&&) = delete;
    StyleScope& operator=(StyleScope&&) = delete;

private:
    explicit StyleScope(internal::RenderContext& ctx) : ctx_(ctx) { ctx_.pushStyle(); }
    friend StyleScope scopedStyle();
    internal::RenderContext& ctx_;
};

// pushMatrix() now, popMatrix() when the returned guard goes out of scope
TC_LUA_SKIP [[nodiscard]] inline MatrixScope scopedMatrix() {
    return MatrixScope(::trussc::internal::getDefaultContext());
}

// pushStyle() now, popStyle() when the returned guard goes out of scope
TC_LUA_SKIP [[nodiscard]] inline StyleScope scopedStyle() {
    return StyleScope(::trussc::internal::getDefaultContext());
}

// Reset style to default values (white color, fill enabled, etc.)
inline void resetStyle() {
    ::trussc::internal::getDefaultContext().resetStyle();
}

// Translation
inline void translate(Vec3 pos) {
    ::trussc::internal::getDefaultContext().translate(pos);
}

inline void translate(float x, float y, float z) {
    ::trussc::internal::getDefaultContext().translate(x, y, z);
}

inline void translate(float x, float y) {
    ::trussc::internal::getDefaultContext().translate(x, y);
}

// Z-axis rotation (radians)
inline void rotate(float radians) {
    ::trussc::internal::getDefaultContext().rotate(radians);
}

// X-axis rotation (radians)
inline void rotateX(float radians) {
    ::trussc::internal::getDefaultContext().rotateX(radians);
}

// Y-axis rotation (radians)
inline void rotateY(float radians) {
    ::trussc::internal::getDefaultContext().rotateY(radians);
}

// Z-axis rotation (radians) - explicit
inline void rotateZ(float radians) {
    ::trussc::internal::getDefaultContext().rotateZ(radians);
}

// Rotation in degrees
inline void rotateDeg(float degrees) {
    ::trussc::internal::getDefaultContext().rotateDeg(degrees);
}

inline void rotateXDeg(float degrees) {
    ::trussc::internal::getDefaultContext().rotateXDeg(degrees);
}

inline void rotateYDeg(float degrees) {
    ::trussc::internal::getDefaultContext().rotateYDeg(degrees);
}

inline void rotateZDeg(float degrees) {
    ::trussc::internal::getDefaultContext().rotateZDeg(degrees);
}

// Euler rotation (x, y, z in radians)
// Three floats or a Vec3 compose Rx(x) * Ry(y) * Rz(z), exactly like calling rotateX(x), rotateY(y), then rotateZ(z). This differs from the Y * X * Z convention of Quaternion::fromEuler and Node::setEuler.
inline void rotate(float x, float y, float z) {
    rotateX(x);
    rotateY(y);
    rotateZ(z);
}

inline void rotate(const Vec3& euler) {
    rotate(euler.x, euler.y, euler.z);
}

inline void rotate(const Quaternion& quat) {
    ::trussc::internal::getDefaultContext().rotate(quat);
}

// Euler rotation in degrees
inline void rotateDeg(float x, float y, float z) {
    rotateXDeg(x);
    rotateYDeg(y);
    rotateZDeg(z);
}

inline void rotateDeg(const Vec3& euler) {
    rotateDeg(euler.x, euler.y, euler.z);
}

// Scale (uniform)
inline void scale(float s) {
    ::trussc::internal::getDefaultContext().scale(s);
}

// Scale (non-uniform 2D)
inline void scale(float sx, float sy) {
    ::trussc::internal::getDefaultContext().scale(sx, sy);
}

// Scale (non-uniform 3D)
inline void scale(float sx, float sy, float sz) {
    ::trussc::internal::getDefaultContext().scale(sx, sy, sz);
}

// Get the current transformation matrix
inline Mat4 getMatrix() {
    auto* target = internal::drawingApiTarget();
    return target ? target->currentMatrix : Mat4{};
}
[[deprecated("Use getMatrix() instead. Will be removed in v1.0.0")]]
inline Mat4 getCurrentMatrix() {
    return getMatrix();
}

// Effective uniform scale of the current matrix (max of x/y basis lengths)
inline float getScale() {
    auto* target = internal::drawingApiTarget();
    if (!target) return 0;
    const auto& m = target->currentMatrix.m;
    const float sx = std::sqrt(m[0]*m[0] + m[4]*m[4] + m[8]*m[8]);
    const float sy = std::sqrt(m[1]*m[1] + m[5]*m[5] + m[9]*m[9]);
    return std::max(sx, sy) > 0 ? std::max(sx, sy) : 1;
}

// Reset transformation matrix
inline void resetMatrix() {
    ::trussc::internal::getDefaultContext().resetMatrix();
}

// Multiply the current matrix by `mat` (relative transform, like translate/rotate)
inline void multMatrix(const Mat4& mat) {
    ::trussc::internal::getDefaultContext().multMatrix(mat);
}

// Replace the active target model matrix with `mat`, retaining its camera view
inline void setMatrix(const Mat4& mat) {
    ::trussc::internal::getDefaultContext().setMatrix(mat);
}
[[deprecated("Renamed to setMatrix() (it replaces the current matrix). Will be removed in v1.0.0")]]
inline void loadMatrix(const Mat4& mat) {
    ::trussc::internal::getDefaultContext().setMatrix(mat);
}
[[deprecated("Use getScale() instead. Will be removed in v1.0.0")]]
inline float getCurrentScale() {
    return getScale();
}

} // namespace trussc
