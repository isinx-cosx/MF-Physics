// core3d/math3d.hpp — 3D 数学：向量、四元数、3×3 矩阵。
//
// 为什么不复用 core/vec.hpp 的 Vec2：3D 的旋转不是"一个角度"，而是四元数 +
// 三轴惯量张量。把 2D 的 Vec2/angle 模板化成 VecN 只会让两边都难读。
//
// 约定：
//   · 四元数 (x, y, z, w)，w 是标量部分
//   · 矩阵**行主序**存储，mat3_mul_vec(M, v) 即 M·v（列向量惯例）
//   · 角度一律弧度

#pragma once

#include <cmath>

namespace mf {
namespace r3 {

struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator-(const Vec3& a) { return {-a.x, -a.y, -a.z}; }
inline Vec3 operator*(const Vec3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3 operator*(double s, const Vec3& a) { return a * s; }
inline Vec3 operator/(const Vec3& a, double s) { return {a.x / s, a.y / s, a.z / s}; }
inline Vec3& operator+=(Vec3& a, const Vec3& b) {
    a.x += b.x;
    a.y += b.y;
    a.z += b.z;
    return a;
}
inline Vec3& operator-=(Vec3& a, const Vec3& b) {
    a.x -= b.x;
    a.y -= b.y;
    a.z -= b.z;
    return a;
}

inline double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

inline double length_sq(const Vec3& a) { return dot(a, a); }
inline double length(const Vec3& a) { return std::sqrt(length_sq(a)); }

/** 零向量返回零向量 —— 与 2D 的 normalized() 保持同一约定，绝不产生 NaN。 */
inline Vec3 normalized(const Vec3& a) {
    const double len = length(a);
    return len > 1e-12 ? a / len : Vec3{};
}

// ── 四元数 ──────────────────────────────────────────────────────────────────

struct Quat {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double w = 1.0;
};

inline Quat operator*(const Quat& a, double s) { return {a.x * s, a.y * s, a.z * s, a.w * s}; }

inline Quat quat_mul(const Quat& a, const Quat& b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
            a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

inline Quat quat_conjugate(const Quat& q) { return {-q.x, -q.y, -q.z, q.w}; }

inline Quat quat_normalized(const Quat& q) {
    const double n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (n < 1e-12) return Quat{};
    return {q.x / n, q.y / n, q.z / n, q.w / n};
}

/** 轴角 → 四元数；轴为零时返回单位四元数。 */
inline Quat quat_from_axis_angle(const Vec3& axis, double angle) {
    const Vec3 u = normalized(axis);
    if (length_sq(u) < 1e-24) return Quat{};
    const double s = std::sin(angle * 0.5);
    return {u.x * s, u.y * s, u.z * s, std::cos(angle * 0.5)};
}

/** 用四元数旋转向量：v' = q v q*（用展开式，少两次四元数乘法）。 */
inline Vec3 quat_rotate(const Quat& q, const Vec3& v) {
    const Vec3 u{q.x, q.y, q.z};
    const Vec3 t = cross(u, v) * 2.0;
    return v + t * q.w + cross(u, t);
}

// ── 3×3 矩阵（行主序）────────────────────────────────────────────────────────

struct Mat3 {
    double m[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
};

inline Mat3 mat3_identity() { return Mat3{}; }

inline Mat3 mat3_from_quat(const Quat& q) {
    const double xx = q.x * q.x;
    const double yy = q.y * q.y;
    const double zz = q.z * q.z;
    const double xy = q.x * q.y;
    const double xz = q.x * q.z;
    const double yz = q.y * q.z;
    const double wx = q.w * q.x;
    const double wy = q.w * q.y;
    const double wz = q.w * q.z;

    Mat3 r;
    r.m[0] = 1.0 - 2.0 * (yy + zz);
    r.m[1] = 2.0 * (xy - wz);
    r.m[2] = 2.0 * (xz + wy);
    r.m[3] = 2.0 * (xy + wz);
    r.m[4] = 1.0 - 2.0 * (xx + zz);
    r.m[5] = 2.0 * (yz - wx);
    r.m[6] = 2.0 * (xz - wy);
    r.m[7] = 2.0 * (yz + wx);
    r.m[8] = 1.0 - 2.0 * (xx + yy);
    return r;
}

inline Mat3 mat3_transpose(const Mat3& a) {
    Mat3 t;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) t.m[i * 3 + j] = a.m[j * 3 + i];
    }
    return t;
}

inline Vec3 mat3_mul_vec(const Mat3& a, const Vec3& v) {
    return {a.m[0] * v.x + a.m[1] * v.y + a.m[2] * v.z,
            a.m[3] * v.x + a.m[4] * v.y + a.m[5] * v.z,
            a.m[6] * v.x + a.m[7] * v.y + a.m[8] * v.z};
}

inline Mat3 mat3_mul(const Mat3& a, const Mat3& b) {
    Mat3 r;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            r.m[i * 3 + j] = a.m[i * 3 + 0] * b.m[0 * 3 + j] +
                             a.m[i * 3 + 1] * b.m[1 * 3 + j] + a.m[i * 3 + 2] * b.m[2 * 3 + j];
        }
    }
    return r;
}

/** R · diag(d) · Rᵀ —— 把主轴惯量搬回世界系。 */
inline Mat3 mat3_rotate_diagonal(const Mat3& rot, const Vec3& d) {
    Mat3 diag;
    diag.m[0] = d.x;
    diag.m[4] = d.y;
    diag.m[8] = d.z;
    return mat3_mul(mat3_mul(rot, diag), mat3_transpose(rot));
}

}  // namespace r3
}  // namespace mf
