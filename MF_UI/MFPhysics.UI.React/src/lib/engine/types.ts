/**
 * types.ts — 引擎返回形状的类型定义。
 *
 * 只描述**宿主与引擎的真实契约**，不描述 UI 状态。
 * 契约源头：MF_Physics/mechanics_api.cpp 与 docs/ARCHITECTURE.md §2.2。
 */

/** 引擎返回的唯一形状。与数学引擎 math_call 的信封逐字一致。 */
export type Envelope = {
  isError: boolean;
  value: unknown;
};

/** 一个力的条目（引擎 force/forces.hpp 的 ForceItem）。 */
export type ForceItem = {
  name: string;
  label: string;
  fx: number;
  fy: number;
  magnitude: number;
};

/** 合力的描述。 */
export type NetForce = {
  x: number;
  y: number;
  magnitude: number;
};

/**
 * 一个刚体在某帧的快照。
 *
 * 前端**不缓存**物理量：每次 world_state 拿到的都是全量快照，直接覆盖。
 * 用增量重放会累积浮点漂移，几十帧后与引擎不一致。
 */
export type BodySnapshot = {
  id: number;
  x: number;
  y: number;
  vx: number;
  vy: number;
  angle?: number;
  angularVelocity?: number;
  speed?: number;
  mass?: number;
  /** 材质三件套：界面上要能看见每个物体的实际取值。 */
  restitution?: number;
  frictionStatic?: number;
  frictionKinetic?: number;
  /** 滚动阻力系数（只有圆形有意义）。 */
  rollingResistance?: number;
  shape?: string;
  /** 圆形内轨的弧段（弧度）：起点 + 扫过角度。前端据此画"入口/出口"开口。 */
  arcStart?: number;
  arcSweep?: number;
  /** 三角形的三个**局部**顶点（引擎给，前端照抄绘制，不自己推公式）。 */
  vertices?: Array<{ x: number; y: number }>;
  radius?: number;
  halfW?: number;
  halfH?: number;
  kind?: "dynamic" | "static" | "kinematic";
  grounded?: boolean;
  /** 该刚体当前受到的各个力；界面据此画受力分析图。 */
  forces?: ForceItem[];
  /** 合力。 */
  net?: NetForce;
};

/** 地面平面。 */
export type GroundInfo = {
  enabled: boolean;
  y: number;
  friction?: number;
  restitution?: number;
};

/** 天花板：与地面镜像，可关闭。 */
export type CeilingInfo = {
  enabled: boolean;
  y: number;
};

/** 弹簧元件（画折线用）。b === 0 表示另一端是固定锚点。 */
export type SpringInfo = {
  a: number;
  b: number;
  ax: number;
  ay: number;
  k: number;
  rest: number;
};

/** 距离约束：kind 0=绳 1=杆 2=铰链（物理同构，只影响画法）。 */
export type ConstraintInfo = {
  a: number;
  b: number;
  ax: number;
  ay: number;
  length: number;
  kind: number;
};

/** 滑轮：两段绳共用一根，center 是滑轮位置。 */
export type PulleyInfo = {
  a: number;
  b: number;
  cx: number;
  cy: number;
  bx: number;
  by: number;
  length: number;
  radius: number;
};

/** world_state / world_step 的返回。 */
export type WorldSnapshot = {
  step?: number;
  time?: number;
  gravity?: { x: number; y: number; magnitude: number };
  ground?: GroundInfo;
  ceiling?: CeilingInfo;
  springs?: SpringInfo[];
  constraints?: ConstraintInfo[];
  pulleys?: PulleyInfo[];
  integrator?: string;
  bodyCount?: number;
  bodies: BodySnapshot[];
};

/** world_step 的返回（含守恒量，用于数据面板）。 */
export type StepReport = {
  step?: number;
  time?: number;
  bodyCount?: number;
  kineticEnergy?: number;
  potentialEnergy?: number;
  totalEnergy?: number;
  momentum?: { x: number; y: number; magnitude: number };
  finite?: boolean;
};

export type FunctionList = { functions: string[]; count: number };

export type PhysicsInfo = {
  version?: string;
  phase?: string;
  units?: string;
  axes?: string;
  determinism?: string;
  envelope?: string;
  actions?: number;
};

// ── 安全窄化 ────────────────────────────────────────────────────────────────
//
// 跨语言返回值一律先当 unknown 处理再窄化：宿主可能把任意 JSON 透传上来，
// 直接断言成业务类型会把"形状不符"变成运行时的 undefined 崩溃。

function isObj(v: unknown): v is Record<string, unknown> {
  return !!v && typeof v === "object";
}

function num(o: Record<string, unknown>, k: string, d = 0): number {
  return typeof o[k] === "number" ? (o[k] as number) : d;
}

function optNum(o: Record<string, unknown>, k: string): number | undefined {
  return typeof o[k] === "number" ? (o[k] as number) : undefined;
}

function parseForces(v: unknown): ForceItem[] | undefined {
  if (!Array.isArray(v)) return undefined;
  const out: ForceItem[] = [];
  for (const raw of v) {
    if (!isObj(raw)) continue;
    out.push({
      name: typeof raw.name === "string" ? raw.name : "",
      label: typeof raw.label === "string" ? raw.label : "",
      fx: num(raw, "fx"),
      fy: num(raw, "fy"),
      magnitude: num(raw, "magnitude"),
    });
  }
  return out;
}

function parseNet(v: unknown): NetForce | undefined {
  if (!isObj(v)) return undefined;
  return { x: num(v, "x"), y: num(v, "y"), magnitude: num(v, "magnitude") };
}

export function asFunctionList(v: unknown): FunctionList | null {
  if (!isObj(v) || !Array.isArray(v.functions)) return null;
  const functions = v.functions.filter((x): x is string => typeof x === "string");
  const count = typeof v.count === "number" ? v.count : functions.length;
  return { functions, count };
}

export function asPhysicsInfo(v: unknown): PhysicsInfo | null {
  if (!isObj(v)) return null;
  const pick = (k: string): string | undefined =>
    typeof v[k] === "string" ? (v[k] as string) : undefined;
  return {
    version: pick("version"),
    phase: pick("phase"),
    units: pick("units"),
    axes: pick("axes"),
    determinism: pick("determinism"),
    envelope: pick("envelope"),
    actions: typeof v.actions === "number" ? v.actions : undefined,
  };
}

export function asStepReport(v: unknown): StepReport {
  if (!isObj(v)) return {};
  return {
    step: optNum(v, "step"),
    time: optNum(v, "time"),
    bodyCount: optNum(v, "bodyCount"),
    kineticEnergy: optNum(v, "kineticEnergy"),
    potentialEnergy: optNum(v, "potentialEnergy"),
    totalEnergy: optNum(v, "totalEnergy"),
    momentum: parseNet(v.momentum),
    finite: typeof v.finite === "boolean" ? v.finite : undefined,
  };
}

export function asWorldSnapshot(v: unknown): WorldSnapshot {
  if (!isObj(v)) return { bodies: [] };

  const rawBodies = Array.isArray(v.bodies) ? v.bodies : [];
  const bodies: BodySnapshot[] = [];
  for (const raw of rawBodies) {
    if (!isObj(raw) || typeof raw.id !== "number") continue;
    bodies.push({
      id: raw.id,
      x: num(raw, "x"),
      y: num(raw, "y"),
      vx: num(raw, "vx"),
      vy: num(raw, "vy"),
      angle: optNum(raw, "angle"),
      angularVelocity: optNum(raw, "angularVelocity"),
      speed: optNum(raw, "speed"),
      mass: optNum(raw, "mass"),
      restitution: optNum(raw, "restitution"),
      frictionStatic: optNum(raw, "frictionStatic"),
      frictionKinetic: optNum(raw, "frictionKinetic"),
      rollingResistance: optNum(raw, "rollingResistance"),
      shape: typeof raw.shape === "string" ? raw.shape : undefined,
      vertices: Array.isArray(raw.vertices)
        ? raw.vertices
            .filter((v): v is Record<string, unknown> => isObj(v))
            .map((v) => ({ x: num(v, "x"), y: num(v, "y") }))
        : undefined,
      radius: optNum(raw, "radius"),
      halfW: optNum(raw, "halfW"),
      halfH: optNum(raw, "halfH"),
      arcStart: optNum(raw, "arcStart"),
      arcSweep: optNum(raw, "arcSweep"),
      kind:
        raw.kind === "static" || raw.kind === "kinematic" || raw.kind === "dynamic"
          ? raw.kind
          : undefined,
      grounded: typeof raw.grounded === "boolean" ? raw.grounded : undefined,
      forces: parseForces(raw.forces),
      net: parseNet(raw.net),
    });
  }

  let ground: GroundInfo | undefined;
  if (isObj(v.ground)) {
    ground = {
      enabled: v.ground.enabled !== false,
      y: num(v.ground, "y"),
      friction: optNum(v.ground, "friction"),
      restitution: optNum(v.ground, "restitution"),
    };
  }

  let gravity: WorldSnapshot["gravity"];
  if (isObj(v.gravity)) {
    gravity = {
      x: num(v.gravity, "x"),
      y: num(v.gravity, "y"),
      magnitude: num(v.gravity, "magnitude"),
    };
  }

  let ceiling: CeilingInfo | undefined;
  if (isObj(v.ceiling)) {
    ceiling = { enabled: v.ceiling.enabled === true, y: num(v.ceiling, "y") };
  }

  const arr = (key: string): Record<string, unknown>[] =>
    Array.isArray(v[key]) ? (v[key] as unknown[]).filter(isObj) : [];

  const springs: SpringInfo[] = arr("springs").map((s) => ({
    a: num(s, "a"),
    b: num(s, "b"),
    ax: num(s, "ax"),
    ay: num(s, "ay"),
    k: num(s, "k"),
    rest: num(s, "rest"),
  }));

  const constraints: ConstraintInfo[] = arr("constraints").map((s) => ({
    a: num(s, "a"),
    b: num(s, "b"),
    ax: num(s, "ax"),
    ay: num(s, "ay"),
    length: num(s, "length"),
    kind: num(s, "kind"),
  }));

  const pulleys: PulleyInfo[] = arr("pulleys").map((s) => ({
    a: num(s, "a"),
    b: num(s, "b"),
    cx: num(s, "cx"),
    cy: num(s, "cy"),
    bx: num(s, "bx"),
    by: num(s, "by"),
    length: num(s, "length"),
    radius: num(s, "radius", 0.15),
  }));

  return {
    step: optNum(v, "step"),
    time: optNum(v, "time"),
    gravity,
    ground,
    ceiling,
    springs,
    constraints,
    pulleys,
    integrator: typeof v.integrator === "string" ? v.integrator : undefined,
    bodyCount: optNum(v, "bodyCount"),
    bodies,
  };
}
