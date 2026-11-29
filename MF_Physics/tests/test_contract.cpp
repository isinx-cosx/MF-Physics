// test_contract.cpp — 引擎 ABI 与注册表契约测试。
//
// 这是 /WHOLEARCHIVE 的守门人。各 *_api.cpp 靠一个**无外部引用的全局对象**
// 注册；静态库链接时链接器只抽取"解决了未定义符号"的目标文件，这些注册器
// 不被任何符号引用 → 整个目标文件被丢弃 → 注册表为空 → 全部 action 消失。
// 而这种失效是**静默的**：DLL 照常加载、function_exists 照常能调，
// 只是每个 action 都返回"未找到函数"。
//
// 所以必须钉住精确的 action 数量。新增 action 时**故意**改这个常量，
// 让它成为一次有意识的动作，而不是悄悄漂移。

#include "api.h"

#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_passed = 0;
int g_failed = 0;
std::vector<std::string> g_errors;

void check(bool cond, const std::string& what) {
    if (cond) {
        ++g_passed;
    } else {
        ++g_failed;
        g_errors.push_back(what);
    }
}

// 每次新增 action 都要有意识地 +1。
// 当前 12 个：list_functions, physics_info, world_create, world_reset,
//              world_add_body, world_remove_body, world_set_body,
//              world_add_spring, world_add_constraint, world_step,
//              world_state, world_forces
// 当前 13 个：list_functions, physics_info, world_create, world_reset,
//              world_add_body, world_remove_body, world_set_body,
//              world_add_spring, world_add_constraint, world_add_pulley,
//              world_step, world_state, world_forces
constexpr int kExpectedActionCount = 13;

std::string call(const std::string& name, const std::string& args) {
    std::vector<char> buf(4 * 1024 * 1024);
    const int n = physics_call(name.c_str(), args.c_str(), buf.data(),
                               static_cast<int>(buf.size()));
    if (n < 0) return "<BUFFER_TOO_SMALL_OR_BAD_ARGS>";
    return std::string(buf.data(), static_cast<std::size_t>(n));
}

bool has(const std::string& hay, const std::string& needle) {
    return hay.find(needle) != std::string::npos;
}

void test_abi() {
    check(function_exists("list_functions"), "function_exists(list_functions) 应为真");
    check(function_exists("physics_info"), "function_exists(physics_info) 应为真");
    check(!function_exists("no_such_action_xyz"),
          "function_exists(不存在的名字) 应为假");
    check(!function_exists(nullptr), "function_exists(nullptr) 应为假");

    // 空指针 / 非法缓冲必须返回 -1，而不是崩溃
    char small[8];
    check(physics_call(nullptr, "{}", small, 8) == -1,
          "physics_call(name=nullptr) 应返回 -1");
    check(physics_call("list_functions", nullptr, small, 8) == -1,
          "physics_call(args=nullptr) 应返回 -1");
    check(physics_call("list_functions", "{}", nullptr, 8) == -1,
          "physics_call(buf=nullptr) 应返回 -1");
    check(physics_call("list_functions", "{}", small, 0) == -1,
          "physics_call(out_size=0) 应返回 -1");
    // 缓冲装不下（list_functions 的结果远超 8 字节）
    check(physics_call("list_functions", "{}", small, 8) == -1,
          "physics_call 缓冲不足应返回 -1");

    // 未知 action 不返回 -1，而是返回 isError:true 的信封
    const std::string r = call("no_such_action_xyz", "{}");
    check(has(r, "\"isError\":true"), "未知 action 应为 isError:true");
    check(has(r, "未找到函数"), "未知 action 的 value 应说明未找到函数");
}

void test_registry_guard() {
    const std::string r = call("list_functions", "{}");
    check(has(r, "\"isError\":false"), "list_functions 应为 isError:false");

    const std::string needle = "\"count\":" + std::to_string(kExpectedActionCount);
    check(has(r, needle),
          "注册的 action 数量必须等于 " + std::to_string(kExpectedActionCount) +
              "（实际返回：" + r.substr(0, 200) + "）。若不等，检查 CMake 的 "
              "/WHOLEARCHIVE 是否生效 —— 否则注册器被静默丢弃。");
}

void test_envelope() {
    const std::string r = call("physics_info", "{}");
    check(has(r, "\"isError\":false"), "physics_info 应为 isError:false");
    check(has(r, "\"version\""), "physics_info 应含 version 字段");
    check(has(r, "\"units\""), "physics_info 应含 units 字段");

    // 非对象参数应被归为「缺参数」而不是崩溃
    const std::string bad = call("physics_info", "[]");
    check(has(bad, "\"isError\":false") || has(bad, "\"isError\":true"),
          "非对象参数不应导致进程异常");
}

}  // namespace

int main() {
    test_abi();
    test_registry_guard();
    test_envelope();

    std::cout << "test_contract: " << g_passed << " 通过, " << g_failed
              << " 失败\n";
    for (const auto& e : g_errors) std::cout << "  错误: " << e << "\n";
    return g_failed == 0 ? 0 : 1;
}
