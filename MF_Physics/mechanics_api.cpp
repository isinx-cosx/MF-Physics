// mechanics_api.cpp — 世界与刚体动力学的 JSON 分发层。
//
// 注册 7 个 action：
//   world_create / world_reset / world_add_body / world_remove_body /
//   world_step / world_state / world_forces
//
// 一条贯穿始终的约定：**返回的是全量快照**。物理系统的增量在数值上不稳定，
// 用增量重放会累积漂移；快照每帧覆盖，前端永远与引擎一致。
//
// 受力的两个出口用同一份计算（force/forces.hpp）：
//   · `world_state` 里每个刚体带 `forces` 数组 —— 界面不用再发一次请求；
//   · `world_forces` 单独问一个刚体 —— 调试时更省事。

#include "api_helpers.h"
#include "json.hpp"
#include "registry.hpp"

#include "core/body.hpp"
#include "core3d/world3d.hpp"

#include <mutex>
#include "core/integrator.hpp"
#include "core/vec.hpp"
#include "core/world.hpp"
#include "force/forces.hpp"

#include <string>

// ── 外部力程序 ─────────────────────────────────────────────────────────────
// 规则由 API 层持有，World 只执行（见 world.hpp 的 set_force_rules）。
// 用 mutex 保护：动作调用与 step 可能在不同线程。
static std::vector<mf::force::Rule>& force_rules() {
    static std::vector<mf::force::Rule> rules;
    // 首次取用即把规则容器绑定到世界。
    // 容器地址不变，之后改内容立刻生效，不需要重复绑定。
    //
    // ⚠ lambda 里**必须直接捕获 rules**，不能调 force_rules()：
    //    那会在静态初始化进行中重入本函数，卡死在编译器的初始化守卫上
    //    （实测表现为构建/测试永久挂起，CPU 为 0）。
    static const bool bound = [&] {
        mf::world().set_force_rules(&rules);
        return true;
    }();
    (void)bound;
    return rules;
}
static std::mutex& force_mutex() {
    static std::mutex m;
    return m;
}

namespace {

using mf::api::arg_error;
using mf::api::get_bool_opt;
using mf::api::get_double;
using mf::api::get_double_opt;
using mf::api::get_int;
using mf::api::get_int_opt_bounded;
using mf::api::get_string_opt;
using mf::api::make_handler;
using mf::json::Value;

using mf::Body;
using mf::BodyKind;
using mf::ForceReport;
using mf::ShapeKind;
using mf::Vec2;
using mf::World;

/// 引擎里同时存在的刚体上限。上限的作用是防止一次调用就分配出一个跑不完的东西。
constexpr int kMaxBodies = 1000;

bool same(const char* a, const char* b) {
    if (!a || !b) return false;
    for (int i = 0;; ++i) {
        if (a[i] != b[i]) return false;
        if (a[i] == '\0') return true;
    }
}

Value vec2_value(const Vec2& v) {
    Value o = mf::json::Value::make_object();
    o.set("x", Value(v.x));
    o.set("y", Value(v.y));
    o.set("magnitude", Value(mf::length(v)));
    return o;
}

Value forces_value(const ForceReport& r) {
    Value arr = Value::make_array();
    for (const auto& f : r.items) {
        Value o = mf::json::Value::make_object();
        o.set("name", Value(f.name));
        o.set("label", Value(f.label));
        o.set("fx", Value(f.value.x));
        o.set("fy", Value(f.value.y));
        o.set("magnitude", Value(mf::length(f.value)));
        arr.push_back(std::move(o));
    }
    return arr;
}

Value body_value(const Body& b, const World& w) {
    // 用 world 的**完整**受力分解：除重力/阻尼/地面外，还包括弹簧、约束、碰撞。
    // 早期版本这里调 analyze_forces（只有基础力），于是弹簧振子和单摆的受力图里
    // 看不到弹簧与绳 —— 界面"看起来"少了一个力，实际是取数取窄了。
    const ForceReport fr = w.forces_of(b.id);

    Value o = mf::json::Value::make_object();
    o.set("id", Value(static_cast<long long>(b.id)));
    o.set("x", Value(b.position.x));
    o.set("y", Value(b.position.y));
    o.set("vx", Value(b.velocity.x));
    o.set("vy", Value(b.velocity.y));
    o.set("angle", Value(b.angle));
    o.set("angularVelocity", Value(b.angular_velocity));
    o.set("mass", Value(b.mass));
    o.set("speed", Value(b.speed()));
    // 材质三件套：界面上要能看见"这个物体的 μs / μk / e 到底是多少"，
    // 否则调参时只能靠猜默认材质是什么值。
    o.set("restitution", Value(b.material.restitution));
    o.set("frictionStatic", Value(b.material.friction_static));
    o.set("frictionKinetic", Value(b.material.friction_kinetic));
    o.set("rollingResistance", Value(b.material.rolling_resistance));
    o.set("kind", Value(b.kind == BodyKind::Static     ? "static"
                        : b.kind == BodyKind::Kinematic ? "kinematic"
                                                        : "dynamic"));
    o.set("shape", Value(b.shape.kind == ShapeKind::Circle      ? "circle"
                        : b.shape.kind == ShapeKind::Box         ? "box"
                        : b.shape.kind == ShapeKind::CircleTrack ? "circle_track"
                                                                 : "triangle"));
    o.set("radius", Value(b.shape.radius));
    o.set("halfW", Value(b.shape.half_w));
    o.set("halfH", Value(b.shape.half_h));
    // 圆形内轨的弧段（世界坐标，从 +x 逆时针起算）：前端据此画出"有入口和出口"的圆环
    o.set("arcStart", Value(b.shape.arc_start));
    o.set("arcSweep", Value(b.shape.arc_sweep));

    // 三角形把三个**局部**顶点一并给出，前端据此绘制（形状定义只有一个真源）
    if (b.shape.kind == ShapeKind::Triangle) {
        Value vs = Value::make_array();
        for (int i = 0; i < 3; ++i) vs.push_back(vec2_value(b.shape.tri_vertex(i)));
        o.set("vertices", std::move(vs));
    }
    o.set("grounded", Value(mf::on_ground(b, w.ground)));

    o.set("forces", forces_value(fr));
    o.set("net", vec2_value(fr.net));
    return o;
}

Value world_header(const World& w) {
    Value o = mf::json::Value::make_object();
    o.set("step", Value(w.step_index()));
    o.set("time", Value(w.time()));
    o.set("gravity", vec2_value(w.gravity));
    o.set("integrator", Value(mf::integrator_name(w.integrator)));

    Value g = Value::make_object();
    g.set("enabled", Value(w.ground.enabled));
    g.set("y", Value(w.ground.y));
    // 摩擦/恢复系数**不在**地面上：它们是物体的材质属性（见 forces.hpp 的说明）
    o.set("ground", std::move(g));

    Value c = Value::make_object();
    c.set("enabled", Value(w.ceiling.enabled));
    c.set("y", Value(w.ceiling.y));
    o.set("ceiling", std::move(c));

    o.set("bodyCount", Value(static_cast<long long>(w.body_count())));
    o.set("springCount", Value(static_cast<long long>(w.springs().size())));
    o.set("constraintCount", Value(static_cast<long long>(w.constraints().size())));
    o.set("pulleyCount", Value(static_cast<long long>(w.pulleys().size())));

    // ── 元件列表：前端要靠它画弹簧折线、杆、铰链、滑轮 ──────────────────
    //
    // 只给**几何与类型**，不给任何中间物理量 —— 张力在每帧的 forces 里，
    // 这里给的是"画什么"，两者不混。
    Value springs = Value::make_array();
    for (const auto& s : w.springs()) {
        Value e = Value::make_object();
        e.set("a", Value(static_cast<long long>(s.a)));
        e.set("b", Value(static_cast<long long>(s.b)));
        e.set("ax", Value(s.anchor.x));
        e.set("ay", Value(s.anchor.y));
        e.set("k", Value(s.k));
        e.set("rest", Value(s.rest));
        springs.push_back(std::move(e));
    }
    o.set("springs", std::move(springs));

    Value cons = Value::make_array();
    for (const auto& k : w.constraints()) {
        Value e = Value::make_object();
        e.set("a", Value(static_cast<long long>(k.a)));
        e.set("b", Value(static_cast<long long>(k.b)));
        e.set("ax", Value(k.anchor.x));
        e.set("ay", Value(k.anchor.y));
        e.set("length", Value(k.length));
        e.set("kind", Value(static_cast<long long>(k.kind)));  // 0 绳 / 1 杆 / 2 铰链
        cons.push_back(std::move(e));
    }
    o.set("constraints", std::move(cons));

    Value pulls = Value::make_array();
    for (const auto& p : w.pulleys()) {
        Value e = Value::make_object();
        e.set("a", Value(static_cast<long long>(p.a)));
        e.set("b", Value(static_cast<long long>(p.b)));
        e.set("cx", Value(p.center.x));
        e.set("cy", Value(p.center.y));
        e.set("bx", Value(p.anchor_b.x));
        e.set("by", Value(p.anchor_b.y));
        e.set("length", Value(p.length));
        e.set("radius", Value(p.radius));
        pulls.push_back(std::move(e));
    }
    o.set("pulleys", std::move(pulls));

    return o;
}

/**
 * 三维世界只有一个实例。
 *
 * 与 2D 的 `mf::world()` 保持一致：真值唯一，前端每帧拿全量快照。
 * 多世界会立刻带来"哪个是当前"的同步问题。
 */
mf::r3::World3D& world3d_instance() {
    static mf::r3::World3D w;
    return w;
}

/**
 * 保护三维世界的互斥量。
 *
 * 为什么必须有：三维世界有两个访问者 ——
 *   · 网页线程（host object 同步调用 world3d_step / add_*）
 *   · 渲染线程（每帧调 world3d_fill_instances 取实例缓冲）
 * 没有锁就会出现"渲染读到半步状态"或偶发崩溃，而且极难复现。
 */
std::mutex& world3d_mutex() {
    static std::mutex m;
    return m;
}

/**
 * 三维视口是否应该显示。
 *
 * 由前端在进入/离开「三维运动」时通过 world3d_ui 设置。
 * 宿主拿不到"当前是哪个维度"，只能由前端告知 —— 否则视口会一直
 * 盖在二维画布上（这正是用户报的问题）。
 */
bool& world3d_visible() {
    static bool v = false;
    return v;
}

/**
 * 前端上报的三维视口矩形（逻辑像素）与可见性。
 *
 * 为什么必须由前端上报：原生子窗口不会跟着网页滚动。
 * 页面滚到哪里、槽位是否还在可视区，只有前端知道。
 * 顺序：x, y, w, h, visible(0/1)
 */
float* world3d_viewport_store() {
    static float r[5] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    return r;
}

void register_all() {
    // ── world_create ───────────────────────────────────────────────────────
    mf::registry::register_function(
        "world_create",
        make_handler(
            [](const Value& args) {
                World& w = mf::world();

                if (args.is_object() && args.has("gravity_x")) {
                    w.gravity.x = get_double(args, "gravity_x");
                }
                if (args.is_object() && args.has("gravity_y")) {
                    w.gravity.y = get_double(args, "gravity_y");
                }
                if (args.is_object() && args.has("ground_y")) {
                    w.ground.y = get_double(args, "ground_y");
                }
                // ⚠ 这里**不再**接受 ground_friction / ground_restitution。
                //   摩擦与恢复系数是物体的材质属性（不同材质的球应弹得不一样），
                //   放在地面上会让"多球弹跳对照"根本失效。
                //   旧调用方仍传这两个键时会被忽略 —— 不报错是因为它们无害，
                //   但设置它们不会有任何效果，故在文档里明确写出。
                // 天花板：可关闭。关掉时物体能飞到视口上方去。
                w.ceiling.enabled = get_bool_opt(args, "ceiling_enabled", w.ceiling.enabled);
                if (args.is_object() && args.has("ceiling_y")) {
                    w.ceiling.y = get_double(args, "ceiling_y");
                }
                w.ground.enabled = get_bool_opt(args, "ground_enabled", w.ground.enabled);

                if (args.is_object() && args.has("integrator")) {
                    const std::string name = get_string_opt(args, "integrator", "");
                    mf::IntegratorKind k{};
                    if (!mf::integrator_from_name(name.c_str(), k)) {
                        throw arg_error("integrator 只接受 euler / semi_implicit / verlet / rk4，收到：" +
                                        name);
                    }
                    w.integrator = k;
                }

                if (get_bool_opt(args, "reset", false)) w.reset();

                Value out = world_header(w);
                out.set("ok", Value(true));
                return out;
            },
            "{gravity_x?: number, gravity_y?: number, ground_y?: number, "
            "ground_enabled?: bool, ceiling_enabled?: bool, ceiling_y?: number, "
            "integrator?: string, reset?: bool}"));

    // ── world_reset ────────────────────────────────────────────────────────
    mf::registry::register_function(
        "world_reset",
        make_handler(
            [](const Value&) {
                mf::world().reset();
                Value out = world_header(mf::world());
                out.set("ok", Value(true));
                return out;
            },
            "{}（无参数）"));

    // ── world_add_body ─────────────────────────────────────────────────────
    mf::registry::register_function(
        "world_add_body",
        make_handler(
            [](const Value& args) {
                World& w = mf::world();
                if (static_cast<int>(w.body_count()) >= kMaxBodies) {
                    throw arg_error("刚体数量已达上限 " + std::to_string(kMaxBodies) +
                                    "。需要更多请分批仿真——单场景刚体数直接决定每帧的"
                                    "碰撞检测规模。");
                }

                const std::string shape = get_string_opt(args, "shape", "circle");
                const Vec2 pos{get_double(args, "x"), get_double(args, "y")};
                const Vec2 vel{get_double_opt(args, "vx", 0.0),
                               get_double_opt(args, "vy", 0.0)};
                const double angle = get_double_opt(args, "angle", 0.0);

                // 材质：按名字取预设，未知名字要报错而不是静默用默认值
                mf::Material mat = mf::materials::neutral();
                const std::string matName = get_string_opt(args, "material", "");
                if (!matName.empty()) {
                    if (!mf::materials::by_name(matName.c_str(), mat)) {
                        throw arg_error(
                            "material 只接受 steel / rubber / ice / wood / stone / foam，收到：" +
                            matName);
                    }
                }

                Body b;
                b.material = mat;

                if (same(shape.c_str(), "circle")) {
                    const double radius = get_double_opt(args, "radius", 0.5);
                    if (!(radius > 0.0)) throw arg_error("radius 必须为正数");
                    b = Body::make_circle(radius, 1.0, pos);
                } else if (same(shape.c_str(), "box")) {
                    const double width = get_double_opt(args, "width", 1.0);
                    const double height = get_double_opt(args, "height", 1.0);
                    if (!(width > 0.0) || !(height > 0.0)) {
                        throw arg_error("width / height 必须为正数");
                    }
                    b = Body::make_box(width, height, 1.0, pos, angle);
                } else if (same(shape.c_str(), "triangle")) {
                    const double width = get_double_opt(args, "width", 1.0);
                    const double height = get_double_opt(args, "height", 1.0);
                    if (!(width > 0.0) || !(height > 0.0)) {
                        throw arg_error("width / height 必须为正数");
                    }
                    b = Body::make_triangle(width, height, 1.0, pos, angle);
                } else if (same(shape.c_str(), "circle_track")) {
                    // 圆形内轨：静止圆环，小球只能从内侧接触（见 World::resolve_tracks）
                    const double radius = get_double_opt(args, "radius", 1.0);
                    if (!(radius > 0.0)) throw arg_error("radius 必须为正数");
                    b = Body::make_circle_track(radius, pos);
                    // 弧段：默认整圈；给 arc_start_deg / arc_deg 可只保留一段弧
                    if (args.is_object() && args.has("arc_start_deg")) {
                        b.shape.arc_start = get_double(args, "arc_start_deg") * 3.14159265358979323846 / 180.0;
                    }
                    if (args.is_object() && args.has("arc_deg")) {
                        b.shape.arc_sweep = get_double(args, "arc_deg") * 3.14159265358979323846 / 180.0;
                    }
                } else {
                    throw arg_error(
                        "shape 只接受 circle / box / triangle / circle_track，收到：" + shape);
                }

                b.material = mat;
                b.velocity = vel;
                b.angle = angle;

                // 单个刚体的材质覆写。
                // 为什么需要：预设材质是"现实值"（橡胶的线性阻尼 0.05），
                // 而教学演示常要**理想条件**（无阻尼 + e=1 的完全弹性碰撞）。
                // 没有覆写就只能自己造一堆材质预设，越加越乱。
                if (args.is_object() && args.has("restitution")) {
                    const double e = get_double(args, "restitution");
                    if (e < 0.0 || e > 1.0) {
                        throw arg_error("restitution 应在 [0, 1]：收到 " +
                                        std::to_string(e));
                    }
                    b.material.restitution = e;
                }
                if (args.is_object() && args.has("linear_damping")) {
                    const double d = get_double(args, "linear_damping");
                    if (d < 0.0) throw arg_error("linear_damping 不能为负");
                    b.material.linear_damping = d;
                }
                if (args.is_object() && args.has("friction")) {
                    const double f = get_double(args, "friction");
                    if (f < 0.0) throw arg_error("friction 不能为负");
                    b.material.friction_static = f;
                    b.material.friction_kinetic = f;
                }
                // 静/动摩擦因数分开给。「斜面能不能站住」只由 μs 决定，
                // 「滑动时受多大阻力」只由 μk 决定 —— 合成一个数就做不出临界角。
                if (args.is_object() && args.has("friction_static")) {
                    const double f = get_double(args, "friction_static");
                    if (f < 0.0) throw arg_error("friction_static 不能为负");
                    b.material.friction_static = f;
                }
                if (args.is_object() && args.has("friction_kinetic")) {
                    const double f = get_double(args, "friction_kinetic");
                    if (f < 0.0) throw arg_error("friction_kinetic 不能为负");
                    b.material.friction_kinetic = f;
                }

                // 质量：未指定时按「密度 × 面积 × 厚度 1 m」估算，
                // 这样不同材质的同类物体惯量关系才说得通。
                if (args.is_object() && args.has("mass")) {
                    b.mass = get_double(args, "mass");
                    if (!(b.mass > 0.0)) throw arg_error("mass 必须为正数");
                } else {
                    b.mass = mat.density * b.shape.area();
                    if (!(b.mass > 0.0)) b.mass = 1.0;
                }

                if (get_bool_opt(args, "static", false)) {
                    b.kind = BodyKind::Static;
                    b.velocity = Vec2{0.0, 0.0};
                }

                const int id = w.add_body(b);

                Value out = Value::make_object();
                out.set("id", Value(static_cast<long long>(id)));
                const Body* added = w.find(id);
                if (added) out.set("body", body_value(*added, w));
                return out;
            },
            "{shape: \"circle\"|\"box\", x: number, y: number, radius?: number, "
            "width?: number, height?: number, mass?: number, vx?: number, vy?: number, "
            "angle?: number, material?: string, static?: bool, restitution?: number, "
            "linear_damping?: number, friction?: number, friction_static?: number, "
            "friction_kinetic?: number}"));

    // ── world_remove_body ──────────────────────────────────────────────────
    mf::registry::register_function(
        "world_remove_body",
        make_handler(
            [](const Value& args) {
                const long long id = get_int(args, "id");
                const bool ok = mf::world().remove_body(static_cast<int>(id));
                Value out = Value::make_object();
                out.set("ok", Value(ok));
                if (!ok) {
                    // 不是错误信封：删一个不存在的 id 是幂等操作，调用方可用它做"确保不在"
                    out.set("note", Value("该 id 不存在（可能已删除）"));
                }
                return out;
            },
            "{id: int}"));

    // ── world_set_body ─────────────────────────────────────────────────────
    //
    // 拖拽改位置、以及将来属性面板编辑的入口。
    // 语义是**直接改写状态**（teleport），不做力的施加 —— 拖拽是编辑操作，
    // 不是物理交互，用弹簧去拉会让物体拖起来像果冻。
    // 同时把速度清零：否则松手后物体会带着拖动过程中积累的速度飞出去。
    mf::registry::register_function(
        "world_set_body",
        make_handler(
            [](const Value& args) {
                World& w = mf::world();
                const long long raw = get_int(args, "id");
                const int id = static_cast<int>(raw);
                Body* b = w.find(id);
                if (!b) {
                    throw arg_error("找不到 id 为 " + std::to_string(id) +
                                    " 的刚体。先调 world_state 看现有 id。");
                }

                // ── 固定 / 解除固定（**必须最先处理**）─────────────────────
                // 固定 = 静态体：不受力、不积分、位置不变，但**仍然参与碰撞**
                // （别的物体能撞在它上面）。resolve_collisions 只跳过
                // "两边都推不动"的配对，所以静态体挡得住动态体。
                //
                // 放在最前是因为后面 mass 的校验要看"改完之后"的动能状态：
                // 若先处理 mass，"解除固定 + 同时改质量"会被误判成
                // "在给固定物体改质量"而报错（实际改完就不再固定了）。
                if (args.is_object() && args.has("static")) {
                    const bool fixed = get_bool_opt(args, "static", false);
                    b->kind = fixed ? BodyKind::Static : BodyKind::Dynamic;
                    if (fixed) {
                        b->velocity = Vec2{0.0, 0.0};
                        b->angular_velocity = 0.0;
                        b->force = Vec2{0.0, 0.0};
                        b->torque = 0.0;
                        // 固定后旧的接触冲量必须清掉，否则受力面板会继续显示
                        // "被压在身上的力"，而那已经与当前状态无关
                        b->clear_impulses();
                    }
                }

                if (args.is_object() && args.has("x")) b->position.x = get_double(args, "x");
                if (args.is_object() && args.has("y")) b->position.y = get_double(args, "y");
                if (args.is_object() && args.has("angle")) {
                    b->angle = mf::wrap_angle(get_double(args, "angle"));
                }
                if (args.is_object() && args.has("vx")) b->velocity.x = get_double(args, "vx");
                if (args.is_object() && args.has("vy")) b->velocity.y = get_double(args, "vy");

                // ── 几何 / 材质 的可编辑字段 ────────────────────────────────
                //
                // 为什么要能改：改尺寸/质量/摩擦系数是调参的主要动作，
                // 每次都"删掉重建"会丢掉速度与位置，调参变成反复摆场景。
                if (args.is_object() && args.has("radius")) {
                    if (b->shape.kind != ShapeKind::Circle) {
                        throw arg_error("radius 只对圆形有效；当前形状是 box/triangle");
                    }
                    const double r = get_double(args, "radius");
                    if (!(r > 0.0)) throw arg_error("radius 必须为正数");
                    b->shape.radius = r;
                }
                if (args.is_object() && (args.has("width") || args.has("height"))) {
                    if (b->shape.kind == ShapeKind::Circle) {
                        throw arg_error("width/height 对圆形无效，请改 radius");
                    }
                    if (args.has("width")) {
                        const double v = get_double(args, "width");
                        if (!(v > 0.0)) throw arg_error("width 必须为正数");
                        b->shape.half_w = v * 0.5;
                    }
                    if (args.has("height")) {
                        const double v = get_double(args, "height");
                        if (!(v > 0.0)) throw arg_error("height 必须为正数");
                        b->shape.half_h = v * 0.5;
                    }
                }
                if (args.is_object() && args.has("mass")) {
                    if (!b->is_dynamic()) {
                        throw arg_error("固定物体没有可改的质量（它对加速度无影响）");
                    }
                    const double m = get_double(args, "mass");
                    if (!(m > 0.0)) throw arg_error("mass 必须为正数");
                    b->mass = m;
                }
                if (args.is_object() && args.has("restitution")) {
                    const double e = get_double(args, "restitution");
                    if (e < 0.0 || e > 1.0) throw arg_error("restitution 应在 [0, 1]");
                    b->material.restitution = e;
                }
                if (args.is_object() && args.has("friction_static")) {
                    const double f = get_double(args, "friction_static");
                    if (f < 0.0) throw arg_error("friction_static 不能为负");
                    b->material.friction_static = f;
                }
                if (args.is_object() && args.has("friction_kinetic")) {
                    const double f = get_double(args, "friction_kinetic");
                    if (f < 0.0) throw arg_error("friction_kinetic 不能为负");
                    b->material.friction_kinetic = f;
                }
                if (args.is_object() && args.has("rolling_resistance")) {
                    const double r = get_double(args, "rolling_resistance");
                    if (r < 0.0) throw arg_error("rolling_resistance 不能为负");
                    b->material.rolling_resistance = r;
                }

                // ── 固定 / 解除固定 已在函数开头处理 ─────────────────────────

                // 拖拽/编辑后不要残留上一帧的力与冲量，否则显示会闪一下旧值
                b->clear_accumulators();
                b->clear_impulses();

                Value out = Value::make_object();
                out.set("ok", Value(true));
                out.set("body", body_value(*b, w));
                return out;
            },
            "{id: int, x?: number, y?: number, angle?: number, vx?: number, vy?: number, "
            "radius?: number, width?: number, height?: number, mass?: number, "
            "restitution?: number, friction_static?: number, friction_kinetic?: number, "
            "static?: bool}"));

    // ── world_add_spring ───────────────────────────────────────────────────
    mf::registry::register_function(
        "world_add_spring",
        make_handler(
            [](const Value& args) {
                World& w = mf::world();

                mf::Spring s;
                s.a = static_cast<int>(get_int(args, "a"));
                const Body* A = w.find(s.a);
                if (!A) {
                    throw arg_error("找不到 id 为 " + std::to_string(s.a) +
                                    " 的刚体 A。先调 world_state 看现有 id。");
                }

                s.b = static_cast<int>(
                    get_int_opt_bounded(args, "b", 0, 0, 1 << 30, "刚体 B 的 id"));
                const Body* B = nullptr;
                if (s.b != 0) {
                    if (s.b == s.a) throw arg_error("弹簧两端不能是同一个刚体");
                    B = w.find(s.b);
                    if (!B) {
                        throw arg_error("找不到 id 为 " + std::to_string(s.b) + " 的刚体 B。");
                    }
                } else {
                    // b 缺省 → 接固定锚点，此时必须给 anchor_x / anchor_y
                    s.anchor = Vec2{get_double(args, "anchor_x"), get_double(args, "anchor_y")};
                }

                s.k = get_double(args, "k");
                if (!(s.k > 0.0)) throw arg_error("k（劲度系数）必须为正数");

                // rest 缺省 = **当前距离**：不预紧，接上就是自然长度。
                // 若缺省成 0，任何弹簧一接上就是"被拉伸到全长"，
                // 会瞬间把物体弹飞——那不是用户要的默认行为。
                const Vec2 pb = B ? B->position : s.anchor;
                const double current = mf::length(pb - A->position);
                if (!(current > 1e-9)) {
                    throw arg_error("两端距离为 0，弹簧方向未定义。请把刚体或锚点分开。");
                }
                s.rest = get_double_opt(args, "rest", current);
                if (s.rest < 0.0) throw arg_error("rest（自然长度）不能为负");
                s.damping = get_double_opt(args, "damping", 0.0);
                if (s.damping < 0.0) throw arg_error("damping 不能为负");

                const int idx = w.add_spring(s);

                Value out = Value::make_object();
                out.set("index", Value(static_cast<long long>(idx)));
                out.set("rest", Value(s.rest));
                out.set("springCount", Value(static_cast<long long>(w.springs().size())));
                return out;
            },
            "{a: int, b?: int, anchor_x?: number, anchor_y?: number, k: number, "
            "rest?: number, damping?: number}"));

    // ── world_add_constraint ───────────────────────────────────────────────
    mf::registry::register_function(
        "world_add_constraint",
        make_handler(
            [](const Value& args) {
                World& w = mf::world();

                mf::DistanceConstraint c;
                c.a = static_cast<int>(get_int(args, "a"));
                const Body* A = w.find(c.a);
                if (!A) {
                    throw arg_error("找不到 id 为 " + std::to_string(c.a) +
                                    " 的刚体。先调 world_state 看现有 id。");
                }

                c.b = static_cast<int>(
                    get_int_opt_bounded(args, "b", 0, 0, 1 << 30, "刚体 B 的 id"));
                const Body* B = nullptr;
                if (c.b != 0) {
                    if (c.b == c.a) throw arg_error("约束两端不能是同一个刚体");
                    B = w.find(c.b);
                    if (!B) {
                        throw arg_error("找不到 id 为 " + std::to_string(c.b) + " 的刚体 B。");
                    }
                } else {
                    c.anchor = Vec2{get_double(args, "anchor_x"), get_double(args, "anchor_y")};
                }

                // length 缺省 = 当前距离（等于"就地拴住"，不会突然被拽走）
                const Vec2 pb = B ? B->position : c.anchor;
                const double current = mf::length(pb - A->position);
                // 显式给 length 时允许两端重合 —— 铰链就是"长度≈0 的约束"，
                // 锚点必然与刚体位置重合；照旧拒绝的话永远建不出铰链。
                const bool has_len = args.is_object() && args.has("length");
                if (!has_len && !(current > 1e-9)) {
                    throw arg_error("两端距离为 0 且未给 length：约束方向未定义。"
                                    "请把刚体或锚点分开，或显式给 length。");
                }
                c.length = get_double_opt(args, "length", current > 1e-9 ? current : 0.001);
                if (!(c.length > 0.0)) throw arg_error("length（约束长度）必须为正数");

                // kind：0 绳 / 1 杆 / 2 铰链。物理同构，只影响显示与受力语义。
                c.kind = static_cast<int>(get_int_opt_bounded(args, "kind", 0, 0, 2,
                                                             "元件类型 0绳/1杆/2铰链"));

                const int idx = w.add_constraint(c);

                Value out = Value::make_object();
                out.set("index", Value(static_cast<long long>(idx)));
                out.set("length", Value(c.length));
                out.set("kind", Value(static_cast<long long>(c.kind)));
                out.set("constraintCount",
                        Value(static_cast<long long>(w.constraints().size())));
                return out;
            },
            "{a: int, b?: int, anchor_x?: number, anchor_y?: number, length?: number, "
            "kind?: int}"));

    // ── world_add_pulley ───────────────────────────────────────────────────
    //
    // 一根绳绕过固定滑轮：|pa − 滑轮| + |pb − 滑轮| = length。
    // length 缺省取当前两段之和（等于"就地拴住"，不会突然被拽动）。
    mf::registry::register_function(
        "world_add_pulley",
        make_handler(
            [](const Value& args) {
                World& w = mf::world();

                mf::Pulley p;
                p.a = static_cast<int>(get_int(args, "a"));
                const Body* A = w.find(p.a);
                if (!A) {
                    throw arg_error("找不到 id 为 " + std::to_string(p.a) + " 的刚体。");
                }

                p.center = Vec2{get_double(args, "center_x"), get_double(args, "center_y")};

                p.b = static_cast<int>(
                    get_int_opt_bounded(args, "b", 0, 0, 1 << 30, "刚体 B 的 id"));
                const Body* B = nullptr;
                if (p.b != 0) {
                    if (p.b == p.a) throw arg_error("滑轮两端不能是同一个刚体");
                    B = w.find(p.b);
                    if (!B) {
                        throw arg_error("找不到 id 为 " + std::to_string(p.b) + " 的刚体 B。");
                    }
                } else {
                    p.anchor_b = Vec2{get_double(args, "anchor_x"), get_double(args, "anchor_y")};
                }

                const Vec2 pb = B ? B->position : p.anchor_b;
                const double la = mf::length(A->position - p.center);
                const double lb = mf::length(pb - p.center);
                if (!(la > 1e-9) || !(lb > 1e-9)) {
                    throw arg_error("端点与滑轮重合，绳方向未定义。请把端点或滑轮分开。");
                }

                p.length = get_double_opt(args, "length", la + lb);
                if (!(p.length > 0.0)) throw arg_error("length（绳长）必须为正数");
                p.radius = get_double_opt(args, "radius", 0.15);

                const int idx = w.add_pulley(p);

                Value out = Value::make_object();
                out.set("index", Value(static_cast<long long>(idx)));
                out.set("length", Value(p.length));
                out.set("pulleyCount",
                        Value(static_cast<long long>(w.pulleys().size())));
                return out;
            },
            "{a: int, center_x: number, center_y: number, b?: int, anchor_x?: number, "
            "anchor_y?: number, length?: number, radius?: number}"));

    // ── world_step ─────────────────────────────────────────────────────────
    mf::registry::register_function(
        "world_step",
        make_handler(
            [](const Value& args) {
                const double dt = get_double(args, "dt");
                if (!(dt > 0.0)) throw arg_error("dt 必须为正数（秒）");
                const int substeps =
                    static_cast<int>(get_int_opt_bounded(args, "substeps", 4, 1, 64, "子步数"));

                World& w = mf::world();
                w.step(dt, substeps);

                Value out = Value::make_object();
                out.set("step", Value(w.step_index()));
                out.set("time", Value(w.time()));
                out.set("bodyCount", Value(static_cast<long long>(w.body_count())));
                out.set("kineticEnergy", Value(w.kinetic_energy()));
                out.set("potentialEnergy", Value(w.potential_energy()));
                out.set("totalEnergy", Value(w.total_energy()));
                const Vec2 p = w.total_momentum();
                out.set("momentum", vec2_value(p));
                out.set("finite", Value(w.all_finite()));
                return out;
            },
            "{dt: number, substeps?: int}"));

    // ── world_state ────────────────────────────────────────────────────────
    mf::registry::register_function(
        "world_state",
        make_handler(
            [](const Value&) {
                const World& w = mf::world();
                Value out = world_header(w);

                Value arr = Value::make_array();
                for (const auto& b : w.bodies()) arr.push_back(body_value(b, w));
                out.set("bodies", std::move(arr));
                return out;
            },
            "{}（无参数）"));

    // ── world_forces ───────────────────────────────────────────────────────
    mf::registry::register_function(
        "world_forces",
        make_handler(
            [](const Value& args) {
                const long long raw = get_int(args, "id");
                const int id = static_cast<int>(raw);
                const World& w = mf::world();
                const Body* b = w.find(id);
                if (!b) {
                    throw arg_error("找不到 id 为 " + std::to_string(id) +
                                    " 的刚体。先调 world_state 看现有 id。");
                }
                if (!b->is_dynamic()) {
                    throw arg_error("id " + std::to_string(id) +
                                    " 是静态刚体，它不受主动力驱动（合外力恒为零是约束的结果）。");
                }

                // 必须用 World::forces_of（含弹簧 / 约束 / 碰撞），
                // 不能直接调 analyze_forces（只有重力/阻尼/地面）。
                // 早先这里用的是后者，于是 world_state 的受力里有绳张力、
                // world_forces 里却没有 —— 同一份数据两个口径，
                // 界面按哪个显示都不对。现在两条出口共用同一个函数。
                const ForceReport fr = w.forces_of(id);
                Value out = Value::make_object();
                out.set("id", Value(raw));
                out.set("forces", forces_value(fr));
                out.set("net", vec2_value(fr.net));
                out.set("grounded", Value(mf::on_ground(*b, w.ground)));
                out.set("acceleration", vec2_value(fr.net * b->inv_mass()));
                return out;
            },
            "{id: int}"));

    /* ── 三维运动（core3d）：球 / 棱柱 / 地面 ─────────────────────────── */


    mf::registry::register_function(
        "force_program_set",
        make_handler(
            [](const Value& args) -> Value {
                const Value* arr = args.has("rules") ? &args["rules"] : nullptr;
                if (!arr || !arr->is_array()) {
                    throw mf::api::arg_error("rules 必须是数组");
                }
                std::vector<mf::force::Rule> parsed;
                if (arr->size() > static_cast<std::size_t>(mf::force::Limits::kMaxRules)) {
                    throw mf::api::arg_error("规则过多（上限 64 条）");
                }
                int index = 0;
                for (std::size_t ri = 0; ri < arr->size(); ++ri) {
                    const Value& it = arr->at(ri);
                    mf::force::Rule r;
                    const std::string target = get_string_opt(it, "target", "all");
                    if (target == "all") {
                        r.target = mf::force::TargetKind::All;
                    } else if (target == "shape") {
                        r.target = mf::force::TargetKind::Shape;
                        r.shape = static_cast<int>(get_double_opt(it, "shape", 0.0));
                    } else if (target == "id") {
                        r.target = mf::force::TargetKind::Id;
                        r.body_id = static_cast<int>(get_double_opt(it, "id", 0.0));
                    } else {
                        throw mf::api::arg_error(
                            "target 只能是 all / shape / id，实际是 " + target);
                    }

                    const std::string kind = get_string_opt(it, "kind", "constant");
                    if (kind == "constant") {
                        r.kind = mf::force::RuleKind::Constant;
                        r.fx = get_double_opt(it, "fx", 0.0);
                        r.fy = get_double_opt(it, "fy", 0.0);
                    } else if (kind == "drag") {
                        r.kind = mf::force::RuleKind::Drag;
                        r.k = get_double_opt(it, "k", 0.0);
                    } else if (kind == "expr") {
                        r.kind = mf::force::RuleKind::Expr;
                        const std::string ex = get_string_opt(it, "ex", "0");
                        const std::string ey = get_string_opt(it, "ey", "0");
                        std::string err;
                        if (!r.ex.compile(ex, err)) {
                            throw mf::api::arg_error(
                                "规则 " + std::to_string(index) + " 的 ex 编译失败：" + err);
                        }
                        if (!r.ey.compile(ey, err)) {
                            throw mf::api::arg_error(
                                "规则 " + std::to_string(index) + " 的 ey 编译失败：" + err);
                        }
                    } else {
                        throw mf::api::arg_error(
                            "kind 只能是 constant / expr / drag，实际是 " + kind);
                    }
                    parsed.push_back(std::move(r));
                    ++index;
                }

                {
                    std::lock_guard<std::mutex> lock(force_mutex());
                    force_rules() = std::move(parsed);
                }
                return Value(static_cast<long long>(index));
            },
            "{rules: [{target, id?, shape?, kind, fx?, fy?, k?, ex?, ey?}]}"));

    mf::registry::register_function(
        "force_program_clear",
        make_handler(
            [](const Value&) -> Value {
                std::lock_guard<std::mutex> lock(force_mutex());
                force_rules().clear();
                return Value("已清空");
            },
            "{}"));

    mf::registry::register_function(
        "force_program_get",
        make_handler(
            [](const Value&) -> Value {
                std::lock_guard<std::mutex> lock(force_mutex());
                const auto& rules = force_rules();
                Value out = mf::json::Value::make_array();
                for (const auto& r : rules) {
                    Value o = mf::json::Value::make_object();
                    o.set("target", Value(r.target == mf::force::TargetKind::All    ? "all"
                                        : r.target == mf::force::TargetKind::Shape ? "shape"
                                                                                   : "id"));
                    o.set("kind", Value(r.kind == mf::force::RuleKind::Constant ? "constant"
                                    : r.kind == mf::force::RuleKind::Drag   ? "drag"
                                                                            : "expr"));
                    if (r.target == mf::force::TargetKind::Id) o.set("id", Value(r.body_id));
                    if (r.target == mf::force::TargetKind::Shape) o.set("shape", Value(r.shape));
                    if (r.kind == mf::force::RuleKind::Constant) {
                        o.set("fx", Value(r.fx));
                        o.set("fy", Value(r.fy));
                    } else if (r.kind == mf::force::RuleKind::Drag) {
                        o.set("k", Value(r.k));
                    } else {
                        o.set("ex", Value(r.ex.source()));
                        o.set("ey", Value(r.ey.source()));
                    }
                    out.push_back(std::move(o));
                }
                return out;
            },
            "{}"));
    mf::registry::register_function(
        "world3d_create",
        make_handler(
            [](const Value& args) -> Value {
                std::lock_guard<std::mutex> lock(world3d_mutex());
            mf::r3::World3D& w = world3d_instance();
                w.gravity = {0.0, get_double_opt(args, "gravity_y", -9.81), 0.0};
                w.ground_enabled = get_bool_opt(args, "ground_enabled", true);
                w.ground_y = get_double_opt(args, "ground_y", 0.0);
                w.ground_friction = get_double_opt(args, "ground_friction", 0.6);
                w.ground_restitution = get_double_opt(args, "ground_restitution", 0.2);
                if (get_bool_opt(args, "reset", false)) w.reset();
                return Value(static_cast<long long>(w.bodies.size()));
            },
            "{gravity_y?: number, ground_enabled?: bool, ground_y?: number, reset?: bool}"));

    mf::registry::register_function(
        "world3d_add_sphere",
        make_handler(
            [](const Value& args) -> Value {
                std::lock_guard<std::mutex> lock(world3d_mutex());
            mf::r3::World3D& w = world3d_instance();
                const double radius = get_double_opt(args, "radius", 0.5);
                const double mass = get_double_opt(args, "mass", 1.0);
                if (!(radius > 0.0)) throw arg_error("radius 必须为正数");
                if (!(mass > 0.0)) throw arg_error("mass 必须为正数");
                mf::r3::Body3D b = mf::r3::make_sphere(get_double_opt(args, "x", 0.0),
                                                      get_double_opt(args, "y", 1.0),
                                                      get_double_opt(args, "z", 0.0), radius,
                                                      mass);
                b.velocity = {get_double_opt(args, "vx", 0.0), get_double_opt(args, "vy", 0.0),
                              get_double_opt(args, "vz", 0.0)};
                b.restitution = get_double_opt(args, "restitution", 0.3);
                b.friction_kinetic = get_double_opt(args, "friction", 0.4);
                b.is_static = get_bool_opt(args, "static", false);
                return Value(static_cast<long long>(w.add_body(b)));
            },
            "{x,y,z,radius,mass,vx,vy,vz,restitution,friction,static}"));

    mf::registry::register_function(
        "world3d_add_box",
        make_handler(
            [](const Value& args) -> Value {
                std::lock_guard<std::mutex> lock(world3d_mutex());
            mf::r3::World3D& w = world3d_instance();
                const mf::r3::Vec3 half{get_double_opt(args, "hx", 0.5),
                                        get_double_opt(args, "hy", 0.5),
                                        get_double_opt(args, "hz", 0.5)};
                if (!(half.x > 0.0 && half.y > 0.0 && half.z > 0.0)) {
                    throw arg_error("hx/hy/hz（半尺寸）必须为正数");
                }
                const double mass = get_double_opt(args, "mass", 1.0);
                if (!(mass > 0.0)) throw arg_error("mass 必须为正数");
                mf::r3::Body3D b = mf::r3::make_box(get_double_opt(args, "x", 0.0),
                                                   get_double_opt(args, "y", 1.0),
                                                   get_double_opt(args, "z", 0.0), half, mass);
                const double angle_y = get_double_opt(args, "angle_y", 0.0);
                const double angle_z = get_double_opt(args, "angle_z", 0.0);
                // 先绕 z 转（斜面倾角），再绕 y 转（朝向）；纯斜面场景 angle_y = 0
                b.orientation = mf::r3::quat_mul(
                    mf::r3::quat_from_axis_angle({0.0, 1.0, 0.0}, angle_y),
                    mf::r3::quat_from_axis_angle({0.0, 0.0, 1.0}, angle_z));
                b.restitution = get_double_opt(args, "restitution", 0.2);
                b.friction_kinetic = get_double_opt(args, "friction", 0.4);
                b.is_static = get_bool_opt(args, "static", false);
                return Value(static_cast<long long>(w.add_body(b)));
            },
                "{x,y,z,hx,hy,hz,angle_y,mass,static}"));

    /* 三维圆形内轨：竖直平面（xy 平面）内的圆环，球只从内侧接触（内轨模型）。 */
    mf::registry::register_function(
        "world3d_add_track",
        make_handler(
            [](const Value& args) -> Value {
                std::lock_guard<std::mutex> lock(world3d_mutex());
                mf::r3::World3D& w = world3d_instance();
                const double radius = get_double_opt(args, "radius", 1.0);
                if (!(radius > 0.0)) throw arg_error("radius 必须为正数");
                mf::r3::Body3D b = mf::r3::make_track(
                    get_double_opt(args, "x", 0.0), get_double_opt(args, "y", 1.0),
                    get_double_opt(args, "z", 0.0), radius);
                if (args.is_object() && args.has("arc_start_deg")) {
                    b.arc_start = get_double(args, "arc_start_deg") * 3.14159265358979323846 / 180.0;
                }
                if (args.is_object() && args.has("arc_deg")) {
                    b.arc_sweep = get_double(args, "arc_deg") * 3.14159265358979323846 / 180.0;
                }
                return Value(static_cast<long long>(w.add_body(b)));
            },
            "{x,y,z,radius,arc_start_deg?,arc_deg?}"));

    mf::registry::register_function(
        "world3d_viewport",
        make_handler(
            [](const Value& args) -> Value {
                std::lock_guard<std::mutex> lock(world3d_mutex());
                float* r = world3d_viewport_store();
                r[0] = static_cast<float>(get_double_opt(args, "x", 0.0));
                r[1] = static_cast<float>(get_double_opt(args, "y", 0.0));
                r[2] = static_cast<float>(get_double_opt(args, "w", 0.0));
                r[3] = static_cast<float>(get_double_opt(args, "h", 0.0));
                r[4] = get_bool_opt(args, "visible", false) ? 1.0f : 0.0f;
                world3d_visible() = r[4] > 0.5f;
                return Value(static_cast<long long>(r[4] > 0.5f ? 1 : 0));
            },
            "{x: number, y: number, w: number, h: number, visible: bool}"));
    mf::registry::register_function(
        "world3d_ui",
        make_handler(
            [](const Value& args) -> Value {
                std::lock_guard<std::mutex> lock(world3d_mutex());
                world3d_visible() = get_bool_opt(args, "visible", false);
                return Value(world3d_visible());
            },
            "{visible: bool}"));
    mf::registry::register_function(
        "world3d_step",
        make_handler(
            [](const Value& args) -> Value {
                std::lock_guard<std::mutex> lock(world3d_mutex());
            mf::r3::World3D& w = world3d_instance();
                const double dt = get_double(args, "dt");
                if (!(dt > 0.0)) throw arg_error("dt 必须为正数（秒）");
                const long long substeps =
                    get_int_opt_bounded(args, "substeps", 4, 1, 64, "子步数");
                w.step(dt, static_cast<int>(substeps));
                Value out = Value::make_object();
                out.set("bodyCount", Value(static_cast<long long>(w.bodies.size())));
                out.set("finite", Value(w.all_finite()));
                out.set("kineticEnergy", Value(w.kinetic_energy()));
                return out;
            },
            "{dt: number, substeps?: int}"));

    mf::registry::register_function(
        "world3d_state",
        make_handler(
            [](const Value&) -> Value {
                std::lock_guard<std::mutex> lock(world3d_mutex());
            mf::r3::World3D& w = world3d_instance();
                Value arr = Value::make_array();
                for (const mf::r3::Body3D& b : w.bodies) {
                    Value item = Value::make_object();
                    item.set("id", Value(static_cast<long long>(b.id)));
                    item.set("x", Value(b.position.x));
                    item.set("y", Value(b.position.y));
                    item.set("z", Value(b.position.z));
                    item.set("qx", Value(b.orientation.x));
                    item.set("qy", Value(b.orientation.y));
                    item.set("qz", Value(b.orientation.z));
                    item.set("qw", Value(b.orientation.w));
                    item.set("vx", Value(b.velocity.x));
                    item.set("vy", Value(b.velocity.y));
                    item.set("vz", Value(b.velocity.z));
                    item.set("radius", Value(b.radius));
                    item.set("hx", Value(b.half.x));
                    item.set("hy", Value(b.half.y));
                    item.set("hz", Value(b.half.z));
                    item.set("shape",
                             Value(b.shape == mf::r3::Shape3D::Sphere      ? "sphere"
                                   : b.shape == mf::r3::Shape3D::Box        ? "box"
                                                                            : "circle_track"));
                    item.set("static", Value(b.is_static));
                    arr.push_back(item);
                }
                Value root = Value::make_object();
                root.set("bodies", arr);
                root.set("bodyCount", Value(static_cast<long long>(w.bodies.size())));
                root.set("finite", Value(w.all_finite()));
                return root;
            },
            "{}"));

    /* ── 三维运动结束 ─────────────────────────────────────────────────── */
}

struct Registrar {
    Registrar() { register_all(); }
};
const Registrar g_mechanics_registrar;

}  // namespace

// ── 第三个 C ABI ───────────────────────────────────────────────────────────
//
// 为什么破例（引擎原本只有 function_exists + physics_call 两个导出）：
//   · physics_call 的输出永远是 JSON 文本；
//   · 渲染器要的是 16 float/实例的裸缓冲；
//   · 宿主（Rust）没有 JSON 解析器，只做字符串透传。
// 让渲染线程每帧解析 JSON，等于把一次 memcpy 换成一次解析 —— 方向反了。
//
// ⚠ 必须定义在匿名 namespace **之外**：内部链接会抑制 __declspec(dllexport)，
//   函数会"存在但不导出"，GetProcAddress 拿到的永远是 0。
//   我在这里踩过一次，靠 GetProcAddress 才确认。
extern "C" __declspec(dllexport) int world3d_fill_instances(float* out, int capacity_floats) {
    std::lock_guard<std::mutex> lock(world3d_mutex());
    // -1 = 前端说"当前不在三维运动"，宿主据此隐藏原生视口。
    // 复用同一条通道，不额外开 ABI。
    if (!world3d_visible()) return -1;
    mf::r3::World3D& w = world3d_instance();
    const int count = static_cast<int>(w.bodies.size());
    if (!out || capacity_floats < count * 16) return count;

    int o = 0;
    for (int i = 0; i < count; ++i) {
        const mf::r3::Body3D& b = w.bodies[static_cast<std::size_t>(i)];
        const bool is_sphere = (b.shape == mf::r3::Shape3D::Sphere);
        const bool is_track = (b.shape == mf::r3::Shape3D::CircleTrack);
        const double sx = (is_sphere || is_track) ? b.radius * 2.0 : b.half.x * 2.0;
        const double sy = (is_sphere || is_track) ? b.radius * 2.0 : b.half.y * 2.0;
        const double sz = (is_sphere || is_track) ? b.radius * 2.0 : b.half.z * 2.0;

        out[o + 0] = static_cast<float>(b.position.x);
        out[o + 1] = static_cast<float>(b.position.y);
        out[o + 2] = static_cast<float>(b.position.z);
        out[o + 3] = static_cast<float>(sx);
        out[o + 4] = static_cast<float>(b.orientation.x);
        out[o + 5] = static_cast<float>(b.orientation.y);
        out[o + 6] = static_cast<float>(b.orientation.z);
        out[o + 7] = static_cast<float>(b.orientation.w);
        out[o + 8] = static_cast<float>(sy);
        out[o + 9] = static_cast<float>(sz);
        out[o + 10] = is_sphere ? 0.0f : (is_track ? 2.0f : 1.0f);
        out[o + 11] = static_cast<float>(b.id);
        out[o + 12] = b.is_static ? 0.55f : (0.35f + 0.05f * static_cast<float>(i % 6));
        out[o + 13] = b.is_static ? 0.58f : 0.65f;
        out[o + 14] = b.is_static ? 0.62f : 0.92f;
        out[o + 15] = b.is_static ? 1.0f : 0.0f;
        o += 16;
    }
    return count;
}

// 第 4 个 C ABI：把前端上报的视口矩形交给宿主。
// 顺序 x, y, w, h, visible；返回 1 表示已有有效值。
extern "C" __declspec(dllexport) int world3d_get_viewport(float* out) {
    if (!out) return 0;
    std::lock_guard<std::mutex> lock(world3d_mutex());
    const float* r = world3d_viewport_store();
    out[0] = r[0];
    out[1] = r[1];
    out[2] = r[2];
    out[3] = r[3];
    out[4] = r[4];
    return 1;
}