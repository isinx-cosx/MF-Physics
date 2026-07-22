"""Force — 统一力/场模型。

Force 是施加在 Body 上的力的抽象基类。所有力（重力、弹力、阻尼、电磁力等）
实现 compute(body, t) 方法返回力矢量。

设计原则：
    - 统一接口：compute(body, t) → ndarray
    - 可组合：ForceField 将多个力叠加为一个
    - 与 World 集成：World 遍历 forces 列表施加到每个 Body
"""

from __future__ import annotations

from abc import ABC, abstractmethod
from typing import Optional

import numpy as np


class Force(ABC):
    """力的抽象基类。

    所有力必须实现 compute(body, t)，返回作用在 body 上的力矢量。
    """

    @abstractmethod
    def compute(self, body, t: float) -> np.ndarray:
        """计算作用在物体上的力矢量。

        Args:
            body: Body 实例，从中读取位置、速度、质量等属性。
            t: 当前仿真时间（秒）。

        Returns:
            力矢量 [Fx, Fy] 或 [Fx, Fy, Fz]（牛顿）。
        """
        ...

    def __repr__(self) -> str:
        return f"{self.__class__.__name__}()"


# ═══════════════════════════════════════════════════════════════════
#  基本力类型
# ═══════════════════════════════════════════════════════════════════


class Gravity(Force):
    """重力 — 施加恒定的向下加速度。

    F = m * g

    Attributes:
        g: 重力加速度矢量 [gx, gy] 或 [gx, gy, gz]（米/秒²）。
           默认 [0, -9.81]（地球表面）。
    """

    def __init__(self, g: Optional[np.ndarray] = None) -> None:
        self.g = np.asarray(g, dtype=np.float64) if g is not None else np.array([0.0, -9.81])

    def compute(self, body, t: float) -> np.ndarray:
        """F = m * g。"""
        return body.mass * self.g

    def __repr__(self) -> str:
        return f"Gravity(g={self.g.tolist()})"


class Spring(Force):
    """弹簧力 — 胡克定律 + 可选的阻尼。

    F = -k * (|d| - rest_length) * d_hat - damping * v_rel

    Attributes:
        anchor: 弹簧固定端位置。
        stiffness: 刚度系数 k（牛顿/米）。
        rest_length: 自然长度（米），为 None 则取初始锚点距离。
        damping: 阻尼系数（牛顿·秒/米）。
    """

    def __init__(
        self,
        anchor: np.ndarray,
        stiffness: float = 100.0,
        rest_length: Optional[float] = None,
        damping: float = 0.0,
    ) -> None:
        self.anchor = np.asarray(anchor, dtype=np.float64)
        self.stiffness = stiffness
        self.rest_length = rest_length
        self.damping = damping

    def compute(self, body, t: float) -> np.ndarray:
        """F = -k*(|d|-L0)*d̂ - c*v。"""
        d = body.position - self.anchor  # 从锚点指向物体
        dist = float(np.linalg.norm(d))
        if dist < 1e-12:
            return np.zeros(body.dim, dtype=np.float64)

        rest = self.rest_length if self.rest_length is not None else 0.0
        d_hat = d / dist

        # 弹簧回复力
        force_spring = -self.stiffness * (dist - rest) * d_hat

        # 阻尼力（沿弹簧方向的相对速度分量）
        if self.damping > 0:
            v_along_spring = np.dot(body.velocity, d_hat)
            force_damping = -self.damping * v_along_spring * d_hat
        else:
            force_damping = np.zeros(body.dim, dtype=np.float64)

        return force_spring + force_damping

    def __repr__(self) -> str:
        return (
            f"Spring(anchor={self.anchor.tolist()}, k={self.stiffness}, "
            f"L0={self.rest_length}, c={self.damping})"
        )


class Drag(Force):
    """阻力 — 与速度成正比的阻尼力。

    F = -b * v （线性阻力）
    或 F = -b * |v| * v （二次阻力，用于高速流体）

    Attributes:
        coefficient: 阻力系数 b。
        quadratic: True 则为二次阻力（v²），False 为线性。
    """

    def __init__(self, coefficient: float = 0.1, quadratic: bool = False) -> None:
        self.coefficient = coefficient
        self.quadratic = quadratic

    def compute(self, body, t: float) -> np.ndarray:
        """F = -b * v 或 F = -b * |v| * v。"""
        v = body.velocity
        speed = float(np.linalg.norm(v))
        if speed < 1e-12:
            return np.zeros(body.dim, dtype=np.float64)

        if self.quadratic:
            return -self.coefficient * speed * v
        else:
            return -self.coefficient * v

    def __repr__(self) -> str:
        kind = "quadratic" if self.quadratic else "linear"
        return f"Drag(c={self.coefficient}, {kind})"


class ConstantForce(Force):
    """恒力 — 大小和方向不变的力。

    适用于推力、风力、电场力（匀强电场）等。
    """

    def __init__(self, force: np.ndarray) -> None:
        self.force = np.asarray(force, dtype=np.float64)

    def compute(self, body, t: float) -> np.ndarray:
        """直接返回恒定力矢量。"""
        return self.force.copy()

    def __repr__(self) -> str:
        return f"ConstantForce(F={self.force.tolist()})"


class Buoyancy(Force):
    """浮力 — 阿基米德原理。

    F = -ρ_fluid * V_submerged * g

    Attributes:
        fluid_density: 流体密度（kg/m³），默认 1000（水）。
        gravity: 重力加速度矢量。
        submerged_ratio: 浸没比例（0-1），简化模型。
    """

    def __init__(
        self,
        fluid_density: float = 1000.0,
        gravity: Optional[np.ndarray] = None,
        submerged_ratio: float = 1.0,
    ) -> None:
        self.fluid_density = fluid_density
        self.g = np.asarray(gravity, dtype=np.float64) if gravity is not None else np.array([0.0, -9.81])
        self.submerged_ratio = submerged_ratio

    def compute(self, body, t: float) -> np.ndarray:
        """F = -ρ_fluid * V * g。V 由 mass/density 估算。"""
        volume = body.mass / body.material.density if body.material.density > 0 else 0.0
        # 浮力方向与重力相反
        g_dir = self.g / np.linalg.norm(self.g)
        return -self.fluid_density * volume * self.submerged_ratio * self.g


# ═══════════════════════════════════════════════════════════════════
#  力场组合器
# ═══════════════════════════════════════════════════════════════════


class ForceField(Force):
    """力场组合器 — 将多个 Force 叠加为一个。

    用法：
        field = ForceField([Gravity(), Drag(0.1), Spring(anchor=[0,0], k=50)])
        force = field.compute(body, t)  # 返回合力矢量

    可叠加：ForceField 本身也是 Force，可嵌套。
    """

    def __init__(self, forces: Optional[list[Force]] = None) -> None:
        self.forces: list[Force] = forces if forces is not None else []

    def add(self, force: Force) -> None:
        """添加一个力。"""
        self.forces.append(force)

    def remove(self, force: Force) -> None:
        """移除一个力。"""
        self.forces.remove(force)

    def compute(self, body, t: float) -> np.ndarray:
        """叠加所有子力的合力。"""
        if not self.forces:
            return np.zeros(body.dim, dtype=np.float64)

        total = np.zeros(body.dim, dtype=np.float64)
        for force in self.forces:
            total = total + force.compute(body, t)
        return total

    def __repr__(self) -> str:
        inner = ", ".join(repr(f) for f in self.forces)
        return f"ForceField([{inner}])"


# ── self_test ─────────────────────────────────────────────────────


def self_test() -> tuple[int, int, int]:
    """自测试：验证各力类型的计算正确性。"""
    try:
        from .body import Body  # 延迟导入避免循环

        body = Body(
            position=np.array([0.0, 5.0]),
            velocity=np.array([2.0, 0.0]),
            mass=2.0,
        )

        # 1. 重力
        g = Gravity(np.array([0.0, -9.81]))
        f_g = g.compute(body, 0.0)
        assert f_g[0] == 0.0
        assert f_g[1] == -19.62, f"重力应为 -19.62，实际: {f_g[1]}"

        # 2. 弹簧力
        spring = Spring(anchor=np.array([0.0, 0.0]), stiffness=100.0, rest_length=3.0)
        f_s = spring.compute(body, 0.0)
        # body 在 (0,5)，锚点在 (0,0)，距离=5，自然长度=3
        # F = -100*(5-3)*[0,1] = [0, -200]
        assert abs(f_s[1] + 200.0) < 1.0, f"弹簧力 y 分量应为约 -200，实际: {f_s[1]}"

        # 3. 线性阻力
        drag = Drag(coefficient=0.5)
        f_d = drag.compute(body, 0.0)
        # v=[2,0], F=-0.5*[2,0]=[-1,0]
        assert abs(f_d[0] + 1.0) < 1e-10, f"阻力 x 分量应为 -1，实际: {f_d[0]}"

        # 4. 恒力
        cf = ConstantForce(np.array([10.0, 0.0]))
        f_c = cf.compute(body, 0.0)
        assert f_c[0] == 10.0

        # 5. ForceField 叠加
        field = ForceField([Gravity(np.array([0.0, -10.0])), Drag(0.5)])
        f_total = field.compute(body, 0.0)
        # 重力: [0, -20] + 阻力: [-1, 0] = [-1, -20]
        assert abs(f_total[0] + 1.0) < 1e-10, f"合力 x 分量应为 -1，实际: {f_total[0]}"
        assert abs(f_total[1] + 20.0) < 1e-10, f"合力 y 分量应为 -20，实际: {f_total[1]}"

        # 6. 静态物体不受力影响（力计算仍返回，但 Body 不累积）
        static_body = Body(position=np.array([0.0, 0.0]), is_static=True)
        f_on_static = g.compute(static_body, 0.0)
        assert f_on_static[1] == -9.81  # 力计算本身不受 is_static 影响

        print("force self_test: PASSED")
        return (6, 0, 0)
    except Exception as e:
        print(f"force self_test: FAILED - {e}")
        import traceback
        traceback.print_exc()
        return (0, 0, 1)
