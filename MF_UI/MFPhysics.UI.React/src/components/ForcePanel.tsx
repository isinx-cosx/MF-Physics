/**
 * ForcePanel.tsx — 选中物体的受力分析。
 *
 * 数据**完全来自引擎**（world_state 里每个刚体的 `forces` 数组），
 * 前端不重新推理任何力。理由：如果界面自己算一遍，
 * 就会出现"箭头画的和实际驱动运动的不一致"——物理教学软件最不能犯的错。
 *
 * 一个必须说清的语义：支持力不是主动力，而是**接触约束的反作用**。
 * 面板上明确标注，避免学生以为它跟重力一样是"某种场给的"。
 */

import type { BodySnapshot, ForceItem } from "../lib/engine/types";

type Props = {
  body: BodySnapshot | null;
  /** 引擎是否提供 world_state（否则整块面板说明为什么空）。 */
  enabled: boolean;
  disabledReason: string;
};

const FORCE_COLORS: Record<string, string> = {
  gravity: "#dc2626",
  normal: "#2563eb",
  friction: "#d97706",
  drag: "#64748b",
  spring: "#0891b2",
  constraint: "#4f46e5",
  contact: "#db2777",
};

function fmt(v: number | undefined, digits = 3): string {
  if (v === undefined || !Number.isFinite(v)) return "—";
  return v.toFixed(digits);
}

function direction(f: ForceItem): string {
  if (f.magnitude < 1e-9) return "—";
  const deg = (Math.atan2(f.fy, f.fx) * 180) / Math.PI;
  // 用熟悉的方位词而不是裸角度：向上/向下比 90°/‑90° 更好读
  if (Math.abs(deg) < 15) return "向右";
  if (Math.abs(deg - 180) < 15) return "向左";
  if (Math.abs(deg - 90) < 15) return "向上";
  if (Math.abs(deg + 90) < 15) return "向下";
  return `${deg.toFixed(0)}°`;
}

export default function ForcePanel({ body, enabled, disabledReason }: Props) {
  if (!enabled) {
    return (
      <div className="panel">
        <div className="panel-head">受力分析</div>
        <div className="panel-body panel-empty">{disabledReason}</div>
      </div>
    );
  }

  if (!body) {
    return (
      <div className="panel">
        <div className="panel-head">受力分析</div>
        <div className="panel-body panel-empty">
          点选视口里的任意物体，这里会列出它此刻受到的每一个力。
        </div>
      </div>
    );
  }

  const forces = body.forces ?? [];
  const net = body.net;
  const mass = body.mass ?? 0;
  const accel = net && mass > 0 ? net.magnitude / mass : 0;
  const maxMag = forces.reduce((m, f) => Math.max(m, f.magnitude), 0);

  return (
    <div className="panel">
      <div className="panel-head">
        受力分析 <span className="panel-badge">#{body.id}</span>
      </div>

      <div className="panel-body">
        <div className="force-meta">
          <span>质量 {fmt(mass, 2)} kg</span>
          <span className={body.grounded ? "is-grounded" : ""}>
            {body.grounded ? "贴地" : "腾空"}
          </span>
        </div>

        {forces.length === 0 ? (
          <div className="panel-empty">
            该物体不受主动力（可能是静态刚体，被约束固定）。
          </div>
        ) : (
          <table className="force-table">
            <thead>
              <tr>
                <th>力</th>
                <th>大小 (N)</th>
                <th>方向</th>
              </tr>
            </thead>
            <tbody>
              {forces.map((f) => {
                const ratio = maxMag > 0 ? f.magnitude / maxMag : 0;
                return (
                  <tr key={f.name}>
                    <td>
                      <span
                        className="force-dot"
                        style={{ background: FORCE_COLORS[f.name] ?? "#334155" }}
                      />
                      {f.label || f.name}
                    </td>
                    <td className="num">
                      {fmt(f.magnitude, 2)}
                      <span className="bar">
                        <span
                          className="bar-fill"
                          style={{
                            width: `${Math.round(ratio * 100)}%`,
                            background: FORCE_COLORS[f.name] ?? "#334155",
                          }}
                        />
                      </span>
                    </td>
                    <td>{direction(f)}</td>
                  </tr>
                );
              })}
            </tbody>
          </table>
        )}

        {net && (
          <div className="force-net">
            <span>合力 ΣF</span>
            <span className="num">
              {fmt(net.magnitude, 2)} N
              <span className="dim">
                （{fmt(net.x, 2)}, {fmt(net.y, 2)}）
              </span>
            </span>
          </div>
        )}

        <div className="force-net">
          <span>加速度 a = ΣF/m</span>
          <span className="num">{fmt(accel, 3)} m/s²</span>
        </div>

        <div className="panel-note">
          <strong>支持力 N</strong> 不是主动力，而是<strong>地面接触约束的反作用</strong>：
          大小取"正好抵消向下合力"的值，所以静止时 N = G、物体不会继续下沉。
          摩擦方向恒与相对滑动相反，大小受 μ·N 限制。
        </div>
      </div>
    </div>
  );
}
