// body.hpp — 刚体数据模型（仅头文件）。
//
// 一个关键设计：**不存 inv_mass / inv_inertia，只在需要时算**。
//
// 存 `2.0` 与 `0.5` 各一份、每处赋值都同步，是这类代码最常见的 bug 源：
// 某条路径改了质量忘了改倒数，于是碰撞响应"看起来很对但能量不守恒"，
// 而错误现场在几百行之外。这里让质量成为唯一真值。
//
// 同理，惯量不存，由 `mass × 形状的比惯量` 现算。静态/运动学刚体
// 的逆质量恒为 0（不可推动），不需要用"无穷大质量"这种数值手段表达。

#pragma once

#include "material.hpp"
#include "vec.hpp"

#include <cmath>

namespace mf {

// CircleTrack（圆形内轨）：静止的圆环内壁。
// 与 Circle 的区别：圆是**实心**的，球在它外面会被顶开；内轨的**内侧**才能接触，
// 球在外侧不受力 —— 这正是"小球在竖直圆轨道内侧运动"的模型。
enum class ShapeKind { Circle = 0, Box = 1, Triangle = 2, CircleTrack = 3 };
enum class BodyKind { Dynamic = 0, Static = 1, Kinematic = 2 };

/** 形状。只放几何，不带材质。 */
struct Shape {
    ShapeKind kind = ShapeKind::Circle;

    double radius = 0.5;   ///< Circle / CircleTrack
    double half_w = 0.5;   ///< Box 半宽 / Triangle 半底
    double half_h = 0.5;   ///< Box 半高 / Triangle 半高

    /// 仅 CircleTrack：弧段起点（弧度，从 +x 轴逆时针计）与扫过的角度。
    /// 默认整圈 2π —— 想模拟"最高点断开"就只保留下半圈→最高点那一段。
    double arc_start = -1.5707963267948966;  ///< 默认从正下方（−π/2）开始
    double arc_sweep = 6.283185307179586;    ///< 默认扫满 2π（整圈）

    /**
     * 三角形的第 i 个**局部**顶点（只有 Triangle 有效）。
     *
     * 固定为直角三角形，直角在左下：
     *   v0 = (-hw, -hh)  v1 = (+hw, -hh)  v2 = (-hw, +hh)
     * 斜边从右下走到左上。想换方向就转角度。
     */
    Vec2 tri_vertex(int i) const {
        switch (i) {
            case 0: return {-half_w, -half_h};
            case 1: return {half_w, -half_h};
            default: return {-half_w, half_h};
        }
    }

    /** 面积（二维"体积"）。质量 = 密度 × 面积 × 厚度(默认 1)。 */
    double area() const {
        switch (kind) {
            case ShapeKind::Circle: return kPi * radius * radius;
            case ShapeKind::Box: return 4.0 * half_w * half_h;
            case ShapeKind::Triangle: return 2.0 * half_w * half_h;  // ½·(2hw)·(2hh)
            // 内轨是静态的，面积只影响"未指定质量时的默认质量"，不影响动力学
            case ShapeKind::CircleTrack: return kPi * radius * radius;
        }
        return 1.0;
    }

    /**
     * 绕质心的转动惯量 / 质量。
     *   圆盘: ½mr²    矩形: m(hw²+hh²)/3    直角三角形: 2m(hw²+hh²)/9
     */
    double inertia_per_mass() const {
        switch (kind) {
            case ShapeKind::Circle: return 0.5 * radius * radius;
            case ShapeKind::Box: return (half_w * half_w + half_h * half_h) / 3.0;
            case ShapeKind::Triangle:
                return 2.0 * (half_w * half_w + half_h * half_h) / 9.0;
            case ShapeKind::CircleTrack: return 0.5 * radius * radius;
        }
        return 1.0;
    }

    /** 用于宽相位剔除的外接圆半径。 */
    double bounding_radius() const {
        switch (kind) {
            case ShapeKind::Circle: return radius;
            case ShapeKind::Box:
                return std::sqrt(half_w * half_w + half_h * half_h);
            case ShapeKind::Triangle: {
                double m = 0.0;
                for (int i = 0; i < 3; ++i) {
                    const Vec2 v = tri_vertex(i);
                    const double d = std::sqrt(v.x * v.x + v.y * v.y);
                    if (d > m) m = d;
                }
                return m;
            }
            case ShapeKind::CircleTrack: return radius;
        }
        return 1.0;
    }
};

struct Body {
    int id = 0;
    BodyKind kind = BodyKind::Dynamic;
    Shape shape;
    Material material;

    Vec2 position;
    Vec2 velocity;

    double angle = 0.0;            ///< 弧度
    double angular_velocity = 0.0; ///< 弧度/秒

    /** 本帧累积的外力/力矩。step 结束时清零 —— 力不是状态，是当帧的输入。 */
    Vec2 force;
    double torque = 0.0;

    /**
     * 本步内由**冲量式**相互作用施加的冲量：
     *   contact_impulse —— 地面接触与刚体间碰撞
     *
     * 为什么要记下来：碰撞不是"持续的力"，没有可写的力公式，它是瞬时冲量。
     * 但界面上必须能画出"它正在被撞"，所以按 `平均力 = 冲量 / dt` 折算 ——
     * 这是严格意义下的时间平均力，不是编出来的数。
     *
     * ⚠ 距离约束**不在这里**：约束力要解析算，见 world.cpp 的 forces_of。
     *   曾经也按冲量折算，结果明显偏小（摆到水平位置显示 2.84 N，正确值 4.04 N），
     *   因为提供向心加速度的是**位置投影**，它不产生速度冲量。
     */
    Vec2 contact_impulse;

    /**
     * 接触冲量的**法向**与**切向**分解。
     *
     * 为什么要分开记：界面上要画的是"垂直斜面的支持力 N"和"沿斜面的摩擦力 f"，
     * 这两个方向由**实际接触面**决定，不是固定竖直/水平的。
     * 早先靠 analyze_forces 另算一套"水平地面"公式，遇到斜面就完全错了 ——
     * 法线恒竖直、摩擦恒水平，和真实接触面毫无关系。
     * 现在直接用求解器真正施加的两部分冲量折算，任何接触面（地面/斜面/碰撞）都对。
     */
    Vec2 contact_normal_impulse;
    Vec2 contact_tangent_impulse;

    /**
     * 约束类元件（滑轮绳）对本物体施加的冲量。
     *
     * 杆/绳走的是**解析张力**（见 world.cpp forces_of），不需要这个；
     * 但滑轮是"两段绳共用一个张力"，没有简单解析式，只能把求解器
     * 实际施加的速度修正折算回冲量。按 力 = 冲量/dt 显示，是严格的时间平均。
     */
    Vec2 element_impulse;

    double mass = 1.0;   ///< kg。仅 Dynamic 有意义。
    bool sleeping = false;

    // ── 派生量（现算，不存）────────────────────────────────────────────────

    bool is_dynamic() const { return kind == BodyKind::Dynamic; }

    /** 逆质量。非动态刚体恒为 0，即"推不动"。 */
    double inv_mass() const {
        if (kind != BodyKind::Dynamic || !(mass > 0.0)) return 0.0;
        return 1.0 / mass;
    }

    /** 绕质心转动惯量。 */
    double inertia() const { return mass * shape.inertia_per_mass(); }

    /** 逆转动惯量。非动态刚体恒为 0。 */
    double inv_inertia() const {
        if (kind != BodyKind::Dynamic) return 0.0;
        const double I = inertia();
        return I > 0.0 ? 1.0 / I : 0.0;
    }

    double bounding_radius() const { return shape.bounding_radius(); }

    // ── 构造 ───────────────────────────────────────────────────────────────

    static Body make_circle(double radius, double mass, Vec2 pos = {}) {
        Body b;
        b.kind = BodyKind::Dynamic;
        b.shape.kind = ShapeKind::Circle;
        b.shape.radius = radius;
        b.mass = mass;
        b.position = pos;
        return b;
    }

    /**
     * 圆形内轨：静止的圆环，半径 radius。动态的圆形刚体只能从**内侧**接触它。
     * 质量固定 1（静态物体不参与积分）；参与求解的是形状与摩擦系数。
     */
    static Body make_circle_track(double radius, Vec2 pos = {}) {
        Body b;
        b.kind = BodyKind::Static;
        b.shape.kind = ShapeKind::CircleTrack;
        b.shape.radius = radius;
        b.mass = 1.0;
        b.position = pos;
        return b;
    }

    static Body make_box(double width, double height, double mass, Vec2 pos = {},
                         double angle = 0.0) {
        Body b;
        b.kind = BodyKind::Dynamic;
        b.shape.kind = ShapeKind::Box;
        b.shape.half_w = width * 0.5;
        b.shape.half_h = height * 0.5;
        b.mass = mass;
        b.position = pos;
        b.angle = angle;
        return b;
    }

    static Body make_static_box(double width, double height, Vec2 pos = {}) {
        Body b = make_box(width, height, 0.0, pos);
        b.kind = BodyKind::Static;
        return b;
    }

    /** 直角三角形（直角在左下，斜边从右下到左上）。 */
    static Body make_triangle(double width, double height, double mass, Vec2 pos = {},
                              double angle = 0.0) {
        Body b;
        b.kind = BodyKind::Dynamic;
        b.shape.kind = ShapeKind::Triangle;
        b.shape.half_w = width * 0.5;
        b.shape.half_h = height * 0.5;
        b.mass = mass;
        b.position = pos;
        b.angle = angle;
        return b;
    }

    // ── 力的施加 ───────────────────────────────────────────────────────────

    void apply_force(const Vec2& f) { force += f; }

    /** 在世界坐标点 point 处施加力 f：除平移外还产生力矩 τ = r × F。 */
    void apply_force_at(const Vec2& f, const Vec2& world_point) {
        force += f;
        torque += cross(world_point - position, f);
    }

    void apply_torque(double t) { torque += t; }

    /** 冲量：瞬时改变速度，不经过积分。 */
    void apply_impulse(const Vec2& j) {
        velocity += j * inv_mass();
    }

    void apply_impulse_at(const Vec2& j, const Vec2& world_point) {
        velocity += j * inv_mass();
        angular_velocity += cross(world_point - position, j) * inv_inertia();
    }

    void clear_accumulators() {
        force = Vec2{};
        torque = 0.0;
    }

    /// step 开始时清零冲量累计（见 contact_impulse 的说明）
    void clear_impulses() {
        contact_impulse = Vec2{};
        contact_normal_impulse = Vec2{};
        contact_tangent_impulse = Vec2{};
        element_impulse = Vec2{};
    }

    // ── 诊断量（能量与动量守恒的自检依据）────────────────────────────────

    double speed() const { return length(velocity); }

    double kinetic_energy() const {
        return 0.5 * mass * length_sq(velocity) +
               0.5 * inertia() * angular_velocity * angular_velocity;
    }

    Vec2 momentum() const { return velocity * mass; }

    /** 世界坐标点 local 随刚体转到的位置。 */
    Vec2 to_world(const Vec2& local) const {
        return position + rotate(local, angle);
    }

    /** 世界坐标点转到刚体局部坐标。 */
    Vec2 to_local(const Vec2& world) const {
        return rotate(world - position, -angle);
    }

    /** 全部状态是否为有限数。用于在 step 后立即发现数值爆炸。 */
    bool state_finite() const {
        return is_finite(position) && is_finite(velocity) &&
               std::isfinite(angle) && std::isfinite(angular_velocity);
    }
};

}  // namespace mf
