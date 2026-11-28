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
 * 圆-旋转盒（OBB）窄相位。这是「斜块」能被球压住/滑下的前提。
 *
 * 做法：把圆心变换到盒的**局部坐标系**，那里盒是轴对齐的，
 * 于是"最近点"只是一次 clamp；再把法线转回世界坐标。
 * 比直接在世界坐标里算两条边的最短距离简单得多，也不会漏掉角上的情况。
 *
 * @param out.normal 约定为**从 A（圆）指向 B（盒）**，与 circle_circle 一致
 */
inline bool circle_obb(const Body& circle, const Body& box, Contact& out) {
    if (circle.shape.kind != ShapeKind::Circle || box.shape.kind != ShapeKind::Box) {
        return false;
    }

    const double hw = box.shape.half_w;
    const double hh = box.shape.half_h;
    const double r = circle.shape.radius;
    if (!(hw > 0.0) || !(hh > 0.0)) return false;

    // 世界 → 盒的局部（盒逆时针转 angle，故反向旋转 -angle）
    const Vec2 rel = circle.position - box.position;
    const Vec2 local = rotate(rel, -box.angle);

    const Vec2 closest{clamp(local.x, -hw, hw), clamp(local.y, -hh, hh)};
    const Vec2 delta = local - closest;  // 由盒表面指向圆心（局部）
    const double dist_sq = length_sq(delta);

    if (dist_sq > r * r) return false;

    Vec2 n_local;
    double penetration;
    if (dist_sq > 1e-18) {
        const double dist = std::sqrt(dist_sq);
        n_local = delta / dist;
        penetration = r - dist;
    } else {
        // 圆心已在盒内（快速穿透或一开始就叠在一起）：
        // 沿**穿透最浅**的那条轴推出去，否则会把人往盒子里推得更深。
        const double dx = hw - std::fabs(local.x);
        const double dy = hh - std::fabs(local.y);
        if (dx < dy) {
            n_local = Vec2{local.x >= 0.0 ? 1.0 : -1.0, 0.0};
            penetration = r + dx;
        } else {
            n_local = Vec2{0.0, local.y >= 0.0 ? 1.0 : -1.0};
            penetration = r + dy;
        }
    }

    const Vec2 n_world = rotate(n_local, box.angle);  // 盒 → 圆
    out.normal = n_world * -1.0;                      // 翻成 A(圆) → B(盒)
    out.penetration = penetration;
    return true;
}

/** 点是否在三角形内（同向叉积判定）。 */
inline bool point_in_triangle(const Vec2& p, const Vec2 w[3]) {
    const double d1 = cross(w[1] - w[0], p - w[0]);
    const double d2 = cross(w[2] - w[1], p - w[1]);
    const double d3 = cross(w[0] - w[2], p - w[2]);
    const bool neg = (d1 < 0) || (d2 < 0) || (d3 < 0);
    const bool pos = (d1 > 0) || (d2 > 0) || (d3 > 0);
    return !(neg && pos);
}

/**
 * 圆-三角形窄相位。
 *
 * 先找三角形上离圆心最近的点（三条边各投影一次取最小），
 * 再用"圆心在内 / 在外"决定穿透深度。边的端点情况由 clamp 覆盖。
 *
 * @param out.normal 约定为**从 A（圆）指向 B（三角形）**
 */
inline bool circle_triangle(const Body& circle, const Body& tri, Contact& out) {
    if (circle.shape.kind != ShapeKind::Circle ||
        tri.shape.kind != ShapeKind::Triangle) {
        return false;
    }

    Vec2 w[3];
    for (int i = 0; i < 3; ++i) {
        w[i] = tri.position + rotate(tri.shape.tri_vertex(i), tri.angle);
    }

    const Vec2 c = circle.position;
    double best_d2 = 1e300;
    Vec2 best_p{};

    for (int i = 0; i < 3; ++i) {
        const Vec2 a = w[i];
        const Vec2 ab = w[(i + 1) % 3] - a;
        const double len2 = length_sq(ab);
        double t = len2 > 1e-18 ? dot(c - a, ab) / len2 : 0.0;
        t = clamp(t, 0.0, 1.0);
        const Vec2 p = a + ab * t;
        const double d2 = length_sq(c - p);
        if (d2 < best_d2) {
            best_d2 = d2;
            best_p = p;
        }
    }

    const bool inside = point_in_triangle(c, w);
    const double r = circle.shape.radius;
    if (!inside && best_d2 > r * r) return false;

    const Vec2 dir = best_p - c;  // 圆心 → 表面
    const double dist = std::sqrt(best_d2);
    if (dist <= 1e-12) {
        out.normal = Vec2{1.0, 0.0};
        out.penetration = r;
        return true;
    }

    out.normal = dir / dist;                 // 圆 → 三角形
    out.penetration = inside ? r + dist : r - dist;
    return true;
}

/**
 * 盒-盒（两个可旋转矩形）的分离轴（SAT）检测。
 *
 * 二维 OBB 只需检查 **4 条轴**：两个盒子各两条边的法线。
 * 若某个轴上两投影不重叠 → 分离，直接返回；否则记录重叠最小的一条轴，
 * 它的重叠量就是 MTV（最小平移向量）——把两者沿它推开即可。
 *
 * 接触点不计算，只用**线性冲量 + 位置分离**：
 * 本项目目前没有接触力矩（球的接触也不产生自转），
 * 给盒子单独加力矩会让"堆叠"瞬间变成"翻倒"，与其它形状行为不一致。
 * 代价是盒子不会自己躺平 —— 这正是"把盒子转个角度当斜面"能成立的原因：
 * 用户设定的倾角会保持住。
 *
 * @param out.normal 约定为**从 A 指向 B**
 */
inline bool obb_obb(const Body& a, const Body& b, Contact& out) {
    if (a.shape.kind != ShapeKind::Box || b.shape.kind != ShapeKind::Box) return false;

    Vec2 va[4];
    Vec2 vb[4];
    const auto corners = [](const Body& x, Vec2 v[4]) {
        const double hw = x.shape.half_w;
        const double hh = x.shape.half_h;
        const Vec2 local[4] = {{-hw, -hh}, {hw, -hh}, {hw, hh}, {-hw, hh}};
        for (int i = 0; i < 4; ++i) v[i] = x.position + rotate(local[i], x.angle);
    };
    corners(a, va);
    corners(b, vb);

    const Vec2 axes[4] = {
        {std::cos(a.angle), std::sin(a.angle)},
        {-std::sin(a.angle), std::cos(a.angle)},
        {std::cos(b.angle), std::sin(b.angle)},
        {-std::sin(b.angle), std::cos(b.angle)},
    };

    double best_overlap = 1e300;
    Vec2 best_axis{0.0, 1.0};

    for (const auto& ax : axes) {
        double a_min = 1e300, a_max = -1e300;
        double b_min = 1e300, b_max = -1e300;
        for (int i = 0; i < 4; ++i) {
            const double pa = dot(va[i], ax);
            const double pb = dot(vb[i], ax);
            a_min = std::fmin(a_min, pa);
            a_max = std::fmax(a_max, pa);
            b_min = std::fmin(b_min, pb);
            b_max = std::fmax(b_max, pb);
        }
        const double overlap = std::fmin(a_max, b_max) - std::fmax(a_min, b_min);
        if (overlap <= 0.0) return false;  // 找到分离轴
        if (overlap < best_overlap) {
            best_overlap = overlap;
            best_axis = ax;
        }
    }

    // 方向统一成 A → B，否则位置修正会把两者往同一边推（叠在一起）
    const Vec2 d = b.position - a.position;
    out.normal = dot(d, best_axis) >= 0.0 ? best_axis : best_axis * -1.0;
    out.penetration = best_overlap;
    return true;
}

/** 摩擦冲量求解：静摩擦先试"完全粘住"，超出 μs·Jn 才降级为动摩擦 μk。 */
inline double friction_impulse(double need, double jn, double mu_s, double mu_k) {
    if (jn <= 0.0) return 0.0;
    const double max_static = mu_s * jn;
    // 需要的冲量小于静摩擦上限 → 粘住，一点相对滑动都不留
    if (std::fabs(need) <= max_static) return need;
    // 否则按动摩擦因数给，方向与滑动相反
    return (need > 0.0 ? 1.0 : -1.0) * mu_k * jn;
}

/**
 * 求解一次接触。
 *
 * 两步：
 *   ① **位置分离**（按逆质量加权）—— 保证下一帧不再重叠，
 *      用位置修正而不是纯冲量，是因为纯冲量在静止堆叠时会持续下沉；
 *   ② **法向冲量 + 切向摩擦冲量** —— 改变速度，恢复系数决定弹起多少。
 *
 * 摩擦分静/动两段（见 friction_impulse）：μs 决定"能不能粘住"，
 * μk 决定"滑动时受多大阻力"。这是课本模型，不能用单一 μ 糊过去 ——
 * 否则斜面上的物体要么永远不动，要么一放就滑，没有"临界角"这回事。
 *
 * 冲量施加同时累加进 `contact_impulse`，供受力分析显示（平均力 = J / dt）。
 */
inline void resolve_contact(Body& a, Body& b, const Contact& c) {
    const double wA = a.inv_mass();
    const double wB = b.inv_mass();
    const double wsum = wA + wB;
    if (wsum <= 0.0) return;  // 两个都推不动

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

    // 切向摩擦：静摩擦优先，超限才转动摩擦
    Vec2 tangent = rv - n * vn;
    const double tl = length(tangent);
    if (tl <= 1e-9) return;

    const Vec2 t = tangent / tl;
    const double need = -dot(rv, t) / wsum;

    // 接触面系数的合成规则：
    //   · 对手是**静态景物**（地面/斜块/墙）→ 直接用动态物体自己的系数。
    //     理由：景物没有"材质"可言，用户给物体设的 μ 就该是它实际受到的 μ。
    //     早期一律取几何平均，于是 μk=0.10 的球撞上 μk=0.30 的木斜块
    //     实际得到 0.173，加速度对不上课本公式，且用户无从知道为什么。
    //   · 两个**动态**物体相碰 → 几何平均：冰面碰橡胶，
    //     接触面既不是纯冰也不是纯橡胶。
    const bool a_static = wA <= 0.0;
    const bool b_static = wB <= 0.0;
    double mu_s;
    double mu_k;
    if (b_static && !a_static) {
        mu_s = a.material.friction_static;
        mu_k = a.material.friction_kinetic;
    } else if (a_static && !b_static) {
        mu_s = b.material.friction_static;
        mu_k = b.material.friction_kinetic;
    } else {
        mu_s =
            std::sqrt(std::fmax(0.0, a.material.friction_static * b.material.friction_static));
        mu_k =
            std::sqrt(std::fmax(0.0, a.material.friction_kinetic * b.material.friction_kinetic));
    }

    const double jt = friction_impulse(need, jn, mu_s, mu_k);

    a.velocity -= t * (jt * wA);
    b.velocity += t * (jt * wB);
    a.contact_impulse -= t * jt;
    b.contact_impulse += t * jt;
}

}  // namespace mf
