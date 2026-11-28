"""config_manager — 配置管理器单例。

读取和管理 config.json 中的全局配置。
整个程序只有一个 ConfigManager 实例（单例模式），
提供点号路径访问，如 config.get("physics.default_dt")。

类比：就像整个项目的"管家"——要什么配置找他就行。
"""

import json
import os
from typing import Any

class ConfigManager:

    _instance = None

    def __new__(cls):
        if cls._instance is None:
            cls._instance = super().__new__(cls)
        return cls._instance