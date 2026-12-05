// build.rs —— Tauri 的构建脚本，外加把宿主运行需要的东西放到 exe 同目录。
//
// 三件事：
//   1. 读 tauri.conf.json、生成上下文（`tauri::generate_context!` 依赖它）、
//      在 Windows 上写入应用资源与清单。**没有它 Tauri 编译不过**。
//   2. **引擎产物**（`mf_physics.dll`）→ exe 同目录。
//      `src/engine.rs` 按"宿主 exe 同目录"找它。少了它界面照常打开，
//      启动自检会写「找不到物理引擎」，一次都算不了。
//   3. **前端产物**（`MF_UI/MFPhysics.UI.React/dist`）→ `<exe 同目录>/wwwroot`。
//      有它才走 `https://mfphysics.local/`（可用 CDP 稳定按 URL 取页）；
//      没有就退回 Tauri 内嵌资产。
//
// 两条原则：
//   · **缺了就只警告，不让构建失败** —— 干净机器上可能还没构建引擎/前端，
//     这时 `cargo build` 仍应给出一个能编译、能起窗口（但算不了数）的宿主；
//   · **只在新的时候拷** —— 每次构建都全量拷一遍太浪费。

use std::path::{Path, PathBuf};
use std::time::SystemTime;

fn main() {
    let default_icon = Path::new("icons/icon.ico");
    if !default_icon.exists() {
        println!(
            "cargo:warning=缺少 {}（tauri-build 在 Windows 上必须有 .ico）",
            default_icon.display()
        );
    }

    sync_runtime_assets();

    tauri_build::build()
}

/// exe 所在目录 = `OUT_DIR` 往上三级
/// （`<target>/<profile>/build/<pkg>-<hash>/out` → `<target>/<profile>`）
fn profile_dir() -> Option<PathBuf> {
    let out = std::env::var_os("OUT_DIR")?;
    Path::new(&out).ancestors().nth(3).map(|p| p.to_path_buf())
}

fn mtime(p: &Path) -> Option<SystemTime> {
    std::fs::metadata(p).and_then(|m| m.modified()).ok()
}

/// 目标比源新（或目标不存在）才需要拷
fn needs_copy(src: &Path, dst: &Path) -> bool {
    match (mtime(src), mtime(dst)) {
        (Some(s), Some(d)) => s > d,
        (Some(_), None) => true,
        _ => false,
    }
}

fn copy_if_newer(src: &Path, dst: &Path) -> std::io::Result<()> {
    if !needs_copy(src, dst) {
        return Ok(());
    }
    std::fs::copy(src, dst)?;
    Ok(())
}

fn sync_runtime_assets() {
    let Some(profile) = profile_dir() else {
        println!("cargo:warning=取不到 exe 输出目录（OUT_DIR 结构变了？），跳过引擎/UI 同步");
        return;
    };
    let root = Path::new(env!("CARGO_MANIFEST_DIR"))
        .parent()
        .map(Path::to_path_buf)
        .unwrap_or_default();

    /* ── 引擎 DLL ───────────────────────────────────────────────────────── */
    let engine_src = std::env::var_os("MF_ENGINE_BIN")
        .map(PathBuf::from)
        .unwrap_or_else(|| root.join("MF_Physics/build/bin"));
    let dll = engine_src.join("mf_physics.dll");
    if dll.is_file() {
        match copy_if_newer(&dll, &profile.join("mf_physics.dll")) {
            Ok(()) => println!("cargo:warning=引擎产物已同步到 {}", profile.display()),
            Err(e) => println!("cargo:warning=拷贝 mf_physics.dll 失败：{e}"),
        }
    } else {
        println!(
            "cargo:warning=找不到物理引擎 {}（先跑 tools\\build-cl.bat，或设 MF_ENGINE_BIN）—— 宿主能起来但算不了物理",
            dll.display()
        );
    }
    /* ── 渲染器：导入库给链接器，DLL 给运行时 ───────────────────────────── */
    let render_lib = root.join("MF_Physics/build/lib");
    println!("cargo:rustc-link-search=native={}", render_lib.display());
    println!("cargo:rerun-if-changed={}", render_lib.display());

    let render_dll = engine_src.join("mf_render.dll");
    if render_dll.is_file() {
        if let Err(e) = copy_if_newer(&render_dll, &profile.join("mf_render.dll")) {
            println!("cargo:warning=拷贝 mf_render.dll 失败：{e}");
        }
    } else {
        println!("cargo:warning=找不到渲染器 {} —— 3D 视口不会启动，其余功能照常", render_dll.display());
    }

    println!("cargo:rerun-if-env-changed=MF_ENGINE_BIN");
    println!("cargo:rerun-if-changed={}", engine_src.display());

    /* ── 前端 wwwroot ───────────────────────────────────────────────────── */
    let dist = root.join("MF_UI/MFPhysics.UI.React/dist");
    if dist.join("index.html").is_file() {
        let wwwroot = profile.join("wwwroot");
        if let Err(e) = copy_tree(&dist, &wwwroot, "前端（wwwroot）") {
            println!("cargo:warning=同步 wwwroot 失败：{e}");
        }
    } else {
        println!(
            "cargo:warning=找不到前端产物 {}（先 npm run build）—— 页面会退回内嵌资产、URL 变成 tauri.localhost",
            dist.display()
        );
    }
    println!("cargo:rerun-if-changed={}", dist.display());
}

/// 把 dist 整棵树镜像到 wwwroot（只拷更新的文件，不删目标里多出来的）
fn copy_tree(src: &Path, dst: &Path, label: &str) -> std::io::Result<()> {
    let mut copied = 0usize;
    let mut stack = vec![(src.to_path_buf(), dst.to_path_buf())];
    while let Some((s, d)) = stack.pop() {
        std::fs::create_dir_all(&d)?;
        for entry in std::fs::read_dir(&s)? {
            let entry = entry?;
            let name = entry.file_name();
            let (sp, dp) = (entry.path(), d.join(&name));
            if entry.file_type()?.is_dir() {
                stack.push((sp, dp));
            } else if needs_copy(&sp, &dp) {
                std::fs::copy(&sp, &dp)?;
                copied += 1;
            }
        }
    }
    if copied > 0 {
        println!("cargo:warning={label} 已同步（{copied} 个文件）");
    }
    Ok(())
}
