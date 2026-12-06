# CLAUDE.md — Multifunctional-Physics 项目规范

> 本文件是 **Agent 宪法**：规定技术栈、代码风格、结构与协作方式。
> 不包含物理算法指导 —— 物理模型见 `docs/ARCHITECTURE.md` 与各模块头注释。
>
> **2026-10-06 技术栈迁移**：Python + PySide6 → **C++17 + Rust + TypeScript**。
> 旧的 Python 方案与此文件的历史版本已作废，源码归档在 `legacy_python/`。

---

## 1. 技术栈（不可擅自替换）

| 层 | 技术 | 产物 | 目录 |
|---|---|---|---|
| 引擎 | **C++17 + MSVC** | `mf_physics.dll` | `MF_Physics/` |
| 宿主 | **Rust 2024 + Tauri v2** | `mf-physics-host.exe` | `MF_Physics.Host.Rust/` |
| 界面 | **React 19 + TypeScript 5.9 + Vite 6** | `dist/` | `MF_UI/MFPhysics.UI.React/` |

**数学计算委托**：`mf_mathematics.dll`（424 个 action）运行时动态加载，
用于符号求导/积分、解方程、特征值、拟合。仿真主循环**不依赖**它。

---

## 2. 三层职责边界（违反即为架构错误）

| 层 | 负责 | 绝对不做 |
|---|---|---|
| C++ 引擎 | 积分、碰撞、求力、约束、时间推进 | 不碰 UI、文件、网络、时钟 |
| Rust 宿主 | 加载 DLL、桥、窗口、日志、文件、更新 | 不做任何物理计算 |
| TS 前端 | 参数构造、绘制、交互、视图状态 | 不做物理计算、不持有真值 |

**真值只有一个**：C++ 引擎里的 `World`。前端绘制的每帧都是引擎状态的投影。

---

## 3. 语言与代码风格

### 3.1 C++
- 标准 **C++17**，不使用 C++20 特性（跨平台编译链尚未统一）。
- **缩进 4 空格**，不用 Tab。行宽 ≤ 100 字符。
- 命名：`snake_case` 函数/变量、`CamelCase` 类型、`kConstant` 常量、
  成员不加 `m_` 前缀（`struct` 为主，公开字段）。
- 头文件用 `#pragma once`。
- 优先 `struct` + 公开字段；确有不变式时才用 `class` + 私有字段。
- **派生量现算，不存两份**。典型：不存 `inv_mass`，只存 `mass`，由
  `inv_mass()` 计算。杜绝"改了一处忘了另一处"。
- 浮点一律 `double`，不用 `float`。
- 禁止在物理内核里 `new`/`delete`；用值语义与 `std::vector`。

### 3.2 Rust
- edition **2024**，`cargo fmt` 默认格式，`cargo clippy` 无警告。
- 命名遵循标准：`snake_case` / `CamelCase` / `SCREAMING_SNAKE_CASE`。
- `unsafe` 只在 FFI 边界使用，且必须写 `// SAFETY:` 注释说明依据。
- 错误用 `Result<String>`（面向用户的中文消息）而不是 `anyhow` 外泄。

### 3.3 TypeScript / React
- 严格模式（`"strict": true`），不使用 `any`；确需时写 `unknown` 再窄化。
- 只用**函数组件 + Hooks**。唯一的 class 组件是错误边界
  （`getDerivedStateFromError` 没有函数组件等价物）。
- 命名：`camelCase` 变量/函数、`PascalCase` 组件与类型、`UPPER_SNAKE` 常量。
- 逻辑代码放 `src/lib/`，组件只做渲染与事件绑定。
- `engineCall` **永不 throw**：异常逃进 React 会变成整页白屏。
- 跨语言返回值一律先 `unknown` 再窄化，不直接断言成业务类型。

---

## 4. 错误处理（三层契约，必须逐字遵守）

### 4.1 C++ 引擎
- 参数错误抛 `mf::api::arg_error`，消息必须含：**缺哪个键 / 该是什么类型 /
  实际传了哪些键**。
- `make_handler` 统一兜底：任何异常转成 `{"isError":true,"value":"<中文原因>"}`。
- **绝不让异常穿过 `extern "C"` 边界** —— 那是未定义行为，表现为整个宿主
  进程被终止，而不是一次可恢复的调用失败。
- 非有限数（NaN/±Inf）在**入口**就拒绝：物理是迭代的，一个 NaN 会在几帧内
  污染整个场景，而届时错误现场已不可追溯。

### 4.2 JSON 信封（唯一返回形状）

```json
{"isError": false, "value": <数字|数组|对象>}
{"isError": true,  "value": "<中文原因>"}
{"isError": false, "value": "未实现"}
```

`isError:false` **不等于**结果可用 —— `"未实现"` 也是 `isError:false`。
降级路径必须显式报"不可用"，**禁止静默返回 0 或空数组**。

### 4.3 Rust / TS
- Rust 侧桥调用失败包成 `{isError:true, value:"桥调用失败: …"}`，不向外抛。
- TS 侧任何 bridge 异常都走同一个包装，`engineCall` 永不 throw。

---

## 5. 注释与文档

- 注释一律**中文**，说明**为什么**，不是**做了什么**。
  `// 累加力` 是废话；`// 力是当帧输入不是状态，step 末尾必须清零` 才有价值。
- 每个头文件顶部写模块级说明，含"为什么这样设计"与"不要怎么用"。
- 遇到反直觉的取舍，必须写下被否决的方案和否决理由（否则下一个人会改回去）。

---

## 6. 项目结构

```
Multifunctional-Physics/
├── CLAUDE.md                    本文件
├── docs/ARCHITECTURE.md         架构唯一真源
├── MF_Physics/                  C++ 引擎
│   ├── api.h / api.cpp          两个 C ABI（唯一 dllexport）
│   ├── api_helpers.h            参数提取 / 信封 / handler 包装
│   ├── registry.hpp/.cpp        注册表
│   ├── json.hpp                 无依赖 JSON
│   ├── sources.txt              **源文件清单（唯一真源）**
│   ├── core/                    vec / body / material / world / integrator
│   ├── force/  collision/  mechanics/
│   ├── celestial/  electromagnetism/  thermodynamics/   （Phase 3–4）
│   └── tests/                   契约测试与探针
├── MF_Physics.Host.Rust/        Rust + Tauri 宿主
├── MF_UI/MFPhysics.UI.React/    React 19 + TS 前端
├── tools/                       构建脚本
└── legacy_python/               已废弃的 Python 原型（只读参考）
```

### 6.1 新增 C++ 源文件的固定动作
1. 源文件写进 `MF_Physics/` 对应子目录；
2. **必须**在 `MF_Physics/sources.txt` 登记（CMake 与 `build-cl.bat` 都读它）；
3. 若新增 action，`tests/test_contract.cpp` 的 `kExpectedActionCount` 必须
   **有意识地** +1，并重新构建验证。

---

## 7. 测试与自检

- 每个模块提供 C++ 契约测试（`MF_Physics/tests/`），覆盖核心功能、边界、异常路径。
- **注册表数量是强断言**：`list_functions` 的 `count` 必须等于
  `kExpectedActionCount`。这是 `/WHOLEARCHIVE` 失效的唯一守门人 ——
  注册器被链接器丢弃时 DLL 照常加载、`function_exists` 照常可调，只有
  count 会掉，且**没有任何报错**。
- 物理正确性用守恒量断言：无外力时动量守恒、弹性碰撞动能守恒、
  简谐振子总能量守恒（相对误差 < 1e-9）。
- `probe_call.exe` 用于不启动宿主就观察引擎真实返回。

---

## 8. 构建与验证（替代旧的 `python main.py`）

```powershell
# 引擎（受限环境可用，直调 cl.exe）
tools\build-cl.bat clean

# 引擎（正常桌面环境，走 CMake）
tools\build-engine.bat clean

# 前端
cd MF_UI\MFPhysics.UI.React
npm install --ignore-scripts       # 见 §11：安装脚本 spawn 会被沙箱拒绝
npm run check:types                # 必须 TSC_EXIT=0
npm run build                      # 必须生成 dist/ 且资源为相对路径 ./assets/

# 验证
MF_Physics\build\bin\test_contract.exe
MF_Physics\build\bin\probe_call.exe list_functions {}
```

**判定标准**：`test_contract.exe` 退出码 0 且输出 `N 通过, 0 失败`，
`probe_call` 的返回是合法 JSON 信封。

**若构建失败**：回退到上一个提交（`git reset --hard HEAD`），并说明
"本次修改导致构建失败，已撤销"。

---

## 9. Git 规则

- **每次修改代码前**执行：
  ```
  git add -A && git commit -m "自动保存：修改前状态 [时间]"
  ```
- **修改完成后**，构建与测试通过，再执行：
  ```
  git add -A && git commit -m "自动保存：修改后状态 - [简述改动]"
  ```
- 提交信息用中文。
- 不需要 `git push`，只做本地提交。
- `.gitignore` 必须排除 `build/`、`target/`、`node_modules/`、`dist/`、
  `__pycache__/`、`*.log`、`temp/`。

---

## 10. 物理引擎核心模式（必须遵守）

- **World → Body → Force → Solver** 四层抽象。
  - `World`：容器 + 时间推进 + 状态快照；是唯一真值的持有者。
  - `Body`：质量/惯量/位姿/速度 + 累积力。**力是当帧输入，不是状态。**
  - `Force`：纯函数 `(Body, t) → Vec2`，不持有状态。
  - `Integrator`：Euler / Semi-Implicit / Verlet / RK4，可替换。
- **固定步长 + 子步细分**：引擎接受 `dt`，**不信任**调用方的墙钟时间。
- **单位固定**：米 / 千克 / 秒，角度一律**弧度**（`degrees` 只在 UI 层转换）。
- **确定性**：同一 `dt` 序列 + 同一初始状态 ⇒ 逐位相同轨迹。
- **注册表模式**：`@register(module, action)` 的 C++ 等价物是
  `registry::register_function(name, handler)` + 无外部引用的全局注册器。
- **`engineMap.ts` 是 UI 模式名 → 引擎 action 的唯一真源**，
  与 `list_functions` 双向对账，防止"界面有选项、引擎没实现"的静默失败。

---

## 11. 已知环境陷阱（踩过的坑，别再踩）

| 陷阱 | 表现 | 对策 |
|---|---|---|
| MSBuild / Ninja 用 `CreatePipe` | 构建**静默挂起**，进程活着但 CPU 为 0，停在 "Checking Build System" | 受限环境用 `tools\build-cl.bat` 直调 `cl.exe` |
| `.bat` 含 UTF-8 中文 | cmd 按 OEM 码页解析，命令被切碎报 `'CPU' 不是内部命令` | `.bat` 必须**纯 ASCII**，中文注释写在 `.md` 里 |
| 静态库注册器被丢弃 | DLL 能加载、`function_exists` 为真，但每个 action 都返回"未找到函数" | `/WHOLEARCHIVE` + count 断言 |
| `Value::operator[]` 缺键抛异常 | 进程崩溃而非返回错误信封 | 先 `has()` 再取，或用 `*_opt` 取值器 |
| 零向量归一化 | 得到 NaN，几帧后全场爆炸 | `normalized()` 返回零向量 |
| 角度无限增长 | 长跑后周期性事件判断失效 | `wrap_angle()` 规范到 (-π, π] |
| npm 缓存写在用户目录 | `EPERM ... _cacache\tmp\***`，安装直接失败 | `npm install --cache <工作区内目录>` |
| npm 安装脚本 `spawn` | `EPERM errno:-4048 syscall:'spawn'` | `npm install --ignore-scripts`（esbuild 二进制由平台包提供） |
| esbuild / vite build 起子进程 | `spawn EPERM`，构建失败 | 受限环境无法绕过：需在正常桌面会话执行 `npm run build` |
| `cargo build` 拉稀疏索引 | **静默卡死**，十几分钟 CPU 只有 1.6 秒 | 先 `cargo generate-lockfile --offline`，之后 `cargo build --offline` |
| WebView2 同步代理的 `typeof` | `mf` 是 `"function"` 不是 `"object"`；判成 `object` 会误报"引擎桥未注入" | 两种都接受，用 `typeof mf.Dispatch === "function"` 判定 |
| WebView2 用户数据目录 | 不指定时 `拒绝访问 (os error 5)`，宿主起不来 | `data_directory()` 三级兜底，最终路径写日志 |
| `hostObjects` 是函数不是对象 | `Object.keys(hostObjects)` 为空 | 用 `hostObjects.sync` 属性访问，别枚举 |
| `.gitignore` 裸写 `lib/` `bin/` `obj/` | 匹配**任意层级**同名目录，前端 `src/lib/` 被整层忽略，仓库缺文件而本地一切正常 | 构建产物路径一律前导 `/` 锚定；提交后用 `git ls-files <目录>` 复核 |
| 前端改完只跑 `vite build` | 宿主加载的是 `target/debug/wwwroot`，**不是** `dist/`。不同步就重启，界面永远是旧版，而代码、提交、测试全是对的 | 每次前端改动后：拷 `dist/*` → `wwwroot/`（先删旧 `assets/`）→ 重启宿主 → **看截图确认** |

---

## 12. 固定词（必须遵守）

每次完成一个任务，在回复末尾**必须**加上以下之一：

- `✨ MVS 完成`
- `✅ MF-Physics 就绪`
- `🔬 物理仿真就绪`
- `🚀 MVS 迭代完成`

---

> 本规范不限制创造力，只保证长期维护的一致性。
> 与 `docs/ARCHITECTURE.md` 冲突时，技术细节以 `docs/ARCHITECTURE.md` 为准，
> 原则性条款以本文件为准。

---

## 13. README 同步约定

`README.md` 是面向使用者的入口文档，**必须与代码同步**。

以下任一情况发生时，同一次提交里更新 README：

| 触发 | 更新哪节 |
|---|---|
| 新增 / 删除 action | §7（含 `kExpectedActionCount`） |
| 新增模块或目录 | §3 |
| 新增演示模板或元件 | §4 |
| 渲染行为变化 | §8 |
| 构建 / 测试命令变化 | §5 / §6 |
| 缺口修复或新增缺口 | §9 |
| 任何时候 | §1 的"最后更新"日期 |

自查方法：`git diff --stat` 里若出现 `MF_Physics/`、`MF_Render/`、`MF_UI/` 的
结构性改动，README 应当同时被修改。
