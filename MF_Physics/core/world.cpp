// world.cpp — 世界容器实现。
//
// 积分分两条路：
//   · 主动力（重力 + 介质阻尼）走所选积分器；
//   · 地面接触**不进积分器**，它是一次约束求解（位置钳制 + 法向/切向冲量）。
// 把接触塞进常微分方程里会变成刚性系统，必须把步长压到极小才稳定；
// 而冲量法在固定步长下就能站住，代价是能量在碰撞瞬间不严格守恒（本来也不守恒）。
//
// 静止阈值的作用：不做的话，重力每个子步都把物体压进地面一点点，
// 法向冲量又把它弹起来一点，静止物体永远在肉眼可见地抖。

#include "world.hpp"

#include <algorithm>
#include <cmath>

namespace mf {

World::World() = default;

void World::reset() {
    bodies_.clear();
    time_ = 0.0;
    step_index_ = 0;
    next_id_ = 1;
    // 注意：不动 gravity / ground / integrator —— 它们是"场景设置"，
    // reset 的语义是"清空物体重新开始"，不是"恢复出厂设置"。
}

int World::add_body(const Body& src) {
    Body b = src;
    b.id = next_id_++;
    b.clear_accumulators();
    bodies_.push_back(b);
    return b.id;
}

bool World::remove_body(int id) {
    const auto it = std::find_if(bodies_.begin(), bodies_.end(),
                                 [id](const Body& b) { return b.id == id; });
    if (it == bodies_.end()) return false;
    bodies_.erase(it);
    return true;
}

Body* World::find(int id) {
    for (auto& b : bodies_) {
        if (b.id == id) return &b;
    }
    return nullptr;
}

const Body* World::find(int id) const {
    for (const auto& b : bodies_) {
        if (b.id == id) return &b;
    }
    return nullptr;
}

Vec2 World::active_force(const Body& b, const Vec2& velocity) const {
    Vec2 f = gravity * b.mass;
    const double c = b.material.linear_damping * b.mass;
    if (c > 0.0) f += velocity * (-c);
    return f;
}

void World::step(double dt, int substeps) {
    if (!(dt > 0.0) || !std::isfinite(dt)) return;
    const int n = std::clamp(substeps, 1, 64);
    const double h = dt / static_cast<double>(n);
    for (int i = 0; i < n; ++i) integrate_one(h);
    time_ += dt;
    ++step_index_;
}

void World::integrate_one(double h) {
    for (auto& b : bodies_) {
        if (!b.is_dynamic()) continue;

        const double inv_m = b.inv_mass();
        if (inv_m <= 0.0) continue;

        switch (integrator) {
            case IntegratorKind::ExplicitEuler: {
                // 教学对照用：位置用**旧**速度更新。能量会单调增长。
                const Vec2 a = active_force(b, b.velocity) * inv_m;
                b.position += b.velocity * h;
                b.velocity += a * h;
                break;
            }

            case IntegratorKind::SemiImplicit: {
                // 默认：先更新速度，再用**新**速度更新位置。
                const Vec2 a = active_force(b, b.velocity) * inv_m;
                b.velocity += a * h;
                b.position += b.velocity * h;
                break;
            }

            case IntegratorKind::Verlet: {
                // 速度 Verlet：二阶精度，且只需两次力评估（这里力是解析式，很便宜）
                const Vec2 a1 = active_force(b, b.velocity) * inv_m;
                b.position += b.velocity * h + a1 * (0.5 * h * h);
                const Vec2 v_half = b.velocity + a1 * (0.5 * h);
                const Vec2 a2 = active_force(b, v_half) * inv_m;
                b.velocity = v_half + a2 * (0.5 * h);
                break;
            }

            case IntegratorKind::RK4: {
                // 对 (x, v) 做经典四阶。阻尼项线性依赖 v，故这里足够准。
                const auto accel_at = [&](const Vec2& v) {
                    return active_force(b, v) * inv_m;
                };
                const Vec2 k1x = b.velocity;
                const Vec2 k1v = accel_at(b.velocity);

                const Vec2 k2x = b.velocity + k1v * (0.5 * h);
                const Vec2 k2v = accel_at(b.velocity + k1v * (0.5 * h));

                const Vec2 k3x = b.velocity + k2v * (0.5 * h);
                const Vec2 k3v = accel_at(b.velocity + k2v * (0.5 * h));

                const Vec2 k4x = b.velocity + k3v * h;
                const Vec2 k4v = accel_at(b.velocity + k3v * h);

                b.position += (k1x + k2x * 2.0 + k3x * 2.0 + k4x) * (h / 6.0);
                b.velocity += (k1v + k2v * 2.0 + k3v * 2.0 + k4v) * (h / 6.0);
                break;
            }
        }

        // 转动：二维角速度是标量，直接积分；角度规范到 (-π, π]
        b.angular_velocity += b.torque * b.inv_inertia() * h;
        b.angle = wrap_angle(b.angle + b.angular_velocity * h);

        resolve_ground(b);
    }
}

void World::resolve_ground(Body& b) const {
    if (!ground.enabled || !b.is_dynamic()) return;

    const double half = half_height(b);
    const double floor = ground.y + half;
    if (b.position.y >= floor) return;

    // 穿透量直接钳回去：比施加"软弹簧"稳定得多，也不会产生虚假的弹性能。
    b.position.y = floor;

    if (b.velocity.y < 0.0) {
        const double vy_in = b.velocity.y;

        // 法向冲量：Jn = (1 + e)·m·|v_in|
        const double jn = (1.0 + ground.restitution) * b.mass * (-vy_in);
        b.velocity.y = -vy_in * ground.restitution;

        // 切向（库仑摩擦）：想要停住滑动的冲量，被 μ·Jn 限幅 ——
        // 于是静摩擦能"粘住"，而动摩擦按比例削弱，符合课本模型。
        if (ground.friction > 0.0) {
            const double max_jt = ground.friction * jn;
            const double need = -b.velocity.x * b.mass;
            const double jt = clamp(need, -max_jt, max_jt);
            b.velocity.x += jt / b.mass;
        }
    }

    // 静止阈值：见文件头
    if (std::fabs(b.velocity.y) < 0.08) b.velocity.y = 0.0;
}

ForceReport World::forces_of(int id) const {
    const Body* b = find(id);
    if (!b) return ForceReport{};
    return analyze_forces(*b, gravity, ground);
}

double World::kinetic_energy() const {
    double e = 0.0;
    for (const auto& b : bodies_) {
        if (b.is_dynamic()) e += b.kinetic_energy();
    }
    return e;
}

double World::potential_energy() const {
    // PE = -m·(g · (x - x0))，零势能面取地面。
    // g 指向下时，位置越高 PE 越大，符合直觉。
    double e = 0.0;
    for (const auto& b : bodies_) {
        if (!b.is_dynamic()) continue;
        const Vec2 rel{b.position.x, b.position.y - ground.y};
        e += -b.mass * dot(gravity, rel);
    }
    return e;
}

double World::total_energy() const { return kinetic_energy() + potential_energy(); }

Vec2 World::total_momentum() const {
    Vec2 p{0.0, 0.0};
    for (const auto& b : bodies_) {
        if (b.is_dynamic()) p += b.velocity * b.mass;
    }
    return p;
}

bool World::all_finite() const {
    for (const auto& b : bodies_) {
        if (!b.state_finite()) return false;
    }
    return true;
}

World& world() {
    static World w;
    return w;
}

}  // namespace mf
