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
//   **盒-盒（SAT 15 轴）尚未实现** —— 会在 api 层显式报"未支持"，不静默漏碰撞。

#pragma once

#include "math3d.hpp"

#include <cmath>
#include <cstddef>
#include <vector>

namespace mf {
namespace r3 {

enum class Shape3D { Sphere, Box };

struct Body3D {
    Shape3D shape = Shape3D::Sphere;
    Vec3 position{};
    Vec3 velocity{};
    Quat orientation{};
    Vec3 angular_velocity{};

    double radius = 0.5;      ///< Sphere 用
    Vec3 half{0.5, 0.5, 0.5}; ///< Box 半尺寸

    double mass = 1.0;
    Vec3 inertia_body{0.4, 0.4, 0.4}; ///< 主轴惯量（体坐标系）

    double restitution = 0.2;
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

private:
    static constexpr int kSolverIterations = 6;

    struct Contact {
        int a = -1;   ///< 刚体索引
        int b = -1;   ///< -1 表示平面
        Vec3 point{};
        Vec3 normal{}; ///< 由 b 指向 a
        double penetration = 0.0;
        double friction = 0.5;
        double restitution = 0.2;
    };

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
                // 盒-盒：尚未实现（见文件头说明）
            }
        }
    }
};

}  // namespace r3
}  // namespace mf
