// introspect_api.cpp — 引擎自省能力
//
//   list_functions {} → 全部已注册 action 名（按字典序）+ count
//   physics_info  {} → 引擎版本、单位约定、坐标系、当前 Phase
//
// 动机：前端存在一份「界面模式 → 引擎函数」的映射表（engineMap.ts）。
// 硬编码表会与真实注册表漂移，出现「界面选了某模式、引擎却根本没这个函数」
// 的静默失败 —— 引擎照常返回，界面空白。有了 list_functions，前端启动时
// 自检一次，把未接入的模式显式标注出来。
//
// 另外 list_functions 的 count 是 /WHOLEARCHIVE 失效的**唯一守门人**：
// 注册器被链接器丢弃时 DLL 照常加载、function_exists 照常可调，只有 count
// 会掉。测试钉住它。

#include "api_helpers.h"
#include "json.hpp"
#include "registry.hpp"

#include <string>
#include <vector>

namespace {

using mf::api::make_handler;
using mf::json::Value;

// 编译期判据，避免手写版本号与行为漂移
constexpr const char* kEngineVersion = "0.1.0";
constexpr const char* kEnginePhase = "1.1";

void register_all() {
    mf::registry::register_function(
        "list_functions",
        make_handler(
            [](const Value&) {
                const std::vector<std::string> names = mf::registry::registered_names();
                Value arr = Value::make_array();
                for (const auto& n : names) arr.push_back(Value(n));
                Value obj = Value::make_object();
                obj.set("functions", std::move(arr));
                obj.set("count", Value(static_cast<long long>(names.size())));
                return obj;
            },
            "{}（无参数）"));

    mf::registry::register_function(
        "physics_info",
        make_handler(
            [](const Value&) {
                Value obj = Value::make_object();
                obj.set("version", Value(kEngineVersion));
                obj.set("phase", Value(kEnginePhase));
                obj.set("units", Value("m / kg / s，角度一律弧度"));
                obj.set("axes", Value("x 向右、y 向上（右手系）；屏幕 y 轴翻转由 UI 负责"));
                obj.set("determinism",
                        Value("同一 dt 序列 + 同一初始状态 ⇒ 逐位相同轨迹"));
                obj.set("envelope", Value("{isError, value}；\"未实现\" 也是 isError:false"));
                obj.set("actions", Value(static_cast<long long>(
                                         mf::registry::registered_names().size())));
                return obj;
            },
            "{}（无参数）"));
}

struct Registrar {
    Registrar() { register_all(); }
};
const Registrar g_introspect_registrar;

}  // namespace
