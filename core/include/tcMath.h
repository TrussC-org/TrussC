#pragma once

#include <ostream>

#include <cmath>
#include <algorithm>
#include <random>
#include <span>
#include <optional>
#include <utility>
#include <vector>
#include "tc/utils/tcAnnotations.h"

// =============================================================================
// TrussC Math Library
// =============================================================================

namespace trussc {

// Math constants (TAU as base)
constexpr float TAU = 6.28318530717958647693f;      // Circle constant tau = 2pi
constexpr float HALF_TAU = TAU / 2.0f;              // tau/2 = pi
constexpr float QUARTER_TAU = TAU / 4.0f;           // tau/4 = pi/2
[[deprecated("Use TAU instead. PI = TAU/2, but TAU is more intuitive for rotations.")]]
constexpr float PI = HALF_TAU;

// =============================================================================
// Vec2 - 2D vector
// =============================================================================

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    // Constructors
    Vec2() = default;
    Vec2(float x_, float y_) : x(x_), y(y_) {}
    explicit Vec2(float v) : x(v), y(v) {}
    Vec2(const Vec2&) = default;
    Vec2& operator=(const Vec2&) = default;

    // Setters
    Vec2& set(float x_, float y_) { x = x_; y = y_; return *this; }
    Vec2& set(const Vec2& v) { x = v.x; y = v.y; return *this; }

    // Array access
    float& operator[](int i) { return (&x)[i]; }
    const float& operator[](int i) const { return (&x)[i]; }

    // Arithmetic operators
    Vec2 operator+(const Vec2& v) const { return Vec2(x + v.x, y + v.y); }
    Vec2 operator-(const Vec2& v) const { return Vec2(x - v.x, y - v.y); }
    Vec2 operator*(float s) const { return Vec2(x * s, y * s); }
    Vec2 operator/(float s) const { return Vec2(x / s, y / s); }
    Vec2 operator*(const Vec2& v) const { return Vec2(x * v.x, y * v.y); }
    Vec2 operator/(const Vec2& v) const { return Vec2(x / v.x, y / v.y); }
    Vec2 operator-() const { return Vec2(-x, -y); }

    // Compound assignment operators
    Vec2& operator+=(const Vec2& v) { x += v.x; y += v.y; return *this; }
    Vec2& operator-=(const Vec2& v) { x -= v.x; y -= v.y; return *this; }
    Vec2& operator*=(float s) { x *= s; y *= s; return *this; }
    Vec2& operator/=(float s) { x /= s; y /= s; return *this; }
    Vec2& operator*=(const Vec2& v) { x *= v.x; y *= v.y; return *this; }
    Vec2& operator/=(const Vec2& v) { x /= v.x; y /= v.y; return *this; }

    // Comparison operators
    bool operator==(const Vec2& v) const { return x == v.x && y == v.y; }
    bool operator!=(const Vec2& v) const { return !(*this == v); }

    // Length
    float length() const { return std::sqrt(x * x + y * y); }
    float lengthSquared() const { return x * x + y * y; }

    // Normalize
    Vec2 normalized() const {
        float len = length();
        if (len > 0) return *this / len;
        return Vec2();
    }
    Vec2& normalize() {
        float len = length();
        if (len > 0) { x /= len; y /= len; }
        return *this;
    }

    // Limit
    Vec2& limit(float max) {
        float lenSq = lengthSquared();
        if (lenSq > max * max) {
            *this = normalized() * max;
        }
        return *this;
    }

    // Dot product
    float dot(const Vec2& v) const { return x * v.x + y * v.y; }

    // Cross product (in 2D returns z component as scalar)
    float cross(const Vec2& v) const { return x * v.y - y * v.x; }

    // Distance
    float distance(const Vec2& v) const { return (*this - v).length(); }
    float distanceSquared(const Vec2& v) const { return (*this - v).lengthSquared(); }

    // Angle (radians, counter-clockwise from positive x-axis)
    float angle() const { return std::atan2(y, x); }
    float angle(const Vec2& v) const { return std::atan2(cross(v), dot(v)); }

    // Rotation
    Vec2 rotated(float radians) const {
        float c = std::cos(radians);
        float s = std::sin(radians);
        return Vec2(x * c - y * s, x * s + y * c);
    }
    Vec2& rotate(float radians) {
        *this = rotated(radians);
        return *this;
    }

    // Linear interpolation
    Vec2 lerp(const Vec2& v, float t) const {
        return *this + (v - *this) * t;
    }

    // Perpendicular vector
    Vec2 perpendicular() const { return Vec2(-y, x); }

    // Reflection
    Vec2 reflected(const Vec2& normal) const {
        return *this - normal * 2.0f * dot(normal);
    }

    // Static methods
    static Vec2 fromAngle(float radians, float length = 1.0f) {
        return Vec2(std::cos(radians) * length, std::sin(radians) * length);
    }
};

// Write components in member order, preserving the stream's formatting.
inline std::ostream& operator<<(std::ostream& out, const Vec2& value) {
    out.put('(');
    return out << value.x << ", " << value.y << ')';
}

// Scalar * vector
inline Vec2 operator*(float s, const Vec2& v) { return v * s; }

// =============================================================================
// Vec3 - 3D vector
// =============================================================================

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    // Constructors
    Vec3() = default;
    Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
    explicit Vec3(float v) : x(v), y(v), z(v) {}
    Vec3(const Vec2& v, float z_ = 0.0f) : x(v.x), y(v.y), z(z_) {}
    Vec3(const Vec3&) = default;
    Vec3& operator=(const Vec3&) = default;

    // Setters
    Vec3& set(float x_, float y_, float z_) { x = x_; y = y_; z = z_; return *this; }
    Vec3& set(const Vec3& v) { x = v.x; y = v.y; z = v.z; return *this; }

    // Array access
    float& operator[](int i) { return (&x)[i]; }
    const float& operator[](int i) const { return (&x)[i]; }

    // Arithmetic operators
    Vec3 operator+(const Vec3& v) const { return Vec3(x + v.x, y + v.y, z + v.z); }
    Vec3 operator-(const Vec3& v) const { return Vec3(x - v.x, y - v.y, z - v.z); }
    Vec3 operator*(float s) const { return Vec3(x * s, y * s, z * s); }
    Vec3 operator/(float s) const { return Vec3(x / s, y / s, z / s); }
    Vec3 operator*(const Vec3& v) const { return Vec3(x * v.x, y * v.y, z * v.z); }
    Vec3 operator/(const Vec3& v) const { return Vec3(x / v.x, y / v.y, z / v.z); }
    Vec3 operator-() const { return Vec3(-x, -y, -z); }

    // Compound assignment operators
    Vec3& operator+=(const Vec3& v) { x += v.x; y += v.y; z += v.z; return *this; }
    Vec3& operator-=(const Vec3& v) { x -= v.x; y -= v.y; z -= v.z; return *this; }
    Vec3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
    Vec3& operator/=(float s) { x /= s; y /= s; z /= s; return *this; }
    Vec3& operator*=(const Vec3& v) { x *= v.x; y *= v.y; z *= v.z; return *this; }
    Vec3& operator/=(const Vec3& v) { x /= v.x; y /= v.y; z /= v.z; return *this; }

    // Comparison operators
    bool operator==(const Vec3& v) const { return x == v.x && y == v.y && z == v.z; }
    bool operator!=(const Vec3& v) const { return !(*this == v); }

    // Length
    float length() const { return std::sqrt(x * x + y * y + z * z); }
    float lengthSquared() const { return x * x + y * y + z * z; }

    // Normalize
    Vec3 normalized() const {
        float len = length();
        if (len > 0) return *this / len;
        return Vec3();
    }
    Vec3& normalize() {
        float len = length();
        if (len > 0) { x /= len; y /= len; z /= len; }
        return *this;
    }

    // Limit
    Vec3& limit(float max) {
        float lenSq = lengthSquared();
        if (lenSq > max * max) {
            *this = normalized() * max;
        }
        return *this;
    }

    // Dot product
    float dot(const Vec3& v) const { return x * v.x + y * v.y + z * v.z; }

    // Cross product
    Vec3 cross(const Vec3& v) const {
        return Vec3(
            y * v.z - z * v.y,
            z * v.x - x * v.z,
            x * v.y - y * v.x
        );
    }

    // Distance
    float distance(const Vec3& v) const { return (*this - v).length(); }
    float distanceSquared(const Vec3& v) const { return (*this - v).lengthSquared(); }

    // Linear interpolation
    Vec3 lerp(const Vec3& v, float t) const {
        return *this + (v - *this) * t;
    }

    // Reflection
    Vec3 reflected(const Vec3& normal) const {
        return *this - normal * 2.0f * dot(normal);
    }

    // Convert to Vec2
    Vec2 xy() const { return Vec2(x, y); }
};

// Write components in member order, preserving the stream's formatting.
inline std::ostream& operator<<(std::ostream& out, const Vec3& value) {
    out.put('(');
    return out << value.x << ", " << value.y << ", " << value.z << ')';
}

// Scalar * vector
inline Vec3 operator*(float s, const Vec3& v) { return v * s; }

// =============================================================================
// IVec2 - 2D integer vector
// =============================================================================

struct IVec2 {
    int x = 0;
    int y = 0;

    IVec2() = default;
    IVec2(int x_, int y_) : x(x_), y(y_) {}
    explicit IVec2(int v) : x(v), y(v) {}

    IVec2 operator+(const IVec2& v) const { return IVec2(x + v.x, y + v.y); }
    IVec2 operator-(const IVec2& v) const { return IVec2(x - v.x, y - v.y); }
    IVec2 operator*(int s) const { return IVec2(x * s, y * s); }
    IVec2 operator-() const { return IVec2(-x, -y); }

    IVec2& operator+=(const IVec2& v) { x += v.x; y += v.y; return *this; }
    IVec2& operator-=(const IVec2& v) { x -= v.x; y -= v.y; return *this; }
    IVec2& operator*=(int s) { x *= s; y *= s; return *this; }

    bool operator==(const IVec2& v) const { return x == v.x && y == v.y; }
    bool operator!=(const IVec2& v) const { return !(*this == v); }

    Vec2 toVec2() const { return Vec2((float)x, (float)y); }
};

// Write components in member order, preserving the stream's formatting.
inline std::ostream& operator<<(std::ostream& out, const IVec2& value) {
    out.put('(');
    return out << value.x << ", " << value.y << ')';
}

inline IVec2 operator*(int s, const IVec2& v) { return v * s; }

// =============================================================================
// IVec3 - 3D integer vector
// =============================================================================

struct IVec3 {
    int x = 0;
    int y = 0;
    int z = 0;

    IVec3() = default;
    IVec3(int x_, int y_, int z_) : x(x_), y(y_), z(z_) {}
    explicit IVec3(int v) : x(v), y(v), z(v) {}
    IVec3(const IVec2& v, int z_ = 0) : x(v.x), y(v.y), z(z_) {}

    IVec3 operator+(const IVec3& v) const { return IVec3(x + v.x, y + v.y, z + v.z); }
    IVec3 operator-(const IVec3& v) const { return IVec3(x - v.x, y - v.y, z - v.z); }
    IVec3 operator*(int s) const { return IVec3(x * s, y * s, z * s); }
    IVec3 operator-() const { return IVec3(-x, -y, -z); }

    IVec3& operator+=(const IVec3& v) { x += v.x; y += v.y; z += v.z; return *this; }
    IVec3& operator-=(const IVec3& v) { x -= v.x; y -= v.y; z -= v.z; return *this; }
    IVec3& operator*=(int s) { x *= s; y *= s; z *= s; return *this; }

    bool operator==(const IVec3& v) const { return x == v.x && y == v.y && z == v.z; }
    bool operator!=(const IVec3& v) const { return !(*this == v); }

    Vec3 toVec3() const { return Vec3((float)x, (float)y, (float)z); }
    IVec2 xy() const { return IVec2(x, y); }
};

// Write components in member order, preserving the stream's formatting.
inline std::ostream& operator<<(std::ostream& out, const IVec3& value) {
    out.put('(');
    return out << value.x << ", " << value.y << ", " << value.z << ')';
}

inline IVec3 operator*(int s, const IVec3& v) { return v * s; }

// =============================================================================
// Vec4 - 4D vector (homogeneous coordinates, colors, etc.)
// =============================================================================

struct Vec4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;

    // Constructors
    Vec4() = default;
    Vec4(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}
    explicit Vec4(float v) : x(v), y(v), z(v), w(v) {}
    Vec4(const Vec3& v, float w_ = 1.0f) : x(v.x), y(v.y), z(v.z), w(w_) {}
    Vec4(const Vec2& v, float z_ = 0.0f, float w_ = 1.0f) : x(v.x), y(v.y), z(z_), w(w_) {}
    Vec4(const Vec4&) = default;
    Vec4& operator=(const Vec4&) = default;

    // Setters
    Vec4& set(float x_, float y_, float z_, float w_) { x = x_; y = y_; z = z_; w = w_; return *this; }
    Vec4& set(const Vec4& v) { x = v.x; y = v.y; z = v.z; w = v.w; return *this; }

    // Array access
    float& operator[](int i) { return (&x)[i]; }
    const float& operator[](int i) const { return (&x)[i]; }

    // Arithmetic operators
    Vec4 operator+(const Vec4& v) const { return Vec4(x + v.x, y + v.y, z + v.z, w + v.w); }
    Vec4 operator-(const Vec4& v) const { return Vec4(x - v.x, y - v.y, z - v.z, w - v.w); }
    Vec4 operator*(const Vec4& v) const { return Vec4(x * v.x, y * v.y, z * v.z, w * v.w); }
    Vec4 operator/(const Vec4& v) const { return Vec4(x / v.x, y / v.y, z / v.z, w / v.w); }
    Vec4 operator*(float s) const { return Vec4(x * s, y * s, z * s, w * s); }
    Vec4 operator/(float s) const { return Vec4(x / s, y / s, z / s, w / s); }
    Vec4 operator-() const { return Vec4(-x, -y, -z, -w); }

    // Compound assignment operators
    Vec4& operator+=(const Vec4& v) { x += v.x; y += v.y; z += v.z; w += v.w; return *this; }
    Vec4& operator-=(const Vec4& v) { x -= v.x; y -= v.y; z -= v.z; w -= v.w; return *this; }
    Vec4& operator*=(const Vec4& v) { x *= v.x; y *= v.y; z *= v.z; w *= v.w; return *this; }
    Vec4& operator/=(const Vec4& v) { x /= v.x; y /= v.y; z /= v.z; w /= v.w; return *this; }
    Vec4& operator*=(float s) { x *= s; y *= s; z *= s; w *= s; return *this; }
    Vec4& operator/=(float s) { x /= s; y /= s; z /= s; w /= s; return *this; }

    // Comparison operators
    bool operator==(const Vec4& v) const { return x == v.x && y == v.y && z == v.z && w == v.w; }
    bool operator!=(const Vec4& v) const { return !(*this == v); }

    // Length
    float length() const { return std::sqrt(x * x + y * y + z * z + w * w); }
    float lengthSquared() const { return x * x + y * y + z * z + w * w; }

    // Normalize
    Vec4 normalized() const {
        float len = length();
        if (len > 0) return *this / len;
        return Vec4();
    }
    Vec4& normalize() {
        float len = length();
        if (len > 0) { x /= len; y /= len; z /= len; w /= len; }
        return *this;
    }

    // Dot product
    float dot(const Vec4& v) const { return x * v.x + y * v.y + z * v.z + w * v.w; }

    // Linear interpolation
    Vec4 lerp(const Vec4& v, float t) const {
        return *this + (v - *this) * t;
    }

    // Convert to partial vectors
    Vec2 xy() const { return Vec2(x, y); }
    Vec3 xyz() const { return Vec3(x, y, z); }
};

// Write components in member order, preserving the stream's formatting.
inline std::ostream& operator<<(std::ostream& out, const Vec4& value) {
    out.put('(');
    return out << value.x << ", " << value.y << ", " << value.z << ", " << value.w << ')';
}

// Scalar * vector
inline Vec4 operator*(float s, const Vec4& v) { return v * s; }

// =============================================================================
// Quaternion - 3D rotation representation
// =============================================================================

// Forward declaration for toMatrix()
struct Mat4;

struct Quaternion {
    float w = 1.0f;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    // Constructors
    Quaternion() = default;
    Quaternion(float w_, float x_, float y_, float z_) : w(w_), x(x_), y(y_), z(z_) {}
    Quaternion(const Quaternion&) = default;
    Quaternion& operator=(const Quaternion&) = default;

    // Comparison operators
    bool operator==(const Quaternion& q) const {
        return w == q.w && x == q.x && y == q.y && z == q.z;
    }
    bool operator!=(const Quaternion& q) const { return !(*this == q); }

    // Identity quaternion
    static Quaternion identity() { return Quaternion(); }

    // Create from axis-angle
    static Quaternion fromAxisAngle(const Vec3& axis, float radians) {
        float halfAngle = radians * 0.5f;
        float s = std::sin(halfAngle);
        Vec3 a = axis.normalized();
        return Quaternion(std::cos(halfAngle), a.x * s, a.y * s, a.z * s);
    }

    // Create from Euler angles (pitch=X, yaw=Y, roll=Z).
    // Composition is Ry(yaw) * Rx(pitch) * Rz(roll) — the same Y-X-Z
    // convention Unity uses. toEuler() below is its exact inverse.
    static Quaternion fromEuler(float pitch, float yaw, float roll) {
        float cp = std::cos(pitch * 0.5f);
        float sp = std::sin(pitch * 0.5f);
        float cy = std::cos(yaw * 0.5f);
        float sy = std::sin(yaw * 0.5f);
        float cr = std::cos(roll * 0.5f);
        float sr = std::sin(roll * 0.5f);

        return Quaternion(
            cr * cp * cy + sr * sp * sy,
            cr * sp * cy + sr * cp * sy,
            cr * cp * sy - sr * sp * cy,
            sr * cp * cy - cr * sp * sy
        );
    }
    static Quaternion fromEuler(const Vec3& euler) {
        return fromEuler(euler.x, euler.y, euler.z);
    }

    // Convert to Euler angles (pitch=X, yaw=Y, roll=Z) — the exact inverse of
    // fromEuler's Ry * Rx * Rz composition. (The previous extraction used a
    // different convention's formulas, so fromEuler(toEuler(q)) drifted for
    // compound rotations.) Derived from the rotation matrix of Ry*Rx*Rz:
    //   M12 = -sin(p),  M02 = sin(y)cos(p),  M22 = cos(y)cos(p)
    //   M10 = cos(p)sin(r),  M11 = cos(p)cos(r)
    Vec3 toEuler() const {
        Vec3 euler;

        // Pitch (X)
        float sinp = 2.0f * (w * x - y * z);
        if (std::abs(sinp) >= 0.9999f) {
            // Gimbal lock: pitch = +-90deg, yaw and roll share one degree of
            // freedom — put it all in yaw, set roll to 0.
            euler.x = std::copysign(QUARTER_TAU, sinp);
            euler.y = std::atan2(2.0f * (x * y - w * z), 1.0f - 2.0f * (y * y + z * z));
            euler.z = 0.0f;
            return euler;
        }
        euler.x = std::asin(sinp);

        // Yaw (Y): atan2(M02, M22)
        euler.y = std::atan2(2.0f * (x * z + w * y), 1.0f - 2.0f * (x * x + y * y));

        // Roll (Z): atan2(M10, M11)
        euler.z = std::atan2(2.0f * (x * y + w * z), 1.0f - 2.0f * (x * x + z * z));

        return euler;
    }

    // Convert to 4x4 rotation matrix
    Mat4 toMatrix() const;  // Defined after Mat4

    // Length
    float length() const { return std::sqrt(w * w + x * x + y * y + z * z); }
    float lengthSquared() const { return w * w + x * x + y * y + z * z; }

    // Normalize
    Quaternion normalized() const {
        float len = length();
        if (len > 0) return Quaternion(w / len, x / len, y / len, z / len);
        return Quaternion();
    }
    Quaternion& normalize() {
        float len = length();
        if (len > 0) { w /= len; x /= len; y /= len; z /= len; }
        return *this;
    }

    // Conjugate (inverse for unit quaternions)
    Quaternion conjugate() const { return Quaternion(w, -x, -y, -z); }

    // Quaternion multiplication (rotation composition)
    Quaternion operator*(const Quaternion& q) const {
        return Quaternion(
            w * q.w - x * q.x - y * q.y - z * q.z,
            w * q.x + x * q.w + y * q.z - z * q.y,
            w * q.y - x * q.z + y * q.w + z * q.x,
            w * q.z + x * q.y - y * q.x + z * q.w
        );
    }

    // Rotate a vector
    Vec3 rotate(const Vec3& v) const {
        // q * v * q^-1 (optimized)
        Vec3 qv(x, y, z);
        Vec3 uv = qv.cross(v);
        Vec3 uuv = qv.cross(uv);
        return v + ((uv * w) + uuv) * 2.0f;
    }

    // Spherical linear interpolation
    static Quaternion slerp(const Quaternion& a, const Quaternion& b, float t) {
        float dot = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;

        // If negative dot, negate one quaternion to take shorter path
        Quaternion b2 = b;
        if (dot < 0.0f) {
            b2 = Quaternion(-b.w, -b.x, -b.y, -b.z);
            dot = -dot;
        }

        // If very close, use linear interpolation
        if (dot > 0.9995f) {
            return Quaternion(
                a.w + t * (b2.w - a.w),
                a.x + t * (b2.x - a.x),
                a.y + t * (b2.y - a.y),
                a.z + t * (b2.z - a.z)
            ).normalized();
        }

        float theta = std::acos(dot);
        float sinTheta = std::sin(theta);
        float wa = std::sin((1.0f - t) * theta) / sinTheta;
        float wb = std::sin(t * theta) / sinTheta;

        return Quaternion(
            wa * a.w + wb * b2.w,
            wa * a.x + wb * b2.x,
            wa * a.y + wb * b2.y,
            wa * a.z + wb * b2.z
        );
    }
};

// Write components in member order, preserving the stream's formatting.
inline std::ostream& operator<<(std::ostream& out, const Quaternion& value) {
    out.put('(');
    return out << value.w << ", " << value.x << ", " << value.y << ", " << value.z << ')';
}

// =============================================================================
// Mat3 - 3x3 matrix (for 2D transformations)
// =============================================================================

struct Mat3 {
    float m[9] = {
        1, 0, 0,
        0, 1, 0,
        0, 0, 1
    };

    // Constructors
    Mat3() = default;
    Mat3(float m00, float m01, float m02,
         float m10, float m11, float m12,
         float m20, float m21, float m22) {
        m[0] = m00; m[1] = m01; m[2] = m02;
        m[3] = m10; m[4] = m11; m[5] = m12;
        m[6] = m20; m[7] = m21; m[8] = m22;
    }
    Mat3(const Mat3&) = default;
    Mat3& operator=(const Mat3&) = default;

    // Array access (row, col)
    float& at(int row, int col) { return m[row * 3 + col]; }
    const float& at(int row, int col) const { return m[row * 3 + col]; }

    // Identity matrix
    static Mat3 identity() { return Mat3(); }

    // Translation
    static Mat3 translate(float tx, float ty) {
        return Mat3(
            1, 0, tx,
            0, 1, ty,
            0, 0, 1
        );
    }
    static Mat3 translate(const Vec2& t) { return translate(t.x, t.y); }

    // Rotation (radians)
    static Mat3 rotate(float radians) {
        float c = std::cos(radians);
        float s = std::sin(radians);
        return Mat3(
            c, -s, 0,
            s,  c, 0,
            0,  0, 1
        );
    }

    // Scale
    static Mat3 scale(float sx, float sy) {
        return Mat3(
            sx, 0,  0,
            0,  sy, 0,
            0,  0,  1
        );
    }
    static Mat3 scale(float s) { return scale(s, s); }
    static Mat3 scale(const Vec2& s) { return scale(s.x, s.y); }

    // Matrix multiplication
    Mat3 operator*(const Mat3& other) const {
        Mat3 result;
        for (int row = 0; row < 3; row++) {
            for (int col = 0; col < 3; col++) {
                result.at(row, col) = 0;
                for (int k = 0; k < 3; k++) {
                    result.at(row, col) += at(row, k) * other.at(k, col);
                }
            }
        }
        return result;
    }

    // Vector transformation
    Vec2 operator*(const Vec2& v) const {
        float w = m[6] * v.x + m[7] * v.y + m[8];
        return Vec2(
            (m[0] * v.x + m[1] * v.y + m[2]) / w,
            (m[3] * v.x + m[4] * v.y + m[5]) / w
        );
    }

    Vec3 operator*(const Vec3& v) const {
        return Vec3(
            m[0] * v.x + m[1] * v.y + m[2] * v.z,
            m[3] * v.x + m[4] * v.y + m[5] * v.z,
            m[6] * v.x + m[7] * v.y + m[8] * v.z
        );
    }

    // Transpose
    Mat3 transposed() const {
        return Mat3(
            m[0], m[3], m[6],
            m[1], m[4], m[7],
            m[2], m[5], m[8]
        );
    }

    // Determinant
    float determinant() const {
        return m[0] * (m[4] * m[8] - m[5] * m[7])
             - m[1] * (m[3] * m[8] - m[5] * m[6])
             + m[2] * (m[3] * m[7] - m[4] * m[6]);
    }

    // Inverse
    Mat3 inverted() const {
        float det = determinant();
        if (std::abs(det) < 1e-10f) return Mat3();

        float invDet = 1.0f / det;
        return Mat3(
            (m[4] * m[8] - m[5] * m[7]) * invDet,
            (m[2] * m[7] - m[1] * m[8]) * invDet,
            (m[1] * m[5] - m[2] * m[4]) * invDet,
            (m[5] * m[6] - m[3] * m[8]) * invDet,
            (m[0] * m[8] - m[2] * m[6]) * invDet,
            (m[2] * m[3] - m[0] * m[5]) * invDet,
            (m[3] * m[7] - m[4] * m[6]) * invDet,
            (m[1] * m[6] - m[0] * m[7]) * invDet,
            (m[0] * m[4] - m[1] * m[3]) * invDet
        );
    }

    // Calculate homography matrix from 4 pairs of points
    // Solves H * src = dst
    static Mat3 getHomography(const Vec2 src[4], const Vec2 dst[4]) {
        float a[8][9] = {0};
        for (int i = 0; i < 4; i++) {
            a[i][0] = a[i+4][3] = src[i].x;
            a[i][1] = a[i+4][4] = src[i].y;
            a[i][2] = a[i+4][5] = 1.0f;
            a[i][3] = a[i][4] = a[i][5] = 0.0f;
            a[i+4][0] = a[i+4][1] = a[i+4][2] = 0.0f;
            a[i][6] = -src[i].x * dst[i].x;
            a[i][7] = -src[i].y * dst[i].x;
            a[i][8] = dst[i].x;
            a[i+4][6] = -src[i].x * dst[i].y;
            a[i+4][7] = -src[i].y * dst[i].y;
            a[i+4][8] = dst[i].y;
        }

        // Gaussian elimination
        for (int i = 0; i < 8; i++) {
            int pivot = i;
            for (int j = i + 1; j < 8; j++) {
                if (std::abs(a[j][i]) > std::abs(a[pivot][i])) pivot = j;
            }
            for (int j = 0; j < 9; j++) std::swap(a[i][j], a[pivot][j]);
            
            float d = a[i][i];
            if (std::abs(d) < 1e-10f) return Mat3::identity();
            
            for (int j = 0; j < 9; j++) a[i][j] /= d;
            for (int j = 0; j < 8; j++) {
                if (i != j) {
                    float factor = a[j][i];
                    for (int k = 0; k < 9; k++) a[j][k] -= factor * a[i][k];
                }
            }
        }

        return Mat3(
            a[0][8], a[1][8], a[2][8],
            a[3][8], a[4][8], a[5][8],
            a[6][8], a[7][8], 1.0f
        );
    }
};

// =============================================================================
// Mat4 - 4x4 matrix (for 3D transformations)
// =============================================================================

struct Mat4 {
    float m[16] = {
        1, 0, 0, 0,
        0, 1, 0, 0,
        0, 0, 1, 0,
        0, 0, 0, 1
    };

    // Constructors
    Mat4() = default;
    Mat4(float m00, float m01, float m02, float m03,
         float m10, float m11, float m12, float m13,
         float m20, float m21, float m22, float m23,
         float m30, float m31, float m32, float m33) {
        m[0]  = m00; m[1]  = m01; m[2]  = m02; m[3]  = m03;
        m[4]  = m10; m[5]  = m11; m[6]  = m12; m[7]  = m13;
        m[8]  = m20; m[9]  = m21; m[10] = m22; m[11] = m23;
        m[12] = m30; m[13] = m31; m[14] = m32; m[15] = m33;
    }
    Mat4(const Mat4&) = default;
    Mat4& operator=(const Mat4&) = default;

    // Array access (row, col)
    float& at(int row, int col) { return m[row * 4 + col]; }
    const float& at(int row, int col) const { return m[row * 4 + col]; }

    // Identity matrix
    static Mat4 identity() { return Mat4(); }

    // Convert from 3x3 Homography matrix (for 2D projection)
    static Mat4 fromHomography(const Mat3& h) {
        return Mat4(
            h.m[0], h.m[1], 0.0f, h.m[2],
            h.m[3], h.m[4], 0.0f, h.m[5],
            0.0f,   0.0f,   1.0f, 0.0f,
            h.m[6], h.m[7], 0.0f, h.m[8]
        );
    }

    // Translation
    static Mat4 translate(float tx, float ty, float tz) {
        return Mat4(
            1, 0, 0, tx,
            0, 1, 0, ty,
            0, 0, 1, tz,
            0, 0, 0, 1
        );
    }
    static Mat4 translate(const Vec3& t) { return translate(t.x, t.y, t.z); }

    // X-axis rotation
    static Mat4 rotateX(float radians) {
        float c = std::cos(radians);
        float s = std::sin(radians);
        return Mat4(
            1, 0,  0, 0,
            0, c, -s, 0,
            0, s,  c, 0,
            0, 0,  0, 1
        );
    }

    // Y-axis rotation
    static Mat4 rotateY(float radians) {
        float c = std::cos(radians);
        float s = std::sin(radians);
        return Mat4(
             c, 0, s, 0,
             0, 1, 0, 0,
            -s, 0, c, 0,
             0, 0, 0, 1
        );
    }

    // Z-axis rotation
    static Mat4 rotateZ(float radians) {
        float c = std::cos(radians);
        float s = std::sin(radians);
        return Mat4(
            c, -s, 0, 0,
            s,  c, 0, 0,
            0,  0, 1, 0,
            0,  0, 0, 1
        );
    }

    // Arbitrary axis rotation
    static Mat4 rotate(float radians, const Vec3& axis) {
        Vec3 a = axis.normalized();
        float c = std::cos(radians);
        float s = std::sin(radians);
        float t = 1.0f - c;
        return Mat4(
            t * a.x * a.x + c,       t * a.x * a.y - s * a.z, t * a.x * a.z + s * a.y, 0,
            t * a.x * a.y + s * a.z, t * a.y * a.y + c,       t * a.y * a.z - s * a.x, 0,
            t * a.x * a.z - s * a.y, t * a.y * a.z + s * a.x, t * a.z * a.z + c,       0,
            0, 0, 0, 1
        );
    }

    // Scale
    static Mat4 scale(float sx, float sy, float sz) {
        return Mat4(
            sx, 0,  0,  0,
            0,  sy, 0,  0,
            0,  0,  sz, 0,
            0,  0,  0,  1
        );
    }
    static Mat4 scale(float s) { return scale(s, s, s); }
    static Mat4 scale(const Vec3& s) { return scale(s.x, s.y, s.z); }

    // Matrix multiplication
    Mat4 operator*(const Mat4& other) const {
        Mat4 result;
        for (int row = 0; row < 4; row++) {
            for (int col = 0; col < 4; col++) {
                result.at(row, col) = 0;
                for (int k = 0; k < 4; k++) {
                    result.at(row, col) += at(row, k) * other.at(k, col);
                }
            }
        }
        return result;
    }

    // Vector transformation
    Vec3 operator*(const Vec3& v) const {
        float w = m[12] * v.x + m[13] * v.y + m[14] * v.z + m[15];
        return Vec3(
            (m[0] * v.x + m[1] * v.y + m[2]  * v.z + m[3])  / w,
            (m[4] * v.x + m[5] * v.y + m[6]  * v.z + m[7])  / w,
            (m[8] * v.x + m[9] * v.y + m[10] * v.z + m[11]) / w
        );
    }

    Vec4 operator*(const Vec4& v) const {
        return Vec4(
            m[0]  * v.x + m[1]  * v.y + m[2]  * v.z + m[3]  * v.w,
            m[4]  * v.x + m[5]  * v.y + m[6]  * v.z + m[7]  * v.w,
            m[8]  * v.x + m[9]  * v.y + m[10] * v.z + m[11] * v.w,
            m[12] * v.x + m[13] * v.y + m[14] * v.z + m[15] * v.w
        );
    }

    // Transpose
    Mat4 transposed() const {
        return Mat4(
            m[0], m[4], m[8],  m[12],
            m[1], m[5], m[9],  m[13],
            m[2], m[6], m[10], m[14],
            m[3], m[7], m[11], m[15]
        );
    }

    // Inverse (simple version for affine transformations).
    // Returns identity when |det| < 1e-10. Use tryInvert() when the caller
    // must know whether an inverse exists.
    Mat4 inverted() const {
        Mat4 inv;
        float det = cofactors(inv.m);
        if (std::abs(det) < 1e-10f) return Mat4();

        float invDet = 1.0f / det;
        for (int i = 0; i < 16; i++) {
            inv.m[i] *= invDet;
        }
        return inv;
    }

    // Checked inverse: writes the inverse to `out` and returns true, or
    // returns false (leaving `out` unchanged) when the matrix is degenerate,
    // e.g. a transform with an axis scaled to 0.
    //
    // The test is relative to the matrix scale, not an absolute |det|:
    // |det| is compared against the product of the column lengths
    // (Hadamard's inequality: |det| <= product of column lengths, with
    // equality for orthogonal columns). The ratio does not depend on how
    // much each axis is scaled, so small but valid scales (e.g. 1e-6 on
    // every axis) still invert; it only drops towards 0 when columns
    // become parallel or vanish, i.e. when an axis has collapsed.
    // For an affine matrix (last row 0,0,0,1) only the 3x3 linear part is
    // measured, so a large translation does not lower the ratio.
    // Tolerance 1e-6: float has ~7 significant digits (epsilon ~1.2e-7), so
    // rounding in a collapsed matrix can leave a ratio of a few epsilon.
    // Treat ratios below 1e-6 as numerically degenerate; orthogonal axes
    // stay at ratio 1 regardless of their scale.
    // Double intermediates keep the determinant and cofactors from
    // underflowing/overflowing at valid float scales. inverted() retains
    // its float arithmetic and absolute cutoff for compatibility.
    bool tryInvert(Mat4& out) const {
        const bool affine = m[12] == 0.0f && m[13] == 0.0f && m[14] == 0.0f && m[15] == 1.0f;
        const int rows = affine ? 3 : 4;
        const int cols = affine ? 3 : 4;
        double colProduct = 1.0;
        for (int c = 0; c < cols; c++) {
            double len2 = 0.0;
            for (int r = 0; r < rows; r++) {
                double v = m[r * 4 + c];
                len2 += v * v;
            }
            colProduct *= std::sqrt(len2);
        }
        if (!(colProduct > 0.0) || !std::isfinite(colProduct)) return false;

        double adjugate[16];
        double det = cofactors(adjugate);
        if (!std::isfinite(det) || det == 0.0) return false;
        if (std::abs(det) / colProduct < 1e-6) return false;

        Mat4 inv;
        for (int i = 0; i < 16; i++) {
            inv.m[i] = static_cast<float>(adjugate[i] / det);
            if (!std::isfinite(inv.m[i])) return false;
        }
        out = inv;
        return true;
    }

    // View transformation (lookAt)
    static Mat4 lookAt(const Vec3& eye, const Vec3& target, const Vec3& up) {
        Vec3 f = (target - eye).normalized();
        Vec3 s = f.cross(up).normalized();
        Vec3 u = s.cross(f);
        return Mat4(
            s.x, s.y, s.z, -s.dot(eye),
            u.x, u.y, u.z, -u.dot(eye),
            -f.x, -f.y, -f.z, f.dot(eye),
            0, 0, 0, 1
        );
    }

    // Orthographic projection
    static Mat4 ortho(float left, float right, float bottom, float top, float nearPlane, float farPlane) {
        return Mat4(
            2.0f / (right - left), 0, 0, -(right + left) / (right - left),
            0, 2.0f / (top - bottom), 0, -(top + bottom) / (top - bottom),
            0, 0, -2.0f / (farPlane - nearPlane), -(farPlane + nearPlane) / (farPlane - nearPlane),
            0, 0, 0, 1
        );
    }

    // Perspective projection
    static Mat4 perspective(float fovY, float aspect, float nearPlane, float farPlane) {
        float tanHalfFov = std::tan(fovY / 2.0f);
        return Mat4(
            1.0f / (aspect * tanHalfFov), 0, 0, 0,
            0, 1.0f / tanHalfFov, 0, 0,
            0, 0, -(farPlane + nearPlane) / (farPlane - nearPlane), -2.0f * farPlane * nearPlane / (farPlane - nearPlane),
            0, 0, -1, 0
        );
    }

    // Frustum projection (asymmetric perspective)
    static Mat4 frustum(float left, float right, float bottom, float top, float nearPlane, float farPlane) {
        float w = right - left;
        float h = top - bottom;
        float d = farPlane - nearPlane;
        return Mat4(
            2.0f * nearPlane / w, 0, (right + left) / w, 0,
            0, 2.0f * nearPlane / h, (top + bottom) / h, 0,
            0, 0, -(farPlane + nearPlane) / d, -2.0f * farPlane * nearPlane / d,
            0, 0, -1, 0
        );
    }

private:
    // Cofactor matrix (transposed, i.e. the adjugate) into `inv`; returns
    // the determinant. Shared by inverted() and tryInvert().
    template<typename Scalar>
    Scalar cofactors(Scalar (&inv)[16]) const {
        Scalar a[16];
        for (int i = 0; i < 16; i++) a[i] = m[i];

        inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15]
                 + a[9] * a[7] * a[14] + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
        inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15]
                 - a[9] * a[3] * a[14] - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
        inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15]
                 + a[5] * a[3] * a[14] + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
        inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11]
                 - a[5] * a[3] * a[10] - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];

        inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15]
                 - a[8] * a[7] * a[14] - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
        inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15]
                 + a[8] * a[3] * a[14] + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
        inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15]
                 - a[4] * a[3] * a[14] - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
        inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11]
                 + a[4] * a[3] * a[10] + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];

        inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15]
                 + a[8] * a[7] * a[13] + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
        inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15]
                 - a[8] * a[3] * a[13] - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
        inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15]
                  + a[4] * a[3] * a[13] + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
        inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11]
                  - a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];

        inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14]
                  - a[8] * a[6] * a[13] - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
        inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14]
                  + a[8] * a[2] * a[13] + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
        inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14]
                  - a[4] * a[2] * a[13] - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
        inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10]
                  + a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];


        return a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
    }
};

// =============================================================================
// Quaternion::toMatrix implementation (after Mat4 is defined)
// =============================================================================

inline Mat4 Quaternion::toMatrix() const {
    float xx = x * x, yy = y * y, zz = z * z;
    float xy = x * y, xz = x * z, yz = y * z;
    float wx = w * x, wy = w * y, wz = w * z;

    return Mat4(
        1.0f - 2.0f * (yy + zz), 2.0f * (xy - wz),        2.0f * (xz + wy),        0,
        2.0f * (xy + wz),        1.0f - 2.0f * (xx + zz), 2.0f * (yz - wx),        0,
        2.0f * (xz - wy),        2.0f * (yz + wx),        1.0f - 2.0f * (xx + yy), 0,
        0,                       0,                       0,                       1
    );
}

// =============================================================================
// Utility functions
// =============================================================================

// Degrees to radians
inline float deg2rad(float deg) { return deg * TAU / 360.0f; }

// Radians to degrees
inline float rad2deg(float rad) { return rad * 360.0f / TAU; }

// Clamp
inline float clamp(float value, float min, float max) {
    return std::max(min, std::min(max, value));
}

// Remap value from one range to another
inline float remap(float value, float inMin, float inMax, float outMin, float outMax) {
    return outMin + (outMax - outMin) * ((value - inMin) / (inMax - inMin));
}

// Sign
inline float sign(float value) { return float((value > 0) - (value < 0)); }

// Fractional part
inline float fract(float value) { return value - std::floor(value); }

// Square
inline float sq(float value) { return value * value; }

// Distance (2D)
inline float dist(float x1, float y1, float x2, float y2) {
    float dx = x2 - x1;
    float dy = y2 - y1;
    return std::sqrt(dx * dx + dy * dy);
}

// Distance squared (2D)
inline float distSquared(float x1, float y1, float x2, float y2) {
    float dx = x2 - x1;
    float dy = y2 - y1;
    return dx * dx + dy * dy;
}

// Distance (Vec2)
inline float dist(const Vec2& a, const Vec2& b) { return a.distance(b); }
inline float distSquared(const Vec2& a, const Vec2& b) { return a.distanceSquared(b); }

// Distance (Vec3)
inline float dist(const Vec3& a, const Vec3& b) { return a.distance(b); }
inline float distSquared(const Vec3& a, const Vec3& b) { return a.distanceSquared(b); }

// =============================================================================
// Wrap and angle utilities
// =============================================================================

/// Wrap value within range [min, max) (modulo-like behavior)
/// Unlike clamp, wraps around when exceeding bounds
/// Example: wrap(370, 0, 360) -> 10, wrap(-30, 0, 360) -> 330
inline float wrap(float value, float min, float max) {
    float range = max - min;
    if (range <= 0) return min;
    float result = std::fmod(value - min, range);
    if (result < 0) result += range;
    return result + min;
}

/// Calculate shortest angle difference between two angles (radians)
/// Returns value in range [-TAU/2, TAU/2] (= [-PI, PI])
/// Example: angleDifference(TAU*0.9, TAU*0.1) returns -TAU*0.2 (not TAU*0.8)
inline float angleDifference(float angle1, float angle2) {
    float diff = std::fmod(angle2 - angle1, TAU);
    if (diff > HALF_TAU) diff -= TAU;
    else if (diff < -HALF_TAU) diff += TAU;
    return diff;
}

/// Calculate shortest angle difference between two angles (degrees)
/// Returns value in range [-180, 180]
inline float angleDifferenceDeg(float deg1, float deg2) {
    float diff = std::fmod(deg2 - deg1, 360.0f);
    if (diff > 180.0f) diff -= 360.0f;
    else if (diff < -180.0f) diff += 360.0f;
    return diff;
}

// =============================================================================
// Random numbers
// =============================================================================

namespace internal {
    // Thread-local random number generator. Per module on a Windows hot reload
    // guest, which is harmless: app code seeds and draws from the same copy.
    inline std::mt19937& getRandomEngine() {
        static thread_local std::mt19937 engine(std::random_device{}());
        return engine;
    }
}

// Random number from 0.0 to 1.0
inline float random() {
    std::uniform_real_distribution<float> dist(0.0f, 1.0f);
    return dist(internal::getRandomEngine());
}

// Random number from 0.0 to max
inline float random(float max) {
    std::uniform_real_distribution<float> dist(0.0f, max);
    return dist(internal::getRandomEngine());
}

// Random number from min to max
inline float random(float min, float max) {
    std::uniform_real_distribution<float> dist(min, max);
    return dist(internal::getRandomEngine());
}

// Integer version: random from 0 to max-1
inline int randomInt(int max) {
    std::uniform_int_distribution<int> dist(0, max - 1);
    return dist(internal::getRandomEngine());
}

// Integer version: random from min to max (inclusive)
inline int randomInt(int min, int max) {
    std::uniform_int_distribution<int> dist(min, max);
    return dist(internal::getRandomEngine());
}

// Normally distributed samples; stddev <= 0 returns mean.
// The distribution is local so randomSeed also resets any cached sample.
inline float randomGaussian(float mean, float stddev) {
    if (!(stddev > 0.0f)) return mean;
    std::normal_distribution<float> distribution(mean, stddev);
    return distribution(internal::getRandomEngine());
}

inline float randomGaussian() {
    return randomGaussian(0.0f, 1.0f);
}

template <typename T>
inline void shuffle(std::vector<T>& values) {
    std::shuffle(values.begin(), values.end(), internal::getRandomEngine());
}

// GLSL smoothstep: edge0 must be less than edge1.
inline float smoothstep(float edge0, float edge1, float x) {
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float sigmoid(float x) {
    // This form avoids overflowing exp for large negative inputs.
    if (x >= 0.0f) return 1.0f / (1.0f + std::exp(-x));
    const float e = std::exp(x);
    return e / (1.0f + e);
}

// Float statistics with double accumulation. Variance is population variance.
// Empty inputs return zero (minMax returns {0, 0}).
// Non-owning spans are C++ API; Lua has no corresponding buffer argument.
TC_LUA_SKIP float sum(std::span<const float> values);
TC_LUA_SKIP float mean(std::span<const float> values);
TC_LUA_SKIP float variance(std::span<const float> values);
TC_LUA_SKIP float stddev(std::span<const float> values);
TC_LUA_SKIP std::pair<float, float> minMax(std::span<const float> values);
TC_LUA_SKIP float rms(std::span<const float> values);
// Different lengths produce a warning and return zero.
TC_LUA_SKIP float mse(std::span<const float> a, std::span<const float> b);

// Scalar selection statistics copy the input and ignore NaN. p is in [0, 1].
// Empty/all-NaN input, invalid p, or undefined interpolation returns nullopt.
TC_LUA_SKIP std::optional<float> percentile(std::span<const float> values, double p);
TC_LUA_SKIP std::optional<float> median(std::span<const float> values);
// Half-open [low, high) bins; nonfinite/out-of-range values are not counted.
// Zero bins or nonfinite/unordered bounds return nullopt; empty input gives zeros.
TC_LUA_SKIP std::optional<std::vector<std::size_t>> histogram(
    std::span<const float> values, std::size_t bins, float low, float high);

// Double coefficients preserve the precision of the centered, two-pass fit.
struct TC_LUA_SKIP LineFit {
    double slope = 0.0;
    double intercept = 0.0;
};
// Paired inputs must have equal lengths, at least two points, and finite values.
// Correlation requires nonzero variance in both inputs; fitLine only in x.
TC_LUA_SKIP std::optional<double> correlation(std::span<const float> x, std::span<const float> y);
TC_LUA_SKIP std::optional<LineFit> fitLine(std::span<const float> x, std::span<const float> y);

// Set seed
inline void randomSeed(unsigned int seed) {
    internal::getRandomEngine().seed(seed);
}

} // namespace trussc
