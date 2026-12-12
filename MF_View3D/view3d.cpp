// view3d.cpp — 三维视口的独立原生窗口（C++ + Dear ImGui + D3D11）。
//
// 为什么用 ImGui 而不是 Win32 手写控件或 Qt：
//   · 纯源码，vendored 进 third_party，不需要包管理器/CMake（本环境两者都会卡死）；
//   · 自带 D3D11 后端，侧边栏与 3D 场景可以共用一个设备、一个交换链 ——
//     不再有子窗口、airspace、DPI 换算这些问题；
//   · 跨平台路径清楚：换掉 imgui_impl_win32 一个文件即可。
//
// 本文件当前只做"窗口 + 侧边栏 + 清屏"，3D 场景在后续接入。

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

#include <d3d11.h>
#include <windows.h>

#include <cstdio>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

// ── D3D11 全局 ──────────────────────────────────────────────────────────────
static ID3D11Device* g_device = nullptr;
static ID3D11DeviceContext* g_context = nullptr;
static IDXGISwapChain* g_swap = nullptr;
static ID3D11RenderTargetView* g_rtv = nullptr;
static bool g_running = true;

// ImGui 的 Win32 后端需要这个声明（官方示例的做法）
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return 1;
    switch (msg) {
        case WM_SIZE:
            return 0;
        case WM_DESTROY:
            g_running = false;
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static bool create_device(HWND hwnd, int w, int h) {
    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = static_cast<UINT>(w);
    sd.BufferDesc.Height = static_cast<UINT>(h);
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL got;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &sd,
        &g_swap, &g_device, &got, &g_context);
    if (FAILED(hr)) return false;

    ID3D11Texture2D* back = nullptr;
    g_swap->GetBuffer(0, IID_PPV_ARGS(&back));
    g_device->CreateRenderTargetView(back, nullptr, &g_rtv);
    back->Release();
    return true;
}

int main() {
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"MFView3D";
    RegisterClassExW(&wc);

    const int kW = 1120;
    const int kH = 780;
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"MF-Physics — 三维运动",
                                WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, kW, kH,
                                nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) {
        std::printf("CreateWindowExW 失败\n");
        return 1;
    }

    if (!create_device(hwnd, kW, kH)) {
        std::printf("D3D11 设备创建失败\n");
        DestroyWindow(hwnd);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 2;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();

    // ImGui 内置字体（ProggyClean）**没有中文字形**，中文会全部渲染成 '?'。
    // 必须加载一个含 CJK 的系统字体，并给出中文字形范围。
    {
        ImGuiIO& io = ImGui::GetIO();
        const char* kFonts[] = {
            "C:\\Windows\\Fonts\\msyh.ttc",    // 微软雅黑（Win7+）
            "C:\\Windows\\Fonts\\msyhl.ttc",
            "C:\\Windows\\Fonts\\simhei.ttf",  // 黑体
            "C:\\Windows\\Fonts\\simsun.ttc",  // 宋体
        };
        for (const char* path : kFonts) {
            if (io.Fonts->AddFontFromFileTTF(path, 18.0f, nullptr,
                                             io.Fonts->GetGlyphRangesChineseFull()) != nullptr) {
                std::printf("view3d: 字体已加载 %s\n", path);
                break;
            }
        }
        // 全都失败时仍是默认字体（中文会显示为 ?），至少不会崩
    }
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_device, g_context);

    std::printf("view3d: 已启动（%dx%d）\n", kW, kH);
    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    int bodies = 0;
    MSG msg = {};
    while (g_running) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) g_running = false;
        }
        if (!g_running) break;

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        // 左侧栏
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(170, static_cast<float>(kH)));
        ImGui::Begin("##side", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);
        ImGui::TextUnformatted("三维运动");
        ImGui::Separator();
        if (ImGui::Button("重置场景", ImVec2(-1, 0))) bodies = 2;
        if (ImGui::Button("加球", ImVec2(-1, 0))) ++bodies;
        if (ImGui::Button("加棱柱", ImVec2(-1, 0))) ++bodies;
        if (ImGui::Button("播放 / 暂停", ImVec2(-1, 0))) {}
        if (ImGui::Button("单步", ImVec2(-1, 0))) {}
        ImGui::Separator();
        ImGui::Text("%d 个物体", bodies);
        ImGui::End();

        // 视口占位（后续由 mf_render 的实例化管线接管）
        const float clear[4] = {0.09f, 0.11f, 0.14f, 1.0f};
        g_context->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_context->ClearRenderTargetView(g_rtv, clear);

        ImGui::Render();
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_swap->Present(1, 0);
    }

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    if (g_rtv) g_rtv->Release();
    if (g_swap) g_swap->Release();
    if (g_context) g_context->Release();
    if (g_device) g_device->Release();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return 0;
}
