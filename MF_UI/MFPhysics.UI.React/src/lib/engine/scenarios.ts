/**
 * scenarios.ts — 预置场景 = **纯初始条件**。
 *
 * 这里只做三件事：配世界、清空、摆刚体与元件。
 * **没有任何物理计算** —— 重力怎么积、弹簧怎么拉、绳怎么约束，
 * 全在 C++ 引擎里。这一层的唯一职责是"摆好开局"。
 *
 * 每个场景自带世界配置（重力/地面/摩擦），因为不同演示需要的条件不同：
 * 碰撞演示要无重力无地面（否则球先落地就被摩擦拖慢），
 * 弹簧与单摆要重力（否则不摆）。
 */

import { engineCall, errorText } from "../bridge";

export type ScenarioResult = {
  ok: boolean;
  /** 逐条执行记录，便于数据面板显示"到底哪一步失败了"。 */
  log: string[];
  error?: string;
};

type WorldConfig = {
  gravity_x?: number;
  gravity_y?: number;
  ground_enabled?: boolean;
  ground_y?: number;
  ceiling_enabled?: boolean;
  ceiling_y?: number;
  ground_friction?: number;
  ground_restitution?: number;
};

const WITH_GROUND: WorldConfig = {
  gravity_x: 0,
  gravity_y: -9.81,
  ground_enabled: true,
  ground_y: 0,
  ground_friction: 0.45,
  ground_restitution: 0.45,
};

/** 无重力、无地面的"理想"环境：只用来看相互作用本身。 */
const IDEAL: WorldConfig = {
  gravity_x: 0,
  gravity_y: 0,
  ground_enabled: false,
};

/** 有重力但没有地面：摆与弹簧会荡到很低，不该被地面拦住。 */
const FREE_FALL_WITHOUT_GROUND: WorldConfig = {
  gravity_x: 0,
  gravity_y: -9.81,
  ground_enabled: false,
};

function begin(log: string[], cfg: WorldConfig): string | null {
  // 天花板默认**关**。
  // world_create 的布尔参数是"不传就保持原值"，不显式关掉的话，
  // 从一个开了天花板的场景切到另一个场景，上一场景的天花板会被带过来 ——
  // 实测「杆摆」继承了「天花板弹跳」的 ceiling=true。
  const r = engineCall("world_create", { ceiling_enabled: false, ...cfg });
  if (r.isError) return errorText(r);
  log.push(
    `配置世界：重力 ${(cfg.gravity_y ?? 0).toFixed(2)} m/s²，` +
      `地面${cfg.ground_enabled ? ` y=${cfg.ground_y ?? 0}` : "关闭"}`,
  );

  const reset = engineCall("world_reset", {});
  if (reset.isError) return errorText(reset);
  log.push("清空世界");
  return null;
}

function add(log: string[], body: Record<string, unknown>, note: string): string | null {
  const r = engineCall("world_add_body", body);
  if (r.isError) return errorText(r);
  const v = r.value as { id?: number } | null;
  log.push(`${note}（id=${v?.id ?? "?"}）`);
  return null;
}

const SCENARIOS: Record<
  string,
  (log: string[], args: Record<string, number | boolean | string>) => string | null
> = {
  free_fall(log) {
    const err = begin(log, WITH_GROUND);
    if (err) return err;
    // y=7 而不是 8：放置区没有顶边，但贴近视口上缘不好观察
    return add(
      log,
      { shape: "circle", x: 0, y: 7, radius: 0.4, mass: 2, material: "rubber" },
      "放置橡胶球，y=7 m，无初速",
    );
  },

  projectile(log) {
    const err = begin(log, WITH_GROUND);
    if (err) return err;
    return add(
      log,
      {
        shape: "circle",
        x: -8,
        y: 1,
        radius: 0.3,
        mass: 1.5,
        vx: 9,
        vy: 7,
        material: "wood",
      },
      "斜抛：v0=(9, 7) m/s，起点 (-8, 1)",
    );
  },

  bounce_stack(log) {
    const err = begin(log, WITH_GROUND);
    if (err) return err;
    const rows: Array<[Record<string, unknown>, string]> = [
      [
        { shape: "circle", x: -3, y: 6, radius: 0.5, mass: 3, material: "rubber" },
        "橡胶球（恢复系数高）",
      ],
      [
        { shape: "circle", x: 0, y: 6, radius: 0.5, mass: 3, material: "steel" },
        "钢球",
      ],
      [
        { shape: "circle", x: 3, y: 6, radius: 0.5, mass: 3, material: "foam" },
        "海绵球（几乎不弹）",
      ],
    ];
    for (const [body, note] of rows) {
      const e = add(log, body, note);
      if (e) return e;
    }
    return null;
  },

  /**
   * 弹性碰撞：等质量正碰，e = 1。
   *
   * 必须**无重力、无地面、无阻尼**：只要有一条，速度就不是"纯粹由碰撞决定"的，
   * 演示也就对不上课本的 v1' = -v、v2' = +v。
   * 两个球动量相反、总动量为 0，碰后速度互换。
   */
  elastic_collision(log) {
    const err = begin(log, IDEAL);
    if (err) return err;

    const base = {
      shape: "circle",
      y: 4,
      radius: 0.45,
      mass: 1,
      material: "steel",
      restitution: 1.0,
      linear_damping: 0.0,
    };

    let e = add(
      log,
      { ...base, x: -4, vx: 3 },
      "左球：v=+3 m/s，e=1，无阻尼",
    );
    if (e) return e;
    e = add(log, { ...base, x: 4, vx: -3 }, "右球：v=-3 m/s，e=1，无阻尼");
    if (e) return e;

    log.push("预期：碰撞后两球速度互换（等质量 + 完全弹性）");
    return null;
  },

  /**
   * 弹簧振子：球挂在锚点下方，胡克力 F = -k·Δx。
   *
   * 用**有重力、无地面**：球在重力与弹簧力的平衡点附近振动，
   * 受力分析里能同时看到 G 与 F_s，正是课堂上要讲的那张图。
   * 加一点阻尼让振幅逐渐衰减，否则它会永远摆下去。
   */
  spring_oscillator(log) {
    const err = begin(log, FREE_FALL_WITHOUT_GROUND);
    if (err) return err;

    let e = add(
      log,
      { shape: "circle", x: 0, y: 4, radius: 0.3, mass: 1, material: "wood" },
      "摆球：质量 1 kg，起点 (0, 4)",
    );
    if (e) return e;

    const s = engineCall("world_add_spring", {
      a: 1,
      anchor_x: 0,
      anchor_y: 7,
      k: 30,
      rest: 2,
      damping: 0.4,
    });
    if (s.isError) return errorText(s);
    log.push("接弹簧：k=30 N/m，自然长度 2 m，锚点 (0,7) → 初始拉伸 1 m");
    log.push("平衡位置在 L≈2.33 m（mg = k·Δx）");
    return null;
  },

  /**
   * 斜面：直角三角形 + 方块，倾角可调。
   *
   * 三角形是**静态**的。改倾角就整个重建场景 —— 因为 N 与 f 的方向由
   * 接触面决定，接触面一变，受力分量必然跟着变。重建而不是"改角度"，
   * 是为了避免三角形转动时把方块挤进/挤出，那会制造一次假的碰撞冲量。
   */
  incline(log, args) {
    const angleDeg = Math.min(Math.max(Number(args["angle_deg"] ?? 30), 5), 75);
    const muS = Math.max(0, Number(args["mu_s"] ?? 0.6));
    const muK = Math.max(0, Number(args["mu_k"] ?? 0.45));
    const th = (angleDeg * Math.PI) / 180;

    const err = begin(log, WITH_GROUND);
    if (err) return err;

    // 底宽 6，高 = 6·tanθ；三角形参考点在中心，底边贴地 → 中心 y = h/2
    const width = 6;
    const height = width * Math.tan(th);
    let e = add(
      log,
      {
        shape: "triangle",
        x: 0,
        y: height / 2,
        width,
        height,
        static: true,
        material: "stone",
      },
      `静态三角形斜面：底宽 ${width} m、高 ${height.toFixed(2)} m（倾角 ${angleDeg.toFixed(1)}°）`,
    );
    if (e) return e;

    // 斜边从 (w/2, 0) 升到 (−w/2, h)，外法线 = (sinθ, cosθ)
    const nx = Math.sin(th);
    const ny = Math.cos(th);
    const bh = 0.3; // 方块半高

    e = add(
      log,
      {
        shape: "box",
        x: nx * bh,
        y: height / 2 + ny * bh,
        width: 1.0,
        height: 0.6,
        angle: -th, // 底面与斜边平行
        mass: 1,
        material: "wood",
        friction_static: muS,
        friction_kinetic: muK,
        restitution: 0,
        linear_damping: 0,
      },
      `方块 1.0×0.6 m，μs=${muS}，μk=${muK}`,
    );
    if (e) return e;

    const tanT = Math.tan(th);
    const critical = (Math.atan(muS) * 180) / Math.PI;
    log.push(
      `临界角 atan(μs) = ${critical.toFixed(1)}°，当前 ${angleDeg.toFixed(1)}° → ` +
        (tanT <= muS
          ? "静摩擦足够，方块站住（静摩擦平衡重力分力）"
          : "重力分力超过最大静摩擦，方块会滑下"),
    );
    const aSlip = 9.81 * (Math.sin(th) - muK * Math.cos(th));
    log.push(`若滑动：a = g(sinθ − μk·cosθ) = ${aSlip.toFixed(3)} m/s²`);
    return null;
  },

  /**
   * 天花板：球在地面与天花板之间来回弹。
   *
   * 两个边界都要开 —— 只开天花板时球会一路掉下去，
   * 看不出"被顶住"的效果。
   */
  ceiling_bounce(log) {
    const err = begin(log, {
      gravity_x: 0,
      gravity_y: -9.81,
      ground_enabled: true,
      ground_y: 0,
      ceiling_enabled: true,
      ceiling_y: 6,
    });
    if (err) return err;

    return add(
      log,
      {
        shape: "circle",
        x: 0,
        y: 2,
        radius: 0.35,
        mass: 1,
        vy: 9,
        material: "rubber",
        restitution: 0.92,
      },
      "橡胶球从 y=2 以 9 m/s 上抛；天花板 y=6、地面 y=0",
    );
  },

  /**
   * 弹簧吊挂：上端接**天花板**，下端挂球。
   *
   * 与「弹簧振子」的区别：振子接固定锚点，这里的锚点就在天花板上，
   * 一眼看出"吊在天花板下面"。
   */
  spring_ceiling(log) {
    const err = begin(log, {
      gravity_x: 0,
      gravity_y: -9.81,
      ground_enabled: true,
      ground_y: 0,
      ceiling_enabled: true,
      ceiling_y: 7,
    });
    if (err) return err;

    let e = add(
      log,
      { shape: "circle", x: 0, y: 4, radius: 0.3, mass: 1, material: "wood" },
      "摆球：质量 1 kg，起点 (0, 4)",
    );
    if (e) return e;

    const s = engineCall("world_add_spring", {
      a: 1,
      anchor_x: 0,
      anchor_y: 7,
      k: 30,
      rest: 2.2,
      damping: 0.3,
    });
    if (s.isError) return errorText(s);
    log.push("弹簧上端固定在天花板 (0,7)，k=30 N/m，自然长度 2.2 m");
    log.push("平衡位置：mg = k·Δx → Δx ≈ 0.33 m");
    return null;
  },

  /**
   * 阿特伍德机（滑轮）：两质量挂在同一根绳的两端，绕过固定滑轮。
   *
   * 滑轮最经典的教学演示：重的一侧下落、轻的一侧上升。
   */
  atwood(log) {
    const err = begin(log, {
      gravity_x: 0,
      gravity_y: -9.81,
      ground_enabled: false,
    });
    if (err) return err;

    let e = add(
      log,
      { shape: "circle", x: -1.6, y: 3, radius: 0.28, mass: 2, material: "steel" },
      "重物 A：2 kg，左侧",
    );
    if (e) return e;
    e = add(
      log,
      { shape: "circle", x: 1.6, y: 3, radius: 0.28, mass: 1, material: "steel" },
      "重物 B：1 kg，右侧",
    );
    if (e) return e;

    const p = engineCall("world_add_pulley", {
      a: 1,
      b: 2,
      center_x: 0,
      center_y: 7,
      radius: 0.22,
    });
    if (p.isError) return errorText(p);

    log.push("绳绕过滑轮 (0,7)，两段绳长之和守恒");
    log.push("理论加速度 a = (2−1)·g/(2+1) = 3.27 m/s²（A 下落、B 上升）");
    return null;
  },

  /**
   * 杆摆：用**刚性杆**（kind=1）代替绳，画粗实线。
   *
   * 杆与绳现在有真实的物理差别：
   *   绳只能受拉 —— 松弛（两端比绳长短）时不施加任何约束；
   *   杆是双边约束 —— 能拉也能顶。
   * 摆动过程中绳始终绷直，所以这个演示画面上仍与单摆相近，
   * 差别体现在"两端被压缩"的场合（例如把杆竖直压在物体上）。
   */
  rod_pendulum(log) {
    const err = begin(log, FREE_FALL_WITHOUT_GROUND);
    if (err) return err;

    let e = add(
      log,
      { shape: "circle", x: 2.5, y: 7, radius: 0.25, mass: 2, material: "steel" },
      "摆球：2 kg，从 (2.5, 7) 水平释放",
    );
    if (e) return e;

    const c = engineCall("world_add_constraint", {
      a: 1,
      anchor_x: 0,
      anchor_y: 7,
      length: 2.5,
      kind: 1,
    });
    if (c.isError) return errorText(c);
    log.push("刚性杆：长度 2.5 m，锚点 (0,7)，画粗实线");
    log.push("杆是双边约束：能拉住也能顶开；绳只能受拉，松弛时不施加约束");
    return null;
  },

  /**
   * 铰链：方块被钉在**自身中心**，再用球撞它的一端。
   *
   * 约束只锁位置、不锁转动，所以偏心撞击会让方块绕铰链转起来 ——
   * 这正是"铰链"与"固定不动"的区别：能转，不能平移。
   */
  hinge_spin(log) {
    const err = begin(log, {
      gravity_x: 0,
      gravity_y: 0,
      ground_enabled: false,
    });
    if (err) return err;

    let e = add(
      log,
      {
        shape: "box",
        x: 0,
        y: 4,
        width: 3,
        height: 0.4,
        mass: 2,
        material: "wood",
        restitution: 0,
      },
      "长杆状方块 3×0.4，中心在 (0,4)",
    );
    if (e) return e;

    const c = engineCall("world_add_constraint", {
      a: 1,
      anchor_x: 0,
      anchor_y: 4,
      length: 0.001,
      kind: 2,
    });
    if (c.isError) return errorText(c);
    log.push("铰链：长度 0.001 m，把方块中心钉在 (0,4)");

    e = add(
      log,
      {
        shape: "circle",
        x: -4,
        y: 4.6,
        radius: 0.25,
        mass: 2,
        vx: 8,
        material: "steel",
        restitution: 0.2,
      },
      "小球从左侧以 8 m/s 撞向方块一端（制造偏心撞击）",
    );
    if (e) return e;

    log.push("预期：方块绕铰链转动（约束只锁位置，不锁转动）");
    return null;
  },

  /**
   * 单摆：绳长 4 m，从水平位置释放。
   *
   * 必须是**距离约束**而不是硬弹簧：弹簧会伸缩，那叫弹簧摆，周期是错的。
   * 无地面，否则摆球撞地。
   */
  pendulum(log) {
    const err = begin(log, FREE_FALL_WITHOUT_GROUND);
    if (err) return err;

    let e = add(
      log,
      { shape: "circle", x: 4, y: 7, radius: 0.25, mass: 1, material: "steel" },
      "摆球：起点 (4, 7)，水平释放",
    );
    if (e) return e;

    const c = engineCall("world_add_constraint", {
      a: 1,
      anchor_x: 0,
      anchor_y: 7,
      length: 4,
    });
    if (c.isError) return errorText(c);
    log.push("接绳：长度 4 m，锚点 (0,7)（距离约束，不可伸长）");
    log.push("理论周期 T = 2π√(L/g) ≈ 4.01 s（小角度）");
    return null;
  },
};

export function hasScenario(id: string): boolean {
  return Object.prototype.hasOwnProperty.call(SCENARIOS, id);
}

export function runScenario(
  id: string,
  args: Record<string, number | boolean | string> = {},
): ScenarioResult {
  const fn = SCENARIOS[id];
  if (!fn) {
    return { ok: false, log: [], error: `未知场景：${id}` };
  }
  const log: string[] = [];
  try {
    const error = fn(log, args);
    return error ? { ok: false, log, error } : { ok: true, log };
  } catch (e) {
    return { ok: false, log, error: String(e) };
  }
}

/**
 * 启动示例场景：只在世界为空时用，避免覆盖用户已经摆好的东西。
 * 返回错误文案；没有问题返回 null。
 */
export function seedIfEmpty(): string | null {
  const st = engineCall("world_state", {});
  if (st.isError) return errorText(st);
  const v = st.value as { bodyCount?: number } | null;
  if ((v?.bodyCount ?? 0) > 0) return null;

  const r = runScenario("free_fall");
  return r.ok ? null : (r.error ?? "示例场景加载失败");
}
