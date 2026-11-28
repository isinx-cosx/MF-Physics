//! handlers.rs —— `(宿主对象, 方法名) → 处理函数` 的注册表。
//!
//! 新增一个桥 = 这里加一个 `match` 分支，COM 那一层（hostobject.rs）一行都不用动。
//!
//! 本宿主只注册一个宿主对象 `mf`（引擎桥）。方法刻意保持很窄：
//!   `Dispatch(name, argsJson)` 是唯一真正的计算入口，其余都是探测/诊断。
//! 物理的**长任务**（离线长时间仿真、参数扫描）将来会走 `DispatchJob` 通道；
//! v0.1 还没有，理由见 `docs/ARCHITECTURE.md` §3：帧循环走同步通道就够。

use crate::engine::Engine;
use crate::logging;

pub const VERSION: &str = env!("CARGO_PKG_VERSION");

/// 从 JS 传进来的实参
///
/// `Num` / `Bool` 的字段目前没有处理函数读 —— 前端一律以 JSON 字符串传参。
/// 但保留这两个变体是**正确性要求**而不是预留：`variant_to_arg` 必须能把
/// `VT_I4 / VT_R8 / VT_BOOL` 解出来，否则哪天有调用方直接传数字，
/// 会变成 `DISP_E_TYPEMISMATCH`（"类型不匹配"）而不是一个可读的错误。
#[allow(dead_code)]
pub enum Arg {
    Str(String),
    Num(f64),
    Bool(bool),
    None,
}

/// 回给 JS 的值（其余类型等用到再加，**不预留**）
pub enum Ret {
    Str(String),
    Bool(bool),
}

fn engine() -> Result<&'static Engine, String> {
    Engine::shared(&logging::exe_dir())
}

/// 与引擎自己返回的信封逐字一致，前端那层解析不用区分"谁报的错"
fn err_envelope(msg: &str) -> String {
    let mut out = String::from("{\"isError\":true,\"value\":");
    push_json_str(&mut out, msg);
    out.push('}');
    out
}

/// 按 JSON 字符串规则转义并**带引号**追加（手拼 JSON；不引第三方库）
fn push_json_str(out: &mut String, s: &str) {
    out.push('"');
    for ch in s.chars() {
        match ch {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if (c as u32) < 0x20 => out.push_str(&format!("\\u{:04x}", c as u32)),
            c => out.push(c),
        }
    }
    out.push('"');
}

fn arg_str(args: &[Arg], i: usize) -> Option<&str> {
    match args.get(i) {
        Some(Arg::Str(s)) => Some(s.as_str()),
        _ => None,
    }
}

pub fn call(object: &str, method: &str, args: &[Arg]) -> Ret {
    match object {
        "mf" => mf(method, args),
        other => Ret::Str(err_envelope(&format!("未知宿主对象：{other}"))),
    }
}

/// `mf` 引擎桥
fn mf(method: &str, args: &[Arg]) -> Ret {
    match method {
        // 唯一的计算入口。返回**引擎的原始信封字符串**，不做任何包装或美化 ——
        // 多一层包装就多一处"到底是谁报的错"的歧义。
        "Dispatch" => {
            let name = arg_str(args, 0).unwrap_or("");
            let args_json = arg_str(args, 1).unwrap_or("{}");
            if name.is_empty() {
                return Ret::Str(err_envelope("Dispatch 缺少 action 名"));
            }
            match engine() {
                Ok(e) => match e.call_json(name, args_json) {
                    Ok(s) => Ret::Str(s),
                    Err(msg) => Ret::Str(err_envelope(&msg)),
                },
                Err(msg) => Ret::Str(err_envelope(&msg)),
            }
        }

        // 前端启动探测用：引擎能不能加载
        "Ready" => Ret::Bool(engine().is_ok()),

        "Version" => Ret::Str(VERSION.to_string()),

        // 只问注册表，不执行 —— 界面据此决定哪些模式可点
        "FunctionExists" => {
            let name = arg_str(args, 0).unwrap_or("");
            Ret::Bool(engine().map(|e| e.exists(name)).unwrap_or(false))
        }

        // 诊断：DLL 路径、是否加载成功、失败原因
        "EngineInfo" => Ret::Str(engine_info()),

        // 导出：把前端拼好的文本（CSV）写到 exe 同目录的 exports/ 下。
        //
        // 为什么让宿主来写，而不是在页面里用 blob 下载：
        // WebView2 里的 blob 下载不会弹保存框，用户拿不到文件（无 UI 的窗口
        // 甚至连下载提示都没有）。落盘路径固定，返回值就是完整路径，用户直接可开。
        "SaveText" => {
            let name = arg_str(args, 0).unwrap_or("");
            let content = arg_str(args, 1).unwrap_or("");
            Ret::Str(save_text(name, content))
        }

        other => Ret::Str(err_envelope(&format!("宿主对象 mf 没有方法 {other}"))),
    }
}

/// 把文本写到 `exports/<name>`，返回 `{"isError":false,"value":"<完整路径>"}`。
///
/// 文件名只保留 ASCII 字母数字与 `._-`：导出接口是"用户可见的写文件入口"，
/// 必须堵住 `../` 穿越与盘符注入，否则一个拼错的文件名就能写到任意位置。
fn save_text(name: &str, content: &str) -> String {
    let safe: String = name
        .chars()
        .filter(|c| c.is_ascii_alphanumeric() || *c == '.' || *c == '_' || *c == '-')
        .collect();
    if safe.is_empty() {
        return err_envelope("导出文件名无效（只允许字母数字与 . _ -）");
    }

    let dir = logging::exe_dir().join("exports");
    if let Err(e) = std::fs::create_dir_all(&dir) {
        return err_envelope(&format!("无法创建导出目录：{e}"));
    }

    let path = dir.join(&safe);
    match std::fs::write(&path, content.as_bytes()) {
        Ok(_) => {
            let mut out = String::from("{\"isError\":false,\"value\":");
            push_json_str(&mut out, &path.to_string_lossy());
            out.push('}');
            out
        }
        Err(e) => err_envelope(&format!("写入失败：{e}")),
    }
}

fn engine_info() -> String {
    let dll = Engine::dll_path(&logging::exe_dir());
    let mut out = String::from("{");
    match engine() {
        Ok(_) => out.push_str("\"loaded\":true,"),
        Err(msg) => {
            out.push_str("\"loaded\":false,\"error\":");
            push_json_str(&mut out, &msg);
            out.push(',');
        }
    }
    out.push_str("\"dll\":");
    push_json_str(&mut out, &dll.to_string_lossy());
    out.push_str(",\"hostVersion\":");
    push_json_str(&mut out, VERSION);
    out.push('}');
    out
}
