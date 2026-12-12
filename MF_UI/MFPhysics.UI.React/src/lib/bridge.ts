/**
 * bridge.ts — WebView2 宿主对象桥。
 *
 * 唯一的跨语言入口是 `window.chrome.webview.hostObjects.sync.mf.Dispatch`。
 * 三个必须遵守的约束：
 *
 * 1. **成员名大小写敏感**，且是 PascalCase。写 `dispatch` 会抛 0x80070057。
 * 2. **同步调用会占住渲染进程主线程**。物理每帧一次，单次开销远小于一次
 *    网格计算，所以帧循环走同步；只有长时间离线仿真才该走异步通道。
 * 3. **engineCall 永不 throw**。所有异常都包成 {isError:true} 信封。
 *    让异常逃到 React 里会变成整页白屏，而白屏是最难定位的失败方式。
 */

import type { Envelope } from "./engine/types";

type DispatchFn = (name: string, argsJson: string) => string;

/** 宿主注入的对象。字段全部可选 —— 未注入时不能假设它存在。 */
type HostBridge = {
  Dispatch?: DispatchFn;
  SaveText?: (name: string, content: string) => string;
  Open3DWindow?: () => string;
};

/**
 * 取宿主桥。宿主未注入（例如直接用浏览器打开 dev server）时返回 null。
 *
 * ⚠ 实测踩过的坑（2026-10-06，WebView2 + Tauri）：
 *   `chrome.webview.hostObjects` 是一个**函数**（调它返回异步命名空间），
 *   而 `.sync.mf` 这个同步代理对象**本身可调用** —— `typeof` 给出的是
 *   **"function"**，不是 "object"。
 *   早先这里写的是 `if (typeof mf !== "object") return null`，于是桥明明可用
 *   却被判定为"未注入"，界面一直显示引擎不可达，而宿主日志里
 *   "宿主对象 mf 已注册" 一切正常。
 *   所以这里只判 `!= null`，能不能用交给 Dispatch 的类型判断。
 */
function hostBridge(): HostBridge | null {
  const w = window as unknown as {
    chrome?: {
      webview?: {
        hostObjects?: Record<string, unknown>;
      };
    };
  };
  // hostObjects 是函数，属性访问照常有效（.sync 是同步命名空间）
  const hostObjects = w.chrome?.webview?.hostObjects;
  if (!hostObjects) return null;

  const sync = hostObjects["sync"] as Record<string, unknown> | undefined;
  if (!sync) return null;

  const mf = sync["mf"];
  if (!mf) return null;

  // 同步代理是"可调用对象"，object 与 function 都要接受
  const kind = typeof mf;
  if (kind !== "object" && kind !== "function") return null;

  return mf as HostBridge;
}

/**
 * 宿主桥是否可用。
 *
 * "不可用"是**环境状态，不是错误**：用浏览器开 http://127.0.0.1:5173 调试 UI
 * 时必然不可用，这属于正常开发流程。
 */
export function bridgeAvailable(): boolean {
  const b = hostBridge();
  return !!b && typeof b.Dispatch === "function";
}

/** 浏览器里直接打开时的固定说明文案。 */
export const NO_BRIDGE_MESSAGE =
  "未检测到引擎桥（hostObjects.mf）。这是浏览器直开 dev server 的正常状态；" +
  "要跑真实物理请启动 mf-physics-host.exe。";

/**
 * 调用引擎的一个 action，返回 `{isError, value}` 信封。
 *
 * 无论发生什么（桥缺失、宿主抛错、返回非 JSON、返回形状不对），
 * 都返回合法信封而不是抛出。
 */
export function engineCall(
  name: string,
  args: Record<string, unknown> = {},
): Envelope {
  const b = hostBridge();
  if (!b || typeof b.Dispatch !== "function") {
    return { isError: true, value: NO_BRIDGE_MESSAGE };
  }

  let raw: unknown;
  try {
    raw = b.Dispatch(name, JSON.stringify(args));
  } catch (e) {
    // 宿主抛错（含 COM 的 HRESULT 异常）—— 转成信封，绝不外泄
    return { isError: true, value: `桥调用失败: ${describe(e)}` };
  }

  if (typeof raw !== "string") {
    return { isError: true, value: "宿主返回了非字符串结果" };
  }

  let parsed: unknown;
  try {
    parsed = JSON.parse(raw);
  } catch {
    return {
      isError: true,
      value: `宿主返回的不是合法 JSON: ${raw.slice(0, 200)}`,
    };
  }

  // 形状校验：宿主可能把任意 JSON 透传上来，不能盲信
  if (
    parsed &&
    typeof parsed === "object" &&
    typeof (parsed as Record<string, unknown>).isError === "boolean" &&
    "value" in (parsed as Record<string, unknown>)
  ) {
    return parsed as Envelope;
  }
  return { isError: true, value: "宿主返回的 JSON 不是 {isError, value} 信封" };
}

/**
 * 把文本交给宿主落盘，返回 `{isError, value: 完整路径}`。
 *
 * 为什么不走浏览器下载：WebView2 里 blob 下载不弹保存框，
 * 无 UI 的窗口里用户根本拿不到文件。宿主写 `exports/` 下，
 * 返回值就是路径，用户可以直接打开。
 */
export function saveText(name: string, content: string): Envelope {
  const b = hostBridge();
  if (!b || typeof b.SaveText !== "function") {
    return { isError: true, value: "宿主不支持导出（缺少 SaveText）" };
  }
  let raw: unknown;
  try {
    raw = b.SaveText(name, content);
  } catch (e) {
    return { isError: true, value: `导出失败: ${describe(e)}` };
  }
  if (typeof raw !== "string") {
    return { isError: true, value: "宿主返回了非字符串结果" };
  }
  try {
    const parsed = JSON.parse(raw) as unknown;
    if (
      parsed &&
      typeof parsed === "object" &&
      typeof (parsed as Record<string, unknown>).isError === "boolean"
    ) {
      return parsed as Envelope;
    }
  } catch {
    /* 落到下面的统一错误 */
  }
  return { isError: true, value: "宿主返回的导出结果不是信封" };
}

/**
 * 引擎约定的"未实现"占位文本。
 *
 * ⚠ 陷阱：`isError:false` **不等于**结果可用 —— `"未实现"` 也是 isError:false。
 * 判断"这个功能到底能不能用"必须同时看 isError 和这个占位符。
 */
export const NOT_IMPLEMENTED = "未实现";

/** 结果是否真的可用（既没报错，也不是"未实现"占位）。 */
export function isUsable(env: Envelope): boolean {
  return !env.isError && env.value !== NOT_IMPLEMENTED;
}

/** 把信封里的错误消息取成可显示的一行文本。 */
export function errorText(env: Envelope): string {
  if (!env.isError) return "";
  return typeof env.value === "string" ? env.value : JSON.stringify(env.value);
}

function describe(e: unknown): string {
  if (e instanceof Error) return e.message;
  return String(e);
}

/**
 * 打开独立的三维窗口（另一个进程，无 WebView2）。
 *
 * 为什么由宿主启动而不是网页直接开：WebView2 里无法 spawn 进程，
 * 而三维窗口是 native 程序。宿主负责找路径、启动、把 pid 报回来。
 */
export function open3DWindow(): Envelope {
  const b = hostBridge();
  if (!b || typeof b.Open3DWindow !== "function") {
    return { isError: true, value: "宿主不支持打开三维窗口（缺少 Open3DWindow）" };
  }
  let raw: unknown;
  try {
    raw = b.Open3DWindow();
  } catch (e) {
    return { isError: true, value: `打开三维窗口失败: ${describe(e)}` };
  }
  if (typeof raw !== "string") {
    return { isError: true, value: "宿主返回了非字符串结果" };
  }
  try {
    const parsed: unknown = JSON.parse(raw);
    if (parsed && typeof parsed === "object" && "isError" in parsed) {
      const env = parsed as { isError?: unknown; value?: unknown };
      return {
        isError: env.isError === true,
        value: env.value,
      } as Envelope;
    }
    return { isError: false, value: parsed };
  } catch {
    return { isError: true, value: `宿主返回的不是 JSON：${raw.slice(0, 80)}` };
  }
}