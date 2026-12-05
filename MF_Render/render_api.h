// render_api.h — 渲染器的唯一入口（C ABI）。
//
// 为什么是 C ABI：宿主（Rust）与引擎（C++）都只认 C ABI，这层不引入任何
// C++ 类型，换实现（D3D11 → D3D12，或 bgfx）时调用方不用改。
//
// 约定与引擎一致：返回 0 = 成功；失败时用 mr_last_error() 取可读原因。
// **绝不静默失败** —— 白屏是最难定位的失败方式。

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/**
 * 一帧的描述。
 *
 * instances 指向**宿主分配、引擎填充**的实例缓冲：渲染器只读，不拷贝。
 * 这是整个方案的关键 —— 引擎与渲染之间只有一块内存，没有序列化。
 *
 * 每实例 16 个 float（64 字节）：
 *   [ 0.. 2] position  xyz
 *   [ 3.. 6] rotation  quaternion xyzw
 *   [ 7.. 9] scale
 *   [10]     shape kind
 *   [11]     body id
 *   [12..14] color rgb
 *   [15]     flags
 */
typedef struct MrFrameDesc {
    const float* instances;
    int instance_count;
    const float* view;  /* 16 float，列主序 */
    const float* proj;  /* 16 float，列主序 */
} MrFrameDesc;

/** 绑定窗口并初始化 GPU。width/height 是客户区像素尺寸。 */
int mr_init(void* hwnd, int width, int height);

/** 窗口尺寸变化。 */
int mr_resize(int width, int height);

/** 渲染一帧并 present。desc 可为 nullptr（只清屏）。 */
int mr_render_frame(const MrFrameDesc* desc);

/** 释放全部 GPU 资源。可重复调用。 */
void mr_shutdown(void);

/** 最后一次失败的可读原因；成功时为上一次的错误或空串。 */
const char* mr_last_error(void);

/** 实际生效的后端，例如 "D3D11 (hardware)" / "D3D11 (WARP)"。 */
const char* mr_backend_name(void);

#ifdef __cplusplus
}
#endif
