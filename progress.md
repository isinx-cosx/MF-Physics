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

## 2026-10-06（续三）— Phase 1.2 世界层 + 视口重排 + 受力分析

### 用户需求
> 模拟区：放置区 / 面板（先留空） / 地面；点物体显示受力分析，
> 并在面板右边再加一个面板显示数据和调试（先空白占位）。

### 一个硬前提
原布局里"没有可点的物体"——引擎只有 2 个 action，场景永远是空的。
要做真的受力分析，必须先把世界模型做出来，否则只能造假数据。
所以这一轮同时做了 **Phase 1.2（世界/积分/受力）** 和界面重排。

### 引擎产出
- `core/world.hpp` / `world.cpp` — 容器、step（固定步长 + 子步）、
  全量快照、能量/动量诊断、`all_finite()`
- `core/integrator.hpp` — ExplicitEuler / **SemiImplicit（默认）** / Verlet / RK4
- `force/forces.hpp` — 受力分解：重力、介质阻尼、**地面支持力**、摩擦。
  **同一份计算既用于积分，也用于界面箭头** —— 否则会出现
  "箭头画的是 A、实际驱动运动的是 B"
- `mechanics_api.cpp` — 7 个 action
- `tests/test_physics.cpp` — **15 项断言**

### 物理正确性（实测）
```
自由落体 vy  = -9.81                     ✓
位置        = y0 - ½gt² - ½ght（半隐式欧拉的精确式） ✓
能量漂移    < 0.2 J（2008 步）            ✓
无外力动量  逐位不变                      ✓
静止时      N = G, 合力 = 0               ✓
两次同样输入 快照逐位相同                  ✓
```
一处**测试写错**被纠正：原按连续解 y0-½gt² 断言、容差 2e-2，
实测半隐式欧拉差 4.9e-2 判失败。那不是引擎错 —— 半隐式欧拉有精确解析式，
改成钉精确式（同时锁住"用的是哪种积分器"和"步长怎么进入结果"）。

### 界面产出
- 视口重排：**放置区**（世界坐标虚线框）+ **地面**（实线 + 斜线填充 + y 标注）
- 点选物体 → 视口画受力箭头（重力红 / 支持力蓝 / 摩擦橙 / 合力虚线），
  右侧「受力分析」面板列出大小、方向、相对大小条、合力、加速度
- 右侧新增第四个栏「数据与调试」：步号/时间/刚体数/动能/势能/总能量/动量/
  数值有限性 + 执行记录 + 调试占位
- 三个场景改为**纯初始条件**（自由落体 / 抛体运动 / 多球弹跳），
  物理仍全由引擎算；单摆/弹性碰撞/弹簧振子列在「待实现」并写明缺什么

### 一处交互缺陷被改写
初版"放置区空白处单击 = 投放"。实测点球差几像素时会**悄悄多造一个球**，
而且新球与原球重叠（还没有球间碰撞），用户看到的是"球叠在一起了而我什么都没点"。
改为**双击投放、单击只选中**。

### 验证
宿主内实测：球静止在 y=0.4（=半径），`grounded:true`，
`forces`: 重力 (0,-19.62) 与支持力 (0,+19.62)，`net`=0，Ek=0，Ep=7.848=m·g·h。
截图：`assets/screenshots/force-analysis.png`

---

## 2026-10-06（续四）— 放置区改为"整个地面以上"

### 用户需求
> 要求整个地面上方均能放置。

### 改动
- 删掉固定世界坐标方框（原 x ∈ [-9,9]、顶边 y=8 才可投放）
- 放置判据只剩一条：`worldY > ground.y`；横向与向上无边界
- 边框改画在视口**上/左/右三条边**、底边由地面线充当，
  外加 3.5% 蓝色底纹，读作"从地面往上的整片区域"
- 标签缩短为「放置区（地面以上）」，避免压到右上角 HUD
- 双击在**物体上**时不投放（否则会在球里生出一个球，无球间碰撞时直接重叠）
- 投放时 y 夹到 `ground + radius` 之上：否则球心低于半径会**生成即嵌进地面**，
  下一帧被弹起，看起来像凭空跳了一下
- 地面高度可由 `world_create` 改；放置区边界随之自动改变

### 验证
```
右上角双击 → 落点 y=9.45（原方框顶边 8，已越界）  ✓
缩小后远右双击 → y=8.75                          ✓
地面线下方双击 → bodyCount 不变（正确拒绝）        ✓
一次在不同高度投放 5 个 → 全部落位                 ✓
```
截图：`assets/screenshots/placement-area.png`

---

## 2026-10-06（续五）— 碰撞 + 弹簧 + 约束：三项「缺引擎能力」全部补齐

### 背景
上一轮侧栏还挂着三项「缺引擎能力」：单摆（约束）、弹性碰撞（球-球碰撞）、
弹簧振子（胡克力）。这一轮把三块一起补上，并全部用解析结论验证。

### 引擎产出
- `collision/collision.hpp` — 圆-圆窄相位 + 冲量求解（法向 + 库仑摩擦限幅）
- `core/world.hpp` — `Spring` / `DistanceConstraint` 两种元件
- `core/world.cpp`
  - 弹簧力累加（含轴向阻尼），弹性势能计入 `potential_energy`
  - 距离约束：位置投影 + **速度投影**，迭代 8 次
  - 圆-圆碰撞：O(n²) + 外接圆宽相位，每步一次（不进子步）
  - **约束力解析化**（见下）
- `mechanics_api.cpp` — 新增 `world_add_spring` / `world_add_constraint`；
  `world_add_body` 支持 `restitution` / `linear_damping` / `friction` 覆写
- `tests/test_physics.cpp` — 从 15 项扩到 **26 项**

### 新增断言（全部是解析结论，不是"看着像"）
```
碰撞：等质量 e=0.8 正碰 → v' = ∓2.4 m/s（精确），动量守恒，碰后不重叠
弹簧：总能量（含 ½kx²）漂移 < 2%，振幅 ≈ 初始拉伸量 1 m
单摆：摆长恒定（最大偏差 < 5 mm），能摆到 y<1.5
受力：|Δv/dt − ΣF/m| < 8%·|ΣF| —— 合力必须能预测真实加速度
```

### 两个真 bug（都是"数据口径"错，不是算法错）

**① 约束力显示偏小 30%**
初版按「速度投影冲量 / dt」折算绳张力，实测水平位置显示 2.84 N，
正确值 4.04 N。原因：真正提供**向心加速度**的是**位置投影**，
它不产生速度冲量，自然不会被记进冲量里。
改为解析式 `T = m·v_t²/L − m·(g·n)`（双端则用约化质量），数值立刻对上。

**② `world_state` 与 `world_forces` 口径不一致**
`world_state` 走 `World::forces_of`（含弹簧/约束/碰撞），
`world_forces` 却还在调 `analyze_forces`（只有重力/阻尼/地面）。
于是同一份受力，一个接口有绳张力、另一个没有 —— 界面按哪个显示都不对。
已统一到 `forces_of`。

### 另一处测试自身的错
碰撞测试最初没扣材质自带阻尼：`rubber` 的 `linear_damping = 0.05`
把接近速度从 6 m/s 削到 5.94，冲量随之偏小，测出 -2.324 而非 -2.4。
那不是引擎错。已在 `world_add_body` 加阻尼/恢复系数覆写参数（教学要理想条件），
测试显式置 0，并把这个坑写进测试注释当路标。

### 界面
- 场景从 3 个增加到 **6 个**：自由落体 / 抛体运动 / 多球弹跳 /
  **弹性碰撞** / **弹簧振子** / **单摆**
- `PLANNED_SCENES` 已清空（三项全部实现）
- 受力颜色补齐：弹簧（青）、绳张力（靛）、碰撞（玫红）

### 验证
宿主内实测单摆：`T = 28.14 N`（v²/L + g·cosθ ≈ 28.7，含阻尼略低），
合力 18.67 N 与 `a = 18.667 m/s²` 自洽。
截图：`assets/screenshots/pendulum.png`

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
