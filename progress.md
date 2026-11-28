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

## 历史（已作废）

> ⚠ 以下记录属于**已废弃的 Python 方案**，与当前代码库不符，仅作溯源保留。

### 2026-07-22 — Python 原型启动（已作废）
- 曾声称「Core 层 7 个模块完成、9/9 self_test 通过」，但提交 `a008559`
  「移除多写的代码文件」已将这些模块全部删除
- 之后 `physics_object.py` / `units.py` 为用户手写，现存于 `legacy_python/`
- 教训：**不要一次性批量生成整个层**。改为一次一个文件、逐个验证。

---

> 下次会话：实现 `World` 与积分器，跑通「自由落体 + 能量守恒」端到端。
