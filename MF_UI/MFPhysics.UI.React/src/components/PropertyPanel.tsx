/**
 * PropertyPanel.tsx — 选中物体的属性与编辑。
 *
 * 编辑一律走 `world_set_body`，删除走 `world_remove_body`：
 * 前端**不猜结果**，改完重新读一次 world_state 作为唯一真值。
 *
 * 为什么不做"本地先改、再同步"：物理在下一帧就会覆盖掉，
 * 乐观更新只会让界面短暂显示一个引擎从未承认过的值。
 */

import type { BodySnapshot } from "../lib/engine/types";

type Props = {
  body: BodySnapshot | null;
  editable: boolean;
  onClear: () => void;
  onPatch: (patch: Record<string, number | boolean>) => void;
  onDelete: () => void;
};

function fmt(v: number | undefined, digits = 3): string {
  if (v === undefined || !Number.isFinite(v)) return "—";
  return v.toFixed(digits);
}

export default function PropertyPanel({ body, editable, onClear, onPatch, onDelete }: Props) {
  if (!body) {
    return (
      <div className="panel">
        <div className="panel-head">属性</div>
        <div className="panel-body">
          <div className="panel-empty">在视口里点选一个物体查看属性。</div>
        </div>
      </div>
    );
  }

  const isCircle = body.shape === "circle";
  const isFixed = body.kind === "static";
  const angleDeg = ((body.angle ?? 0) * 180) / Math.PI;

  return (
    <div className="panel">
      <div className="panel-head">
        属性 #{body.id}
        <button type="button" className="panel-x" onClick={onClear} title="取消选中">
          ×
        </button>
      </div>

      <div className="panel-body scroll">
        <div className="prop-row">
          <span className="prop-key">状态</span>
          <span className="prop-val">{isFixed ? "固定" : "动态"}</span>
        </div>
        <div className="prop-row">
          <span className="prop-key">形状</span>
          <span className="prop-val">
            {body.shape === "circle" ? "圆" : body.shape === "box" ? "矩形" : "三角形"}
          </span>
        </div>

        <div className="panel-section">材质与尺寸（可改）</div>

        {!isFixed && (
          <Row label="质量 (kg)">
            <NumberInput
              value={body.mass ?? 1}
              min={0.01}
              step={0.5}
              disabled={!editable}
              onCommit={(v) => onPatch({ mass: v })}
            />
          </Row>
        )}

        {isCircle ? (
          <Row label="半径 (m)">
            <NumberInput
              value={body.radius ?? 0.5}
              min={0.02}
              step={0.05}
              disabled={!editable}
              onCommit={(v) => onPatch({ radius: v })}
            />
          </Row>
        ) : (
          <>
            <Row label="宽 (m)">
              <NumberInput
                value={(body.halfW ?? 0.5) * 2}
                min={0.1}
                step={0.2}
                disabled={!editable}
                onCommit={(v) => onPatch({ width: v })}
              />
            </Row>
            <Row label="高 (m)">
              <NumberInput
                value={(body.halfH ?? 0.5) * 2}
                min={0.1}
                step={0.2}
                disabled={!editable}
                onCommit={(v) => onPatch({ height: v })}
              />
            </Row>
          </>
        )}

        <Row label="角度 (°)">
          <NumberInput
            value={angleDeg}
            min={-180}
            max={180}
            step={5}
            disabled={!editable}
            onCommit={(v) => onPatch({ angle: (v * Math.PI) / 180 })}
          />
        </Row>

        <Row label="动摩擦 μk">
          <NumberInput
            value={body.frictionKinetic ?? 0}
            min={0}
            max={2}
            step={0.05}
            disabled={!editable}
            onCommit={(v) => onPatch({ friction_kinetic: v })}
          />
        </Row>

        <Row label="静摩擦 μs">
          <NumberInput
            value={body.frictionStatic ?? 0}
            min={0}
            max={2}
            step={0.05}
            disabled={!editable}
            onCommit={(v) => onPatch({ friction_static: v })}
          />
        </Row>

        <Row label="恢复系数 e">
          <NumberInput
            value={body.restitution ?? 0}
            min={0}
            max={1}
            step={0.05}
            disabled={!editable}
            onCommit={(v) => onPatch({ restitution: v })}
          />
        </Row>

        {isCircle && (
          <Row label="滚动阻力 μr">
            <NumberInput
              value={body.rollingResistance ?? 0}
              min={0}
              max={0.5}
              step={0.005}
              disabled={!editable}
              onCommit={(v) => onPatch({ rolling_resistance: v })}
            />
          </Row>
        )}

        <label className="toggle inline">
          <input
            type="checkbox"
            checked={isFixed}
            disabled={!editable}
            onChange={(e) => onPatch({ static: e.target.checked })}
          />
          固定（不受力、位置不变、仍可被撞）
        </label>

        <div className="panel-section">当前位置（拖拽可改）</div>
        <div className="prop-row">
          <span className="prop-key">x</span>
          <span className="prop-val">{fmt(body.x)}</span>
        </div>
        <div className="prop-row">
          <span className="prop-key">y</span>
          <span className="prop-val">{fmt(body.y)}</span>
        </div>
        <div className="prop-row">
          <span className="prop-key">速率</span>
          <span className="prop-val">{fmt(body.speed)}</span>
        </div>

        <button type="button" className="btn btn-danger block" onClick={onDelete}>
          删除该物体
        </button>
      </div>
    </div>
  );
}

function Row({ label, children }: { label: string; children: React.ReactNode }) {
  return (
    <div className="prop-row">
      <span className="prop-key">{label}</span>
      <span className="prop-val">{children}</span>
    </div>
  );
}

/**
 * 数字输入：**失焦或回车**才提交。
 *
 * 每次按键都提交的话，输入 "0.05" 会先提交 0（半径 0 直接报错），
 * 而且会在一秒内往引擎发十几个请求。
 */
function NumberInput({
  value,
  min,
  max,
  step,
  disabled,
  onCommit,
}: {
  value: number;
  min?: number;
  max?: number;
  step: number;
  disabled?: boolean;
  onCommit: (v: number) => void;
}) {
  return (
    <input
      className="prop-input"
      type="number"
      defaultValue={Number.isFinite(value) ? Number(value.toFixed(4)) : 0}
      key={value}
      min={min}
      max={max}
      step={step}
      disabled={disabled}
      onBlur={(e) => {
        const v = Number(e.target.value);
        if (Number.isFinite(v)) onCommit(v);
      }}
      onKeyDown={(e) => {
        if (e.key === "Enter") (e.target as HTMLInputElement).blur();
      }}
    />
  );
}
