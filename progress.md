# Multifunctional-Physics — 进度日志

> 按日期记录每次会话的关键产出和状态。

---

## 2026-10-06 — 技术栈迁移 + Phase 1.1 完成

### 迁移动因
用户指定技术栈由 **Python + PySide6** 改为 **C++ + Rust + JS/TS**，
对标 `Multifunctional-Mathematics-v2.0` 的三层结构。

### 产出

**架构真源**
- `docs/ARCHITECTURE.md` — 三层结构、C ABI 契约、数据流、数学引擎分工、
  帧循环与确定性、构建链、Phase 映射
- `CLAUDE.md` — 重写为 C++/Rust/TS 宪法，含「已知环境陷阱」一节
- `.gitignore` — 覆盖 build/target/node_modules/dist 与 C++ 中间件

**C++ 引擎（Phase 1.1 全部完成）**
- `api.h` / `api.cpp` — 两个 C ABI：`function_exists` / `physics_call`，
  与数学引擎 `function_exists` / `math_call` 同形状
- `mf_export.h` — 导出宏，仅 DLL 目标定义 `MF_BUILD_DLL`
- `registry.hpp` / `registry.cpp` — 注册表（Meyers 单例）
- `json.hpp` — 复用数学工程同一份（17 KB，零依赖）
- `api_helpers.h` — 参数提取 + `arg_error` + `require_finite` + `make_handler`
- `introspect_api.cpp` — `list_functions` / `physics_info`
- `core/vec.hpp` — `Vec2` 与几何基元（自研，零依赖）
- `core/material.hpp` — 材质 + 6 种预设
- `core/body.hpp` — `Body`（派生量现算，不存 `inv_mass`）
- `CMakeLists.txt` + `sources.txt` — 源文件清单单一真源

**构建工具**
- `tools/build-cl.bat` — 直调 `cl.exe`（绕过 MSBuild/Ninja 的命名管道限制）
- `tools/build-engine.bat` — CMake + Ninja 路径（正常桌面环境用）

**测试**
- `tests/test_contract.cpp` — **17/17 通过**，含 ABI 空指针、缓冲不足、
  未知 action、注册表数量强断言
- `tests/probe_call.cpp` — 通用调用探针

### 验证结果
```
test_contract: 17 通过, 0 失败
probe list_functions  → {"isError":false,"value":{"count":2,...}}
probe physics_info    → version 0.1.0, phase 1.1, 单位/坐标/确定性均正确
probe unknown         → {"isError":true,"value":"未找到函数: no_such"}
```

### 归档
- `legacy_python/` — 用户手写的 `physics_object.py` / `units.py` /
  `config_manager.py` 移入此处（未删除，可从 git 与目录取回）
- 删除 `requirements.txt`、空的 Python 包目录

### 状态
- Phase 1.1 ✅ | Phase 1.2 ⏳（`core/` 只剩 world / integrator 未写）
- 下一步：`core/world.{hpp,cpp}` + `core/integrator.{hpp,cpp}` + `mechanics_api.cpp`

### 关键决策
- 物理引擎**有状态**（World 跨调用存活），数学引擎是纯函数 —— 这是两者
  架构上的根本差异，决定了快照式返回与帧循环设计
- 2D 先行，`Vec2` 而非 `Vec3+z=0`（二维转动是标量，三维是伪向量，
  硬统一到 Phase 4 会撞墙）
- 数学引擎运行时 `LoadLibraryW` 动态加载，不建链接期依赖
- 沙箱内构建必须直调 `cl.exe`；CMake 两条路径共用 `sources.txt`

---

## 2026-10-06（续）— 前端改为 React，Phase 1.7 骨架完成

### 决策
用户指定前端用 **React**（原文档写的是 Vue）。已全文改为
React 19 + Vite 6 + TS 5.9，**纯 React 不混装**
（数学工程 Vue/React 共存是绘图页的历史包袱，新项目没有）。

### 产出 `MF_UI/MFPhysics.UI.React/`
- `package.json` / `tsconfig.json` / `vite.config.ts` / `index.html`
- `src/lib/bridge.ts` — `engineCall` 永不 throw；信封形状校验；
  宿主缺失属**环境状态**而非错误
- `src/lib/engine/types.ts` — 信封与快照类型 + `unknown` 安全窄化
- `src/lib/engine/engineMap.ts` — 10 个模式的唯一真源
- `src/lib/engine/selfCheck.ts` — 启动用 `list_functions` 对账，
  界面可选模式由**引擎真实注册集**驱动
- `src/components/Viewport2D.tsx` — Canvas 2D、相机变换、滚轮锚点缩放、
  拖拽平移、点选拾取、速度矢量
- `src/components/Timeline.tsx` — 播放/单步/重置、dt、子步、倍速
- `src/components/PropertyPanel.tsx` — 只读属性 + 明确标注为何不假装可编辑
- `src/components/StatusBar.tsx` — 区分「桥未注入 / 引擎不可达 / action 未实现」
- `src/styles/app.css` — Grid 布局 + 亮暗双主题
- `src/main.tsx` — 错误边界（避免白屏）

### 验证
```
tsc --noEmit            → TSC_EXIT=0（零类型错误）
vite build              → 37 modules transformed，656ms
dist/index.html         → 资源为 ./assets/ 相对路径（base "./" 生效）
静态服务 + HTTP GET     → 200
```

### 环境坑（已记入 CLAUDE.md §11）
- `npm install` 写用户目录缓存在沙箱被拒 → `--cache <工作区内>`
- npm 安装脚本 `spawn` 被拒 → `--ignore-scripts`
- esbuild 的 `vite build` 必须 spawn 子进程（stdio 管道）→ 受限环境无法绕过，
  已在提权下完成构建验证

### 未完成
- WebView2 内真实渲染验证（要等 Rust 宿主先跑起来）
- 浏览器工具无法拿到 `tab_id`，本轮未能截图验证渲染

---

## 2026-10-06（续二）— Rust 宿主完成，三层端到端打通

### 产出 `MF_Physics.Host.Rust/`
- `Cargo.toml` — **锁死** tauri 2.12.1 / webview2-com 0.39.1 / windows 0.62.2。
  这三个必须成组锁定：`PlatformWebview::controller()` 的返回类型必须与 Tauri
  依赖的 webview2-com 是同一个 crate 版本，否则同一个 COM 接口变成两个不相干的
  类型，编译期报 `expected ICoreWebView2Controller, found ICoreWebView2Controller`。
- `build.rs` — 把 `mf_physics.dll` 与前端 `dist` 同步到 exe 同目录；**缺了只警告**，
  保证干净机器上也能 `cargo build` 出一个能起窗口的宿主。
- `src/hostobject.rs` — 手写 `IDispatch`（IUnknown 3 + IDispatch 4 槽位）+ 由方法表
  生成的 `ITypeInfo`。三条继承自数学工程的实测结论写在文件头。
- `src/engine.rs` — 与数学工程只差 DLL 名与第二个符号名。
- `src/handlers.rs` — `Dispatch` / `Ready` / `Version` / `FunctionExists` / `EngineInfo`。
- `src/main.rs` — 先注册宿主对象、再导航；WebView2 数据目录三级兜底。
- `src/logging.rs` — `logs/host.log`（超 2 MB 滚一代）+ `logs/crash.log`。
- `tools/build-host.bat`、`tools/cdp-eval.mjs`（CDP 求值诊断工具）。

### 端到端验证（截图确认）
```
窗口标题        MF-Physics，WebView2 内完整渲染
日志            宿主对象 mf 已注册（5 个方法）/ 虚拟主机映射 / 导航成功
页面自检        状态栏「引擎可达 · 0.1.0 · 2 个 action」
mf.Ready()      true
mf.Dispatch()   {"isError":false,"value":{"count":2,...}}
点「运行」      右栏原样显示引擎返回的 physics_info 信封
```

### 本轮踩到并修掉的两个坑

**① WebView2 同步代理的 `typeof` 是 `"function"`，不是 `"object"`**
前端 `bridge.ts` 原本写 `if (typeof mf !== "object") return null`，于是桥明明可用
却被判成"未注入" —— 界面显示「引擎桥未注入」，而宿主日志一切正常。
症状极具误导性：看起来像宿主没注册，实际是前端判据错了。
CDP 求值证据：`{"chrome":"object","webview":"object","hostObjects":"function","mf":"function"}`。

**② WebView2 数据目录必须显式指定**
不指定时 WebView2 自己挑位置（多在 `%LOCALAPPDATA%`），而从工作区内的
`target\debug` 启动的进程往往**只能写自己所在的工作区**，创建失败 → 窗口创建时
抛 `拒绝访问 (os error 5)`，整个宿主起不来。现改为三级兜底：
环境变量 → `%LOCALAPPDATA%\MFPhysics\webview2` → exe 同目录 `EBWebView`。

### 构建备忘
`cargo build` 联网拉稀疏索引会**静默卡死**（十几分钟 CPU 只有 1.6 秒）。
`cargo generate-lockfile --offline` 能成功锁定 406 个包（本地缓存齐全），
之后 `cargo build --offline` 正常，增量 5.47 秒。

---

## 历史（已作废）

> ⚠ 以下记录属于**已废弃的 Python 方案**，与当前代码库不符，仅作溯源保留。

### 2026-07-22 — Python 原型启动（已作废）
- 曾声称「Core 层 7 个模块完成、9/9 self_test 通过」，但提交 `a008559`
  「移除多写的代码文件」已将这些模块全部删除
- 之后 `physics_object.py` / `units.py` 为用户手写，现存于 `legacy_python/`
- 教训：**不要一次性批量生成整个层**。改为一次一个文件、逐个验证。

---

> 下次会话：实现 `World` 与积分器，跑通「自由落体 + 能量守恒」端到端。
