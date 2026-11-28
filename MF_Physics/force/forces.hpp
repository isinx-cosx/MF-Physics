// forces.hpp — 受力分解（仅头文件）。
//
// 这个文件的产物**既用于积分，也用于界面上的受力分析图**。
// 两处必须用同一份计算 —— 否则会出现"箭头画的是 A，实际让它动的是 B"，
// 而这正是物理教学软件最不能犯的错。
//
// 地面支持力是一条特殊规则：
//   它不是"计算出来的主动力"，而是**接触约束的反作用**。所以它只在
//   物体贴地时出现，大小取"正好抵消向下合力"的值（不小于 0）。
//   这解释了为什么静止物体 N = G 而不会继续下沉。
//   界面标注为"支持力 N（地面约束）"，不假装它来自弹簧-阻尼模型。

#pragma once

#include <cmath>
#include <vector>

#include "../core/body.hpp"
#include "../core/vec.hpp"

namespace mf {

/** 单个力的条目，用于界面绘制箭头与列表。 */
struct ForceItem {
    const char* name = "";
    const char* label = "";
    Vec2 value;
};

struct ForceReport {
    std::vector<ForceItem> items;
    Vec2 net;
};

/** 地面与物体的接触状态。 */
/**
 * 地面与物体的接触状态。
 *
 * 只描述"地面在哪、开不开" —— **摩擦与恢复系数属于物体**，不在这里。
 * 早期版本把 friction / restitution 放在地面上，后果是所有物体无论材质
 * 都得到同一组系数，「多球弹跳对照」其实从来没生效过。
 */
struct GroundState {
    bool enabled = true;
    double y = 0.0;
};

/**
 * 物体中心到其最低点的竖直距离。
 *
 * ⚠ 已知简化：矩形按**未旋转**的 half_h 计算。物体倾斜时真实接触点在
 * 旋转后的角上，这里会低估或高估。2D 阶段只用于教学演示，
 * Phase 4 上 3D 时应换成支撑点/支撑多边形。
 */
inline double half_height(const Body& b) {
    if (b.shape.kind == ShapeKind::Circle) return b.shape.radius;
    if (b.shape.kind == ShapeKind::Box) {
        // 旋转后的支撑函数：|hw·sinθ| + |hh·cosθ|。
        // 用固定的 half_h 会让转 90° 的板子半个身子陷进地里。
        return std::fabs(b.shape.half_w * std::sin(b.angle)) +
               std::fabs(b.shape.half_h * std::cos(b.angle));
    }
    // 三角形：取**旋转后**最低顶点到中心的竖直距离
    double lowest = 0.0;
    for (int i = 0; i < 3; ++i) {
        const Vec2 v = rotate(b.shape.tri_vertex(i), b.angle);
        if (v.y < lowest) lowest = v.y;
    }
    return -lowest;
}

/** 物体是否与地面接触（含极小的容差，避免浮点抖动导致状态闪烁）。 */
inline bool on_ground(const Body& b, const GroundState& g, double tol = 1e-6) {
    if (!g.enabled) return false;
    return b.position.y - half_height(b) <= g.y + tol;
}

/**
 * 把作用在某物体上的所有力分解出来。
 *
 * @param b        目标物体
 * @param gravity  重力加速度（矢量，通常 (0, -9.81)）
 * @param g        地面状态
 */
inline ForceReport analyze_forces(const Body& b, const Vec2& gravity,
                                  const GroundState& g) {
    ForceReport r;
    r.net = Vec2{0.0, 0.0};
    if (!b.is_dynamic()) {
        // 静态物体不受这些力的"驱动"，但画出来仍然对：它被约束固定，
        // 合外力为零是结论而不是前提。
        return r;
    }

    // ① 重力
    const Vec2 fg = gravity * b.mass;
    r.items.push_back({"gravity", "重力 G", fg});
    r.net += fg;

    // ② 介质阻尼（线性）：F = -c·v，c = 材质阻尼 × 质量
    const double c = b.material.linear_damping * b.mass;
    if (c > 0.0 && length_sq(b.velocity) > 0.0) {
        const Vec2 fd = b.velocity * (-c);
        r.items.push_back({"drag", "空气阻力 f_d", fd});
        r.net += fd;
    }

    // ③ 地面支持力：抵消向下的合力，且不小于 0（地面只能推不能拉）
    const bool grounded = on_ground(b, g);
    double normal_mag = 0.0;
    if (grounded) {
        normal_mag = std::fmax(0.0, -r.net.y);
        if (normal_mag > 0.0) {
            const Vec2 n{0.0, normal_mag};
            r.items.push_back({"normal", "支持力 N（地面约束）", n});
            r.net += n;
        }
    }

    // ④ 摩擦力：只在贴地且有相对滑动时存在；方向与滑动相反
    //
    //    系数用**物体自己的**动摩擦因数 μk —— "你给物体设的 μk 就是它与地面
    //    之间的值"。这比"地面一个值管所有物体"更符合教学直觉，
    //    也是不同材质在同一地面上表现不同的前提。
    if (grounded && normal_mag > 0.0) {
        const double mu_k = b.material.friction_kinetic;

        // 判据用**接触点**的切向速度，不是质心速度。
        // 纯滚动的球质心在飞速前进，但接触点相对地面速度为零，
        // 摩擦力应当为 0 —— 用质心速度会把"滚动"误报成一个 5.89 N 的滑动摩擦，
        // 屏幕上就会出现一个根本没发生的力。
        const Vec2 rc{0.0, -half_height(b)};
        const Vec2 vp = b.velocity +
                        Vec2{-b.angular_velocity * rc.y, b.angular_velocity * rc.x};
        const double vx = vp.x;

        if (mu_k > 0.0 && std::fabs(vx) > 1e-3) {
            const Vec2 f{-mu_k * normal_mag * (vx > 0.0 ? 1.0 : -1.0), 0.0};
            r.items.push_back({"friction", "摩擦力 f（μk·N）", f});
            r.net += f;
        }
    }

    return r;
}

}  // namespace mf
