"""Body — 统一物体模型（2D/3D）。

Body 是物理仿真中的基本实体，封装位置、速度、质量、形状、材质等属性。
通过 ndarray 统一表示 2D [x,y] 和 3D [x,y,z]，提供维度无关的运动学操作。

设计原则：
    - 2D/3D 统一：内部用 ndarray，dim 属性区分维度
    - 不可变标识：每个 Body 有唯一 id
    - 半隐式欧拉积分：v ← v + a*dt, x ← x + v*dt
    - 力累积模式：每步清零合力，外部逐次施加
"""

from __future__ import annotations

import uuid
from dataclasses import dataclass, field
from typing import Optional

import numpy as np


@dataclass
class Material:
    """材质属性，影响碰撞响应和外观。

    Attributes:
        restitution: 恢复系数（0=完全非弹性，1=完全弹性）。
        friction: 摩擦系数。
        density: 密度（kg/m³），与体积相乘得质量。
        color: 渲染颜色（RGBA 元组，0-1 范围）。
        name: 材质名称。
    """

    restitution: float = 0.5
    friction: float = 0.3
    density: float = 1.0
    color: tuple[float, float, float, float] = (0.2, 0.6, 1.0, 1.0)
    name: str = "default"

    def __post_init__(self) -> None:
        """验证材质参数合法性。"""
        if not 0.0 <= self.restitution <= 1.0:
            raise ValueError(f"恢复系数应在 [0,1] 范围，实际: {self.restitution}")
        if self.friction < 0.0:
            raise ValueError(f"摩擦系数不能为负，实际: {self.friction}")
        if self.density <= 0.0:
            raise ValueError(f"密度必须为正，实际: {self.density}")


# ── 预设材质 ──────────────────────────────────────────────────

MATERIAL_STEEL = Material(
    restitution=0.3, friction=0.6, density=7.85,
    color=(0.6, 0.6, 0.7, 1.0), name="钢",
)
MATERIAL_RUBBER = Material(
    restitution=0.9, friction=0.9, density=1.2,
    color=(0.9, 0.2, 0.2, 1.0), name="橡胶",
)
MATERIAL_WOOD = Material(
    restitution=0.2, friction=0.5, density=0.7,
    color=(0.6, 0.4, 0.2, 1.0), name="木材",
)
MATERIAL_ICE = Material(
    restitution=0.1, friction=0.05, density=0.92,
    color=(0.8, 0.9, 1.0, 0.7), name="冰",
)


@dataclass
class Body:
    """物理物体 — 2D/3D 统一模型。

    维度由 position 向量的长度自动推断：len=2 → 2D，len=3 → 3D。

    Attributes:
        position: 位置向量 [x, y] 或 [x, y, z]（米）。
        velocity: 速度向量（米/秒）。
        mass: 质量（千克），可由 density * volume 计算。
        shape: 形状标识（"circle"/"rect"/"polygon"/"sphere"/"box"/"mesh"）。
        material: 材质属性。
        shape_params: 形状参数（如 {"radius": 0.5} 或 {"width": 1, "height": 2}）。
        angle: 朝向角（弧度，2D）或欧拉角（3D）。
        angular_velocity: 角速度。
        moment_of_inertia: 转动惯量，None 则自动计算。
        is_static: 是否为静态物体（不受力，不移动，如地面/墙壁）。
        label: 用户可见标签。
    """

    position: np.ndarray  # [x, y] 或 [x, y, z]
    velocity: np.ndarray = field(default_factory=lambda: np.zeros(2))
    mass: float = 1.0
    shape: str = "circle"
    material: Material = field(default_factory=Material)
    shape_params: dict = field(default_factory=dict)
    angle: float = 0.0
    angular_velocity: float = 0.0
    moment_of_inertia: Optional[float] = None
    is_static: bool = False
    label: str = ""

    # ── 内部状态 ──
    _id: str = field(default_factory=lambda: str(uuid.uuid4())[:8])
    _force_accum: np.ndarray = field(default_factory=lambda: np.zeros(2))
    _torque_accum: float = 0.0

    def __post_init__(self) -> None:
        """初始化后验证和填充默认值。"""
        # 确保是 float64 数组
        self.position = np.asarray(self.position, dtype=np.float64)
        self.velocity = np.asarray(self.velocity, dtype=np.float64)
        # force_accum 维度与 position 匹配
        if len(self._force_accum) != self.dim:
            self._force_accum = np.zeros(self.dim, dtype=np.float64)
        # 自动标签
        if not self.label:
            self.label = f"{self.shape}_{self._id}"
        # 自动计算转动惯量
        if self.moment_of_inertia is None:
            self.moment_of_inertia = self._compute_moment_of_inertia()

    # ── 只读属性 ──────────────────────────────────────────────

    @property
    def dim(self) -> int:
        """空间维度：2 或 3。"""
        return len(self.position)

    @property
    def speed(self) -> float:
        """速率（速度的模）。"""
        return float(np.linalg.norm(self.velocity))

    @property
    def kinetic_energy(self) -> float:
        """动能 = 0.5 * m * v²。"""
        return 0.5 * self.mass * self.speed ** 2

    @property
    def momentum(self) -> np.ndarray:
        """动量 = m * v。"""
        return self.mass * self.velocity

    # ── 力累积接口 ────────────────────────────────────────────

    def apply_force(self, force: np.ndarray) -> None:
        """施加力（累积模式，每步开始时自动清零）。

        Args:
            force: 力矢量 [Fx, Fy] 或 [Fx, Fy, Fz]（牛顿）。
        """
        if self.is_static:
            return
        force = np.asarray(force, dtype=np.float64)
        if len(force) != self.dim:
            raise ValueError(f"力维度 {len(force)} 与物体维度 {self.dim} 不匹配")
        self._force_accum = self._force_accum + force

    def apply_torque(self, torque: float) -> None:
        """施加扭矩（累积模式）。

        Args:
            torque: 扭矩值（牛顿·米）。
        """
        if self.is_static:
            return
        self._torque_accum += torque

    def apply_impulse(self, impulse: np.ndarray, point: Optional[np.ndarray] = None) -> None:
        """施加瞬时冲量，立即改变速度。

        Args:
            impulse: 冲量矢量 [Jx, Jy] 或 [Jx, Jy, Jz]（牛顿·秒）。
            point: 作用点（相对质心），为 None 则作用于质心。
        """
        if self.is_static:
            return
        impulse = np.asarray(impulse, dtype=np.float64)
        self.velocity = self.velocity + impulse / self.mass
        # 如果作用点偏离质心，产生角速度变化
        if point is not None and self.moment_of_inertia:
            point = np.asarray(point, dtype=np.float64)
            torque_impulse = float(np.cross(point, impulse)) if self.dim == 2 else 0.0
            if self.dim == 3:
                torque_impulse = float(np.linalg.norm(np.cross(point, impulse)))
            self.angular_velocity += torque_impulse / self.moment_of_inertia

    # ── 运动学积分 ────────────────────────────────────────────

    def integrate(self, dt: float) -> None:
        """半隐式欧拉积分：先更新速度，再更新位置。

        v(t+dt) = v(t) + a(t)*dt
        x(t+dt) = x(t) + v(t+dt)*dt

        Args:
            dt: 时间步长（秒）。
        """
        if self.is_static:
            return

        # 加速度 = 合力 / 质量（牛顿第二定律）
        acceleration = self._force_accum / self.mass

        # 半隐式欧拉：先速度，后位置
        self.velocity = self.velocity + acceleration * dt
        self.position = self.position + self.velocity * dt

        # 角速度积分
        if self.moment_of_inertia and self.moment_of_inertia > 0:
            angular_acc = self._torque_accum / self.moment_of_inertia
            self.angular_velocity += angular_acc * dt
            self.angle += self.angular_velocity * dt

    def clear_forces(self) -> None:
        """清零累积的力和扭矩（每步开始前调用）。"""
        self._force_accum = np.zeros(self.dim, dtype=np.float64)
        self._torque_accum = 0.0

    # ── 辅助方法 ──────────────────────────────────────────────

    def _compute_moment_of_inertia(self) -> float:
        """根据形状和质量自动计算转动惯量（2D）。"""
        if self.dim != 2:
            return 1.0  # 3D 需要惯性张量，暂简化

        shape_lower = self.shape.lower()
        if shape_lower == "circle":
            r = self.shape_params.get("radius", 0.5)
            return 0.5 * self.mass * r ** 2
        elif shape_lower == "rect":
            w = self.shape_params.get("width", 1.0)
            h = self.shape_params.get("height", 1.0)
            return (1.0 / 12.0) * self.mass * (w ** 2 + h ** 2)
        else:
            # 回退：视为质点
            return 1.0

    def clone(self) -> Body:
        """深拷贝物体（用于状态保存/回退）。"""
        import copy
        return copy.deepcopy(self)

    def to_dict(self) -> dict:
        """导出为字典（用于序列化）。"""
        return {
            "id": self._id,
            "label": self.label,
            "position": self.position.tolist(),
            "velocity": self.velocity.tolist(),
            "mass": self.mass,
            "shape": self.shape,
            "shape_params": self.shape_params,
            "material": {
                "name": self.material.name,
                "restitution": self.material.restitution,
                "friction": self.material.friction,
                "density": self.material.density,
            },
            "angle": self.angle,
            "angular_velocity": self.angular_velocity,
            "is_static": self.is_static,
        }


# ── self_test ─────────────────────────────────────────────────────


def self_test() -> tuple[int, int, int]:
    """自测试：验证 Body 的创建、力累积、积分和属性计算。"""
    try:
        # 1. 创建 2D 物体
        body = Body(
            position=np.array([0.0, 10.0]),
            velocity=np.array([0.0, 0.0]),
            mass=1.0,
            shape="circle",
            shape_params={"radius": 0.5},
            material=MATERIAL_RUBBER,
            label="测试球",
        )
        assert body.dim == 2, f"维度应为 2，实际: {body.dim}"
        assert body.label == "测试球"
        assert body.speed == 0.0
        assert body.kinetic_energy == 0.0

        # 2. 施加力和积分
        gravity = np.array([0.0, -9.81])
        body.apply_force(gravity)
        body.integrate(dt=0.016)

        # 速度应向下增加
        assert body.velocity[1] < 0.0, "重力应使速度向下"
        assert body.position[1] < 10.0, "位置应下降"

        # 3. 静态物体不受力
        ground = Body(
            position=np.array([0.0, 0.0]),
            is_static=True,
            shape="rect",
            shape_params={"width": 20, "height": 0.5},
            label="地面",
        )
        ground.apply_force(np.array([0.0, -9.81]))
        ground.integrate(0.016)
        assert ground.velocity[0] == 0.0 and ground.velocity[1] == 0.0, \
            "静态物体不应移动"

        # 4. 动能验证
        body2 = Body(
            position=np.array([0.0, 0.0]),
            velocity=np.array([3.0, 4.0]),
            mass=2.0,
        )
        expected_ke = 0.5 * 2.0 * (3.0**2 + 4.0**2)  # = 25.0
        assert abs(body2.kinetic_energy - expected_ke) < 1e-10, \
            f"动能应为 {expected_ke}，实际: {body2.kinetic_energy}"

        # 5. 冲量测试
        body3 = Body(
            position=np.array([0.0, 0.0]),
            velocity=np.array([0.0, 0.0]),
            mass=1.0,
        )
        body3.apply_impulse(np.array([10.0, 0.0]))
        assert body3.velocity[0] == 10.0, f"冲量后速度应为 10，实际: {body3.velocity[0]}"

        # 6. to_dict 测试
        d = body.to_dict()
        assert "id" in d
        assert d["label"] == "测试球"
        assert isinstance(d["position"], list)

        print("body self_test: PASSED")
        return (6, 0, 0)
    except Exception as e:
        print(f"body self_test: FAILED - {e}")
        import traceback
        traceback.print_exc()
        return (0, 0, 1)
