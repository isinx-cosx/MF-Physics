/**
 * engineMap.ts — 界面模式名 → 引擎 action 的**唯一真源**。
 *
 * 两种模式：
 *   · `action`   —— 一次引擎调用。可用性 = 引擎是否注册了该 `fn`。
 *   · `scenario` —— **纯初始条件**，由前端连续发若干 world_* 调用拼出来，
 *                   物理本身仍全部由引擎计算。可用性 = 它需要的 action 是否齐全。
 *
 * 为什么"场景"做成 scenario 而不是引擎 action：
 *   预设场景只是初始状态（位置、速度、材质），不含任何物理逻辑。
 *   把它塞进引擎会让引擎多出一堆只在教学里用的名字；放在前端则
 *   改场景不用重编译 DLL，而物理仍然是引擎算的。
 *   真正需要引擎的（单摆的约束、弹簧的力、球球碰撞）**不在这里造**，
 *   标成未实现并说明缺什么。
 */

export type ArgKind = "number" | "int" | "bool" | "string";

export type ArgSpec = {
  /** 参数键名，必须与引擎 handler 读的键**逐字一致**（区分大小写）。 */
  key: string;
  kind: ArgKind;
  def?: number | boolean | string;
  label?: string;
};

export type ModeKind = "action" | "scenario";

export type ModeSpec = {
  id: string;
  label: string;
  group: string;
  desc: string;
  kind: ModeKind;
  /** kind === "action" 时必填。 */
  fn?: string;
  /** kind === "scenario" 时必填，对应 scenarios.ts 里的 id。 */
  scenario?: string;
  args: ArgSpec[];
  /** 该模式需要的全部引擎 action。任一缺失即不可用。 */
  requires: string[];
};

/**
 * 侧栏分组。
 *
 * 「世界控制」**不在**这里：它是一组引擎动作的直连入口（单步推进 /
 * 读取状态 / 世界配置 / 重置世界），属于**二维工作页**的工具条，
 * 不是导航。放进侧栏会让人以为点了会"切页面"，实际是切参数表单。
 */
export const MODE_GROUPS = ["经典力学", "引擎诊断"] as const;

/** 不进侧栏、但仍是 action 的分组（由工作页自己渲染）。 */
export const WORKPAGE_GROUPS = ["世界控制"] as const;

/**
 * 学科 → 子功能（维度）的分层。
 *
 * 为什么要有这一层：展示模板会越加越多，平铺在侧边栏里一屏放不下，
 * 而用户的心智模型是"学科 → 维度 → 模板"。
 * 于是侧边栏只留**学科 + 维度下拉框**，模板本身移到视口上方的「展示模板」区。
 *
 * 目前只支持平面运动，所以 dimensions 只有一项；
 * 将来加三维只要在这里加一条，侧边栏的选项与模板区会自动跟着变。
 */
export type DimensionSpec = { id: string; label: string; group: string };
export type DisciplineSpec = {
  id: string;
  label: string;
  dimensions: DimensionSpec[];
};

export const DISCIPLINES: DisciplineSpec[] = [
  {
    id: "classical",
    label: "经典力学",
    dimensions: [
    { id: "planar", label: "平面运动", group: "经典力学" },
    { id: "space3d", label: "三维运动", group: "经典力学" },
  ],
  },
];

export const MODES: ModeSpec[] = [
  // ── 场景（纯初始条件，前端拼）──────────────────────────────────────────
  {
    id: "scn_free_fall",
    label: "自由落体",
    group: "经典力学",
    desc: "无初速下落并弹跳，检验重力积分与恢复系数。",
    kind: "scenario",
    scenario: "free_fall",
    args: [],
    requires: ["world_create", "world_reset", "world_add_body"],
  },
  {
    id: "scn_projectile",
    label: "抛体运动",
    group: "经典力学",
    desc: "斜抛落地，可与解析射程对比。",
    kind: "scenario",
    scenario: "projectile",
    args: [],
    requires: ["world_create", "world_reset", "world_add_body"],
  },
  {
    id: "scn_bounce_stack",
    label: "多球弹跳",
    group: "经典力学",
    desc: "不同材质与半径的球同时下落，对照恢复系数。",
    kind: "scenario",
    scenario: "bounce_stack",
    args: [],
    requires: ["world_create", "world_reset", "world_add_body"],
  },
  {
    id: "scn_elastic_collision",
    label: "弹性碰撞",
    group: "经典力学",
    desc: "等质量正碰，e=1、无重力无阻尼：碰后速度互换，动量守恒。",
    kind: "scenario",
    scenario: "elastic_collision",
    args: [],
    requires: ["world_create", "world_reset", "world_add_body"],
  },
  {
    id: "scn_spring",
    label: "弹簧振子",
    group: "经典力学",
    desc: "胡克力 F=-k·Δx，在重力平衡点附近振动，总能量含弹性势能。",
    kind: "scenario",
    scenario: "spring_oscillator",
    args: [],
    // 弹簧是引擎侧的元件：缺 world_add_spring 就摆不出来
    requires: ["world_create", "world_reset", "world_add_body", "world_add_spring"],
  },
  {
    id: "scn_pendulum",
    label: "单摆",
    group: "经典力学",
    desc: "绳长 4 m 从水平释放；距离约束不可伸长，周期 T=2π√(L/g)。",
    kind: "scenario",
    scenario: "pendulum",
    args: [],
    requires: [
      "world_create",
      "world_reset",
      "world_add_body",
      "world_add_constraint",
    ],
  },
  {
    id: "scn_incline",
    label: "斜面（可调倾角）",
    group: "经典力学",
    desc: "三角形斜面 + 方块。改倾角立即重载：N 垂直斜面、f 沿斜面随之改变；超过临界角 atan(μs) 自动滑下。",
    kind: "scenario",
    scenario: "incline",
    args: [
      { key: "angle_deg", kind: "number", def: 30, label: "倾角 (°)" },
      { key: "mu_s", kind: "number", def: 0.6, label: "静摩擦 μs" },
      { key: "mu_k", kind: "number", def: 0.45, label: "动摩擦 μk" },
    ],
    requires: ["world_create", "world_reset", "world_add_body"],
  },
  {
    id: "scn_ceiling",
    label: "天花板弹跳",
    group: "经典力学",
    desc: "球在地面 y=0 与天花板 y=6 之间来回弹，演示天花板边界。",
    kind: "scenario",
    scenario: "ceiling_bounce",
    args: [],
    requires: ["world_create", "world_reset", "world_add_body"],
  },
  {
    id: "scn_spring_ceiling",
    label: "弹簧吊挂",
    group: "经典力学",
    desc: "弹簧上端接天花板、下端挂球，在重力平衡点附近振动。",
    kind: "scenario",
    scenario: "spring_ceiling",
    args: [],
    requires: [
      "world_create",
      "world_reset",
      "world_add_body",
      "world_add_spring",
    ],
  },
  {
    id: "scn_atwood",
    label: "滑轮（阿特伍德机）",
    group: "经典力学",
    desc: "2 kg 与 1 kg 挂在同一根绳上绕过滑轮；重的一侧下落，绳长守恒。",
    kind: "scenario",
    scenario: "atwood",
    args: [],
    requires: [
      "world_create",
      "world_reset",
      "world_add_body",
      "world_add_pulley",
    ],
  },
  {
    id: "scn_rod",
    label: "杆摆",
    group: "经典力学",
    desc: "用刚性杆代替绳；与绳是同一个距离约束，区别在画法（粗实线）。",
    kind: "scenario",
    scenario: "rod_pendulum",
    args: [],
    requires: [
      "world_create",
      "world_reset",
      "world_add_body",
      "world_add_constraint",
    ],
  },
  {
    id: "scn_hinge",
    label: "铰链",
    group: "经典力学",
    desc: "方块被钉在中心，球偏心撞击后绕铰链转动 —— 能转不能平移。",
    kind: "scenario",
    scenario: "hinge_spin",
    args: [],
    requires: [
      "world_create",
      "world_reset",
      "world_add_body",
      "world_add_constraint",
    ],
  },
  {
    id: "scn_q1_loop",
    label: "第1问 · 最小高度（光滑圆轨道）",
    group: "经典力学",
    desc:
      "斜面倾斜角 θ，小球从高 h 处静止释放，经光滑斜面进入圆形内轨（有入口/出口）。" +
      "临界 h_min = 5r/2（h 从轨道最低点量起）。",
    kind: "scenario",
    scenario: "q1_loop_min_h",
    args: [
      { key: "r", kind: "number", def: 1.0, label: "圆轨道半径 r (m)" },
      { key: "h", kind: "number", def: 2.5, label: "释放高度 h (m)" },
      { key: "theta_deg", kind: "number", def: 30, label: "斜面倾角 θ (°)" },
    ],
    requires: ["world_create", "world_reset", "world_add_body"],
  },
  {
    id: "scn_q2_break",
    label: "第2问 · 最高点断开（平抛）",
    group: "经典力学",
    desc:
      "轨道在最高点断开：小球到顶后以水平速度 v_top 飞出做平抛（h=5r/2 时 vx:vy=1:2）。",
    kind: "scenario",
    scenario: "q2_break_top",
    args: [
      { key: "r", kind: "number", def: 1.0, label: "圆轨道半径 r (m)" },
      { key: "h", kind: "number", def: 2.5, label: "释放高度 h (m)" },
      { key: "theta_deg", kind: "number", def: 30, label: "斜面倾角 θ (°)" },
    ],
    requires: ["world_create", "world_reset", "world_add_body"],
  },
  {
    id: "scn_q3_board",
    label: "第3问 · 木块滑上木板（摩擦生热）",
    group: "经典力学",
    desc:
      "木块以 v0 滑上不固定的长木板：木板-地面 μ2、木块-木板 μ1（μ1>μ2）；" +
      "Q=μ1·m·g·s_rel。",
    kind: "scenario",
    scenario: "board_block",
    args: [
      { key: "v0", kind: "number", def: 7.0, label: "木块进入木板速度 (m/s)" },
      { key: "m", kind: "number", def: 1.0, label: "木块质量 m (kg)" },
      { key: "M", kind: "number", def: 3.0, label: "木板质量 M (kg)" },
      { key: "mu1", kind: "number", def: 0.4, label: "木块-木板 μ1" },
      { key: "mu2", kind: "number", def: 0.05, label: "木板-地面 μ2" },
    ],
    requires: ["world_create", "world_reset", "world_add_body"],
  },
  {
    id: "scn_q4_incline",
    label: "第4问 · 斜面有摩擦",
    group: "经典力学",
    desc:
      "斜面有动摩擦 μ3（μ3<tanθ），圆轨道光滑。真实逐帧积分：" +
      "斜面上摩擦做功是真实算出来的，不再是能量折算。",
    kind: "scenario",
    scenario: "q4_incline_fric",
    args: [
      { key: "r", kind: "number", def: 1.0, label: "圆轨道半径 r (m)" },
      { key: "h", kind: "number", def: 2.5, label: "释放高度 h (m)" },
      { key: "theta_deg", kind: "number", def: 30, label: "斜面倾角 θ (°)" },
      { key: "mu3", kind: "number", def: 0.1, label: "斜面/轨道摩擦 μ3" },
    ],
    requires: ["world_create", "world_reset", "world_add_body"],
  },
  {
    id: "scn_q5_both",
    label: "第5问 · 斜面与轨道都有摩擦",
    group: "经典力学",
    desc:
      "附加题：斜面与圆形内轨都有摩擦 μ3（轨道物体的 μs/μk=μ3，球与轨道间有滚动摩擦）。",
    kind: "scenario",
    scenario: "q5_both_fric",
    args: [
      { key: "r", kind: "number", def: 1.0, label: "圆轨道半径 r (m)" },
      { key: "h", kind: "number", def: 2.5, label: "释放高度 h (m)" },
      { key: "theta_deg", kind: "number", def: 30, label: "斜面倾角 θ (°)" },
      { key: "mu3", kind: "number", def: 0.1, label: "斜面/轨道摩擦 μ3" },
    ],
    requires: ["world_create", "world_reset", "world_add_body"],
  },
  // ── 世界控制 ───────────────────────────────────────────────────────────
  {
    id: "world_step",
    label: "单步推进",
    group: "世界控制",
    desc: "推进一个固定步长。引擎不信任调用方的墙钟时间。",
    kind: "action",
    fn: "world_step",
    args: [
      { key: "dt", kind: "number", def: 0.016, label: "步长 dt (秒)" },
      { key: "substeps", kind: "int", def: 4, label: "子步数" },
    ],
    requires: ["world_step"],
  },
  {
    id: "world_state",
    label: "读取状态",
    group: "世界控制",
    desc: "返回全量快照（含每个刚体的受力分解）。",
    kind: "action",
    fn: "world_state",
    args: [],
    requires: ["world_state"],
  },
  {
    id: "world_create",
    label: "世界配置",
    group: "世界控制",
    desc: "重力、地面高度、积分器。改完再跑场景。",
    kind: "action",
    fn: "world_create",
    args: [
      { key: "gravity_y", kind: "number", def: -9.81, label: "重力 gy" },
      { key: "ground_y", kind: "number", def: 0, label: "地面高度 y" },
      { key: "ceiling_enabled", kind: "bool", def: false, label: "天花板" },
      { key: "ceiling_y", kind: "number", def: 10, label: "天花板高度 y" },
    ],
    requires: ["world_create"],
  },
  {
    id: "world_reset",
    label: "重置世界",
    group: "世界控制",
    desc: "清空全部刚体与时间累加器。",
    kind: "action",
    fn: "world_reset",
    args: [],
    requires: ["world_reset"],
  },

  // ── 引擎诊断 ───────────────────────────────────────────────────────────
  {
    id: "physics_info",
    label: "引擎信息",
    group: "引擎诊断",
    desc: "版本、单位约定、坐标系、确定性声明。",
    kind: "action",
    fn: "physics_info",
    args: [],
    requires: ["physics_info"],
  },
  {
    id: "list_functions",
    label: "函数清单",
    group: "引擎诊断",
    desc: "全部已注册 action。界面据此判断哪些模式可用。",
    kind: "action",
    fn: "list_functions",
    args: [],
    requires: ["list_functions"],
  },
];

/**
 * 尚未实现的场景，以及它们到底缺什么。
 *
 * 现在是**空的** —— 单摆、弹性碰撞、弹簧振子在 2026-10-06 那一轮补上了
 * 约束求解、圆-圆碰撞冲量、胡克力之后都能真跑了。
 * 保留这个数组是因为它承载的约定仍然成立：
 * 依赖引擎能力的场景**不许在前端近似**，只能列在这里写明缺什么。
 */
export const PLANNED_SCENES: Array<{ label: string; missing: string }> = [];

export function modesOf(group: string): ModeSpec[] {
  return MODES.filter((m) => m.group === group);
}

export function modeById(id: string): ModeSpec | undefined {
  return MODES.find((m) => m.id === id);
}

/** 把面板上的输入按 ArgsSpec 拼成引擎参数（跳过 undefined）。 */
export function buildArgs(
  spec: ModeSpec,
  values: Record<string, number | boolean | string | undefined>,
): Record<string, unknown> {
  const out: Record<string, unknown> = {};
  for (const a of spec.args) {
    const v = values[a.key];
    if (v === undefined) continue;
    out[a.key] = v;
  }
  return out;
}
