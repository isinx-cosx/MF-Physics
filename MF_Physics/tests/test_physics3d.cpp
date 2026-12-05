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

}  // namespace

int main() {
    test_free_fall_exact();
    test_sphere_rests_on_ground();
    test_sphere_elastic_collision();
    test_box_settles();
    test_sphere_slides_on_incline();
    test_determinism();
    test_inertia_tensor();

    std::cout << "test_physics3d: " << g_passed << " 通过, " << g_failed << " 失败\n";
    return g_failed == 0 ? 0 : 1;
}
