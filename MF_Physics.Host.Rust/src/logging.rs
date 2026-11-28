//! logging.rs —— 极简文件日志。
//!
//! 为什么不用 `log` + `env_logger`：宿主只有几十条日志，加两个依赖换不来什么，
//! 而排查问题时最需要的是「日志一定落在 exe 旁边、一定能打开」。
//!
//! 约定：
//!   · 位置 `<exe 同目录>/logs/host.log`；
//!   · 超过 2 MB 滚成 `host.1.log`（只保留一代，够用）；
//!   · 同时 `eprintln!` 到控制台 —— 从终端启动时能立刻看到。

use std::io::Write;
use std::path::PathBuf;
use std::sync::Mutex;

use windows::Win32::System::SystemInformation::GetLocalTime;

static LOG_PATH: Mutex<Option<PathBuf>> = Mutex::new(None);

pub fn exe_dir() -> PathBuf {
    std::env::current_exe()
        .ok()
        .and_then(|p| p.parent().map(|d| d.to_path_buf()))
        .unwrap_or_else(|| PathBuf::from("."))
}

pub fn init() {
    let dir = exe_dir().join("logs");
    if let Err(e) = std::fs::create_dir_all(&dir) {
        eprintln!("[rust-host] 建日志目录失败：{e}");
        return;
    }
    let path = dir.join("host.log");

    // 滚动：只在启动时判断一次，运行中不再检查（避免每条日志都 stat）
    if let Ok(meta) = std::fs::metadata(&path) {
        if meta.len() > 2 * 1024 * 1024 {
            let _ = std::fs::rename(&path, dir.join("host.1.log"));
        }
    }

    if let Ok(mut slot) = LOG_PATH.lock() {
        *slot = Some(path);
    }
    info("──── MF-Physics 宿主启动 ────");
}

/// 本地时间戳 `YYYY-MM-DD HH:MM:SS.mmm`
fn stamp() -> String {
    // SAFETY: GetLocalTime 只写一个 SYSTEMTIME，无失败路径
    let t = unsafe { GetLocalTime() };
    format!(
        "{:04}-{:02}-{:02} {:02}:{:02}:{:02}.{:03}",
        t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds
    )
}

fn write_line(level: &str, msg: &str) {
    let line = format!("{} [{}] {}\n", stamp(), level, msg);
    eprint!("{line}");
    let Ok(slot) = LOG_PATH.lock() else { return };
    let Some(path) = slot.as_ref() else { return };
    // 多线程下每条都重新 open/append：日志量小，换来的是无需维护句柄
    if let Ok(mut f) = std::fs::OpenOptions::new().create(true).append(true).open(path) {
        let _ = f.write_all(line.as_bytes());
    }
}

pub fn info(msg: &str) {
    write_line("INFO", msg);
}

pub fn warn(msg: &str) {
    write_line("WARN", msg);
}

pub fn error(msg: &str) {
    write_line("ERROR", msg);
}

/// 崩溃记录：单独落一个文件，便于用户直接发过来。
pub fn crash(context: &str, detail: &str) -> Option<PathBuf> {
    error(&format!("{context}：{detail}"));
    let dir = exe_dir().join("logs");
    let _ = std::fs::create_dir_all(&dir);
    let path = dir.join("crash.log");
    let body = format!(
        "{} [CRASH] {}\n{}\n\n",
        stamp(),
        context,
        detail
    );
    let _ = std::fs::OpenOptions::new()
        .create(true)
        .append(true)
        .open(&path)
        .and_then(|mut f| f.write_all(body.as_bytes()));
    Some(path)
}
