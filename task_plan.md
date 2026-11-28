# Multifunctional-Physics — 任务规划

> MVS 工作室 · 多功能物理仿真平台
>
> 技术栈：**C++17 引擎 · Rust + Tauri v2 宿主 · TypeScript + Vue 3 界面**
> 架构细节见 [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md)。

## 项目概述

构建一个模块化的桌面物理仿真软件，涵盖经典力学、粒子系统、电磁学、
天体物理、热力学五大领域。GUI 交互 + 内嵌脚本控制台，2D/3D 并存可切换。
架构对标 MF-Mathematics。

- **平台**: Windows（后续 macOS/Linux）
- **定位**: 教育演示 + 科研精度通用工具
- **真值**: C++ 引擎里的 `World`；前端只做投影

---

## Phase 1：经典力学基础框架

### 1.1 三层骨架 + C ABI ✅
- [x] `api.h` / `api.cpp` — `function_exists` / `physics_call`
- [x] `mf_export.h` — 仅 DLL 目标定义 `MF_BUILD_DLL`
- [x] `registry.hpp/.cpp` — 注册表 + 分发
- [x] `json.hpp` — 零依赖 JSON（复用数学工程）
- [x] `api_helpers.h` — 参数提取 + 错误信封 + `require_finite`
- [x] `introspect_api.cpp` — `list_functions` / `physics_info`
- [x] `CMakeLists.txt` + `sources.txt` + `tools/build-*.bat`
- [x] `tests/test_contract.cpp` — 17/17 通过（含注册表 count 强断言）

### 1.2 Core 层 ⏳
- [x] `core/vec.hpp` — Vec2 / dot / cross / rotate / wrap_angle
- [x] `core/material.hpp` — 材质 + 6 种预设
- [x] `core/body.hpp` — Body / Shape / BodyKind
- [ ] `core/world.hpp` / `world.cpp` — 容器、step、快照/回滚
- [ ] `core/integrator.hpp` / `integrator.cpp` — Euler / SemiImplicit / Verlet / RK4
- [ ] `core/energy.hpp` — 守恒量诊断（能量/动量）

### 1.3 Force 层 ⏳
- [ ] `force/gravity.cpp` — 恒定重力 + 万有引力
- [ ] `force/spring.cpp` — 胡克定律（线性/非线性）
- [ ] `force/drag.cpp` — 线性 + 二次阻力
- [ ] `force/buoyancy.cpp` — 浮力
- [ ] `force/field.cpp` — 任意力场组合器

### 1.4 Collision 层 ⏳
- [ ] `collision/aabb.cpp` — 宽相位
- [ ] `collision/circle.cpp` — 圆-圆
- [ ] `collision/sat.cpp` — 分离轴（OBB）
- [ ] `collision/impulse.cpp` — 冲量求解（含摩擦）

### 1.5 Mechanics API 层 ⏳
- [ ] `mechanics_api.cpp` — 刚体动力学 action 注册
- [ ] `math_bridge.cpp` — 动态加载 `mf_mathematics.dll`

### 1.6 Rust 宿主 ✅
- [x] `Cargo.toml` — 锁死 tauri 2.12.1 / webview2-com 0.39.1 / windows 0.62.2
- [x] `build.rs` — 引擎 DLL + 前端 wwwroot 同步到 exe 同目录（缺失只警告）
- [x] `tauri.conf.json` — `create:false`，窗口由 main.rs 自建
- [x] `src/engine.rs` — DLL 加载 + 三级缓冲（4/16/64 MB）
- [x] `src/hostobject.rs` — 手写 IDispatch + ITypeInfo，同步桥
- [x] `src/handlers.rs` — `Dispatch` / `Ready` / `Version` / `FunctionExists` / `EngineInfo`
- [x] `src/main.rs` — 先注册再导航、虚拟主机、WebView2 数据目录兜底、6 秒看门狗
- [x] `src/logging.rs` — `logs/host.log` + 崩溃记录
- [x] 端到端验证：窗口渲染、`mf.Ready()`→true、`Dispatch` 返回引擎真实信封
- [ ] `DispatchJob` 异步通道（Phase 2 的离线仿真/参数扫描才需要）

### 1.7 前端（React 19 + Vite 6 + TS 5.9）⏳
- [x] `package.json` / `tsconfig.json` / `vite.config.ts`（`base:"./"`）
- [x] `src/lib/bridge.ts` — `engineCall`，永不 throw，信封形状校验
- [x] `src/lib/engine/types.ts` — 信封/快照类型 + `unknown` 安全窄化
- [x] `src/lib/engine/engineMap.ts` — 模式名 → action 唯一真源（10 个模式）
- [x] `src/lib/engine/selfCheck.ts` — 用 `list_functions` 双向对账
- [x] `src/components/Viewport2D.tsx` — Canvas 2D + 相机 + 缩放/平移/拾取
- [x] `src/components/Timeline.tsx` — 播放/暂停/单步/倍速
- [x] `src/components/PropertyPanel.tsx` — 只读属性（待 `world_set_body`）
- [x] `src/components/StatusBar.tsx` — 区分桥缺失/引擎不可达/未实现
- [x] `src/styles/app.css` — 亮暗双主题
- [x] 构建验证：`TSC_EXIT=0`，`vite build` 37 模块，`dist` 资源相对路径
- [ ] WebView2 内真实渲染验证（需 Rust 宿主跑起来后做）

### 1.8 预置场景 + 端到端验证 ⏳
- [ ] 场景 1：自由落体（能量守恒断言）
- [ ] 场景 2：单摆（周期误差 < 0.1%）
- [ ] 场景 3：弹性碰撞（动量 + 动能守恒）
- [ ] 场景 4：弹簧振子（总能量守恒）
- [ ] 场景 5：抛体运动（射程解析解对比）
- [ ] 启动 `mf-physics-host.exe` 端到端验证

---

## Phase 2：用户系统 + 网站集成 ⏳

- [ ] 复用 MF_User 登录/注册体系
- [ ] 网站下载页 + 试用限制
- [ ] 在线场景库 API

## Phase 3：粒子系统 + 天体物理 ⏳

- [ ] 粒子基础 + SPH 流体
- [ ] 布料仿真
- [ ] N 体引力 + 轨道力学（用 `Vec3` / `World3D`，不改造 `Vec2`）

## Phase 4：电磁学 + 热力学 + 3D ⏳

- [ ] 静电场 + 磁场 + 电路
- [ ] 热传导 + 气体定律
- [ ] 3D 视口（惯量张量 + 四元数）

---

## 架构原则

| 原则 | 说明 |
|------|------|
| World → Body → Force → Solver | 四层核心抽象 |
| JSON 信封 | `{isError, value}`，与数学引擎逐字一致 |
| 注册表模式 | `register_function` + 无外部引用的全局注册器 |
| `/WHOLEARCHIVE` | 静态库注册器不被丢弃的唯一保险 |
| 快照式返回 | 前端每帧拿全量状态，不用增量重放 |
| 确定性 | 同一 dt 序列 ⇒ 逐位相同轨迹 |
| sources.txt | 源文件清单单一真源，两条构建路径共用 |

---

> 最后更新: 2026-10-06（技术栈迁移后重写）
