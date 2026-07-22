# Multifunctional-Physics — 研究发现

> 记录项目过程中的关键发现、技术决策和设计理由。

---

## 架构决策

### ADR-1：对标 MF-Mathematics 架构
**决策**: 完全复用数学项目的架构模式。
**理由**:
- 用户有成熟的 MF-Mathematics 代码库，熟悉其模式
- MathObject → PhysicsObject、@register → dispatch 模式经过验证
- 降低认知负担，两个项目代码风格一致

### ADR-2：纯 Python+NumPy 原型优先
**决策**: 第一阶段全部用 Python+NumPy 实现，不做 C/C++ 扩展。
**理由**:
- 用户物理知识有限，纯 Python 代码可读性高，便于理解和修改
- 教育用途需要看到物理原理的透明性
- 性能热点后续用 Numba/Cython 针对性优化

### ADR-3：Body 用 ndarray 统一 2D/3D
**决策**: 用 `np.ndarray` 存储位置/速度，维度由数组长度推断。
**理由**:
- 避免 2D 和 3D 两套代码
- NumPy 天然支持 N 维向量运算
- 与科学计算生态无缝衔接

### ADR-4：Scene 与 World 解耦
**决策**: World 管理物理，Scene 管理可视化，通过 sync_from_world() 同步。
**理由**:
- 物理计算不依赖渲染，可无头运行（服务器/脚本）
- 渲染后端可切换（QGraphicsScene / OpenGL / Matplotlib）
- 符合 MVC 分离原则

### ADR-5：计算全部本地，服务器只做轻量服务
**决策**: 物理计算不卸载到服务器。
**理由**:
- 用户服务器配置不高
- 实时仿真对网络延迟敏感
- 降低服务器成本

---

## 技术选型

| 领域 | 选择 | 替代方案 | 理由 |
|------|------|----------|------|
| GUI | PySide6 | PyQt6, Dear PyGui | LGPL 免费商用，对标数学项目 |
| 2D 渲染 | QGraphicsScene | matplotlib, VisPy | Qt 原生，性能好，交互丰富 |
| 3D 渲染 | OpenGL (QOpenGLWidget) | VisPy, PyBullet 渲染 | Qt 集成，后续扩展 |
| 数值计算 | NumPy | PyTorch, JAX | 轻量，科学计算标配 |
| 碰撞检测 | 自研 AABB + SAT | Pymunk, Bullet | 教育透明性，可控 |
| 脚本 | Python REPL (code 模块) | Jupyter, 自定义 DSL | 零依赖，用户已会 Python |

---

## 风险与缓解

| 风险 | 影响 | 缓解措施 |
|------|------|----------|
| Python 性能不足 | 大量物体时帧率低 | Numba jit 加速热点；限制物体数 |
| 碰撞检测复杂度 | 开发周期长 | Phase 1 只做 AABB + 圆碰撞 |
| 3D 开发难度 | 数学和渲染复杂 | Phase 4 才引入，有充分准备时间 |
| 用户物理知识有限 | 物理模型实现困难 | AI 负责物理公式和算法 |

---

> 最后更新: 2026-07-22
