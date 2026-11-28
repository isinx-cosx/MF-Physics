// integrator.hpp — 时间积分器（仅头文件）。
//
// 为什么默认半隐式欧拉（symplectic Euler）而不是 RK4：
//   · 物理演示里有大量**接触与耗散**（地面碰撞、摩擦），这类系统不是光滑的，
//     高阶方法在这里会退化成一阶精度，却还要多算 4 倍的力；
//   · 半隐式欧拉是**辛**的：长期能量不漂移。自由落体反复弹跳跑了十万步，
//     总能量仍然有界；显式欧拉则会单调发散（越弹越高）。
//   · 便宜。每步只算一次力，正好配固定步长 + 子步细分。
//
// RK4 仍保留，用于光滑无接触的场景（轨道、无阻尼振子），可由调用方选择。

#pragma once

#include <cmath>

#include "../core/vec.hpp"

namespace mf {

enum class IntegratorKind {
    /// 显式欧拉：x += v·h 后再 v += a·h。**不推荐**，仅作教学对照。
    ExplicitEuler = 0,
    /// 半隐式（辛）欧拉：先 v，再用新 v 更新 x。默认。
    SemiImplicit = 1,
    /// 位置 Verlet：位置是唯一真值，速度由相邻位置差反推。二阶精度。
    Verlet = 2,
    /// 经典 RK4：四阶，光滑场景用；有接触时收益消失。
    RK4 = 3,
};

/** 把名字映射成枚举；未知名字返回 false。 */
inline bool integrator_from_name(const char* name, IntegratorKind& out) {
    if (!name) return false;
    struct Pair { const char* n; IntegratorKind k; };
    static const Pair table[] = {
        {"euler", IntegratorKind::ExplicitEuler},
        {"semi_implicit", IntegratorKind::SemiImplicit},
        {"verlet", IntegratorKind::Verlet},
        {"rk4", IntegratorKind::RK4},
    };
    for (const auto& p : table) {
        bool same = true;
        for (int i = 0; p.n[i] || name[i]; ++i) {
            if (p.n[i] != name[i]) { same = false; break; }
        }
        if (same) { out = p.k; return true; }
    }
    return false;
}

/** 名字化输出（诊断用）。 */
inline const char* integrator_name(IntegratorKind k) {
    switch (k) {
        case IntegratorKind::ExplicitEuler: return "euler";
        case IntegratorKind::SemiImplicit: return "semi_implicit";
        case IntegratorKind::Verlet: return "verlet";
        case IntegratorKind::RK4: return "rk4";
    }
    return "semi_implicit";
}

}  // namespace mf
