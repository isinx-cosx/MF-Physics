// compute/types.hpp — 跨域共用的数值类型与物理常量。
//
// 为什么单独一个头文件：经典力学只需要 double，但量子力学要**复数**、
// 相对论要**四维矢量**、广义相对论要**度规张量**。这些东西一旦在各域
// 各写一份，量纲与常量就会对不上，而量纲错误是最难查的一类 bug。
//
// 单位约定（重要）：
//   · 引擎内部一律 SI（m / kg / s / rad）。
//   · **但 SI 下的相对论与量子力学是不可演示的** —— c = 3e8 m/s 时，
//     教学尺度的 v/c ≈ 1e-8，γ ≡ 1；h = 6.6e-34 时，宏观尺度的
//     能级间隔小到无法显示。
//   · 所以常量做成**可替换的单位制**（UnitSystem），而不是硬编码。
//     "玩具宇宙"里可以取 c = 10 m/s、ℏ = 1，让效应肉眼可见。

#pragma once

#include <cmath>

namespace mf {
namespace compute {

// ── 复数 ────────────────────────────────────────────────────────────────────
//
// 量子力学的最小需求。故意不引入 <complex>：我们要保证跨编译器逐位一致，
// 而 std::complex 的中间实现细节（多余精度、融合乘加）并不受标准约束。

struct Complex {
    double re = 0.0;
    double im = 0.0;
};

inline Complex make_complex(double re, double im = 0.0) { return Complex{re, im}; }
inline Complex operator+(const Complex& a, const Complex& b) {
    return Complex{a.re + b.re, a.im + b.im};
}
inline Complex operator-(const Complex& a, const Complex& b) {
    return Complex{a.re - b.re, a.im - b.im};
}
inline Complex operator*(const Complex& a, const Complex& b) {
    return Complex{a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re};
}
inline Complex operator*(const Complex& a, double s) { return Complex{a.re * s, a.im * s}; }
inline Complex conj(const Complex& a) { return Complex{a.re, -a.im}; }
inline double modulus_sq(const Complex& a) { return a.re * a.re + a.im * a.im; }

// ── 物理常量与单位制 ────────────────────────────────────────────────────────

struct UnitSystem {
    double c = 299792458.0;        ///< 光速 m/s
    double hbar = 1.054571817e-34; ///< 约化普朗克常数 J·s
    double big_g = 6.67430e-11;    ///< 万有引力常数 m³/(kg·s²)
    double g_earth = 9.80665;      ///< 地表重力 m/s²
    /** 相对论积分的速度上限（|v|/c 的最大值），防止 γ 发散。 */
    double max_beta = 0.999;
};

/** 真实 SI 单位制：经典力学用它。 */
inline UnitSystem si_units() { return UnitSystem{}; }

/**
 * 玩具单位制：相对论 / 量子演示用它。
 *
 * c = 10 m/s、ℏ = 1 —— 于是"0.5c 的飞船"和"能级间隔"都能画在屏幕上。
 * 代价是结果不能直接当真实物理量读，所以必须在界面上明确标注单位制。
 */
inline UnitSystem toy_units() {
    UnitSystem u;
    u.c = 10.0;
    u.hbar = 1.0;
    u.big_g = 1.0;
    u.g_earth = 9.80665;
    return u;
}

/** 洛伦兹因子 γ = 1/√(1−β²)。β 已被 max_beta 钳制，不会发散。 */
inline double lorentz_gamma(double speed, const UnitSystem& u) {
    const double beta = speed / u.c;
    const double b = std::fmin(std::fabs(beta), u.max_beta);
    return 1.0 / std::sqrt(1.0 - b * b);
}

}  // namespace compute
}  // namespace mf
