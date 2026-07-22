"""MF_Physics 工具模块。

包含：
    - units: 单位转换与物理常数
    - config_manager: 配置读写
"""

from .units import (
    RAD_TO_DEG, DEG_TO_RAD,
    GRAVITATIONAL_CONSTANT, SPEED_OF_LIGHT,
    PLANCK_CONSTANT, BOLTZMANN_CONSTANT,
    ELECTRON_CHARGE, ELECTRON_MASS, PROTON_MASS,
    COULOMB_CONSTANT, STANDARD_GRAVITY,
    EARTH_MASS, EARTH_RADIUS, SOLAR_MASS, ASTRONOMICAL_UNIT,
    Unit,
    celsius_to_kelvin, kelvin_to_celsius,
    fahrenheit_to_celsius, celsius_to_fahrenheit,
)
from .config_manager import ConfigManager, config

__all__ = [
    "RAD_TO_DEG", "DEG_TO_RAD",
    "GRAVITATIONAL_CONSTANT", "SPEED_OF_LIGHT",
    "PLANCK_CONSTANT", "BOLTZMANN_CONSTANT",
    "ELECTRON_CHARGE", "ELECTRON_MASS", "PROTON_MASS",
    "COULOMB_CONSTANT", "STANDARD_GRAVITY",
    "EARTH_MASS", "EARTH_RADIUS", "SOLAR_MASS", "ASTRONOMICAL_UNIT",
    "Unit",
    "celsius_to_kelvin", "kelvin_to_celsius",
    "fahrenheit_to_celsius", "celsius_to_fahrenheit",
    "ConfigManager", "config",
]
