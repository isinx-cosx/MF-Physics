/**
 * cdp-eval.mjs —— 通过 CDP 在宿主页面里求值一段 JS。
 *
 * 为什么需要：宿主的界面跑在 WebView2 里，"页面到底看见了什么"无法从外面猜。
 * 原生对话框、宿主对象注入、首帧报错这类问题，唯一可靠的证据是在页面上下文里求值。
 *
 * 用法：
 *   1. 以调试端口启动宿主（PowerShell）：
 *        $env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS="--remote-debugging-port=9222"
 *        .\MF_Physics.Host.Rust\target\debug\mf-physics-host.exe
 *   2. node tools/cdp-eval.mjs "表达式" [端口]
 *
 * 例：
 *   node tools/cdp-eval.mjs "typeof window.chrome?.webview"
 *   node tools/cdp-eval.mjs "JSON.stringify(Object.keys(window.chrome || {}))"
 *
 * 只用 Node 内置的 fetch 与 WebSocket（Node 22+ 稳定），不装任何依赖。
 */

const arg2 = process.argv[2];
const port = process.argv[3] ?? "9222";

// 表达式来源三种，按需选：
//   · 直接给出（简单表达式）
//   · `-`  → 读环境变量 CDP_EXPR（**推荐**：绕开 shell 的引号/逗号/花括号拆分）
//   · `@路径` → 读文件（表达式较长时最清晰）
let expr = arg2;

if (arg2 === "-") {
  expr = process.env.CDP_EXPR ?? "";
} else if (arg2 && arg2.startsWith("@")) {
  const { readFileSync } = await import("node:fs");
  expr = readFileSync(arg2.slice(1), "utf8");
}

if (!expr) {
  console.error("用法: node tools/cdp-eval.mjs \"<js>\" | - | @<文件>  [端口]");
  console.error("      `-` 表示从环境变量 CDP_EXPR 读取表达式");
  process.exit(2);
}

const base = `http://127.0.0.1:${port}`;

let targets;
try {
  const r = await fetch(`${base}/json/list`, { signal: AbortSignal.timeout(4000) });
  targets = await r.json();
} catch (e) {
  console.error(`连不上 CDP ${base}：${e.message}`);
  console.error("宿主是否以 WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS=--remote-debugging-port 启动？");
  process.exit(3);
}

// 只挑页面目标；WebView2 还会注册 iframe / worker 等类型
const page = targets.find((t) => t.type === "page" && t.webSocketDebuggerUrl);
if (!page) {
  console.error("没有可用的页面目标。现有目标：");
  for (const t of targets) console.error(`  ${t.type}  ${t.url}`);
  process.exit(4);
}

const ws = new WebSocket(page.webSocketDebuggerUrl);
await new Promise((ok, err) => {
  ws.addEventListener("open", ok, { once: true });
  ws.addEventListener("error", () => err(new Error("WebSocket 连接失败")), { once: true });
});

const result = await new Promise((ok, err) => {
  const timer = setTimeout(() => err(new Error("等待 CDP 响应超时")), 10000);
  ws.addEventListener("message", (ev) => {
    let msg;
    try {
      msg = JSON.parse(ev.data);
    } catch {
      return;
    }
    if (msg.id === 1) {
      clearTimeout(timer);
      ok(msg);
    }
  });
  ws.send(
    JSON.stringify({
      id: 1,
      method: "Runtime.evaluate",
      params: { expression: expr, returnByValue: true, awaitPromise: true },
    }),
  );
});

ws.close();

if (result.error) {
  console.error("CDP 错误：", JSON.stringify(result.error));
  process.exit(5);
}

const r = result.result?.result;
if (result.result?.exceptionDetails) {
  console.error("页面抛出异常：");
  console.error(JSON.stringify(result.result.exceptionDetails, null, 2));
  process.exit(6);
}

// returnByValue 时值在 .value；否则打印描述
console.log(typeof r?.value === "string" ? r.value : JSON.stringify(r?.value ?? r, null, 2));
