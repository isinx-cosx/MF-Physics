/**
 * PageShell.tsx — 功能页的公共外壳。
 *
 * 为什么功能页要单独成页而不是塞进右侧参数面板：
 * 「函数清单」这类页面是**浏览型**的（列表、搜索、展开），
 * 和「工作页」的形态（调参数、看视口、读受力）完全不同。
 * 硬塞进同一个布局，两边都会变得难用。
 */

import type { ReactNode } from "react";

type Props = {
  title: string;
  subtitle?: string;
  onClose: () => void;
  toolbar?: ReactNode;
  children: ReactNode;
};

export default function PageShell({ title, subtitle, onClose, toolbar, children }: Props) {
  return (
    <div className="page">
      <div className="page-head">
        <div className="page-titles">
          <h1>{title}</h1>
          {subtitle && <p className="page-sub">{subtitle}</p>}
        </div>
        <button type="button" className="page-back" onClick={onClose}>
          ← 返回工作页
        </button>
      </div>
      {toolbar && <div className="page-toolbar">{toolbar}</div>}
      <div className="page-body">{children}</div>
    </div>
  );
}
