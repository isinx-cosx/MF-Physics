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

#include "../force/force_program.hpp"
#include "../force/forces.hpp"
#include "body.hpp"
#include "integrator.hpp"
#include "vec.hpp"

namespace mf {

struct StepResult {
    long long step_index = 0;
    double time = 0.0;
};

/**
 * 弹簧元件（两个端点之间的胡克力）。
 *
 * `b == 0` 表示另一端接**固定锚点** `anchor` —— 弹簧振子就是这种；
 * `b != 0` 表示连接两个刚体。锚点不参与受力（它是"世界"的一部分）。
 */
struct Spring {
    int a = 0;          ///< 端点 A 的刚体 id
    int b = 0;          ///< 端点 B 的刚体 id；0 = 接固定锚点
    Vec2 anchor;        ///< b == 0 时的固定点（世界坐标）
    double k = 100.0;   ///< 劲度系数 N/m
    double rest = 0.0;  ///< 自然长度 m
    double damping = 0.0;  ///< 沿轴向的阻尼 N·s/m
};

/**
 * 距离约束（绳/杆）：强制两端距离恒为 `length`。
 *
 * 与弹簧的区别：弹簧是**力**（可伸长、会振荡），
 * 约束是**运动学限制**（不可伸长）。单摆必须用后者 ——
 * 用一根很硬的弹簧近似会得到"会伸缩的摆"，周期是错的。
 *
 * 求解方式：位置-速度交替投影（PBD 风格），迭代若干次。
 * 优点是不需要算拉格朗日乘子，且在中等迭代数下稳定；
 * 代价是约束力不是精确解，只能按"冲量/dt"折算成平均力显示。
 */
struct DistanceConstraint {
    int a = 0;
    int b = 0;          ///< 0 = 接固定锚点
    Vec2 anchor;
    double length = 1.0;
    /**
     * 显示用标签：0 = 绳（默认），1 = 杆，2 = 铰链。
     *
     * 三者**物理上是同一件事**（距离约束），只在显示与受力语义上不同：
     *   杆   —— 不可伸长、可受压（理想刚性杆），画成实线
     *   绳   —— 只能受拉，画成细线
     *   铰链 —— 长度 0 的约束，把物体钉在一点上，画成圆点
     * 硬拆成三种数据结构会让求解器出现三份几乎一样的投影代码。
     */
    int kind = 0;
};

/**
 * 滑轮：一根绳绕过固定滑轮，两端分别接两个刚体（b == 0 时接锚点）。
 *
 * 约束是"绳长不变"：|pa − 滑轮| + |pb − 滑轮| = length。
 * 与距离约束的区别：它是**两段绳共用一个张力**，所以把一段的伸长
 * 摊到两段上时，要按各自的方向投影。
 */
struct Pulley {
    int a = 0;
    int b = 0;        ///< 0 = 另一端接固定锚点 anchor_b
    Vec2 center;      ///< 滑轮位置
    Vec2 anchor_b;    ///< b == 0 时的固定端点
    double length = 4.0;
    double radius = 0.15;  ///< 只用于显示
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

    // ── 元件（弹簧 / 距离约束 / 滑轮）──────────────────────────────────────
    int add_spring(const Spring& s);
    int add_constraint(const DistanceConstraint& c);
    int add_pulley(const Pulley& p);
    const std::vector<Spring>& springs() const { return springs_; }
    const std::vector<DistanceConstraint>& constraints() const { return constraints_; }
    const std::vector<Pulley>& pulleys() const { return pulleys_; }
    std::size_t element_count() const {
        return springs_.size() + constraints_.size() + pulleys_.size();
    }

    /// 上一步使用的总步长（冲量 → 平均力 的换算依据）。
    double last_dt() const { return last_dt_; }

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
    /** 天花板：物体从下方撞上时被挡住。可关闭。 */
    struct CeilingState {
        bool enabled = false;
        double y = 10.0;
    } ceiling;
    IntegratorKind integrator = IntegratorKind::SemiImplicit;

    long long step_index() const { return step_index_; }
    double time() const { return time_; }

private:
    void integrate_one(double h);
    void resolve_ground(Body& b) const;
    /// 主动力（重力 + 介质阻尼）—— 地面约束不在其中，它由 resolve_ground 处理。
    Vec2 active_force(const Body& b, const Vec2& velocity) const;

    /// 把弹簧力累加进各刚体的 force（每子步调用一次）
    void apply_springs();
    /// 把**外部力程序**的力累加进 force（每子步调用，在弹簧之后、积分之前）
    void apply_external_forces(double h);
    /// 位置-速度投影求解距离约束（每子步调用）
    void solve_constraints();
    /// 圆-圆碰撞（每步调用一次，不进子步 —— O(n²)，子步里跑代价翻倍）
    void resolve_collisions();
    /// 圆形内轨：动态圆形刚体与 ShapeKind::CircleTrack 的内壁接触（每子步调用）
    void resolve_tracks();

    std::vector<Body> bodies_;
    std::vector<Spring> springs_;
    std::vector<DistanceConstraint> constraints_;
    std::vector<Pulley> pulleys_;

    /**
     * 外部力程序（用户用规则/表达式施加的力）。
     *
     * 用**指针**而不是成员：规则是数据、由 API 层持有，World 只负责执行。
     * 复制一份会制造"改了规则但世界还在用旧规则"的不一致。
     * 为空表示没有外部力。
     */
    const std::vector<force::Rule>* force_rules_ = nullptr;

public:
    /// 绑定外部力程序。传 nullptr 解除绑定。规则生命周期由调用方负责。
    void set_force_rules(const std::vector<force::Rule>* rules) { force_rules_ = rules; }

private:
    double time_ = 0.0;
    double last_dt_ = 0.0;
    long long step_index_ = 0;
    int next_id_ = 1;
};

/// 进程级单例（DLL 生命周期内唯一）。
World& world();

}  // namespace mf
