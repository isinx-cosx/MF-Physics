/**
 * PropertyPanel.tsx — 选中刚体的属性。
 *
 * 当前阶段是**只读**的：编辑质量/速度需要引擎提供 world_set_body，
 * 那是 Phase 1.2 的内容。这里刻意不做"本地改了但没送到引擎"的假编辑 ——
 * 那会造成"界面上看着变了、仿真行为没变"的最坏不一致。
 * 引擎补上 world_set_body 后，把输入框接上 onCommit 即可。
 */

import type { BodySnapshot } from "../lib/engine/types";

type Props = {
  body: BodySnapshot | null;
  onClear: () => void;
  /** 引擎是否提供 world_set_body（决定输入框是否可编辑）。 */
  editable: boolean;
};

function fmt(v: number | undefined, digits = 3): string {
  if (v === undefined || !Number.isFinite(v)) return "—";
  return v.toFixed(digits);
}

export default function PropertyPanel({ body, onClear, editable }: Props) {
  if (!body) {
    return (
      <div className="panel">
        <div className="panel-head">属性</div>
        <div className="panel-body panel-empty">
          在视口里点选一个物体查看属性。
        </div>
      </div>
    );
  }

  const kindText =
    body.kind === "static" ? "静态" : body.kind === "kinematic" ? "运动学" : "动态";
  const shapeText = body.shape === "box" ? "矩形" : "圆形";

  return (
    <div className="panel">
      <div className="panel-head">
        属性 <span className="panel-badge">#{body.id}</span>
        <button type="button" className="panel-close" onClick={onClear} title="取消选择">
          ×
        </button>
      </div>

      <div className="panel-body">
        <Row label="类型" value={kindText} />
        <Row label="形状" value={shapeText} />

        <div className="panel-section">位置（米）</div>
        <Row label="x" value={fmt(body.x)} />
        <Row label="y" value={fmt(body.y)} />

        <div className="panel-section">速度（米/秒）</div>
        <Row label="vx" value={fmt(body.vx)} />
        <Row label="vy" value={fmt(body.vy)} />
        <Row
          label="速率"
          value={fmt(Math.hypot(body.vx, body.vy))}
          hint="由 vx/vy 现算，不单独存储"
        />

        <div className="panel-section">姿态</div>
        <Row label="角度" value={`${fmt(body.angle)} rad`} />
        <Row
          label="角度"
          value={`${fmt(((body.angle ?? 0) * 180) / Math.PI, 1)}°`}
          hint="弧度是引擎真值；度数只在界面显示"
        />

        {(body.radius !== undefined ||
          body.halfW !== undefined ||
          body.halfH !== undefined) && (
          <>
            <div className="panel-section">尺寸（米）</div>
            {body.radius !== undefined && <Row label="半径" value={fmt(body.radius)} />}
            {body.halfW !== undefined && <Row label="半宽" value={fmt(body.halfW)} />}
            {body.halfH !== undefined && <Row label="半高" value={fmt(body.halfH)} />}
          </>
        )}

        {/* 材质：必须显示实际生效的值。调参时看不到"现在到底是多少"，
            就只能猜预设材质是什么，等于没参数。 */}
        <div className="panel-section">材质</div>
        <Row
          label="动摩擦 μk"
          value={fmt(body.frictionKinetic, 2)}
          hint="滑动时受到的阻力系数；与地面/斜块的接触用它"
        />
        <Row
          label="静摩擦 μs"
          value={fmt(body.frictionStatic, 2)}
          hint="决定能否粘住：斜面临界角 tanθ = μs"
        />
        <Row label="恢复系数 e" value={fmt(body.restitution, 2)} hint="碰撞弹性" />

        {!editable && (
          <div className="panel-note">
            编辑功能待引擎提供 <code>world_set_body</code>（Phase 1.2）。
            在此之前保持只读，避免出现"界面改了、仿真没变"的不一致。
          </div>
        )}
      </div>
    </div>
  );
}

function Row({
  label,
  value,
  hint,
}: {
  label: string;
  value: string;
  hint?: string;
}) {
  return (
    <div className="prop-row" title={hint}>
      <span className="prop-key">{label}</span>
      <span className="prop-val">{value}</span>
    </div>
  );
}
