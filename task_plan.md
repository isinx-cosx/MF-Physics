# Multifunctional-Physics — 任务规划

> MVS 工作室 · 多功能物理仿真平台

## 项目概述

构建一个模块化的桌面物理仿真软件，涵盖经典力学、粒子系统、电磁学、天体物理、热力学五大领域。GUI 交互 + 内嵌脚本控制台，2D/3D 并存可切换。架构对标 MF-Mathematics 项目。

- **平台**: Windows/macOS/Linux 桌面
- **技术栈**: Python 3.10+ · PySide6 · NumPy
- **定位**: 教育演示 + 科研精度通用工具

---

## Phase 1：经典力学基础框架 ✅ 进行中

### 1.1 项目骨架 ✅
- [x] CLAUDE.md（Agent 宪法）
- [x] config.json、requirements.txt、.gitignore
- [x] 目录结构创建
- [x] Git 初始化

### 1.2 Core 层 ✅
- [ ] `physics_object.py` — PhysicsObject 统一结果容器
- [ ] `registry.py` — @register + dispatch + LRU 缓存
- [ ] `body.py` — Body + Material（2D/3D 统一物体模型）
- [ ] `force.py` — Gravity / Spring / Drag / ConstantForce / Buoyancy / ForceField
- [ ] `world.py` — World 世界容器（step / state / reset / 碰撞检测）
- [ ] `solver.py` — Euler / Verlet / RK4 求解器
- [ ] `scene.py` — Scene + Camera2D 场景图

### 1.3 Utils 层 ✅
- [ ] `units.py` — 单位转换 + 20+ 物理常数
- [ ] `config_manager.py` — ConfigManager 单例

### 1.4 Mechanics 模块 ⏳
- [ ] `rigid_body.py` — 刚体动力学
- [ ] `collision.py` — 碰撞检测与响应（AABB / SAT / 冲量求解）
- [ ] `constraints.py` — 约束系统（铰链、弹簧约束、距离约束）
- [ ] `mechanics/__init__.py` — 模块入口 + FUNC_MAP

### 1.5 基础 UI 层 ⏳
- [ ] `main.py` — 应用入口
- [ ] `main_window.py` — 主窗口（对标数学项目 MainWindow）
- [ ] `viewport_2d.py` — 2D 视口（QGraphicsScene）
- [ ] `timeline.py` — 时间轴/播放控制
- [ ] `property_panel.py` — 属性面板（选中物体可编辑）
- [ ] `script_console.py` — Python 脚本控制台
- [ ] QSS 主题（light.qss / dark.qss）

### 1.6 预置场景 + 集成验证 ⏳
- [ ] 场景 1：自由落体
- [ ] 场景 2：单摆
- [ ] 场景 3：弹性碰撞
- [ ] 场景 4：弹簧振子
- [ ] 场景 5：抛体运动
- [ ] 端到端启动验证

---

## Phase 2：用户系统 + 网站集成 ⏳（后续）

- [ ] 复用 MF_User 登录/注册体系
- [ ] 网站下载页 + 试用限制
- [ ] 在线场景库 API

## Phase 3：粒子系统 + 天体物理 ⏳（后续）

- [ ] 粒子基础 + SPH 流体
- [ ] 布料仿真
- [ ] N体引力 + 轨道力学

## Phase 4：电磁学 + 热力学 + 3D ⏳（后续）

- [ ] 静电场 + 磁场 + 电路
- [ ] 热传导 + 气体定律
- [ ] OpenGL 3D 视口

---

## 架构原则

| 原则 | 说明 |
|------|------|
| World → Body → Force → Solver | 四层核心抽象 |
| PhysicsObject | 统一返回类型（对标 MathObject） |
| @register + dispatch | 函数注册调度模式 |
| FUNC_MAP | UI 模式名 → (module, action) 唯一真源 |
| QThread 后台计算 | 对标 ComputeWorker 模式 |
| self_test() | 每个模块独立自测 |

---

> 最后更新: 2026-07-22
