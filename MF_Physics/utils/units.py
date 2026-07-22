"""单位与量纲工具。

提供物理量的单位转换、量纲检查和 SI 前缀支持。
"""

from __future__ import annotations

from typing import Optional

# ── SI 前缀乘数 ──────────────────────────────────────────────

SI_PREFIXES: dict[str, float] = {
    "y": 1e-24, "z": 1e-21, "a": 1e-18, "f": 1e-15,
    "p": 1e-12, "n": 1e-9, "μ": 1e-6, "u": 1e-6, "m": 1e-3,
    "c": 1e-2, "d": 1e-1,
    "": 1.0,
    "da": 1e1, "h": 1e2, "k": 1e3, "M": 1e6,
    "G": 1e9, "T": 1e12, "P": 1e15, "E": 1e18,
}

# ── 常用单位转换 ──────────────────────────────────────────────

# 角度
RAD_TO_DEG = 180.0 / 3.141592653589793
DEG_TO_RAD = 3.141592653589793 / 180.0

# 长度
INCH_TO_METER = 0.0254
FOOT_TO_METER = 0.3048
MILE_TO_METER = 1609.344

# 速度
KMH_TO_MS = 1.0 / 3.6
MS_TO_KMH = 3.6

# 质量
POUND_TO_KG = 0.45359237

# 力
NEWTON_TO_LBF = 0.224809

# 能量
JOULE_TO_CAL = 0.239006
JOULE_TO_EV = 6.242e18

# 温度
def celsius_to_kelvin(c: float) -> float:
    """摄氏度 → 开尔文。"""
    return c + 273.15

def kelvin_to_celsius(k: float) -> float:
    """开尔文 → 摄氏度。"""
    return k - 273.15

def fahrenheit_to_celsius(f: float) -> float:
    """华氏度 → 摄氏度。"""
    return (f - 32.0) * 5.0 / 9.0

def celsius_to_fahrenheit(c: float) -> float:
    """摄氏度 → 华氏度。"""
    return c * 9.0 / 5.0 + 32.0


# ── 单位类 ────────────────────────────────────────────────────

class Unit:
    """带单位的物理量。

    Attributes:
        value: 数值（SI 单位）。
        symbol: 单位符号（如 "m"、"kg"、"N"）。
    """

    def __init__(self, value: float, symbol: str = "") -> None:
        self.value = value
        self.symbol = symbol

    def __repr__(self) -> str:
        if self.symbol:
            return f"{self.value} {self.symbol}"
        return str(self.value)

    def __float__(self) -> float:
        return self.value

    def convert_to(self, target_symbol: str) -> Unit:
        """转换到目标单位（简化版，仅支持预定义转换）。"""
        # 长度
        if self.symbol == "m" and target_symbol == "cm":
            return Unit(self.value * 100, "cm")
        if self.symbol == "cm" and target_symbol == "m":
            return Unit(self.value / 100, "m")
        if self.symbol == "m" and target_symbol == "km":
            return Unit(self.value / 1000, "km")
        if self.symbol == "km" and target_symbol == "m":
            return Unit(self.value * 1000, "m")
        # 速度
        if self.symbol == "m/s" and target_symbol == "km/h":
            return Unit(self.value * MS_TO_KMH, "km/h")
        if self.symbol == "km/h" and target_symbol == "m/s":
            return Unit(self.value * KMH_TO_MS, "m/s")
        # 角度
        if self.symbol == "rad" and target_symbol == "deg":
            return Unit(self.value * RAD_TO_DEG, "deg")
        if self.symbol == "deg" and target_symbol == "rad":
            return Unit(self.value * DEG_TO_RAD, "rad")
        return Unit(self.value, self.symbol)


# ── 常用物理常数 ──────────────────────────────────────────────

GRAVITATIONAL_CONSTANT = 6.67430e-11   # G (m³/kg·s²)
SPEED_OF_LIGHT = 299792458.0            # c (m/s)
PLANCK_CONSTANT = 6.62607015e-34       # h (J·s)
BOLTZMANN_CONSTANT = 1.380649e-23      # k_B (J/K)
AVOGADRO_NUMBER = 6.02214076e23        # N_A (mol⁻¹)
ELECTRON_CHARGE = 1.602176634e-19      # e (C)
ELECTRON_MASS = 9.10938356e-31         # m_e (kg)
PROTON_MASS = 1.67262192e-27           # m_p (kg)
VACUUM_PERMITTIVITY = 8.8541878128e-12 # ε₀ (F/m)
VACUUM_PERMEABILITY = 1.25663706212e-6 # μ₀ (N/A²)
COULOMB_CONSTANT = 8.987551787e9       # k_e = 1/(4πε₀) (N·m²/C²)
STANDARD_GRAVITY = 9.80665             # g (m/s²)
EARTH_MASS = 5.972e24                  # M_⊕ (kg)
EARTH_RADIUS = 6.371e6                 # R_⊕ (m)
SOLAR_MASS = 1.989e30                  # M_⊙ (kg)
ASTRONOMICAL_UNIT = 1.495978707e11     # AU (m)


def self_test() -> tuple[int, int, int]:
    """自测试：验证单位转换和常数。"""
    try:
        # 温度转换
        assert abs(celsius_to_kelvin(0) - 273.15) < 1e-6
        assert abs(fahrenheit_to_celsius(32)) < 1e-6
        assert abs(celsius_to_fahrenheit(100) - 212) < 1e-6

        # 单位转换
        u = Unit(1.0, "m")
        cm = u.convert_to("cm")
        assert abs(float(cm) - 100.0) < 1e-6

        u2 = Unit(3.6, "km/h")
        ms = u2.convert_to("m/s")
        assert abs(float(ms) - 1.0) < 1e-6

        # 常数验证
        assert COULOMB_CONSTANT > 8.9e9

        print("units self_test: PASSED")
        return (3, 0, 0)
    except Exception as e:
        print(f"units self_test: FAILED - {e}")
        return (0, 0, 1)
