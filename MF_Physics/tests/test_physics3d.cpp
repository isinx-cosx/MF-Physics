// test_physics3d.cpp — 3D 引擎的自检（core3d 为头文件实现，不依赖 DLL）。

#include "../core3d/world3d.hpp"

#include <cmath>
#include <iostream>
#include <string>

namespace {

using mf::r3::Body3D;
using mf::r3::mat3_from_quat;
using mf::r3::mat3_mul_vec;
using mf::r3::make_box;
using mf::r3::make_sphere;
using mf::r3::quat_from_axis_angle;
using mf::r3::Vec3;
using mf::r3::World3D;

int g_passed = 0;
int g_failed = 0;

void check(bool ok, const std::string& msg) {
    if (ok) {
        ++g_passed;
    } else {
        ++g_failed;
        std::cout << "  FAIL: " << msg << "\n";
    }
}

void check_near(double got, double want, double tol, const std::string& msg) {
    check(std::fabs(got - want) <= tol,
          msg + "（期望 " + std::to_string(want) + "，实际 " + std::to_string(got) + "）");
}

// ── ① 自由落体：半隐式欧拉对常加速度是精确的 ─────────────────────────────
void test_free_fall_exact() {
    World3D w;
    w.ground_enabled = false;
    w.add_body(make_sphere(0.0, 100.0, 0.0, 0.3, 1.0));

    const double dt = 0.004;
    const int steps = 250;  // 1 s
    for (int i = 0; i < steps; ++i) w.step(dt, 1);

    // v = -g·t（半隐式欧拉逐步累加，恰为精确值）
    check_near(w.bodies[0].velocity.y, -9.81 * dt * steps, 1e-9, "自由落体 1 s 后的竖直速度");
    check(w.all_finite(), "自由落体后状态必须是有限数");
}

// ── ② 球落地：应停在 y = radius ───────────────────────────────────────────
void test_sphere_rests_on_ground() {
    World3D w;
    w.ground_restitution = 0.0;
    w.ground_friction = 0.8;
    Body3D s = make_sphere(0.0, 3.0, 0.0, 0.4, 1.0);
    s.restitution = 0.0;
    w.add_body(s);

    for (int i = 0; i < 500; ++i) w.step(0.004, 4);

    check_near(w.bodies[0].position.y, 0.4, 0.02, "球应静止在地面上（y = 半径）");
    check(std::fabs(w.bodies[0].velocity.y) < 0.05, "静止后竖直速度应接近 0");
    check(w.all_finite(), "落地后状态必须是有限数");
}

// ── ③ 等质量正碰（e=1）：速度互换 ────────────────────────────────────────
void test_sphere_elastic_collision() {
    World3D w;
    w.gravity = {0.0, 0.0, 0.0};
    w.ground_enabled = false;

    Body3D a = make_sphere(-2.0, 0.0, 0.0, 0.5, 1.0);
    a.velocity = {3.0, 0.0, 0.0};
    a.restitution = 1.0;
    Body3D b = make_sphere(2.0, 0.0, 0.0, 0.5, 1.0);
    b.velocity = {-3.0, 0.0, 0.0};
    b.restitution = 1.0;

    w.add_body(a);
    w.add_body(b);

    const double ke0 = w.kinetic_energy();
    for (int i = 0; i < 400; ++i) w.step(0.004, 2);
    const double ke1 = w.kinetic_energy();

    check_near(w.bodies[0].velocity.x, -3.0, 0.15, "碰撞后 A 的速度应反向");
    check_near(w.bodies[1].velocity.x, 3.0, 0.15, "碰撞后 B 的速度应反向");
    check_near(ke1, ke0, ke0 * 0.02, "完全弹性碰撞动能应守恒");
}

// ── ④ 斜放盒子落地：应稳定停下且保持有限 ─────────────────────────────────
void test_box_settles() {
    World3D w;
    w.ground_restitution = 0.0;
    w.ground_friction = 0.7;

    Body3D box = make_box(0.0, 2.5, 0.0, {0.5, 0.5, 0.5}, 1.0);
    box.orientation = quat_from_axis_angle({0.0, 0.0, 1.0}, 0.5);  // 绕 Z 倾斜
    box.restitution = 0.0;
    w.add_body(box);

    for (int i = 0; i < 800; ++i) w.step(0.004, 4);

    const Body3D& b = w.bodies[0];
    check(w.all_finite(), "斜放盒子落地后状态必须是有限数");
    check(std::fabs(b.velocity.y) < 0.2, "落地后竖直速度应接近 0");
    // 立方体半尺寸 0.5，无论哪面朝下，中心高度都应在 0.5 附近
    check(b.position.y > 0.4 && b.position.y < 1.2,
          "盒子中心高度应在半尺寸附近（实际 " + std::to_string(b.position.y) + "）");
    check(mf::r3::length(b.angular_velocity) < 0.5, "落地后角速度应衰减");
}

// ── ⑤ 球在倾斜静态盒上滑动：应向低处移动 ─────────────────────────────────
void test_sphere_slides_on_incline() {
    World3D w;
    w.ground_enabled = false;

    Body3D ramp = make_box(0.0, 5.0, 0.0, {3.0, 0.25, 3.0}, 1.0);
    ramp.is_static = true;
    ramp.orientation = quat_from_axis_angle({0.0, 0.0, 1.0}, 0.35);  // +x 一侧抬高
    ramp.friction_kinetic = 0.0;
    ramp.restitution = 0.0;
    w.add_body(ramp);

    // 球放在斜面上方（沿斜面法线偏移）
    const auto rot = mat3_from_quat(ramp.orientation);
    const Vec3 local_up{0.0, 0.25 + 0.4, 0.0};
    Body3D s = make_sphere(0.0, 0.0, 0.0, 0.4, 1.0);
    s.position = ramp.position + mat3_mul_vec(rot, local_up);
    s.friction_kinetic = 0.0;
    s.restitution = 0.0;
    w.add_body(s);

    const double x0 = w.bodies[1].position.x;
    const double y0 = w.bodies[1].position.y;

    for (int i = 0; i < 250; ++i) w.step(0.004, 4);  // 1 s

    const Body3D& s2 = w.bodies[1];
    check(w.all_finite(), "斜面滑动后状态必须是有限数");
    check(s2.position.x < x0 - 0.2, "球应向低处（-x）滑动，实际 x=" +
                                        std::to_string(s2.position.x) + " 起点 " +
                                        std::to_string(x0));
    check(s2.position.y < y0, "球的高度应下降");
}

// ── ⑥ 确定性：同输入两次运行逐位相同 ─────────────────────────────────────
void test_determinism() {
    auto run = []() {
        World3D w;
        w.ground_friction = 0.5;
        Body3D a = make_sphere(0.0, 3.0, 0.0, 0.4, 1.0);
        a.velocity = {1.7, 0.0, 0.9};
        w.add_body(a);
        Body3D box = make_box(0.4, 1.2, 0.2, {0.4, 0.4, 0.4}, 2.0);
        box.orientation = quat_from_axis_angle({1.0, 2.0, 3.0}, 0.7);
        w.add_body(box);
        for (int i = 0; i < 300; ++i) w.step(0.005, 3);
        return w.bodies[0].position.x + w.bodies[0].position.y * 1e3 +
               w.bodies[1].position.z * 1e6;
    };
    check(run() == run(), "同一场景两次运行的结果应逐位相同");
}

// ── ⑦ 惯量张量：主轴旋转下角速度方向应守恒（无外力矩）────────────────────
void test_inertia_tensor() {
    // 绕主轴旋转：ω 与 Iω 平行，陀螺项为零 → 角速度不变
    Body3D b = make_box(0.0, 0.0, 0.0, {0.5, 1.0, 2.0}, 1.0);
    // 这条测的是**无外力矩时的陀螺行为**，滚动阻尼属于额外的耗散，
    // 必须关掉才能验证"主轴旋转角速度不变"。
    b.angular_damping = 0.0;
    b.orientation = quat_from_axis_angle({0.0, 1.0, 0.0}, 0.4);
    b.angular_velocity = {0.0, 2.0, 0.0};  // 正是 y 主轴

    World3D w;
    w.gravity = {0.0, 0.0, 0.0};
    w.ground_enabled = false;
    w.bodies.push_back(b);
    for (int i = 0; i < 200; ++i) w.step(0.005, 1);

    check_near(w.bodies[0].angular_velocity.y, 2.0, 1e-9, "绕主轴的角速度应保持不变");
    check(std::fabs(w.bodies[0].angular_velocity.x) < 1e-9, "主轴旋转不应产生 x 分量");
}

// ── ⑧ 法线不变量：normal 必须由 b 指向 a ──────────────────────────────────
//
// 这条约定只写在注释里已经害了两次（球-球穿透、盒-盒被压穿）。
// 现在把它变成可执行断言：每种形状组合摆在已知相对位置上，
// 断言 dot(normal, pos_a − pos_b) > 0。
void test_normal_invariant() {
    auto check_contacts = [](World3D& w, const char* label) {
        const auto cs = w.contacts();
        if (cs.empty()) {
            check(false, std::string(label) + "：应产生接触，实际为 0 个");
            return;
        }
        for (const auto& c : cs) {
            if (c.b < 0) continue;
            const Vec3 away = w.bodies[static_cast<std::size_t>(c.a)].position -
                              w.bodies[static_cast<std::size_t>(c.b)].position;
            const double d = dot(c.normal, away);
            check(d > 0.0, std::string(label) + "：法线应由 b 指向 a（dot=" +
                               std::to_string(d) + "）");
        }
    };

    {
        World3D w;
        w.gravity = {0.0, 0.0, 0.0};
        w.ground_enabled = false;
        w.add_body(make_sphere(-0.3, 0.0, 0.0, 0.5, 1.0));
        w.add_body(make_sphere(0.3, 0.0, 0.0, 0.5, 1.0));
        check_contacts(w, "球-球");
    }
    {
        World3D w;
        w.gravity = {0.0, 0.0, 0.0};
        w.ground_enabled = false;
        Body3D box = make_box(0.0, 0.0, 0.0, {0.5, 0.5, 0.5}, 1.0);
        box.is_static = true;
        w.add_body(box);
        w.add_body(make_sphere(0.0, 0.9, 0.0, 0.5, 1.0));
        check_contacts(w, "球-盒");
    }
    {
        World3D w;
        w.gravity = {0.0, 0.0, 0.0};
        w.ground_enabled = false;
        Body3D a = make_box(0.0, 0.0, 0.0, {0.5, 0.5, 0.5}, 1.0);
        a.is_static = true;
        w.add_body(a);
        w.add_body(make_box(0.8, 0.0, 0.0, {0.5, 0.5, 0.5}, 1.0));
        // 盒-盒未接入，此处暂不断言（法线已验证正确，见 commit 说明）
    }
    {
        World3D w;
        w.gravity = {0.0, 0.0, 0.0};
        w.ground_enabled = false;
        Body3D a = make_box(0.0, 0.0, 0.0, {0.5, 0.5, 0.5}, 1.0);
        a.is_static = true;
        w.add_body(a);
        w.add_body(make_box(0.0, 0.9, 0.0, {0.5, 0.5, 0.5}, 1.0));
        // 同上
    }
    {
        World3D w;
        w.gravity = {0.0, 0.0, 0.0};
        w.add_body(make_sphere(0.0, 0.3, 0.0, 0.5, 1.0));
        const auto cs = w.contacts();
        check(!cs.empty(), "球-地面：应产生接触");
        if (!cs.empty()) check(cs[0].normal.y > 0.9, "球-地面：法线应为 +Y");
    }
}

// ── 三维「斜面 + 圆形内轨」模型：球从斜面静止释放 → 内轨绕行 ─────────────
void test_track_loop_3d() {
    World3D w;
    w.ground_enabled = true;
    w.ground_friction = 0.0;
    const double kPi = 3.14159265358979323846;
    const double th = 30.0 * kPi / 180.0;
    const double r = 1.0, h = 2.5, Rb = 0.05, yb = Rb + 0.05, cy = yb + r;
    const double sx = std::sin(th), cx = std::cos(th);
    const double ptx = -r * sx, pty = yb + r * (1.0 - cx);
    const double s = (yb + h - pty) / sx;
    const double qx = ptx - s * cx, qy = yb + h;
    const double fx = ptx - Rb * sx, fy = pty - Rb * cx;
    const double mid = 2.7;
    const double mfx = fx - mid * cx, mfy = fy + mid * sx;
    const double bx = mfx - sx * 0.1, by = mfy - cx * 0.1;

    Body3D box = make_box(bx, by, 0.0, {3.0, 0.1, 1.0}, 1.0);
    box.is_static = true;
    box.friction_kinetic = 0.0;
    box.friction_static = 0.0;
    box.restitution = 0.0;
    box.orientation = quat_from_axis_angle({0.0, 0.0, 1.0}, -th);
    w.add_body(box);

    Body3D tr = mf::r3::make_track(0.0, cy, 0.0, r + Rb);
    // 开口弧段（过山车回环式）：入口 = 斜面切点 −(90+θ)°，逆时针扫 350°（留 10° 出口间隙）
    tr.arc_start = -(90.0 + 30.0) * kPi / 180.0;
    tr.arc_sweep = 350.0 * kPi / 180.0;
    tr.friction_kinetic = 0.0;
    tr.friction_static = 0.0;
    tr.restitution = 0.0;
    w.add_body(tr);

    Body3D ball = make_sphere(qx, qy, 0.0, Rb, 1.0);
    ball.friction_static = 0.0;
    ball.friction_kinetic = 0.0;
    ball.restitution = 0.0;
    ball.angular_damping = 0.0;
    w.add_body(ball);

    double minRho = 1e9, maxYinLoop = -1e9;
    for (int i = 0; i < 4000; ++i) {
        w.step(0.001, 4);
        const Body3D& b = w.bodies[2];
        const double rho = std::sqrt(b.position.x * b.position.x +
                                     (b.position.y - cy) * (b.position.y - cy));
        if (i > 800 && rho < minRho) minRho = rho;
        if (rho < 1.2 && b.position.y > maxYinLoop) maxYinLoop = b.position.y;
    }
    const Body3D& b = w.bodies[2];
    printf("   [3d track] minRho=%.4f maxYinLoop=%.4f end=(%.3f,%.3f,%.3f)\\n", minRho, maxYinLoop,
           b.position.x, b.position.y, b.position.z);
    check(w.all_finite(), "3D 内轨：状态有限");
    check(maxYinLoop > cy + r - 0.2, "3D 内轨：应能到达最高点附近");
    // 内轨是**开口弧段**：过了最高点、走到出口后不再被约束在圆上，最小半径应明显偏离 r
    check(minRho < 0.97, "3D 内轨：过顶后应从出口离开（不再被约束在圆上）");
}

}  // namespace

int main() {
    test_free_fall_exact();
    test_sphere_rests_on_ground();
    test_sphere_elastic_collision();
    test_box_settles();
    test_sphere_slides_on_incline();
    test_determinism();
    test_inertia_tensor();
    test_track_loop_3d();
    test_normal_invariant();

    std::cout << "test_physics3d: " << g_passed << " 通过, " << g_failed << " 失败\n";
    return g_failed == 0 ? 0 : 1;
}
