// compute/data.hpp — SoA 容器与确定性归约。
//
// 两件事放在一起，是因为它们服务同一个目的：**让"顺序"可控**。
//   · SoA 让同字段在内存里连续 —— SIMD 的前提，也是缓存的前提；
//   · 确定性归约让"求和顺序"与线程数无关 —— 否则并行一开，
//     同一场景的两次运行结果就不一样，教学复现直接失效。

#pragma once

#include <cstddef>
#include <vector>

namespace mf {
namespace compute {

/**
 * 粒子的 SoA 布局（AoS → SoA）。
 *
 * 现在的 Body 是 `std::vector<Body>`（AoS）：一个体的 x/y/vx/vy 分散在
 * 结构体里，SIMD 要先把字段挑出来。SoA 让同类字段连续，4 路 AVX2
 * 直接一条指令处理 4 个粒子。
 *
 * ⚠ 这是**新增的并行数据结构**，不是替换 Body —— 经典力学现在用 Body 表达
 * 语义（形状/材质/约束），迁移是阶段 3 的事。先让数据层存在并被测试覆盖，
 * 再谈迁移。
 */
class ParticleSoA {
public:
    std::size_t size() const { return x_.size(); }
    bool empty() const { return x_.empty(); }
    void clear() {
        x_.clear();
        y_.clear();
        vx_.clear();
        vy_.clear();
        mass_.clear();
    }

    void reserve(std::size_t n) {
        x_.reserve(n);
        y_.reserve(n);
        vx_.reserve(n);
        vy_.reserve(n);
        mass_.reserve(n);
    }

    void push(double x, double y, double vx, double vy, double mass) {
        x_.push_back(x);
        y_.push_back(y);
        vx_.push_back(vx);
        vy_.push_back(vy);
        mass_.push_back(mass);
    }

    void resize(std::size_t n) {
        x_.resize(n);
        y_.resize(n);
        vx_.resize(n);
        vy_.resize(n);
        mass_.resize(n);
    }

    double* x() { return x_.data(); }
    double* y() { return y_.data(); }
    double* vx() { return vx_.data(); }
    double* vy() { return vy_.data(); }
    double* mass() { return mass_.data(); }
    const double* x() const { return x_.data(); }
    const double* y() const { return y_.data(); }
    const double* vx() const { return vx_.data(); }
    const double* vy() const { return vy_.data(); }
    const double* mass() const { return mass_.data(); }

private:
    std::vector<double> x_;
    std::vector<double> y_;
    std::vector<double> vx_;
    std::vector<double> vy_;
    std::vector<double> mass_;
};

/**
 * 确定性的求和：分块累加，块数**固定**，与线程数无关。
 *
 * 为什么不能直接累加：浮点加法不满足结合律。
 *   串行：(((a+b)+c)+d)
 *   并行：((a+b) + (c+d))
 * 两者可能差最后一位 —— 于是"同输入不同输出"，教学演示无法复现。
 *
 * 这里的约定是：**元素 i 永远落在第 (i % kBlocks) 块**。
 * 并行版只要按同样的方式分块（哪怕每块在不同线程累加），
 * 最后按块号顺序合并，结果与串行**逐位相同**。
 *
 * 块数取 16：足够填满主流核数，又不至于让块间合并的误差变大。
 */
constexpr std::size_t kReduceBlocks = 16;

inline double deterministic_sum(const double* v, std::size_t n) {
    double partial[kReduceBlocks] = {};
    for (std::size_t i = 0; i < n; ++i) {
        partial[i % kReduceBlocks] += v[i];
    }
    double total = 0.0;
    for (std::size_t b = 0; b < kReduceBlocks; ++b) {
        total += partial[b];
    }
    return total;
}

/** 同样的规则，但直接在 SoA 的某一列上求和。 */
inline double deterministic_sum_column(const double* col, std::size_t n) {
    return deterministic_sum(col, n);
}

}  // namespace compute
}  // namespace mf
