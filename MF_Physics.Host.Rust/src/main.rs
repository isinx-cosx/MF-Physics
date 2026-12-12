// main.rs —— MF-Physics 桌面宿主
//
// 职责边界（见 docs/ARCHITECTURE.md §1）：只负责**加载引擎、建窗口、把引擎接到页面上**。
// 不做任何物理计算。
//
// 一条关键顺序：**先注册宿主对象，再导航到页面**。
// 如果反过来（先导航、再注册），页面首帧就可能去调 `mf.Dispatch` 而对象还没挂上，
// 表现为"界面能打开但一直显示引擎不可达"。所以起始页先开在 `about:blank`，
// 等 `with_webview` 里把虚拟主机和宿主对象都装好，**由我们自己** Navigate 到首页。
//
// 页面来源两种：
//   · `<exe 同目录>/wwwroot/index.html` 存在 → 映射虚拟主机 `https://mfphysics.local/`。
//     好处是改前端不用重编译 Rust（build.rs 会把 dist 同步过去）。
//   · 不存在 → 退回 Tauri 内嵌资产（构建时打进 exe），URL 变成 tauri.localhost。

#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

mod engine;
mod handlers;
mod hostobject;
mod logging;
mod render3d;

use webview2_com::Microsoft::Web::WebView2::Win32::{
    COREWEBVIEW2_COLOR, COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW, ICoreWebView2_3,
    ICoreWebView2Controller2,
};
use windows::core::{Interface, PCWSTR};

use hostobject::{MethodSpec, RetKind};

const UI_HOST: &str = "mfphysics.local";
const UI_URL: &str = "https://mfphysics.local/index.html";

/* ── 宿主对象的方法表 ────────────────────────────────────────────────────────
 *
 * 这张表有两个用途，必须**同时**正确，否则前端拿到的不是函数：
 *   ① `GetIDsOfNames` 按它给 dispid（下标 + 1）；
 *   ② `CreateDispTypeInfo` 按它造 ITypeInfo —— WebView2 的**同步**代理靠类型信息
 *      区分"方法/属性"；没有它，读 `mf.Dispatch` 会被当成取属性（返回一个字符串），
 *      于是 `mf.Dispatch is not a function`。
 *
 * 这里列出的方法必须与 handlers.rs 的 match 分支一一对应 ——
 * 表里有、handlers 没有的，调用时会拿到"没有这个方法"的错误信封。
 */
const MF_SPEC: &[MethodSpec] = &[
    MethodSpec { name: "Dispatch", params: &["name", "argsJson"], ret: RetKind::Str },
    MethodSpec { name: "Ready", params: &[], ret: RetKind::Bool },
    MethodSpec { name: "Version", params: &[], ret: RetKind::Str },
    MethodSpec { name: "FunctionExists", params: &["name"], ret: RetKind::Bool },
    MethodSpec { name: "EngineInfo", params: &[], ret: RetKind::Str },
    // 导出：前端把 CSV 文本交上来，宿主写到 exports/ 下并返回完整路径。
    // ⚠ 必须同时登记在这里和 handlers.rs 的 match 里 ——
    //    这里缺席时 GetIDsOfNames 直接返回 DISP_E_UNKNOWNNAME，
    //    JS 侧看到的是 "未知名称 (0x80020006)"，而不是一个可读的错误。
    MethodSpec { name: "SaveText", params: &["name", "content"], ret: RetKind::Str },

    // 打开独立的三维窗口（mf-view3d.exe，另一个进程，无 WebView2）。
    // 与上面同样的教训：这里漏登记，JS 侧只会看到 "未知名称 (0x80020006)"。
    MethodSpec { name: "Open3DWindow", params: &[], ret: RetKind::Str },
];

const HOST_OBJECTS: &[(&str, &[MethodSpec])] = &[("mf", MF_SPEC)];

fn wwwroot_dir() -> std::path::PathBuf {
    logging::exe_dir().join("wwwroot")
}

/// WebView2 的用户数据目录。
///
/// ⚠ 这个函数是**必需的**，不是优化。不指定时 WebView2 会自己挑一个位置
/// （通常是 `%LOCALAPPDATA%` 下），而从工作区内的 `target\debug` 启动的进程
/// 往往**只能写自己所在的工作区**，于是创建用户数据目录失败，
/// 表现为窗口创建时抛 `拒绝访问 (os error 5)`，整个宿主起不来。
///
/// 策略：环境变量 → `%LOCALAPPDATA%\MFPhysics\webview2`（安装到
/// Program Files 时 exe 目录不可写，那是唯一可靠的位置）→ 退回 exe 同目录
/// （受限环境里工作区可写，这一层保证调试时一定能起）。
fn webview_data_dir() -> std::path::PathBuf {
    if let Some(v) = std::env::var_os("MF_WEBVIEW2_DIR") {
        let p = std::path::PathBuf::from(v);
        if !p.as_os_str().is_empty() {
            return p;
        }
    }

    if let Some(base) = std::env::var_os("LOCALAPPDATA") {
        let p = std::path::PathBuf::from(base).join("MFPhysics").join("webview2");
        match std::fs::create_dir_all(&p) {
            Ok(()) => return p,
            Err(e) => logging::warn(&format!(
                "无法创建 {}（{e}），退回 exe 同目录",
                p.display()
            )),
        }
    }

    let p = logging::exe_dir().join("EBWebView");
    if let Err(e) = std::fs::create_dir_all(&p) {
        logging::warn(&format!("连 exe 同目录也建不出来（{e}），交给 WebView2 自己决定"));
    }
    p
}

fn main() {
    logging::init();

    let run = tauri::Builder::default()
        .setup(|app| {
            let wwwroot = wwwroot_dir();
            let use_folder = wwwroot.join("index.html").is_file();
            if use_folder {
                logging::info(&format!(
                    "UI 目录：{}（虚拟主机 {UI_HOST}）",
                    wwwroot.display()
                ));
            } else {
                logging::warn(&format!(
                    "UI 目录 {} 里没有 index.html，改用 Tauri 内嵌资产（页面 URL 会是 tauri.localhost）",
                    wwwroot.display()
                ));
            }

            let start_url = if use_folder {
                tauri::WebviewUrl::External("about:blank".parse()?)
            } else {
                tauri::WebviewUrl::default()
            };

            let data_dir = webview_data_dir();
            logging::info(&format!("WebView2 用户数据目录：{}", data_dir.display()));

            let win = tauri::WebviewWindowBuilder::new(app, "main", start_url)
                .title("MF-Physics")
                .inner_size(1580.0, 900.0)
                .min_inner_size(1240.0, 700.0)
                .data_directory(data_dir)
                /* ⚠ 先**不显示**。为什么：`about:blank` 的底色是**纯白**，
                 * 窗口一建出来就露给用户，看起来是一个空白的老式窗口。
                 * 显示时机见 on_page_load：**应用页面加载完成**才露出来。
                 * （起始页是 tauri.localhost 时不走 about:blank，但同样等到 Finished。） */
                .visible(false)
                .on_page_load(|w, payload| {
                    if matches!(payload.event(), tauri::webview::PageLoadEvent::Finished) {
                        // about:blank 那一轮不算（它只是"先注册桥、再导航"用的占位页）
                        if !payload.url().as_str().starts_with("about:") {
                            let _ = w.show();
                        }
                    }
                })
                .build()?;

            /* 原生 3D 视口已迁出主窗口。
             *
             * 原因见 MF_UI 的 Motion3DPage 里的说明：WebView2 与原生子窗口
             * 无法可靠叠加（airspace），而嵌入还带来 DPI 换算、事件路由、
             * 跟随滚动一连串问题。三维改为**独立进程**（mf-view3d.exe），
             * 主窗口这边一个像素都不再画 3D。
             *
             * 保留 mod render3d 是被独立窗口复用的部分代码（相机、轨道），
             * 但不从这里启动 —— 一启动就会在网页上盖一块黑矩形。 */
            let _ = &win;

            /* 兜底：万一页面永远加载不完（wwwroot 缺文件、虚拟主机映射失败…），
             * 窗口不能一直藏着 —— 那样用户会以为程序根本没启动。6 秒后强行显示。 */
            {
                let w = win.clone();
                let _ = std::thread::Builder::new()
                    .name("mf-show-watchdog".into())
                    .spawn(move || {
                        std::thread::sleep(std::time::Duration::from_secs(6));
                        if !w.is_visible().unwrap_or(true) {
                            let _ = w.show();
                            logging::warn("页面 6 秒仍未加载完成，先把窗口显示出来（否则看起来像没启动）");
                        }
                    });
            }

            /* 宿主对象（同步桥）。
             *
             * 取 ICoreWebView2 的路子：Tauri 把底层 WebView2 控制器交出来
             * （`PlatformWebview::controller()` → `ICoreWebView2Controller`），
             * 再由它拿 `ICoreWebView2` —— `AddHostObjectToScript` 就在这个接口上。
             *
             * `with_webview` 只是往事件循环**投递**一条消息，闭包在主线程上执行；
             * 闭包要求 `Send + 'static`，所以 PathBuf 要被 move 进来。 */
            win.with_webview(move |pw| {
                let controller = pw.controller();

                // WebView2 自己的默认底色：不设就是纯白。与前端 --bg(#fafbfc) 对齐，
                // 这样即便有一帧露出底色，看到的也是应用色而不是刺眼的白。
                if let Ok(c2) = controller.cast::<ICoreWebView2Controller2>() {
                    let bg = COREWEBVIEW2_COLOR { A: 255, R: 0xFA, G: 0xFB, B: 0xFC };
                    // SAFETY: 只写入一个 4 字节的颜色结构
                    if let Err(e) = unsafe { c2.SetDefaultBackgroundColor(bg) } {
                        logging::warn(&format!("设置 WebView2 默认底色失败（不影响功能）：{e}"));
                    }
                }

                let core = match unsafe { controller.CoreWebView2() } {
                    Ok(c) => c,
                    Err(e) => {
                        logging::warn(&format!("取 CoreWebView2 失败，宿主对象未注册：{e}"));
                        return;
                    }
                };

                // ① 虚拟主机映射（只有 wwwroot 那条路线才需要）
                let mut url_w: Vec<u16> = Vec::new();
                if use_folder {
                    let host_w: Vec<u16> =
                        UI_HOST.encode_utf16().chain(std::iter::once(0)).collect();
                    let folder_w: Vec<u16> = wwwroot
                        .to_string_lossy()
                        .encode_utf16()
                        .chain(std::iter::once(0))
                        .collect();
                    match core.cast::<ICoreWebView2_3>() {
                        Ok(wv3) => unsafe {
                            match wv3.SetVirtualHostNameToFolderMapping(
                                PCWSTR(host_w.as_ptr()),
                                PCWSTR(folder_w.as_ptr()),
                                COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW,
                            ) {
                                Ok(()) => logging::info(&format!(
                                    "虚拟主机 {UI_HOST} → {}",
                                    wwwroot.display()
                                )),
                                Err(e) => logging::warn(&format!("虚拟主机映射失败：{e}")),
                            }
                        },
                        Err(e) => {
                            logging::warn(&format!("拿不到 ICoreWebView2_3，无法映射虚拟主机：{e}"))
                        }
                    }
                    url_w = UI_URL.encode_utf16().chain(std::iter::once(0)).collect();
                }

                // ② 宿主对象注册
                for (name, spec) in HOST_OBJECTS {
                    match hostobject::register(&core, name, spec) {
                        Ok(()) => logging::info(&format!(
                            "宿主对象 {name} 已注册（{} 个方法）",
                            spec.len()
                        )),
                        Err(e) => logging::warn(&format!("宿主对象 {name} 注册失败：{e}")),
                    }
                }

                // ③ 一切就绪后再导航（顺序确定，不存在"页面先跑、桥后到"的竞态）
                if !url_w.is_empty() {
                    match unsafe { core.Navigate(PCWSTR(url_w.as_ptr())) } {
                        Ok(()) => logging::info(&format!("导航到 {UI_URL}")),
                        Err(e) => logging::warn(&format!("导航失败：{e}")),
                    }
                }
            })?;

            logging::info("Tauri WebView2 就绪");
            Ok(())
        })
        .run(tauri::generate_context!());

    if let Err(e) = run {
        let msg = format!("{e:#}");
        eprintln!("[rust-host] 运行失败：{msg}");
        if let Some(p) = logging::crash("运行失败", &msg) {
            eprintln!("[rust-host] 崩溃记录：{}", p.display());
        }
        std::process::exit(1);
    }
}
