// collision.hpp — 窄相位碰撞检测与冲量求解（仅头文件）。
//
// 只处理**圆-圆**。这是有意的范围控制，不是没做完：
//   · 圆-圆是唯一能把"法线、穿透深度、冲量、摩擦"四件事完整讲清楚的形状，
//     也是教学里 90% 的演示需要的；
//   · 盒-盒要 SAT + 多接触点 + 堆叠稳定性，那是独立的一块工作（Phase 1.4 后半）。
// 盒体目前只与**地面**碰撞（world.cpp 的 resolve_ground），
// 与其它盒/球之间不碰撞 —— 界面上不能假装它碰。
//
// 冲量法的取舍：碰撞瞬间的能量本来就不守恒（除非 e=1），
// 所以这里不做能量修正，只保证**动量守恒**与「不穿透」。

#pragma once

#include <cmath>

#include "../core/body.hpp"
#include "../core/vec.hpp"

namespace mf {

struct Contact {
    Vec2 normal;          ///< 从 A 指向 B 的单位法线
    double penetration;   ///< 穿透深度（> 0 表示重叠）
};

/** 圆-圆窄相位。重叠时返回 true。 */
inline bool circle_circle(const Body& a, const Body& b, Contact& out) {
    if (a.shape.kind != ShapeKind::Circle || b.shape.kind != ShapeKind::Circle) {
        return false;
    }
    const Vec2 d = b.position - a.position;
    const double dist_sq = length_sq(d);
    const double rsum = a.shape.radius + b.shape.radius;
    if (dist_sq >= rsum * rsum) return false;

    const double dist = std::sqrt(dist_sq);
    if (dist <= 1e-12) {
        // 完全重合：法线方向未定义。取 +x 作为确定性的默认方向，
        // 而不是返回随机值 —— 否则同一初始状态会给出不同结果，破坏可复现性。
        out.normal = Vec2{1.0, 0.0};
        out.penetration = rsum;
        return true;
    }
    out.normal = d / dist;
    out.penetration = rsum - dist;
    return true;
}

/**
 * 求解一次接触。
 *
 * 两步：
 *   ① **位置分离**（按逆质量加权）—— 保证下一帧不再重叠，
 *      用位置修正而不是纯冲量，是因为纯冲量在静止堆叠时会持续下沉；
 *   ② **法向冲量 + 切向摩擦冲量** —— 改变速度，恢复系数决定弹起多少。
 *
 * 冲量施加同时累加进 `contact_impulse`，供受力分析显示（平均力 = J / dt）。
 */
inline void resolve_contact(Body& a, Body& b, const Contact& c, double friction) {
    const double wA = a.inv_mass();
    const double wB = b.inv_mass();
    const double wsum = wA + wB;
    if (wsum <= 0.0) return;  // 两个都推不动，交给位置约束（本例没有）

    const Vec2 n = c.normal;

    // ① 位置分离
    const double corr = c.penetration / wsum;
    a.position -= n * (corr * wA);
    b.position += n * (corr * wB);

    // ② 速度求解
    const Vec2 rv = b.velocity - a.velocity;
    const double vn = dot(rv, n);
    if (vn > 0.0) return;  // 已经在分离，不要额外加冲量（否则会"粘"住弹开）

    // 恢复系数取两者较小值：一个不弹的球碰一个弹的球，整体不该更弹
    const double e = std::fmin(a.material.restitution, b.material.restitution);
    const double jn = -(1.0 + e) * vn / wsum;

    a.velocity -= n * (jn * wA);
    b.velocity += n * (jn * wB);
    a.contact_impulse -= n * jn;
    b.contact_impulse += n * jn;

    // 切向摩擦：库仑限幅 |jt| <= μ·jn
    Vec2 tangent = rv - n * vn;
    const double tl = length(tangent);
    if (tl <= 1e-9 || friction <= 0.0) return;

    const Vec2 t = tangent / tl;
    double jt = -dot(rv, t) / wsum;
    const double max_jt = friction * jn;
    jt = clamp(jt, -max_jt, max_jt);

    a.velocity -= t * (jt * wA);
    b.velocity += t * (jt * wB);
    a.contact_impulse -= t * jt;
    b.contact_impulse += t * jt;
}

}  // namespace mf
