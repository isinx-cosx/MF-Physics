"""World — 统一世界模型。

World 是物理仿真的顶层容器，管理所有物体、力场和求解器。
它是用户脚本和 GUI 交互的主要入口。

设计原则：
    - 单一入口：World 提供 add/remove/step/reset 等统一 API
    - ForceField 全局力 + Body 局部力：重力等全局力统一管理
    - 快照机制：state() 导出完整状态，支持保存/回退
    - 事件钩子：before_step / after_step 回调
"""

from __future__ import annotations

from typing import Any, Callable, Optional

import numpy as np

from .body import Body
from .force import Force, ForceField, Gravity
from .solver import Solver, VerletSolver


class World:
    """物理世界容器。

    管理所有物体、力场和求解器，提供仿真步进的主循环。

    Attributes:
        bodies: 世界中的所有物体列表。
        force_field: 全局力场组合器（重力、阻尼等）。
        solver: 使用的求解器。
        t: 当前仿真时间（秒）。
        dt: 默认时间步长（秒）。
        step_count: 已执行的步数。
    """

    def __init__(
        self,
        dt: float = 0.016,
        solver: Optional[Solver] = None,
        gravity: Optional[np.ndarray] = None,
    ) -> None:
        self.bodies: list[Body] = []
        self.force_field = ForceField()
        self.solver: Solver = solver if solver is not None else VerletSolver()
        self.t: float = 0.0
        self.dt: float = dt
        self.step_count: int = 0

        # 默认添加重力
        if gravity is None:
            gravity = np.array([0.0, -9.81])
        self.force_field.add(Gravity(gravity))

        # ── 事件钩子 ──
        self._before_step_callbacks: list[Callable[[World], None]] = []
        self._after_step_callbacks: list[Callable[[World], None]] = []

    # ── 物体管理 ────────────────────────────────────────────────

    def add_body(self, body: Body) -> Body:
        """添加物体到世界。

        Args:
            body: Body 实例。

        Returns:
            添加的 Body（用于链式调用）。
        """
        self.bodies.append(body)
        return body

    def remove_body(self, body: Body) -> None:
        """从世界移除物体。

        Args:
            body: 要移除的 Body 实例。
        """
        if body in self.bodies:
            self.bodies.remove(body)

    def get_body_by_label(self, label: str) -> Optional[Body]:
        """按标签查找物体。

        Args:
            label: 物体标签。

        Returns:
            找到的 Body 或 None。
        """
        for b in self.bodies:
            if b.label == label:
                return b
        return None

    def clear_bodies(self) -> None:
        """移除所有物体。"""
        self.bodies.clear()

    # ── 力管理 ──────────────────────────────────────────────────

    def add_force(self, force: Force) -> None:
        """添加全局力。

        Args:
            force: Force 实例。
        """
        self.force_field.add(force)

    def remove_force(self, force: Force) -> None:
        """移除全局力。

        Args:
            force: Force 实例。
        """
        self.force_field.remove(force)

    # ── 仿真主循环 ──────────────────────────────────────────────

    def step(self, dt: Optional[float] = None) -> dict[str, Any]:
        """推进仿真一个时间步。

        流程：
            1. 调用 before_step 回调
            2. 对每个物体清零累积力
            3. 施加全局力 + 局部力
            4. 调用 solver.step(world, dt)
            5. 调用 after_step 回调
            6. 更新 t 和 step_count

        Args:
            dt: 时间步长，不传则使用 world.dt。

        Returns:
            状态快照（与 state() 相同）。
        """
        if dt is None:
            dt = self.dt

        # 1. 步前回调
        for cb in self._before_step_callbacks:
            cb(self)

        # 2-3. 施力
        for body in self.bodies:
            body.clear_forces()
            total_force = self.force_field.compute(body, self.t)
            body.apply_force(total_force)

        # 4. 求解器步进
        self.solver.step(self, dt)

        # 5. 步后回调
        for cb in self._after_step_callbacks:
            cb(self)

        # 6. 更新时间
        self.t += dt
        self.step_count += 1

        return self.state()

    def step_n(self, n: int, dt: Optional[float] = None) -> list[dict[str, Any]]:
        """连续执行 n 步，返回每步的状态快照。

        Args:
            n: 步数。
            dt: 每步的时间步长。

        Returns:
            每步的状态快照列表。
        """
        snapshots = []
        for _ in range(n):
            snapshots.append(self.step(dt))
        return snapshots

    # ── 状态管理 ────────────────────────────────────────────────

    def state(self) -> dict[str, Any]:
        """导出世界的完整状态快照。

        Returns:
            包含时间、步数和所有物体状态的字典。
        """
        return {
            "t": self.t,
            "dt": self.dt,
            "step_count": self.step_count,
            "body_count": len(self.bodies),
            "bodies": [b.to_dict() for b in self.bodies],
        }

    def reset(self) -> None:
        """重置世界：时间归零，步数归零，保留物体和力配置。"""
        self.t = 0.0
        self.step_count = 0

    # ── 回调管理 ────────────────────────────────────────────────

    def on_before_step(self, callback: Callable[["World"], None]) -> None:
        """注册步前回调。

        Args:
            callback: 接收 World 参数的回调函数。
        """
        self._before_step_callbacks.append(callback)

    def on_after_step(self, callback: Callable[["World"], None]) -> None:
        """注册步后回调。

        Args:
            callback: 接收 World 参数的回调函数。
        """
        self._after_step_callbacks.append(callback)

    # ── 碰撞检测（占位，完整实现在 mechanics/collision.py） ─────

    def detect_collisions(self) -> list[tuple[Body, Body]]:
        """检测所有物体对之间的碰撞（简易 AABB）。

        Returns:
            碰撞对列表 [(body_a, body_b), ...]。
        """
        pairs = []
        n = len(self.bodies)
        for i in range(n):
            for j in range(i + 1, n):
                a, b = self.bodies[i], self.bodies[j]
                if a.is_static and b.is_static:
                    continue
                if self._check_aabb_overlap(a, b):
                    pairs.append((a, b))
        return pairs

    @staticmethod
    def _check_aabb_overlap(a: Body, b: Body) -> bool:
        """简易 AABB 重叠检测（2D）。"""
        if a.dim != 2 or b.dim != 2:
            return False
        # 获取包围盒半径
        ra = a.shape_params.get("radius", a.shape_params.get("width", 0.5))
        rb = b.shape_params.get("radius", b.shape_params.get("width", 0.5))
        return bool(np.abs(a.position[0] - b.position[0]) < ra + rb and
                    np.abs(a.position[1] - b.position[1]) < ra + rb)


# ── self_test ─────────────────────────────────────────────────────


def self_test() -> tuple[int, int, int]:
    """自测试：验证 World 的物体管理、步进和状态导出。"""
    try:
        # 1. 创建世界
        world = World(dt=0.016, gravity=np.array([0.0, -10.0]))
        assert world.t == 0.0
        assert len(world.bodies) == 0

        # 2. 添加物体
        ball = world.add_body(Body(
            position=np.array([0.0, 10.0]),
            mass=1.0,
            shape="circle",
            label="测试球",
        ))
        assert len(world.bodies) == 1

        # 3. 步进
        state = world.step(0.016)
        assert world.step_count == 1
        assert world.t == 0.016
        assert state["body_count"] == 1
        assert ball.position[1] < 10.0, "球应在重力下下落"

        # 4. 多步
        world.step_n(9, 0.016)
        assert world.step_count == 10
        assert abs(world.t - 0.16) < 1e-12, f"t 应为 0.16，实际: {world.t}"

        # 5. 状态
        s = world.state()
        assert abs(s["t"] - 0.16) < 1e-12, f"state t 应为 0.16，实际: {s['t']}"
        assert "bodies" in s

        # 6. 移除物体
        world.remove_body(ball)
        assert len(world.bodies) == 0

        # 7. 标签查找
        b2 = world.add_body(Body(
            position=np.array([5.0, 0.0]),
            label="方块A",
        ))
        found = world.get_body_by_label("方块A")
        assert found is b2

        # 8. 重置
        world.reset()
        assert world.t == 0.0
        assert world.step_count == 0
        assert len(world.bodies) == 1  # 物体仍在

        print("world self_test: PASSED")
        return (8, 0, 0)
    except Exception as e:
        print(f"world self_test: FAILED - {e}")
        import traceback
        traceback.print_exc()
        return (0, 0, 1)
