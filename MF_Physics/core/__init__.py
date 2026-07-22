"""MF_Physics Core — 物理引擎公共核心。

包含：
    - PhysicsObject: 统一物理计算结果容器
    - Registry: 函数注册与调度
    - World: 世界容器
    - Body: 物体模型
    - Force: 力/场模型
    - Solver: 求解器框架
    - Scene: 场景图
"""

from .physics_object import PhysicsObject
from .registry import register, dispatch, get_registered_functions, list_registered
from .body import Body, Material
from .force import Force, Gravity, Spring, Drag, ConstantForce, Buoyancy, ForceField
from .solver import Solver, EulerSolver, VerletSolver, RK4Solver, create_solver
from .world import World
from .scene import Scene, SceneItem, Camera2D, Camera3D

__all__ = [
    "PhysicsObject",
    "register",
    "dispatch",
    "get_registered_functions",
    "list_registered",
    "Body",
    "Material",
    "Force",
    "Gravity",
    "Spring",
    "Drag",
    "ConstantForce",
    "Buoyancy",
    "ForceField",
    "Solver",
    "EulerSolver",
    "VerletSolver",
    "RK4Solver",
    "create_solver",
    "World",
    "Scene",
    "SceneItem",
    "Camera2D",
    "Camera3D",
]
