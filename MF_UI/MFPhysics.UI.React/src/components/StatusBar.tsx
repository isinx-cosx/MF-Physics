/**
 * StatusBar.tsx — 底栏状态。
 *
 * 这一栏存在的理由：引擎缺失 / 桥未注入 / action 未实现，这三种情况
 * 在界面上都表现为"点了没反应"。状态栏把它们**区分开**，
 * 让用户一眼看出是环境问题、引擎问题还是功能还没做。
 */

import type { EngineStatus } from "../lib/engine/selfCheck";

type Props = {
  status: EngineStatus;
  missing: string[];
  lastError: string | null;
  onDismissError: () => void;
};

export default function StatusBar({
  status,
  missing,
  lastError,
  onDismissError,
}: Props) {
  const tone = status.reachable ? "ok" : status.bridge ? "warn" : "idle";

  return (
    <div className="statusbar">
      <span className={`dot dot-${tone}`} />
      <span className="status-text">{status.message}</span>

      {status.reachable && (
        <span className="status-chip">{status.actionCount} actions</span>
      )}

      {status.reachable && missing.length > 0 && (
        <span
          className="status-chip is-warn"
          title={`界面引用了但引擎尚未注册：${missing.join(", ")}`}
        >
          未实现 {missing.length} 项
        </span>
      )}

      {!status.reachable && status.bridge && (
        <span className="status-chip is-warn">引擎不可达</span>
      )}

      <span className="status-spacer" />

      {lastError && (
        <span className="status-error" title={lastError}>
          {lastError.length > 120 ? `${lastError.slice(0, 120)}…` : lastError}
          <button type="button" className="status-err-close" onClick={onDismissError}>
            ×
          </button>
        </span>
      )}
    </div>
  );
}
