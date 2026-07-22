"""配置管理器 — 读取和写入 config.json。

对标 MF-Mathematics 的 MF_Mathematics/utils/config_manager.py。
"""

from __future__ import annotations

import json
import os
from typing import Any


class ConfigManager:
    """统一的配置管理器（单例）。

    读取项目根目录的 config.json，提供类型安全的读写接口。
    """

    _instance: ConfigManager | None = None

    def __new__(cls) -> ConfigManager:
        if cls._instance is None:
            cls._instance = super().__new__(cls)
            cls._instance._loaded = False
        return cls._instance

    def __init__(self) -> None:
        if self._loaded:
            return
        self._loaded = True
        self._path: str = ""
        self.raw: dict[str, Any] = {}
        self._find_and_load()

    def _find_and_load(self) -> None:
        """查找并加载 config.json。"""
        # 从当前文件向上查找项目根目录
        current = os.path.dirname(os.path.abspath(__file__))
        for _ in range(5):
            candidate = os.path.join(current, "config.json")
            if os.path.exists(candidate):
                self._path = candidate
                break
            current = os.path.dirname(current)

        if not self._path:
            # 从 MF_Physics/utils/ 向上两级 → 项目根
            pkg_dir = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
            self._path = os.path.join(os.path.dirname(pkg_dir), "config.json")

        self.load()

    def load(self) -> None:
        """加载配置文件。"""
        try:
            if os.path.exists(self._path):
                with open(self._path, "r", encoding="utf-8") as f:
                    self.raw = json.load(f)
            else:
                self.raw = {}
        except (json.JSONDecodeError, OSError) as e:
            print(f"配置加载失败: {e}")
            self.raw = {}

    def save(self) -> None:
        """保存配置文件。"""
        try:
            with open(self._path, "w", encoding="utf-8") as f:
                json.dump(self.raw, f, ensure_ascii=False, indent=2)
        except OSError as e:
            print(f"配置保存失败: {e}")

    def get(self, *keys: str, default: Any = None) -> Any:
        """按路径获取配置值。

        Args:
            *keys: 配置路径，如 ("physics", "default_dt")。
            default: 默认值。

        Returns:
            配置值。
        """
        node = self.raw
        for key in keys:
            if isinstance(node, dict):
                node = node.get(key)
                if node is None:
                    return default
            else:
                return default
        return node

    def set(self, *keys_and_value: Any) -> None:
        """按路径设置配置值并保存。

        Args:
            *keys_and_value: 最后一个是值，前面是路径。
            如：config.set("physics", "default_dt", 0.032)
        """
        if len(keys_and_value) < 2:
            return
        *keys, value = keys_and_value
        node = self.raw
        for key in keys[:-1]:
            if key not in node:
                node[key] = {}
            node = node[key]
        node[keys[-1]] = value
        self.save()


# 全局单例
config = ConfigManager()


def self_test() -> tuple[int, int, int]:
    """自测试：验证配置读写。"""
    try:
        cfg = ConfigManager()
        assert cfg is ConfigManager(), "ConfigManager 应为单例"

        # 读取默认配置
        dt = cfg.get("physics", "default_dt")
        assert dt is not None, "应能读取 default_dt"

        gravity = cfg.get("physics", "gravity")
        assert isinstance(gravity, list), f"gravity 应为列表，实际: {type(gravity)}"

        # 不存在的路径
        missing = cfg.get("nonexistent", "key", default=42)
        assert missing == 42

        print("config_manager self_test: PASSED")
        return (3, 0, 0)
    except Exception as e:
        print(f"config_manager self_test: FAILED - {e}")
        return (0, 0, 1)
