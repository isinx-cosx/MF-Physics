//! render3d.rs — 原生 3D 视口（路线 B：D3D11 子窗口）。
//!
//! 为什么用 STATIC 预定义类而不自己 RegisterClassW：
//! 我们不需要任何消息处理（画面由 D3D 交换链直接呈现），
//! 自己注册窗口类要写 WndProc、管 hInstance，多一层出错面。
//!
//! **失败只记日志，绝不让宿主起不来** —— 3D 视口是附加能力，
//! 它挂了不应该连带整个程序打不开。

use std::ffi::c_void;
use std::time::Duration;

use windows::core::w;
use windows::Win32::Foundation::{HWND, RECT};
use windows::Win32::UI::WindowsAndMessaging::{
    CreateWindowExW, GetClientRect, WINDOW_EX_STYLE, WS_CHILD, WS_CLIPSIBLINGS, WS_VISIBLE,
};

#[repr(C)]
struct MrCamera {
    target: [f32; 3],
    distance: f32,
    yaw: f32,
    pitch: f32,
    fov_y: f32,
    near_z: f32,
    far_z: f32,
    ortho: i32,
    ortho_height: f32,
}

#[repr(C)]
struct MrFrameDesc {
    instances: *const f32,
    instance_count: i32,
    view: *const f32,
    proj: *const f32,
}

#[link(name = "mf_render", kind = "dylib")]
unsafe extern "C" {
    fn mr_init(hwnd: *mut c_void, width: i32, height: i32) -> i32;
    fn mr_render_frame(desc: *const MrFrameDesc) -> i32;
    fn mr_last_error() -> *const u8;
    fn mr_backend_name() -> *const u8;
    fn mr_set_camera(cam: *const MrCamera) -> i32;
    fn mr_get_view_proj(view: *mut f32, proj: *mut f32) -> i32;
}

unsafe fn cstr(p: *const u8) -> String {
    if p.is_null() {
        return String::new();
    }
    // SAFETY: 渲染器保证返回以 NUL 结尾的静态字符串。
    unsafe { std::ffi::CStr::from_ptr(p as *const i8) }
        .to_string_lossy()
        .into_owned()
}

/// 测试场景：8×8×8 共 512 个球，逐实例给位置与颜色。
fn test_instances() -> Vec<f32> {
    const N: usize = 512;
    let mut v = vec![0f32; N * 16];
    let side = 8usize;
    let spacing = 1.5f32;
    let half = (side as f32 - 1.0) * spacing * 0.5;
    for i in 0..N {
        let ix = (i % side) as f32;
        let iz = ((i / side) % side) as f32;
        let iy = (i / (side * side)) as f32;
        let o = i * 16;
        v[o] = ix * spacing - half;
        v[o + 1] = 0.8 + iy * spacing;
        v[o + 2] = iz * spacing - half;
        v[o + 3] = 0.45; // scale.x
        v[o + 4] = 0.0; // quat x
        v[o + 5] = 0.0; // quat y
        v[o + 6] = 0.0; // quat z
        v[o + 7] = 1.0; // quat w
        v[o + 8] = 0.45;
        v[o + 9] = 0.45;
        v[o + 10] = 0.0; // shape kind
        v[o + 11] = (i + 1) as f32;
        v[o + 12] = 0.35 + 0.05 * iy;
        v[o + 13] = 0.65;
        v[o + 14] = 0.9 - 0.05 * iy;
        v[o + 15] = 0.0;
    }
    v
}

pub fn start(win: &tauri::WebviewWindow) -> Result<(), String> {
    let hwnd = win.hwnd().map_err(|e| format!("取主窗口句柄失败：{e}"))?;

    let mut rc = RECT::default();
    // SAFETY: hwnd 来自 Tauri，仍然有效。
    unsafe { GetClientRect(hwnd, &mut rc) }.map_err(|e| format!("GetClientRect 失败：{e}"))?;
    let cw = rc.right - rc.left;
    let ch = rc.bottom - rc.top;
    if cw < 600 || ch < 300 {
        return Err(format!("主窗口太小（{cw}x{ch}），不建 3D 视口"));
    }

    // 右侧 40% 给 3D，左侧留给 WebView2。
    let pane_w = cw * 2 / 5;
    let x = cw - pane_w;

    // SAFETY: 全部参数都是本进程内的合法值；STATIC 是系统预定义窗口类。
    let child: HWND = unsafe {
        CreateWindowExW(
            WINDOW_EX_STYLE(0),
            w!("STATIC"),
            w!(""),
            WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
            x,
            0,
            pane_w,
            ch,
            Some(hwnd),
            None,
            None,
            None,
        )
    }
    .map_err(|e| format!("CreateWindowExW 失败：{e}"))?;

    // SAFETY: child 是刚创建的合法 HWND。
    let code = unsafe { mr_init(child.0, pane_w, ch) };
    if code != 0 {
        // SAFETY: 渲染器保证返回有效 C 字符串。
        let msg = unsafe { cstr(mr_last_error()) };
        return Err(format!("mr_init 失败（{code}）：{msg}"));
    }
    // SAFETY: 同上。
    let backend = unsafe { cstr(mr_backend_name()) };
    crate::logging::info(&format!(
        "3D 视口已启动：{backend}，{pane_w}x{ch} @ x={x}"
    ));

    let cam = MrCamera {
        target: [0.0, 6.0, 0.0],
        distance: 34.0,
        yaw: 0.6,
        pitch: 0.45,
        fov_y: 0.9076,
        near_z: 0.1,
        far_z: 500.0,
        ortho: 0,
        ortho_height: 20.0,
    };
    // SAFETY: cam 是栈上有效结构。
    unsafe { mr_set_camera(&cam) };

    let instances = test_instances();
    std::thread::Builder::new()
        .name("mf-render3d".into())
        .spawn(move || {
            let mut view = [0f32; 16];
            let mut proj = [0f32; 16];
            loop {
                // SAFETY: 两个缓冲都是本线程栈上、长度正确。
                unsafe { mr_get_view_proj(view.as_mut_ptr(), proj.as_mut_ptr()) };
                let desc = MrFrameDesc {
                    instances: instances.as_ptr(),
                    instance_count: 512,
                    view: view.as_ptr(),
                    proj: proj.as_ptr(),
                };
                // SAFETY: desc 指向本线程持有的数据，调用期间不释放。
                let rc = unsafe { mr_render_frame(&desc) };
                if rc != 0 {
                    // SAFETY: 同上。
                    let msg = unsafe { cstr(mr_last_error()) };
                    crate::logging::warn(&format!("渲染帧失败（{rc}）：{msg}"));
                    std::thread::sleep(Duration::from_millis(500));
                }
                std::thread::sleep(Duration::from_millis(16));
            }
        })
        .map_err(|e| format!("启动渲染线程失败：{e}"))?;

    Ok(())
}
