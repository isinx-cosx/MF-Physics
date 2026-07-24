"""units — 单位转换与物理常数。

这个模块提供：
1. 温度等物理量的单位转换函数
2. 常用转换因子（角度、长度、速度、质量等）
3. 20+ 物理常数（光速、普朗克常数、万有引力常数等）
4. Unit 类：带单位的物理量，支持转换

类比：就像一个"换算表"+"物理数据手册"。
"""

import math
from dataclasses import dataclass

# 常用转换比例
RAD_TO_DEG = 180.0/math.pi
DEG_TO_RAD = math.pi/180.0
INCH_TO_METER = 0.0254
FOOT_TO_METER = 0.3048
MILE_TO_METER = 1609.344
KMH_TO_MS = 1000.0/3600.0
MS_TO_KMH = 3.6
POUND_TO_KG = 0.45359237
NEWTON_TO_LBF = 0.224809
JOULE_TO_CAL = 0.239006
JOULE_TO_EV = 6.242e18
ATM_TO_PA = 101325.0
BAR_TO_PA = 100000.0
HP_TO_WATT = 745.7

# 物理常数
GRAVITATIONAL_CONSTANT = 6.67430e-11	# 万有引力常数 G (m³/kg/s²)
STANDARD_GRAVITY = 9.80665	# 标准重力加速度 g (m/s²)
SPEED_OF_LIGHT = 299792458.0	# 真空中光速 c (m/s)
PLANCK_CONSTANT = 6.62607015e-34	# 普朗克常数 h (J·s)
BOLTZMANN_CONSTANT = 1.380649e-23	# 玻尔兹曼常数 k_B (J/K)
AVOGADRO_NUMBER = 6.02214076e23	# 阿伏伽德罗常数 N_A
ELECTRON_CHARGE = 1.602176634e-19	# 电子电荷 e (C)
ELECTRON_MASS = 9.10938356e-31	# 电子质量 m_e (kg)
PROTON_MASS = 1.67262192e-27	# 质子质量 m_p (kg)
VACUUM_PERMITTIVITY = 8.8541878128e-12	# 真空介电常数 ε₀ (F/m)
VACUUM_PERMEABILITY = 1.25663706212e-6	# 真空磁导率 μ₀ (N/A²)
COULOMB_CONSTANT = 8.9875517923e9	# 库仑常数 k_e (N·m²/C²)
EARTH_MASS = 5.972e24	# 地球质量 (kg)
EARTH_RADIUS = 6.371e6	# 地球半径 (m)
ASTRONOMICAL_UNIT = 1.495978707e11	# 天文单位 AU (m)

@dataclass
class Unit:
    """带单位的物理量"""
    value: float
    symbol: str
    _conversions = {
        ("m", "cm"): 100.0,
        ("cm", "m"): 0.01,
        ("m", "km"): 0.001,
        ("km", "m"): 1000.0,
        ("m/s", "km/h"): 3.6,
        ("km/h", "m/s"): 1.0 / 3.6,
        ("rad", "deg"): RAD_TO_DEG,
        ("deg", "rad"): DEG_TO_RAD,
    }

    def __float__(self) -> float:
        """float(Unit) 直接取数值"""
        return self.value

    def convert_to(self, target: str) -> "Unit":
        """转换到目标单位（支持 m↔cm↔km 等）。"""
        if self.symbol == target:
            return Unit(self.value, self.symbol)
        factor = self._conversions.get((self.symbol, target))

        if factor is None:
            raise ValueError(f"不支持从 {self.symbol} 转换到 {target}")

        return Unit(self.value * factor, target)

def celsius_to_kelvin(c: float) -> float:
    """摄氏度转开尔文"""
    return c + 273.15

def kelvin_to_celsius(k: float) -> float:
    """开尔文转摄氏度"""
    return k - 273.15

def fahrenheit_to_celsius(f: float) -> float:
    """华氏度转摄氏度"""
    return (f - 32) * 5/9

def celsius_to_fahrenheit(c: float) -> float:
    """摄氏度转华氏度"""
    return c * 9/5 + 32

def self_test() -> tuple[int, int, list[str]]:
    """自测试。

    Returns:
        (passed, failed, errors)
    """
    passed = 0
    failed = 0
    errors: list[str] = []

    try:
        assert abs(celsius_to_kelvin(0) - 273.15) < 1e-9, "0°C 应该是 273.15K"
        assert abs(fahrenheit_to_celsius(32) - 0.0) < 1e-9, "32°F 应该是 0°C"
        assert abs(celsius_to_fahrenheit(100) - 212.0) < 1e-9, "100°C 应该是 212°F"
        passed += 1
    except AssertionError as e:
        failed += 1
        errors.append(str(e))

    try:
        u = Unit(9.81, "m/s²")
        assert abs(float(u) - 9.81) < 1e-9, "float() 应该返回值"
        assert u.symbol == "m/s²"
        passed += 1
    except AssertionError as e:
        failed += 1
        errors.append(str(e))

    try:
        u = Unit(1.0, "m")
        result = u.convert_to("cm")
        assert abs(result.value - 100.0) < 1e-9, "1m 应该是 100cm"

        v = Unit(3.6, "km/h")
        result2 = v.convert_to("m/s")
        assert abs(result2.value - 1.0) < 1e-9, "3.6km/h 应该是 1m/s"
        passed += 1
    except AssertionError as e:
        failed += 1
        errors.append(str(e))

    try:
        u = Unit(1.0, "m")
        u.convert_to("光年")
        failed += 1
        errors.append("m → 光年应该报错但没报错")
    except ValueError:
        passed += 1

    try:
        assert 2.9e8 < SPEED_OF_LIGHT < 3.1e8, "光速应该在 3e8 左右"
        assert 6.6e-34 < PLANCK_CONSTANT < 6.7e-34, "普朗克常数应该在 6.6e-34 左右"
        passed += 1
    except AssertionError as e:
        failed += 1
        errors.append(str(e))

    print(f"units self_test: {passed} 通过, {failed} 失败")
    return (passed, failed, errors)


if __name__ == "__main__":
    p, f, e = self_test()
    for err in e:
        print(f"  错误: {err}")
    print(f"结果: {p} 通过, {f} 失败, {len(e)} 错误")