// core3d/world3d.hpp — 3D 刚体世界（平面接触 + 球-球 + 球-盒）。
//
// 与 2D 引擎的关系：**独立实现，不共享求解器**。2D 那条线已经稳定（69 项测试），
// 把它模板化成 VecN 会同时拖累两边。共享的是 compute/ 地基层与材质语义。
//
// 转动用**完整的主轴惯量张量**，不是标量近似：
//   标量惯量在立方体上看着还行，但斜放的盒子会以错误的角速度翻滚，
//   而这种错误在画面上"看着像物理"，很难被发现。
//
// 接触类型（当前阶段）：
//   平面（地面 / 天花板）  —— 球按最低点、盒子按 8 个顶点逐个判
//   球-球                  —— 解析
//   球-盒（OBB）           —— 变换到盒子局部空间取最近点
//   盒-盒（OBB）           —— SAT 15 轴 + 入射顶点法生成多点流形
//   尚未实现：盒-盒的精确裁剪流形（当前按顶点近似）、胶囊、凸包

#pragma once

#include "math3d.hpp"

#include <cmath>
#include <cstddef>
#include <vector>

namespace mf {
namespace r3 {

// CircleTrack（三维圆形内轨）：竖直平面（xy 平面）内的圆环，球只从**内侧**接触。
enum class Shape3D { Sphere, Box, CircleTrack };

struct Body3D {
    Shape3D shape = Shape3D::Sphere;
    Vec3 position{};
    Vec3 velocity{};
    Quat orientation{};
    Vec3 angular_velocity{};

    double radius = 0.5;      ///< Sphere / CircleTrack 用
    Vec3 half{0.5, 0.5, 0.5}; ///< Box 半尺寸
    /// 仅 CircleTrack：弧段（xy 平面，从 +x 逆时针，弧度）。默认整圈。
    double arc_start = 0.0;
    double arc_sweep = 6.283185307179586;

    double mass = 1.0;
    Vec3 inertia_body{0.4, 0.4, 0.4}; ///< 主轴惯量（体坐标系）

    double restitution = 0.2;
    /// 角速度阻尼（1/s）。真实球体停下靠滚动阻力，不是靠滑动摩擦 ——
    /// 没有它，纯滚动是不耗能的，球会一直滚下去。
    double angular_damping = 1.8;
    double friction_static = 0.6;
    double friction_kinetic = 0.4;

    bool is_static = false;
    int id = 0;

    double inv_mass() const { return is_static ? 0.0 : 1.0 / mass; }

    Mat3 inertia_world() const {
        return mat3_rotate_diagonal(mat3_from_quat(orientation), inertia_body);
    }

    Mat3 inv_inertia_world() const {
        if (is_static) {
            Mat3 z;
            for (int i = 0; i < 9; ++i) z.m[i] = 0.0;
            return z;
        }
        const Vec3 inv{1.0 / inertia_body.x, 1.0 / inertia_body.y, 1.0 / inertia_body.z};
        return mat3_rotate_diagonal(mat3_from_quat(orientation), inv);
    }
};

/** 球：I = 2/5 m r²（各轴相同）。 */
inline Body3D make_sphere(double x, double y, double z, double radius, double mass) {
    Body3D b;
    b.shape = Shape3D::Sphere;
    b.position = {x, y, z};
    b.radius = radius;
    b.mass = mass;
    const double i = 0.4 * mass * radius * radius;
    b.inertia_body = {i, i, i};
    return b;
}

/** 长方体：I_x = m/3·(h_y² + h_z²)（h 为半尺寸）。 */
inline Body3D make_box(double x, double y, double z, const Vec3& half, double mass) {
    Body3D b;
    b.shape = Shape3D::Box;
    b.position = {x, y, z};
    b.half = half;
    b.mass = mass;
    b.inertia_body = {mass / 3.0 * (half.y * half.y + half.z * half.z),
                      mass / 3.0 * (half.x * half.x + half.z * half.z),
                      mass / 3.0 * (half.x * half.x + half.y * half.y)};
    return b;
}

/**
 * 三维圆形内轨（竖直平面 xy 内的圆环）。静止物体。
 * 球心轨迹半径为 radius − 球半径。
 */
inline Body3D make_track(double x, double y, double z, double radius) {
    Body3D b;
    b.shape = Shape3D::CircleTrack;
    b.position = {x, y, z};
    b.radius = radius;
    b.mass = 1.0;
    b.is_static = true;
    return b;
}

class World3D {
public:
    Vec3 gravity{0.0, -9.81, 0.0};

    bool ground_enabled = true;
    double ground_y = 0.0;
    double ground_friction = 0.6;
    double ground_restitution = 0.2;

    bool ceiling_enabled = false;
    double ceiling_y = 10.0;

    std::vector<Body3D> bodies;

    int add_body(Body3D b) {
        b.id = next_id_++;
        bodies.push_back(b);
        return b.id;
    }

    void reset() {
        bodies.clear();
        next_id_ = 1;
    }

    /** 固定步长推进；substeps 用来压低穿透。 */
    void step(double dt, int substeps = 4) {
        if (!(dt > 0.0)) return;
        if (substeps < 1) substeps = 1;
        const double h = dt / static_cast<double>(substeps);

        for (int s = 0; s < substeps; ++s) {
            integrate(h);
            std::vector<Contact> contacts;
            build_contacts(contacts);
            for (int it = 0; it < kSolverIterations; ++it) {
                for (Contact& c : contacts) solve(c, it == 0);
            }
            solve_tracks();
        }
    }

    /**
     * 三维圆形内轨求解（内轨模型，与二维 circle_track 同一套约定）：
     *   · 动态球体的球心在 xy 平面内到圆心距离 = radius − 球半径 时贴壁；
     *   · 只有"向外顶"（vn > 0）才算接触 —— 球在斜面上滑向切点时不会被提前拽上圆；
     *   · 接触时球被推回圆内（位置投影），去掉外向径向速度（向心力的来源），
     *     并按轨道自身的摩擦系数施加切向摩擦（球会滚）；
     *   · 弧段之外不接触（"断开处"球自然飞出）；
     *   · 贴壁时把球约束在轨道平面 z = 圆心 z 上（环形槽的约束）。
     */
    void solve_tracks() {
        for (Body3D& t : bodies) {
            if (t.shape != Shape3D::CircleTrack) continue;
            const double R = t.radius;
            for (Body3D& b : bodies) {
                if (b.is_static || b.shape != Shape3D::Sphere) continue;
                const double dx = b.position.x - t.position.x;
                const double dy = b.position.y - t.position.y;
                const double dz = b.position.z - t.position.z;
                const double rho = std::sqrt(dx * dx + dy * dy);
                if (rho <= 1e-12) continue;
                // 只在圆环**内侧**接触（内轨）；圆环是一条曲线，不是管道
                if (rho >= R) continue;
                const double r_in = R - b.radius;
                if (r_in <= 0.0) continue;
                // 到圆环曲线的距离：环上最近点（rho=R 处）到球心的向量
                const Vec3 e{(rho - R) * (dx / rho), (rho - R) * (dy / rho), dz};
                const double dist = length(e);
                if (dist >= b.radius) continue;   // 没碰到线
                if (dist < 1e-12) continue;
                const Vec3 n = e * (1.0 / dist);  // 环上最近点 → 球心（指向圆心一侧）
                // 只有向外顶（沿 −n 压向圆环）才算接触
                const double vout = -dot(b.velocity, n);
                if (vout <= 0.0) continue;
                {
                    double rel = std::atan2(dy, dx) - t.arc_start;
                    const double two_pi = 2.0 * 3.14159265358979323846;
                    while (rel < 0.0) rel += two_pi;
                    while (rel >= two_pi) rel -= two_pi;
                    if (rel > t.arc_sweep) continue;
                }
                // 位置修正：把球推离圆环（沿 n 指向圆心一侧）
                b.position += n * (b.radius - dist);
                // 法向冲量：去掉压向圆环的速度分量
                double jn = 0.0;
                {
                    const double v2 = -dot(b.velocity, n);
                    if (v2 > 0.0) {
                        jn = b.mass * v2;
                        b.velocity += n * v2;
                    }
                }
                // 切向摩擦：接触点在球的 −n 一侧（朝圆环）；用轨道自身的摩擦系数
                if (jn > 0.0) {
                    const Vec3 rc = n * (-b.radius);
                    const Vec3 vc = b.velocity + cross(b.angular_velocity, rc);
                    const Vec3 tau{-dy / rho, dx / rho, 0.0};   // 圆周切向（逆时针）
                    const double vt = dot(vc, tau);
                    const Vec3 rcxt = cross(rc, tau);
                    const double k = b.inv_mass() +
                                     dot(rcxt, mat3_mul_vec(b.inv_inertia_world(), rcxt));
                    if (k > 1e-12) {
                        double jt = -vt / k;
                        const double maxj = t.friction_kinetic * jn;
                        if (jt > maxj) jt = maxj;
                        if (jt < -maxj) jt = -maxj;
                        const Vec3 imp = tau * jt;
                        b.velocity += imp * b.inv_mass();
                        b.angular_velocity +=
                            mat3_mul_vec(b.inv_inertia_world(), cross(rc, imp));
                    }
                }
            }
        }
    }

    bool all_finite() const {
        for (const Body3D& b : bodies) {
            if (!std::isfinite(b.position.x) || !std::isfinite(b.position.y) ||
                !std::isfinite(b.position.z) || !std::isfinite(b.velocity.x) ||
                !std::isfinite(b.velocity.y) || !std::isfinite(b.velocity.z) ||
                !std::isfinite(b.angular_velocity.x) || !std::isfinite(b.angular_velocity.y) ||
                !std::isfinite(b.angular_velocity.z) || !std::isfinite(b.orientation.w)) {
                return false;
            }
        }
        return true;
    }

    double kinetic_energy() const {
        double e = 0.0;
        for (const Body3D& b : bodies) {
            if (b.is_static) continue;
            e += 0.5 * b.mass * length_sq(b.velocity);
            const Mat3 iw = b.inertia_world();
            e += 0.5 * dot(b.angular_velocity, mat3_mul_vec(iw, b.angular_velocity));
        }
        return e;
    }

    /**
     * 接触点。
     *
     * 法线不变量：normal 一律由 b 指向 a（b 为 -1 表示平面时由平面指向刚体）。
     * 这条约定必须靠测试强制，不能只写在注释里 —— 已经因为它踩过两次：
     * 球-球直接穿透、盒-盒顶盒被压穿。
     */
    struct Contact {
        int a = -1;
        int b = -1;
        Vec3 point{};
        Vec3 normal{};
        double penetration = 0.0;
        double friction = 0.5;
        double restitution = 0.2;
    /// 角速度阻尼（1/s）。真实球体停下靠滚动阻力，不是靠滑动摩擦 ——
    /// 没有它，纯滚动是不耗能的，球会一直滚下去。
    double angular_damping = 1.8;
    };

    /** 测试与调试用：当前这一步会产生哪些接触（不推进状态）。 */
    std::vector<Contact> contacts() {
        std::vector<Contact> out;
        build_contacts(out);
        return out;
    }

private:
    static constexpr int kSolverIterations = 6;

    int next_id_ = 1;

    void apply_impulse(Body3D& b, const Vec3& r, const Vec3& j) const {
        if (b.is_static) return;
        b.velocity += j * b.inv_mass();
        b.angular_velocity += mat3_mul_vec(b.inv_inertia_world(), cross(r, j));
    }

    /** 沿 n 的等效质量倒数 1/k。 */
    double effective_mass(const Body3D& a, const Body3D* b, int body_a, int body_b,
                          const Contact& c) const {
        (void)body_a;
        (void)body_b;
        double k = a.inv_mass();
        const Vec3 ra = c.point - a.position;
        const Vec3 ca = cross(ra, c.normal);
        k += dot(ca, mat3_mul_vec(a.inv_inertia_world(), ca));

        if (b) {
            k += b->inv_mass();
            const Vec3 rb = c.point - b->position;
            const Vec3 cb = cross(rb, c.normal);
            k += dot(cb, mat3_mul_vec(b->inv_inertia_world(), cb));
        }
        return k > 1e-12 ? 1.0 / k : 0.0;
    }

    Vec3 relative_velocity(const Body3D& a, const Body3D* b, const Contact& c) const {
        const Vec3 ra = c.point - a.position;
        Vec3 v = a.velocity + cross(a.angular_velocity, ra);
        if (b) {
            const Vec3 rb = c.point - b->position;
            v -= b->velocity + cross(b->angular_velocity, rb);
        }
        return v;
    }

    void solve(Contact& c, bool correct_position) {
        Body3D& a = bodies[static_cast<std::size_t>(c.a)];
        Body3D* b = (c.b >= 0) ? &bodies[static_cast<std::size_t>(c.b)] : nullptr;

        const Vec3 n = c.normal;
        const Vec3 v_rel = relative_velocity(a, b, c);
        const double vn = dot(v_rel, n);

        // 分离中：不再施加冲量
        if (vn < 0.0) {
            // 恢复系数在低速下归零：否则静止物体会被"弹"出微小抖动
            const double e = (-vn > 0.5) ? c.restitution : 0.0;
            const double k = effective_mass(a, b, c.a, c.b, c);
            if (k > 0.0) {
                const double jn = -(1.0 + e) * vn * k;
                if (jn > 0.0) {
                    const Vec3 imp = n * jn;
                    const Vec3 ra = c.point - a.position;
                    apply_impulse(a, ra, imp);
                    if (b) {
                        const Vec3 rb = c.point - b->position;
                        apply_impulse(*b, rb, -imp);
                    }

                    // 摩擦：沿切向，库仑锥内夹断
                    const Vec3 v2 = relative_velocity(a, b, c);
                    Vec3 vt = v2 - n * dot(v2, n);
                    const double vt_len = length(vt);
                    if (vt_len > 1e-9) {
                        const Vec3 t = vt / vt_len;
                        Contact tc = c;
                        tc.normal = t;
                        const double kt = effective_mass(a, b, c.a, c.b, tc);
                        double jt = -vt_len * kt;
                        const double max_f = c.friction * jn;
                        if (jt < -max_f) jt = -max_f;
                        if (jt > max_f) jt = max_f;
                        const Vec3 fimp = t * jt;
                        apply_impulse(a, ra, fimp);
                        if (b) {
                            const Vec3 rb = c.point - b->position;
                            apply_impulse(*b, rb, -fimp);
                        }
                    }
                }
            }
        }

        if (correct_position && c.penetration > 0.0) {
            const double inv_a = a.inv_mass();
            const double inv_b = b ? b->inv_mass() : 0.0;
            const double total = inv_a + inv_b;
            if (total > 1e-12) {
                const double push = c.penetration * 0.8 / total;
                a.position += n * (push * inv_a);
                if (b) b->position -= n * (push * inv_b);
            }
        }
    }

    void integrate(double h) {
        for (Body3D& b : bodies) {
            if (b.is_static) continue;

            b.velocity += gravity * h;

            // 陀螺项 ω̇ = I⁻¹(−ω × (Iω))：不做这一项，绕非主轴旋转的盒子
            // 会以恒定角速度转下去，看起来"太稳"，和真实刚体不符。
            const Mat3 iw = b.inertia_world();
            const Vec3 iwv = mat3_mul_vec(iw, b.angular_velocity);
            const Vec3 gyro = cross(b.angular_velocity, iwv) * -1.0;
            b.angular_velocity += mat3_mul_vec(b.inv_inertia_world(), gyro) * h;

            // 滚动阻力：按指数衰减角速度。
            // 用 1/(1+k·h) 而不是 (1-k·h)：后者在 k·h > 1 时会反号。
            b.angular_velocity = b.angular_velocity / (1.0 + b.angular_damping * h);

            b.position += b.velocity * h;

            // q̇ = ½ ω⊗q（ω 在世界系）
            const Quat w{b.angular_velocity.x, b.angular_velocity.y, b.angular_velocity.z, 0.0};
            const Quat dq = quat_mul(w, b.orientation) * (0.5 * h);
            b.orientation = quat_normalized(
                {b.orientation.x + dq.x, b.orientation.y + dq.y, b.orientation.z + dq.z,
                 b.orientation.w + dq.w});
        }
    }

    /** 盒子的 8 个世界坐标顶点。 */
    void box_corners(const Body3D& b, Vec3 out[8]) const {
        const Mat3 r = mat3_from_quat(b.orientation);
        int k = 0;
        for (int sx = -1; sx <= 1; sx += 2) {
            for (int sy = -1; sy <= 1; sy += 2) {
                for (int sz = -1; sz <= 1; sz += 2) {
                    const Vec3 local{b.half.x * sx, b.half.y * sy, b.half.z * sz};
                    out[k++] = b.position + mat3_mul_vec(r, local);
                }
            }
        }
    }

    void push_plane_contacts(std::vector<Contact>& out, int index) {
        const Body3D& b = bodies[static_cast<std::size_t>(index)];

        if (ground_enabled) {
            if (b.shape == Shape3D::Sphere) {
                const double pen = ground_y - (b.position.y - b.radius);
                if (pen > 0.0) {
                    Contact c;
                    c.a = index;
                    c.point = {b.position.x, b.position.y - b.radius, b.position.z};
                    c.normal = {0.0, 1.0, 0.0};
                    c.penetration = pen;
                    c.friction = (b.friction_kinetic + ground_friction) * 0.5;
                    c.restitution = ground_restitution * b.restitution;
                    out.push_back(c);
                }
            } else {
                Vec3 corners[8];
                box_corners(b, corners);
                for (const Vec3& p : corners) {
                    const double pen = ground_y - p.y;
                    if (pen > 0.0) {
                        Contact c;
                        c.a = index;
                        c.point = p;
                        c.normal = {0.0, 1.0, 0.0};
                        c.penetration = pen;
                        c.friction = (b.friction_kinetic + ground_friction) * 0.5;
                        c.restitution = ground_restitution * b.restitution;
                        out.push_back(c);
                    }
                }
            }
        }

        if (ceiling_enabled) {
            if (b.shape == Shape3D::Sphere) {
                const double pen = (b.position.y + b.radius) - ceiling_y;
                if (pen > 0.0) {
                    Contact c;
                    c.a = index;
                    c.point = {b.position.x, b.position.y + b.radius, b.position.z};
                    c.normal = {0.0, -1.0, 0.0};
                    c.penetration = pen;
                    c.friction = 0.2;
                    c.restitution = b.restitution;
                    out.push_back(c);
                }
            } else {
                Vec3 corners[8];
                box_corners(b, corners);
                for (const Vec3& p : corners) {
                    const double pen = p.y - ceiling_y;
                    if (pen > 0.0) {
                        Contact c;
                        c.a = index;
                        c.point = p;
                        c.normal = {0.0, -1.0, 0.0};
                        c.penetration = pen;
                        c.friction = 0.2;
                        c.restitution = b.restitution;
                        out.push_back(c);
                    }
                }
            }
        }
    }

    void push_sphere_sphere(std::vector<Contact>& out, int ia, int ib) {
        const Body3D& a = bodies[static_cast<std::size_t>(ia)];
        Body3D& b = bodies[static_cast<std::size_t>(ib)];
        const Vec3 d = b.position - a.position;
        const double dist = length(d);
        const double sum = a.radius + b.radius;
        if (dist >= sum) return;

        // 法线必须**由 b 指向 a**（与 Contact.normal 的约定一致）。
        // 写成 (b-a) 就等于 a→b，求解器会把它读成"正在分离"而不施加冲量 ——
        // 两个球会直接穿过去，速度一点不变。
        const Vec3 n = (dist > 1e-9) ? (a.position - b.position) / dist : Vec3{0.0, 1.0, 0.0};

        Contact c;
        c.a = ia;
        c.b = ib;
        c.point = a.position - n * (a.radius - (sum - dist) * 0.5);
        c.normal = n;
        c.penetration = sum - dist;
        c.friction = (a.friction_kinetic + b.friction_kinetic) * 0.5;
        c.restitution = (a.restitution + b.restitution) * 0.5;
        out.push_back(c);
    }

    /** 球(ia) 对 盒(ib)。法线由盒子指向球。 */
    void push_sphere_box(std::vector<Contact>& out, int ia, int ib) {
        const Body3D& s = bodies[static_cast<std::size_t>(ia)];
        const Body3D& bx = bodies[static_cast<std::size_t>(ib)];

        const Mat3 r = mat3_from_quat(bx.orientation);
        const Mat3 rt = mat3_transpose(r);
        const Vec3 local = mat3_mul_vec(rt, s.position - bx.position);

        Vec3 clamped{local.x, local.y, local.z};
        if (clamped.x > bx.half.x) clamped.x = bx.half.x;
        if (clamped.x < -bx.half.x) clamped.x = -bx.half.x;
        if (clamped.y > bx.half.y) clamped.y = bx.half.y;
        if (clamped.y < -bx.half.y) clamped.y = -bx.half.y;
        if (clamped.z > bx.half.z) clamped.z = bx.half.z;
        if (clamped.z < -bx.half.z) clamped.z = -bx.half.z;

        const Vec3 delta = local - clamped;
        const double dist = length(delta);

        Vec3 n_local;
        double pen = 0.0;
        if (dist > 1e-9) {
            if (dist >= s.radius) return;
            n_local = delta / dist;
            pen = s.radius - dist;
        } else {
            // 球心在盒内：沿最浅的一条轴推出去
            const double dx = bx.half.x - std::fabs(local.x);
            const double dy = bx.half.y - std::fabs(local.y);
            const double dz = bx.half.z - std::fabs(local.z);
            if (dx <= dy && dx <= dz) {
                n_local = {local.x >= 0.0 ? 1.0 : -1.0, 0.0, 0.0};
                pen = dx + s.radius;
            } else if (dy <= dz) {
                n_local = {0.0, local.y >= 0.0 ? 1.0 : -1.0, 0.0};
                pen = dy + s.radius;
            } else {
                n_local = {0.0, 0.0, local.z >= 0.0 ? 1.0 : -1.0};
                pen = dz + s.radius;
            }
        }

        Contact c;
        c.a = ia;
        c.b = ib;
        c.normal = mat3_mul_vec(r, n_local);
        c.point = bx.position + mat3_mul_vec(r, clamped);
        c.penetration = pen;
        c.friction = (s.friction_kinetic + bx.friction_kinetic) * 0.5;
        c.restitution = 0.5 * (s.restitution + bx.restitution);
        out.push_back(c);
    }

    /** 盒子的三个世界轴（旋转矩阵的列）。 */
    void box_axes(const Body3D& b, Vec3 out[3]) const {
        const Mat3 r = mat3_from_quat(b.orientation);
        for (int i = 0; i < 3; ++i) out[i] = {r.m[0 * 3 + i], r.m[1 * 3 + i], r.m[2 * 3 + i]};
    }

    static double comp(const Vec3& v, int i) {
        return (i == 0) ? v.x : (i == 1) ? v.y : v.z;
    }

    /**
     * 盒-盒：分离轴定理（15 轴：A 的 3 面 + B 的 3 面 + 9 条边叉积）。
     *
     * 只测 6 个面轴是**错的**：两个只沿某条边轴分离的盒子会被判成相交，
     * 表现为"看着没碰到却弹开"。所以 15 轴一个都不能少。
     *
     * 输出 L 为归一化轴，方向**由 B 指向 A**（与 Contact.normal 的约定一致）。
     */
    bool sat_box_box(const Body3D& A, const Body3D& B, Vec3& L, double& depth, int& kind,
                     int& idx_a, int& idx_b) const {
        Vec3 ax[3];
        Vec3 bx[3];
        box_axes(A, ax);
        box_axes(B, bx);
        const Vec3 t = B.position - A.position;

        double best = 1e30;
        Vec3 best_l{};
        kind = -1;
        idx_a = -1;
        idx_b = -1;

        auto try_axis = [&](const Vec3& raw, int k, int ia, int ib) -> bool {
            const double len = length(raw);
            if (len < 1e-9) return true;  // 退化轴（平行边叉积为零）跳过
            const Vec3 l = raw / len;

            double ra = 0.0;
            double rb = 0.0;
            for (int m = 0; m < 3; ++m) {
                ra += std::fabs(dot(ax[m], l)) * comp(A.half, m);
                rb += std::fabs(dot(bx[m], l)) * comp(B.half, m);
            }
            const double dist = std::fabs(dot(t, l));
            const double overlap = ra + rb - dist;
            if (overlap < 0.0) return false;  // 该轴分离 → 整体不相交

            // 边-边（叉积）轴加偏置：只有当它**明显**比面轴更小时才采用。
            // 不加的话：两个几乎平行的盒子，经过微小转动后叉积轴会以极微弱的
            // 优势胜出 → 退化成单点边-边接触 → 单点受力产生力矩 → 盒子倾倒
            // （实测"上盒被压穿"的真正原因：maxContacts=1、姿态四元数转到了 76°）。
            if (k == 2 && overlap > best - 1e-3) return true;

            if (overlap < best) {
                best = overlap;
                best_l = l;
                kind = k;
                idx_a = ia;
                idx_b = ib;
            }
            return true;
        };

        for (int i = 0; i < 3; ++i) {
            if (!try_axis(ax[i], 0, i, -1)) return false;
        }
        for (int j = 0; j < 3; ++j) {
            if (!try_axis(bx[j], 1, -1, j)) return false;
        }
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) {
                if (!try_axis(cross(ax[i], bx[j]), 2, i, j)) return false;
            }
        }

        // 统一朝向：由 B 指向 A
        if (dot(t, best_l) > 0.0) best_l = -best_l;

        L = best_l;
        depth = best;
        return true;
    }

    /** 两条无限直线上的最近点参数（限制在两段之内）。 */
    static void closest_on_segments(const Vec3& p1, const Vec3& d1, double h1, const Vec3& p2,
                                    const Vec3& d2, double h2, Vec3& out_a, Vec3& out_b) {
        const Vec3 r = p1 - p2;
        const double a11 = dot(d1, d1);
        const double b12 = dot(d1, d2);
        const double c22 = dot(d2, d2);
        const double a1r = dot(d1, r);
        const double c2r = dot(d2, r);
        const double denom = a11 * c22 - b12 * b12;

        double s = 0.0;
        double u = 0.0;
        if (std::fabs(denom) > 1e-12) {
            s = (b12 * c2r - c22 * a1r) / denom;
            u = (a11 * c2r - b12 * a1r) / denom;
        }
        if (s > h1) s = h1;
        if (s < -h1) s = -h1;
        if (u > h2) u = h2;
        if (u < -h2) u = -h2;

        out_a = p1 + d1 * s;
        out_b = p2 + d2 * u;
    }

    /**
     * 盒-盒接触生成。
     *
     * 面接触时用**入射盒的顶点**逐个判定：落在参考面矩形内的穿透顶点
     * 各生成一个接触点，于是平放的盒子天然得到 4 点接触 —— 这正是
     * 它能稳稳叠放的原因。只给一个接触点会让盒子在接触面上来回摇。
     */
    void push_box_box(std::vector<Contact>& out, int ia, int ib) {
        const Body3D& A = bodies[static_cast<std::size_t>(ia)];
        const Body3D& B = bodies[static_cast<std::size_t>(ib)];

        Vec3 L{};
        double depth = 0.0;
        int kind = -1;
        int idx_a = -1;
        int idx_b = -1;
        if (!sat_box_box(A, B, L, depth, kind, idx_a, idx_b)) return;

        const double friction = (A.friction_kinetic + B.friction_kinetic) * 0.5;
        const double restitution = (A.restitution + B.restitution) * 0.5;

        if (kind == 2) {
            // 边-边：取两条最近边的中点
            Vec3 ax[3];
            Vec3 bx[3];
            box_axes(A, ax);
            box_axes(B, bx);
            Vec3 pa{};
            Vec3 pb{};
            closest_on_segments(A.position, ax[idx_a], comp(A.half, idx_a), B.position,
                                bx[idx_b], comp(B.half, idx_b), pa, pb);
            Contact c;
            c.a = ia;
            c.b = ib;
            c.normal = L;
            c.point = (pa + pb) * 0.5;
            c.penetration = depth;
            c.friction = friction;
            c.restitution = restitution;
            out.push_back(c);
            return;
        }

        // 参考盒 / 入射盒
        Vec3 ax[3];
        Vec3 bx[3];
        box_axes(A, ax);
        box_axes(B, bx);

        const Body3D* ref = (kind == 0) ? &A : &B;
        const Body3D* inc = (kind == 0) ? &B : &A;
        Vec3 ref_axes[3];
        box_axes(*ref, ref_axes);

        // 参考面上朝外（指向另一盒）的法线；L 由 B 指向 A
        const Vec3 nout = (kind == 0) ? -L : L;
        const int fi = (kind == 0) ? idx_a : idx_b;
        const Vec3 face_center = ref->position + nout * comp(ref->half, fi);

        // 参考面的两条切向轴
        const int u_axis = (fi + 1) % 3;
        const int v_axis = (fi + 2) % 3;

        Vec3 corners[8];
        box_corners(*inc, corners);

        int emitted = 0;
        for (const Vec3& p : corners) {
            const double d = dot(p - face_center, nout);
            if (d >= 0.0) continue;  // 没穿透参考面

            const Vec3 rel = p - ref->position;
            const double uu = dot(rel, ref_axes[u_axis]);
            const double vv = dot(rel, ref_axes[v_axis]);
            const double hu = comp(ref->half, u_axis) + 0.02;
            const double hv = comp(ref->half, v_axis) + 0.02;
            if (std::fabs(uu) > hu || std::fabs(vv) > hv) continue;  // 落在面外

            Contact c;
            c.a = ia;
            c.b = ib;
            c.normal = L;
            c.point = p;
            c.penetration = (-d < depth) ? -d : depth;
            c.friction = friction;
            c.restitution = restitution;
            out.push_back(c);
            ++emitted;
            if (emitted >= 4) break;
        }

        if (emitted == 0) {
            // 顶点都在面外（极端姿态）：退化为单点接触，至少不会互相穿透
            Contact c;
            c.a = ia;
            c.b = ib;
            c.normal = L;
            c.point = face_center;
            c.penetration = depth;
            c.friction = friction;
            c.restitution = restitution;
            out.push_back(c);
        }
    }

    void build_contacts(std::vector<Contact>& out) {
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            if (!bodies[i].is_static) push_plane_contacts(out, static_cast<int>(i));
        }

        for (std::size_t i = 0; i < bodies.size(); ++i) {
            for (std::size_t j = i + 1; j < bodies.size(); ++j) {
                const Body3D& a = bodies[i];
                const Body3D& b = bodies[j];
                if (a.is_static && b.is_static) continue;

                if (a.shape == Shape3D::Sphere && b.shape == Shape3D::Sphere) {
                    push_sphere_sphere(out, static_cast<int>(i), static_cast<int>(j));
                } else if (a.shape == Shape3D::Sphere && b.shape == Shape3D::Box) {
                    push_sphere_box(out, static_cast<int>(i), static_cast<int>(j));
                } else if (a.shape == Shape3D::Box && b.shape == Shape3D::Sphere) {
                    push_sphere_box(out, static_cast<int>(j), static_cast<int>(i));
                }
                // 盒-盒仍未接入：实测（test_box_stack 诊断）首次接触后每步只有 1 个
                // 接触点、姿态四元数持续转动、最终倾倒下沉到 y≈−2.97。
                // 已给 SAT 的边-边轴加偏置（见 sat_box_box），仍不足以稳定。
                // 盒-盒：SAT 与顶点流形已实现，但叠放仍会压穿
                // （实测 2.8 s 后顶盒降到 y = -1.3，说明接触生效但净效果向下）。
                // 未定位前不接入 —— 宁可显式缺失，不要静默错碰撞。
            }
        }
    }
};

}  // namespace r3
}  // namespace mf
