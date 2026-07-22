"""MF_Physics — 多功能物理仿真工具包。

包含经典力学(mechanics)、粒子系统(particles)、电磁学(electromagnetism)、
天体物理(astrophysics)、热力学(thermodynamics)等子模块。

所有公开函数通过 core.registry 的 @register 装饰器注册，
返回统一的 PhysicsObject 结果容器。
"""

__version__ = "0.1.0"

from .core import (
    PhysicsObject,
    register,
    dispatch,
    World,
    Body,
    Material,
    Force,
    Gravity,
    Spring,
    Drag,
    ConstantForce,
    Buoyancy,
    ForceField,
    Solver,
    EulerSolver,
    VerletSolver,
    RK4Solver,
    create_solver,
    Scene,
    SceneItem,
    Camera2D,
    Camera3D,
)

__all__ = [
    "PhysicsObject",
    "register",
    "dispatch",
    "World",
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
    "Scene",
    "SceneItem",
    "Camera2D",
    "Camera3D",
]


def self_test():
    """自测所有子包，汇总最终结果。"""
    import importlib
    import os
    import pkgutil

    pkg_path = os.path.dirname(__file__)
    skip = {"core", "tests", "temp", "__pycache__", "utils"}

    grand_total_pass = 0
    grand_total_fail = 0
    grand_total_error = 0

    print("=" * 60)
    print("MF_Physics 全局包 self_test")
    print("=" * 60)

    # 先测 core（手动导入，因为它在 skip 列表中）
    try:
        from . import core as core_pkg
        for module_name in [
            "physics_object", "registry", "body", "force", "world", "solver", "scene"
        ]:
            try:
                mod = importlib.import_module(f".core.{module_name}", package=__package__)
                if hasattr(mod, "self_test"):
                    try:
                        p_pass, p_fail, p_error = mod.self_test()
                        grand_total_pass += p_pass
                        grand_total_fail += p_fail
                        grand_total_error += p_error
                    except Exception as e:
                        grand_total_error += 1
                        print(f"  core.{module_name}: ERROR running self_test - {e}")
            except Exception as e:
                grand_total_error += 1
                print(f"  core.{module_name}: ERROR importing - {e}")
    except Exception as e:
        grand_total_error += 1
        print(f"  core: ERROR importing package - {e}")

    # 遍历其他子包
    for _, subpkg_name, is_pkg in pkgutil.iter_modules([pkg_path]):
        if not is_pkg or subpkg_name in skip or subpkg_name.startswith("_"):
            continue
        try:
            pkg = importlib.import_module(f".{subpkg_name}", package=__package__)
        except Exception as e:
            grand_total_error += 1
            print(f"  {subpkg_name}: ERROR importing package - {e}")
            continue
        if not hasattr(pkg, "self_test"):
            print(f"  {subpkg_name}: no self_test")
            continue
        try:
            p_pass, p_fail, p_error = pkg.self_test()
            grand_total_pass += p_pass
            grand_total_fail += p_fail
            grand_total_error += p_error
        except Exception as e:
            grand_total_error += 1
            print(f"  {subpkg_name}: ERROR running self_test - {e}")

    total = grand_total_pass + grand_total_fail + grand_total_error
    print()
    print(f"总计: {total} 个测试, {grand_total_pass} 通过, {grand_total_fail} 失败, {grand_total_error} 错误")
    print("=" * 60)
    return (grand_total_pass, grand_total_fail, grand_total_error)
