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
#include <DirectXMath.h>
#include <d3dcompiler.h>  // D3DCompile
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

// ── 场景渲染资源（与 ImGui 共用同一个 device / swapchain）───────────────────
static ID3D11VertexShader* g_vs = nullptr;
static ID3D11PixelShader* g_ps = nullptr;
static ID3D11InputLayout* g_layout = nullptr;
static ID3D11Buffer* g_vb_cube = nullptr;
static ID3D11Buffer* g_ib_cube = nullptr;
static ID3D11Buffer* g_vb_inst = nullptr;
static UINT g_inst_cap = 0;
static ID3D11Buffer* g_cb = nullptr;
static ID3D11Texture2D* g_depth_tex = nullptr;
static ID3D11DepthStencilView* g_dsv = nullptr;

struct Camera {
    float target[3] = {0.0f, 6.0f, 0.0f};
    float distance = 34.0f;
    float yaw = 0.6f;
    float pitch = 0.45f;
    float fov = 0.9076f;
};
static Camera g_cam;

struct FrameCB {
    float view[16];
    float proj[16];
};

// 着色器与 MF_Render 的完全一致（含 row_major：HLSL 常量缓冲默认列主序，
// 不声明就会喂进一个转置矩阵，顶点全被裁掉、画面只剩清屏色）。
static const char* kSceneShader = R"HLSL(
cbuffer FrameCB : register(b0)
{
    row_major float4x4 g_view;
    row_major float4x4 g_proj;
};

struct VSIn
{
    float3 pos    : POSITION;
    float3 nrm    : NORMAL;
    float4 ipos   : I_POSSCALE;
    float4 iquat  : I_QUAT;
    float4 iscale : I_SCALEKIND;
    float4 icolor : I_COLOR;
};

struct VSOut
{
    float4 pos : SV_POSITION;
    float3 col : COLOR;
};

float3 quat_rotate(float4 q, float3 v)
{
    float3 u = q.xyz;
    float w = q.w;
    float3 t = 2.0 * cross(u, v);
    return v + w * t + cross(u, t);
}

VSOut VSMain(VSIn i)
{
    VSOut o;
    float3 scale = float3(i.ipos.w, i.iscale.x, i.iscale.y);
    float3 world = i.ipos.xyz + quat_rotate(i.iquat, i.pos * scale);
    float3 n = normalize(quat_rotate(i.iquat, i.nrm));
    float4 vp = mul(float4(world, 1.0), g_view);
    o.pos = mul(vp, g_proj);
    float3 L = normalize(float3(0.45, 0.85, 0.35));
    o.col = i.icolor.rgb * (max(dot(n, L), 0.0) * 0.7 + 0.3);
    return o;
}

float4 PSMain(VSOut i) : SV_TARGET
{
    return float4(i.col, 1.0);
}
)HLSL";

// ── D3D11 全局 ──────────────────────────────────────────────────────────────
static ID3D11Device* g_device = nullptr;
static ID3D11DeviceContext* g_context = nullptr;
static IDXGISwapChain* g_swap = nullptr;
static ID3D11RenderTargetView* g_rtv = nullptr;
static bool g_running = true;
// 当前客户区像素尺寸。WM_SIZE 时更新，渲染每帧读它 ——
// 用启动时的常量会让画面永远停在初始大小。
static int g_client_w = 0;
static int g_client_h = 0;

// ImGui 的 Win32 后端需要这个声明（官方示例的做法）
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

static bool create_device(HWND hwnd, int w, int h);

/// 按客户区实际像素尺寸重建交换链缓冲与 RT/深度。
///
/// 为什么必须做：高 DPI 下窗口的**逻辑尺寸**与**像素尺寸**不同（125% 时差 1.25 倍）。
/// 交换链按逻辑尺寸建、窗口按像素显示，画面就会被拉伸变糊；
/// 而且用户拖大窗口时更要重建，否则内容永远停在初始尺寸。
static void resize_targets(int w, int h) {
    if (!g_swap || w <= 0 || h <= 0) return;
    g_client_w = w;
    g_client_h = h;
    g_context->OMSetRenderTargets(0, nullptr, nullptr);
    if (g_rtv) {
        g_rtv->Release();
        g_rtv = nullptr;
    }
    if (g_dsv) {
        g_dsv->Release();
        g_dsv = nullptr;
    }
    if (g_depth_tex) {
        g_depth_tex->Release();
        g_depth_tex = nullptr;
    }
    if (FAILED(g_swap->ResizeBuffers(0, static_cast<UINT>(w), static_cast<UINT>(h),
                                     DXGI_FORMAT_UNKNOWN, 0))) {
        return;
    }
    ID3D11Texture2D* back = nullptr;
    if (SUCCEEDED(g_swap->GetBuffer(0, IID_PPV_ARGS(&back)))) {
        g_device->CreateRenderTargetView(back, nullptr, &g_rtv);
        back->Release();
    }
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = static_cast<UINT>(w);
    td.Height = static_cast<UINT>(h);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    g_device->CreateTexture2D(&td, nullptr, &g_depth_tex);
    g_device->CreateDepthStencilView(g_depth_tex, nullptr, &g_dsv);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return 1;
    switch (msg) {
        case WM_SIZE:
            // 拖大/拖小窗口时重建缓冲，否则画面会被拉伸（高 DPI 下尤其明显）
            resize_targets(LOWORD(lp), HIWORD(lp));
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

// ── 场景渲染：初始化 ────────────────────────────────────────────────────────
static bool scene_init(int w, int h) {
    ID3DBlob* vsb = nullptr;
    ID3DBlob* psb = nullptr;
    const UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;

    if (FAILED(D3DCompile(kSceneShader, strlen(kSceneShader), "scene.hlsl", nullptr, nullptr,
                          "VSMain", "vs_5_0", flags, 0, &vsb, nullptr))) {
        std::printf("view3d: VS 编译失败\n");
        return false;
    }
    if (FAILED(D3DCompile(kSceneShader, strlen(kSceneShader), "scene.hlsl", nullptr, nullptr,
                          "PSMain", "ps_5_0", flags, 0, &psb, nullptr))) {
        std::printf("view3d: PS 编译失败\n");
        vsb->Release();
        return false;
    }
    g_device->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &g_vs);
    g_device->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &g_ps);

    D3D11_INPUT_ELEMENT_DESC elems[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"I_POSSCALE", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"I_QUAT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"I_SCALEKIND", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"I_COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48, D3D11_INPUT_PER_INSTANCE_DATA, 1},
    };
    g_device->CreateInputLayout(elems, 6, vsb->GetBufferPointer(), vsb->GetBufferSize(),
                                &g_layout);
    vsb->Release();
    psb->Release();

    // 单位立方体（24 顶点带面法线，36 索引）
    struct V { float p[3]; float n[3]; };
    const V verts[24] = {
        {{0.5f,-0.5f,-0.5f},{1,0,0}},{{0.5f,0.5f,-0.5f},{1,0,0}},{{0.5f,0.5f,0.5f},{1,0,0}},{{0.5f,-0.5f,0.5f},{1,0,0}},
        {{-0.5f,-0.5f,0.5f},{-1,0,0}},{{-0.5f,0.5f,0.5f},{-1,0,0}},{{-0.5f,0.5f,-0.5f},{-1,0,0}},{{-0.5f,-0.5f,-0.5f},{-1,0,0}},
        {{-0.5f,0.5f,-0.5f},{0,1,0}},{{-0.5f,0.5f,0.5f},{0,1,0}},{{0.5f,0.5f,0.5f},{0,1,0}},{{0.5f,0.5f,-0.5f},{0,1,0}},
        {{-0.5f,-0.5f,0.5f},{0,-1,0}},{{-0.5f,-0.5f,-0.5f},{0,-1,0}},{{0.5f,-0.5f,-0.5f},{0,-1,0}},{{0.5f,-0.5f,0.5f},{0,-1,0}},
        {{-0.5f,-0.5f,0.5f},{0,0,1}},{{0.5f,-0.5f,0.5f},{0,0,1}},{{0.5f,0.5f,0.5f},{0,0,1}},{{-0.5f,0.5f,0.5f},{0,0,1}},
        {{0.5f,-0.5f,-0.5f},{0,0,-1}},{{-0.5f,-0.5f,-0.5f},{0,0,-1}},{{-0.5f,0.5f,-0.5f},{0,0,-1}},{{0.5f,0.5f,-0.5f},{0,0,-1}},
    };
    unsigned int idx[36];
    for (int f2 = 0; f2 < 6; ++f2) {
        const unsigned int b = static_cast<unsigned int>(f2 * 4);
        unsigned int* p = &idx[f2 * 6];
        p[0]=b+0; p[1]=b+1; p[2]=b+2; p[3]=b+0; p[4]=b+2; p[5]=b+3;
    }

    D3D11_BUFFER_DESC bd = {};
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.ByteWidth = sizeof(verts);
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sd = {};
    sd.pSysMem = verts;
    g_device->CreateBuffer(&bd, &sd, &g_vb_cube);

    bd.ByteWidth = sizeof(idx);
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    sd.pSysMem = idx;
    g_device->CreateBuffer(&bd, &sd, &g_ib_cube);

    D3D11_BUFFER_DESC cbd = {};
    cbd.ByteWidth = sizeof(FrameCB);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    g_device->CreateBuffer(&cbd, nullptr, &g_cb);

    // 深度缓冲
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = static_cast<UINT>(w);
    td.Height = static_cast<UINT>(h);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    g_device->CreateTexture2D(&td, nullptr, &g_depth_tex);
    g_device->CreateDepthStencilView(g_depth_tex, nullptr, &g_dsv);
    return true;
}

/// 按容量扩容实例缓冲（2 的幂，避免每帧重建）。
static bool ensure_inst(UINT need) {
    if (need <= g_inst_cap && g_vb_inst) return true;
    UINT cap = 64;
    while (cap < need) cap *= 2;
    if (g_vb_inst) { g_vb_inst->Release(); g_vb_inst = nullptr; }
    D3D11_BUFFER_DESC bd = {};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.ByteWidth = cap * 16 * sizeof(float);
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(g_device->CreateBuffer(&bd, nullptr, &g_vb_inst))) return false;
    g_inst_cap = cap;
    return true;
}

// ── 引擎 FFI ────────────────────────────────────────────────────────────────
// 直接调 mf_physics.dll 的两个入口：physics_call（JSON 动作）
// 与 world3d_fill_instances（实例缓冲直通）。
typedef int (*fn_call_t)(const char*, const char*, char*, int);
typedef int (*fn_fill_t)(float*, int);

static HMODULE g_engine = nullptr;
static fn_call_t g_physics_call = nullptr;
static fn_fill_t g_fill = nullptr;

static bool engine_load() {
    // 先找 exe 同目录（构建脚本会拷一份），再找仓库里的引擎产物目录。
    const wchar_t* kPaths[] = {
        L"mf_physics.dll",
        L"..\\..\\MF_Physics\\build\\bin\\mf_physics.dll",
    };
    for (const wchar_t* p : kPaths) {
        g_engine = LoadLibraryW(p);
        if (g_engine) break;
    }
    if (!g_engine) {
        std::printf("view3d: 找不到 mf_physics.dll\n");
        return false;
    }
    g_physics_call = reinterpret_cast<fn_call_t>(GetProcAddress(g_engine, "physics_call"));
    g_fill = reinterpret_cast<fn_fill_t>(GetProcAddress(g_engine, "world3d_fill_instances"));
    if (!g_physics_call || !g_fill) {
        std::printf("view3d: 引擎缺少 physics_call / world3d_fill_instances\n");
        return false;
    }
    return true;
}

/// 调一个 JSON 动作，返回原始信封字符串（失败时返回空串）。
static std::string call(const char* name, const char* args) {
    if (!g_physics_call) return {};
    char buf[8192] = {0};
    const int n = g_physics_call(name, args, buf, sizeof(buf));
    if (n <= 0) return {};
    return std::string(buf, static_cast<size_t>(n < static_cast<int>(sizeof(buf)) ? n
                                                                                   : sizeof(buf) - 1));
}

// ── 三维版题目模型：斜面 → 竖直圆形内轨 → 小球 ─────────────────────────────
// 几何与二维版同一套参数（r=1, θ=30°, h=2.5=5r/2 临界）：
//   · 圆形内轨：圆心 (0, cy, 0)，半径 R = r + 球半径 → 球心轨迹半径 = r
//   · 斜面：倾角 θ 的静态长方体（绕 z 轴转 −θ），顶面与球心轨迹圆在切点相切
//   · 小球从斜面上高 h 处静止释放（h 从轨道最低点量起）
static void build_problem_scene() {
    const double th = 30.0 * 3.14159265358979 / 180.0;
    const double r = 1.0;      // 圆轨道半径（球心轨迹）
    const double h = 2.5;      // 释放高度（从轨道最低点量起），临界 5r/2
    const double Rb = 0.05;    // 球半径（很小，近似质点）
    const double yb = Rb + 0.05;   // 轨道最低点处球心高度（离地 5 cm）
    const double cy = yb + r;      // 圆心高度
    const double sx = std::sin(th);
    const double cx = std::cos(th);
    const double ptx = -r * sx;               // 切点（球心）x
    const double pty = yb + r * (1.0 - cx);   // 切点（球心）y
    const double s = (yb + h - pty) / sx;     // 释放点离切点的斜面距离
    const double qx = ptx - s * cx;
    const double qy = yb + h;

    char args[512];
    call("world3d_create", R"({"reset":true,"gravity_y":-9.81,"ground_enabled":true})");

    // 斜面（静态长方体）：顶面经过 F = P_c − Rb·n，n = (sinθ, cosθ) 为外法向
    const double fx = ptx - Rb * sx;
    const double fy = pty - Rb * cx;
    const double mid = 2.7;    // 斜面中点在面上的参数（从切点沿斜面向下为正）
    const double mfx = fx - mid * cx;
    const double mfy = fy + mid * sx;
    const double bx = mfx - sx * 0.1;   // 长方体中心 = 面心 − n·(厚度/2)
    const double by = mfy - cx * 0.1;
    std::snprintf(args, sizeof(args),
        R"({"x":%.4f,"y":%.4f,"z":0,"hx":3.0,"hy":0.1,"hz":1.0,"mass":1,"static":true,"friction":0,"restitution":0,"angle_z":%.6f})",
        bx, by, -th);
    call("world3d_add_box", args);

    // 圆形内轨（竖直平面 xy 内）：**开口弧段**（像过山车回环：入口 → 绕一圈 → 出口），不封闭。
    // 入口 = 斜面切点（角度 −(90+θ)），从入口起逆时针扫 350°，留 10° 缺口作出入口间隙。
    const double entryDeg = -(90.0 + 30.0);   // θ = 30° → −120°
    std::snprintf(args, sizeof(args),
        R"({"x":0,"y":%.4f,"z":0,"radius":%.4f,"arc_start_deg":%.1f,"arc_deg":350.0})",
        cy, r + Rb, entryDeg);
    call("world3d_add_track", args);

    // 小球：静止释放
    std::snprintf(args, sizeof(args),
        R"({"x":%.4f,"y":%.4f,"z":0,"radius":%.4f,"mass":1,"friction":0,"restitution":0})",
        qx, qy, Rb);
    call("world3d_add_sphere", args);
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
    // 高 DPI：先声明进程为 per-monitor aware。
    // 不声明的话 Windows 会把整个窗口位图拉伸，文字和线条都变糊 ——
    // 这跟"字体大小"是两件不同的事，光调字号解决不了。
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"MF-Physics — 三维运动",
                                WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, kW, kH,
                                nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) {
        std::printf("CreateWindowExW 失败\n");
        return 1;
    }

    // 窗口图标：exe 同目录的 icon.ico（与主程序同一张图，见 MF_Physics.Host.Rust/icons/icon.ico）
    {
        wchar_t exe_path[MAX_PATH] = {0};
        GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
        std::wstring dir(exe_path);
        const size_t cut = dir.find_last_of(L"\\/");
        if (cut != std::wstring::npos) dir.resize(cut + 1);
        const std::wstring icon_path = dir + L"icon.ico";
        HICON ico = static_cast<HICON>(
            LoadImageW(nullptr, icon_path.c_str(), IMAGE_ICON, 0, 0, LR_LOADFROMFILE));
        if (ico) {
            SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(ico));
            SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(ico));
        }
    }

    // 交换链按**客户区实际像素**建，而不是按逻辑尺寸 kW/kH。
    // 125% 缩放下两者差 1.25 倍，用逻辑尺寸建会导致画面被拉伸。
    RECT client = {};
    GetClientRect(hwnd, &client);
    const int px_w = client.right - client.left;
    const int px_h = client.bottom - client.top;

    if (!create_device(hwnd, px_w, px_h)) {
        std::printf("D3D11 设备创建失败\n");
        DestroyWindow(hwnd);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 2;
    }

    g_client_w = px_w;
    g_client_h = px_h;
    if (!scene_init(px_w, px_h)) { std::printf("view3d: 场景初始化失败\n"); }

    // DPI 缩放系数：字体与控件尺寸都要乘它
    const int dpi = GetDpiForWindow(hwnd);
    const float ui_scale = static_cast<float>(dpi > 0 ? dpi : 96) / 96.0f;
    const float side_w = 170.0f * ui_scale;  // 侧边栏宽度也随 DPI 放大
    const bool engine_ok = engine_load();
    std::printf("view3d: 引擎 %s\n", engine_ok ? "已加载" : "未加载（画面将是空的）");
    int body_count = 0;
    bool running = false;
    if (engine_ok) {
        call("world3d_ui", R"({"visible":true})");
        build_problem_scene();
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();

    // ImGui 内置字体（ProggyClean）**没有中文字形**，中文会全部渲染成 '?'。
    // 必须加载一个含 CJK 的系统字体，并给出中文字形范围。
    {
        ImGuiIO& io = ImGui::GetIO();
        // 字号按 DPI 缩放：125% 下还写死 18px 的话，界面会明显偏小、发虚
        const float font_size = 18.0f * ui_scale;
        const char* kFonts[] = {
            "C:\\Windows\\Fonts\\msyh.ttc",    // 微软雅黑（Win7+）
            "C:\\Windows\\Fonts\\msyhl.ttc",
            "C:\\Windows\\Fonts\\simhei.ttf",  // 黑体
            "C:\\Windows\\Fonts\\simsun.ttc",  // 宋体
        };
        for (const char* path : kFonts) {
            if (io.Fonts->AddFontFromFileTTF(path, font_size, nullptr,
                                             io.Fonts->GetGlyphRangesChineseFull()) != nullptr) {
                std::printf("view3d: 字体已加载 %s（%.0fpx）\n", path, font_size);
                break;
            }
        }
        // 全都失败时仍是默认字体（中文会显示为 ?），至少不会崩
    }
    // 控件内边距、行高等也按同一系数放大，否则高 DPI 下按钮会挤在一起
    ImGui::GetStyle().ScaleAllSizes(ui_scale);
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_device, g_context);

    std::printf("view3d: 已启动（%dx%d）\n", kW, kH);
    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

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
        ImGui::SetNextWindowSize(ImVec2(side_w, static_cast<float>(g_client_h)));
        ImGui::Begin("##side", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);
        ImGui::TextUnformatted("三维运动");
        ImGui::Separator();
        if (ImGui::Button("重置场景", ImVec2(-1, 0)) && engine_ok) {
            build_problem_scene();
        }
        if (ImGui::Button("加球", ImVec2(-1, 0)) && engine_ok) {
            // 位置按体数错开，避免全都叠在同一点
            const float dx = static_cast<float>((body_count * 37) % 11) * 0.3f - 1.5f;
            const float dz = static_cast<float>((body_count * 17) % 11) * 0.3f - 1.5f;
            const float dy = 3.5f + static_cast<float>(body_count % 3) * 0.6f;
            char args[256];
            std::snprintf(args, sizeof(args),
                          R"({"x":%.2f,"y":%.2f,"z":%.2f,"radius":0.45,"mass":1})", dx, dy, dz);
            call("world3d_add_sphere", args);
        }
        if (ImGui::Button("加棱柱", ImVec2(-1, 0)) && engine_ok) {
            const float dx = static_cast<float>((body_count * 23) % 7) * 0.5f - 1.5f;
            const float dz = static_cast<float>((body_count * 29) % 7) * 0.5f - 1.5f;
            const float dy = 3.0f + static_cast<float>(body_count % 4) * 0.8f;
            char args[256];
            std::snprintf(args, sizeof(args),
                          R"({"x":%.2f,"y":%.2f,"z":%.2f,"hx":0.4,"hy":0.4,"hz":0.4,"mass":1})",
                          dx, dy, dz);
            call("world3d_add_box", args);
        }
        if (ImGui::Button(running ? "暂停" : "播放", ImVec2(-1, 0))) running = !running;
        if (ImGui::Button("单步", ImVec2(-1, 0)) && engine_ok) {
            call("world3d_step", R"({"dt":0.008,"substeps":4})");
        }
        ImGui::Separator();
        ImGui::Text("%d 个物体", body_count);
        ImGui::Text("%.0f FPS", ImGui::GetIO().Framerate);
        if (!engine_ok) ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), "引擎未加载");
        ImGui::End();

        // ── 相机交互：鼠标在视口区域（侧边栏右侧）拖动 ──
        {
            const ImGuiIO& io = ImGui::GetIO();
            const bool over_view = io.MousePos.x > side_w;
            if (over_view) {
                if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                    g_cam.yaw += io.MouseDelta.x * 0.006f;
                    g_cam.pitch -= io.MouseDelta.y * 0.006f;
                    if (g_cam.pitch > 1.5f) g_cam.pitch = 1.5f;
                    if (g_cam.pitch < -1.5f) g_cam.pitch = -1.5f;
                }
                if (io.MouseWheel != 0.0f) {
                    g_cam.distance -= io.MouseWheel * 2.5f;
                    if (g_cam.distance < 4.0f) g_cam.distance = 4.0f;
                    if (g_cam.distance > 300.0f) g_cam.distance = 300.0f;
                }
            }

            // ── WASD 平移相机 ──
            //
            // 移动的是**环绕中心 target**，不是眼睛位置：
            // 这样"绕物体转"和"走过去看"互不干扰，距离保持不变。
            //
            // 速度按 distance 缩放 —— 拉远时一步要跨得更大，
            // 否则远距离下按半天还在原地。
            //
            // 只按水平面（yaw）分解方向，不跟 pitch 走：
            // 俯视时按 W 会往天上飞，那不是用户要的"前"。
            {
                const float dt = io.DeltaTime > 0.0f ? io.DeltaTime : 0.016f;
                const float speed = g_cam.distance * 0.9f * dt;
                // 眼睛在 target + d·(sin yaw, ·, cos yaw)，
                // 所以**视线方向**（眼睛指向 target）是 (−sin, −cos)。
                // 写成 (+sin, +cos) 会让 W 后退、S 前进 —— 正好相反。
                const float fx = -std::sin(g_cam.yaw);
                const float fz = -std::cos(g_cam.yaw);
                // 右向：yaw=0 时视线朝 −z，屏幕右方应是 +x
                const float rx = -fz;
                const float rz = fx;

                // 用**硬件按键状态**而不是 ImGui 的按键事件。
                //
                // 为什么：中文输入法激活时，字母键会被 IME 当作拼音输入吃掉，
                // ImGui 收不到 IsKeyDown 事件，WASD 就完全失灵 ——
                // 但物理按键状态始终可查，GetAsyncKeyState 一次不受影响。
                auto key = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };

                float mx = 0.0f;
                float mz = 0.0f;
                float my = 0.0f;
                if (key('W')) { mx += fx; mz += fz; }
                if (key('S')) { mx -= fx; mz -= fz; }
                if (key('D')) { mx += rx; mz += rz; }
                if (key('A')) { mx -= rx; mz -= rz; }
                if (key(VK_SPACE)) my += 1.0f;   // 上升
                if (key(VK_SHIFT)) my -= 1.0f;   // 下降
                if (key('E')) my += 1.0f;
                if (key('Q')) my -= 1.0f;

                g_cam.target[0] += mx * speed;
                g_cam.target[1] += my * speed;
                g_cam.target[2] += mz * speed;
                // 别让目标沉到地面以下太多
                if (g_cam.target[1] < -10.0f) g_cam.target[1] = -10.0f;
                if (g_cam.target[1] > 200.0f) g_cam.target[1] = 200.0f;
            }
        }

        // ── 清屏（整个渲染目标；ImGui 随后会在左侧覆盖侧边栏）──
        const float clear[4] = {0.09f, 0.11f, 0.14f, 1.0f};
        g_context->OMSetRenderTargets(1, &g_rtv, g_dsv);
        g_context->ClearRenderTargetView(g_rtv, clear);
        g_context->ClearDepthStencilView(g_dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);

        // ── 3D 场景：画在侧边栏右侧 ──
        {
            using namespace DirectX;
            FrameCB cb = {};
            const XMVECTOR target =
                XMVectorSet(g_cam.target[0], g_cam.target[1], g_cam.target[2], 1.0f);
            const float cp = std::cos(g_cam.pitch);
            const float sp = std::sin(g_cam.pitch);
            const XMVECTOR eye =
                XMVectorSet(g_cam.target[0] + g_cam.distance * cp * std::sin(g_cam.yaw),
                            g_cam.target[1] + g_cam.distance * sp,
                            g_cam.target[2] + g_cam.distance * cp * std::cos(g_cam.yaw), 1.0f);
            XMFLOAT4X4 v;
            XMFLOAT4X4 p;
            XMStoreFloat4x4(&v, XMMatrixLookAtLH(eye, target, XMVectorSet(0, 1, 0, 0)));
            const float aspect = (static_cast<float>(g_client_w) - side_w) /
                                 static_cast<float>(g_client_h > 0 ? g_client_h : 1);
            XMStoreFloat4x4(&p, XMMatrixPerspectiveFovLH(g_cam.fov, aspect, 0.1f, 500.0f));
            std::memcpy(cb.view, &v.m[0][0], sizeof(cb.view));
            std::memcpy(cb.proj, &p.m[0][0], sizeof(cb.proj));

            D3D11_MAPPED_SUBRESOURCE ms = {};
            if (SUCCEEDED(g_context->Map(g_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
                std::memcpy(ms.pData, &cb, sizeof(cb));
                g_context->Unmap(g_cb, 0);
            }

            // 推进一步（播放时）
            if (engine_ok && running) {
                call("world3d_step", R"({"dt":0.008,"substeps":4})");
            }

            // 实例数据**全部来自引擎**：world3d_fill_instances 直接写进缓冲。
            // 返回 -1 表示前端说"当前不显示"，这里视为 0。
            static float s_inst[4096 * 16];
            if (engine_ok && g_fill) {
                const int n = g_fill(s_inst, 4096 * 16);
                body_count = n > 0 ? n : 0;
                // 每帧强制可见：fill 在不可见时返回 -1，画面就永远是空的。
                call("world3d_ui", R"({"visible":true})");
            }
            const int kCount = body_count;

            // 按 kind 分流：0 = 球，1 = 棱柱，2 = 圆形内轨。
            // 引擎给的实例布局里 offset 10 就是 kind（见 world3d_fill_instances）。
            static float s_cube[4096 * 16];
            static float s_sph[4096 * 16];
            static float s_trk[4096 * 16];
            int cube_n = 0;
            int sph_n = 0;
            int trk_n = 0;
            for (int i = 0; i < kCount; ++i) {
                const float* src = &s_inst[i * 16];
                if (src[10] < 0.5f) {
                    std::memcpy(&s_sph[sph_n * 16], src, 16 * sizeof(float));
                    ++sph_n;
                } else if (src[10] < 1.5f) {
                    std::memcpy(&s_cube[cube_n * 16], src, 16 * sizeof(float));
                    ++cube_n;
                } else {
                    std::memcpy(&s_trk[trk_n * 16], src, 16 * sizeof(float));
                    ++trk_n;
                }
            }

            // 球体网格：首次使用时生成（半径 0.5，与立方体缩放语义一致）
            static ID3D11Buffer* s_vb_sphere = nullptr;
            static ID3D11Buffer* s_ib_sphere = nullptr;
            static UINT s_sphere_idx = 0;
            if (!s_vb_sphere) {
                std::vector<float> sv;
                std::vector<unsigned> si;
                const int rings = 16;
                const int segs = 24;
                const float kPi = 3.14159265358979f;
                for (int r = 0; r <= rings; ++r) {
                    const float phi = kPi * static_cast<float>(r) / static_cast<float>(rings);
                    for (int s2 = 0; s2 <= segs; ++s2) {
                        const float th =
                            2.0f * kPi * static_cast<float>(s2) / static_cast<float>(segs);
                        const float nx = std::sin(phi) * std::cos(th);
                        const float ny = std::cos(phi);
                        const float nz = std::sin(phi) * std::sin(th);
                        sv.push_back(nx * 0.5f);
                        sv.push_back(ny * 0.5f);
                        sv.push_back(nz * 0.5f);
                        sv.push_back(nx);
                        sv.push_back(ny);
                        sv.push_back(nz);
                    }
                }
                for (int r = 0; r < rings; ++r) {
                    for (int s2 = 0; s2 < segs; ++s2) {
                        const unsigned a = static_cast<unsigned>(r * (segs + 1) + s2);
                        const unsigned b = static_cast<unsigned>((r + 1) * (segs + 1) + s2);
                        si.push_back(a);
                        si.push_back(b);
                        si.push_back(a + 1);
                        si.push_back(a + 1);
                        si.push_back(b);
                        si.push_back(b + 1);
                    }
                }
                D3D11_BUFFER_DESC bd = {};
                bd.Usage = D3D11_USAGE_IMMUTABLE;
                bd.ByteWidth = static_cast<UINT>(sv.size() * sizeof(float));
                bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
                D3D11_SUBRESOURCE_DATA sd = {};
                sd.pSysMem = sv.data();
                g_device->CreateBuffer(&bd, &sd, &s_vb_sphere);
                bd.ByteWidth = static_cast<UINT>(si.size() * sizeof(unsigned));
                bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
                D3D11_SUBRESOURCE_DATA sid = {};
                sid.pSysMem = si.data();
                g_device->CreateBuffer(&bd, &sid, &s_ib_sphere);
                s_sphere_idx = static_cast<UINT>(si.size());
            }

            // 圆形内轨的网格：圆环（torus），主半径 0.5、管半径 0.04，位于 xy 平面。
            // 实例缩放 = 直径 2R → 主半径正好 R。
            static ID3D11Buffer* s_vb_torus = nullptr;
            static ID3D11Buffer* s_ib_torus = nullptr;
            static UINT s_torus_idx = 0;
            if (!s_vb_torus) {
                std::vector<float> tv;
                std::vector<unsigned> ti;
                const int seg = 48;
                const int sides = 10;
                const float kPi = 3.14159265358979f;
                const float tube = 0.04f;
                for (int u = 0; u <= seg; ++u) {
                    const float a = 2.0f * kPi * static_cast<float>(u) / static_cast<float>(seg);
                    for (int v = 0; v <= sides; ++v) {
                        const float b = 2.0f * kPi * static_cast<float>(v) / static_cast<float>(sides);
                        const float cr = std::cos(b);
                        const float sr = std::sin(b);
                        const float nx = cr * std::cos(a);
                        const float ny = cr * std::sin(a);
                        const float nz = sr;
                        tv.push_back((0.5f + tube * cr) * std::cos(a));
                        tv.push_back((0.5f + tube * cr) * std::sin(a));
                        tv.push_back(tube * sr);
                        tv.push_back(nx);
                        tv.push_back(ny);
                        tv.push_back(nz);
                    }
                }
                for (int u = 0; u < seg; ++u) {
                    for (int v = 0; v < sides; ++v) {
                        const unsigned a0 = static_cast<unsigned>(u * (sides + 1) + v);
                        const unsigned b0 = static_cast<unsigned>((u + 1) * (sides + 1) + v);
                        ti.push_back(a0);
                        ti.push_back(b0);
                        ti.push_back(a0 + 1);
                        ti.push_back(a0 + 1);
                        ti.push_back(b0);
                        ti.push_back(b0 + 1);
                    }
                }
                D3D11_BUFFER_DESC bd = {};
                bd.Usage = D3D11_USAGE_IMMUTABLE;
                bd.ByteWidth = static_cast<UINT>(tv.size() * sizeof(float));
                bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
                D3D11_SUBRESOURCE_DATA sd = {};
                sd.pSysMem = tv.data();
                g_device->CreateBuffer(&bd, &sd, &s_vb_torus);
                bd.ByteWidth = static_cast<UINT>(ti.size() * sizeof(unsigned));
                bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
                D3D11_SUBRESOURCE_DATA sid = {};
                sid.pSysMem = ti.data();
                g_device->CreateBuffer(&bd, &sid, &s_ib_torus);
                s_torus_idx = static_cast<UINT>(ti.size());
            }

            if ((cube_n > 0 || sph_n > 0 || trk_n > 0) && ensure_inst(static_cast<UINT>(cube_n > sph_n ? cube_n : (sph_n > trk_n ? sph_n : trk_n)))) {
                D3D11_VIEWPORT vp = {};
                vp.TopLeftX = side_w;
                vp.Width = static_cast<float>(g_client_w) - side_w;
                vp.Height = static_cast<float>(g_client_h);
                vp.MaxDepth = 1.0f;
                g_context->RSSetViewports(1, &vp);
                g_context->IASetInputLayout(g_layout);
                g_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                g_context->VSSetShader(g_vs, nullptr, 0);
                g_context->PSSetShader(g_ps, nullptr, 0);
                g_context->VSSetConstantBuffers(0, 1, &g_cb);

                UINT strides[2] = {24, 16 * sizeof(float)};
                UINT offsets[2] = {0, 0};

                // ① 棱柱：一套实例缓冲里先画棱柱
                if (cube_n > 0 && g_vb_inst) {
                    D3D11_MAPPED_SUBRESOURCE im = {};
                    if (SUCCEEDED(g_context->Map(g_vb_inst, 0, D3D11_MAP_WRITE_DISCARD, 0, &im))) {
                        std::memcpy(im.pData, s_cube, static_cast<size_t>(cube_n) * 16 * sizeof(float));
                        g_context->Unmap(g_vb_inst, 0);
                    }
                    ID3D11Buffer* vbs[2] = {g_vb_cube, g_vb_inst};
                    g_context->IASetVertexBuffers(0, 2, vbs, strides, offsets);
                    g_context->IASetIndexBuffer(g_ib_cube, DXGI_FORMAT_R32_UINT, 0);
                    g_context->DrawIndexedInstanced(36, static_cast<UINT>(cube_n), 0, 0, 0);
                }

                // ② 球：复用同一块实例缓冲（顺序画，不冲突）
                if (sph_n > 0 && g_vb_inst) {
                    D3D11_MAPPED_SUBRESOURCE im = {};
                    if (SUCCEEDED(g_context->Map(g_vb_inst, 0, D3D11_MAP_WRITE_DISCARD, 0, &im))) {
                        std::memcpy(im.pData, s_sph, static_cast<size_t>(sph_n) * 16 * sizeof(float));
                        g_context->Unmap(g_vb_inst, 0);
                    }
                    ID3D11Buffer* vbs[2] = {s_vb_sphere, g_vb_inst};
                    g_context->IASetVertexBuffers(0, 2, vbs, strides, offsets);
                    g_context->IASetIndexBuffer(s_ib_sphere, DXGI_FORMAT_R32_UINT, 0);
                    g_context->DrawIndexedInstanced(s_sphere_idx, static_cast<UINT>(sph_n), 0, 0, 0);
                }

                // ③ 圆形内轨：圆环（torus），复用同一块实例缓冲
                if (trk_n > 0 && g_vb_inst) {
                    D3D11_MAPPED_SUBRESOURCE im = {};
                    if (SUCCEEDED(g_context->Map(g_vb_inst, 0, D3D11_MAP_WRITE_DISCARD, 0, &im))) {
                        std::memcpy(im.pData, s_trk, static_cast<size_t>(trk_n) * 16 * sizeof(float));
                        g_context->Unmap(g_vb_inst, 0);
                    }
                    ID3D11Buffer* vbs[2] = {s_vb_torus, g_vb_inst};
                    g_context->IASetVertexBuffers(0, 2, vbs, strides, offsets);
                    g_context->IASetIndexBuffer(s_ib_torus, DXGI_FORMAT_R32_UINT, 0);
                    g_context->DrawIndexedInstanced(s_torus_idx, static_cast<UINT>(trk_n), 0, 0, 0);
                }
            }
        }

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
