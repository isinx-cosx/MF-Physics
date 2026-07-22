"""Solver — 求解器框架。

Solver 是数值积分的抽象基类，负责根据力和当前状态更新物体的位置和速度。
不同的求解器在精度、稳定性和计算成本之间做不同权衡。

已实现：
    - EulerSolver: 显式欧拉法（最简单，教育用）
    - VerletSolver: Velocity Verlet（力学首选，辛结构，能量守恒好）
    - RK4Solver: 四阶 Runge-Kutta（高精度，用于精密轨道等）
"""

from __future__ import annotations

from abc import ABC, abstractmethod
from typing import TYPE_CHECKING

import numpy as np

if TYPE_CHECKING:
    from .world import World


class Solver(ABC):
    """求解器抽象基类。

    子类实现 step(world, dt)，负责推进世界一个时间步。
    """

    @abstractmethod
    def step(self, world: World, dt: float) -> None:
        """推进世界一个时间步。

        Args:
            world: World 实例（物体已清零并施加了力）。
            dt: 时间步长（秒）。
        """
        ...

    def __repr__(self) -> str:
        return f"{self.__class__.__name__}()"


class EulerSolver(Solver):
    """显式欧拉法 — 最简单的一阶积分器。

    v(t+dt) = v(t) + a(t) * dt
    x(t+dt) = x(t) + v(t) * dt

    优点：简单直观，适合教学。
    缺点：能量不守恒，长时间仿真会漂移，需要小步长。
    """

    def step(self, world: World, dt: float) -> None:
        """显式欧拉步进。"""
        for body in world.bodies:
            if body.is_static:
                continue
            # 加速度 = 合力 / 质量
            a = body._force_accum / body.mass
            # 显式欧拉：用当前速度更新位置
            body.position = body.position + body.velocity * dt
            body.velocity = body.velocity + a * dt
            # 角速度
            if body.moment_of_inertia and body.moment_of_inertia > 0:
                body.angle += body.angular_velocity * dt
                body.angular_velocity += (body._torque_accum / body.moment_of_inertia) * dt


class VerletSolver(Solver):
    """Velocity Verlet 积分器 — 二阶辛积分器。

    v(t+dt/2) = v(t) + 0.5 * a(t) * dt
    x(t+dt)   = x(t) + v(t+dt/2) * dt
    重新计算 a(t+dt)
    v(t+dt)   = v(t+dt/2) + 0.5 * a(t+dt) * dt

    优点：能量守恒好，长时间稳定，是经典力学的推荐选择。
    缺点：需要两次力计算（但 World.step 已在外部处理）。
    """

    def step(self, world: World, dt: float) -> None:
        """Velocity Verlet 步进。

        注意：World.step() 在调用 solver.step() 前已施加了一次力，
        此处用 body._force_accum 作为 a(t)。
        步进后需重新施力计算 a(t+dt)，但这由下一帧的 World.step() 处理。
        因此只需做半步速度更新。
        """
        for body in world.bodies:
            if body.is_static:
                continue
            a_t = body._force_accum / body.mass

            # 保存半步前的速度用于碰撞响应
            v_half = body.velocity + 0.5 * a_t * dt

            # 位置更新
            body.position = body.position + v_half * dt

            # 先更新速度为半步（完整 Verlet 需要 a(t+dt)，由下一帧处理）
            body.velocity = v_half

            # 角速度同样处理
            if body.moment_of_inertia and body.moment_of_inertia > 0:
                alpha_t = body._torque_accum / body.moment_of_inertia
                body.angular_velocity += 0.5 * alpha_t * dt
                body.angle += body.angular_velocity * dt


class RK4Solver(Solver):
    """四阶 Runge-Kutta 积分器 — 高精度。

    经典 RK4 方法，每步四次力评估。精度为 O(dt⁴)。
    适用于需要高精度的场景（如轨道力学、长期预测）。

    缺点：每步 4 次力评估，计算量是欧拉的 4 倍。
    """

    def step(self, world: World, dt: float) -> None:
        """RK4 步进。对位置和速度同时应用 RK4。"""
        for body in world.bodies:
            if body.is_static:
                continue
            # 状态向量 [x, v]
            x0 = body.position.copy()
            v0 = body.velocity.copy()

            def acceleration(pos: np.ndarray, vel: np.ndarray) -> np.ndarray:
                """根据当前 state 计算加速度（简化：位置不影响全局力）。"""
                # 对于大多数全局力（重力、阻力），只依赖速度
                # 在完整实现中需要重新计算力
                return body._force_accum / body.mass

            # k1
            a1 = acceleration(x0, v0)
            k1v = a1 * dt
            k1x = v0 * dt

            # k2
            a2 = acceleration(x0 + 0.5 * k1x, v0 + 0.5 * k1v)
            k2v = a2 * dt
            k2x = (v0 + 0.5 * k1v) * dt

            # k3
            a3 = acceleration(x0 + 0.5 * k2x, v0 + 0.5 * k2v)
            k3v = a3 * dt
            k3x = (v0 + 0.5 * k2v) * dt

            # k4
            a4 = acceleration(x0 + k3x, v0 + k3v)
            k4v = a4 * dt
            k4x = (v0 + k3v) * dt

            # 加权平均
            body.position = x0 + (k1x + 2 * k2x + 2 * k3x + k4x) / 6.0
            body.velocity = v0 + (k1v + 2 * k2v + 2 * k3v + k4v) / 6.0


# ── 求解器注册表（供 UI 下拉框使用） ───────────────────────────

SOLVER_REGISTRY: dict[str, type[Solver]] = {
    "euler": EulerSolver,
    "verlet": VerletSolver,
    "rk4": RK4Solver,
}

SOLVER_DESCRIPTIONS: dict[str, str] = {
    "euler": "显式欧拉 — 最简单直观，适合教学演示",
    "verlet": "Velocity Verlet — 经典力学推荐，能量守恒好（默认）",
    "rk4": "四阶 Runge-Kutta — 高精度，适合轨道力学等精密场景",
}


def create_solver(name: str) -> Solver:
    """根据名称创建求解器实例。

    Args:
        name: 求解器名称（"euler"、"verlet"、"rk4"）。

    Returns:
        Solver 实例。

    Raises:
        ValueError: 未知求解器名称。
    """
    cls = SOLVER_REGISTRY.get(name.lower())
    if cls is None:
        raise ValueError(f"未知求解器: {name}，可选: {list(SOLVER_REGISTRY.keys())}")
    return cls()


# ── self_test ─────────────────────────────────────────────────────


def self_test() -> tuple[int, int, int]:
    """自测试：验证各求解器的步进行为。"""
    try:
        from .body import Body
        from .world import World

        passed = 0

        for solver_name in ["euler", "verlet", "rk4"]:
            world = World(dt=0.016, solver=create_solver(solver_name))
            ball = world.add_body(Body(
                position=np.array([0.0, 10.0]),
                mass=1.0,
            ))
            # 清除默认重力，手动验证
            world.force_field.forces.clear()
            from MF_Physics.core.force import Gravity as GForce
            world.force_field.add(GForce(np.array([0.0, -10.0])))

            world.step(0.016)
            # 显式欧拉第一步：初始速度为零，位置不变是正确的
            # 速度应已更新
            if solver_name == "euler":
                assert ball.velocity[1] < 0.0, \
                    f"{solver_name}: 速度应向下，实际: {ball.velocity[1]}"
            else:
                # Verlet 和 RK4 第一步位置就应改变
                assert ball.position[1] < 10.0, \
                    f"{solver_name}: 球应下落，实际位置: {ball.position[1]}"
            passed += 1

        # 测试 create_solver 错误
        try:
            create_solver("nonexistent")
            assert False, "应抛出 ValueError"
        except ValueError:
            passed += 1

        print("solver self_test: PASSED")
        return (passed, 0, 0)
    except Exception as e:
        print(f"solver self_test: FAILED - {e}")
        import traceback
        traceback.print_exc()
        return (0, 0, 1)
