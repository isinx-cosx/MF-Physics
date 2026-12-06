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

use windows::core::{s, w, PCWSTR};
use windows::Win32::Foundation::{HWND, RECT};
use windows::Win32::Graphics::Gdi::{GetDC, GetDeviceCaps, ReleaseDC, LOGPIXELSX};
use windows::Win32::System::LibraryLoader::{GetProcAddress, LoadLibraryW};
use windows::Win32::UI::WindowsAndMessaging::{
    CreateWindowExW, EnumWindows, FindWindowW, GetAncestor, GetClientRect, GetWindowThreadProcessId,
    SetWindowLongPtrW, SetWindowPos, GWLP_WNDPROC,
    SetWindowTextW, ShowWindow, GA_ROOT, HWND_TOP, SW_HIDE, SW_SHOW,
    SWP_NOACTIVATE, SWP_NOZORDER, WINDOW_EX_STYLE,
    WINDOW_STYLE, WS_CHILD,
    WS_CLIPSIBLINGS,
    WS_VISIBLE,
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
    fn mr_resize(width: i32, height: i32) -> i32;
    fn mr_render_frame(desc: *const MrFrameDesc) -> i32;
    fn mr_last_error() -> *const u8;
    fn mr_backend_name() -> *const u8;
    fn mr_set_camera(cam: *const MrCamera) -> i32;
    fn mr_get_view_proj(view: *mut f32, proj: *mut f32) -> i32;
    fn mr_orbit(dyaw: f32, dpitch: f32, ddist: f32) -> i32;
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




// ── 鼠标相机控制 ────────────────────────────────────────────────────────────
//
// 用**子类化**（SetWindowLongPtrW 换 WNDPROC）而不是自注册窗口类：
// 我们只需要拦几个鼠标消息，注册新窗口类要多写 WNDCLASSW + hInstance，
// 出错面更大。
static mut DRAGGING: bool = false;

unsafe extern "system" fn child_proc(
    hwnd: HWND,
    msg: u32,
    wp: windows::Win32::Foundation::WPARAM,
    lp: windows::Win32::Foundation::LPARAM,
) -> windows::Win32::Foundation::LRESULT {
    use windows::Win32::Foundation::LRESULT;
    use windows::Win32::UI::Input::KeyboardAndMouse::{GetAsyncKeyState, VK_LBUTTON};
    use windows::Win32::UI::WindowsAndMessaging::{
        DefWindowProcW, WM_LBUTTONDOWN, WM_LBUTTONUP, WM_MOUSEMOVE, WM_MOUSEWHEEL,
    };

    match msg {
        WM_LBUTTONDOWN => {
            // 按下时必须把 LAST 归位到当前点。
            // 不归位的话，第一次移动的 dx/dy 是"上一次拖拽的末点 → 本次起点"
            // 的差值，会突然甩一大段 —— 这正是"拖动不平滑"的主因。
            let x = (lp.0 & 0xffff) as i16 as f32;
            let y = ((lp.0 >> 16) & 0xffff) as i16 as f32;
            // SAFETY: 均为单线程读写。
            unsafe {
                DRAGGING = true;
                LAST = (x, y);
                // 注：SetCapture 需要 Win32_UI_Input_KeyboardAndMouse 特性，
                // 本工程未启用，故不捕获鼠标。代价是拖出窗口范围会断开；
                // 移回来时靠上面这次归位避免跳变。
            }
        }
        WM_LBUTTONUP => {
            // SAFETY: 同上。
            unsafe {
                DRAGGING = false;
            }
        }
        WM_MOUSEMOVE => {
            // SAFETY: 同上。
            unsafe {
                // 用**真实按键状态**判定，而不是只信 DRAGGING 标志。
                //
                // 为什么：没启用 SetCapture 时，鼠标移出窗口再松手，
                // 我们收不到 WM_LBUTTONUP，DRAGGING 会一直是 true。
                // 之后**没按住也会转镜头** —— 表现为"它从别的位置开始动"。
                let button_down = GetAsyncKeyState(VK_LBUTTON.0 as i32) as u16 & 0x8000 != 0;
                if !button_down {
                    DRAGGING = false;
                }
                if DRAGGING && button_down {
                    let x = (lp.0 & 0xffff) as i16 as f32;
                    let y = ((lp.0 >> 16) & 0xffff) as i16 as f32;
                    let dx = x - LAST.0;
                    let dy = y - LAST.1;
                    LAST = (x, y);
                    // 单帧位移超过 120 px 视为异常（窗口重建、样式切换等），
                    // 直接丢弃，避免画面被甩飞。
                    if (dx.abs() > 0.0 || dy.abs() > 0.0) && dx.abs() < 120.0 && dy.abs() < 120.0 {
                        // 灵敏度按物理像素算，125% 缩放下会偏快，
                        // 所以先把位移折回逻辑像素再乘系数。
                        mr_orbit(dx / 1.25 * 0.008, -dy / 1.25 * 0.008, 0.0);
                    }
                }
            }
        }
        WM_MOUSEWHEEL => {
            let delta = ((wp.0 >> 16) & 0xffff) as i16 as f32 / 120.0;
            // SAFETY: 渲染器已初始化。
            unsafe { mr_orbit(0.0, 0.0, -delta * 2.0) };
        }
        _ => {}
    }
    // SAFETY: 交回默认处理。
    unsafe { DefWindowProcW(hwnd, msg, wp, lp) }
}

#[allow(non_upper_case_globals)]
static mut LAST: (f32, f32) = (0.0, 0.0);

/// 找出本进程**最大的顶层窗口**作为 3D 子窗口的父窗口。
///
/// 为什么不用 win.hwnd()：实测它拿到的窗口客户区只有 902 宽，
/// 而真正显示的窗口是 1568 宽。子窗口挂在那个小窗口下面时，
/// 坐标与尺寸都以它为基准（所以怎么改都对不上），
/// 更糟的是它可能不可见 —— D3D 在画，但画在看不见的地方。
fn largest_top_level() -> Option<HWND> {
    struct Ctx {
        pid: u32,
        best: Option<(HWND, i64)>,
    }
    unsafe extern "system" fn cb(hwnd: HWND, lparam: windows::Win32::Foundation::LPARAM) -> windows::core::BOOL {
        // SAFETY: lparam 是 largest_top_level 里传进来的 &mut Ctx。
        let ctx = unsafe { &mut *(lparam.0 as *mut Ctx) };
        let mut wpid = 0u32;
        // SAFETY: hwnd 由系统传入，有效。
        unsafe { GetWindowThreadProcessId(hwnd, Some(&mut wpid)) };
        if wpid == ctx.pid {
            let mut rc = RECT::default();
            if unsafe { GetClientRect(hwnd, &mut rc) }.is_ok() {
                let area = i64::from(rc.right - rc.left) * i64::from(rc.bottom - rc.top);
                if ctx.best.map_or(true, |(_, a)| area > a) {
                    ctx.best = Some((hwnd, area));
                }
            }
        }
        windows::core::BOOL(1)
    }

    let mut ctx = Ctx {
        pid: std::process::id(),
        best: None,
    };
    // SAFETY: 回调只读进程信息；ctx 在调用期间存活。
    let ok = unsafe {
        EnumWindows(
            Some(cb),
            windows::Win32::Foundation::LPARAM(&mut ctx as *mut Ctx as isize),
        )
    };
    let _ = ok;
    ctx.best.map(|(h, _)| h)
}

/// 把状态写进标题 —— 唯一不依赖日志文件的可见通道。
fn set_title(hwnd: HWND, text: &str) {
    let mut wide: Vec<u16> = text.encode_utf16().collect();
    wide.push(0);
    // SAFETY: wide 以 0 结尾且在调用期间存活。
    unsafe {
        let _ = SetWindowTextW(hwnd, PCWSTR(wide.as_ptr()));
    }
}

/// 引擎第三导出：把三维实例写进调用方缓冲。
type FillInstances = unsafe extern "C" fn(*mut f32, i32) -> i32;

/// 取 world3d_fill_instances。
///
/// 取不到**必须留下明显痕迹**：否则渲染器会一直画测试场景，
/// 而没有任何地方会响 —— 这正是之前"看着像通了其实没通"的原因。
fn load_fill() -> Option<FillInstances> {
    // SAFETY: 引擎 DLL 已由 engine.rs 加载过；再次 LoadLibrary 只是加引用计数，
    // 返回同一个模块基址。函数签名与 mechanics_api.cpp 中的定义一致。
    unsafe {
        let h = LoadLibraryW(w!("mf_physics.dll")).ok()?;
        let p = GetProcAddress(h, s!("world3d_fill_instances"))?;
        Some(std::mem::transmute::<unsafe extern "system" fn() -> isize, FillInstances>(p))
    }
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


/// 窗口尺寸变化时重新摆放子窗口。
///
/// 为什么必须有这一步：子窗口是在 setup 阶段建的，那时主窗口还没到
/// 最终的 inner_size（实测拿到的客户区是 832 宽），之后 Tauri 才把窗口
/// 撑到 1580 —— 不跟随的话显示区会一直停在 416 px。
fn scale_i(v: i32, dpi: i32) -> i32 {
    ((v as i64 * dpi as i64) / 96).max(1) as i32
}

fn window_dpi(hwnd: HWND) -> i32 {
    // SAFETY: 取 DC 只是为了读 DPI，读完立刻释放。
    unsafe {
        let hdc = GetDC(Some(hwnd));
        if hdc.is_invalid() {
            return 96;
        }
        let dpi = GetDeviceCaps(Some(hdc), LOGPIXELSX);
        let _ = ReleaseDC(Some(hwnd), hdc);
        if dpi > 0 { dpi } else { 96 }
    }
}

/// 读前端上报的视口矩形（x, y, w, h, visible），逻辑像素。
///
/// 每帧调一次 GetProcAddress 有点浪费，但代价是微秒级，
/// 换来的是不必在启动阶段维护全局函数指针。
fn read_viewport() -> [f32; 5] {
    let mut out = [0f32; 5];
    // SAFETY: 引擎 DLL 已加载；签名与 mechanics_api.cpp 一致。
    unsafe {
        if let Ok(h) = LoadLibraryW(w!("mf_physics.dll")) {
            if let Some(p) = GetProcAddress(h, s!("world3d_get_viewport")) {
                let f: unsafe extern "C" fn(*mut f32) -> i32 = std::mem::transmute(p);
                f(out.as_mut_ptr());
            }
        }
    }
    out
}

fn sync_layout(main: HWND, child: HWND, divider: HWND, last: &mut (i32, i32)) {
    let mut rc = RECT::default();
    // SAFETY: main 是该进程的主窗口句柄。
    if unsafe { GetClientRect(main, &mut rc) }.is_err() {
        return;
    }
    let cw = rc.right - rc.left;
    let ch = rc.bottom - rc.top;
    if cw <= 0 || ch <= 0 {
        return;
    }
    let dpi = window_dpi(main);
    let changed = (cw, ch) != *last;
    *last = (cw, ch);

    // 位置与尺寸**由前端上报**（.viewport3d-slot 的 getBoundingClientRect）。
    //
    // 为什么必须上报而不是硬编码：原生子窗口不会跟着网页滚动，
    // 页面滚到哪里、槽位是否还在可视区，只有前端知道。
    //
    // ⚠ 单位：DOM 是**逻辑像素**，SetWindowPos 用**物理像素**，
    // 125% 缩放下差 1.25 倍。漏了这一步会得到 416 / 675 之类
    // "被钳小了"的怪尺寸。
    let vp = read_viewport();
    if vp[2] <= 1.0 || vp[3] <= 1.0 {
        return;  // 前端还没量到，保持现状
    }
    let x = scale_i(vp[0] as i32, dpi);
    let y = scale_i(vp[1] as i32, dpi);
    let pane_w = scale_i(vp[2] as i32, dpi).min((cw - x).max(1));
    let pane_h = scale_i(vp[3] as i32, dpi).min((ch - y).max(1));

    // SAFETY: 三个句柄都是本进程内已创建的窗口。
    unsafe {
        // HWND_TOP：WebView2 在窗口撑满时会把自己抬到最前，
        // 不主动置顶的话原生视口会被整块盖住 —— 表现就是"什么都没有"。
        let _ = SetWindowPos(
            child,
            Some(HWND_TOP),
            x,
            y,
            pane_w,
            pane_h,
            SWP_NOACTIVATE,
        );
        // 分隔线不再需要：视口在工作区内部
    }
    if changed {
        // SAFETY: 渲染器已初始化。
        unsafe { mr_resize(pane_w, pane_h) };
        crate::logging::info(&format!(
            "3D 视口调整：{pane_w}x{ch} @ x={x}（客户区 {cw}x{ch}）"
        ));
    }
}

pub fn start(win: &tauri::WebviewWindow) -> Result<(), String> {
    let inner = win.hwnd().map_err(|e| format!("取主窗口句柄失败：{e}"))?;
    // win.hwnd() 拿到的**不是顶层窗口**：实测它的客户区只有 902 宽，
    // 而真实窗口是 1568。子窗口若挂在它下面，坐标基准与尺寸全错，
    // 而且会被网页内容盖住 —— 表现就是"画面空白 + 位置不对"。
    // 所以先回溯到顶层。
    // SAFETY: inner 是有效 HWND；GetAncestor 失败时回落为原值。
    // 按类名直接找 Tauri 的顶层窗口。
    //
    // 实测本进程只有一个真正的顶层窗口：hwnd=5966604、class="Tauri Window"、
    // 客户区 1580x900。而 win.hwnd() / GA_ROOT / 枚举最大窗口都指向了
    // 另一个客户区只有 902 宽的窗口 —— 在那个窗口上算坐标和尺寸，
    // 结果必然错位、且画在被遮挡的地方。
    // SAFETY: 类名是常量，查找失败返回空句柄。
    let by_class = unsafe { FindWindowW(w!("Tauri Window"), PCWSTR::null()) }.ok();
    let hwnd = match by_class {
        Some(h) => h,
        None => {
            let by_root = unsafe { GetAncestor(inner, GA_ROOT) };
            if by_root.0.is_null() { inner } else { by_root }
        }
    };
    crate::logging::info(&format!("3D 父窗口：inner={:?} → root={:?}", inner.0, hwnd.0));

    let mut rc = RECT::default();
    // SAFETY: hwnd 来自 Tauri，仍然有效。
    unsafe { GetClientRect(hwnd, &mut rc) }.map_err(|e| format!("GetClientRect 失败：{e}"))?;
    let cw = rc.right - rc.left;
    let ch = rc.bottom - rc.top;
    if cw < 600 || ch < 300 {
        return Err(format!("主窗口太小（{cw}x{ch}），不建 3D 视口"));
    }
    let dpi = window_dpi(hwnd);

    // 显示区**固定 520 px**（要求 ≥ 500），其余全给 WebView2。
    // 用百分比的话窗口一缩就可能低于 500 —— 而 3D 区域小于 500 时
    // 相机取景与拾取都会明显失真。
    // 三维视口放在**工作区**（和二维画布同一个位置），不贴右边。
    // 左侧让出侧边栏 196 px，顶部让出页头 + 工具条，底部让出页脚。
    // 与"平面运动"的渲染区**完全同尺寸**：实测二维画布矩形
    // (207, 248, 844, 491)，来自 CDP 读 getBoundingClientRect。
    // 硬编码是因为宿主还没接"前端上报布局"的通道；
    // 接上之后这里应改成由前端测量后下发，否则窗口缩放就会错位。
    // ⚠ 单位：DOM 的 getBoundingClientRect 给的是**逻辑像素**，
    // 而 SetWindowPos / GetClientRect 用的是**物理像素**。
    // 125% 缩放下两者差 1.25 倍 —— 之前所有"尺寸被钳小了"的怪现象
    // （416 = 520×0.8、675 = 844×0.8）都是这个换算漏了。
    const VP_X: i32 = 219;
    const VP_Y: i32 = 185;
    const VP_W: i32 = 844;
    const VP_H: i32 = 491;
    let x = scale_i(VP_X, dpi);
    let pane_w = scale_i(VP_W, dpi).min((cw - x - 8).max(1));
    let pane_h = scale_i(VP_H, dpi).min((ch - scale_i(VP_Y, dpi) - 8).max(1));

    // 分隔线：2 px 蚀刻竖线，正好落在显示区与浮窗区之间。
    // 仍用 STATIC 预定义类（SS_ETCHEDVERT），不引入自注册窗口类。
    const SS_ETCHEDVERT: u32 = 0x0000_001F;
    // SAFETY: 同下，参数均为本进程内的合法值。
    let divider = unsafe {
        CreateWindowExW(
            WINDOW_EX_STYLE(0),
            w!("STATIC"),
            w!(""),
            WS_CHILD | WS_VISIBLE | WINDOW_STYLE(SS_ETCHEDVERT),
            x - 2,
            0,
            2,
            ch,
            Some(hwnd),
            None,
            None,
            None,
        )
    };
    if divider.is_err() {
        crate::logging::warn("分隔线窗口创建失败（不影响 3D 视口）");
    }
    // HWND 是 Copy，但 Result<HWND, Error> 不是；先取出句柄再反复使用。
    let divider_h = divider.ok().unwrap_or_default();
    // SAFETY: 全部参数都是本进程内的合法值；STATIC 是系统预定义窗口类。
    let child: HWND = unsafe {
        CreateWindowExW(
            WINDOW_EX_STYLE(0),
            w!("STATIC"),
            w!(""),
            WS_CHILD | WS_CLIPSIBLINGS,  // 刻意不加 WS_VISIBLE：默认隐藏，由引擎状态决定何时显示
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

    // 子类化：接管鼠标消息做轨道旋转。
    // SAFETY: child 是刚创建的合法 HWND；回调在窗口销毁前一直有效。
    unsafe {
        SetWindowLongPtrW(
            child,
            GWLP_WNDPROC,
            child_proc as usize as isize,
        );
    }

    // SAFETY: child 是刚创建的合法 HWND。
    let code = unsafe { mr_init(child.0, pane_w, ch) };
    if code != 0 {
        // SAFETY: 渲染器保证返回有效 C 字符串。
        let msg = unsafe { cstr(mr_last_error()) };
        // 必须销毁已创建的子窗口：否则会留下一个空白原生窗口
        // 压在网页上，看起来像"渲染坏了"，实际是"没渲染但还在挡路"。
        // SAFETY: child 是本进程内已创建的窗口。
        unsafe {
            let _ = windows::Win32::UI::WindowsAndMessaging::DestroyWindow(child);
            let _ = windows::Win32::UI::WindowsAndMessaging::DestroyWindow(
                divider_h,
            );
        }
        let _ = win.set_title("MF-Physics — 3D 未启动");
        return Err(format!("mr_init 失败（{code}）：{msg}"));
    }
    // SAFETY: 同上。
    let backend = unsafe { cstr(mr_backend_name()) };
    crate::logging::info(&format!(
        "3D 视口已启动：{backend}，{pane_w}x{ch} @ x={x}"
    ));
    // 标题里带出来：这是唯一不依赖日志文件的可见状态。
    let _ = win.set_title(&format!("MF-Physics — 3D: {backend}"));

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

    let mut instances = test_instances();
    let fill = load_fill();
    if fill.is_none() {
        crate::logging::warn(
            "找不到 world3d_fill_instances 导出 —— 3D 视口将显示测试场景而非引擎数据",
        );
    }
    let mut body_count: i32 = 512;
    // 默认隐藏。没有这一句，创建出来的窗口会一直露着 ——
    // 正是"不在三维运动时也出现"的原因。
    if fill.is_none() {
        // SAFETY: child 已创建。
        unsafe {
            let _ = ShowWindow(child, SW_HIDE);
        }
    }
    // 主线程建完窗口后尺寸还会变，帧循环里跟随。
    // 先按当前客户区摆好（此时窗口可能还没到最终尺寸，稍后帧循环会再跟）。
    {
        let mut l = (0, 0);
        // SAFETY: 三个句柄都已创建。
        unsafe {
            sync_layout(
                hwnd,
                child,
                divider_h,
                &mut l,
            );
        }
    }

    // HWND 不是 Send，跨线程只能传裸地址，进线程再重建。
    let main_raw = hwnd.0 as usize;
    let child_raw = child.0 as usize;
    let div_raw = divider_h.0 as usize;

    let mut last = (0, 0);
    // SAFETY: 三个句柄在本进程内已创建，线程存活期间不会销毁。
    unsafe {
        sync_layout(
            HWND(main_raw as *mut c_void),
            HWND(child_raw as *mut c_void),
            HWND(div_raw as *mut c_void),
            &mut last,
        );
    }

    let mut tick: u32 = 0;
    std::thread::Builder::new()
        .name("mf-render3d".into())
        .spawn(move || {
            let mut view = [0f32; 16];
            let mut proj = [0f32; 16];
            loop {
                tick = tick.wrapping_add(1);
                if tick % 5 == 0 {
                    set_title(
                        HWND(main_raw as *mut c_void),
                        &format!("3D {pane_w}x{pane_h} @{x},{} cw={cw} n={body_count}", scale_i(VP_Y, dpi)),
                    );
                    // SAFETY: 同创建处，句柄在整个进程生命周期内有效。
                    unsafe {
                        sync_layout(
                            HWND(main_raw as *mut c_void),
                            HWND(child_raw as *mut c_void),
                            HWND(div_raw as *mut c_void),
                            &mut last,
                        );
                    }
                }
                // SAFETY: 两个缓冲都是本线程栈上、长度正确。
                unsafe { mr_get_view_proj(view.as_mut_ptr(), proj.as_mut_ptr()) };
                // 每帧向引擎要真实实例数据（布局与 mf_render 的 MrFrameDesc 一致）。
                if let Some(f) = fill {
                    // SAFETY: 缓冲长度由 body_count*16 保证；引擎持锁读，不会撕裂。
                    unsafe {
                        let n = f(instances.as_mut_ptr(), body_count * 16);
                        // -1 = 前端说当前不在三维运动 → 隐藏原生视口。
                        // 没有这条通道时，视口会一直盖在二维画布上。
                        if n < 0 {
                            let _ = ShowWindow(HWND(child_raw as *mut c_void), SW_HIDE);
                        } else {
                            let _ = ShowWindow(HWND(child_raw as *mut c_void), SW_SHOW);
                        }
                        if n > body_count {
                            // 缓冲不够：按引擎报告的数量扩容，下一帧再画。
                            body_count = n + 64;
                            instances.resize((body_count as usize) * 16, 0.0);
                        } else {
                            body_count = n;
                        }
                    }
                }

                let desc = MrFrameDesc {
                    instances: instances.as_ptr(),
                    instance_count: if body_count > 0 { body_count } else { 0 },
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
                // 不额外 sleep：Present(1,0) 本身就在垂直同步处等待，
                // 再睡 16 ms 等于双重节流，实际帧时会到 30 ms 以上 ——
                // 表现为拖动明显卡顿。
                std::thread::yield_now();
            }
        })
        .map_err(|e| format!("启动渲染线程失败：{e}"))?;

    Ok(())
}
