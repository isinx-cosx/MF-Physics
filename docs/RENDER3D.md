# 3D 渲染方案（决策记录）

> 状态：已定稿；**S0 / S1 / S2 已实现并验证**，S3 待做
> 关联：`docs/ARCHITECTURE.md` §2（三层职责）

---

## 1. 结论

**C++17 + Direct3D 11，独立编译为 `mf_render.dll`，与引擎同进程、零拷贝。**

- 首版只做 D3D11，渲染器藏在 `IRenderer` 形状的 C ABI 后面
- 1e5 实例需要间接绘制时，再补一个 D3D12 实现，上层不改
- 若要跨平台，换 `bgfx`（C++ 原生、多后端），接口不变

---

## 2. 为什么不是别的

| 方案 | 否决理由 |
|---|---|
| three.js / TS | 帧数据要过 JSON/base64 才能到 JS；实测 500 体时序列化 30 ms，比物理（6.3 ms）贵 4.8 倍。1e5 体时通道成本压倒渲染 |
| Rust + wgpu | 可行，但至少一次 6.4 MB memcpy@1e5，且为渲染多背一门语言与一套构建链 |
| Vulkan 直连 | Windows 无软件兜底，样板比 D3D12 更多 |
| OpenGL | Windows 驱动差异大，已是废弃路径 |
| 游戏引擎（Unreal/Godot/Bevy） | 我们已有物理、窗口与主循环；接引擎 = 两个 ECS、两个主循环打架，依赖树暴涨 |
| 塞进 `mf_physics.dll` | 违反"引擎不碰 GPU/窗口/时钟"的契约，而该契约正是 69 项测试可无头运行的前提 |

---

## 3. 为什么是 D3D11 而不是 D3D12

| | D3D11 | D3D12 |
|---|---|---|
| 实例化渲染代码量 | ~500 行 | ~1500 行（描述符堆/根签名/屏障全手写） |
| 软件兜底 | WARP 内置 | 同样有，但初始化更繁 |
| 1e5 实例 | 够用（instancing 即 3 次 draw call） | 更优（间接绘制、GPU 剔除） |
| 调试难度 | 低 | 高 |

策略与物理侧一致：**先跑通，再按需优化**。`IRenderer` 接口保证换后端不影响上层。

---

## 4. 分层

```
mf_physics.dll        物理，无 GPU 依赖，可无头测试
mf_render.dll         渲染，只认「实例缓冲 + 相机」
mf-physics-host.exe   Rust：窗口、线程、胶水
WebView2 (TS)         UI 与控制面，不再画帧
```

**引擎与渲染之间只有一块内存**：宿主分配实例缓冲，引擎每次 step 写入，渲染器直接读同一指针 —— 无拷贝、无序列化、无跨语言边界。

---

## 5. C ABI

```c
typedef struct MrFrameDesc {
    const float* instances;      /* 16 float/实例 */
    int          instance_count;
    const float* view;           /* 16 float，列主序 */
    const float* proj;
} MrFrameDesc;

int         mr_init(void* hwnd, int width, int height);
int         mr_resize(int width, int height);
int         mr_render_frame(const MrFrameDesc* desc);
void        mr_shutdown(void);
const char* mr_last_error(void);
const char* mr_backend_name(void);   /* "D3D11 (hardware)" / "D3D11 (WARP)" */
```

返回 `0` 表示成功。失败时 `mr_last_error()` 给出可读原因 —— 与引擎的信封约定一致：**绝不静默失败**。

### 实例缓冲布局（16 float = 64 B）

```
[ 0.. 2] position  xyz
[ 3.. 6] rotation  quaternion xyzw
[ 7.. 9] scale
[10]     shape kind (0 球 / 1 盒 / 2 胶囊)
[11]     body id
[12..14] color rgb
[15]     flags（选中 / 静态 / 休眠）
```

---

## 6. 窗口布局（airspace 约束）

Windows 上 WebView2 是子 HWND，原生子窗口无法可靠叠加在其之上。因此：

```
┌────────────────────┬──────────────────┐
│ WebView2（TS/React）│ 原生子窗口（D3D11）│
│ 面板 / 模板 / 属性   │ 3D 视口            │
└────────────────────┴──────────────────┘
```

**两块并排，绝不叠加。** 分隔条拖动时同时 `MoveWindow` 两个子窗口。

---

## 7. 技术要点

| 要点 | 决定 |
|---|---|
| 着色器 | HLSL，构建期 `fxc` 预编译为 `.cso`（避免运行时依赖 `d3dcompiler_47`） |
| 双缓冲 | 仿真 60 Hz、渲染自由帧率；位置 lerp、朝向 slerp |
| 绘制 | 每形状一条管线 + instancing；1e5 起加间接绘制与视锥剔除 |
| 文字/HUD | 留在 WebView，不进 GPU |
| 2D 视口 | 保留现有 Canvas，不动 |
| 兜底 | 硬件 adapter → WARP → 仍失败则返回明确错误，**绝不白屏** |

---

## 8. 分阶段

| 阶段 | 内容 | 验收 |
|---|---|---|
| **S0** | C++ 渲染器骨架（D3D11 设备 + 交换链 + 清屏）+ 无头探针 | 能创建设备并 present；报告硬件/WARP |
| **S1** | 实例缓冲 + 实例化管线 + 1000 盒 | 1000 体 60 fps，实例数 = bodyCount |
| **S2** | 相机（透视/正交、环绕、俯仰钳制）+ 屏幕射线 | 点选命中率 100% |
| S3 | 仿真线程解耦 + 双缓冲 + 插值 | 物理 60 Hz / 渲染 144 Hz 无撕裂 |
| S4 | 间接绘制 / 视锥剔除 | 1e5 体 ≥ 30 fps |
| S5 | Rust 宿主接线（子窗口 + 并排布局） | 与 WebView2 并存、可缩放 |

> S5 在 S1 之后做：先证明渲染器本身可用，再动宿主窗口 —— 否则出问题时
> 分不清是渲染器坏了还是窗口摆错了。

---

## 9. 风险

| 风险 | 兜底 |
|---|---|
| airspace：原生窗口无法与 WebView2 并排 | 布局上已规避（不叠加）；S5 首先验证 |
| 受限环境无硬件 GPU | WARP；再失败返回明确错误 |
| 新增 DLL 与 C ABI | `test_contract` 不覆盖渲染器，单独用探针验证 |
| 双缓冲撕裂 | 原子交换两个缓冲指针 |

---

## 10. 多后端：现在只做 D3D11，但要留接缝

**决定（2026-12-06）：当前只实现 D3D11；D3D12 / Vulkan 通过同一套接缝后续接入。**

### 10.1 为什么不是一上来就三后端

- D3D11 已经跑通（实例化、深度、相机、DPI、显隐），代码量约 900 行；
- D3D12 光描述符堆/根签名/屏障就要再多 1000 行；
- Vulkan 在 Windows 上没有软件兜底，调试成本最高。

先把**一个**后端做扎实，比三个半成品有用。

### 10.2 接缝设计（现在就该守住）

后端差异必须收敛在 `render_d3d11.cpp` 内部，对外只有 `render_api.h` 那 11 个 `mr_*`：

```
render_api.h          稳定 C ABI，调用方只认它
   ├─ backend_d3d11.cpp    ← 现在
   ├─ backend_d3d12.cpp    ← 将来，同一组 mr_* 的另一种实现
   └─ backend_vulkan.cpp   ← 将来
```

新增后端时**不允许**改 `render_api.h` 的函数签名 —— 一旦改，宿主与探针都要跟着动，
"换后端不改上层"的承诺就失效了。

后端独有的概念（描述符、内存类型、同步）一律留在后端文件里，
通过 `mr_init` 里的设备选择或编译期开关切换。

### 10.3 三后端的差异清单（提前知道要处理什么）

| 项 | D3D11 | D3D12 | Vulkan |
|---|---|---|---|
| 实例缓冲上传 | `Map/Unmap` | 上传堆 + 命令列表 | staging buffer + barrier |
| 常量缓冲 | `Map` 即可 | 上传堆 | staging + barrier |
| 着色器 | HLSL + `D3DCompile` | HLSL + DXC | **SPIR-V**（需 glslang/DXC） |
| 矩阵布局 | `row_major` 声明 | 同 D3D11 | GLSL 习惯列主序，**注意转置** |
| 深度格式 | `D24_UNORM_S8` | 同 | `D32_SFLOAT_S8` |
| 软兜底 | WARP | WARP | 无 |

**最需要注意的是着色器**：Vulkan 要 SPIR-V，意味着着色器源码要么再维护一份 GLSL，
要么用 DXC 从 HLSL 编到 SPIR-V。**这条会决定将来是否把着色器抽成独立文件。**

### 10.4 现阶段不做的事

- 不做运行时后端选择（编译期二选一即可）
- 不抽着色器文件（D3D11 用内嵌字符串足够；等 Vulkan 落地再抽）
- 不做 D3D12（等实例数上到 1e5 再说，那时才需要间接绘制）

### 10.5 与窗口的关系

渲染器只认「窗口句柄 + 尺寸」，不关心窗口是怎么来的：

```
mr_init(void* hwnd, int w, int h)
```

- Windows：传 HWND（现在是子窗口，将来可能是独立窗口）
- 将来 Vulkan 在 Linux：签名要扩展成「native window handle + 类型枚举」，
  这是**唯一**预计会改 ABI 的地方，到时再一起改。
