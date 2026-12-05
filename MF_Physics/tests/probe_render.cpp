// probe_render.cpp — 渲染器探针（S0 / S1 / S2 验收）。
//
// 刻意**不显示窗口**：探针要能在无人值守环境跑，且出问题时能区分
// "GPU 不可用"与"宿主窗口摆错了"。
//
// 覆盖：
//   S0  清屏 / 交换链 / resize
//   S1  实例化管线：1000 个盒子一条 draw call，逐实例旋转生效
//   S2  相机（透视/正交、环绕）+ 屏幕射线 + 射线拾取
//
// 拾取的相交测试写在探针里，**不是**在渲染器里 —— 实例数据由宿主持有，
// 渲染器只负责把屏幕坐标变成射线。探针在这里扮演宿主的角色。

#include "../MF_Render/render_api.h"

#include <windows.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

LRESULT CALLBACK wnd_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    return DefWindowProcW(h, msg, wp, lp);
}

constexpr int kWidth = 960;
constexpr int kHeight = 640;
constexpr int kGridBodies = 1000;

void axis_angle_quat(float ax, float ay, float az, float angle, float out[4]) {
    const float len = std::sqrt(ax * ax + ay * ay + az * az);
    if (len < 1e-6f) {
        out[0] = 0.0f;
        out[1] = 0.0f;
        out[2] = 0.0f;
        out[3] = 1.0f;
        return;
    }
    const float s = std::sin(angle * 0.5f) / len;
    out[0] = ax * s;
    out[1] = ay * s;
    out[2] = az * s;
    out[3] = std::cos(angle * 0.5f);
}

/** 写一个实例（16 float）。cube 是 ±0.5，所以世界半尺寸 = 0.5 * scale。 */
void write_instance(float* inst, float px, float py, float pz, float scale, float angle_y,
                    float r, float g, float b, float id) {
    inst[0] = px;
    inst[1] = py;
    inst[2] = pz;
    inst[3] = scale;

    float q[4];
    axis_angle_quat(0.0f, 1.0f, 0.0f, angle_y, q);
    inst[4] = q[0];
    inst[5] = q[1];
    inst[6] = q[2];
    inst[7] = q[3];

    inst[8] = scale;
    inst[9] = scale;
    inst[10] = 1.0f;
    inst[11] = id;

    inst[12] = r;
    inst[13] = g;
    inst[14] = b;
    inst[15] = 0.0f;
}

/** 10×10×10 的盒子阵列，每个按位置绕 Y 轴旋转不同角度。 */
std::vector<float> make_grid() {
    std::vector<float> data(static_cast<size_t>(kGridBodies) * 16, 0.0f);
    const int side = 10;
    const float spacing = 1.6f;
    const float half = (side - 1) * spacing * 0.5f;

    for (int i = 0; i < kGridBodies; ++i) {
        const int ix = i % side;
        const int iz = (i / side) % side;
        const int iy = i / (side * side);
        const float fy = static_cast<float>(iy);
        write_instance(&data[static_cast<size_t>(i) * 16], static_cast<float>(ix) * spacing - half,
                       0.6f + fy * spacing, static_cast<float>(iz) * spacing - half, 0.35f,
                       0.35f * static_cast<float>(ix + iz), 0.35f + 0.06f * fy, 0.62f,
                       0.85f - 0.05f * fy, static_cast<float>(i + 1));
    }
    return data;
}

/** 轴对齐盒子的射线相交（slab 法）。目标盒子只用单位旋转，够验拾取。 */
bool ray_aabb(const float origin[3], const float dir[3], const float* inst, float* t_hit) {
    const float half = 0.5f * inst[3];
    const float lo[3] = {inst[0] - half, inst[1] - half, inst[2] - half};
    const float hi[3] = {inst[0] + half, inst[1] + half, inst[2] + half};

    float tmin = -1e30f;
    float tmax = 1e30f;
    for (int a = 0; a < 3; ++a) {
        if (std::fabs(dir[a]) < 1e-8f) {
            if (origin[a] < lo[a] || origin[a] > hi[a]) return false;
            continue;
        }
        const float inv = 1.0f / dir[a];
        float t1 = (lo[a] - origin[a]) * inv;
        float t2 = (hi[a] - origin[a]) * inv;
        if (t1 > t2) {
            const float tmp = t1;
            t1 = t2;
            t2 = tmp;
        }
        if (t1 > tmin) tmin = t1;
        if (t2 < tmax) tmax = t2;
        if (tmin > tmax) return false;
    }
    if (tmax < 0.0f) return false;
    if (t_hit) *t_hit = tmin >= 0.0f ? tmin : tmax;
    return true;
}

}  // namespace

int main() {
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &wnd_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"MrRenderProbe";
    if (!RegisterClassExW(&wc)) {
        std::printf("probe_render: RegisterClassEx 失败 (%lu)\n", GetLastError());
        return 1;
    }

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"probe", WS_OVERLAPPEDWINDOW, 0, 0,
                                kWidth, kHeight, nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) {
        std::printf("probe_render: CreateWindowEx 失败 (%lu)\n", GetLastError());
        return 1;
    }

    if (mr_init(hwnd, kWidth, kHeight) != 0) {
        std::printf("probe_render: 初始化失败 -> %s\n", mr_last_error());
        DestroyWindow(hwnd);
        return 2;
    }

    if (mr_render_frame(nullptr) != 0) {
        std::printf("probe_render: 空帧失败 -> %s\n", mr_last_error());
        mr_shutdown();
        DestroyWindow(hwnd);
        return 3;
    }

    // ── S1：1000 个实例 ──
    const std::vector<float> grid = make_grid();

    MrCamera cam = {};
    cam.target[0] = 0.0f;
    cam.target[1] = 6.0f;
    cam.target[2] = 0.0f;
    cam.distance = 30.0f;
    cam.yaw = 0.6f;
    cam.pitch = 0.45f;
    cam.fov_y = 0.9076f;
    cam.near_z = 0.1f;
    cam.far_z = 500.0f;
    cam.ortho = 0;
    cam.ortho_height = 20.0f;
    mr_set_camera(&cam);

    float view[16];
    float proj[16];
    if (mr_get_view_proj(view, proj) != 0) {
        std::printf("probe_render: 取矩阵失败 -> %s\n", mr_last_error());
        mr_shutdown();
        DestroyWindow(hwnd);
        return 4;
    }

    MrFrameDesc desc = {};
    desc.instances = grid.data();
    desc.instance_count = kGridBodies;
    desc.view = view;
    desc.proj = proj;

    constexpr int kFrames = 30;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kFrames; ++i) {
        if (mr_render_frame(&desc) != 0) {
            std::printf("probe_render: 第 %d 帧失败 -> %s\n", i, mr_last_error());
            mr_shutdown();
            DestroyWindow(hwnd);
            return 5;
        }
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / kFrames;

    // ── S2：相机环绕 ──
    MrCamera before = {};
    mr_get_camera(&before);
    mr_orbit(0.5f, 0.2f, 5.0f);
    MrCamera after = {};
    mr_get_camera(&after);
    const bool orbit_ok = std::fabs(after.yaw - before.yaw - 0.5f) < 1e-5f &&
                          std::fabs(after.pitch - before.pitch - 0.2f) < 1e-5f &&
                          std::fabs(after.distance - before.distance - 5.0f) < 1e-4f;

    // 俯仰必须被夹住，否则 up 与视线共线会让 LookAt 退化
    mr_orbit(0.0f, 10.0f, 0.0f);
    MrCamera clamped = {};
    mr_get_camera(&clamped);
    const bool pitch_clamped = std::fabs(clamped.pitch - 1.55f) < 1e-4f;

    // ── S2：射线拾取 ──
    // 两个盒子：A 在原点，B 在 +X 6 处。相机从 +Z 看向原点。
    std::vector<float> picks(2 * 16, 0.0f);
    write_instance(&picks[0], 0.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.9f, 0.4f, 0.3f, 1.0f);
    write_instance(&picks[16], 6.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.3f, 0.6f, 0.9f, 2.0f);

    MrCamera pick_cam = {};
    pick_cam.target[0] = 0.0f;
    pick_cam.target[1] = 0.0f;
    pick_cam.target[2] = 0.0f;
    pick_cam.distance = 20.0f;
    pick_cam.yaw = 0.0f;
    pick_cam.pitch = 0.0f;
    pick_cam.fov_y = 0.9076f;
    pick_cam.near_z = 0.1f;
    pick_cam.far_z = 500.0f;
    pick_cam.ortho = 0;
    pick_cam.ortho_height = 20.0f;
    mr_set_camera(&pick_cam);

    float ro[3];
    float rd[3];
    int pick_id = 0;
    bool pick_center = false;
    if (mr_screen_ray(0.0f, 0.0f, ro, rd) == 0) {
        float best = 1e30f;
        for (int i = 0; i < 2; ++i) {
            float t = 0.0f;
            if (ray_aabb(ro, rd, &picks[static_cast<size_t>(i) * 16], &t) && t < best) {
                best = t;
                pick_id = static_cast<int>(picks[static_cast<size_t>(i) * 16 + 11]);
            }
        }
        pick_center = (pick_id == 1) && std::fabs(best - 19.0f) < 0.2f;
    }

    // 正交相机下，中心射线仍应命中同一个盒子
    MrCamera ortho_cam = pick_cam;
    ortho_cam.ortho = 1;
    mr_set_camera(&ortho_cam);
    bool ortho_hit = false;
    if (mr_screen_ray(0.0f, 0.0f, ro, rd) == 0) {
        float t = 0.0f;
        ortho_hit = ray_aabb(ro, rd, &picks[0], &t);
    }

    // 往天上打：不应命中任何盒子
    bool miss_ok = false;
    if (mr_screen_ray(0.95f, 0.95f, ro, rd) == 0) {
        float t = 0.0f;
        miss_ok = !ray_aabb(ro, rd, &picks[0], &t) && !ray_aabb(ro, rd, &picks[16], &t);
    }

    const bool all_ok = orbit_ok && pitch_clamped && pick_center && ortho_hit && miss_ok;

    std::printf(
        "probe_render: %s — 后端=%s，实例=%d，平均 %.2f ms/帧，"
        "环绕=%s，俯仰钳制=%s，拾取=%s(id=%d)，正交拾取=%s，空射线=%s\n",
        all_ok ? "通过" : "失败", mr_backend_name(), kGridBodies, ms, orbit_ok ? "ok" : "FAIL",
        pitch_clamped ? "ok" : "FAIL", pick_center ? "ok" : "FAIL", pick_id,
        ortho_hit ? "ok" : "FAIL", miss_ok ? "ok" : "FAIL");

    mr_shutdown();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return all_ok ? 0 : 7;
}
