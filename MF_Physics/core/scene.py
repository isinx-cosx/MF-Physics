"""Scene — 场景图（2D/3D 共享的数据结构）。

Scene 是介于 World 和 Viewport 之间的中间层，负责：
    - 管理场景中的可视化对象（Body 的可视化表示）
    - 提供相机/视口变换（2D 平移缩放、3D 投影）
    - 导出渲染数据（供 QGraphicsScene 或 OpenGL 使用）

设计原则：
    - 与物理 World 解耦：World 管理物理，Scene 管理可视
    - 双向同步：World.step() 后 Scene.sync_from_world() 刷新
    - 坐标系：Scene 使用物理坐标，Viewport 负责屏幕映射
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any, Optional, TYPE_CHECKING

import numpy as np

if TYPE_CHECKING:
    from .body import Body
    from .world import World


@dataclass
class Camera2D:
    """2D 正交相机。

    Attributes:
        center: 视口中心（世界坐标）。
        zoom: 缩放因子（1.0 = 原始大小）。
        width: 视口像素宽度。
        height: 视口像素高度。
    """

    center: np.ndarray = field(default_factory=lambda: np.array([0.0, 0.0]))
    zoom: float = 1.0
    width: int = 800
    height: int = 600

    def world_to_screen(self, pos: np.ndarray) -> tuple[float, float]:
        """世界坐标 → 屏幕像素坐标。

        Args:
            pos: 世界坐标 [x, y]。

        Returns:
            (px, py) 屏幕像素坐标。
        """
        sx = (pos[0] - self.center[0]) * self.zoom + self.width / 2
        sy = (self.center[1] - pos[1]) * self.zoom + self.height / 2  # y 轴翻转
        return (float(sx), float(sy))

    def screen_to_world(self, px: float, py: float) -> np.ndarray:
        """屏幕像素坐标 → 世界坐标。

        Args:
            px, py: 屏幕像素坐标。

        Returns:
            世界坐标 [x, y]。
        """
        wx = (px - self.width / 2) / self.zoom + self.center[0]
        wy = self.center[1] - (py - self.height / 2) / self.zoom
        return np.array([wx, wy], dtype=np.float64)

    def pan(self, dx: float, dy: float) -> None:
        """平移相机（屏幕像素偏移）。"""
        self.center[0] -= dx / self.zoom
        self.center[1] += dy / self.zoom

    def zoom_in(self, factor: float = 1.2) -> None:
        """放大。"""
        self.zoom *= factor

    def zoom_out(self, factor: float = 1.2) -> None:
        """缩小。"""
        self.zoom /= factor

    def fit_view(self, bounds: tuple[float, float, float, float]) -> None:
        """自适应视图：将所有物体框在视口内。

        Args:
            bounds: (x_min, y_min, x_max, y_max) 包围盒。
        """
        x_min, y_min, x_max, y_max = bounds
        w = x_max - x_min
        h = y_max - y_min
        if w < 1e-6 and h < 1e-6:
            return

        # 留 10% 边距
        margin = 0.1
        w *= (1 + 2 * margin)
        h *= (1 + 2 * margin)

        zoom_x = self.width / w if w > 0 else float('inf')
        zoom_y = self.height / h if h > 0 else float('inf')
        self.zoom = min(zoom_x, zoom_y)
        self.center = np.array([
            (x_min + x_max) / 2,
            (y_min + y_max) / 2,
        ], dtype=np.float64)


@dataclass
class Camera3D:
    """3D 透视相机（占位，Phase 4 实现）。"""
    position: np.ndarray = field(default_factory=lambda: np.array([5.0, 5.0, 10.0]))
    target: np.ndarray = field(default_factory=lambda: np.array([0.0, 0.0, 0.0]))
    up: np.ndarray = field(default_factory=lambda: np.array([0.0, 1.0, 0.0]))
    fov: float = 45.0
    near: float = 0.1
    far: float = 1000.0


@dataclass
class SceneItem:
    """场景中的可视化对象。

    Attributes:
        body_id: 关联的 Body._id。
        shape: 形状类型。
        params: 形状参数。
        color: 渲染颜色（RGBA）。
        angle: 旋转角（弧度）。
        data: 额外渲染数据。
    """

    body_id: str
    shape: str
    params: dict = field(default_factory=dict)
    position: np.ndarray = field(default_factory=lambda: np.zeros(2))
    color: tuple[float, float, float, float] = (0.2, 0.6, 1.0, 1.0)
    angle: float = 0.0
    label: str = ""
    data: dict = field(default_factory=dict)


class Scene:
    """场景图 — 管理可视化对象列表和相机。

    用法：
        scene = Scene()
        scene.sync_from_world(world)          # 从 World 刷新
        items = scene.get_visible_items()      # 获取渲染列表
        screen_pos = scene.camera.world_to_screen(pos)
    """

    def __init__(self, dim: int = 2) -> None:
        self.dim: int = dim
        self.items: list[SceneItem] = []
        self.camera: Camera2D | Camera3D

        if dim == 2:
            self.camera = Camera2D()
        else:
            self.camera = Camera3D()

        # 网格和背景
        self.grid_visible: bool = True
        self.grid_spacing: float = 1.0
        self.show_velocity_vectors: bool = False
        self.show_force_vectors: bool = False
        self.background_color: tuple[int, int, int] = (250, 251, 252)

    # ── 同步 ───────────────────────────────────────────────────

    def sync_from_world(self, world: World) -> None:
        """从 World 同步所有物体的可视化状态。

        Args:
            world: 物理世界实例。
        """
        # 清除不存在的物体
        body_ids = {b._id for b in world.bodies}
        self.items = [item for item in self.items if item.body_id in body_ids]

        # 更新现有物体 + 添加新物体
        existing_ids = {item.body_id for item in self.items}
        for body in world.bodies:
            if body._id in existing_ids:
                # 更新
                item = next(it for it in self.items if it.body_id == body._id)
                self._update_item(item, body)
            else:
                # 新增
                item = SceneItem(
                    body_id=body._id,
                    shape=body.shape,
                    params=body.shape_params,
                    position=body.position.copy(),
                    color=body.material.color,
                    angle=body.angle,
                    label=body.label,
                )
                self.items.append(item)

    @staticmethod
    def _update_item(item: SceneItem, body: Body) -> None:
        """用 Body 状态更新 SceneItem。"""
        item.position = body.position.copy()
        item.angle = body.angle
        item.params = dict(body.shape_params)
        item.color = body.material.color

    # ── 查询 ───────────────────────────────────────────────────

    def get_visible_items(self) -> list[SceneItem]:
        """获取所有可见物体的渲染列表。"""
        return self.items

    def get_item_at(self, world_pos: np.ndarray, tolerance: float = 0.5) -> Optional[SceneItem]:
        """查找指定世界坐标处的物体。

        Args:
            world_pos: 世界坐标。
            tolerance: 命中容差（世界单位）。

        Returns:
            命中的 SceneItem 或 None。
        """
        for item in reversed(self.items):  # 从上到下（后添加的在上面）
            dist = float(np.linalg.norm(item.position - world_pos))
            # 获取物体半径
            r = item.params.get("radius", item.params.get("width", 0.5))
            if dist < max(r, tolerance):
                return item
        return None

    # ── 包围盒 ────────────────────────────────────────────────

    def get_bounds(self) -> Optional[tuple[float, float, float, float]]:
        """计算所有物体的包围盒。

        Returns:
            (x_min, y_min, x_max, y_max) 或 None（若无物体）。
        """
        if not self.items:
            return None

        positions = np.array([item.position for item in self.items])
        x_min, y_min = positions.min(axis=0)
        x_max, y_max = positions.max(axis=0)

        # 扩展边距
        r_max = max(
            (it.params.get("radius", it.params.get("width", 0.5))
             for it in self.items),
            default=0.5,
        )
        return (
            float(x_min) - r_max,
            float(y_min) - r_max,
            float(x_max) + r_max,
            float(y_max) + r_max,
        )

    def fit_camera_to_scene(self) -> None:
        """自适应相机视图以包含所有物体。"""
        if isinstance(self.camera, Camera2D):
            bounds = self.get_bounds()
            if bounds:
                self.camera.fit_view(bounds)
            else:
                self.camera.center = np.array([0.0, 0.0])
                self.camera.zoom = 1.0

    # ── 序列化 ────────────────────────────────────────────────

    def to_dict(self) -> dict[str, Any]:
        """导出场景为字典。"""
        return {
            "dim": self.dim,
            "items": [
                {
                    "body_id": item.body_id,
                    "shape": item.shape,
                    "params": item.params,
                    "position": item.position.tolist(),
                    "color": list(item.color),
                    "angle": item.angle,
                    "label": item.label,
                }
                for item in self.items
            ],
            "camera": {
                "center": self.camera.center.tolist() if isinstance(self.camera, Camera2D) else [0, 0],
                "zoom": self.camera.zoom if isinstance(self.camera, Camera2D) else 1.0,
            },
        }


# ── self_test ─────────────────────────────────────────────────────


def self_test() -> tuple[int, int, int]:
    """自测试：验证 Scene 的创建、同步和坐标变换。"""
    try:
        from .body import Body
        from .world import World

        # 1. 创建场景
        scene = Scene(dim=2)
        assert scene.dim == 2
        assert isinstance(scene.camera, Camera2D)
        assert len(scene.items) == 0

        # 2. 世界同步
        world = World()
        world.add_body(Body(position=np.array([3.0, 4.0]), shape="circle", label="球A"))
        world.add_body(Body(position=np.array([-2.0, 1.0]), shape="rect", label="方块B"))

        scene.sync_from_world(world)
        assert len(scene.items) == 2
        assert scene.items[0].label == "球A"
        assert scene.items[1].label == "方块B"

        # 3. 坐标变换
        scene.camera = Camera2D(center=np.array([0.0, 0.0]), zoom=1.0, width=800, height=600)
        sx, sy = scene.camera.world_to_screen(np.array([0.0, 0.0]))
        assert sx == 400.0, f"屏幕 x 应为 400，实际: {sx}"
        assert sy == 300.0, f"屏幕 y 应为 300，实际: {sy}"

        # 屏幕 → 世界 往返
        world_pos = scene.camera.screen_to_world(400, 300)
        assert abs(world_pos[0]) < 1e-6 and abs(world_pos[1]) < 1e-6

        # 4. 包围盒
        bounds = scene.get_bounds()
        assert bounds is not None
        assert bounds[0] <= -2.0 and bounds[2] >= 3.0

        # 5. 移除物体同步
        world.remove_body(world.bodies[0])
        scene.sync_from_world(world)
        assert len(scene.items) == 1

        print("scene self_test: PASSED")
        return (5, 0, 0)
    except Exception as e:
        print(f"scene self_test: FAILED - {e}")
        import traceback
        traceback.print_exc()
        return (0, 0, 1)
