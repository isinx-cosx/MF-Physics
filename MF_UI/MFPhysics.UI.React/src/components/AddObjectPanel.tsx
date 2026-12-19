/**
 * AddObjectPanel.tsx — 「添加物体」面板。
 *
 * 支持三种形状：**球体 / 方块 / 斜块**。
 * 斜块就是"带倾角的方块"，默认静态 —— 它扮演的是斜面（ramp）的角色，
 * 球能压在上面并沿斜面滑动（引擎侧的圆-旋转盒碰撞）。
 *
 * 摩擦分两个参数：
 *   μs（静摩擦因数）—— 决定"能不能粘住"，即斜面临界角 tanθ = μs；
 *   μk（动摩擦因数）—— 决定"滑动时受多大阻力"。
 * 合成一个数是做不出这个区别的，所以这里必须分开给。
 *
 * 面板只负责收集参数，**不创建也不计算任何东西** ——
 * 组装成 world_add_body 的参数交给 App，由引擎决定结果。
 */

import type { GroundInfo } from "../lib/engine/types";

export type BodyShape = "circle" | "box" | "triangle" | "circle_track";

export type BodySpec = {
  shape: BodyShape;
  radius: number;
  width: number;
  height: number;
  /** 倾角（度）。方块用：整体旋转角。 */
  angleDeg: number;
  /** 三角形专用：底边与斜边的**夹角**（度）。高度由 底宽×tan(夹角) 推出。 */
  triAngleDeg: number;
  mass: number;
  material: string;
  muS: number;
  muK: number;
  isStatic: boolean;
};

export const MATERIALS = ["steel", "rubber", "ice", "wood", "stone", "foam"] as const;

export const DEFAULT_SPEC: BodySpec = {
  shape: "circle",
  radius: 0.35,
  width: 6,
  height: 0.4,
  angleDeg: 30,
  triAngleDeg: 30,
  mass: 1.5,
  material: "rubber",
  muS: 0.6,
  muK: 0.45,
  isStatic: false,
};

/** 选中形状时的合理默认值：斜块默认静态、方块默认不倾斜、球默认不大不小。 */
export function specForShape(prev: BodySpec, shape: BodyShape): BodySpec {
  switch (shape) {
    case "circle":
      return { ...prev, shape, radius: 0.35, mass: 1.5, isStatic: false };
    case "box":
      return { ...prev, shape, width: 1.2, height: 1.2, angleDeg: 0, mass: 4, isStatic: false };
    case "triangle":
      // 三角形原语：底宽 + **夹角**（不是"斜块"预设）。想当斜面就勾固定。
      return { ...prev, shape, width: 4, triAngleDeg: 30, angleDeg: 0, mass: 1, isStatic: false };
    case "circle_track":
      // 圆形内轨：静止圆环，球从**内侧**滑动。必须固定。
      return { ...prev, shape, radius: 1.2, mass: 1, isStatic: true };
  }
}

/** 三角形的实际高度：由底宽与夹角推出。夹紧到 (0.1°, 85°) 避免 tan 爆掉。 */
export function triangleHeight(spec: BodySpec): number {
  const deg = Math.min(Math.max(spec.triAngleDeg, 0.1), 85);
  return spec.width * Math.tan((deg * Math.PI) / 180);
}

/**
 * 由形状规格算出「按钮添加」时的默认位置。
 *
 * 各形状的落点不同才对：斜块要**下端贴地**（否则看起来像浮在空中的板），
 * 方块要让底面贴地，球让最低点贴地。都按几何算，不写死数字。
 */
export function defaultPlacement(spec: BodySpec, ground: GroundInfo): { x: number; y: number } {
  const gy = ground.enabled ? ground.y : 0;
  if (spec.shape === "circle_track") {
    // 内轨：中心放在地面以上 radius 处，最低点贴地
    return { x: 0, y: gy + spec.radius };
  }
  if (spec.shape === "triangle") {
    // 三角形底边在局部 y=-half_h，中心抬高 height/2 就让它底面贴地
    return { x: 0, y: gy + triangleHeight(spec) / 2 };
  }
  if (spec.shape === "box") {
    return { x: 0, y: gy + spec.height / 2 + 2.5 };
  }
  return { x: 0, y: gy + spec.radius + 3.5 };
}

/** 斜块在上表里叫 "ramp"，到引擎里是三角形。 */
export function specToArgs(spec: BodySpec, x: number, y: number): Record<string, unknown> {
  const rad = (spec.angleDeg * Math.PI) / 180;
  const base: Record<string, unknown> = {
    material: spec.material,
    mass: spec.mass,
    friction_static: spec.muS,
    friction_kinetic: spec.muK,
    static: spec.isStatic,
  };

  if (spec.shape === "circle") {
    return { ...base, shape: "circle", x, y, radius: spec.radius };
  }
  if (spec.shape === "circle_track") {
    // 内轨始终是静止的（引擎侧 make_circle_track 已是 Static）
    return { ...base, shape: "circle_track", x, y, radius: spec.radius, static: true };
  }
  // 立方块是 box，三角形是 triangle。
  // 三角形的高度由**底宽 × tan(夹角)** 推出，用户只填夹角，不用反算高度。
  return {
    ...base,
    shape: spec.shape === "triangle" ? "triangle" : "box",
    x,
    y,
    width: spec.width,
    height: spec.shape === "triangle" ? triangleHeight(spec) : spec.height,
    angle: rad,
  };
}

type Props = {
  spec: BodySpec;
  enabled: boolean;
  disabledReason: string;
  onChange: (s: BodySpec) => void;
  onAdd: () => void;
};

export default function AddObjectPanel({
  spec,
  enabled,
  disabledReason,
  onChange,
  onAdd,
}: Props) {
  const set = <K extends keyof BodySpec>(k: K, v: BodySpec[K]) =>
    onChange({ ...spec, [k]: v });

  // 斜块的倾角由**宽高比**决定（三角形斜边），不是 angleDeg；
  // 方块才用 angleDeg。判据必须按同一个角算，否则临界角提示是错的。
  const slopeDeg = spec.shape === "triangle" ? spec.triAngleDeg : spec.angleDeg;
  const tanLimit = Math.tan((slopeDeg * Math.PI) / 180);

  return (
    <div className="panel add-panel">
      <div className="panel-head">添加物体</div>

      <div className="panel-body">
        {!enabled ? (
          <div className="panel-empty">{disabledReason}</div>
        ) : (
          <>
            <div className="shape-row">
              {(
                [
                  ["circle", "球体"],
                  ["box", "方块"],
                  ["triangle", "三角形"],
                  ["circle_track", "圆形内轨"],
                ] as Array<[BodyShape, string]>
              ).map(([k, label]) => (
                <button
                  key={k}
                  type="button"
                  className={`shape-btn${spec.shape === k ? " is-active" : ""}`}
                  onClick={() => onChange(specForShape(spec, k))}
                >
                  {label}
                </button>
              ))}
            </div>

            <div className="form-grid">
              {spec.shape === "circle" || spec.shape === "circle_track" ? (
                <Field label={spec.shape === "circle_track" ? "内轨半径 (m)" : "半径 (m)"}>
                  <NumberInput
                    value={spec.radius}
                    min={0.05}
                    step={0.05}
                    onChange={(v) => set("radius", v)}
                  />
                </Field>
              ) : spec.shape === "triangle" ? (
                <>
                  <Field label="底宽 (m)">
                    <NumberInput
                      value={spec.width}
                      min={0.2}
                      step={0.2}
                      onChange={(v) => set("width", v)}
                    />
                  </Field>
                  <Field label="夹角 (°)">
                    <NumberInput
                      value={spec.triAngleDeg}
                      min={1}
                      max={85}
                      step={1}
                      onChange={(v) => set("triAngleDeg", v)}
                    />
                  </Field>
                </>
              ) : (
                <>
                  <Field label="宽 (m)">
                    <NumberInput
                      value={spec.width}
                      min={0.2}
                      step={0.2}
                      onChange={(v) => set("width", v)}
                    />
                  </Field>
                  <Field label="高 (m)">
                    <NumberInput
                      value={spec.height}
                      min={0.1}
                      step={0.1}
                      onChange={(v) => set("height", v)}
                    />
                  </Field>
                  <Field label="倾角 (°)">
                    <NumberInput
                      value={spec.angleDeg}
                      min={-80}
                      max={80}
                      step={5}
                      onChange={(v) => set("angleDeg", v)}
                    />
                  </Field>
                </>
              )}

              <Field label="质量 (kg)">
                <NumberInput
                  value={spec.mass}
                  min={0.01}
                  step={0.5}
                  onChange={(v) => set("mass", v)}
                />
              </Field>

              <Field label="材质">
                <select
                  value={spec.material}
                  onChange={(e) => set("material", e.target.value)}
                >
                  {MATERIALS.map((m) => (
                    <option key={m} value={m}>
                      {m}
                    </option>
                  ))}
                </select>
              </Field>

              <Field label="静摩擦 μs">
                <NumberInput
                  value={spec.muS}
                  min={0}
                  max={2}
                  step={0.05}
                  onChange={(v) => set("muS", v)}
                />
              </Field>

              <Field label="动摩擦 μk">
                <NumberInput
                  value={spec.muK}
                  min={0}
                  max={2}
                  step={0.05}
                  onChange={(v) => set("muK", v)}
                />
              </Field>
            </div>

            <label className="toggle inline">
              <input
                type="checkbox"
                checked={spec.isStatic}
                onChange={(e) => set("isStatic", e.target.checked)}
              />
              固定不动（斜块/墙请勾上）
            </label>

            {spec.shape !== "circle" && spec.shape !== "circle_track" && (
              <div className="panel-note">
                临界角：tanθ = μs。当前 θ={slopeDeg.toFixed(1)}°（tanθ=
                {tanLimit.toFixed(2)}），μs={spec.muS.toFixed(2)} →{" "}
                {spec.muS >= tanLimit ? "能站住" : "会下滑"}
              </div>
            )}

            <button type="button" className="btn btn-primary block" onClick={onAdd}>
              添加（放在默认位置）
            </button>
            <div className="panel-empty small">
              也可以在视口里**双击**地面以上任意位置，按当前规格投放。
            </div>
          </>
        )}
      </div>
    </div>
  );
}

function Field({ label, children }: { label: string; children: React.ReactNode }) {
  return (
    <label className="form-field">
      <span>{label}</span>
      {children}
    </label>
  );
}

function NumberInput({
  value,
  min,
  max,
  step,
  onChange,
}: {
  value: number;
  min?: number;
  max?: number;
  step: number;
  onChange: (v: number) => void;
}) {
  return (
    <input
      type="number"
      value={Number.isFinite(value) ? value : 0}
      min={min}
      max={max}
      step={step}
      onChange={(e) => {
        const v = Number(e.target.value);
        if (Number.isFinite(v)) onChange(v);
      }}
    />
  );
}
