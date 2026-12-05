// compute/backend.hpp — 执行后端抽象（串行 / 多线程 / GPU）。
//
// 为什么现在就做：加速方案一旦写进各域代码，后面换后端就是重写。
// 这里把"在哪个后端上跑"收敛成一个查询 + 一个统一入口，
// 各域只关心 kernel 本身，不关心它跑在 CPU 还是 GPU 上。
//
// **GPU 接口在本轮只是预留**：能力查询返回 false 并给出原因，
// 任何 GPU 调用都返回失败 —— 而不是静默回落到 CPU。
// 静默回落是性能优化里最坏的一种"成功"：程序能跑，但慢得莫名其妙，
// 且没人知道 GPU 其实没启用。

#pragma once

#include <cstddef>

namespace mf {
namespace compute {

enum class BackendKind { Serial = 0, Threads = 1, Gpu = 2 };

/**
 * 一个后端的可用性。
 *
 * `reason` 在不可用时**必须**非空：调用方要能把"为什么不可用"原样告诉用户，
 * 而不是让用户对着一个 false 猜。
 */
struct BackendCaps {
    bool available = false;
    const char* name = "unknown";
    const char* reason = "";
};

inline BackendCaps backend_caps(BackendKind kind) {
    switch (kind) {
        case BackendKind::Serial:
            return BackendCaps{true, "serial", ""};
        case BackendKind::Threads:
            return BackendCaps{false, "threads", "多线程后端未实现（计划阶段 5）"};
        case BackendKind::Gpu:
            return BackendCaps{false, "gpu", "GPU 后端未实现（接口已预留，计划阶段 9）"};
    }
    return BackendCaps{false, "unknown", "未知后端"};
}

/**
 * 请求一个后端；不可用时回落到 serial，并返回**实际生效**的后端。
 *
 * 这里不抛异常：后端选择是运行时能力问题，不是调用方写错了。
 * 但回落事实必须能被读到（fallback_reason），否则又变成静默降级。
 */
struct BackendSelection {
    BackendKind effective = BackendKind::Serial;
    bool fell_back = false;
    const char* fallback_reason = "";
};

inline BackendSelection select_backend(BackendKind want) {
    const BackendCaps caps = backend_caps(want);
    if (caps.available) return BackendSelection{want, false, ""};
    return BackendSelection{BackendKind::Serial, true, caps.reason};
}

// ── GPU 预留接口 ────────────────────────────────────────────────────────────
//
// 形状刻意与将来 CUDA / Direct3D Compute / Vulkan 的实际调用一致：
// 枚举设备 → 分配缓冲 → 启动 kernel。现在全部返回失败。
// 这样将来接入时，**调用方的代码一行不用改**，只换实现。

struct GpuDevice {
    int index = -1;
    const char* name = "";
    std::size_t memory_bytes = 0;
};

/** 枚举 GPU 设备。返回枚举到的数量；0 表示没有可用设备。 */
inline int gpu_enumerate(GpuDevice* out, int capacity) {
    (void)out;
    (void)capacity;
    return 0;  // 预留：未实现
}

/**
 * 启动一个 kernel。
 *
 * @param kernel  设备端 kernel 的句柄（宿主侧用不透明指针占位）
 * @param args    参数块（将来是设备内存的描述符）
 * @param count   并行元素数
 * @return 是否成功提交。GPU 后端未实现时恒为 false。
 */
inline bool gpu_launch(void* kernel, void* args, std::size_t count) {
    (void)kernel;
    (void)args;
    (void)count;
    return false;  // 预留：未实现
}

/** GPU 侧的最后一次错误；未实现时给出明确原因。 */
inline const char* gpu_last_error() { return "GPU 后端未实现"; }

}  // namespace compute
}  // namespace mf
