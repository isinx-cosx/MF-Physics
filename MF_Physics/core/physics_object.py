"""PhysicsObject — 统一物理仿真计算结果容器。

PhysicsObject 是 MF_Physics 中所有函数的统一返回类型，
封装仿真结果、计算步骤、物理意义、可视化数据等。
对标 MF-Mathematics 的 MathObject。
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any, Optional


@dataclass
class PhysicsObject:
    """统一的物理仿真结果对象。

    Attributes:
        result: 主要计算结果（数值、状态向量、轨迹等任意类型）。
        steps: 求解步骤列表，每步是一条简短描述。
        meaning: 物理意义或原理说明（可选）。
        error: 错误信息，正常计算结果时为空字符串。
        data: 附加的可视化数据（位置、速度、力矢量等）。
        module: 所属模块名（由 register 装饰器自动设置）。
        action: 函数动作名（由 register 装饰器自动设置）。
    """

    result: Any = None
    steps: list[str] = field(default_factory=list)
    meaning: str = ""
    error: str = ""
    data: Optional[dict] = None
    module: str = ""
    action: str = ""

    @property
    def ok(self) -> bool:
        """是否正常（无错误）。"""
        return self.error == ""

    def __repr__(self) -> str:
        if self.error:
            return f"PhysicsObject(error='{self.error}')"
        return (
            f"PhysicsObject(result={self.result!r}, "
            f"module='{self.module}', action='{self.action}')"
        )

    def to_dict(self) -> dict:
        """转换为字典。"""
        return {
            "result": str(self.result) if self.result is not None else None,
            "steps": self.steps,
            "meaning": self.meaning,
            "error": self.error,
            "module": self.module,
            "action": self.action,
        }


def self_test() -> tuple[int, int, int]:
    """自测试：验证 PhysicsObject 的创建和 to_dict() 方法。"""
    try:
        import numpy as np

        obj = PhysicsObject(
            result=np.array([1.0, 2.0, 3.0]),
            steps=["step1: 初始化位置", "step2: 应用重力", "step3: 更新速度"],
            meaning="自由落体运动模拟",
            error="",
            data={
                "positions": [[0, 10], [0, 9.5], [0, 9.0]],
                "velocities": [[0, 0], [0, -0.5], [0, -1.0]],
            },
            module="mechanics",
            action="free_fall",
        )

        d = obj.to_dict()
        assert "result" in d, "to_dict() 缺少 result 键"
        assert "steps" in d, "to_dict() 缺少 steps 键"
        assert "meaning" in d, "to_dict() 缺少 meaning 键"
        assert "error" in d, "to_dict() 缺少 error 键"
        assert "module" in d, "to_dict() 缺少 module 键"
        assert "action" in d, "to_dict() 缺少 action 键"
        assert d["error"] == "", f"error 值不匹配: {d['error']}"
        assert d["module"] == "mechanics", f"module 值不匹配: {d['module']}"
        assert d["action"] == "free_fall", f"action 值不匹配: {d['action']}"
        assert obj.ok, "ok 属性应为 True"

        # 测试错误状态
        err_obj = PhysicsObject(error="质量不能为负数")
        assert not err_obj.ok, "ok 属性应为 False"
        assert "质量不能为负数" in str(err_obj)

        print("physics_object self_test: PASSED")
        return (1, 0, 0)
    except Exception as e:
        print(f"physics_object self_test: FAILED - {e}")
        return (0, 0, 1)
