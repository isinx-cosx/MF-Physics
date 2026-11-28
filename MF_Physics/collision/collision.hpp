// collision.hpp — 窄相位碰撞检测与冲量求解（仅头文件）。
//
// 支持**全部形状组合**：圆-圆、圆-多边形、多边形-多边形。
// 盒与三角形都是凸多边形，所以"多边形"这一套覆盖了
// 盒-盒、盒-三角、三角-三角三种配对，不需要为每种组合各写一份。
//
//   早期版本按组合分别实现（circle_obb / circle_triangle / obb_obb），
//   结果是 3 份高度相似的代码 + 漏掉三角-盒、三角-三角这两种组合。
//   统一成"圆 vs 凸多边形"和"凸多边形 vs 凸多边形"之后，
//   组合数从 4 种特例变成 2 条通用路径，新增形状只需提供顶点与法线。
//
// 冲量法的取舍：碰撞瞬间的能量本来就不守恒（除非 e=1），
// 所以这里不做能量修正，只保证**动量守恒**与「不穿透」。

#pragma once

#include <cmath>

#include "../core/body.hpp"
#include "../core/vec.hpp"

namespace mf {

/** 一个凸多边形的顶点数上限（矩形 4、三角形 3）。 */
constexpr int kMaxPolyVerts = 4;

struct Contact {
    Vec2 normal;          ///< 从 A 指向 B 的单位法线
    double penetration;   ///< 穿透深度（> 0 表示重叠）
    /**
     * 接触点（世界坐标）。
     *
     * 为什么需要它：摩擦冲量必须施加在**接触点**上，而不是质心上。
     * 冲量在质心 → 只改变线速度（物体会滑但不转，即"没有滚动"）；
     * 冲量在接触点 → 同时产生力矩 r × J，这才是球会滚、盒子会翻的根源。
     */
    Vec2 point;
    /** 第二接触点（仅多边形-多边形可能有；count 表示实际有几个）。 */
    Vec2 point2 = Vec2{0.0, 0.0};
    int count = 1;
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
        out.point = a.position;
        return true;
    }
    out.normal = d / dist;
    out.penetration = rsum - dist;
    // 接触点在 A 表面上、朝 B 的方向
    out.point = a.position + out.normal * a.shape.radius;
    return true;
}

/** 物体是不是多边形（盒或三角形）。 */
inline bool is_polygon(const Body& b) {
    return b.shape.kind == ShapeKind::Box || b.shape.kind == ShapeKind::Triangle;
}

/**
 * 取物体的世界顶点。返回顶点数（盒 4，三角形 3，圆 0）。
 *
 * 顶点顺序统一为**逆时针**，这样后面的"点在内侧"判定与边法线方向
 * 可以只写一套，不必按形状分支。
 */
inline int shape_vertices(const Body& b, Vec2 out[kMaxPolyVerts]) {
    if (b.shape.kind == ShapeKind::Box) {
        const double hw = b.shape.half_w;
        const double hh = b.shape.half_h;
        const Vec2 local[4] = {{-hw, -hh}, {hw, -hh}, {hw, hh}, {-hw, hh}};
        for (int i = 0; i < 4; ++i) out[i] = b.position + rotate(local[i], b.angle);
        return 4;
    }
    if (b.shape.kind == ShapeKind::Triangle) {
        // tri_vertex 给的顺序是 (-hw,-hh) (hw,-hh) (-hw,hh) —— 已经逆时针
        for (int i = 0; i < 3; ++i) {
            out[i] = b.position + rotate(b.shape.tri_vertex(i), b.angle);
        }
        return 3;
    }
    return 0;
}

/** 多边形的边法线（逆时针顶点 → 外法线朝外）。返回法线数量。 */
inline int polygon_axes(const Body& b, Vec2 out[kMaxPolyVerts]) {
    Vec2 v[kMaxPolyVerts];
    const int n = shape_vertices(b, v);
    for (int i = 0; i < n; ++i) {
        const Vec2 e = v[(i + 1) % n] - v[i];
        // 逆时针多边形的外法线 = 边方向顺时针转 90°
        const Vec2 nrm = Vec2{e.y, -e.x};
        out[i] = normalized(nrm);
    }
    return n;
}

/** 点是否在逆时针凸多边形内（所有边左侧判定）。 */
inline bool point_in_polygon(const Vec2& p, const Vec2 v[kMaxPolyVerts], int n) {
    for (int i = 0; i < n; ++i) {
        if (cross(v[(i + 1) % n] - v[i], p - v[i]) < 0.0) return false;
    }
    return true;
}

/**
 * 圆-凸多边形窄相位（覆盖圆-盒、圆-三角）。
 *
 * 找多边形边界上离圆心最近的点（各边投影取最小），再按
 * "圆心在内 / 在外"决定穿透深度。边的端点由 clamp 覆盖。
 *
 * @param out.normal 约定为**从 A（圆）指向 B（多边形）**
 */
inline bool circle_polygon(const Body& circle, const Body& poly, Contact& out) {
    if (circle.shape.kind != ShapeKind::Circle || !is_polygon(poly)) return false;

    Vec2 v[kMaxPolyVerts];
    const int n = shape_vertices(poly, v);
    if (n == 0) return false;

    const Vec2 c = circle.position;
    double best_d2 = 1e300;
    Vec2 best_p{};

    for (int i = 0; i < n; ++i) {
        const Vec2 a = v[i];
        const Vec2 ab = v[(i + 1) % n] - a;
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

    const bool inside = point_in_polygon(c, v, n);
    const double r = circle.shape.radius;
    if (!inside && best_d2 > r * r) return false;

    const Vec2 dir = best_p - c;  // 圆心 → 表面
    const double dist = std::sqrt(best_d2);
    out.point = best_p;           // 接触点就在多边形表面上
    if (dist <= 1e-12) {
        out.normal = Vec2{1.0, 0.0};  // 完全重合，取确定性方向
        out.penetration = r;
        return true;
    }

    out.normal = dir / dist;                 // 圆 → 多边形
    out.penetration = inside ? r + dist : r - dist;
    return true;
}

/**
 * 凸多边形-凸多边形分离轴（SAT）。覆盖 盒-盒、盒-三角、三角-三角。
 *
 * 只需检查两者**所有边的法线**（盒 4 条、三角 3 条，最多 7 条）：
 * 若某个轴上投影不重叠 → 分离；否则记录重叠最小的轴，
 * 它的重叠量就是 MTV（最小平移向量）。
 *
 * 接触点不计算，只用**线性冲量 + 位置分离**：
 * 本项目没有接触力矩，给多边形单独加力矩会让堆叠瞬间变成翻倒。
 * 代价是盒子/三角形不会自己躺平 —— 好处是用户设定的倾角会稳稳保持。
 *
 * @param out.normal 约定为**从 A 指向 B**
 */
inline bool polygon_polygon(const Body& a, const Body& b, Contact& out) {
    if (!is_polygon(a) || !is_polygon(b)) return false;

    Vec2 va[kMaxPolyVerts];
    Vec2 vb[kMaxPolyVerts];
    const int na = shape_vertices(a, va);
    const int nb = shape_vertices(b, vb);
    if (na < 3 || nb < 3) return false;

    Vec2 axes[2 * kMaxPolyVerts];
    const int naxes = polygon_axes(a, axes) + 0;  // 先取 A 的
    const int nb_axes = polygon_axes(b, axes + naxes);
    const int total = naxes + nb_axes;

    double best_overlap = 1e300;
    Vec2 best_axis{0.0, 1.0};

    for (int k = 0; k < total; ++k) {
        const Vec2 ax = axes[k];
        double a_min = 1e300, a_max = -1e300;
        double b_min = 1e300, b_max = -1e300;
        for (int i = 0; i < na; ++i) {
            const double p = dot(va[i], ax);
            a_min = std::fmin(a_min, p);
            a_max = std::fmax(a_max, p);
        }
        for (int i = 0; i < nb; ++i) {
            const double p = dot(vb[i], ax);
            b_min = std::fmin(b_min, p);
            b_max = std::fmax(b_max, p);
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

    // 接触点：两侧"共面深度顶点"的质心。
    //
    // 为什么不是单纯取最深的那一个顶点：贴面接触（平板躺在斜面上）有两个角
    // 同时接触，只取一个角会把摩擦冲量施加在偏心位置上，产生**假力矩** ——
    // 实测表现为滑块在斜面上越滑越快（能量凭空增加），甚至被甩离斜面。
    // 取同一面上所有深度顶点的质心后，贴面接触的作用点回到面心，力矩自然抵消；
    // 而真正"角先着地"的情况只有一个顶点满足条件，力矩依然存在，照样会翻。
    // ── 生成 1–2 个接触点（沿切向的接触区间两端）────────────────────────
    //
    // 只给一个点的话，贴面接触（平板压平板）的全部冲量都落在一点，
    // 摩擦产生的力矩没有对应的法向反力矩去平衡 —— 实测表现就是
    // 堆叠会慢慢歪、最后倒掉。取两物体在**切向**投影区间的重叠段，
    // 两端各放一个接触点，法向位置取两个接触面的中点，
    // 这就是一个最小可用的接触流形（manifold）。
    //
    // 角先着地时切向重叠段很短 → 自动退化成单点，该翻照样翻。
    Vec2 pa = va[0];
    Vec2 pb = vb[0];
    double best_a = dot(va[0], out.normal);
    double best_b = dot(vb[0], out.normal);
    for (int i = 1; i < na; ++i) {
        const double p = dot(va[i], out.normal);
        if (p > best_a) {
            best_a = p;
            pa = va[i];
        }
    }
    for (int i = 1; i < nb; ++i) {
        const double p = dot(vb[i], out.normal);
        if (p < best_b) {
            best_b = p;
            pb = vb[i];
        }
    }
    (void)pa;
    (void)pb;

    const Vec2 t_axis{-out.normal.y, out.normal.x};

    double a_lo = 1e300, a_hi = -1e300;
    for (int i = 0; i < na; ++i) {
        const double p = dot(va[i], t_axis);
        a_lo = std::fmin(a_lo, p);
        a_hi = std::fmax(a_hi, p);
    }
    double b_lo = 1e300, b_hi = -1e300;
    for (int i = 0; i < nb; ++i) {
        const double p = dot(vb[i], t_axis);
        b_lo = std::fmin(b_lo, p);
        b_hi = std::fmax(b_hi, p);
    }

    const double lo = std::fmax(a_lo, b_lo);
    const double hi = std::fmin(a_hi, b_hi);
    const double n_coord = 0.5 * (best_a + best_b);  // 两个接触面的中点

    if (hi - lo > 1e-3) {
        out.count = 2;
        out.point = t_axis * lo + out.normal * n_coord;
        out.point2 = t_axis * hi + out.normal * n_coord;
    } else {
        out.count = 1;
        const double mid = 0.5 * (lo + hi);
        out.point = t_axis * mid + out.normal * n_coord;
        out.point2 = out.point;
    }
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
 * 静态物体也累加 —— 但 forces_of 对静态体直接返回空，见 world.cpp。
 */
/** 刚体上某点的速度：v + ω × r。二维里 ω × r = (-ω·r_y, ω·r_x)。 */
inline Vec2 point_velocity(const Body& body, const Vec2& r) {
    return body.velocity + Vec2{-body.angular_velocity * r.y, body.angular_velocity * r.x};
}

/**
 * 在接触点施加冲量 J（b 受 +J，a 受 -J）。
 *
 * 关键在 `cross(r, J)` 这一项：冲量偏离质心就会产生角速度变化。
 * 少了它，球永远只滑不滚、盒子永远只推不翻。
 */
inline void apply_contact_impulse(Body& a, Body& b, const Vec2& J, const Vec2& rA,
                                  const Vec2& rB) {
    a.velocity -= J * a.inv_mass();
    a.angular_velocity -= a.inv_inertia() * cross(rA, J);
    b.velocity += J * b.inv_mass();
    b.angular_velocity += b.inv_inertia() * cross(rB, J);
    a.contact_impulse -= J;
    b.contact_impulse += J;
}

/**
 * 滚动阻力：与角速度反向的力矩 M = μr·N·R。
 *
 * 纯滚动的理想刚体没有任何能量损失，球会永远滚下去 —— 与直觉不符。
 * 真实原因是接触区变形，产生一个阻滞力矩。这里以冲量形式施加，
 * 并**限制到不把角速度反号**（阻力只能做负功，不能把球倒着拧回去）。
 */
inline void apply_rolling_resistance(Body& body, double normal_impulse) {
    if (body.shape.kind != ShapeKind::Circle) return;
    const double mu_r = body.material.rolling_resistance;
    const double w = body.angular_velocity;
    if (mu_r <= 0.0 || std::fabs(w) < 1e-9) return;
    const double inertia = body.inertia();
    if (inertia <= 0.0) return;

    const double dw = mu_r * normal_impulse * body.shape.radius / inertia;
    const double mag = std::fmin(std::fabs(w), dw);
    body.angular_velocity -= (w > 0.0 ? mag : -mag);
}

/**
 * 求解一次接触（可能含 1–2 个接触点）。
 *
 * @param correct_position 只有**第一遍**解算该置 true。多遍迭代时位置修正
 *        重复施加会把物体弹开，表现为堆叠整体抖动。
 *
 * 每个接触点独立解算法向与摩擦冲量；两个点各有一份冲量，
 * 它们的力矩方向相反，贴面接触时自然抵消 —— 这正是堆叠能稳住的原因。
 */
inline void resolve_contact(Body& a, Body& b, const Contact& c,
                            bool correct_position = true) {
    const double wA = a.inv_mass();
    const double wB = b.inv_mass();
    const double iA = a.inv_inertia();
    const double iB = b.inv_inertia();
    const double wsum = wA + wB;
    if (wsum <= 0.0 && iA + iB <= 0.0) return;  // 两个都推不动也转不动

    const Vec2 n = c.normal;

    // ① 位置分离（整次接触只做一次）
    if (correct_position && wsum > 0.0) {
        const double corr = c.penetration / wsum;
        a.position -= n * (corr * wA);
        b.position += n * (corr * wB);
    }

    // 恢复系数取两者较小值：一个不弹的球碰一个弹的球，整体不该更弹
    const double e = std::fmin(a.material.restitution, b.material.restitution);

    // 接触面系数的合成规则：
    //   · 对手是**静态景物**（地面/斜面/墙）→ 直接用动态物体自己的系数。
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

    // ② 逐接触点求解
    for (int k = 0; k < c.count; ++k) {
        const Vec2 p = (k == 0) ? c.point : c.point2;
        const Vec2 rA = p - a.position;
        const Vec2 rB = p - b.position;

        // 法向
        double jn = 0.0;
        const Vec2 rv = point_velocity(b, rB) - point_velocity(a, rA);
        const double vn = dot(rv, n);
        if (vn < 0.0) {
            const double rnA = cross(rA, n);
            const double rnB = cross(rB, n);
            const double kn = wsum + iA * rnA * rnA + iB * rnB * rnB;
            if (kn > 0.0) {
                jn = -(1.0 + e) * vn / kn;
                apply_contact_impulse(a, b, n * jn, rA, rB);
            }
        }

        // 切向摩擦（用更新后的相对速度，避免重复计入法向冲量）
        const Vec2 rv2 = point_velocity(b, rB) - point_velocity(a, rA);
        const Vec2 tangent_vec = rv2 - n * dot(rv2, n);
        const double tl = length(tangent_vec);
        if (tl > 1e-9) {
            const Vec2 t = tangent_vec / tl;
            const double rtA = cross(rA, t);
            const double rtB = cross(rB, t);
            const double kt = wsum + iA * rtA * rtA + iB * rtB * rtB;
            if (kt > 0.0) {
                const double need = -dot(rv2, t) / kt;
                const double jt = friction_impulse(need, jn, mu_s, mu_k);
                apply_contact_impulse(a, b, t * jt, rA, rB);
            }
        }

        // 滚动阻力（只对圆有意义）
        if (jn > 0.0) {
            apply_rolling_resistance(a, jn);
            apply_rolling_resistance(b, jn);
        }
    }
}

}  // namespace mf
