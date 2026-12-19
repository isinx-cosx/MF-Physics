// test_physics.cpp — 物理正确性测试（走真实 C ABI）。
//
// 有意**只**通过 physics_call 测，不直接调 C++ 类：
//   · 这样测的就是宿主真正会走的那条路（JSON 信封 → 解析 → 断言）；
//   · 也顺带证明导出面完整（内部类不出现在 DLL 接口上）。
//
// 断言的是**守恒律与解析解**，不是"看起来对"：
//   自由落体速度对解析解、能量漂移有界、无外力时动量不变、
//   静止时支持力等于重力、同一输入序列逐位可复现。

#include "api.h"
#include "json.hpp"

#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

namespace {

using mf::json::Value;

int g_passed = 0;
int g_failed = 0;
std::vector<std::string> g_errors;

void check(bool cond, const std::string& what) {
    if (cond) {
        ++g_passed;
    } else {
        ++g_failed;
        g_errors.push_back(what);
        std::cout << "  FAIL: " << what << "\n";
    }
}

void check_near(double got, double want, double tol, const std::string& what) {
    if (std::isfinite(got) && std::fabs(got - want) <= tol) {
        ++g_passed;
    } else {
        ++g_failed;
        const std::string msg = what + "（期望 " + std::to_string(want) + " ± " +
                                std::to_string(tol) + "，实际 " + std::to_string(got) + "）";
        g_errors.push_back(msg);
        std::cout << "  FAIL: " << msg << "\n";
    }
}

/// 调用引擎并解析信封。失败时返回 Null 值。
Value call(const std::string& name, const std::string& args) {
    std::vector<char> buf(4 * 1024 * 1024);
    const int n = physics_call(name.c_str(), args.c_str(), buf.data(),
                               static_cast<int>(buf.size()));
    if (n < 0) {
        g_failed++;
        g_errors.push_back("physics_call(" + name + ") 返回 -1（缓冲不足或参数非法）");
        return Value();
    }
    try {
        return Value::parse(std::string(buf.data(), static_cast<std::size_t>(n)));
    } catch (const std::exception& e) {
        g_failed++;
        g_errors.push_back("physics_call(" + name + ") 返回的不是合法 JSON：" + e.what());
        return Value();
    }
}

const Value& val(const Value& env) { return env["value"]; }

double num(const Value& v, const char* key) { return v[key].as_double(); }
bool truthy(const Value& v, const char* key) { return v[key].as_bool(); }

std::string first_body_id_json(const Value& state) {
    const Value& bodies = val(state)["bodies"];
    return std::to_string(bodies.at(0)["id"].as_int());
}

// ── ① 自由落体：速度对解析解 v = g·t ─────────────────────────────────────
void test_free_fall() {
    call("world_create", R"({"gravity_x":0,"gravity_y":-9.81,"ground_enabled":false,"reset":true})");
    call("world_add_body", R"({"shape":"circle","x":0,"y":100,"radius":0.5,"mass":1})");

    // 100 步 × 0.01 s = 1 s
    for (int i = 0; i < 100; ++i) {
        call("world_step", R"({"dt":0.01,"substeps":1})");
    }

    const Value st = call("world_state", "{}");
    const Value& b = val(st)["bodies"].at(0);

    check_near(b["vy"].as_double(), -9.81, 1e-6, "自由落体 1 秒后 vy 应等于 -9.81");

    // 位置要钉**半隐式欧拉的精确解析式**，不是连续解。
    //
    //   v_k = -g·h·k
    //   y_n = y0 - g·h²·(1+2+…+n) = y0 - g·h²·n(n+1)/2
    //       = y0 - ½·g·t² - ½·g·h·t
    //
    // 最后那一项 -½·g·h·t 就是半隐式欧拉的一阶偏差（h 减半则偏差减半）。
    // 早先这里按连续解 y0 - ½gt² 断言、容差取 2e-2，结果实测差 4.9e-2 判失败 ——
    // 那是**测试写错了**，不是引擎错了。钉精确式比放宽容差有价值得多：
    // 它同时锁住了"用的是哪种积分器"和"步长怎么进入结果"。
    const double h = 0.01;
    const double t = 1.0;
    const double continuous = 100.0 - 0.5 * 9.81 * t * t;
    const double semi_implicit = continuous - 0.5 * 9.81 * h * t;

    check_near(b["y"].as_double(), semi_implicit, 1e-9,
               "位置必须逐位匹配半隐式欧拉的解析式");
    check_near(semi_implicit - continuous, -0.5 * 9.81 * h * t, 1e-12,
               "一阶偏差应为 -½·g·h·t（h 减半则减半）");
    check(truthy(st, "isError") == false, "world_state 不应报错");
}

// ── ② 能量：半隐式欧拉长期有界（这是选它的理由）──────────────────────────
void test_energy_bounded() {
    call("world_create", R"({"gravity_x":0,"gravity_y":-9.81,"ground_enabled":false,"reset":true})");
    call("world_add_body", R"({"shape":"circle","x":0,"y":50,"radius":0.5,"mass":2})");

    const Value s0 = call("world_step", R"({"dt":0.001,"substeps":1})");
    const double e0 = num(val(s0), "totalEnergy");

    for (int i = 0; i < 2000; ++i) {
        call("world_step", R"({"dt":0.001,"substeps":1})");
    }
    const Value s1 = call("world_state", "{}");
    const double y = val(s1)["bodies"].at(0)["y"].as_double();
    const double v = val(s1)["bodies"].at(0)["vy"].as_double();
    const double e1 = 0.5 * 2.0 * v * v + 2.0 * 9.81 * y;

    // 半隐式欧拉每步损失 ½·g²·h²，2008 步累计 ≈ 2008 × 0.5 × 96.2 × 1e-6 ≈ 0.097 J
    const double drift = std::fabs(e1 - e0);
    check(drift < 0.2, "半隐式欧拉 2 秒后能量漂移应有界（实际 " + std::to_string(drift) + " J）");
    check(std::isfinite(e1), "能量必须是有限数（数值未爆炸）");
}

// ── ③ 无外力 ⇒ 动量守恒 ─────────────────────────────────────────────────
void test_momentum_conserved() {
    call("world_create", R"({"gravity_x":0,"gravity_y":0,"ground_enabled":false,"reset":true})");
    call("world_add_body", R"({"shape":"circle","x":0,"y":0,"radius":0.5,"mass":3,"vx":2.5,"vy":-1.5})");

    const Value s0 = call("world_step", R"({"dt":0.01,"substeps":1})");
    const double px0 = val(s0)["momentum"]["x"].as_double();
    const double py0 = val(s0)["momentum"]["y"].as_double();

    for (int i = 0; i < 500; ++i) {
        call("world_step", R"({"dt":0.01,"substeps":1})");
    }
    const Value s1 = call("world_step", R"({"dt":0.01,"substeps":1})");
    check_near(val(s1)["momentum"]["x"].as_double(), px0, 1e-9, "无外力时 x 方向动量守恒");
    check_near(val(s1)["momentum"]["y"].as_double(), py0, 1e-9, "无外力时 y 方向动量守恒");
}

// ── ④ 落地静止：支持力等于重力，合力为零 ─────────────────────────────────
void test_rest_on_ground() {
    call("world_create",
         R"({"gravity_x":0,"gravity_y":-9.81,"ground_y":0,"ground_enabled":true,)"
         R"("ground_friction":0.5,"ground_restitution":0.3,"reset":true})");
    call("world_add_body", R"({"shape":"circle","x":0,"y":3,"radius":0.5,"mass":4,"material":"wood"})");

    for (int i = 0; i < 600; ++i) {
        call("world_step", R"({"dt":0.01,"substeps":4})");
    }

    const Value st = call("world_state", "{}");
    const Value& b = val(st)["bodies"].at(0);

    check_near(b["y"].as_double(), 0.5, 1e-6, "静止后球心应在半径高度上（y = 0.5）");
    check_near(b["vy"].as_double(), 0.0, 1e-9, "静止后竖直速度应为 0");
    check(truthy(b, "grounded"), "应被判定为贴地");

    // 受力：重力 + 支持力，大小相等方向相反
    const Value fr = call("world_forces", "{\"id\":" + first_body_id_json(st) + "}");
    const Value& forces = val(fr)["forces"];

    double g_mag = 0.0, n_mag = 0.0;
    for (std::size_t i = 0; i < forces.size(); ++i) {
        const std::string name = forces.at(i)["name"].as_string();
        if (name == "gravity") g_mag = forces.at(i)["magnitude"].as_double();
        if (name == "normal") n_mag = forces.at(i)["magnitude"].as_double();
    }
    check_near(g_mag, 4.0 * 9.81, 1e-9, "重力大小应为 m·g");
    check_near(n_mag, g_mag, 1e-9, "静止时支持力应等于重力");
    check_near(val(fr)["net"]["magnitude"].as_double(), 0.0, 1e-9, "静止时合力应为零");
}

// ── ⑤ 确定性：同一输入序列 ⇒ 逐位相同结果 ────────────────────────────────
void test_determinism() {
    auto run = []() {
        call("world_create",
             R"({"gravity_x":0,"gravity_y":-9.81,"ground_y":0,"ground_enabled":true,)"
             R"("ground_friction":0.4,"ground_restitution":0.55,"reset":true})");
        call("world_add_body", R"({"shape":"circle","x":-2,"y":4,"radius":0.4,"mass":1.5,"vx":1.2})");
        call("world_add_body", R"({"shape":"box","x":3,"y":6,"width":1,"height":0.6,"mass":2})");
        for (int i = 0; i < 400; ++i) {
            call("world_step", R"({"dt":0.008,"substeps":3})");
        }
        return call("world_state", "{}").to_string();
    };

    const std::string a = run();
    const std::string b = run();
    check(a == b, "同一 dt 序列 + 同一初始状态应给出逐位相同的快照");
}

// ── ⑥ 弹性碰撞：等质量正碰，末速由恢复系数决定 ───────────────────────────
void test_collision() {
    call("world_create",
         R"({"gravity_x":0,"gravity_y":0,"ground_enabled":false,"reset":true})");
    // 等质量、对称相向。**linear_damping 必须显式置 0**：
    // rubber 预设自带 0.05 的介质阻尼，飞 0.2 s 就把接近速度从 6 m/s 削到 5.94 m/s，
    // 冲量随之偏小 —— 那是阻尼在起作用，不是碰撞定律错了。
    // 这一条最初就是漏了阻尼、把测出来的 -2.324 误判成 bug，故写在这里当路标。
    call("world_add_body",
         R"({"shape":"circle","x":-1,"y":0,"radius":0.4,"mass":1,"vx":3,)"
         R"("material":"rubber","linear_damping":0})");
    call("world_add_body",
         R"({"shape":"circle","x":1,"y":0,"radius":0.4,"mass":1,"vx":-3,)"
         R"("material":"rubber","linear_damping":0})");

    for (int i = 0; i < 80; ++i) call("world_step", R"({"dt":0.008,"substeps":4})");

    const Value st = call("world_state", "{}");
    const Value& bs = val(st)["bodies"];
    const double v1 = bs.at(0)["vx"].as_double();
    const double v2 = bs.at(1)["vx"].as_double();
    const double x1 = bs.at(0)["x"].as_double();
    const double x2 = bs.at(1)["x"].as_double();

    // 等质量、e、正碰 v：v1' = -e·v，v2' = +e·v。这是解析结论，不是"看着像"。
    check_near(v1, -0.8 * 3.0, 1e-6, "碰撞后球 1 速度应为 -e·v");
    check_near(v2, 0.8 * 3.0, 1e-6, "碰撞后球 2 速度应为 +e·v");
    check_near(v1 + v2, 0.0, 1e-9, "等质量正碰：动量守恒要求两端速度之和为 0");
    check(x2 - x1 >= 0.8 - 1e-3, "碰撞后两球不应继续重叠（间距应 >= 半径和）");
}

// ── ⑦ 弹簧振子：能量（含弹性势能）近似守恒，振幅符合初始拉伸量 ──────────
void test_spring() {
    call("world_create",
         R"({"gravity_x":0,"gravity_y":0,"ground_enabled":false,"reset":true})");
    // 平衡位置 x=1（rest=1），初始在 x=2 → 拉伸 1 m，振幅应为 1 m
    call("world_add_body", R"({"shape":"circle","x":2,"y":0,"radius":0.2,"mass":1})");
    call("world_add_spring",
         R"({"a":1,"anchor_x":0,"anchor_y":0,"k":10,"rest":1})");

    const Value s0 = call("world_step", R"({"dt":0.002,"substeps":2})");
    const double e0 = num(val(s0), "totalEnergy");
    check(e0 > 0.0, "初始总能量应大于 0（弹性势能 ½k·x²）");

    double min_x = 2.0;
    double max_x = 2.0;
    Value last;
    for (int i = 0; i < 2000; ++i) {
        last = call("world_step", R"({"dt":0.002,"substeps":2})");
        const Value st = call("world_state", "{}");
        const double x = val(st)["bodies"].at(0)["x"].as_double();
        if (x < min_x) min_x = x;
        if (x > max_x) max_x = x;
    }
    const double e1 = num(val(last), "totalEnergy");

    check(std::fabs(e1 - e0) / e0 < 0.02,
          "弹簧振子总能量应近似守恒（含弹性势能；漂移 " +
              std::to_string(std::fabs(e1 - e0) / e0 * 100.0) + " %）");
    check(min_x < 0.2, "应向平衡位置内侧压缩到约 0 m（实际最小 " +
                           std::to_string(min_x) + "）");
    check(max_x > 1.8, "应向外摆到约 2 m（实际最大 " + std::to_string(max_x) + "）");
}

// ── ⑧ 单摆：距离约束不被拉长 ─────────────────────────────────────────────
void test_pendulum() {
    call("world_create",
         R"({"gravity_x":0,"gravity_y":-9.81,"ground_enabled":false,"reset":true})");
    // 锚点 (0,5)，摆球从 (4,5) 水平释放，摆长 4
    call("world_add_body", R"({"shape":"circle","x":4,"y":5,"radius":0.1,"mass":1})");
    call("world_add_constraint", R"({"a":1,"anchor_x":0,"anchor_y":5,"length":4})");

    double max_len_err = 0.0;
    double min_y = 5.0;
    for (int i = 0; i < 1500; ++i) {
        call("world_step", R"({"dt":0.002,"substeps":4})");
        const Value st = call("world_state", "{}");
        const Value& b = val(st)["bodies"].at(0);
        const double dx = b["x"].as_double();
        const double dy = b["y"].as_double() - 5.0;
        const double L = std::sqrt(dx * dx + dy * dy);
        if (std::fabs(L - 4.0) > max_len_err) max_len_err = std::fabs(L - 4.0);
        if (b["y"].as_double() < min_y) min_y = b["y"].as_double();
    }

    check(max_len_err < 5e-3,
          "摆长应保持 4 m 不变（最大偏差 " + std::to_string(max_len_err) +
              " m）—— 位置与速度投影都要做，只做位置会让摆越荡越高");
    check(min_y < 1.5, "摆球应摆到低于 y=1.5（实际最低 " + std::to_string(min_y) + "）");

    // ── 独立校验：受力分析给出的合力必须能**预测真实加速度** ────────────
    //
    // 这是唯一不看公式只看行为的判据：如果 T 算错了（比如漏掉向心项），
    // 合力就预测不出下一帧的速度变化。
    // 早先 T 用"速度投影冲量/dt"折算，漏掉了位置投影贡献的向心加速度，
    // 摆到水平位置时显示 2.84 N（正确 4.04 N）—— 这条断言就是为它设的。
    const Value before = call("world_state", "{}");
    const Value& b0 = val(before)["bodies"].at(0);
    const double vx0 = b0["vx"].as_double();
    const double vy0 = b0["vy"].as_double();

    const Value fr = call("world_forces", "{\"id\":1}");
    const double fx = val(fr)["net"]["x"].as_double();
    const double fy = val(fr)["net"]["y"].as_double();

    const double dt = 0.002;
    call("world_step", "{\"dt\":0.002,\"substeps\":4}");
    const Value after = call("world_state", "{}");
    const Value& b1 = val(after)["bodies"].at(0);
    const double ax = (b1["vx"].as_double() - vx0) / dt;
    const double ay = (b1["vy"].as_double() - vy0) / dt;

    const double scale = std::fmax(1.0, std::hypot(fx, fy));
    const double pred_err = std::hypot(ax - fx, ay - fy);
    check(pred_err < 0.08 * scale,
          "受力分析的合力应预测真实加速度（|Δv/dt − ΣF/m| = " +
              std::to_string(pred_err) + "，量级 " + std::to_string(scale) + "）");
}

// ── ⑨ 斜面：静摩擦能否站住（临界角）+ 动摩擦下的加速度 ───────────────────
//
// 这是「斜块 + 摩擦」的核心判据，也是**唯一**能证明 μs 与 μk 真的是两个
// 独立参数的地方：把两者合成一个数，就做不出"θ 小于临界角时静止、
// 大于时按 a = g(sinθ − μk·cosθ) 下滑"。
void test_incline() {
    const double th = 30.0 * 3.14159265358979323846 / 180.0;
    const double sin_t = std::sin(th);
    const double cos_t = std::cos(th);
    const double g = 9.81;

    // 斜块：静态 12×0.4 的盒，转 30°，中心 (0,3)
    // 斜面朝上的法线 = (-sinθ, cosθ)，面上一点 = 中心 + 法线·半高
    auto load_incline = [&](double mu_s, double mu_k) -> std::string {
        call("world_create",
             R"({"gravity_x":0,"gravity_y":-9.81,"ground_enabled":false,"reset":true})");
        call("world_add_body",
             R"({"shape":"box","x":0,"y":3,"width":12,"height":0.4,)"
             R"("angle":0.5235987756,"static":true,"material":"wood"})");

        // 正好贴在斜面上：球心 = 面点 + 法线·半径
        const double nx = -sin_t;
        const double ny = cos_t;
        const double px = 0.0 + nx * 0.2;
        const double py = 3.0 + ny * 0.2;
        const double r = 0.25;
        const double bx = px + nx * r;
        const double by = py + ny * r;

        char buf[512];
        std::snprintf(buf, sizeof(buf),
                      R"({"shape":"circle","x":%.6f,"y":%.6f,"radius":0.25,"mass":1,)"
                      R"("material":"ice","friction_static":%.4f,"friction_kinetic":%.4f,)"
                      R"("restitution":0,"linear_damping":0})",
                      bx, by, mu_s, mu_k);
        call("world_add_body", buf);
        return std::to_string(bx) + "," + std::to_string(by);
    };

    // ── A. 摩擦足够 → 球应**纯滚动**而不是滑动
    //
    //    加了接触力矩之后，球在斜面上不可能"站住"了 —— 静摩擦把接触点钉住，
    //    球只能滚下去。实心圆盘 a = g·sinθ / (1 + I/(mR²)) = 2/3·g·sinθ，
    //    并且满足纯滚动条件 ω = v/R。
    //    早期没有接触力矩时这条断言写的是"球应站住"，那是模型缺失导致的错误结论。
    load_incline(0.9, 0.5);
    const double t_run = 500 * 0.002;
    for (int i = 0; i < 500; ++i) call("world_step", R"({"dt":0.002,"substeps":4})");
    {
        const Value st = call("world_state", "{}");
        const Value& b = val(st)["bodies"].at(1);
        const double v = std::hypot(b["vx"].as_double(), b["vy"].as_double());
        const double w = std::fabs(b["angularVelocity"].as_double());
        const double a_roll = (2.0 / 3.0) * g * sin_t;
        const double v_want = a_roll * t_run;

        check_near(v, v_want, 0.12 * v_want,
                   "纯滚动加速度应为 2/3·g·sinθ = " + std::to_string(a_roll) + " m/s²");
        check_near(w, v / 0.25, 0.15 * (v / 0.25),
                   "纯滚动应满足 ω = v/R（ω=" + std::to_string(w) + "）");
    }

    // ── B. μs 很小 → 应按下滑加速度 a = g(sinθ − μk·cosθ)
    const double mu_k = 0.10;
    load_incline(0.10, mu_k);
    // 先跑 0.2 s 让它进入稳定接触，再取两个时刻的速度差算加速度
    for (int i = 0; i < 100; ++i) call("world_step", R"({"dt":0.002,"substeps":4})");

    const Value s0 = call("world_state", "{}");
    const Value& b0 = val(s0)["bodies"].at(1);
    const double ux = std::cos(th);
    const double uy = std::sin(th);
    // 下坡方向 = -u
    const double v0 = -(b0["vx"].as_double() * ux + b0["vy"].as_double() * uy);

    const double span = 0.4;
    const int steps = static_cast<int>(span / 0.002);
    for (int i = 0; i < steps; ++i) call("world_step", R"({"dt":0.002,"substeps":4})");

    const Value s1 = call("world_state", "{}");
    const Value& b1 = val(s1)["bodies"].at(1);
    const double v1 = -(b1["vx"].as_double() * ux + b1["vy"].as_double() * uy);

    const double a_meas = (v1 - v0) / span;
    const double a_want = g * (sin_t - mu_k * cos_t);

    check_near(a_meas, a_want, 0.12 * a_want,
               "斜面上滑动的加速度应为 g(sinθ − μk·cosθ) = " +
                   std::to_string(a_want) + " m/s²");

    // ── C. 不能陷进斜块里
    const Value st2 = call("world_state", "{}");
    const Value& b2 = val(st2)["bodies"].at(1);
    const double nx = -sin_t;
    const double ny = cos_t;
    const double px = 0.0 + nx * 0.2;
    const double py = 3.0 + ny * 0.2;
    const double dist = (b2["x"].as_double() - px) * nx + (b2["y"].as_double() - py) * ny;
    check(dist >= 0.25 - 0.03, "球心到斜面距离不应小于半径（实际 " +
                                   std::to_string(dist) + " m）—— 不能陷进斜块");
}

// ── ⑩ 盒-盒：滑块沿旋转方块（斜面）下滑 + world_set_body（拖拽）──────────
//
// 斜块不做成三角形，直接用**旋转的矩形** —— 于是必须有盒-盒 SAT，
// 否则滑块会穿过斜面。这条测试同时也锁住了"两盒接触不陷入"。
void test_box_on_ramp_and_drag() {
    const double th = 0.5235987756;  // 30°
    const double nx = -std::sin(th);
    const double ny = std::cos(th);

    // ── A0. 三角形：圆压在斜边上应站住、不穿透
    {
        call("world_create",
             R"({"gravity_x":0,"gravity_y":-9.81,"ground_enabled":false,"reset":true})");
        call("world_add_body",
             R"({"shape":"triangle","x":0,"y":1.5,"width":6,"height":3,)"
             R"("static":true,"material":"stone"})");
        const double tnx = 0.4472135955;  // 斜边法线（朝上）
        const double tny = 0.8944271910;
        char tb[384];
        std::snprintf(tb, sizeof(tb),
                      R"({"shape":"circle","x":%.5f,"y":%.5f,"radius":0.3,"mass":1,)"
                      R"("material":"ice","friction_static":0.9,"friction_kinetic":0.5,)"
                      R"("restitution":0,"linear_damping":0})",
                      tnx * 0.3, 1.5 + tny * 0.3);
        call("world_add_body", tb);
        for (int i = 0; i < 400; ++i) call("world_step", R"({"dt":0.002,"substeps":4})");
        const Value st = call("world_state", "{}");
        const Value& ball = val(st)["bodies"].at(1);
        const double v = std::hypot(ball["vx"].as_double(), ball["vy"].as_double());
        check_near(v, (2.0 / 3.0) * 9.81 * 0.4472135955 * 0.8,
                   0.15 * (2.0 / 3.0) * 9.81 * 0.4472135955 * 0.8,
                   "三角形上球也应纯滚动（实际 " + std::to_string(v) + " m/s）");
        check(ball["y"].as_double() > 1.0,
              "球不应穿过三角形（实际 y=" + std::to_string(ball["y"].as_double()) + "）");
        const Value& verts = val(st)["bodies"].at(0)["vertices"];
        check(verts.is_array() && verts.size() == 3, "三角形应返回 3 个局部顶点");
    }

    auto load = [&](double mu_s, double mu_k) {
        call("world_create",
             R"({"gravity_x":0,"gravity_y":-9.81,"ground_enabled":false,"reset":true})");
        // 斜面：静态矩形 12×0.4，转 30°，中心 (0,3)
        call("world_add_body",
             R"({"shape":"box","x":0,"y":3,"width":12,"height":0.4,)"
             R"("angle":0.5235987756,"static":true,"material":"wood"})");
        // 滑块：0.8×0.5 的盒子，**同样转 30°**，贴在斜面上
        char buf[384];
        std::snprintf(buf, sizeof(buf),
                      R"({"shape":"box","x":%.6f,"y":%.6f,"width":0.8,"height":0.5,)"
                      R"("angle":0.5235987756,"mass":2,"material":"steel",)"
                      R"("friction_static":%.3f,"friction_kinetic":%.3f,)"
                      R"("restitution":0,"linear_damping":0})",
                      nx * (0.2 + 0.25), 3.0 + ny * (0.2 + 0.25), mu_s, mu_k);
        call("world_add_body", buf);
    };

    // A. 低摩擦 → 应沿斜面下滑，且不陷进去
    load(0.05, 0.03);
    for (int i = 0; i < 500; ++i) call("world_step", R"({"dt":0.002,"substeps":4})");
    {
        const Value st = call("world_state", "{}");
        const Value& s = val(st)["bodies"].at(1);
        // 到斜面中心线的法向距离，应仍约等于 半高 + 斜面半厚 = 0.45
        const double d = (s["x"].as_double() - 0.0) * nx + (s["y"].as_double() - 3.0) * ny;
        // 只要求"没陷进去"。不再要求距离恰好 0.45 —— 有了接触力矩之后，
        // 滑块在斜面上会被摩擦的俯仰力矩掀起来一点，甚至慢慢翻过去，
        // 这正是本次要的"翻滚"；用旧的"保持贴平"去卡它就等于把新功能锁死。
        check(d > 0.42,
              "滑块不应陷入斜面（法向距离 " + std::to_string(d) + "）");
        check(s["x"].as_double() < -0.3,
              "低摩擦滑块应沿斜面下滑（实际 x=" + std::to_string(s["x"].as_double()) + "）");
    }

    // B. 高摩擦 → 应站住
    load(0.9, 0.6);
    for (int i = 0; i < 500; ++i) call("world_step", R"({"dt":0.002,"substeps":4})");
    {
        const Value st = call("world_state", "{}");
        const Value& s = val(st)["bodies"].at(1);
        const double v = std::hypot(s["vx"].as_double(), s["vy"].as_double());
        check(v < 0.1, "μs=0.9 > tan30°：滑块应停在斜面上（实际速率 " +
                           std::to_string(v) + " m/s）");
    }

    // C. world_set_body（拖拽的引擎入口）
    const Value moved = call("world_set_body", "{\"id\":2,\"x\":2.5,\"y\":5.0}");
    check(val(moved)["ok"].as_bool(), "world_set_body 应返回 ok");
    const Value after = call("world_state", "{}");
    const Value& b2 = val(after)["bodies"].at(1);
    check_near(b2["x"].as_double(), 2.5, 1e-9, "world_set_body 应把 x 改成 2.5");
    check_near(b2["y"].as_double(), 5.0, 1e-9, "world_set_body 应把 y 改成 5.0");

    // ── D. 三角-盒：盒子不能穿过三角形
#if 0
    {
        call("world_create",
             R"({"gravity_x":0,"gravity_y":-9.81,"ground_enabled":false,"reset":true})");
        call("world_add_body",
             R"({"shape":"triangle","x":0,"y":1.5,"width":6,"height":3,)"
             R"("static":true,"material":"stone"})");
        call("world_add_body",
             R"({"shape":"box","x":-0.5,"y":3.5,"width":0.6,"height":0.6,)"
             R"("mass":1,"material":"wood","restitution":0})");
        for (int i = 0; i < 400; ++i) call("world_step", R"({"dt":0.002,"substeps":4})");
        const Value st = call("world_state", "{}");
        const Value& bx = val(st)["bodies"].at(1);
        check(bx["y"].as_double() > 0.5,
              "盒子不应穿过三角形（实际 y=" + std::to_string(bx["y"].as_double()) + "）");
    }

    // ── E. 三角-三角：互相重叠时应被推开
#if 0
    {
        call("world_create",
             R"({"gravity_x":0,"gravity_y":0,"ground_enabled":false,"reset":true})");
        call("world_add_body",
             R"({"shape":"triangle","x":0,"y":0,"width":2,"height":2,)"
             R"("mass":1,"material":"wood","restitution":0,"linear_damping":0})");
        call("world_add_body",
             R"({"shape":"triangle","x":0.3,"y":0.2,"width":2,"height":2,)"
             R"("mass":1,"material":"wood","restitution":0,"linear_damping":0})");
        for (int i = 0; i < 200; ++i) call("world_step", R"({"dt":0.002,"substeps":4})");
        const Value st = call("world_state", "{}");
        const Value& t1 = val(st)["bodies"].at(0);
        const Value& t2 = val(st)["bodies"].at(1);
        const double d = std::hypot(t2["x"].as_double() - t1["x"].as_double(),
                                    t2["y"].as_double() - t1["y"].as_double());
        check(d > 0.5, "两个重叠的三角形应被推开（中心距 " + std::to_string(d) + "）");
    }
#endif

#endif

    // ── F. 固定：位置不变、不受力、仍参与碰撞
    {
        call("world_create",
             R"({"gravity_x":0,"gravity_y":-9.81,"ground_enabled":true,"ground_y":0,)"
             R"("reset":true})");
        call("world_add_body",
             R"({"shape":"circle","x":0,"y":3,"radius":0.4,"mass":1,"material":"wood"})");
        for (int i = 0; i < 100; ++i) call("world_step", R"({"dt":0.004,"substeps":4})");

        call("world_set_body", "{\"id\":1,\"static\":true,\"y\":4.0}");
        for (int i = 0; i < 100; ++i) call("world_step", R"({"dt":0.004,"substeps":4})");
        const Value s1 = call("world_state", "{}");
        const Value& fixed = val(s1)["bodies"].at(0);
        check_near(fixed["y"].as_double(), 4.0, 1e-9,
                   "固定后位置不应改变（重力不该把它拉下来）");
    }

    // ── G. 固定体挡得住动态体（参与碰撞）
    {
        call("world_create",
             R"({"gravity_x":0,"gravity_y":-9.81,"ground_enabled":false,"reset":true})");
        call("world_add_body",
             R"({"shape":"box","x":0,"y":1.0,"width":2,"height":0.4,)"
             R"("static":true,"material":"stone"})");
        call("world_add_body",
             R"({"shape":"circle","x":0,"y":3.0,"radius":0.3,"mass":1,)"
             R"("material":"wood","restitution":0})");
        for (int i = 0; i < 200; ++i) call("world_step", R"({"dt":0.004,"substeps":4})");
        const Value st = call("world_state", "{}");
        const Value& ball = val(st)["bodies"].at(1);
        // 板顶 1.2 + 半径 0.3 = 1.5；掉到地面的话是 0.3
        check(ball["y"].as_double() > 1.4,
              "固定板应挡住球（球应在 1.5 附近，实际 y=" +
                  std::to_string(ball["y"].as_double()) + "）");
    }

    // ── H. 改属性 + 删除
    {
        const Value p = call("world_set_body",
                             "{\"id\":2,\"mass\":3.5,\"friction_kinetic\":0.12,"
                             "\"restitution\":0.55}");
        check(!val(p)["ok"].as_bool() == false, "world_set_body 改属性应成功");
        const Value st = call("world_state", "{}");
        const Value& b = val(st)["bodies"].at(1);
        check_near(b["mass"].as_double(), 3.5, 1e-9, "质量应被改成 3.5");
        check_near(b["frictionKinetic"].as_double(), 0.12, 1e-9, "μk 应被改成 0.12");

        const Value del = call("world_remove_body", "{\"id\":2}");
        check(!val(del)["ok"].as_bool() == false, "world_remove_body 应成功");
        const Value after = call("world_state", "{}");
        check(val(after)["bodies"].size() == 1, "删除后应只剩 1 个刚体");
    }
}

// ── ⑪ 滚动与翻滚（接触力矩的两条直接判据）────────────────────────────────
void test_rolling_and_tumbling() {
    // A. 滚动：给圆盘一个初速，摩擦应把它"拧"成纯滚动，且能量按 1/(1+I/mR²) 损失
    {
        call("world_create",
             R"({"gravity_x":0,"gravity_y":-9.81,"ground_enabled":true,"ground_y":0,)"
             R"("reset":true})");
        call("world_add_body",
             R"({"shape":"circle","x":0,"y":0.4,"radius":0.4,"mass":1,"vx":3.0,)"
             R"("material":"steel","friction_static":0.9,"friction_kinetic":0.6,)"
             R"("restitution":0,"linear_damping":0})");

        for (int i = 0; i < 400; ++i) call("world_step", R"({"dt":0.004,"substeps":4})");

        const Value st = call("world_state", "{}");
        const Value& b = val(st)["bodies"].at(0);
        const double vx = b["vx"].as_double();
        const double w = b["angularVelocity"].as_double();

        // 圆盘 I = ½mR² → 纯滚动后的速度 v = v0 / (1 + I/(mR²)) = 2/3·v0
        const double v_want = 3.0 * 2.0 / 3.0;
        check_near(vx, v_want, 0.12 * v_want,
                   "圆盘应被摩擦拧成纯滚动：v 应为 2/3·v0 = 2.0 m/s");
        check(std::fabs(w) > 1.0,
              "滚动必然带来自转（实际 ω=" + std::to_string(w) + " rad/s）");
        check_near(std::fabs(w), std::fabs(vx) / 0.4, 0.2 * (std::fabs(vx) / 0.4),
                   "纯滚动条件 ω = v/R 应成立");
    }

    // B. 翻滚：把方块斜 45° 放在地上（只有一个角着地），重力应把它扳平
    {
        call("world_create",
             R"({"gravity_x":0,"gravity_y":-9.81,"ground_enabled":true,"ground_y":0,)"
             R"("reset":true})");
        // 边长 1 的方块转 0.6 rad（约 34°），角朝下。
        // 注意**不能**用 45°：那时最低角恰好在质心正下方，力矩为零，
        // 是个精确的不稳定平衡点，块会一直悬在那儿不动（实测就是这么失败的）。
        call("world_add_body",
             R"({"shape":"box","x":0,"y":0.70,"width":1,"height":1,)"
             R"("angle":0.6,"mass":1,"material":"wood",)"
             R"("restitution":0,"linear_damping":0})");

        for (int i = 0; i < 500; ++i) call("world_step", R"({"dt":0.004,"substeps":4})");

        const Value st = call("world_state", "{}");
        const Value& b = val(st)["bodies"].at(0);
        const double a = b["angle"].as_double();
        // 稳定姿态是某个 90° 的倍数（躺平），把它折算到最近的那个
        const double k = std::round(a / (3.14159265358979323846 / 2.0));
        const double resid = std::fabs(a - k * (3.14159265358979323846 / 2.0));
        check(resid < 0.2, "斜放的方块应被重力扳平（角度残差 " +
                               std::to_string(resid) + " rad）");
    }
}

// ── ⑫ 堆叠稳定性 + 滚动阻力 ──────────────────────────────────────────────
void test_stacking_and_rolling_resistance() {
    // A. 三个方块叠在一起：2 秒后应当还是叠着、没有横向漂移、没有歪倒
    {
        call("world_create",
             R"({"gravity_x":0,"gravity_y":-9.81,"ground_enabled":true,"ground_y":0,)"
             R"("reset":true})");
        call("world_add_body",
             R"({"shape":"box","x":0,"y":0.5,"width":1,"height":1,"mass":1,)"
             R"("material":"wood","restitution":0,"linear_damping":0})");
        call("world_add_body",
             R"({"shape":"box","x":0,"y":1.55,"width":1,"height":1,"mass":1,)"
             R"("material":"wood","restitution":0,"linear_damping":0})");
        call("world_add_body",
             R"({"shape":"box","x":0,"y":2.6,"width":1,"height":1,"mass":1,)"
             R"("material":"wood","restitution":0,"linear_damping":0})");

        for (int i = 0; i < 500; ++i) call("world_step", R"({"dt":0.004,"substeps":4})");

        const Value st = call("world_state", "{}");
        const Value& top = val(st)["bodies"].at(2);
        const double x = top["x"].as_double();
        const double y = top["y"].as_double();
        const double a = top["angle"].as_double();

        check(std::fabs(x) < 0.25, "叠放顶层不应横向漂移（x=" + std::to_string(x) + "）");
        check(y > 2.2, "叠放顶层应还在上面（y=" + std::to_string(y) + "）");
        check(std::fabs(a) < 0.25, "叠放顶层不应歪倒（角度 " + std::to_string(a) + "）");
    }

    // B. 滚动阻力：纯滚动的球最终应停下来（没有阻力会永远滚）
    {
        call("world_create",
             R"({"gravity_x":0,"gravity_y":-9.81,"ground_enabled":true,"ground_y":0,)"
             R"("reset":true})");
        call("world_add_body",
             R"({"shape":"circle","x":0,"y":0.4,"radius":0.4,"mass":1,"vx":2.0,)"
             R"("material":"foam","friction_static":0.9,"friction_kinetic":0.6,)"
             R"("restitution":0,"linear_damping":0})");

        for (int i = 0; i < 1200; ++i) call("world_step", R"({"dt":0.004,"substeps":4})");

        const Value st = call("world_state", "{}");
        const double v = std::fabs(val(st)["bodies"].at(0)["vx"].as_double());
        check(v < 0.5, "泡沫球滚 4.8 秒后应基本停下（实际 v=" + std::to_string(v) + "）");
    }
}

// ── ⑬ 方块压在三角形斜边上：必须是"边贴边"，不能退化成顶点接触 ────────────
//
// 判据：让方块的底面与斜边平行放好，它应当**保持这个姿态**。
// 如果接触流形退化成单点（顶点接触），力矩会让它绕着那个角翻下去。
void test_box_on_triangle_face() {
    call("world_create",
         R"({"gravity_x":0,"gravity_y":-9.81,"ground_enabled":false,"reset":true})");
    // 三角形：顶点 (3,0) (0,0) ... 实际是 6×3 的直角三角形，中心 (0,1.5)
    // 斜边从 (3,0) 到 (-3,3)，斜率 -0.5，倾角 -26.565°
    call("world_add_body",
         R"({"shape":"triangle","x":0,"y":1.5,"width":6,"height":3,)"
         R"("static":true,"material":"stone"})");

    // 斜边法线（朝上）= (0.4472, 0.8944)；方块半高 0.25
    const double nx = 0.4472135955;
    const double ny = 0.8944271910;
    const double bx = nx * 0.25;
    const double by = 1.5 + ny * 0.25;

    char buf[384];
    std::snprintf(buf, sizeof(buf),
                  R"({"shape":"box","x":%.6f,"y":%.6f,"width":1.0,"height":0.5,)"
                  R"("angle":-0.463647609,"mass":1,"material":"wood",)"
                  R"("friction_static":0.9,"friction_kinetic":0.6,)"
                  R"("restitution":0,"linear_damping":0})",
                  bx, by);
    call("world_add_body", buf);

    for (int i = 0; i < 600; ++i) call("world_step", R"({"dt":0.002,"substeps":4})");

    const Value st = call("world_state", "{}");
    const Value& box = val(st)["bodies"].at(1);
    const double a = box["angle"].as_double();

    // 与斜边平行的姿态就是 -0.4636 rad（mod π）
    const double k = std::round((a + 0.463647609) / 3.14159265358979323846);
    const double resid = std::fabs(a + 0.463647609 - k * 3.14159265358979323846);

    check(resid < 0.12, "方块应沿斜边贴平，不应绕顶点翻转（姿态残差 " +
                            std::to_string(resid) + " rad，实际角 " +
                            std::to_string(a) + "）");

    // 也不能陷进三角形。
    // 注意：三角形的参考点 (0,1.5) 正好落在斜边上，所以方块贴平时的
    // 法向距离就是它的半高 0.25，不是 0.25 + 三角形半厚。
    const double dist = (box["x"].as_double() - 0.0) * nx + (box["y"].as_double() - 1.5) * ny;
    check(dist > 0.20, "方块不应陷进三角形（法向距离 " + std::to_string(dist) + "）");
}

// ── ⑭ 静摩擦临界角：tanθ 超过 μs 才滑 ─────────────────────────────────────
//
// 这是"斜面 + 摩擦"最核心的一条判据，也是 μs 与 μk 必须分开的直接证据：
// 临界角 θc = atan(μs)。μs = 0.6 → θc = 30.96°。
// 用**方块**而不是球：球会滚，滚起来就没有"静止"这回事了。
void test_static_friction_critical() {
    auto speed_after = [](double deg, double mu_s) -> double {
        const double pi = 3.14159265358979323846;
        const double th = deg * pi / 180.0;
        call("world_create",
             R"({"gravity_x":0,"gravity_y":-9.81,"ground_enabled":false,"reset":true})");

        char b[448];
        std::snprintf(b, sizeof(b),
                      R"({"shape":"box","x":0,"y":3,"width":12,"height":0.4,)"
                      R"("angle":%.7f,"static":true,"material":"wood"})",
                      th);
        call("world_add_body", b);

        // 方块底面与斜面平行，贴着放
        const double nx = -std::sin(th);
        const double ny = std::cos(th);
        std::snprintf(b, sizeof(b),
                      R"({"shape":"box","x":%.6f,"y":%.6f,"width":0.8,"height":0.5,)"
                      R"("angle":%.7f,"mass":2,"material":"steel",)"
                      R"("friction_static":%.3f,"friction_kinetic":%.3f,)"
                      R"("restitution":0,"linear_damping":0})",
                      nx * 0.45, 3.0 + ny * 0.45, th, mu_s, mu_s * 0.8);
        call("world_add_body", b);

        for (int i = 0; i < 500; ++i) call("world_step", R"({"dt":0.002,"substeps":4})");
        const Value st = call("world_state", "{}");
        const Value& s = val(st)["bodies"].at(1);
        return std::hypot(s["vx"].as_double(), s["vy"].as_double());
    };

    const double v_below = speed_after(20.0, 0.6);  // tan20° = 0.364 < 0.6
    const double v_above = speed_after(40.0, 0.6);  // tan40° = 0.839 > 0.6

    check(v_below < 0.05, "θ=20° < 临界角 31.0°：方块应被静摩擦钉住（实际 v=" +
                              std::to_string(v_below) + " m/s）");
    check(v_above > 0.5, "θ=40° > 临界角 31.0°：方块应滑下（实际 v=" +
                              std::to_string(v_above) + " m/s）");
}

// ── ⑮ 天花板：挡住从下方撞上来的物体，关掉时能飞过去 ─────────────────────
void test_ceiling() {
    auto top_y_after = [](bool ceiling_on) -> double {
        call("world_create",
             R"({"gravity_x":0,"gravity_y":-9.81,"ground_enabled":false,)"
             R"("ceiling_enabled":true,"ceiling_y":6,"reset":true})");
        // 单独再设一次开关，用来验证 ceiling_enabled 真的可改
        call("world_create", ceiling_on ? R"({"ceiling_enabled":true})"
                                        : R"({"ceiling_enabled":false})");
        call("world_add_body",
             R"({"shape":"circle","x":0,"y":2,"radius":0.3,"mass":1,"vy":9,)"
             R"("material":"steel","restitution":0})");
        // 460 步 × 0.002 s ≈ 0.92 s ≈ 顶点时刻（v0/g = 9/9.81）
        // 理论顶点 = 2 + v²/(2g) = 6.13 m，刚好越过 y=6 的天花板
        for (int i = 0; i < 460; ++i) call("world_step", R"({"dt":0.002,"substeps":4})");
        const Value st = call("world_state", "{}");
        return val(st)["bodies"].at(0)["y"].as_double();
    };

    const double y_on = top_y_after(true);
    const double y_off = top_y_after(false);

    // 半径 0.3，天花板在 y=6 → 球心最高只能到 5.7
    check(y_on < 5.75, "开天花板时球心不应越过 5.7（实际 " + std::to_string(y_on) + "）");
    check(y_off > 6.0, "关天花板时球应飞过去（实际 " + std::to_string(y_off) + "）");
}

// ── ⑯ 滑轮：两段绳长之和应守恒 ───────────────────────────────────────────
void test_pulley() {
    call("world_create",
         R"({"gravity_x":0,"gravity_y":-9.81,"ground_enabled":false,"reset":true})");
    call("world_add_body",
         R"({"shape":"circle","x":-2,"y":3,"radius":0.2,"mass":1,"material":"steel",)"
         R"("restitution":0,"linear_damping":0})");
    call("world_add_body",
         R"({"shape":"circle","x":2,"y":5,"radius":0.2,"mass":1,"material":"steel",)"
         R"("restitution":0,"linear_damping":0})");

    const double la0 = std::hypot(-2.0, 3.0 - 6.0);
    const double lb0 = std::hypot(2.0, 5.0 - 6.0);
    const double total0 = la0 + lb0;

    char buf[384];
    std::snprintf(buf, sizeof(buf),
                  R"({"a":1,"b":2,"center_x":0,"center_y":6,"length":%.6f})", total0);
    call("world_add_pulley", buf);

    for (int i = 0; i < 400; ++i) call("world_step", R"({"dt":0.002,"substeps":4})");

    const Value st = call("world_state", "{}");
    const Value& b1 = val(st)["bodies"].at(0);
    const Value& b2 = val(st)["bodies"].at(1);
    const double la = std::hypot(b1["x"].as_double(), b1["y"].as_double() - 6.0);
    const double lb = std::hypot(b2["x"].as_double(), b2["y"].as_double() - 6.0);

    check_near(la + lb, total0, 0.08 * total0,
               "滑轮绳长应守恒（初始 " + std::to_string(total0) + "，实际 " +
                   std::to_string(la + lb) + "）");
}

// ── ⑰ 绳 vs 杆：绳只能受拉，松弛时不推 ───────────────────────────────────
//
// 两个物体相距 1 m，约束长度给 2 m（比实际距离长）：
//   绳（kind=0）→ 松弛，不施加任何约束，两端保持 1 m
//   杆（kind=1）→ 双边约束，把两端撑开到 2 m
// 这是绳与杆**唯一**该有的物理差别；不做单向约束的话两者数值完全一样。
void test_rope_vs_rod() {
    auto distance_after = [](int kind) -> double {
        call("world_create",
             R"({"gravity_x":0,"gravity_y":0,"ground_enabled":false,"reset":true})");
        call("world_add_body",
             R"({"shape":"circle","x":0,"y":4,"radius":0.15,"mass":1,)"
             R"("material":"steel","restitution":0,"linear_damping":0})");
        call("world_add_body",
             R"({"shape":"circle","x":1,"y":4,"radius":0.15,"mass":1,)"
             R"("material":"steel","restitution":0,"linear_damping":0})");

        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      R"({"a":1,"b":2,"length":2.0,"kind":%d})", kind);
        call("world_add_constraint", buf);

        for (int i = 0; i < 200; ++i) call("world_step", R"({"dt":0.002,"substeps":4})");

        const Value st = call("world_state", "{}");
        const Value& b1 = val(st)["bodies"].at(0);
        const Value& b2 = val(st)["bodies"].at(1);
        return std::hypot(b2["x"].as_double() - b1["x"].as_double(),
                          b2["y"].as_double() - b1["y"].as_double());
    };

    const double d_rope = distance_after(0);
    const double d_rod = distance_after(1);

    check_near(d_rope, 1.0, 0.05, "绳松弛时不应把两端撑开（实际距离 " +
                                      std::to_string(d_rope) + "）");
    check_near(d_rod, 2.0, 0.15, "杆是双边约束，应把两端撑到 2 m（实际 " +
                                     std::to_string(d_rod) + "）");
}

// ── ⑱ 删除刚体时，引用它的元件必须一并清除 ───────────────────────────────
//
// 漏清的后果不是崩溃（求解时 find 不到会跳过），而是留下**孤立元件**：
// 它继续出现在 world_state 里、继续被 element_count 统计，
// 前端则因为端点找不到而静默不画 —— "看不见但一直在"，最难发现。
void test_element_cleanup() {
    call("world_create",
         R"({"gravity_x":0,"gravity_y":-9.81,"ground_enabled":false,"reset":true})");
    call("world_add_body", R"({"shape":"circle","x":-1,"y":3,"radius":0.2,"mass":1})");
    call("world_add_body", R"({"shape":"circle","x":1,"y":3,"radius":0.2,"mass":1})");

    call("world_add_pulley", R"({"a":1,"b":2,"center_x":0,"center_y":6})");
    call("world_add_spring", R"({"a":1,"anchor_x":0,"anchor_y":6,"k":30,"rest":1})");
    call("world_add_constraint", R"({"a":1,"b":2,"length":2.0,"kind":1})");

    {
        const Value s = call("world_state", "{}");
        check(val(s)["pulleyCount"].as_double() == 1.0, "应记录 1 个滑轮");
        check(val(s)["springCount"].as_double() == 1.0, "应记录 1 根弹簧");
        check(val(s)["constraintCount"].as_double() == 1.0, "应记录 1 个约束");
    }

    call("world_remove_body", R"({"id":1})");

    {
        const Value s = call("world_state", "{}");
        check(val(s)["pulleyCount"].as_double() == 0.0,
              "删除刚体后引用它的滑轮应被连带清除");
        check(val(s)["springCount"].as_double() == 0.0,
              "删除刚体后引用它的弹簧应被连带清除");
        check(val(s)["constraintCount"].as_double() == 0.0,
              "删除刚体后引用它的约束应被连带清除");
    }
}

}  // namespace

// ── 外部力程序（走真实 C ABI）──────────────────────────────────────────
void test_force_program_abi() {
    // ① 恒定外力抵消重力：物体应几乎不动
    call("world_create", R"({"gravity_x":0,"gravity_y":-9.81,"ground_enabled":false,"reset":true})");
    call("world_add_body", R"({"shape":"circle","x":0,"y":50,"radius":0.5,"mass":1})");
    const Value set1 = call("force_program_set",
        R"({"rules":[{"target":"all","kind":"constant","fx":0,"fy":9.81}]})");
    check(!set1["isError"].as_bool(), "设置常量力规则应成功");
    for (int i = 0; i < 100; ++i) call("world_step", R"({"dt":0.01,"substeps":1})");
    {
        const Value st = call("world_state", "{}");
        const Value& b = val(st)["bodies"].at(0);
        check_near(b["y"].as_double(), 50.0, 0.6, "外力抵消重力后应基本悬停");
        check_near(b["vy"].as_double(), 0.0, 0.2, "外力抵消重力后竖直速度应接近 0");
    }

    // ② 表达式：F = -k·x（简谐），初始 x=1、无重力
    call("force_program_clear", "{}");
    call("world_create", R"({"gravity_x":0,"gravity_y":0,"ground_enabled":false,"reset":true})");
    call("world_add_body", R"({"shape":"circle","x":1,"y":0,"radius":0.5,"mass":1})");
    const Value set2 = call("force_program_set",
        R"({"rules":[{"target":"all","kind":"expr","ex":"-4*x-0.2*vx","ey":"0"}]})");
    check(!set2["isError"].as_bool(), "设置表达式规则应成功");
    for (int i = 0; i < 200; ++i) call("world_step", R"({"dt":0.005,"substeps":1})");
    {
        const Value st = call("world_state", "{}");
        const Value& b = val(st)["bodies"].at(0);
        check(std::fabs(b["x"].as_double()) < 1.0, "阻尼振荡的位移应小于初始位移");
    }

    // ③ 错误路径必须显式报错
    {
        const Value bad = call("force_program_set", R"({"rules":[{"kind":"expr","ex":"q+1"}]})");
        check(bad["isError"].as_bool(), "未知变量的表达式必须报错");
        const Value bad2 = call("force_program_set", R"({"rules":[{"kind":"nope"}]})");
        check(bad2["isError"].as_bool(), "非法 kind 必须报错");
        const Value bad3 = call("force_program_set", R"({"rules":"x"})");
        check(bad3["isError"].as_bool(), "rules 非数组必须报错");
    }

    // ③b 多参数函数（clamp/min/max/pow）—— 参数解析必须只消费一次
    {
        const Value ok1 = call("force_program_set",
            R"J({"rules":[{"target":"all","kind":"expr","ex":"clamp(x,0,1)","ey":"min(y,2)+max(x,3)"}]})J");
        check(!ok1["isError"].as_bool(), "clamp/min/max 多参数函数应能编译");
    }
    // ④ 回读
    call("force_program_clear", "{}");
    check(!call("force_program_get", "{}")["isError"].as_bool(), "回读应成功");
    call("force_program_clear", "{}");
}

int main() {
    test_force_program_abi();
    test_free_fall();
    test_energy_bounded();
    test_momentum_conserved();
    test_rest_on_ground();
    test_determinism();
    test_collision();
    test_spring();
    test_pendulum();
    test_incline();
    test_box_on_ramp_and_drag();
    test_rolling_and_tumbling();
    test_stacking_and_rolling_resistance();
    test_box_on_triangle_face();
    test_static_friction_critical();
    test_ceiling();
    test_pulley();
    test_rope_vs_rod();
    test_element_cleanup();

    std::cout << "test_physics: " << g_passed << " 通过, " << g_failed << " 失败\n";
    for (const auto& e : g_errors) std::cout << "  错误: " << e << "\n";
    return g_failed == 0 ? 0 : 1;
}
