// probe_render.cpp — 渲染器的无头探针（S0 验收）。
//
// 它做三件事：
//   1. 建一个**不显示**的窗口（不在屏幕上弹窗，可自动化跑）
//   2. 初始化 D3D11、画几帧、resize 一次
//   3. 报告实际生效的后端（硬件 / WARP）
//
// 为什么先做探针而不是直接接宿主：渲染器出问题时要能区分
// "GPU 不可用"和"宿主窗口摆错了"。这一层只验渲染器本身。

#include "../MF_Render/render_api.h"

#include <windows.h>

#include <cstdio>

namespace {

LRESULT CALLBACK wnd_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    return DefWindowProcW(h, msg, wp, lp);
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

    // 刻意不调用 ShowWindow：探针应在无人在场时也能跑
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"probe", WS_OVERLAPPEDWINDOW, 0, 0,
                                640, 480, nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) {
        std::printf("probe_render: CreateWindowEx 失败 (%lu)\n", GetLastError());
        return 1;
    }

    if (mr_init(hwnd, 640, 480) != 0) {
        std::printf("probe_render: 初始化失败 -> %s\n", mr_last_error());
        DestroyWindow(hwnd);
        return 2;
    }

    // 空帧（desc = nullptr）：只清屏，验交换链通路
    int frames = 0;
    for (int i = 0; i < 3; ++i) {
        if (mr_render_frame(nullptr) != 0) {
            std::printf("probe_render: 第 %d 帧失败 -> %s\n", i, mr_last_error());
            mr_shutdown();
            DestroyWindow(hwnd);
            return 3;
        }
        ++frames;
    }

    // resize 两次：一次变大、一次回到原尺寸（回到原尺寸应直接返回 0）
    if (mr_resize(800, 600) != 0) {
        std::printf("probe_render: resize 失败 -> %s\n", mr_last_error());
        mr_shutdown();
        DestroyWindow(hwnd);
        return 4;
    }
    if (mr_render_frame(nullptr) != 0) {
        std::printf("probe_render: resize 后渲染失败 -> %s\n", mr_last_error());
        mr_shutdown();
        DestroyWindow(hwnd);
        return 5;
    }
    if (mr_resize(800, 600) != 0) {
        std::printf("probe_render: 同尺寸 resize 应为 no-op -> %s\n", mr_last_error());
        mr_shutdown();
        DestroyWindow(hwnd);
        return 6;
    }

    std::printf("probe_render: 通过 — 后端=%s，帧数=%d，resize=ok\n", mr_backend_name(),
                frames);

    mr_shutdown();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return 0;
}
