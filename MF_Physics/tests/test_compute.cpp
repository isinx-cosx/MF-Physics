// test_compute.cpp — compute/ 地基层的自检。
//
// 这一层不依赖引擎 DLL：它是纯头文件的数值/调度基础设施，
// 所以单独一个 exe，跑得快，也不受"引擎加载失败"影响。

#include "../compute/backend.hpp"
#include "../compute/data.hpp"
#include "../compute/kernels.hpp"
#include "../compute/types.hpp"

#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_passed = 0;
int g_failed = 0;

void check(bool ok, const std::string& msg) {
    if (ok) {
        ++g_passed;
    } else {
        ++g_failed;
        std::cout << "  FAIL: " << msg << "\n";
    }
}

void test_backend() {
    using namespace mf::compute;

    const BackendCaps serial = backend_caps(BackendKind::Serial);
    check(serial.available, "串行后端应始终可用");

    const BackendCaps threads = backend_caps(BackendKind::Threads);
    check(!threads.available, "多线程后端尚未实现");
    check(std::string(threads.reason).size() > 0, "不可用时必须给出原因（不能空字符串）");

    const BackendCaps gpu = backend_caps(BackendKind::Gpu);
    check(!gpu.available, "GPU 后端尚未实现");
    check(std::string(gpu.reason).size() > 0, "GPU 不可用时必须说明原因");

    // 回落到串行：必须能被读到，否则就是"静默降级"
    const BackendSelection sel = select_backend(BackendKind::Gpu);
    check(sel.effective == BackendKind::Serial, "GPU 不可用时应回落到串行");
    check(sel.fell_back, "回落事实必须被标记");
    check(std::string(sel.fallback_reason).size() > 0, "回落原因必须可读");

    // GPU 预留接口：一律失败，但不崩溃
    GpuDevice dev[4];
    check(gpu_enumerate(dev, 4) == 0, "GPU 枚举应返回 0（未实现）");
    check(!gpu_launch(nullptr, nullptr, 128), "GPU kernel 启动应返回 false（未实现）");
    check(std::string(gpu_last_error()).size() > 0, "GPU 错误信息不应为空");
}

void test_types() {
    using namespace mf::compute;

    const Complex a{1.0, 2.0};
    const Complex b{3.0, -1.0};
    const Complex c = a * b;
    check(std::fabs(c.re - 5.0) < 1e-12 && std::fabs(c.im - 5.0) < 1e-12,
          "复数乘法 (1+2i)(3−i) 应为 5+5i");

    check(std::fabs(modulus_sq(a) - 5.0) < 1e-12, "|1+2i|² 应为 5");
    const Complex d = conj(a);
    check(d.im == -2.0, "共轭应把虚部取反");

    // 洛伦兹因子：静止为 1；接近光速时被 max_beta 钳制，不发散
    const UnitSystem u = si_units();
    check(std::fabs(lorentz_gamma(0.0, u) - 1.0) < 1e-12, "静止时 γ = 1");

    const double g_fast = lorentz_gamma(0.999 * u.c, u);
    check(std::isfinite(g_fast) && g_fast > 1.0, "接近光速时 γ 应为有限且 > 1");

    // 超过 c 也不该发散（这正是钳制的意义）
    const double g_over = lorentz_gamma(10.0 * u.c, u);
    check(std::isfinite(g_over), "速度超过 c 时 γ 仍应有限（靠 max_beta 钳制）");

    // 玩具单位制：c 小，效应可见
    const UnitSystem toy = toy_units();
    check(toy.c < 100.0, "玩具单位制的光速应当很小");
}

void test_deterministic_sum() {
    using namespace mf::compute;

    // 整数求和：任何顺序都精确，验证分块逻辑本身
    std::vector<double> ones(100, 1.0);
    check(std::fabs(deterministic_sum(ones.data(), ones.size()) - 100.0) < 1e-12,
          "100 个 1.0 的和应为 100");

    // 非整数：结果必须**稳定**（多次调用逐位相同）
    std::vector<double> vals;
    for (int i = 0; i < 1000; ++i) vals.push_back(0.1);
    const double s1 = deterministic_sum(vals.data(), vals.size());
    const double s2 = deterministic_sum(vals.data(), vals.size());
    check(s1 == s2, "同一输入两次求和应逐位相同");
    check(std::fabs(s1 - 100.0) < 1e-9, "1000 个 0.1 应约等于 100");

    // 与朴素累加不同是**允许**的（精度各有取舍），但必须可复现。
    // 这里只记录差异量级，不强制相等。
    double naive = 0.0;
    for (const double v : vals) naive += v;
    check(std::fabs(naive - s1) < 1e-6, "分块与朴素累加的差异应在 1e-6 以内");
}

void test_soa() {
    using namespace mf::compute;

    ParticleSoA s;
    s.reserve(3);
    s.push(1.0, 2.0, 0.5, 0.0, 2.0);
    s.push(3.0, 4.0, 0.0, -1.0, 1.0);
    check(s.size() == 2, "SoA 应有 2 个粒子");
    check(s.x()[1] == 3.0 && s.vy()[1] == -1.0, "SoA 字段应按列连续存放");

    s.resize(4);
    check(s.size() == 4, "resize 后应有 4 个粒子");
    s.clear();
    check(s.size() == 0, "clear 后应为空");
}

void test_grid() {
    using namespace mf::compute;

    // 4 个点：(-1,0) (0,0) (1,0) (5,5)
    const std::vector<double> x{-1.0, 0.0, 1.0, 5.0};
    const std::vector<double> y{0.0, 0.0, 0.0, 5.0};

    UniformGrid2D grid;
    grid.build(x.data(), y.data(), x.size(), 2.0);
    check(grid.cell_count() >= 2, "应至少建立 2 个非空格子");

    int out[8];
    const int n = grid.query(x.data(), y.data(), 0.0, 0.0, 1.5, out, 8);
    check(n == 3, "以 (0,0) 为心、半径 1.5 应命中 3 个点（实得 " + std::to_string(n) + "）");
    if (n == 3) {
        bool has_far = false;
        for (int i = 0; i < n; ++i) {
            if (out[i] == 3) has_far = true;
        }
        check(!has_far, "远处的 (5,5) 不应被命中");
    }

    // 半径 0 只命中自身
    const int n0 = grid.query(x.data(), y.data(), 0.0, 0.0, 0.0, out, 8);
    check(n0 == 1, "半径 0 应只命中自身");

    // 容量不足时返回真实命中数，但只写前 capacity 个
    const int capped = grid.query(x.data(), y.data(), 0.0, 0.0, 1.5, out, 2);
    check(capped == 3, "容量不足时仍应返回真实命中数（便于上层扩容）");
}

void test_pending_kernels() {
    using namespace mf::compute;

    check(!fft_available(), "FFT 尚未实现");
    check(std::string(fft_reason()).size() > 0, "FFT 原因不应为空");
    check(!eigen_available(), "特征值尚未实现");
    check(std::string(eigen_reason()).size() > 0, "特征值原因不应为空");
    check(!sparse_solve_available(), "稀疏求解尚未实现");
    check(std::string(sparse_solve_reason()).size() > 0, "稀疏求解原因不应为空");
    check(!ode_available(), "ODE 尚未实现");
    check(std::string(ode_reason()).size() > 0, "ODE 原因不应为空");
}

}  // namespace

int main() {
    test_backend();
    test_types();
    test_deterministic_sum();
    test_soa();
    test_grid();
    test_pending_kernels();

    std::cout << "test_compute: " << g_passed << " 通过, " << g_failed << " 失败\n";
    return g_failed == 0 ? 0 : 1;
}
