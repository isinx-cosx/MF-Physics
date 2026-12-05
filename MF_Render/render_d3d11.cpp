// render_d3d11.cpp — D3D11 渲染器实现（S0：设备 + 交换链 + 清屏）。
//
// S0 只做"能把一帧画出来"这一件事，故意不含任何几何与着色器：
// 先确认在这台机器（以及受限环境）上 D3D11 设备与交换链确实能建起来，
// 再往上长实例化管线。否则出了问题分不清是 GPU 不可用还是渲染代码写错。

#include "render_api.h"

#include <d3d11.h>
#include <dxgi1_2.h>
#include <windows.h>

#include <cstdio>
#include <cstring>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

namespace {

ID3D11Device* g_device = nullptr;
ID3D11DeviceContext* g_ctx = nullptr;
IDXGISwapChain1* g_swap = nullptr;
ID3D11RenderTargetView* g_rtv = nullptr;

int g_width = 0;
int g_height = 0;
bool g_warp = false;

char g_error[512] = {0};
char g_backend[128] = "uninitialized";

void set_error(const char* what, HRESULT hr) {
    std::snprintf(g_error, sizeof(g_error), "%s (HRESULT 0x%08lX)", what,
                  static_cast<unsigned long>(hr));
}

void release_targets() {
    if (g_rtv) {
        g_rtv->Release();
        g_rtv = nullptr;
    }
}

void release_all() {
    release_targets();
    if (g_swap) {
        g_swap->Release();
        g_swap = nullptr;
    }
    if (g_ctx) {
        g_ctx->Release();
        g_ctx = nullptr;
    }
    if (g_device) {
        g_device->Release();
        g_device = nullptr;
    }
}

/** 从交换链的 back buffer 重建 RTV。 */
HRESULT create_rtv() {
    ID3D11Texture2D* back = nullptr;
    HRESULT hr = g_swap->GetBuffer(0, __uuidof(ID3D11Texture2D),
                                   reinterpret_cast<void**>(&back));
    if (FAILED(hr)) return hr;

    hr = g_device->CreateRenderTargetView(back, nullptr, &g_rtv);
    back->Release();
    return hr;
}

}  // namespace

extern "C" {

int mr_init(void* hwnd, int width, int height) {
    release_all();
    g_error[0] = '\0';

    if (!hwnd || width <= 0 || height <= 0) {
        std::snprintf(g_error, sizeof(g_error), "mr_init: 窗口句柄或尺寸无效");
        return 1;
    }

    const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;

    // 先硬件，失败退 WARP（软件光栅）。受限/无显卡环境靠这一步不白屏。
    D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                  D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_11_0;

    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                                   levels, 3, D3D11_SDK_VERSION, &g_device, &got, &g_ctx);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels, 3,
                               D3D11_SDK_VERSION, &g_device, &got, &g_ctx);
        g_warp = true;
        if (FAILED(hr)) {
            set_error("D3D11CreateDevice 失败（硬件与 WARP 均不可用）", hr);
            release_all();
            return 2;
        }
    }

    IDXGIDevice* dxgi_device = nullptr;
    hr = g_device->QueryInterface(__uuidof(IDXGIDevice),
                                  reinterpret_cast<void**>(&dxgi_device));
    if (FAILED(hr)) {
        set_error("QueryInterface(IDXGIDevice) 失败", hr);
        release_all();
        return 3;
    }

    IDXGIAdapter* adapter = nullptr;
    hr = dxgi_device->GetAdapter(&adapter);
    dxgi_device->Release();
    if (FAILED(hr)) {
        set_error("GetAdapter 失败", hr);
        release_all();
        return 4;
    }

    IDXGIFactory2* factory = nullptr;
    hr = adapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&factory));
    adapter->Release();
    if (FAILED(hr)) {
        set_error("GetParent(IDXGIFactory2) 失败", hr);
        release_all();
        return 5;
    }

    DXGI_SWAP_CHAIN_DESC1 sd = {};
    sd.Width = static_cast<UINT>(width);
    sd.Height = static_cast<UINT>(height);
    sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

    hr = factory->CreateSwapChainForHwnd(g_device, static_cast<HWND>(hwnd), &sd, nullptr,
                                         nullptr, &g_swap);
    factory->Release();
    if (FAILED(hr)) {
        set_error("CreateSwapChainForHwnd 失败", hr);
        release_all();
        return 6;
    }

    hr = create_rtv();
    if (FAILED(hr)) {
        set_error("CreateRenderTargetView 失败", hr);
        release_all();
        return 7;
    }

    g_width = width;
    g_height = height;
    std::snprintf(g_backend, sizeof(g_backend), "D3D11 (%s)",
                  g_warp ? "WARP" : "hardware");
    return 0;
}

int mr_resize(int width, int height) {
    if (!g_swap || width <= 0 || height <= 0) {
        std::snprintf(g_error, sizeof(g_error), "mr_resize: 渲染器未初始化或尺寸无效");
        return 1;
    }
    if (width == g_width && height == g_height) return 0;

    release_targets();

    HRESULT hr = g_swap->ResizeBuffers(0, static_cast<UINT>(width),
                                       static_cast<UINT>(height), DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(hr)) {
        set_error("ResizeBuffers 失败", hr);
        return 2;
    }

    hr = create_rtv();
    if (FAILED(hr)) {
        set_error("重建 RTV 失败", hr);
        return 3;
    }

    g_width = width;
    g_height = height;
    return 0;
}

int mr_render_frame(const MrFrameDesc* desc) {
    if (!g_swap || !g_ctx || !g_rtv) {
        std::snprintf(g_error, sizeof(g_error), "mr_render_frame: 渲染器未初始化");
        return 1;
    }

    // S0 还没有几何：只清屏。desc 里已经有实例数据的话也不画，
    // 避免"看起来画了其实是错的"。
    (void)desc;

    const float clear[4] = {0.09f, 0.11f, 0.14f, 1.0f};
    g_ctx->ClearRenderTargetView(g_rtv, clear);
    g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);

    HRESULT hr = g_swap->Present(1, 0);
    if (FAILED(hr)) {
        set_error("Present 失败", hr);
        return 2;
    }
    return 0;
}

void mr_shutdown(void) { release_all(); }

const char* mr_last_error(void) { return g_error; }

const char* mr_backend_name(void) { return g_backend; }

}  // extern "C"
