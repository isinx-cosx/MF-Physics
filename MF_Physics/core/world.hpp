// world.hpp — 世界容器：唯一真值的持有者。
//
// 三层职责（见 docs/ARCHITECTURE.md §1）里，**真值只在这个对象里**。
// 前端画的每一帧都是它的投影，不缓存任何物理量。
//
// 为什么是单例：引擎是 DLL，前端每帧发一次 world_step，调用之间必须共享同一份
// 状态。状态放在 DLL 内、通过 `world()` 取，生命周期与宿主进程一致。
// 若把它做成调用参数（每次传入/传出整个世界），前端就不得不持有真值 ——
// 那会让"谁说了算"变成两个来源，数值漂移无从排查。

#pragma once

#include <cstddef>
#include <vector>

#include "../force/forces.hpp"
#include "body.hpp"
#include "integrator.hpp"
#include "vec.hpp"

namespace mf {

struct StepResult {
    long long step_index = 0;
    double time = 0.0;
};

class World {
public:
    World();

    /// 清空全部刚体与时间累加器，保留当前重力/地面/积分器设置。
    void reset();

    /// 加入一个刚体，返回分配到的 id（从 1 开始，单调递增，不复用）。
    int add_body(const Body& src);

    /// 按 id 删除；不存在返回 false。
    bool remove_body(int id);

    Body* find(int id);
    const Body* find(int id) const;

    const std::vector<Body>& bodies() const { return bodies_; }
    std::size_t body_count() const { return bodies_.size(); }

    /**
     * 推进一个固定步长。
     *
     * dt 由调用方给出，但**不信任墙钟**：内部按 substeps 细分，
     * 同一 dt 序列 + 同一初始状态 ⇒ 逐位相同轨迹。
     *
     * @param dt       总步长（秒），<=0 时直接返回、不推进
     * @param substeps 子步数，夹在 [1, 64]
     */
    void step(double dt, int substeps);

    /// 某物体的受力分解（供界面画受力分析图）。找不到返回空报告。
    ForceReport forces_of(int id) const;

    // ── 诊断量（守恒律自检）────────────────────────────────────────────────
    double kinetic_energy() const;
    double potential_energy() const;  ///< 以 ground.y 为零势能面
    double total_energy() const;
    Vec2 total_momentum() const;

    /// 全部刚体状态是否有限。step 之后立刻检查，能在数值爆炸的**当帧**发现。
    bool all_finite() const;

    // ── 配置（公开字段：这些就是引擎的长相，不需要 setter）────────────────
    Vec2 gravity{0.0, -9.81};
    GroundState ground;
    IntegratorKind integrator = IntegratorKind::SemiImplicit;

    long long step_index() const { return step_index_; }
    double time() const { return time_; }

private:
    void integrate_one(double h);
    void resolve_ground(Body& b) const;
    /// 主动力（重力 + 介质阻尼）—— 地面约束不在其中，它由 resolve_ground 处理。
    Vec2 active_force(const Body& b, const Vec2& velocity) const;

    std::vector<Body> bodies_;
    double time_ = 0.0;
    long long step_index_ = 0;
    int next_id_ = 1;
};

/// 进程级单例（DLL 生命周期内唯一）。
World& world();

}  // namespace mf
