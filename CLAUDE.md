# CLAUDE.md — Multifunctional-Physics 项目代码规范

> 本文件用于指导 AI（如 Claude）生成符合 Multifunctional-Physics 项目风格的 Python 代码。**不包含任何功能指导**，仅规范代码风格、结构与沟通方式。

---

## 1. 语言与框架
- 使用 **Python 3.10+**。
- GUI 框架为 **PySide6**（Qt for Python）。
- 数值计算依赖 **NumPy**，可视化依赖 **Matplotlib**。

---

## 2. 代码风格
- **缩进**：4 个空格（不使用 Tab）。
- **行长度**：建议不超过 100 字符，特殊情况可放宽至 120。
- **命名约定**：
  - 类名：`CamelCase`（如 `RigidBody`、`MainWindow`）
  - 函数/方法名：`snake_case`（如 `compute_force`、`on_play_clicked`）
  - 变量名：`snake_case`
  - 私有成员（方法或属性）：以单下划线 `_` 开头（如 `_build_toolbar`）
  - 常量：`UPPER_SNAKE_CASE`
- **类型注解**：所有函数参数和返回值必须添加类型注解（`typing` 或 Python 3.10+ 原生类型）。
- **文档字符串**：使用 **Google 风格**或简洁的描述性注释，至少说明函数功能、参数和返回值。

---

## 3. 错误处理
- 所有可能抛出异常的操作（如文件读写、物理计算）必须使用 `try/except` 捕获。
- 捕获异常后，根据上下文：
  - 返回 `PhysicsObject` 并设置 `error` 字段（计算模块）。
  - 向用户显示友好错误消息（GUI 模块）。
  - 记录日志（`logging` 模块）。
- 禁止使用裸露的 `except:`，应明确捕获 `Exception` 或其子类。

---

## 4. 注释与文档
- 注释使用 **中文**，清晰说明代码意图。
- 复杂逻辑前添加简要注释说明。
- 每个 `.py` 文件顶部应包含模块级文档字符串（`"""..."""`），说明该模块用途。

---

## 5. 项目结构约定
- 物理计算引擎放在 `MF_Physics/` 下，按领域分包子目录。
- 通用核心组件（如 `PhysicsObject`、`Body`、`World`）放在 `MF_Physics/core/` 目录。
- UI 组件放在 `MF_UI_Physics/` 下，通用组件放 `components/` 子目录。
- 配置文件集中管理（`config.json`）。
- 避免循环导入：使用延迟导入（`import` 放在函数内部）或通过信号/槽解耦。

---

## 6. 测试与自检
- 每个模块（`.py` 文件）应包含 `self_test()` 函数，返回 `(passed, failed, errors)` 元组。
- 测试用例覆盖核心功能、边界条件和异常路径。
- 所有测试应能独立运行，不依赖外部环境（除非明确声明）。

---

## 7. GUI 开发规范（PySide6）
- 使用布局管理器（`QVBoxLayout`、`QHBoxLayout`、`QGridLayout`），避免硬编码绝对位置。
- 样式使用 QSS（`setStyleSheet`），且亮色/暗色主题需适配。
- 信号/槽连接使用 `@Slot` 装饰器（可选），但需明确连接。
- 长时间运行的任务（如物理仿真步进、场景加载）放在 `QThread` 中执行，避免阻塞主界面。

---

## 8. 版本控制与提交（Git 规则）

- 项目根目录下必须有一个 `.gitignore` 文件，排除 `__pycache__`、`*.pyc`、`.vscode`、`logs/`、`temp/`、`*.log` 等临时文件。
- **每次修改代码前**：AI 必须执行 `git add -A && git commit -m "自动保存：修改前状态 [时间]"` 来保存当前工作状态。
- **修改完成后**：AI 必须先尝试运行 `python MF_UI_Physics/main.py`。如果程序能够正常启动且控制台无报错，则执行 `git add -A && git commit -m "自动保存：修改后状态 - [简述改动]"` 保存修改结果。
- **如果启动失败**（报错或退出）：AI 应回退到上一个提交点（`git reset --hard HEAD`），并提示"本次修改导致程序无法启动，已撤销"。
- 提交信息使用中文，简述改动内容。
- AI 不需要执行 `git push`，只负责本地提交。
- 若遇到冲突或需要回退，可随时使用 `git log` 查看保存点，或手动执行 `git reset --hard <commit_hash>`。

---

## 9. 物理引擎核心模式（必须遵守）

- **PhysicsObject** — 统一返回类型（对标 MF-Mathematics 的 MathObject）。
  - `result`: 主结果（数值/状态/轨迹）
  - `steps`: 计算步骤列表
  - `meaning`: 物理意义说明
  - `error`: 错误信息
  - `data`: 可视化数据（位置、速度、力矢量等）
- **@register(module, action)** — 将函数注册到全局调度表。
- **FUNC_MAP** — UI 模式名 → (module, action) 映射，唯一真源。
- **World → Body → Force → Solver** — 四层核心抽象。

---

## 10. 固定词（必须遵守）
每次 AI 完成一个任务（如生成代码、修复 Bug、回答问题时），在回复末尾**必须**加上以下固定词之一（任选）：

- `✨ PVS 完成`
- `✅ MF-Physics 就绪`
- `🔬 物理仿真就绪`
- `🚀 PVS 迭代完成`

**示例**：

> 已实现刚体碰撞检测模块，包含 AABB 和 SAT 算法。
> 
> 🔬 物理仿真就绪

---

> 本规范不限制你的创造力，只确保代码在长期维护中保持一致性。如有疑问，请参考现有代码风格。
