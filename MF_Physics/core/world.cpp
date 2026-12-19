// world.cpp — 世界容器实现。
//
// 一个步长内的执行顺序（顺序本身是设计的一部分）：
//   1. **清空累加器**（外力 + 冲量）—— 力与冲量都是"当帧输入"，不是状态；
//   2. 每个子步：清外力 → 累加弹簧力 → 积分 → 地面约束 → 距离约束投影；
//   3. 子步全部结束后：**圆-圆碰撞**一次。
//
// 为什么碰撞也进子步：见 step() 里的注释。这一条是从"斜面摩擦失效"实测出来的。
//
// 为什么约束用投影而不是力：单摆的绳是**不可伸长**的运动学约束。
// 用一根很硬的弹簧近似得到的是"会伸缩的摆"，周期是错的（弹簧振子 ≠ 单摆）。
// 投影法的代价是约束力没有解析式，只能按"冲量 / dt"折算成平均力显示。

#include "world.hpp"

#include <algorithm>
#include <cmath>

#include "../collision/collision.hpp"

namespace mf {

namespace {
/// 约束迭代次数。太少会伸长，太多只是白花 CPU（每次迭代线性收敛）。
constexpr int kConstraintIterations = 8;
}  // namespace

World::World() = default;

void World::reset() {
    bodies_.clear();
    springs_.clear();
    constraints_.clear();
    pulleys_.clear();
    time_ = 0.0;
    last_dt_ = 0.0;
    step_index_ = 0;
    next_id_ = 1;
    // 注意：不动 gravity / ground / integrator —— 它们是"场景设置"，
    // reset 的语义是"清空物体重新开始"，不是"恢复出厂设置"。
}

int World::add_body(const Body& src) {
    Body b = src;
    b.id = next_id_++;
    b.clear_accumulators();
    b.clear_impulses();
    bodies_.push_back(b);
    return b.id;
}

bool World::remove_body(int id) {
    const auto it = std::find_if(bodies_.begin(), bodies_.end(),
                                 [id](const Body& b) { return b.id == id; });
    if (it == bodies_.end()) return false;
    bodies_.erase(it);
    // 连带删掉引用该刚体的元件，否则会留下悬空的 id
    springs_.erase(std::remove_if(springs_.begin(), springs_.end(),
                                  [id](const Spring& s) { return s.a == id || s.b == id; }),
                   springs_.end());
    constraints_.erase(
        std::remove_if(constraints_.begin(), constraints_.end(),
                       [id](const DistanceConstraint& c) { return c.a == id || c.b == id; }),
        constraints_.end());
    // 滑轮同样要清。漏掉的后果不是崩溃（求解时会 find 不到而跳过），
    // 而是留下一个**孤立的元件**：它继续出现在 world_state.pulleys 里、
    // 继续被 element_count 统计，前端则因为端点找不到而静默不画 ——
    // "看不见但一直在"，是最难发现的那类残留。
    pulleys_.erase(std::remove_if(pulleys_.begin(), pulleys_.end(),
                                  [id](const Pulley& p) { return p.a == id || p.b == id; }),
                   pulleys_.end());
    return true;
}

int World::add_spring(const Spring& s) {
    springs_.push_back(s);
    return static_cast<int>(springs_.size());
}

int World::add_constraint(const DistanceConstraint& c) {
    constraints_.push_back(c);
    return static_cast<int>(constraints_.size());
}

int World::add_pulley(const Pulley& p) {
    pulleys_.push_back(p);
    return static_cast<int>(pulleys_.size());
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

    last_dt_ = dt;
    for (auto& b : bodies_) {
        b.clear_accumulators();
        b.clear_impulses();
    }

    for (int i = 0; i < n; ++i) {
        integrate_one(h);
        // 碰撞**在每个子步内**求解。
        //
        // 曾经放在子步之外（每步一次）以求省 O(n²) 的开销，实测代价是：
        // dt=0.016 时球在"穿透 → 被推出 → 分离"之间跳，
        // 而 resolve_contact 在分离步会提前返回（vn > 0），于是那一步没有摩擦。
        // 结果 μs=0.9 的球在 30° 斜面上照样滑下去，且不同 μk 的球加速完全一样。
        // 现在每子步都解，接触状态连续，摩擦才真正起作用；
        // O(n²) × substeps 对教学规模（<100 刚体）完全可接受。
        resolve_collisions();
        resolve_tracks();
    }

    time_ += dt;
    ++step_index_;
}

void World::apply_springs() {
    for (const auto& s : springs_) {
        Body* A = find(s.a);
        if (!A) continue;
        Body* B = s.b != 0 ? find(s.b) : nullptr;
        if (s.b != 0 && !B) continue;  // 端点被删了就跳过，不要用悬空 id 造力

        const Vec2 pa = A->position;
        const Vec2 pb = B ? B->position : s.anchor;
        const Vec2 d = pb - pa;
        const double L = length(d);
        if (L <= 1e-9) continue;  // 两端重合，方向未定义

        const Vec2 n = d / L;
        const Vec2 va = A->velocity;
        const Vec2 vb = B ? B->velocity : Vec2{0.0, 0.0};
        const double rel_v = dot(vb - va, n);

        // f > 0 表示被拉伸，把 A 拉向 B
        const double f = s.k * (L - s.rest) + s.damping * rel_v;
        const Vec2 on_a = n * f;

        A->apply_force(on_a);
        if (B) B->apply_force(on_a * -1.0);
    }
}

void World::solve_constraints() {
    for (int it = 0; it < kConstraintIterations; ++it) {
        // ── 滑轮：|pa − 滑轮| + |pb − 滑轮| = length ──────────────────────
        //
        // 两段绳共用同一个张力，所以位置修正不能简单地各拉一半：
        // 沿每段绳的方向投影，再按逆质量分配。这里用最朴素的
        // "把绳长误差摊到两端、每端沿自己那段绳的方向移动" 近似，
        // 在中等迭代数下足够稳（正是 PBD 的常规做法）。
        for (const auto& p : pulleys_) {
            Body* A = find(p.a);
            if (!A) continue;
            Body* B = p.b != 0 ? find(p.b) : nullptr;
            if (p.b != 0 && !B) continue;

            const Vec2 pa = A->position;
            const Vec2 pb = B ? B->position : p.anchor_b;
            Vec2 da = pa - p.center;
            Vec2 db = pb - p.center;
            const double la = length(da);
            const double lb = length(db);
            if (la <= 1e-9 || lb <= 1e-9) continue;

            da = da / la;
            db = db / lb;

            const double err = (la + lb) - p.length;
            if (std::fabs(err) < 1e-9) continue;

            const double wA = A->inv_mass();
            const double wB = B ? B->inv_mass() : 0.0;
            const double wsum = wA + wB;
            if (wsum <= 0.0) continue;

            // 张开：把两端各自沿自己那段绳的方向**往滑轮收**；收短则相反。
            //
            // ⚠ 这里符号极易写反：err > 0 表示绳"太长"，两端应当被拉近，
            //    所以是 -= da。写成 += 会让误差越修越大，实测绳长从 5.84 一路
            //    涨到 12 m（两个球被推着飞出去）。
            const double half = err * 0.5 / wsum;
            A->position -= da * (half * wA);
            if (B) B->position -= db * (half * wB);

            // 速度投影：去掉沿各自绳方向的分离速度分量
            const double va = dot(A->velocity, da);
            const double vb = B ? dot(B->velocity, db) : 0.0;
            const double rel = va + vb;
            const double j = rel / wsum;
            A->velocity -= da * (j * wA);
            if (B) B->velocity -= db * (j * wB);

            // 记下这次速度修正折算的冲量（Δv·m = -da·j），供受力面板显示绳张力
            A->element_impulse -= da * j;
            if (B) B->element_impulse -= db * j;
        }

        for (const auto& c : constraints_) {
            Body* A = find(c.a);
            if (!A) continue;
            Body* B = c.b != 0 ? find(c.b) : nullptr;
            if (c.b != 0 && !B) continue;

            const double wA = A->inv_mass();
            const double wB = B ? B->inv_mass() : 0.0;
            const double wsum = wA + wB;
            if (wsum <= 0.0) continue;

            const Vec2 pa = A->position;
            const Vec2 pb = B ? B->position : c.anchor;
            const Vec2 d = pb - pa;
            const double L = length(d);
            if (L <= 1e-9) continue;

            const Vec2 n = d / L;
            const double err = L - c.length;

            // 绳（kind=0）**只能受拉**：两端比绳长短时绳子是松弛的，
            // 不施加任何约束。杆（kind=1）与铰链（kind=2）是双边的，照常约束。
            //
            // 不做这一步，绳和杆在数值上完全一样 —— 杆能"顶住"两端、绳不能，
            // 这是两者唯一该有的物理差别。
            if (c.kind == 0 && err < 0.0) continue;

            if (std::fabs(err) < 1e-9) continue;

            // ① 位置投影：按逆质量加权把两端拉回规定距离
            const double corr = err / wsum;
            A->position += n * (corr * wA);
            if (B) B->position -= n * (corr * wB);

            // ② 速度投影：去掉沿约束方向的相对速度。
            //    不做这一步的话，摆会沿着绳方向越荡越快（位置被拉回但速度没抵消），
            //    表现为"越摆越高"——能量凭空增加的经典 bug。
            const Vec2 va = A->velocity;
            const Vec2 vb = B ? B->velocity : Vec2{0.0, 0.0};
            const double rel_v = dot(vb - va, n);

            const double j = -rel_v / wsum;
            A->velocity -= n * (j * wA);
            if (B) B->velocity += n * (j * wB);
        }
    }
}

void World::resolve_collisions() {
    const std::size_t n = bodies_.size();

    // 多遍迭代：单遍解算时，一个接触的修正会破坏另一个接触的条件，
    // 堆叠就会"互相踩"，表现为整堆缓慢下沉或抖动。
    // 位置修正只在第一遍做（correct = iter == 0），否则每遍都推开一点，
    // 物体会被弹飞。
    constexpr int kIterations = 4;

    for (int iter = 0; iter < kIterations; ++iter) {
        const bool correct = (iter == 0);

        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t j = i + 1; j < n; ++j) {
                Body& A = bodies_[i];
                Body& B = bodies_[j];

                // 圆形内轨不是实心圆盘：它只在内侧接触（由 resolve_tracks 处理），
                // 不能进这里按圆盘做碰撞 —— 否则球会被"从外面顶开"。
                if (A.shape.kind == ShapeKind::CircleTrack ||
                    B.shape.kind == ShapeKind::CircleTrack) {
                    continue;
                }

                // 两个都推不动就没必要算
                if (A.inv_mass() + B.inv_mass() <= 0.0) continue;

                // 宽相位：外接圆。O(n²) 的代价在这一步被大幅削掉，
                // 因为绝大多数配对连包围圆都不相交。
                const double rr = A.bounding_radius() + B.bounding_radius();
                if (distance_sq(A.position, B.position) > rr * rr) continue;

                Contact c;
                // 两条通用路径覆盖全部组合：
                //   圆-圆、圆-多边形（盒/三角）、多边形-多边形（盒/三角 任意配对）
                if (is_polygon(A) && is_polygon(B)) {
                    if (polygon_polygon(A, B, c)) resolve_contact(A, B, c, correct);
                } else if (A.shape.kind == ShapeKind::Circle &&
                           B.shape.kind == ShapeKind::Circle) {
                    if (circle_circle(A, B, c)) resolve_contact(A, B, c, correct);
                } else if (A.shape.kind == ShapeKind::Circle) {
                    if (circle_polygon(A, B, c)) resolve_contact(A, B, c, correct);
                } else {
                    // B 是圆、A 是多边形：circle_polygon 的法线约定是"圆→多边形"，
                    // 实参换了位置，解算时也要换回来。
                    if (circle_polygon(B, A, c)) resolve_contact(B, A, c, correct);
                }
            }
        }
    }
}

/**
 * 圆形内轨（ShapeKind::CircleTrack）与动态圆形刚体的接触求解 —— **内轨模型**：
 *   · 只有球心在轨道圆内、且贴到内壁（dist ≥ R − r_ball）时才接触；
 *   · 法向力只能**指向圆心**（把球推回圆内），不能拉；
 *   · 支持不足时（例如到不了最高点的球）它自然沿抛物线落到轨道内部 —— 脱轨。
 * 这就是"小球在竖直圆轨道内侧运动"的模型，等价于只拉不推的绳，
 * 但它是**真实物体**（可出现在场景里、可被选中、可设摩擦）。
 */
void World::resolve_tracks() {
    for (Body& t : bodies_) {
        if (t.shape.kind != ShapeKind::CircleTrack) continue;
        const double R = t.shape.radius;
        for (Body& b : bodies_) {
            if (!b.is_dynamic()) continue;
            if (b.shape.kind != ShapeKind::Circle) continue;
            const Vec2 d = b.position - t.position;
            const double dist = length(d);
            if (dist <= 1e-9) continue;
            const double r_in = R - b.shape.radius;  // 球心可达的最大半径
            if (r_in <= 0.0) continue;
            // 只处理"从内侧贴壁"：圈内未贴壁 → 自由飞行；轨道外侧 → 内轨不接触
            if (dist < r_in - 1e-9) continue;
            if (dist > R + 1e-9) continue;

            const Vec2 n = d / dist;  // 圆心 → 球心（向外）
            // 贴壁判定：只有当球**向外**顶（vn > 0）时才算接触。
            // 没有这一条：球在斜面上滑向切点时 dist 落在 (r_in, R] 内也会被
            // 误判为"顶到内壁"，被提前拽到圆上并损失能量（实测临界 h 偏离 5r/2）。
            if (dot(b.velocity, n) <= 0.0) continue;
            // 弧段判定：不在轨道弧段内 → 不接触（"断开处"球直接飞出）
            {
                double rel = std::atan2(d.y, d.x) - t.shape.arc_start;
                const double two_pi = 2.0 * 3.14159265358979323846;
                while (rel < 0.0) rel += two_pi;
                while (rel >= two_pi) rel -= two_pi;
                if (rel > t.shape.arc_sweep) continue;
            }
            b.position -= n * (dist - r_in);  // 位置修正：推回内壁

            // 法向冲量：只去掉沿外法向的速度（e=0：持续接触，不弹跳）。
            // 这一步同时也是向心力的来源：每子步切向速度都会"探出"一个
            // v²h/r 的外向分量，被它消掉，正是 N·h/m。
            const double vn = dot(b.velocity, n);
            double jn = 0.0;
            if (vn > 0.0) {
                jn = b.mass * vn;
                b.velocity -= n * vn;
            }

            // 切向摩擦（第 5 问的轨道摩擦）：用轨道自身的摩擦系数，
            // 接触点在球的外侧 r_c = n·radius，切向速度含转动项 —— 球会滚。
            if (jn > 0.0) {
                const Vec2 rc = n * b.shape.radius;
                const Vec2 vc{b.velocity.x - b.angular_velocity * rc.y,
                              b.velocity.y + b.angular_velocity * rc.x};
                const Vec2 vt = vc - n * dot(vc, n);
                const double vl = length(vt);
                if (vl > 1e-9) {
                    const Vec2 tdir = vt / vl;
                    const double rt = cross(rc, tdir);
                    const double kt = b.inv_mass() + b.inv_inertia() * rt * rt;
                    if (kt > 0.0) {
                        const double need = -vl / kt;
                        const double jt = friction_impulse(need, jn,
                                                          t.material.friction_static,
                                                          t.material.friction_kinetic);
                        b.velocity += tdir * (jt * b.inv_mass());
                        b.angular_velocity += b.inv_inertia() * cross(rc, tdir * jt);
                    }
                }
            }
        }
    }
}

void World::integrate_one(double h) {
    // ① 清外力（冲量累计在 step 开头清过一次，这里不动它 ——
    //    约束/碰撞可能跨子步累积，每次都清会把显示用的平均值清掉）
    for (auto& b : bodies_) b.clear_accumulators();

    // ② 弹簧力（位置相关，一个子步内视为常量）
    apply_springs();

    // 外部力程序：弹簧之后、积分之前。
    // 放在这里而不是 step 开头，是因为 integrate_one 每个子步都会
    // clear_accumulators —— 放在开头的话只有第一个子步有力。
    apply_external_forces(h);

    // ③ 积分
    for (auto& b : bodies_) {
        if (!b.is_dynamic()) continue;
        const double inv_m = b.inv_mass();
        if (inv_m <= 0.0) continue;

        // 主动力（重力 + 阻尼，依赖速度）+ 本子步的外力（弹簧）
        const auto force_at = [&](const Vec2& v) { return active_force(b, v) + b.force; };

        switch (integrator) {
            case IntegratorKind::ExplicitEuler: {
                // 教学对照用：位置用**旧**速度更新。能量会单调增长。
                const Vec2 a = force_at(b.velocity) * inv_m;
                b.position += b.velocity * h;
                b.velocity += a * h;
                break;
            }

            case IntegratorKind::SemiImplicit: {
                // 默认：先更新速度，再用**新**速度更新位置。
                const Vec2 a = force_at(b.velocity) * inv_m;
                b.velocity += a * h;
                b.position += b.velocity * h;
                break;
            }

            case IntegratorKind::Verlet: {
                // 速度 Verlet：二阶精度，且只需两次力评估（这里力是解析式，很便宜）
                const Vec2 a1 = force_at(b.velocity) * inv_m;
                b.position += b.velocity * h + a1 * (0.5 * h * h);
                const Vec2 v_half = b.velocity + a1 * (0.5 * h);
                const Vec2 a2 = force_at(v_half) * inv_m;
                b.velocity = v_half + a2 * (0.5 * h);
                break;
            }

            case IntegratorKind::RK4: {
                // 对 (x, v) 做经典四阶。阻尼项线性依赖 v，故这里足够准。
                const Vec2 k1x = b.velocity;
                const Vec2 k1v = force_at(b.velocity) * inv_m;

                const Vec2 k2x = b.velocity + k1v * (0.5 * h);
                const Vec2 k2v = force_at(b.velocity + k1v * (0.5 * h)) * inv_m;

                const Vec2 k3x = b.velocity + k2v * (0.5 * h);
                const Vec2 k3v = force_at(b.velocity + k2v * (0.5 * h)) * inv_m;

                const Vec2 k4x = b.velocity + k3v * h;
                const Vec2 k4v = force_at(b.velocity + k3v * h) * inv_m;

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

    // ④ 距离约束（必须在每个子步内投影，见文件头）
    solve_constraints();
}

void World::resolve_ground(Body& b) const {
    if (!b.is_dynamic()) return;

    const double e = clamp(b.material.restitution, 0.0, 1.0);
    const double mu_s = b.material.friction_static;
    const double mu_k = b.material.friction_kinetic;

    /** 本步是否真的产生了接触。静止阈值只对它成立时才可以用。 */
    bool touched = false;

    // 在一个接触点上求解（法向 + 摩擦，都作用在接触点 → 产生力矩）。
    // n 由调用方给出：地面朝上、天花板朝下，逻辑完全对称。
    const auto solve_at = [&](const Vec2& pt, const Vec2& n) {
        const Vec2 r = pt - b.position;

        const double vn = dot(point_velocity(b, r), n);
        if (vn > 0.0) return;  // 正在离开这个面

        const double rn = cross(r, n);
        const double kn = b.inv_mass() + b.inv_inertia() * rn * rn;
        if (kn <= 0.0) return;

        const double jn = -(1.0 + restitution_at(vn, e)) * vn / kn;
        b.velocity += n * (jn * b.inv_mass());
        b.angular_velocity += b.inv_inertia() * cross(r, n * jn);
        b.contact_impulse += n * jn;
        b.contact_normal_impulse += n * jn;
        touched = true;

        // 摩擦：用接触点速度，球才会滚起来
        const Vec2 vp = point_velocity(b, r);
        const Vec2 tan_vec = vp - n * dot(vp, n);
        const double tl = length(tan_vec);
        if (tl <= 1e-9) return;

        const Vec2 t = tan_vec / tl;
        const double rt = cross(r, t);
        const double kt = b.inv_mass() + b.inv_inertia() * rt * rt;
        if (kt <= 0.0) return;

        const double need = -dot(vp, t) / kt;
        const double jt = friction_impulse(need, jn, mu_s, mu_k);
        b.velocity += t * (jt * b.inv_mass());
        b.angular_velocity += b.inv_inertia() * cross(r, t * jt);
        b.contact_impulse += t * jt;
        b.contact_tangent_impulse += t * jt;

        if (jn > 0.0) apply_rolling_resistance(b, jn);
    };

    // ── 地面（法线朝上）───────────────────────────────────────────────────
    if (ground.enabled) {
        Vec2 pts[4];
        int npts = 0;

        if (b.shape.kind == ShapeKind::Circle) {
            const double floor_y = ground.y + b.shape.radius;
            if (b.position.y < floor_y) {
                b.position.y = floor_y;
                pts[npts++] = Vec2{b.position.x, ground.y};
            }
        } else {
            Vec2 v[4];
            const int n = shape_vertices(b, v);
            double lowest = 1e300;
            for (int i = 0; i < n; ++i) lowest = std::fmin(lowest, v[i].y);
            if (lowest < ground.y) {
                const double lift = ground.y - lowest;
                b.position.y += lift;
                for (int i = 0; i < n; ++i) {
                    v[i].y += lift;
                    if (v[i].y - ground.y <= 1e-6) pts[npts++] = v[i];
                }
            }
        }
        const Vec2 up{0.0, 1.0};
        for (int k = 0; k < npts; ++k) solve_at(pts[k], up);
    }

    // ── 天花板（法线朝下，与地面完全镜像）─────────────────────────────────
    if (ceiling.enabled) {
        Vec2 pts[4];
        int npts = 0;

        if (b.shape.kind == ShapeKind::Circle) {
            const double top = ceiling.y - b.shape.radius;
            if (b.position.y > top) {
                b.position.y = top;
                pts[npts++] = Vec2{b.position.x, ceiling.y};
            }
        } else {
            Vec2 v[4];
            const int n = shape_vertices(b, v);
            double highest = -1e300;
            for (int i = 0; i < n; ++i) highest = std::fmax(highest, v[i].y);
            if (highest > ceiling.y) {
                const double drop = highest - ceiling.y;
                b.position.y -= drop;
                for (int i = 0; i < n; ++i) {
                    v[i].y -= drop;
                    if (ceiling.y - v[i].y <= 1e-6) pts[npts++] = v[i];
                }
            }
        }
        const Vec2 down{0.0, -1.0};
        for (int k = 0; k < npts; ++k) solve_at(pts[k], down);
    }

    // 静止阈值：不做的话重力每步把物体压进地面一点、法向冲量又弹起一点，
    // 静止物体永远在肉眼可见地抖。
    //
    // ⚠ 只在**本步真的接触过**时才清零。早先无条件执行，
    //    会把每个子步重力给的那点速度（g·h ≈ 0.039 m/s）直接吃掉，
    //    表现是"所有物体都不下落"——一个足以让全部动力学失效的坑。
    if (touched && std::fabs(b.velocity.y) < 0.08) b.velocity.y = 0.0;
}

ForceReport World::forces_of(int id) const {
    const Body* b = find(id);
    if (!b) return ForceReport{};

    // ① 恒定的主动力 + 地面（force/forces.hpp）
    ForceReport r = analyze_forces(*b, gravity, ground);

    // ② 弹簧力（真实力，直接算）
    for (const auto& s : springs_) {
        if (s.a != id && s.b != id) continue;
        const Body* A = find(s.a);
        const Body* B = s.b != 0 ? find(s.b) : nullptr;
        if (!A) continue;
        if (s.b != 0 && !B) continue;

        const Vec2 pa = A->position;
        const Vec2 pb = B ? B->position : s.anchor;
        const Vec2 d = pb - pa;
        const double L = length(d);
        if (L <= 1e-9) continue;

        const Vec2 n = d / L;
        const Vec2 va = A->velocity;
        const Vec2 vb = B ? B->velocity : Vec2{0.0, 0.0};
        const double f = s.k * (L - s.rest) + s.damping * dot(vb - va, n);
        const Vec2 on_a = n * f;
        const Vec2 on_this = (s.a == id) ? on_a : on_a * -1.0;

        r.items.push_back({"spring", "弹簧力 F_s", on_this});
        r.net += on_this;
    }

    // ③ 距离约束：**解析**求张力。
    //
    //    曾经用「速度投影冲量 / dt」折算，实测明显偏小 ——
    //    摆到接近水平时显示 2.84 N，而正确值是 4.04 N。
    //    原因是真正提供向心加速度的是**位置投影**，它不产生速度冲量，
    //    自然不会被记进冲量里。所以约束力只能解析算：
    //
    //        T = m·v_t²/L − m·(g·n)        （n 由物体指向锚点）
    //        T = μ·v_rel_t²/L              （两端都是刚体，μ 为约化质量）
    for (const auto& c : constraints_) {
        if (c.a != id && c.b != id) continue;
        const Body* A = find(c.a);
        const Body* B = c.b != 0 ? find(c.b) : nullptr;
        if (!A) continue;
        if (c.b != 0 && !B) continue;

        const Vec2 pa = A->position;
        const Vec2 pb = B ? B->position : c.anchor;
        const Vec2 d = pb - pa;
        const double L = length(d);
        if (L <= 1e-9) continue;
        const Vec2 n = d / L;  // A → 另一端

        Vec2 force_on_a{0.0, 0.0};
        if (!B) {
            // 一端固定：向心项 + 重力沿径向的分量
            const Vec2 v = A->velocity;
            const double v_n = dot(v, n);
            const double v_t_sq = std::fmax(0.0, length_sq(v) - v_n * v_n);
            const double m = A->mass;
            double T = m * (v_t_sq / c.length) - m * dot(gravity, n);
            // 绳不能受压：解析式给出负值时说明它"想推"，但绳子做不到，取 0。
            // 杆可以受压（T < 0 表示杆被压缩、对物体是推力），保留原值。
            if (c.kind == 0 && T < 0.0) T = 0.0;
            force_on_a = n * T;
        } else if (A->mass > 0.0 && B->mass > 0.0) {
            // 两端都是刚体：只有相对切向速度产生张力
            const double mu = (A->mass * B->mass) / (A->mass + B->mass);
            const Vec2 vrel = B->velocity - A->velocity;
            const double vrel_n = dot(vrel, n);
            const double vrel_t_sq = std::fmax(0.0, length_sq(vrel) - vrel_n * vrel_n);
            force_on_a = n * (mu * (vrel_t_sq / c.length));
        }

        const Vec2 on_this = (c.a == id) ? force_on_a : force_on_a * -1.0;
        if (length_sq(on_this) > 1e-18) {
            r.items.push_back({"constraint", "绳张力 T（约束反作用）", on_this});
            r.net += on_this;
        }
    }

    // ④ 接触力：直接取求解器施加的**法向**与**切向**冲量，按「平均力 = 冲量/dt」折算。
    //
    //    这样得到的 N 与 f 天然垂直于/沿着**真实接触面** ——
    //    斜面就是垂直斜面的支持力、沿斜面的摩擦力，不会再出现
    //    "斜面上却显示竖直支持力"这种错（那是早先另算一套水平地面公式造成的）。
    //
    //    被"固定"的物体不显示：它由外部约束托着，画出来的力没有意义。
    const double dt = last_dt_;
    if (b->is_dynamic() && dt > 1e-12) {
        const Vec2 n_force = b->contact_normal_impulse * (1.0 / dt);
        const Vec2 f_force = b->contact_tangent_impulse * (1.0 / dt);

        if (length_sq(n_force) > 1e-18) {
            r.items.push_back({"normal", "支持力 N（垂直接触面）", n_force});
            r.net += n_force;
        }
        if (length_sq(f_force) > 1e-18) {
            r.items.push_back({"friction", "摩擦力 f（沿接触面）", f_force});
            r.net += f_force;
        }
    }

    // ⑤ 滑轮绳张力：没有解析式，用求解器实际施加的冲量折算
    if (b->is_dynamic() && dt > 1e-12 && length_sq(b->element_impulse) > 1e-18) {
        const Vec2 t_force = b->element_impulse * (1.0 / dt);
        r.items.push_back({"pulley", "绳张力 T（滑轮）", t_force});
        r.net += t_force;
    }

    return r;
}

double World::kinetic_energy() const {
    double e = 0.0;
    for (const auto& b : bodies_) {
        if (b.is_dynamic()) e += b.kinetic_energy();
    }
    return e;
}

double World::potential_energy() const {
    // 重力势能：PE = -m·(g · (x - x0))，零势能面取地面。
    double e = 0.0;
    for (const auto& b : bodies_) {
        if (!b.is_dynamic()) continue;
        const Vec2 rel{b.position.x, b.position.y - ground.y};
        e += -b.mass * dot(gravity, rel);
    }
    // 弹性势能：½k(L - L0)²。
    // 少了这一项，弹簧振子的"总能量"会看起来剧烈变化 —— 那是统计口径错了，
    // 不是积分器不守恒。能量诊断必须把弹簧的能量算进去才有意义。
    for (const auto& s : springs_) {
        const Body* A = find(s.a);
        if (!A) continue;
        const Body* B = s.b != 0 ? find(s.b) : nullptr;
        if (s.b != 0 && !B) continue;
        const Vec2 pa = A->position;
        const Vec2 pb = B ? B->position : s.anchor;
        const double ext = length(pb - pa) - s.rest;
        e += 0.5 * s.k * ext * ext;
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

namespace mf {

void World::apply_external_forces(double h) {
    if (!force_rules_ || force_rules_->empty()) return;

    for (const force::Rule& rule : *force_rules_) {
        if (!rule.err.empty()) continue;  // 编译失败的规则整条跳过

        for (auto& b : bodies_) {
            if (!b.is_dynamic()) continue;

            if (rule.target == force::TargetKind::Id && b.id != rule.body_id) continue;
            if (rule.target == force::TargetKind::Shape &&
                static_cast<int>(b.shape.kind) != rule.shape) {
                continue;
            }

            switch (rule.kind) {
            case force::RuleKind::Constant:
                b.force += Vec2{rule.fx, rule.fy};
                break;
            case force::RuleKind::Drag:
                // F = -k·v：线性阻尼，最常用的"空气阻力"
                b.force += Vec2{-rule.k * b.velocity.x, -rule.k * b.velocity.y};
                break;
            case force::RuleKind::Expr: {
                force::VarSet v;
                v.t = time_;
                v.dt = h;
                v.x = b.position.x;
                v.y = b.position.y;
                v.vx = b.velocity.x;
                v.vy = b.velocity.y;
                v.m = b.mass;
                v.id = static_cast<double>(b.id);
                const double fx = rule.ex.eval(v);
                const double fy = rule.ey.eval(v);
                // 非有限值整条丢弃：一个 NaN 会在几帧内污染整个场景
                if (std::isfinite(fx) && std::isfinite(fy)) {
                    b.force += Vec2{fx, fy};
                }
                break;
            }
            }
        }
    }
}

}  // namespace mf
