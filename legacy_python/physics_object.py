"""PhysicsObject — 统一物理计算结果容器。

所有物理计算函数都返回 PhysicsObject 实例，
这样 UI 层就知道从哪取结果、从哪看错误。

类比：就像考试答题卡——题目可以不同，但答案都填在同样的格子里。
"""

# ========== 第 1 步：导入 ==========
from typing import Any, Optional
from dataclasses import dataclass, field

# ========== 第 2 步：定义 PhysicsObject 类 ==========
@dataclass
class PhysicsObject:
    """物理计算结果统一容器"""
    result: Any = None
    steps: list = field(default_factory=list)
    meaning: str = ""
    error: Optional[str] = None
    data: dict = field(default_factory=dict)

# ========== 第 3 步：添加 ok 属性 ==========
    @property
    def ok(self) -> bool:
        """无错误时返回 True。"""
        return self.error is None

# ========== 第 4 步：__repr__ 方法 ==========
    def __repr__(self) -> str:
        """打印时显示可读信息"""
        if self.error:
            return f"PhysicsObject(error={self.error!r})"
        return f"PhysicsObject(result={self.result!r}, meaning={self.meaning!r})"

# ========== 第 5 步：to_dict 方法 ==========
    def to_dict(self) -> dict:
        """将结果转为字典，便于序列化。"""
        return {
            "result": self.result,
            "steps": self.steps,
            "meaning": self.meaning,
            "error": self.error,
            "data": self.data
        }

# ========== 第 6 步：self_test 函数 ==========
def self_test() -> tuple[int, int, list[str]]:
    """自测试 PhysicsObject 类。

    Returns:
        (passed, failed, errors) — 通过数、失败数、错误信息列表。
    """
    passed = 0
    failed = 0
    errors: list[str] = []

    try:
        # 测试 1：创建 PhysicsObject，验证字段有值
        obj = PhysicsObject(result=9.81, meaning="重力加速度")
        assert obj.result == 9.81, "result 应该是 9.81"
        assert obj.meaning == "重力加速度", "meaning 应该是 '重力加速度'"
        assert obj.steps == [], "steps 默认应该是空列表"
        assert obj.data == {}, "data 默认应该是空字典"
        passed += 1
    except AssertionError as e:
        failed += 1
        errors.append(str(e))

    try:
        # 测试 2：error=None 时 ok 是 True
        obj = PhysicsObject(result=42)
        assert obj.ok is True, "error=None 时 ok 应该是 True"
        passed += 1
    except AssertionError as e:
        failed += 1
        errors.append(str(e))

    try:
        # 测试 3：error 有值时 ok 是 False
        obj = PhysicsObject(result=0, error="计算失败")
        assert obj.ok is False, "error 有值时 ok 应该是 False"
        passed += 1
    except AssertionError as e:
        failed += 1
        errors.append(str(e))

    try:
        # 测试 4：to_dict() 返回完整字典
        obj = PhysicsObject(result=3.14, meaning="圆周率", error="出错了")
        d = obj.to_dict()
        assert "result" in d, "字典应有 result 键"
        assert "steps" in d, "字典应有 steps 键"
        assert "meaning" in d, "字典应有 meaning 键"
        assert "error" in d, "字典应有 error 键"
        assert "data" in d, "字典应有 data 键"
        passed += 1
    except AssertionError as e:
        failed += 1
        errors.append(str(e))

    print(f"physics_object self_test: {passed} 通过, {failed} 失败")
    return (passed, failed, errors)

# ========== 第 7 步：模块入口 ==========
if __name__ == "__main__":
    p, f, e = self_test()
    if e:
        for err in e:
            print(f"  错误: {err}")
    print(f"结果: {p} 通过, {f} 失败, {len(e)} 错误")