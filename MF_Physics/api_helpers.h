// api_helpers.h — 各模块 JSON 分发层共用的辅助函数（仅头文件）。
//
// 提供参数提取、结果对象构造与 handler 包装，避免每个 *_api.cpp 重复。
//
// 与 MF-Mathematics 的 api_helpers.h 的差异：
//   · **没有** is_expression_key / normalize_expr_arg —— 物理侧不处理
//     LaTeX、隐式乘法、方程等号，那些是符号计算的事，交给数学引擎；
//   · 多了物理专用的 get_vec2 与 require_finite —— 物理量里混进 NaN
//     会**静默污染整个 World**，必须在入口挡住，而不是等它在几十帧后
//     表现为「物体凭空消失」。

#pragma once

#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "json.hpp"
#include "registry.hpp"

namespace mf::api {

using mf::json::Value;

// ── 结果信封 ────────────────────────────────────────────────────────────────

inline Value result_ok(Value v) {
    Value obj = Value::make_object();
    obj.set("isError", Value(false));
    obj.set("value", std::move(v));
    return obj;
}

inline Value result_err(const std::string& msg) {
    Value obj = Value::make_object();
    obj.set("isError", Value(true));
    obj.set("value", Value(msg));
    return obj;
}

// ── 参数错误 ────────────────────────────────────────────────────────────────

struct arg_error : std::invalid_argument {
    explicit arg_error(const std::string& m) : std::invalid_argument(m) {}
};

inline const char* value_type_name(const Value& v) {
    if (v.is_null()) return "null";
    if (v.is_bool()) return "布尔";
    if (v.is_int()) return "整数";
    if (v.is_number()) return "数字";
    if (v.is_string()) return "字符串";
    if (v.is_array()) return "数组";
    if (v.is_object()) return "对象";
    return "未知类型";
}

/** 本次调用实际传入的参数键，用于「你是不是把名字写错了」这类排查。 */
inline std::string keys_of(const Value& args) {
    if (!args.is_object()) return "（参数不是 JSON 对象）";
    std::string out;
    for (const auto& k : args.keys()) {
        if (!out.empty()) out += ", ";
        out += k;
    }
    return out.empty() ? "（无）" : out;
}

/** 必需参数缺失时抛出，信息里带期望类型与实际传入的键。 */
inline void throw_missing(const Value& args, const char* key, const char* type) {
    throw arg_error(std::string("缺少必填参数 ") + key + "（应为" + type +
                    "）。本次调用传入的参数键：" + keys_of(args));
}

/** 参数存在但类型不符时抛出。 */
[[noreturn]] inline void throw_type(const Value& args, const char* key,
                                    const char* type) {
    const Value& v = args[key];
    throw arg_error(std::string("参数 ") + key + " 类型错误：应为" + type +
                    "，实际收到" + value_type_name(v) + "。本次调用传入的参数键：" +
                    keys_of(args));
}

template <typename T, typename Fn>
inline T with_type_check(const Value& args, const char* key, const char* type,
                         Fn&& get) {
    if (!args.is_object() || !args.has(key)) throw_missing(args, key, type);
    try {
        return get();
    } catch (const std::exception&) {
        throw_type(args, key, type);
    }
}

// ── 数值卫生 ────────────────────────────────────────────────────────────────

/**
 * 拒绝 NaN / ±Inf。
 *
 * 为什么在入口挡：物理是**迭代**的。一个 NaN 进入位置或速度后，
 * 下一帧的力依赖它、再下一帧的碰撞依赖那个力，几帧之内整个 World
 * 全变 NaN，而错误现场（谁传进来的）早已不可追溯。
 * 在第一次赋值前抛错，错误就还留在能定位的地方。
 */
inline double require_finite(double v, const char* what) {
    if (!std::isfinite(v)) {
        throw arg_error(std::string(what) + " 不是有限数（收到 NaN 或 ±Inf）。"
                        "物理是迭代的：非有限值会在一帧内污染整个场景，"
                        "请在调用方修正输入。");
    }
    return v;
}

// ── 标量参数 ────────────────────────────────────────────────────────────────

inline long long get_int(const Value& args, const char* key) {
    return with_type_check<long long>(args, key, "整数",
                                      [&] { return args[key].as_int(); });
}

inline long long get_int_opt(const Value& args, const char* key, long long def) {
    if (!args.is_object() || !args.has(key)) return def;
    return with_type_check<long long>(args, key, "整数",
                                      [&] { return args[key].as_int(); });
}

/**
 * 带上界的整数参数。
 *
 * 物理里同样有一类参数直接决定**循环次数或内存规模**：
 * sub_steps / iterations / max_bodies / samples / n。没有上限时
 * 用户填一个大数就等于让引擎去算一个跑不完的东西。
 */
inline long long get_int_bounded(const Value& args, const char* key, long long lo,
                                 long long hi, const char* what = nullptr) {
    const long long v = get_int(args, key);
    if (v < lo || v > hi) {
        const std::string name = what && *what ? what : key;
        std::string msg = name + " 超出可计算范围 [" + std::to_string(lo) + ", " +
                          std::to_string(hi) + "]：收到 " + std::to_string(v);
        if (v > hi)
            msg += "。上限是为了避免单次调用卡死界面——这类参数直接决定"
                   "循环次数或分配大小，代价随它迅速增长；需要更大规模请分批做。";
        throw arg_error(msg);
    }
    return v;
}

inline long long get_int_opt_bounded(const Value& args, const char* key,
                                     long long def, long long lo, long long hi,
                                     const char* what = nullptr) {
    if (!args.is_object() || !args.has(key)) return def;
    return get_int_bounded(args, key, lo, hi, what);
}

inline double get_double(const Value& args, const char* key) {
    const double v = with_type_check<double>(args, key, "数字",
                                             [&] { return args[key].as_double(); });
    return require_finite(v, key);
}

inline double get_double_opt(const Value& args, const char* key, double def) {
    if (!args.is_object() || !args.has(key)) return def;
    return get_double(args, key);
}

inline bool get_bool(const Value& args, const char* key) {
    return with_type_check<bool>(args, key, "布尔",
                                 [&] { return args[key].as_bool(); });
}

inline bool get_bool_opt(const Value& args, const char* key, bool def) {
    if (!args.is_object() || !args.has(key)) return def;
    return args[key].as_bool();
}

inline std::string get_string(const Value& args, const char* key) {
    return with_type_check<std::string>(args, key, "字符串",
                                        [&] { return args[key].as_string(); });
}

inline std::string get_string_opt(const Value& args, const char* key,
                                  const std::string& def) {
    if (!args.is_object() || !args.has(key)) return def;
    return with_type_check<std::string>(args, key, "字符串",
                                        [&] { return args[key].as_string(); });
}

// ── 数组参数 ────────────────────────────────────────────────────────────────

inline std::vector<double> get_double_array(const Value& args, const char* key) {
    if (!args.is_object() || !args.has(key) || !args[key].is_array())
        throw_missing(args, key, "数字数组");
    const Value& arr = args[key];
    std::vector<double> out;
    out.reserve(arr.size());
    for (std::size_t i = 0; i < arr.size(); ++i) {
        try {
            out.push_back(require_finite(arr.at(i).as_double(), key));
        } catch (const arg_error&) {
            throw;
        } catch (const std::exception&) {
            throw arg_error(std::string("数组参数 ") + key + " 的第 " +
                            std::to_string(i) + " 项不是数字（实际为" +
                            value_type_name(arr.at(i)) + "）");
        }
    }
    return out;
}

inline std::vector<long long> get_int_array(const Value& args, const char* key) {
    if (!args.is_object() || !args.has(key) || !args[key].is_array())
        throw_missing(args, key, "整数数组");
    const Value& arr = args[key];
    std::vector<long long> out;
    out.reserve(arr.size());
    for (std::size_t i = 0; i < arr.size(); ++i) {
        try {
            out.push_back(arr.at(i).as_int());
        } catch (const std::exception&) {
            throw arg_error(std::string("数组参数 ") + key + " 的第 " +
                            std::to_string(i) + " 项不是整数（实际为" +
                            value_type_name(arr.at(i)) + "）");
        }
    }
    return out;
}

/** 二维向量参数，写法 [x, y]。物理里位置/速度/外力的标准形状。 */
inline std::pair<double, double> get_vec2(const Value& args, const char* key) {
    const std::vector<double> v = get_double_array(args, key);
    if (v.size() != 2) {
        throw arg_error(std::string("参数 ") + key + " 应为长度 2 的数组 [x, y]，实际长度 " +
                        std::to_string(v.size()));
    }
    return {v[0], v[1]};
}

inline std::pair<double, double> get_vec2_opt(const Value& args, const char* key,
                                              double dx, double dy) {
    if (!args.is_object() || !args.has(key)) return {dx, dy};
    return get_vec2(args, key);
}

// ── 序列化辅助 ──────────────────────────────────────────────────────────────

inline Value to_double_array(const std::vector<double>& v) {
    Value arr = Value::make_array();
    for (double x : v) arr.push_back(Value(x));
    return arr;
}

inline Value to_int_array(const std::vector<long long>& v) {
    Value arr = Value::make_array();
    for (long long x : v) arr.push_back(Value(x));
    return arr;
}

inline Value to_vec2(double x, double y) {
    Value arr = Value::make_array();
    arr.push_back(Value(x));
    arr.push_back(Value(y));
    return arr;
}

// ── handler 包装：解析参数 → 执行 → 序列化；异常转 {"isError":true} ────────
//
// signature 为可选的人类可读调用签名（如 "{dt: number, substeps?: int}"）。
// 参数类错误会自动补上它，使调用方一次就能看出「该怎么调」。

template <typename Fn>
mf::registry::Handler make_handler(Fn&& fn, const std::string& signature = "") {
    return [fn, signature](const std::string& args_json) -> std::string {
        try {
            const Value args = Value::parse(args_json);
            return result_ok(fn(args)).to_string();
        } catch (const arg_error& e) {
            std::string msg = e.what();
            if (!signature.empty()) msg += "。期望签名：" + signature;
            return result_err(msg).to_string();
        } catch (const std::exception& e) {
            return result_err(e.what()).to_string();
        } catch (...) {
            // 非 std 异常。不拦的话它会穿过 extern "C" 的 physics_call 边界——
            // 那是未定义行为，表现为**整个宿主进程被终止**，而不是一次可恢复的
            // 调用失败。
            return result_err(
                "引擎内部错误：该调用的处理函数抛出了非标准异常。"
                "输入已触发未预期路径，请把场景参数反馈给开发者。").to_string();
        }
    };
}

}  // namespace mf::api
