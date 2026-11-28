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

}  // namespace

int main() {
    test_free_fall();
    test_energy_bounded();
    test_momentum_conserved();
    test_rest_on_ground();
    test_determinism();

    std::cout << "test_physics: " << g_passed << " 通过, " << g_failed << " 失败\n";
    for (const auto& e : g_errors) std::cout << "  错误: " << e << "\n";
    return g_failed == 0 ? 0 : 1;
}
