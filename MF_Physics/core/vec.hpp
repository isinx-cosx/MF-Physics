// vec.hpp — 二维向量与几何基元（仅头文件，零外部依赖）。
//
// 为什么自研而不引 Eigen / GLM：
//   · 物理内核里 90% 的向量运算只是加减点乘，Eigen 的表达式模板在这里
//     反而拖慢编译、把错误信息埋进模板栈；
//   · 教育定位要求「打开头文件就能看懂」；
//   · Phase 1–3 不需要任何线性代数库。
//
// 维度策略：本文件**只有 Vec2**。
// 不要试图用 Vec3 + z=0 来做 2D —— 二维转动是标量（角度、角速度、角加速度），
// 三维转动是伪向量（需要惯量张量 + 四元数），二者在数学上不是同一个东西。
// 用 z=0 硬统一，到 Phase 4 会撞上「角速度到底是标量还是向量」的硬墙。
// 届时应新增 Vec3 / Body3D / World3D，而不是改造这里。

#pragma once

#include <cmath>

namespace mf {

/** 统一容差。物理量的量级从 1e-3（微米）到 1e12（天文单位），
 *  绝对容差不可靠，比较时优先用相对容差。 */
constexpr double kEpsilon = 1e-12;
constexpr double kPi = 3.14159265358979323846;

struct Vec2 {
    double x = 0.0;
    double y = 0.0;

    Vec2() = default;
    Vec2(double x_, double y_) : x(x_), y(y_) {}

    Vec2 operator+(const Vec2& o) const { return {x + o.x, y + o.y}; }
    Vec2 operator-(const Vec2& o) const { return {x - o.x, y - o.y}; }
    Vec2 operator-() const { return {-x, -y}; }
    Vec2 operator*(double s) const { return {x * s, y * s}; }
    Vec2 operator/(double s) const { return {x / s, y / s}; }

    Vec2& operator+=(const Vec2& o) { x += o.x; y += o.y; return *this; }
    Vec2& operator-=(const Vec2& o) { x -= o.x; y -= o.y; return *this; }
    Vec2& operator*=(double s) { x *= s; y *= s; return *this; }
    Vec2& operator/=(double s) { x /= s; y /= s; return *this; }

    bool operator==(const Vec2& o) const { return x == o.x && y == o.y; }
    bool operator!=(const Vec2& o) const { return !(*this == o); }
};

// ── 自由函数 ────────────────────────────────────────────────────────────────
//
// 点乘/叉乘做成自由函数而不是成员：这样 `dot(a, b)` 与数学记号一致，
// 也不会出现 `a.dot(b)` / `a.dot_product(b)` 这类命名分歧。

inline Vec2 operator*(double s, const Vec2& v) { return {v.x * s, v.y * s}; }

inline double dot(const Vec2& a, const Vec2& b) { return a.x * b.x + a.y * b.y; }

/** 二维叉乘：返回标量（平行四边形有向面积）。
 *  用在角动量、力矩、冲量力臂上 —— τ = r × F 在二维退化为标量。 */
inline double cross(const Vec2& a, const Vec2& b) { return a.x * b.y - a.y * b.x; }

/** 标量 × 向量 的叉乘：cross(ω, r) —— 二维转动的线速度公式 v = ω × r。 */
inline Vec2 cross(double s, const Vec2& v) { return {-s * v.y, s * v.x}; }

/** 向量 × 标量 的叉乘：cross(r, ω)。注意与上面符号相反。 */
inline Vec2 cross(const Vec2& v, double s) { return {s * v.y, -s * v.x}; }

inline double length_sq(const Vec2& v) { return v.x * v.x + v.y * v.y; }
inline double length(const Vec2& v) { return std::sqrt(length_sq(v)); }

inline double distance(const Vec2& a, const Vec2& b) { return length(b - a); }
inline double distance_sq(const Vec2& a, const Vec2& b) { return length_sq(b - a); }

/** 单位化。零向量返回零向量（而不是 NaN）—— 静默污染是物理引擎最难查的 bug。 */
inline Vec2 normalized(const Vec2& v) {
    const double L = length(v);
    return L > kEpsilon ? v / L : Vec2{0.0, 0.0};
}

/** 逆时针旋转 90°。 */
inline Vec2 perp(const Vec2& v) { return {-v.y, v.x}; }

/** 绕原点逆时针旋转 radians 弧度。 */
inline Vec2 rotate(const Vec2& v, double radians) {
    const double c = std::cos(radians);
    const double s = std::sin(radians);
    return {v.x * c - v.y * s, v.x * s + v.y * c};
}

/** 从 +x 轴到 v 的极角，范围 (-π, π]。 */
inline double angle_of(const Vec2& v) { return std::atan2(v.y, v.x); }

/** 把角度规范到 (-π, π]。角度积分会无限增长，周期性事件（如摆过顶点）
 *  必须用规范角判断，否则长跑后精度被吃掉。 */
inline double wrap_angle(double a) {
    while (a > kPi) a -= 2.0 * kPi;
    while (a <= -kPi) a += 2.0 * kPi;
    return a;
}

inline bool is_finite(const Vec2& v) {
    return std::isfinite(v.x) && std::isfinite(v.y);
}

inline bool nearly_equal(const Vec2& a, const Vec2& b, double eps = 1e-9) {
    return std::fabs(a.x - b.x) <= eps && std::fabs(a.y - b.y) <= eps;
}

inline double clamp(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

}  // namespace mf
