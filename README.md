# MF-Physics · Multifunctional-Physics

> MVS 知识库的物理仿真模块：**C++17 引擎 + Rust/Tauri 宿主 + React/TS 界面**。
> 引擎是唯一真值，界面每一帧都是它状态的投影。

**最后更新：2026-12-06**　·　更新约定见文末 §10

---

## 1. 它是什么

一个面向物理教学与演示的桌面仿真平台，目前覆盖：

- **平面运动**（二维刚体）：12 个演示模板、碰撞、摩擦、弹簧、绳/杆/铰链、滑轮、天花板
- **三维运动**：球 / 棱柱 / 地面，原生 D3D11 视口实时渲染

设计上刻意区分"引擎"与"渲染"：物理永远在 C++ 里算，界面只负责参数与显示。

---

## 2. 三层架构

| 层 | 技术 | 产物 | 职责 | 绝对不做 |
|---|---|---|---|---|
| 引擎 | C++17 / MSVC | `mf_physics.dll` | 积分、碰撞、求力、约束、时间推进 | 不碰 UI / 文件 / 窗口 / 时钟 |
| 渲染 | C++17 / D3D11 | `mf_render.dll` | 只认「实例缓冲 + 相机」 | 不碰物理与业务数据 |
| 宿主 | Rust 2024 + Tauri v2 | `mf-physics-host.exe` | 加载 DLL、桥、窗口、日志、帧循环 | 不做物理计算 |
| 界面 | React 19 + TS 5.9 + Vite 6 | `dist/` | 参数、绘制、交互 | 不做物理计算、不持有真值 |

**真值只有一个**：C++ 引擎里的 `World`（2D）与 `World3D`（3D）。

---

## 3. 目录结构

```
Multifunctional-Physics/
├── MF_Physics/                  C++ 引擎
│   ├── api.h / api.cpp          两个基础 C ABI（function_exists / physics_call）
│   ├── mechanics_api.cpp        JSON 分发层 + world3d_* + 两个扩展导出
│   ├── registry.hpp             注册表（/WHOLEARCHIVE 守门）
│   ├── json.hpp                 无依赖 JSON
│   ├── sources.txt              源文件清单（唯一真源）
│   ├── core/                    2D：vec / body / material / world / integrator
│   ├── collision/               2D：SAT、参考边裁剪、两点流形
│   ├── force/                   2D：受力分析
│   ├── core3d/                  3D：math3d（Vec3/Quat/Mat3）、world3d
│   ├── compute/                 跨域地基：backend / SoA / 确定性归约 / 均匀网格
│   └── tests/                   契约 / 物理 / 3D / 计算层 / 探针
├── MF_Render/                   D3D11 渲染器（独立 DLL）
│   ├── render_api.h             C ABI：init / resize / frame / camera / ray
│   ├── render_d3d11.cpp         实例化管线、深度、相机、调试三角形
│   └── mf_render.def            导出表（11 个 mr_*）
├── MF_Physics.Host.Rust/
│   ├── src/main.rs              窗口与装配
│   ├── src/engine.rs            引擎 FFI（LoadLibrary + Dispatch）
│   ├── src/handlers.rs          webview2 宿主对象
│   ├── src/render3d.rs          原生 3D 子窗口、相机、显隐、布局跟随
│   └── build.rs                 产物同步到 exe 目录
├── MF_UI/MFPhysics.UI.React/    React 前端
│   └── src/
│       ├── App.tsx              侧栏 / 工作页 / 面板
│       ├── components/          Viewport2D、属性、元件、添加物体…
│       ├── pages/               功能页（函数清单、引擎信息、三维运动）
│       └── lib/engine/          engineMap / scenarios / types / 自检
├── docs/
│   ├── ARCHITECTURE.md          架构唯一真源
│   └── RENDER3D.md              3D 渲染决策记录
└── tools/build-cl.bat           直调 cl.exe 的构建脚本
```

---

## 4. 能力清单

### 4.1 平面运动（2D）

| 项 | 状态 |
|---|---|
| 形状 | 圆 / 方 / 三角形（可旋转） |
| 碰撞 | 圆-圆、圆-多边形、多边形-多边形（SAT + 参考边/入射边裁剪，两点流形） |
| 受力 | 重力、法向支持力 N、摩擦力 f（由求解器冲量拆分，N ⊥ 真实接触面） |
| 材质 | steel / rubber / ice / wood / stone / foam（μs、μk、恢复系数、滚动阻力） |
| 元件 | 弹簧（折线）、绳（**单向**，只能受拉）、杆（双边）、铰链、滑轮、天花板 |
| 交互 | 拖拽（拖动期间不受力）、属性编辑、删除、点击选中看受力 |
| 场景 | 12 个模板（自由落体、抛体、多球、弹性碰撞、弹簧、单摆、斜面、天花板、弹簧吊挂、阿特伍德机、杆摆、铰链） |
| 数据 | 逐帧记录并导出 CSV |

### 4.2 三维运动（3D）

| 项 | 状态 |
|---|---|
| 形状 | 球 / 长方体（棱柱） / 地面与天花板 |
| 转动 | 四元数姿态 + **三轴惯量张量** + 陀螺项（不是标量近似） |
| 碰撞 | 球-球、球-盒（OBB）、盒-地面（8 顶点） |
| 盒-盒 | SAT 15 轴与顶点流形已实现，**未接入**（叠放有压穿 bug） |
| 渲染 | 原生 D3D11 子窗口，实例化（一 draw call 画完），透视/正交相机，鼠标轨道 |
| 交互 | 加球 / 加棱柱 / 播放 / 暂停 / 单步 / 重置；受力表逐体显示 |

---

## 5. 构建

```powershell
# 引擎 + 渲染器 + 全部测试（受限环境可用，直调 cl.exe）
tools\build-cl.bat

# 宿主
cd MF_Physics.Host.Rust
cargo build --offline

# 前端
cd MF_UI\MFPhysics.UI.React
node node_modules\typescript\bin\tsc --noEmit -p tsconfig.json
node node_modules\vite\bin\vite.js build
```

**前端改完必须同步**（否则宿主加载的是旧页面）：

```powershell
Copy-Item dist\* <宿主>\target\debug\wwwroot -Recurse -Force
```

> ⚠ 已知环境陷阱（MSBuild 静默挂起、`.bat` 必须 ASCII、npm 安装脚本被沙箱拒绝等）
> 见 `CLAUDE.md` §11。

---

## 6. 测试

```powershell
MF_Physics\build\bin\test_contract.exe     # 契约：注册表数量、ABI 信封
MF_Physics\build\bin\test_physics.exe      # 2D 物理：守恒量、碰撞、约束
MF_Physics\build\bin\test_physics3d.exe    # 3D：惯量、碰撞、确定性
MF_Physics\build\bin\test_compute.exe      # 计算地基：后端、归约、网格
MF_Physics\build\bin\probe_render.exe      # 渲染器：设备/实例/相机/拾取
```

**当前：** contract 17/17 · physics 69/69 · physics3d 22/22 · compute 39/39

---

## 7. 引擎 API

引擎只暴露两个基础 ABI，另有三个**有意的破例**（都为数据直通）：

```c
bool function_exists(const char* name);
int  physics_call(const char* name, const char* args_json, char* out, int out_size);

/* 破例 1：三维实例直通渲染器（16 float/实例） */
int  world3d_fill_instances(float* out, int capacity_floats);

/* 破例 2：取前端上报的三维视口矩形 [x, y, w, h, visible] */
int  world3d_get_viewport(float* out);
```

**返回值约定**：`{"isError":false,"value":...}` / `{"isError":true,"value":"中文原因"}`。
`isError:false` **不等于**可用 —— `"未实现"` 也是 `isError:false`。

**动作数上限有强断言**：`test_contract.cpp` 的 `kExpectedActionCount`（当前 **20**）。
新增 action 必须**有意识地** +1，否则 `/WHOLEARCHIVE` 失效时会静默少注册，
DLL 照常加载、`function_exists` 照常可调，只有 count 会掉。

---

## 8. 3D 渲染要点

| 主题 | 结论 |
|---|---|
| 路线 | C++ + D3D11 独立 DLL，与 WebView2 **并排/覆盖**，不叠加（Windows airspace 限制） |
| 数据通路 | 前端量矩形 → 引擎存 → 宿主每 5 帧读 → `SetWindowPos`；实例缓冲经 C ABI 直写 |
| **DPI** | DOM 是逻辑像素、Win32 是物理像素，125% 下差 1.25 倍。**所有坐标都要 `scale_i(v, dpi)`** |
| **矩阵** | HLSL 常量缓冲**默认列主序**，DirectXMath 是行主序 → cbuffer 必须写 `row_major` |
| 显隐 | 引擎 `world3d_ui` / `world3d_viewport` 的 visible 决定；子窗口创建时**不带** `WS_VISIBLE` |
| 调试 | `MF_3D_DEBUG=1` 画全屏洋红三角形 —— 用来分清"矩阵问题"还是"管线问题" |
| 后端 | **当前只有 D3D11**；D3D12 / Vulkan 通过 `mr_*` 同一套 C ABI 接入，换后端不改上层。详见 RENDER3D.md §10 |

决策全文见 [`docs/RENDER3D.md`](docs/RENDER3D.md)。

---

## 9. 当前状态与已知缺口

### 可用

- 2D 全部功能（69 项测试）
- 3D 引擎 + 5 个 `world3d_*` action（22 项测试）
- 原生 3D 视口：实例化渲染、相机、鼠标轨道、按维度显隐
- 前端可驱动 3D 场景（加球/加棱柱/播放/单步）并回显

### 待解决

| 缺口 | 影响 |
|---|---|
| 球体用立方体几何渲染 | 视觉上"球不是球" |
| 盒-盒碰撞未接入 | 3D 里盒子会互相穿过 |
| 视口跟随滚动未验证 | 滚动后可能错位 |
| WebView2 未缩到左侧 | 视口覆盖网页，而非并排 |
| 无 CCD | 高速小物体穿薄板 |
| 数学引擎未接入 | 解析解对比、批量拟合仍缺 |

---

## 10. 更新约定

README **必须**与代码同步。以下任一情况发生时更新本文件：

| 触发 | 更新哪节 |
|---|---|
| 新增 / 删除 action | §7（含 `kExpectedActionCount`） |
| 新增模块或目录 | §3 |
| 新增演示模板或元件 | §4 |
| 渲染行为变化 | §8 |
| 构建或测试命令变化 | §5 / §6 |
| 缺口修复或新增缺口 | §9 |
| 任何时候 | §1 的"最后更新"日期 |

**提交时自查**：`git diff --stat` 里若出现 `MF_Physics/`、`MF_Render/`、`MF_UI/` 的结构性改动，
README 应同时被修改。

---

## 11. 相关文档

- [`CLAUDE.md`](CLAUDE.md) —— Agent 宪法：技术栈、代码风格、错误契约、环境陷阱
- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) —— 架构唯一真源
- [`docs/RENDER3D.md`](docs/RENDER3D.md) —— 3D 渲染决策记录（含被否决方案与理由）

---

> 本项目的核心约定：**不静默失败**。
> `"未实现"` 必须显式报出；渲染器不报错但画面空白，一定是有东西被吞掉了。
