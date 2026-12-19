# MF-Physics · Multifunctional-Physics

> MVS 知识库的物理仿真模块：**C++17 引擎 + Rust/Tauri 宿主 + React/TS 界面 + C++/ImGui 三维窗口**。
> 引擎是唯一真值，其余每一层都是它状态的投影。

**最后更新：2026-12-12**　·　更新约定见文末 §11

---

## 1. 它是什么

一个面向物理教学与演示的桌面仿真平台，目前覆盖：

- **平面运动**（二维刚体）：12 个演示模板、碰撞、摩擦、弹簧、绳/杆/铰链、滑轮、天花板
- **三维运动**：球 / 棱柱 / 地面，独立进程的原生 D3D11 窗口实时渲染
- **外部力程序**：用规则或表达式给物体施加自定义力

---

## 2. 四层架构

| 层 | 技术 | 产物 | 职责 | 绝对不做 |
|---|---|---|---|---|
| 引擎 | C++17 / MSVC | `mf_physics.dll` | 积分、碰撞、求力、约束、时间推进 | 不碰 UI / 文件 / 窗口 / 时钟 |
| 宿主 | Rust 2024 + Tauri v2 | `mf-physics-host.exe` | 加载 DLL、桥、窗口、日志 | 不做物理计算 |
| 界面 | React 19 + TS 5.9 + Vite 6 | `dist/` | 参数、绘制、交互 | 不做物理计算、不持有真值 |
| 三维窗口 | C++17 + Dear ImGui + D3D11 | `mf-view3d.exe` | 独立进程的三维视口与侧栏 | 不碰网页 |

**真值只有一个**：C++ 引擎里的 `World`（2D）与 `World3D`（3D）。

---

## 3. 目录结构

```
Multifunctional-Physics/
├── MF_Physics/                  C++ 引擎
│   ├── api.h / api.cpp          两个基础 C ABI
│   ├── mechanics_api.cpp        JSON 分发层 + world3d_* + force_program_*
│   ├── registry.hpp             注册表（/WHOLEARCHIVE 守门）
│   ├── json.hpp                 无依赖 JSON
│   ├── sources.txt              源文件清单（唯一真源）
│   ├── core/                    2D：vec / body / material / world / integrator
│   ├── core3d/                  3D：math3d（Vec3/Quat/Mat3）、world3d
│   ├── collision/  force/       2D 碰撞与受力
│   │   └── force_program.hpp    ★ 外部力程序：规则 + 表达式求值器
│   ├── compute/                 跨域地基：backend / SoA / 确定性归约 / 均匀网格
│   └── tests/                   契约 / 物理 / 3D / 计算层
├── MF_View3D/                   ★ 三维独立窗口（C++ + ImGui + D3D11）
│   ├── view3d.cpp               窗口、侧边栏、实例化渲染、相机
│   └── build/mf-view3d.exe      产物
├── third_party/imgui/           Dear ImGui 源码（vendored，非子模块）
├── MF_Render/                   早期 D3D11 渲染器（保留，不再是主线）
├── MF_Physics.Host.Rust/
│   ├── src/main.rs              窗口、装配、宿主对象方法表
│   ├── src/handlers.rs          webview2 宿主对象 + Open3DWindow
│   ├── src/render3d.rs          内嵌视口（已停用，代码保留）
│   └── build.rs                 产物同步
├── MF_UI/MFPhysics.UI.React/    React 前端
│   └── src/
│       ├── App.tsx              侧栏 / 工作页 / 面板
│       ├── components/          Viewport2D、属性、元件、添加物体…
│       ├── pages/               功能页（函数清单、引擎信息、三维运动）
│       └── lib/                 bridge / engineMap / scenarios / types
├── docs/
│   ├── ARCHITECTURE.md          架构唯一真源
│   └── RENDER3D.md              3D 渲染决策记录（含多后端接缝）
└── tools/
    ├── build-cl.bat             引擎 + 测试（直调 cl.exe）
    └── build-view3d.bat         三维窗口（vcvars64 + cl.exe）
```

---

## 4. 能力清单

### 4.1 平面运动（2D）

| 项 | 状态 |
|---|---|
| 形状 | 圆 / 方 / 三角形（可旋转）/**圆形内轨**（静止圆环，球只从内侧接触，内轨模型） |
| 碰撞 | 圆-圆、圆-多边形、多边形-多边形（SAT + 边裁剪，两点流形） |
| 受力 | 重力、法向、摩擦（由求解器冲量拆分，N ⊥ 真实接触面） |
| 材质 | steel / rubber / ice / wood / stone / foam |
| 元件 | 弹簧、绳（单向）、杆（双边）、铰链、滑轮、天花板 |
| 交互 | 拖拽、属性编辑、删除、点击选中看受力 |
| 场景 | 15 个模板（新增：竖直圆轨道、圆轨道最高点断开、木块+长木板） |
| 数据 | 逐帧记录并导出 CSV |

### 4.2 三维运动（3D）

| 项 | 状态 |
|---|---|
| 形状 | 球 / 长方体（棱柱） / 地面 |
| 转动 | 四元数姿态 + 三轴惯量张量 + 陀螺项 |
| 碰撞 | 球-球、球-盒（OBB）、盒-地面 |
| **盒-盒** | **未接入**：SAT 与顶点流形已实现，但叠放实测会压穿（见 §10） |
| 滚动阻力 | 已加角速度阻尼，球会自然停下 |
| 渲染 | 独立进程 + ImGui 侧栏 + 实例化（球与棱柱两套几何，按 kind 分流） |
| 相机 | 左键拖拽环绕、滚轮缩放、WASD 平移、Space/Shift 升降 |
| 高 DPI | 进程 per-monitor aware、交换链按客户区像素、字体与控件按 scale 缩放 |
| 视口跟随 | 窗口缩放时重建缓冲，视口与宽高比实时跟随 |

### 4.3 外部力程序

| 项 | 说明 |
|---|---|
| 力的类型 | `constant`（恒定）/ `expr`（公式）/ `drag`（−k·v） |
| 目标选择 | `all` / `shape`（按形状）/ `id`（按编号） |
| 表达式变量 | `t dt x y vx vy m id` |
| 表达式函数 | `sin cos tan sqrt abs exp log min max pow clamp` |
| 安全 | 除零返回 NaN、非有限结果整条丢弃、512 字符 / 1024 指令 / 48 深栈预算 |

---

## 5. 构建

```powershell
# 引擎 + 全部测试（受限环境可用，直调 cl.exe）
tools\build-cl.bat

# 三维独立窗口（vcvars64 + cl.exe，无 CMake、无包管理器）
tools\build-view3d.bat          # → MF_View3D\build\mf-view3d.exe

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

> ⚠ 已知环境陷阱见 `CLAUDE.md` §11。

---

## 6. 测试

```powershell
MF_Physics\build\bin\test_contract.exe     # 契约：注册表数量、ABI 信封
MF_Physics\build\bin\test_physics.exe      # 2D 物理 + 外部力程序
MF_Physics\build\bin\test_physics3d.exe    # 3D：惯量、碰撞、确定性
MF_Physics\build\bin\test_compute.exe      # 计算地基
```

**当前：** contract 17/17 · physics 78/78 · physics3d 22/22 · compute 39/39

---

## 7. 引擎 API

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

**动作数强断言**：`test_contract.cpp` 的 `kExpectedActionCount`（当前 **23**）。
新增 action 必须**有意识地** +1。

外部力程序示例：

```json
{"rules":[
  {"target":"all","kind":"drag","k":0.5},
  {"target":"id","id":2,"kind":"expr","ex":"-4*x-0.2*vx","ey":"-9.81"}
]}
```

---

## 8. 三维窗口要点

| 主题 | 结论 |
|---|---|
| 为什么独立进程 | WebView2 与原生画面无法可靠叠加（airspace）；嵌入还要额外处理 DPI、事件路由、跟随滚动 |
| 启动方式 | 网页按钮 → `mf.Open3DWindow()` → `Command::spawn` |
| 渲染 | 与 ImGui **共用同一个 D3D11 设备与交换链**，无第二个窗口 |
| 几何 | 立方体 + UV 球（半径 0.5，与棱柱缩放语义一致），按实例的 `kind` 分流两次绘制 |
| 相机 | 硬件按键轮询（`GetAsyncKeyState`），中文输入法激活时 WASD 仍有效 |
| 高 DPI | `SetProcessDpiAwarenessContext` + 交换链按客户区像素 + `ScaleAllSizes` |
| 窗口缩放 | `WM_SIZE` 重建缓冲，视口与宽高比读当前客户区尺寸 |
| 后端 | 当前只 D3D11；D3D12 / Vulkan 通过同一 `mr_*` ABI 接入（见 RENDER3D.md §10） |

---

## 9. 当前状态与已知缺口

### 可用

- 2D 全部功能（78 项测试）
- 3D 引擎 + `world3d_*`（22 项测试）
- 独立三维窗口：渲染、相机、高 DPI、窗口缩放、帧率显示
- 外部力程序：规则 + 表达式 + 2D 执行点
- 网页一键启动三维窗口

### 待解决

| 缺口 | 影响 |
|---|---|
| 盒-盒碰撞未接入 | 3D 里棱柱会穿过平台 |
| 外部力程序无前端 UI | 只能用 action 调用，用户看不见（阶段 4） |
| 三维窗口无单实例去重 | 点两次会有两个窗口、两份独立世界 |
| 3D 无法施加外力 | 力程序只接了 2D（阶段 3） |
| 主界面内嵌视口代码未删净 | `render3d.rs` 仍在，但主窗口已不再启动它 |
| 无 CCD | 高速小物体穿薄板 |

---

## 10. 关键决策记录

| 决策 | 理由 |
|---|---|
| 三维用独立进程而非嵌入 | airspace 无法绕过；嵌入的 DPI/事件/滚动成本都是跨界开销 |
| 三维窗口用 C++ + ImGui | 与引擎同语言、纯源码 vendored、不需要 CMake/包管理器，可与 ImGui 共享 D3D11 设备 |
| 外部力用受限求值器而非嵌脚本 | 零依赖、确定性可保证、预算可控、错误信息可翻译 |
| 盒-盒在定位前不接入 | 宁可显式缺失，不要静默错碰撞（实测顶盒 2.8 s 降到 y=−1.3） |

---

## 11. 更新约定

README **必须**与代码同步。以下任一情况发生时更新本文件：

| 触发 | 更新哪节 |
|---|---|
| 新增 / 删除 action | §7（含 `kExpectedActionCount`） |
| 新增模块或目录 | §3 |
| 新增演示模板、元件、力类型 | §4 |
| 渲染 / 窗口行为变化 | §8 |
| 构建或测试命令变化 | §5 / §6 |
| 缺口修复或新增缺口 | §9 |
| 任何时候 | §1 的"最后更新"日期 |

**自查**：`git diff --stat` 里出现 `MF_Physics/`、`MF_View3D/`、`MF_UI/` 的结构性改动时，README 应同时被修改。

---

## 12. 相关文档

- [`CLAUDE.md`](CLAUDE.md) —— Agent 宪法：技术栈、代码风格、错误契约、环境陷阱
- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) —— 架构唯一真源
- [`docs/RENDER3D.md`](docs/RENDER3D.md) —— 3D 渲染决策记录（含被否决方案与多后端接缝）

---

> 本项目的核心约定：**不静默失败**。
> `"未实现"` 必须显式报出；渲染器不报错但画面空白，一定是有东西被吞掉了。
