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
/**
 * 用半平面 dot(p, n) <= c 裁剪一条线段（最多 2 个点，原地更新）。
 * 返回裁剪后剩下的点数。
 */
inline int clip_segment(Vec2 pts[2], int n, const Vec2& nrm, double c) {
    Vec2 out[2];
    int k = 0;

    for (int i = 0; i < n; ++i) {
        if (dot(pts[i], nrm) - c <= 0.0) out[k++] = pts[i];
    }
    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;
        const double d0 = dot(pts[i], nrm) - c;
        const double d1 = dot(pts[j], nrm) - c;
        if ((d0 > 0.0) != (d1 > 0.0) && k < 2) {
            const double t = d0 / (d0 - d1);
            out[k++] = pts[i] + (pts[j] - pts[i]) * t;
        }
    }
    for (int i = 0; i < k; ++i) pts[i] = out[i];
    return k;
}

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
    bool best_from_a = true;  // 最小重叠轴属于谁 —— 决定谁是"参考边"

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
            best_from_a = (k < naxes);
        }
    }

    // 方向统一成 A → B，否则位置修正会把两者往同一边推（叠在一起）
    const Vec2 d = b.position - a.position;
    out.normal = dot(d, best_axis) >= 0.0 ? best_axis : best_axis * -1.0;
    out.penetration = best_overlap;

    // ── 接触流形：参考边 + 入射边裁剪 ────────────────────────────────
    //
    // 早先是把两个多边形**整体**投影到切向、取重叠区间的两端，
    // 两个接触点共用同一个法向坐标。方块压在斜面上时这就错了：
    // 方块底边两端的真实深度并不相同，强制放到同一法向平面上，
    // 其中一个点会悬在方块外面，真正起作用的只剩最深的那一个顶点 ——
    // 现象就是"方块用角顶着斜面"，而不是边贴在斜面上。
    //
    // 标准做法（Box2D-lite）：选一条**参考边**，把对面那条最反向的
    // **入射边**按参考边的两个侧平面裁剪，再对每个裁剪点单独算分离量。
    // 这样两个点各自落在真实接触位置上，深度也各自正确。
    const Body& ref = best_from_a ? a : b;
    const Body& inc = best_from_a ? b : a;
    const Vec2 ref_n = best_from_a ? out.normal : out.normal * -1.0;  // 参考体→对方

    Vec2 rverts[kMaxPolyVerts];
    const int nrv = shape_vertices(ref, rverts);
    int ri = 0;
    double best_r = -2.0;
    for (int i = 0; i < nrv; ++i) {
        const Vec2 e = rverts[(i + 1) % nrv] - rverts[i];
        const double dd = dot(normalized(Vec2{e.y, -e.x}), ref_n);
        if (dd > best_r) {
            best_r = dd;
            ri = i;
        }
    }
    const Vec2 r1 = rverts[ri];
    const Vec2 r2 = rverts[(ri + 1) % nrv];

    Vec2 iverts[kMaxPolyVerts];
    const int niv = shape_vertices(inc, iverts);
    int ii = 0;
    double best_i = 2.0;
    for (int i = 0; i < niv; ++i) {
        const Vec2 e = iverts[(i + 1) % niv] - iverts[i];
        const double dd = dot(normalized(Vec2{e.y, -e.x}), ref_n);
        if (dd < best_i) {
            best_i = dd;
            ii = i;
        }
    }

    Vec2 clip[2] = {iverts[ii], iverts[(ii + 1) % niv]};
    int nclip = 2;

    // 把入射边裁到参考边的跨度以内
    const Vec2 t_axis = normalized(r2 - r1);
    nclip = clip_segment(clip, nclip, t_axis * -1.0, -dot(r1, t_axis));
    if (nclip > 0) nclip = clip_segment(clip, nclip, t_axis, dot(r2, t_axis));

    if (nclip == 0) {
        // 数值退化（正好相切）：退回到参考边中点
        out.count = 1;
        out.point = (r1 + r2) * 0.5;
        out.point2 = out.point;
        return true;
    }

    // 逐点算法向分离量：只保留真正穿透的点
    Vec2 kept[2];
    int count = 0;
    for (int i = 0; i < nclip; ++i) {
        if (dot(clip[i] - r1, ref_n) <= 0.0) kept[count++] = clip[i];
    }
    if (count == 0) {
        // SAT 已判定重叠，这里理论不该为空；兜底取最深的那个点
        double deepest = 1e300;
        Vec2 bp = clip[0];
        for (int i = 0; i < nclip; ++i) {
            const double sep = dot(clip[i] - r1, ref_n);
            if (sep < deepest) {
                deepest = sep;
                bp = clip[i];
            }
        }
        kept[0] = bp;
        count = 1;
    }

    out.count = count;
    out.point = kept[0];
    out.point2 = (count > 1) ? kept[1] : kept[0];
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
 * 低速接触不施加恢复。
 *
 * 真实材料的恢复系数随撞击速度下降，静止时趋近 0；这里用速度阈值近似。
 * 不做这件事有两个后果：
 *   ① 静止物体的法向冲量被放大成 (1+e)·mg，受力面板显示的"支持力"
 *      比 mg 大 35%（实测 52.97 N vs 39.24 N）；
 *   ② 静止物体每帧都被弹一下，再被静止阈值压回去，产生肉眼可见的抖动。
 */
constexpr double kRestitutionThreshold = 0.3;  // m/s

inline double restitution_at(double vn, double e) {
    return std::fabs(vn) > kRestitutionThreshold ? e : 0.0;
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
 *
 * @param is_normal 是否为法向冲量。分开记账是为了让受力面板能画出
 *        "垂直接触面的支持力"与"沿接触面的摩擦力"，而不是一个笼统的合力。
 */
inline void apply_contact_impulse(Body& a, Body& b, const Vec2& J, const Vec2& rA,
                                  const Vec2& rB, bool is_normal) {
    a.velocity -= J * a.inv_mass();
    a.angular_velocity -= a.inv_inertia() * cross(rA, J);
    b.velocity += J * b.inv_mass();
    b.angular_velocity += b.inv_inertia() * cross(rB, J);

    a.contact_impulse -= J;
    b.contact_impulse += J;
    if (is_normal) {
        a.contact_normal_impulse -= J;
        b.contact_normal_impulse += J;
    } else {
        a.contact_tangent_impulse -= J;
        b.contact_tangent_impulse += J;
    }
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
    const double e_base = std::fmin(a.material.restitution, b.material.restitution);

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
                jn = -(1.0 + restitution_at(vn, e_base)) * vn / kn;
                apply_contact_impulse(a, b, n * jn, rA, rB, true);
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
                apply_contact_impulse(a, b, t * jt, rA, rB, false);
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
