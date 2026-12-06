// render_d3d11.cpp — D3D11 渲染器实现。
//
// 阶段：
//   S0  设备 + 交换链 + 清屏                         ✔
//   S1  实例化管线：一个立方体几何 × N 个实例        ← 本文件当前阶段
//
// 设计要点：
//   · **一个 draw call 画完所有实例**（DrawIndexedInstanced），
//     实例数据由调用方提供，渲染器只读，不做任何物理计算。
//   · 实例缓冲是"每帧上传"的动态缓冲：CPU 侧指针直接 memcpy 进 mapped 内存，
//     这是不可避免的 GPU 上传，但**不是**跨语言/序列化拷贝。
//   · 着色器在初始化时用 D3DCompile 从源码字符串编译，
//     免掉 fxc.exe 依赖（受限环境里少一个构建环节）。
//     代价是依赖系统的 d3dcompiler_47.dll（Win10+ 自带）。
//     RENDER3D.md 里写的"构建期预编译"作为后续优化，不影响正确性。

#include "render_api.h"

#include <d3d11.h>
#include <d3dcompiler.h>  // D3DCompile / D3DCOMPILE_* —— 少了它只有一堆"未声明标识符"
#include <dxgi1_2.h>
#include <windows.h>

#include <DirectXMath.h>

#include <cmath>
#include <cstdio>
#include <cstring>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")

namespace {

// ── 实例布局 ────────────────────────────────────────────────────────────────
// 16 float = 64 B，切成 4 个 float4 作为 4 个 per-instance 输入元素。
//   [0..3]  pos.xyz, scale.x
//   [4..7]  quat.xyzw
//   [8..11] scale.y, scale.z, kind, id
//   [12..15]color.rgb, flags
constexpr int kInstanceFloats = 16;
constexpr UINT kInstanceBytes = kInstanceFloats * sizeof(float);

struct FrameConstants {
    float view[16];
    float proj[16];
};

struct GpuState {
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    IDXGISwapChain1* swap = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;

    ID3D11Texture2D* depth_tex = nullptr;
    ID3D11DepthStencilView* dsv = nullptr;

    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11InputLayout* layout = nullptr;

    ID3D11Buffer* vb_cube = nullptr;
    ID3D11Buffer* ib_cube = nullptr;
    ID3D11Buffer* vb_instance = nullptr;
    UINT instance_capacity = 0;

    ID3D11Buffer* cb_frame = nullptr;

    // 调试三角形用的着色器（MF_3D_DEBUG=1 时才用到）
    ID3D11VertexShader* vs_full = nullptr;
    ID3D11PixelShader* ps_full = nullptr;
    ID3D11RasterizerState* raster = nullptr;

    int width = 0;
    int height = 0;
    bool warp = false;
};

GpuState g;

char g_error[512] = {0};
char g_backend[128] = "uninitialized";

// ── 相机状态 ────────────────────────────────────────────────────────────────
// 刻意用裸 float 而不是 XMVECTOR：XMVECTOR 有 16 字节对齐要求，
// 放进全局结构体容易在别处踩到对齐问题。这里每次现算，代价可忽略。
struct CameraState {
    float target[3] = {0.0f, 3.0f, 0.0f};
    float distance = 25.0f;
    float yaw = 0.6f;
    float pitch = 0.45f;
    float fov_y = 0.9076f;  // ≈ 52°
    float near_z = 0.1f;
    float far_z = 500.0f;
    int ortho = 0;
    float ortho_height = 20.0f;
};

CameraState g_cam;

DirectX::XMMATRIX camera_view() {
    using namespace DirectX;
    const XMVECTOR target = XMVectorSet(g_cam.target[0], g_cam.target[1], g_cam.target[2], 1.0f);
    const float cp = std::cos(g_cam.pitch);
    const float sp = std::sin(g_cam.pitch);
    const XMVECTOR eye =
        XMVectorSet(g_cam.target[0] + g_cam.distance * cp * std::sin(g_cam.yaw),
                    g_cam.target[1] + g_cam.distance * sp,
                    g_cam.target[2] + g_cam.distance * cp * std::cos(g_cam.yaw), 1.0f);
    return XMMatrixLookAtLH(eye, target, XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f));
}

DirectX::XMMATRIX camera_proj() {
    using namespace DirectX;
    const float aspect =
        (g.height > 0) ? (static_cast<float>(g.width) / static_cast<float>(g.height)) : 1.0f;
    if (g_cam.ortho) {
        const float h = g_cam.ortho_height > 0.01f ? g_cam.ortho_height : 20.0f;
        const float w = h * aspect;
        return XMMatrixOrthographicLH(w, h, g_cam.near_z, g_cam.far_z);
    }
    const float fov = (g_cam.fov_y > 0.01f) ? g_cam.fov_y : 0.9076f;
    return XMMatrixPerspectiveFovLH(fov, aspect, g_cam.near_z, g_cam.far_z);
}

void set_error(const char* what, HRESULT hr) {
    std::snprintf(g_error, sizeof(g_error), "%s (HRESULT 0x%08lX)", what,
                  static_cast<unsigned long>(hr));
}

void set_error_text(const char* text) {
    std::snprintf(g_error, sizeof(g_error), "%s", text);
}

template <typename T>
void safe_release(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

void release_targets() {
    safe_release(g.rtv);
    safe_release(g.dsv);
    safe_release(g.depth_tex);
}

void release_all() {
    release_targets();
    safe_release(g.vb_cube);
    safe_release(g.ib_cube);
    safe_release(g.vb_instance);
    safe_release(g.cb_frame);
    safe_release(g.vs_full);
    safe_release(g.ps_full);
    safe_release(g.raster);
    safe_release(g.layout);
    safe_release(g.vs);
    safe_release(g.ps);
    safe_release(g.swap);
    safe_release(g.ctx);
    safe_release(g.device);
    g.instance_capacity = 0;
}

// ── 着色器源码 ──────────────────────────────────────────────────────────────
//
// 光照用一个固定方向光做简易 lambert —— S1 的目的是验证实例化通路，
// 不是做画质。真要做光照/阴影是后面的事。
const char* kShaderSource = R"HLSL(
cbuffer FrameCB : register(b0)
{
    // ⚠ row_major 不能省。
    //
    // HLSL 从常量缓冲读矩阵时**默认按列主序**解释，而我们上传的是
    // DirectXMath 生成的行主序数据 —— 不声明 row_major 就等于给着色器
    // 喂了一个转置矩阵：顶点全被裁到视锥外，画面只剩清屏色，
    // 而所有 API 都返回成功。这就是"渲染器没有报错但什么都不显示"的原因。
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

    float3 local = i.pos * scale;
    float3 world = i.ipos.xyz + quat_rotate(i.iquat, local);

    float3 n = quat_rotate(i.iquat, i.nrm);
    n = normalize(n);

    float4 vp = mul(float4(world, 1.0), g_view);
    o.pos = mul(vp, g_proj);

    float3 L = normalize(float3(0.45, 0.85, 0.35));
    float d = max(dot(n, L), 0.0) * 0.7 + 0.3;
    o.col = i.icolor.rgb * d;
    return o;
}

float4 PSMain(VSOut i) : SV_TARGET
{
    return float4(i.col, 1.0);
}
)HLSL";

// 调试用全屏三角形：不经过任何矩阵、不用顶点缓冲。
//
// 它的唯一目的是一次分清"画面为空"的两类原因：
//   画得出来 → 管线与着色器正常，问题在 view/proj；
//   画不出来 → 问题在管线本身（渲染目标 / 视口 / Present）。
// 由环境变量 MF_3D_DEBUG=1 打开，默认关闭。
const char* kDebugShader = R"HLSL(
struct FSOut { float4 pos : SV_POSITION; };

FSOut VSFull(uint id : SV_VertexID)
{
    float2 p = float2(id == 1 ? 3.0 : -1.0, id == 2 ? 3.0 : -1.0);
    FSOut o;
    o.pos = float4(p, 0.0, 1.0);
    return o;
}

float4 PSFull(FSOut i) : SV_TARGET
{
    return float4(1.0, 0.2, 1.0, 1.0);
}
)HLSL";

HRESULT compile_shaders() {
    ID3DBlob* vs_blob = nullptr;
    ID3DBlob* ps_blob = nullptr;
    ID3DBlob* err_blob = nullptr;

    const UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;

    HRESULT hr = D3DCompile(kShaderSource, std::strlen(kShaderSource), "inline.hlsl",
                            nullptr, nullptr, "VSMain", "vs_5_0", flags, 0, &vs_blob,
                            &err_blob);
    if (FAILED(hr)) {
        set_error_text(err_blob ? static_cast<const char*>(err_blob->GetBufferPointer())
                                : "顶点着色器编译失败");
        safe_release(err_blob);
        return hr;
    }
    safe_release(err_blob);

    hr = D3DCompile(kShaderSource, std::strlen(kShaderSource), "inline.hlsl", nullptr,
                    nullptr, "PSMain", "ps_5_0", flags, 0, &ps_blob, &err_blob);
    if (FAILED(hr)) {
        set_error_text(err_blob ? static_cast<const char*>(err_blob->GetBufferPointer())
                                : "像素着色器编译失败");
        safe_release(err_blob);
        safe_release(vs_blob);
        return hr;
    }
    safe_release(err_blob);

    hr = g.device->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(),
                                      nullptr, &g.vs);
    if (SUCCEEDED(hr)) {
        hr = g.device->CreatePixelShader(ps_blob->GetBufferPointer(),
                                         ps_blob->GetBufferSize(), nullptr, &g.ps);
    }

    if (SUCCEEDED(hr)) {
        D3D11_INPUT_ELEMENT_DESC elems[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,
             D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA,
             0},
            {"I_POSSCALE", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0,
             D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"I_QUAT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16,
             D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"I_SCALEKIND", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32,
             D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"I_COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48,
             D3D11_INPUT_PER_INSTANCE_DATA, 1},
        };
        hr = g.device->CreateInputLayout(elems, 6, vs_blob->GetBufferPointer(),
                                         vs_blob->GetBufferSize(), &g.layout);
    }

    safe_release(vs_blob);
    safe_release(ps_blob);

    // 调试三角形（独立编译；失败不影响主流程）
    {
        ID3DBlob* dv = nullptr;
        ID3DBlob* dp = nullptr;
        if (SUCCEEDED(D3DCompile(kDebugShader, std::strlen(kDebugShader), "debug.hlsl",
                                 nullptr, nullptr, "VSFull", "vs_5_0", flags, 0, &dv,
                                 nullptr))) {
            g.device->CreateVertexShader(dv->GetBufferPointer(), dv->GetBufferSize(),
                                         nullptr, &g.vs_full);
            safe_release(dv);
        }
        if (SUCCEEDED(D3DCompile(kDebugShader, std::strlen(kDebugShader), "debug.hlsl",
                                 nullptr, nullptr, "PSFull", "ps_5_0", flags, 0, &dp,
                                 nullptr))) {
            g.device->CreatePixelShader(dp->GetBufferPointer(), dp->GetBufferSize(),
                                        nullptr, &g.ps_full);
            safe_release(dp);
        }
    }

    if (FAILED(hr)) set_error("创建着色器/输入布局失败", hr);
    return hr;
}

/** 单位立方体（-0.5..0.5），24 顶点带面法线，36 索引。 */
HRESULT create_cube() {
    struct V {
        float p[3];
        float n[3];
    };
    const V verts[24] = {
        // +X
        {{0.5f, -0.5f, -0.5f}, {1, 0, 0}}, {{0.5f, 0.5f, -0.5f}, {1, 0, 0}},
        {{0.5f, 0.5f, 0.5f}, {1, 0, 0}},   {{0.5f, -0.5f, 0.5f}, {1, 0, 0}},
        // -X
        {{-0.5f, -0.5f, 0.5f}, {-1, 0, 0}}, {{-0.5f, 0.5f, 0.5f}, {-1, 0, 0}},
        {{-0.5f, 0.5f, -0.5f}, {-1, 0, 0}}, {{-0.5f, -0.5f, -0.5f}, {-1, 0, 0}},
        // +Y
        {{-0.5f, 0.5f, -0.5f}, {0, 1, 0}}, {{-0.5f, 0.5f, 0.5f}, {0, 1, 0}},
        {{0.5f, 0.5f, 0.5f}, {0, 1, 0}},   {{0.5f, 0.5f, -0.5f}, {0, 1, 0}},
        // -Y
        {{-0.5f, -0.5f, 0.5f}, {0, -1, 0}}, {{-0.5f, -0.5f, -0.5f}, {0, -1, 0}},
        {{0.5f, -0.5f, -0.5f}, {0, -1, 0}}, {{0.5f, -0.5f, 0.5f}, {0, -1, 0}},
        // +Z
        {{-0.5f, -0.5f, 0.5f}, {0, 0, 1}}, {{0.5f, -0.5f, 0.5f}, {0, 0, 1}},
        {{0.5f, 0.5f, 0.5f}, {0, 0, 1}},   {{-0.5f, 0.5f, 0.5f}, {0, 0, 1}},
        // -Z
        {{0.5f, -0.5f, -0.5f}, {0, 0, -1}}, {{-0.5f, -0.5f, -0.5f}, {0, 0, -1}},
        {{-0.5f, 0.5f, -0.5f}, {0, 0, -1}}, {{0.5f, 0.5f, -0.5f}, {0, 0, -1}},
    };

    unsigned int idx[36];
    for (int f = 0; f < 6; ++f) {
        const unsigned int base = static_cast<unsigned int>(f * 4);
        unsigned int* p = &idx[f * 6];
        p[0] = base + 0;
        p[1] = base + 1;
        p[2] = base + 2;
        p[3] = base + 0;
        p[4] = base + 2;
        p[5] = base + 3;
    }

    D3D11_BUFFER_DESC bd = {};
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.ByteWidth = sizeof(verts);
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sd = {};
    sd.pSysMem = verts;
    HRESULT hr = g.device->CreateBuffer(&bd, &sd, &g.vb_cube);
    if (FAILED(hr)) return hr;

    D3D11_BUFFER_DESC ibd = bd;
    ibd.ByteWidth = sizeof(idx);
    ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA isd = {};
    isd.pSysMem = idx;
    hr = g.device->CreateBuffer(&ibd, &isd, &g.ib_cube);
    if (FAILED(hr)) {
        set_error("创建立方体索引缓冲失败", hr);
        return hr;
    }
    return S_OK;
}

HRESULT create_depth(int width, int height) {
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = static_cast<UINT>(width);
    td.Height = static_cast<UINT>(height);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL;

    HRESULT hr = g.device->CreateTexture2D(&td, nullptr, &g.depth_tex);
    if (FAILED(hr)) return hr;
    return g.device->CreateDepthStencilView(g.depth_tex, nullptr, &g.dsv);
}

HRESULT create_rtv() {
    ID3D11Texture2D* back = nullptr;
    HRESULT hr = g.swap->GetBuffer(0, __uuidof(ID3D11Texture2D),
                                   reinterpret_cast<void**>(&back));
    if (FAILED(hr)) return hr;
    hr = g.device->CreateRenderTargetView(back, nullptr, &g.rtv);
    back->Release();
    return hr;
}

/** 实例缓冲按容量扩容（2 的幂），避免每帧重建。 */
HRESULT ensure_instance_buffer(UINT required) {
    if (required <= g.instance_capacity && g.vb_instance) return S_OK;

    UINT cap = 64;
    while (cap < required) cap *= 2;

    safe_release(g.vb_instance);

    D3D11_BUFFER_DESC bd = {};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.ByteWidth = cap * kInstanceBytes;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

    HRESULT hr = g.device->CreateBuffer(&bd, nullptr, &g.vb_instance);
    if (FAILED(hr)) return hr;
    g.instance_capacity = cap;
    return S_OK;
}

}  // namespace

extern "C" {

int mr_init(void* hwnd, int width, int height) {
    release_all();
    g_error[0] = '\0';

    if (!hwnd || width <= 0 || height <= 0) {
        set_error_text("mr_init: 窗口句柄或尺寸无效");
        return 1;
    }

    const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                  D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_11_0;

    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                                   levels, 3, D3D11_SDK_VERSION, &g.device, &got, &g.ctx);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels, 3,
                               D3D11_SDK_VERSION, &g.device, &got, &g.ctx);
        g.warp = true;
        if (FAILED(hr)) {
            set_error("D3D11CreateDevice 失败（硬件与 WARP 均不可用）", hr);
            release_all();
            return 2;
        }
    }

    IDXGIDevice* dxgi_device = nullptr;
    hr = g.device->QueryInterface(__uuidof(IDXGIDevice),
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

    hr = factory->CreateSwapChainForHwnd(g.device, static_cast<HWND>(hwnd), &sd, nullptr,
                                         nullptr, &g.swap);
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

    hr = create_depth(width, height);
    if (FAILED(hr)) {
        set_error("创建深度缓冲失败", hr);
        release_all();
        return 8;
    }

    hr = compile_shaders();
    if (FAILED(hr)) {
        release_all();
        return 9;
    }

    hr = create_cube();
    if (FAILED(hr)) {
        set_error("创建立方体几何失败", hr);
        release_all();
        return 10;
    }

    D3D11_BUFFER_DESC cbd = {};
    cbd.ByteWidth = sizeof(FrameConstants);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = g.device->CreateBuffer(&cbd, nullptr, &g.cb_frame);
    if (FAILED(hr)) {
        set_error("创建常量缓冲失败", hr);
        release_all();
        return 11;
    }

    // 关闭背面剔除。
    //
    // 为什么：立方体的索引绕序一旦与 D3D 的"正面"约定相反，整个场景会被
    // 剔除干净 —— 画面只剩清屏色，看起来像"什么都没画"，
    // 但 API 全都返回成功。这个坑排查成本极高，教学场景也不需要剔除。
    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    hr = g.device->CreateRasterizerState(&rd, &g.raster);
    if (FAILED(hr)) {
        set_error("创建光栅化状态失败", hr);
        release_all();
        return 12;
    }

    g.width = width;
    g.height = height;
    std::snprintf(g_backend, sizeof(g_backend), "D3D11 (%s)", g.warp ? "WARP" : "hardware");
    return 0;
}

int mr_resize(int width, int height) {
    if (!g.swap || width <= 0 || height <= 0) {
        set_error_text("mr_resize: 渲染器未初始化或尺寸无效");
        return 1;
    }
    if (width == g.width && height == g.height) return 0;

    release_targets();

    HRESULT hr = g.swap->ResizeBuffers(0, static_cast<UINT>(width),
                                       static_cast<UINT>(height), DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(hr)) {
        set_error("ResizeBuffers 失败", hr);
        return 2;
    }

    hr = create_rtv();
    if (SUCCEEDED(hr)) hr = create_depth(width, height);
    if (FAILED(hr)) {
        set_error("重建渲染目标失败", hr);
        return 3;
    }

    g.width = width;
    g.height = height;
    return 0;
}

int mr_render_frame(const MrFrameDesc* desc) {
    if (!g.swap || !g.ctx || !g.rtv || !g.dsv) {
        set_error_text("mr_render_frame: 渲染器未初始化");
        return 1;
    }

    // 常量缓冲：S1 用调用方给的 view/proj；没给就用单位矩阵（画不出东西但不崩）
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    HRESULT hr = g.ctx->Map(g.cb_frame, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(hr)) {
        set_error("Map 常量缓冲失败", hr);
        return 2;
    }
    FrameConstants* cb = static_cast<FrameConstants*>(mapped.pData);
    if (desc && desc->view && desc->proj) {
        std::memcpy(cb->view, desc->view, sizeof(cb->view));
        std::memcpy(cb->proj, desc->proj, sizeof(cb->proj));
    } else {
        for (int i = 0; i < 16; ++i) {
            cb->view[i] = (i % 5 == 0) ? 1.0f : 0.0f;
            cb->proj[i] = (i % 5 == 0) ? 1.0f : 0.0f;
        }
    }
    g.ctx->Unmap(g.cb_frame, 0);

    g.ctx->OMSetRenderTargets(1, &g.rtv, g.dsv);

    const float clear[4] = {0.09f, 0.11f, 0.14f, 1.0f};
    g.ctx->ClearRenderTargetView(g.rtv, clear);

    // MF_3D_DEBUG=1：先画一个洋红全屏三角形。
    // 不用顶点缓冲、不经过任何矩阵 —— 它出来就说明管线是通的。
    static const bool s_debug =
        (GetEnvironmentVariableA("MF_3D_DEBUG", nullptr, 0) > 0);
    if (s_debug && g.vs_full && g.ps_full) {
        D3D11_VIEWPORT vp = {};
        vp.Width = static_cast<float>(g.width);
        vp.Height = static_cast<float>(g.height);
        vp.MaxDepth = 1.0f;
        g.ctx->RSSetViewports(1, &vp);
        g.ctx->IASetInputLayout(nullptr);
        g.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        g.ctx->VSSetShader(g.vs_full, nullptr, 0);
        g.ctx->PSSetShader(g.ps_full, nullptr, 0);
        g.ctx->Draw(3, 0);
    }
    g.ctx->ClearDepthStencilView(g.dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);

    const int count = (desc && desc->instances && desc->instance_count > 0)
                          ? desc->instance_count
                          : 0;

    if (count > 0) {
        hr = ensure_instance_buffer(static_cast<UINT>(count));
        if (FAILED(hr)) {
            set_error("扩容实例缓冲失败", hr);
            return 3;
        }

        hr = g.ctx->Map(g.vb_instance, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
        if (FAILED(hr)) {
            set_error("Map 实例缓冲失败", hr);
            return 4;
        }
        std::memcpy(mapped.pData, desc->instances,
                    static_cast<size_t>(count) * kInstanceBytes);
        g.ctx->Unmap(g.vb_instance, 0);

        D3D11_VIEWPORT vp = {};
        vp.Width = static_cast<float>(g.width);
        vp.Height = static_cast<float>(g.height);
        vp.MaxDepth = 1.0f;
        g.ctx->RSSetViewports(1, &vp);

        g.ctx->RSSetState(g.raster);
        g.ctx->IASetInputLayout(g.layout);
        g.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        ID3D11Buffer* vbs[2] = {g.vb_cube, g.vb_instance};
        UINT strides[2] = {24, kInstanceBytes};
        UINT offsets[2] = {0, 0};
        g.ctx->IASetVertexBuffers(0, 2, vbs, strides, offsets);
        g.ctx->IASetIndexBuffer(g.ib_cube, DXGI_FORMAT_R32_UINT, 0);

        g.ctx->VSSetShader(g.vs, nullptr, 0);
        g.ctx->PSSetShader(g.ps, nullptr, 0);
        g.ctx->VSSetConstantBuffers(0, 1, &g.cb_frame);

        g.ctx->DrawIndexedInstanced(36, static_cast<UINT>(count), 0, 0, 0);
    }

    hr = g.swap->Present(1, 0);
    if (FAILED(hr)) {
        set_error("Present 失败", hr);
        return 5;
    }
    return 0;
}

void mr_shutdown(void) { release_all(); }

const char* mr_last_error(void) { return g_error; }

const char* mr_backend_name(void) { return g_backend; }

// ── 相机 ────────────────────────────────────────────────────────────────────

int mr_set_camera(const MrCamera* cam) {
    if (!cam) {
        g_cam = CameraState{};
        return 0;
    }
    g_cam.target[0] = cam->target[0];
    g_cam.target[1] = cam->target[1];
    g_cam.target[2] = cam->target[2];
    g_cam.distance = cam->distance > 0.01f ? cam->distance : 25.0f;
    g_cam.yaw = cam->yaw;
    // 俯仰夹在 ±1.55 rad：到 ±π/2 时 up 向量与视线共线，LookAt 会退化
    g_cam.pitch = cam->pitch > 1.55f ? 1.55f : (cam->pitch < -1.55f ? -1.55f : cam->pitch);
    g_cam.fov_y = cam->fov_y > 0.01f ? cam->fov_y : g_cam.fov_y;
    g_cam.near_z = cam->near_z > 0.0f ? cam->near_z : g_cam.near_z;
    g_cam.far_z = cam->far_z > g_cam.near_z ? cam->far_z : g_cam.far_z;
    g_cam.ortho = cam->ortho;
    g_cam.ortho_height = cam->ortho_height > 0.01f ? cam->ortho_height : g_cam.ortho_height;
    return 0;
}

int mr_get_camera(MrCamera* out) {
    if (!out) {
        set_error_text("mr_get_camera: out 为空");
        return 1;
    }
    out->target[0] = g_cam.target[0];
    out->target[1] = g_cam.target[1];
    out->target[2] = g_cam.target[2];
    out->distance = g_cam.distance;
    out->yaw = g_cam.yaw;
    out->pitch = g_cam.pitch;
    out->fov_y = g_cam.fov_y;
    out->near_z = g_cam.near_z;
    out->far_z = g_cam.far_z;
    out->ortho = g_cam.ortho;
    out->ortho_height = g_cam.ortho_height;
    return 0;
}

int mr_orbit(float dyaw, float dpitch, float ddist) {
    g_cam.yaw += dyaw;
    // yaw 规范到 (-π, π]：无限增长会让 long-run 的三角函数精度变差
    if (g_cam.yaw > 3.14159265f || g_cam.yaw < -3.14159265f) {
        g_cam.yaw = std::fmod(g_cam.yaw + 3.14159265f, 6.28318531f);
        if (g_cam.yaw < 0.0f) g_cam.yaw += 6.28318531f;
        g_cam.yaw -= 3.14159265f;
    }
    g_cam.pitch += dpitch;
    if (g_cam.pitch > 1.55f) g_cam.pitch = 1.55f;
    if (g_cam.pitch < -1.55f) g_cam.pitch = -1.55f;
    g_cam.distance += ddist;
    if (g_cam.distance < 0.5f) g_cam.distance = 0.5f;
    if (g_cam.distance > 5000.0f) g_cam.distance = 5000.0f;
    return 0;
}

int mr_get_view_proj(float* view16, float* proj16) {
    if (!view16 || !proj16) {
        set_error_text("mr_get_view_proj: 输出缓冲为空");
        return 1;
    }
    DirectX::XMFLOAT4X4 v;
    DirectX::XMFLOAT4X4 p;
    DirectX::XMStoreFloat4x4(&v, camera_view());
    DirectX::XMStoreFloat4x4(&p, camera_proj());
    std::memcpy(view16, &v.m[0][0], 16 * sizeof(float));
    std::memcpy(proj16, &p.m[0][0], 16 * sizeof(float));
    return 0;
}

int mr_screen_ray(float ndc_x, float ndc_y, float* origin3, float* dir3) {
    using namespace DirectX;
    if (!origin3 || !dir3) {
        set_error_text("mr_screen_ray: 输出缓冲为空");
        return 1;
    }

    // 行向量约定：clip = world * view * proj，所以反变换用 (view*proj)⁻¹
    const XMMATRIX vp = XMMatrixMultiply(camera_view(), camera_proj());
    XMVECTOR det;
    const XMMATRIX inv = XMMatrixInverse(&det, vp);
    if (std::fabs(XMVectorGetX(det)) < 1e-12f) {
        set_error_text("mr_screen_ray: 视图投影矩阵不可逆");
        return 2;
    }

    XMVECTOR near_p = XMVector4Transform(XMVectorSet(ndc_x, ndc_y, 0.0f, 1.0f), inv);
    XMVECTOR far_p = XMVector4Transform(XMVectorSet(ndc_x, ndc_y, 1.0f, 1.0f), inv);
    near_p = XMVectorScale(near_p, 1.0f / XMVectorGetW(near_p));
    far_p = XMVectorScale(far_p, 1.0f / XMVectorGetW(far_p));

    const XMVECTOR dir = XMVector3Normalize(far_p - near_p);

    origin3[0] = XMVectorGetX(near_p);
    origin3[1] = XMVectorGetY(near_p);
    origin3[2] = XMVectorGetZ(near_p);
    dir3[0] = XMVectorGetX(dir);
    dir3[1] = XMVectorGetY(dir);
    dir3[2] = XMVectorGetZ(dir);
    return 0;
}

}  // extern "C"
