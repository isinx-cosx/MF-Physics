/**
 * PageShell.tsx — 功能页的公共外壳。
 *
 * 为什么功能页要单独成页而不是塞进右侧参数面板：
 * 「函数清单」这类页面是**浏览型**的（列表、搜索、展开），
 * 和「工作页」的形态（调参数、看视口、读受力）完全不同。
 *
 * 刻意**不提供「返回工作页」按钮**：这一页本身就占着工作区，
 * 侧边栏随时可以切到别的页面。放一个返回按钮等于假设它是浮层，
 * 与"它就是工作区里的一个页"这个事实自相矛盾。
 */

import type { ReactNode } from "react";

type Props = {
  title: string;
  subtitle?: string;
  toolbar?: ReactNode;
  children: ReactNode;
};

export default function PageShell({ title, subtitle, toolbar, children }: Props) {
  return (
    <div className="page">
      <div className="page-head">
        <div className="page-titles">
          <h1>{title}</h1>
          {subtitle && <p className="page-sub">{subtitle}</p>}
        </div>
      </div>
      {toolbar && <div className="page-toolbar">{toolbar}</div>}
      <div className="page-body">{children}</div>
    </div>
  );
}
