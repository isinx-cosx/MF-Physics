/**
 * main.tsx — 应用入口。
 *
 * 两个刻意的安排：
 *   1. **错误边界装在最外层**。组件抛错时给出可读提示，而不是整页白屏 ——
 *      白屏是最难定位的失败方式（看不到任何栈、也不知道是数据还是渲染的问题）。
 *   2. 桥不可用**不当作错误**。用浏览器直接开 dev server 调试 UI 时
 *      hostObjects 必然不存在，这是正常开发流程，界面要能照常渲染。
 */

import React from "react";
import { createRoot } from "react-dom/client";
import App from "./App";
import "./styles/app.css";

type BoundaryState = { err: Error | null };

class Boundary extends React.Component<{ children: React.ReactNode }, BoundaryState> {
  constructor(props: { children: React.ReactNode }) {
    super(props);
    this.state = { err: null };
  }

  static getDerivedStateFromError(err: Error): BoundaryState {
    return { err };
  }

  render() {
    if (this.state.err) {
      return (
        <div className="crash">
          <h1>界面渲染失败</h1>
          <p>
            这是前端自身的错误，与物理引擎无关。下面是可以反馈给开发者的完整栈：
          </p>
          <pre>{String(this.state.err.stack ?? this.state.err.message)}</pre>
          <button type="button" onClick={() => window.location.reload()}>
            重新加载
          </button>
        </div>
      );
    }
    return this.props.children;
  }
}

const rootEl = document.getElementById("root");
if (!rootEl) {
  // 模板被改坏时给出明确原因，而不是在 createRoot 里抛一句看不懂的 null 错误
  throw new Error("index.html 缺少 <div id=\"root\">，无法挂载应用");
}

createRoot(rootEl).render(
  <React.StrictMode>
    <Boundary>
      <App />
    </Boundary>
  </React.StrictMode>,
);
