/**
 * ElementPanel.tsx — 「元件」面板：弹簧 / 绳 / 杆 / 铰链 / 滑轮。
 *
 * 这些**不是刚体**，在引擎里是约束与边界：
 *   弹簧 = 胡克力        绳 = 不可伸长的距离约束
 *   杆   = 同上，显示为粗实线        铰链 = 长度为 0 的距离约束
 *   滑轮 = 两段绳共用一根（|pa−滑轮| + |pb−滑轮| = 长度）
 *
 * 面板只负责收集"往哪个方向上挂"，不构造物理参数以外的任何东西：
 * 锚点、绳长都由 App 按选中物体算好再交给引擎。
 */

export type ElementKind = "spring" | "rope" | "rod" | "hinge" | "pulley";

const ITEMS: Array<{ kind: ElementKind; label: string; hint: string }> = [
  { kind: "spring", label: "弹簧", hint: "接在选中物体上方，胡克力 F = −k·Δx" },
  { kind: "rope", label: "绳", hint: "距离约束，不可伸长，画细线" },
  { kind: "rod", label: "杆", hint: "距离约束，画粗实线" },
  { kind: "hinge", label: "铰链", hint: "把物体钉在一个点上（长度 0 的约束）" },
  { kind: "pulley", label: "滑轮", hint: "选中物体绕过一个固定滑轮，另一端接锚点" },
];

type Props = {
  enabled: boolean;
  disabledReason: string;
  onAdd: (kind: ElementKind) => void;
};

export default function ElementPanel({ enabled, disabledReason, onAdd }: Props) {
  return (
    <div className="panel">
      <div className="panel-head">元件</div>
      <div className="panel-body">
        {!enabled ? (
          <div className="panel-empty">{disabledReason}</div>
        ) : (
          <>
            <div className="shape-row">
              {ITEMS.map((it) => (
                <button
                  key={it.kind}
                  type="button"
                  className="shape-btn"
                  title={it.hint}
                  onClick={() => onAdd(it.kind)}
                >
                  {it.label}
                </button>
              ))}
            </div>
            <div className="panel-empty small">
              先选中一个物体，再点上面的按钮；元件会挂在它上方。
            </div>
          </>
        )}
      </div>
    </div>
  );
}
