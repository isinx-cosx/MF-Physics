// material.hpp — 材质参数与预设（仅头文件）。
//
// 只放**宏观现象学**参数，不放微观推导：摩擦系数、恢复系数这类量
// 本质上是实验拟合值，没有第一性原理公式，写"推导"是欺骗。
// 预设值取自工程手册的常见量级，用于让预置场景一上手就有合理手感。

#pragma once

namespace mf {

struct Material {
    /// 密度 kg/m³。配合形状面积/体积算质量。
    double density = 1000.0;

    /// 恢复系数 e ∈ [0, 1]。1 = 完全弹性，0 = 完全非弹性。
    /// 注意真实材料的 e **随相对速度变化**，这里按常数处理，
    /// 在低速（< 1 m/s）下与实测偏差较大 —— 属已知简化。
    double restitution = 0.2;

    /// 静摩擦系数（物体开始滑动前）。
    double friction_static = 0.6;

    /// 动摩擦系数（滑动中）。物理上恒有 friction_kinetic ≤ friction_static。
    double friction_kinetic = 0.4;

    /// 线性阻尼 1/s。与速度成正比，用于模拟空气/介质耗散 c = -damping * v。
    double linear_damping = 0.0;

    /// 角阻尼 1/s。
    double angular_damping = 0.0;

    /**
     * 滚动阻力系数（无因次）。
     *
     * 纯滚动时理想刚体不会有任何能量损失，球会永远滚下去 —— 与直觉不符。
     * 真实原因是接触区发生微小变形，产生一个与角速度相反的力矩
     * M = μr·N·R。这里按这个式子施加，μr 的典型量级是 0.001–0.05
     * （钢轮在钢轨上约 0.001，橡胶轮在沥青上约 0.02）。
     */
    double rolling_resistance = 0.01;
};

namespace materials {

// 字段顺序：density, restitution, friction_static, friction_kinetic,
//           linear_damping, angular_damping, rolling_resistance
inline Material steel() { return {7850.0, 0.55, 0.74, 0.57, 0.02, 0.02, 0.001}; }
inline Material rubber() { return {1100.0, 0.80, 1.15, 0.90, 0.05, 0.05, 0.020}; }
inline Material ice() { return {917.0, 0.10, 0.10, 0.03, 0.01, 0.01, 0.002}; }
inline Material wood() { return {700.0, 0.35, 0.50, 0.30, 0.03, 0.03, 0.015}; }
inline Material stone() { return {2700.0, 0.25, 0.65, 0.45, 0.04, 0.04, 0.030}; }
inline Material foam() { return {50.0, 0.05, 0.80, 0.60, 0.15, 0.15, 0.050}; }

/** 引擎缺省材质：中性值，避免用户不指定材质时得到极端手感。 */
inline Material neutral() { return {}; }

/** 按名字取预设；未知名字返回 false，由调用方决定如何报错。 */
inline bool by_name(const char* name, Material& out) {
    if (!name) return false;
    const Material* m = nullptr;
    // 用比较而非 string 映射，避免在此处引入 <string> 依赖
    const char* names[6] = {"steel", "rubber", "ice", "wood", "stone", "foam"};
    const Material vals[6] = {steel(), rubber(), ice(), wood(), stone(), foam()};
    for (int i = 0; i < 6; ++i) {
        bool same = true;
        for (int j = 0; names[i][j] || name[j]; ++j) {
            if (names[i][j] != name[j]) { same = false; break; }
        }
        if (same) { m = &vals[i]; break; }
    }
    if (!m) return false;
    out = *m;
    return true;
}

}  // namespace materials
}  // namespace mf
