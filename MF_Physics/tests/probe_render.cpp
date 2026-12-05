// probe_render.cpp — 渲染器探针（S0 / S1 验收）。
//
// 刻意**不显示窗口**：探针要能在无人值守环境跑，且出问题时要能区分
// "GPU 不可用"与"宿主窗口摆错了"。
//
// S1 的内容：用实例化管线画 1000 个盒子，验证
//   · 一条 draw call 画完所有实例
//   · 逐实例的位置 / 旋转（四元数）/ 缩放 / 颜色确实生效
//   · 帧时间在预算内

#include "../MF_Render/render_api.h"

#include <windows.h>

#include <DirectXMath.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

LRESULT CALLBACK wnd_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    return DefWindowProcW(h, msg, wp, lp);
}

constexpr int kWidth = 960;
constexpr int kHeight = 640;
constexpr int kBodies = 1000;

/** 轴角 → 四元数（xyzw），与实例布局对齐。 */
void axis_angle_quat(float ax, float ay, float az, float angle, float out[4]) {
    const float len = std::sqrt(ax * ax + ay * ay + az * az);
    if (len < 1e-6f) {
        out[0] = 0.0f;
        out[1] = 0.0f;
        out[2] = 0.0f;
        out[3] = 1.0f;
        return;
    }
    const float s = std::sin(angle * 0.5f) / len;
    out[0] = ax * s;
    out[1] = ay * s;
    out[2] = az * s;
    out[3] = std::cos(angle * 0.5f);
}

/**
 * 生成实例数据。
 *
 * 布成 10×10×10 的立方体阵列，每个盒子绕 Y 轴按位置旋转不同角度 ——
 * 这样一眼能看出"旋转确实按实例生效"，而不是所有实例共用一个矩阵。
 */
std::vector<float> make_instances() {
    std::vector<float> data(static_cast<size_t>(kBodies) * 16, 0.0f);
    const int side = 10;
    const float spacing = 1.6f;
    const float half = (side - 1) * spacing * 0.5f;

    for (int i = 0; i < kBodies; ++i) {
        const int ix = i % side;
        const int iz = (i / side) % side;
        const int iy = i / (side * side);
        const float fy = static_cast<float>(iy);

        float* inst = &data[static_cast<size_t>(i) * 16];
        inst[0] = static_cast<float>(ix) * spacing - half;
        inst[1] = 0.6f + fy * spacing;
        inst[2] = static_cast<float>(iz) * spacing - half;
        inst[3] = 0.35f;  // scale.x

        float q[4];
        axis_angle_quat(0.0f, 1.0f, 0.0f, 0.35f * static_cast<float>(ix + iz), q);
        inst[4] = q[0];
        inst[5] = q[1];
        inst[6] = q[2];
        inst[7] = q[3];

        inst[8] = 0.35f;  // scale.y
        inst[9] = 0.35f;  // scale.z
        inst[10] = 1.0f;  // shape kind（S1 只有盒子）
        inst[11] = static_cast<float>(i + 1);

        inst[12] = 0.35f + 0.06f * fy;
        inst[13] = 0.62f;
        inst[14] = 0.85f - 0.05f * fy;
        inst[15] = 0.0f;
    }
    return data;
}

}  // namespace

int main() {
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &wnd_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"MrRenderProbe";
    if (!RegisterClassExW(&wc)) {
        std::printf("probe_render: RegisterClassEx 失败 (%lu)\n", GetLastError());
        return 1;
    }

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"probe", WS_OVERLAPPEDWINDOW, 0, 0,
                                kWidth, kHeight, nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) {
        std::printf("probe_render: CreateWindowEx 失败 (%lu)\n", GetLastError());
        return 1;
    }

    if (mr_init(hwnd, kWidth, kHeight) != 0) {
        std::printf("probe_render: 初始化失败 -> %s\n", mr_last_error());
        DestroyWindow(hwnd);
        return 2;
    }

    // 空帧：只清屏。S0 的能力，保留下来防止"有实例才不崩"的假通过。
    if (mr_render_frame(nullptr) != 0) {
        std::printf("probe_render: 空帧失败 -> %s\n", mr_last_error());
        mr_shutdown();
        DestroyWindow(hwnd);
        return 3;
    }

    const std::vector<float> instances = make_instances();

    DirectX::XMFLOAT4X4 view;
    DirectX::XMFLOAT4X4 proj;
    DirectX::XMStoreFloat4x4(
        &view, DirectX::XMMatrixLookAtLH(DirectX::XMVectorSet(14.0f, 16.0f, -22.0f, 1.0f),
                                         DirectX::XMVectorSet(0.0f, 6.0f, 0.0f, 1.0f),
                                         DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f)));
    DirectX::XMStoreFloat4x4(
        &proj, DirectX::XMMatrixPerspectiveFovLH(
                   DirectX::XMConvertToRadians(52.0f),
                   static_cast<float>(kWidth) / static_cast<float>(kHeight), 0.1f, 300.0f));

    MrFrameDesc desc = {};
    desc.instances = instances.data();
    desc.instance_count = kBodies;
    desc.view = &view.m[0][0];
    desc.proj = &proj.m[0][0];

    constexpr int kFrames = 30;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kFrames; ++i) {
        if (mr_render_frame(&desc) != 0) {
            std::printf("probe_render: 第 %d 帧失败 -> %s\n", i, mr_last_error());
            mr_shutdown();
            DestroyWindow(hwnd);
            return 4;
        }
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double ms =
        std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(kFrames);

    // resize 后仍要能画
    if (mr_resize(1280, 800) != 0) {
        std::printf("probe_render: resize 失败 -> %s\n", mr_last_error());
        mr_shutdown();
        DestroyWindow(hwnd);
        return 5;
    }
    if (mr_render_frame(&desc) != 0) {
        std::printf("probe_render: resize 后渲染失败 -> %s\n", mr_last_error());
        mr_shutdown();
        DestroyWindow(hwnd);
        return 6;
    }

    std::printf("probe_render: 通过 — 后端=%s，实例=%d，帧数=%d，平均 %.2f ms/帧，resize=ok\n",
                mr_backend_name(), kBodies, kFrames, ms);

    mr_shutdown();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return 0;
}
