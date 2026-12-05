// compute/kernels.hpp — 跨域计算内核。
//
// 按"内核种类"组织，而不是按物理域：
//   邻域搜索  → 经典力学碰撞、天体近邻力、SPH
//   模板计算  → 电磁/热传导/流体（待实现）
//   FFT       → 电磁泊松、量子分裂算符（待实现）
//   特征值    → 量子束缚态、稳定性分析（待实现）
//   稀疏求解  → 量子 Crank–Nicolson、隐式热传导（待实现）
//   ODE       → 相对论测地线、高精度轨迹（待实现）
//
// 域会一直加，内核只有这六种。这一轮先把**邻域搜索**做成真的，
// 其余五个给出接口与"为什么还没做"。

#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace mf {
namespace compute {

// ── 邻域搜索：均匀网格（2D）────────────────────────────────────────────────
//
// 现在的宽相位是 O(N²) 全配对。均匀网格把配对限制到相邻格子，
// 平均每个粒子只与 k 个邻居比较 → O(N·k)。
//
// 为什么选均匀网格而不是 BVH：粒子尺寸接近时网格的常数更小、实现更简单，
// 且天然可并行（格子之间无写冲突）。尺寸差异大时再换 BVH。

class UniformGrid2D {
public:
    void clear() {
        cell_of_.clear();
        buckets_.clear();
        cell_size_ = 1.0;
    }

    /** 建立索引。cell_size 建议取 2 倍平均半径。 */
    void build(const double* x, const double* y, std::size_t n, double cell_size) {
        clear();
        if (!(cell_size > 0.0)) cell_size = 1.0;
        cell_size_ = cell_size;
        cell_of_.assign(n, 0);
        buckets_.clear();
        buckets_.reserve(n * 2);

        for (std::size_t i = 0; i < n; ++i) {
            const std::int64_t cx = cell_coord(x[i]);
            const std::int64_t cy = cell_coord(y[i]);
            buckets_[key(cx, cy)].push_back(static_cast<int>(i));
        }
    }

    /**
     * 查询与圆 (px,py,radius) 相交的粒子索引，写入 out。
     * @return 写入个数（可能大于 capacity，此时只写了前 capacity 个）。
     */
    int query(const double* x, const double* y, double px, double py, double radius,
              int* out, int capacity) const {
        if (!(radius >= 0.0) || capacity <= 0) return 0;

        const std::int64_t lo_x = cell_coord(px - radius);
        const std::int64_t hi_x = cell_coord(px + radius);
        const std::int64_t lo_y = cell_coord(py - radius);
        const std::int64_t hi_y = cell_coord(py + radius);

        const double r2 = radius * radius;
        int written = 0;
        for (std::int64_t cx = lo_x; cx <= hi_x; ++cx) {
            for (std::int64_t cy = lo_y; cy <= hi_y; ++cy) {
                const auto it = buckets_.find(key(cx, cy));
                if (it == buckets_.end()) continue;
                for (const int idx : it->second) {
                    const std::size_t i = static_cast<std::size_t>(idx);
                    const double dx = x[i] - px;
                    const double dy = y[i] - py;
                    if (dx * dx + dy * dy <= r2) {
                        if (written < capacity) out[written] = idx;
                        ++written;
                    }
                }
            }
        }
        return written;
    }

    std::size_t cell_count() const { return buckets_.size(); }
    double cell_size() const { return cell_size_; }

private:
    std::int64_t cell_coord(double v) const {
        return static_cast<std::int64_t>(std::floor(v / cell_size_));
    }

    /** 把二维格子坐标压成一个 64 位键；同类内核都用这一套，避免各写一份哈希。 */
    static std::int64_t key(std::int64_t cx, std::int64_t cy) {
        return (cx << 32) ^ (cy & 0xffffffffLL);
    }

    double cell_size_ = 1.0;
    std::vector<char> cell_of_;  // 预留：将来做"格子归属"查询
    std::unordered_map<std::int64_t, std::vector<int>> buckets_;
};

// ── 尚未实现的内核：接口先行 ────────────────────────────────────────────────
//
// 统一约定：`xxx_available()` 返回是否可用，`xxx_reason()` 在不可用时
// 给出**可读原因**。这比返回一个裸 bool 有用 —— 界面与日志能直接显示。

inline bool fft_available() { return false; }
inline const char* fft_reason() {
    return "FFT 内核未实现（阶段 6：电磁泊松 + 量子分裂算符共用）";
}

inline bool eigen_available() { return false; }
inline const char* eigen_reason() {
    return "特征值内核未实现（阶段 6：量子束缚态 + 稳定性分析共用）";
}

inline bool sparse_solve_available() { return false; }
inline const char* sparse_solve_reason() {
    return "稀疏线性求解未实现（阶段 6：量子 Crank–Nicolson、隐式热传导）";
}

inline bool ode_available() { return false; }
inline const char* ode_reason() {
    return "高精度 ODE 内核未实现（阶段 7：相对论测地线）";
}

}  // namespace compute
}  // namespace mf
