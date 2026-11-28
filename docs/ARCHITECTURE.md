# Multifunctional-Physics — 架构设计

> 技术栈：**C++17 物理引擎** · **Rust + Tauri v2 宿主** · **React 19 + TypeScript 界面**
>
> 本文是唯一真源。凡与 `task_plan.md` / `findings.md` 冲突，以本文为准
> （那两份文件记录的是已废弃的 Python/PySide6 方案）。

---

## 0. 与 MF-Mathematics 的关系

同族产品，**同一套三层骨架**：

| 层 | MF-Mathematics | Multifunctional-Physics |
|---|---|---|
| 引擎 | `MF_Mathematics/` → `mf_mathematics.dll` | `MF_Physics/` → `mf_physics.dll` |
| 宿主 | `MFMath.Host.Rust/` | `MF_Physics.Host.Rust/` |
| 前端 | `MF_UI/MFMath.UI.Vue/` | `MF_UI/MFPhysics.UI.React/` |

**相同**：C ABI 形状、注册表模式、JSON 信封、Rust FFI 加载方式、Tauri 配置形状。
**不同**：物理引擎有**状态**（World 跨调用存活），数学引擎是纯函数。
这条差异决定了 §5 与 §7。

---

## 1. 三层职责边界

| 层 | 负责 | 绝对不做 |
|---|---|---|
| C++ 引擎 | 物理积分、碰撞检测、求力、约束求解、时间推进 | 不碰 UI、不碰文件、不碰网络 |
| Rust 宿主 | 加载 DLL、同步/异步桥、日志、窗口、文件对话框、更新 | 不做任何物理计算 |
| TS 前端 | 参数构造、绘图、交互、视图状态 | 不做物理计算、不持有真值 |

真值只有一个：**C++ 引擎里的 World**。前端画的每一帧都是引擎状态的投影。

---

## 2. C++ 引擎（`MF_Physics/`）

### 2.1 两个 C ABI

`api.h` 是**唯一导出面**，与数学引擎保持同一形状：

```c
// 注册表里是否存在该 action
bool function_exists(const char* name);

// 以 JSON 调用；返回写入字节数（不含 '\0'），缓冲区不足或参数非法返回 -1
int physics_call(const char* name, const char* args_json,
                 char* out_buffer, int out_size);
```

`mf_export.h` 与数学引擎逐字相同：只有定义 `MF_BUILD_DLL` 的目标才 `dllexport`。
域内头文件**一律不用** `MF_API`，于是导出面恰好这两个符号，
内部签名可以自由重构而不牵动 ABI。

### 2.2 JSON 信封

与数学引擎逐字一致，前端与 Rust 层因此可以共用同一套解析代码：

| 情形 | `isError` | `value` |
|---|---|---|
| 正常 | `false` | 数字 / 数组 / 对象 |
| 未实现 | `false` | 字符串 `"未实现"` |
| 参数缺失/类型不符/解析失败 | `true` | 中文原因 |
| action 不存在 | `true` | `"未找到函数: <name>"` |

`isError:false` ≠ 结果可用：`"未实现"` 也是 `isError:false`。

### 2.3 注册表

`registry.{hpp,cpp}`：`unordered_map<string, Handler>`，Meyers 单例，
handler 签名 `std::function<std::string(const std::string&)>`。

每个 `*_api.cpp` 末尾放一个无外部引用的全局注册器：

```cpp
namespace {
struct Registrar {
    Registrar() { mf::register_module_xxx(); }
};
const Registrar g_xxx_registrar;
}  // namespace
```

**CMake 必须 `/WHOLEARCHIVE` 静态库**，否则这些 .obj 被链接器丢弃，
DLL 照常加载、`function_exists` 照常可调，但每个 action 都返回
"未找到函数" —— 而且是**静默失效**。守门测试：`list_functions` 的 `count`
必须等于编译期登记数。

### 2.4 目录分层

```
MF_Physics/
├── CMakeLists.txt
├── mf_export.h          DLL 导出宏
├── api.h / api.cpp      两个 C ABI（唯一 dllexport 目标）
├── registry.hpp/.cpp    注册表
├── json.hpp             无依赖 JSON（复用数学工程同一份）
├── core/
│   ├── vec.hpp          Vec2 / Vec3 / Mat3 / Quat（自研，无外部依赖）
│   ├── body.hpp         Body：质量、惯量、位姿、速度、冲量累计
│   ├── material.hpp     材质：密度、摩擦、恢复系数 + 6 种预设
│   ├── world.hpp/.cpp   World：容器、step()、弹簧/约束、碰撞、受力分解
│   └── integrator.hpp   Euler / SemiImplicit / Verlet / RK4（头文件内联）
├── force/forces.hpp     基础受力分解（重力 / 阻尼 / 支持力 / 摩擦）
├── collision/collision.hpp  圆-圆窄相位 + 冲量求解
├── mechanics_api.cpp    世界与刚体的 JSON 分发层（11 个 action）
├── celestial/           N 体（Phase 3）
├── electromagnetism/    Phase 4
├── thermodynamics/      Phase 4
└── tests/               C++ 契约测试（contract 17 + physics 26）
```

**Phase 1–3 零外部依赖**：不引 Eigen、不引 Bullet。理由同 `findings.md` ADR-2
（教育透明性），但改为 C++ 后性能足够，不再需要 Numba 兜底。
Phase 4 若真需要大规模线性代数，再引 Eigen 或委托数学引擎。

### 2.5 数值内核约定

- 全部用 `double`，不用 `float`。
- 固定步长：引擎接受 `dt`，**不信任**调用方传上来的墙钟时间。
- `step` 内部按 `sub_steps` 细分，累加器留余量，保证同一输入序列得到逐位相同结果。
- 位置单位一律 **米 / 千克 / 秒**，角度一律**弧度**（`degrees` 只在 UI 层转换）。

---

## 3. Rust 宿主（`MF_Physics.Host.Rust/`）

Tauri 2.12.1 + WebView2。`src/engine.rs` 与数学工程**只差一个文件名和两个符号名**
（`mf_mathematics.dll`/`math_call` → `mf_physics.dll`/`physics_call`）：

```rust
const BUF_SIZES: [usize; 3] = [4 << 20, 16 << 20, 64 << 20];
type FnExists = unsafe extern "C" fn(*const c_char) -> bool;
type FnCall   = unsafe extern "C" fn(*const c_char, *const c_char, *mut c_char, c_int) -> c_int;
```

| 文件 | 职责 |
|---|---|
| `main.rs` | Tauri 启动、窗口、WebView2 注入、虚拟主机、数据目录兜底 |
| `engine.rs` | DLL 加载 + 三级缓冲 + `call_json` |
| `hostobject.rs` | 手写 `IDispatch`，`AddHostObjectToScript` 同步桥 |
| `handlers.rs` | `mf` 桥的方法实现 |
| `logging.rs` | `logs/host.log`，超 2 MB 滚一代 |

### 3.1 宿主对象 `mf` 的方法表（v0.1）

| 方法 | 返回 | 用途 |
|---|---|---|
| `Dispatch(name, argsJson)` | 引擎原始信封字符串 | **唯一计算入口** |
| `Ready()` | bool | 引擎是否加载成功 |
| `Version()` | string | 宿主版本（不是引擎版本） |
| `FunctionExists(name)` | bool | 只查注册表，不执行 |
| `EngineInfo()` | JSON | DLL 路径 + 加载状态 + 失败原因 |

`Dispatch` 返回的是**引擎的原始信封字符串**，宿主不做任何包装或美化 ——
多一层包装就多一处"到底是谁报的错"的歧义。

### 3.2 启动顺序（顺序错了就是"界面打不开引擎"的经典故障）

1. 建窗口，起始页 `about:blank`，先 `visible(false)`；
2. `with_webview` 里：设底色 → 映射虚拟主机 → **注册宿主对象** → `Navigate` 到首页；
3. 页面 `Finished` 且不是 `about:` 时才 `show()`；另有 6 秒看门狗强制显示，
   否则页面加载失败会让用户以为程序没启动。

**先注册、后导航**：反过来页面首帧就可能去调 `mf.Dispatch` 而对象还没挂上。

### 3.3 异步通道（`DispatchJob`）尚未实现

同步调用会占住渲染进程主线程。物理仿真按帧推进、**每帧一次 `Dispatch`**，
单次开销远低于一次网格计算，故帧循环走同步通道就够。
`DispatchJob` 要留给 Phase 2 的"长时间离线仿真 / 参数扫描"，**用到再加，不预留**。

---

## 4. 前端（`MF_UI/MFPhysics.UI.React/`）

**React 19 + Vite 6 + TS 5.9**。纯 React，不做框架混装 ——
数学工程之所以 Vue/React 共存，是因为绘图页有历史包袱；新项目没有。

| 目录 | 内容 |
|---|---|
| `src/lib/bridge.ts` | `hostObjects.sync.mf.Dispatch` 取值 + `engineCall`，异常一律包成 `{isError:true}` |
| `src/lib/engine/engineMap.ts` | 中文模式名 → `{fn, group, args}`，**唯一真源** |
| `src/lib/engine/selfCheck.ts` | 启动时用 `list_functions` 与 `engineMap` 对账 |
| `src/lib/engine/types.ts` | 信封 / 快照的类型与 `unknown` 安全窄化 |
| `src/components/Viewport2D.tsx` | Canvas 2D 绘制 + 相机变换 + 拾取 |
| `src/components/Timeline.tsx` | 播放/暂停/单步/倍速 |
| `src/components/PropertyPanel.tsx` | 选中刚体的属性（只读，待 `world_set_body`） |
| `src/components/StatusBar.tsx` | 区分"桥未注入 / 引擎不可达 / action 未实现" |

### 4.1 三个硬性约束

1. **`engineCall` 永不 throw**。异常逃进 React 会变成整页白屏，
   而白屏是最难定位的失败方式。全部包成信封。
2. **`base: "./"`**。宿主经 WebView2 虚拟主机加载 `dist`，
   绝对路径 `/assets/...` 会 404 → 白屏。
3. **`tsconfig.json` 的 `include` 只含 `src`**。`vite.config.ts` 在 Node 里跑，
   一旦被诱导 `import "node:url"`（做路径别名时几乎必用），而项目没装
   `@types/node`，类型检查就会多出一条永远为红的 TS2307 ——
   一条永远失败的检查等于没有检查。因此本项目的 `vite.config.ts`
   刻意不 import 任何 node 内置模块，也就不需要路径别名。

### 4.2 渲染与帧循环

**2D 选 Canvas 而非 SVG**：视口每帧全量重绘，SVG 要靠 DOM 节点 diff，
几百刚体时节点树比较的开销会超过物理计算本身。

`requestAnimationFrame` **只决定"何时发下一次 `world_step`"**，
物理步长由用户选的 `dt` 决定，引擎再按 `substeps` 细分。
用 rAF 时间戳驱动物理会把帧率波动直接变成物理时间波动，
同一场景跑两次结果不同 —— 可复现性就没了。

`elapsed` 必须夹上限（本项目取 0.25 s），单帧步数也必须夹上限（8 步）：
切回后台标签页时 `elapsed` 可达数秒，不夹会让一次循环推进上千步直接卡死。

### 4.3 视口布局与交互

```
┌──────────────────────── 视口（Canvas）────────────────────────┐
│ ┄┄┄┄┄┄┄┄┄┄┄ 放置区（地面以上，整个视口）┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄│
│ ┆                                                          ┆ │
│ ┆        ●        ●            ●                           ┆ │
│ ┆              ●         ●            ●                    ┆ │
│ ┆        ●                              ●                  ┆ │
│ ┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄ │
│ ▓▓▓▓▓▓▓▓▓▓▓▓▓▓▓▓ 地面 y=0（实线 + 斜线填充）▓▓▓▓▓▓▓▓▓▓▓▓▓▓ │
└──────────────────────────────────────────────────────────────┘
```

- **放置区就是半平面 `y > ground.y`**，横向与向上都没有边界。
  画法上只在视口的**上/左/右三条边**画虚线框、底边留空 ——
  底边由地面线本身充当。这样表达的是"从地面往上的整片区域"，
  而不是一个闭合的小方框；缩放/平移到任何位置都能放。
  早期版本画过一个固定世界坐标的方框（x ∈ [-9,9]、顶边 y=8），
  结果是框外明明也在地面之上却放不了，而用户无从知道边界在哪。
- **地面**位置来自引擎快照的 `ground.y`，不是前端常量 —— 改地面高度只改引擎；
  放置区边界随之自动改变。
- **单击**物体 = 选中；**双击**地面以上任意位置 = 投放一个球。
  早期版本是"空白处单击即投放"，实测问题很明确：想点中球却差几像素时，
  会悄悄多造一个球，且新球与原球重叠（还没有球间碰撞），
  用户看到的是"球叠在一起了而我什么都没点"。
- 投放时 y 会夹到 `ground.y + radius` 之上：否则球心低于半径时
  **生成即嵌进地面**，下一帧被弹起，看起来像凭空跳了一下。

### 4.4 受力分析（界面侧的唯一职责是"画"）

数据**完全来自引擎**：`world_state` 返回的每个刚体都带 `forces` 数组
（`{name, label, fx, fy, magnitude}`）与 `net` 合力。
前端不重新推理任何力 —— 否则会出现"箭头画的和实际驱动运动的不一致"。

绘制规则：

| 项 | 做法 | 理由 |
|---|---|---|
| 起点 | 刚体质心（画十字标出） | 与受力分析图的惯例一致 |
| 长度 | 以**本帧最大的力**归一化到 96 px | 固定比例时 1 N 的箭头只有 1 px 看不见；归一化后**相对大小**仍一目了然 |
| 合力 | 虚线，单独配色 | 容易与分力区分 |
| 颜色 | 重力红 / 支持力蓝 / 摩擦橙 / 阻力灰 | 与右侧面板的色点一一对应 |

原地复现：`assets/screenshots/force-analysis.png`。

### 4.5 相机变换

世界坐标 x 右 / y 上、单位米；屏幕坐标 x 右 / y 下、单位像素。
**y 轴只在一个地方翻转**（`worldToScreen`），别在别处再翻一次 ——
两次翻转会互相抵消，表现为"鼠标点选总是偏到相反一侧"。

滚轮缩放以光标为锚点：先算光标处的世界坐标，缩放后反解新的中心，
否则缩放时场景会往角落飘。

---

## 5. 数据流（一次帧推进）

```
用户拖动参数
   ↓
PropertyPanel 更新本地视图状态
   ↓
bridge.engineCall("world_set_body", {...})      // 只传改动
   ↓  (chrome.webview.hostObjects.sync.mf.Dispatch)
Rust handlers::Dispatch
   ↓  (engine.rs call_json，4 MB 缓冲，不足则升级)
physics_call("world_set_body", argsJson, buf, size)
   ↓  (registry::dispatch)
C++ handler → World 里的 Body 被改写
   ↓  返回 {"isError":false,"value":{"ok":true}}
────────────────────────────────────────────────
每帧：
bridge.engineCall("world_step", {"dt":0.016})
   ↓
C++ World::step()  → 返回 {"bodies":[{id,x,y,vx,vy,angle},...]}
   ↓
Viewport2D 用这份数组重绘（不缓存物理量）
```

**引擎返回的是全量快照而不是增量**：物理系统的增量在数值上不稳定，
用增量重放会累积漂移；快照每帧覆盖，前端永远与引擎一致。

---

## 6. 与数学引擎的分工

`mf_mathematics.dll`（424 个 action）**运行时动态加载**，不建立链接期依赖：

```cpp
// MF_Physics/math_bridge.cpp
HMODULE h = LoadLibraryW(L"mf_mathematics.dll");   // 与 mf_physics.dll 同目录
auto call = (MathCall)GetProcAddress(h, "math_call");
// 拿不到就返回 nullptr，调用方降级到内置实现
```

| 场景 | 谁算 | 理由 |
|---|---|---|
| 每帧积分（位置/速度） | **C++ 自研积分器** | 每帧调用 DLL 的 JSON 往返开销不可接受 |
| 碰撞检测/冲量求解 | **C++** | 纯几何，无符号运算 |
| 解析式求导（力的导数、能量梯度） | **数学引擎** `diff_at` / `diff` | 符号能力 |
| 数值积分（功、通量、面积） | **数学引擎** `integrate_numeric` / `simpson_rule` | 已验证 |
| 解约束方程 / 求平衡点 | **数学引擎** `solve_sym` / `solve_quadratic` | 符号能力 |
| 惯量张量特征值 | **数学引擎** `eigenvalues` | 自研不划算 |
| 曲线拟合（实验数据） | **数学引擎** `least_squares_fit` | 已验证 |

**降级契约**：数学引擎缺失时，`math_bridge` 返回 `nullptr`，
相关 action 返回 `{"isError":true,"value":"数学引擎不可用：<原因>"}`，
**不得静默返回 0**。仿真主循环不依赖数学引擎，缺它也能跑。

---

## 7. 帧循环与确定性

- `dt` 由前端给出（默认 `0.016`），引擎按 `sub_steps` 细分。
- 引擎内部用 `long long step_index` 计数，`state_at(step_index)` 可回放。
- 同一 `dt` 序列 + 同一初始状态 ⇒ 逐位相同轨迹。这是可复现的前提，
  也是"研究精度"定位的技术基础。
- 前端**不允许**用自己的 `requestAnimationFrame` 时间去驱动物理，
  只用它决定"什么时候发下一次 `world_step`"。

---

## 8. 构建链

```powershell
# ① 引擎
cmake -S MF_Physics -B MF_Physics/build -G "Visual Studio 17 2022" -A x64
cmake --build MF_Physics/build --config Release
#   → MF_Physics/build/bin/mf_physics.dll

# ② 前端
cd MF_UI/MFPhysics.UI.React
npm ci
npm run build          # → dist/

# ③ 宿主（把 ① 的 dll 拷到 exe 同目录）
cd MF_Physics.Host.Rust
cargo build --release
```

`tauri.conf.json` 的 `frontendDist` 指向 `../MF_UI/MFPhysics.UI.Vue/dist`，
`decorations: false` + `create: false`（窗口由 `main.rs` 自己建，与数学工程一致）。

---

## 9. Phase 映射

| Phase | 内容 | 状态 |
|---|---|---|
| 1.1 | 三层骨架 + 两个 C ABI + 注册表 + CMake | ⏳ |
| 1.2 | core：vec/body/material/world/integrator | ⏳ |
| 1.3 | force：gravity/spring/drag/buoyancy/field | ⏳ |
| 1.4 | collision：aabb/circle/sat/impulse | ⏳ |
| 1.5 | Rust 宿主 + 前端视口 + 时间轴 | ⏳ |
| 1.6 | 五个预置场景 + 端到端验证 | ⏳ |
| 2 | 用户系统 + 网站集成 | ⏳ |
| 3 | 粒子 / SPH / 布料 / N 体 | ⏳ |
| 4 | 电磁 / 热力学 / 3D | ⏳ |

---

> 最后更新: 2026-10-06 · 技术栈由 Python/PySide6 迁移至 C++/Rust/TS
