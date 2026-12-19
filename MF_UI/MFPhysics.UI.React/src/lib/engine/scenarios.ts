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

  // 外部力程序是引擎的**全局状态**：上一个场景留下的规则会跟着跑过来。
  // 每个场景开头清一次，避免「轨道摩擦」之类的规则污染无关场景。
  const fp = engineCall("force_program_clear", {});
  if (fp.isError) return errorText(fp);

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

  /**
   * 竖直圆轨道（斜面下滑 + 圆轨道）—— 题目 (1)(2)(4)(5)。
   *
   * 抽象（为什么这样建模）：
   *   1. **斜面段只通过能量关系进入模型**：小球从高 h 静止滑下，
   *      进入圆轨道最低点的速度为
   *          光滑      v0² = 2gh
   *          斜面摩擦  v0² = 2gh(1 − μ3·cotθ)   （要求 μ3 < tanθ）
   *      斜面长度、下滑时间不在本场景里逐帧模拟 —— 抽象成"能量转换"。
   *   2. **圆轨道 = 绳约束**：锚点在圆心、长度 r、只拉不推（kind 0）。
   *      绳的拉力就是轨道内壁的法向支持力 N；当所需 N 为负时绳松弛，
   *      小球离开轨道 —— "能否走完圆轨道"由此自然判出。
   *      临界条件：最高点 N = 0 ⇔ v0² = 5gr ⇔ h = 5r/2（光滑）。
   *   3. **轨道摩擦（第 5 问）**由外部力程序施加：
   *          f = μ3·N，N/m = v²/r + g·cosφ   （φ 从最低点量起）
   *      方向与速度相反；离开轨道后（距圆心 > r）自动失效。
   *   4. 小球半径 R=0.15 m 放在最低点（圆心在 (0, R+r)）；
   *      地面 y=0，摩擦 0、恢复 0 —— 仅用于第 (2) 问落地。
   */
  loop_track(log, args) {
    const r = Math.min(Math.max(Number(args["r"] ?? 1.0), 0.2), 20);
    const h = Math.max(0, Number(args["h"] ?? 2.5 * r));
    const thetaDeg = Math.min(Math.max(Number(args["theta_deg"] ?? 30), 5), 80);
    const mu3 = Math.max(0, Math.min(0.95, Number(args["mu3"] ?? 0)));
    const trackFriction = Boolean(args["track_friction"]);
    const g = 9.81;
    const th = (thetaDeg * Math.PI) / 180;

    const err = begin(log, {
      gravity_x: 0,
      gravity_y: -g,
      ground_enabled: true,
      ground_y: 0,
      ground_friction: 0,
      ground_restitution: 0,
    });
    if (err) return err;

    // ① 斜面段 → 进入圆轨道最低点的速度
    let v2 = 2 * g * h;
    if (mu3 > 0) {
      const eff = 1 - mu3 / Math.tan(th);
      if (eff <= 0) {
        return `μ3=${mu3} ≥ tanθ=${Math.tan(th).toFixed(3)}，小球在斜面上无法下滑`;
      }
      v2 *= eff;
    }
    const v0 = Math.sqrt(v2);
    log.push(
      mu3 > 0
        ? `斜面摩擦：v0 = √(2gh(1−μ3·cotθ)) = ${v0.toFixed(3)} m/s`
        : `斜面光滑：v0 = √(2gh) = ${v0.toFixed(3)} m/s`,
    );

    // ② 小球放在圆轨道最低点
    const R = 0.15;
    const cy = R + r; // 圆心高度
    const b = engineCall("world_add_body", {
      shape: "circle",
      x: 0,
      y: R,
      radius: R,
      mass: 1,
      material: "steel",
      friction_static: 0,
      friction_kinetic: 0,
      restitution: 0,
      linear_damping: 0,
      vx: v0,
      vy: 0,
    });
    if (b.isError) return errorText(b);
    const id = Number((b.value as { id?: number } | null)?.id ?? 1);
    log.push(`小球 m=1 kg：从最低点以 v0=${v0.toFixed(3)} m/s 进入（id=${id}）`);

    // ③ 圆轨道 = 绳（只拉不推）
    const c = engineCall("world_add_constraint", {
      a: id,
      anchor_x: 0,
      anchor_y: cy,
      length: r,
      kind: 0,
    });
    if (c.isError) return errorText(c);
    log.push(
      `圆轨道：r=${r} m，圆心 (0, ${cy.toFixed(2)})，用绳约束等效内壁支持力（只拉不推）`,
    );

    // ④ 轨道摩擦（附加题）
    if (trackFriction && mu3 > 0) {
      const cyv = cy.toFixed(4);
      const Nn = `clamp((vx*vx+vy*vy)/${r} + ${g}*(${cyv}-y)/${r}, 0, 1e9)`;
      const k = `clamp((${r}+0.05-sqrt(x*x+(y-${cyv})*(y-${cyv})))/0.05, 0, 1)`;
      const sp = `(sqrt(vx*vx+vy*vy)+1e-9)`;
      const fp = engineCall("force_program_set", {
        rules: [
          {
            target: "id",
            id,
            kind: "expr",
            ex: `-${mu3}*m*${Nn}*${k}*vx/${sp}`,
            ey: `-${mu3}*m*${Nn}*${k}*vy/${sp}`,
          },
        ],
      });
      if (fp.isError) return errorText(fp);
      log.push("轨道摩擦：f = μ3·N，N/m = v²/r + g·cosφ，方向与速度相反");
    } else if (trackFriction) {
      log.push("轨道摩擦：μ3 = 0，不施加");
    }

    // ⑤ 理论对照
    const eff = mu3 > 0 ? 1 - mu3 / Math.tan(th) : 1;
    const hmin = (2.5 * r) / eff;
    log.push(`理论：走完光滑圆轨道需 v0² ≥ 5gr → h_min = ${hmin.toFixed(3)} m（含斜面摩擦折减）`);
    if (h >= hmin) {
      log.push("当前 h ≥ h_min：小球应能走完圆轨道");
    } else {
      log.push("当前 h < h_min：小球应在到达最高点前脱离轨道");
    }
    log.push(
      trackFriction && mu3 > 0
        ? "轨道有摩擦时无简单解析式 —— 以本场景的逐帧数值结果为准"
        : "临界：h = 5r/2 时最高点支持力为 0，小球在最高点脱离后做平抛",
    );
    return null;
  },

  /**
   * 木块 + 不固定长木板（题目 (3)(4)）。
   *
   * 抽象：
   *   · 木块滑上木板时的速度直接给出（v0）—— 由前面的高度/摩擦折算；
   *   · 木板在地面上：引擎规则「对静态景物（地面）用动态物体自身的摩擦系数」
   *     → 木板 μ = μ2（木板-地面）；
   *   · 木块与木板之间引擎用**几何平均**合成 → 木块 μ = μ1²/μ2，
   *     合成后 √(μ1²/μ2 · μ2) = μ1；
   *   · 摩擦生热 Q = μ1·m·g·s_rel（s_rel = 木块相对木板的滑动距离）。
   */
  board_block(log, args) {
    const m = Math.min(Math.max(Number(args["m"] ?? 1), 0.01), 1000);
    const M = Math.min(Math.max(Number(args["M"] ?? 3), 0.01), 1000);
    const mu1 = Math.min(Math.max(Number(args["mu1"] ?? 0.4), 0), 5);
    const mu2 = Math.min(Math.max(Number(args["mu2"] ?? 0.05), 0.001), 5);
    const v0 = Math.max(0, Number(args["v0"] ?? 7.0));
    const g = 9.81;

    const err = begin(log, {
      gravity_x: 0,
      gravity_y: -g,
      ground_enabled: true,
      ground_y: 0,
      ground_friction: 0,
      ground_restitution: 0,
    });
    if (err) return err;

    const bh = 0.1; // 木板半高
    const board = engineCall("world_add_body", {
      shape: "box",
      x: 0,
      y: bh,
      width: 9,
      height: 2 * bh,
      mass: M,
      friction_static: mu2,
      friction_kinetic: mu2,
      restitution: 0,
      linear_damping: 0,
    });
    if (board.isError) return errorText(board);
    log.push(`木板：M=${M} kg，长 9 m，高 0.2 m，μ(木板-地面)=${mu2}`);

    const half = 0.15;
    const block = engineCall("world_add_body", {
      shape: "box",
      x: -4.0,
      y: 2 * bh + half,
      width: 2 * half,
      height: 2 * half,
      mass: m,
      friction_static: (mu1 * mu1) / mu2,
      friction_kinetic: (mu1 * mu1) / mu2,
      restitution: 0,
      linear_damping: 0,
      vx: v0,
      vy: 0,
    });
    if (block.isError) return errorText(block);

    // 木板是否会被带动：μ1·m·g > μ2·(m+M)·g
    const drive = mu1 * m * g;
    const resist = mu2 * (m + M) * g;
    if (drive <= resist) {
      log.push(
        `μ1·m·g=${drive.toFixed(3)} ≤ μ2(M+m)g=${resist.toFixed(3)} → 木板保持静止：` +
          `Q = ½·m·v0² = ${(0.5 * m * v0 * v0).toFixed(3)} J`,
      );
    } else {
      const a1 = mu1 * g; // 木块减速度
      const a2 = (drive - resist) / M; // 木板加速度
      const t = v0 / (a1 + a2); // 到共速时间
      const V = a2 * t;
      const q = 0.5 * m * v0 * v0 * (a1 / (a1 + a2));
      log.push(
        `μ1·m·g=${drive.toFixed(3)} > μ2(M+m)g=${resist.toFixed(3)} → 木板被带动：` +
          `木块 v0=${v0} m/s，a1=${a1.toFixed(3)}，a2=${a2.toFixed(3)} m/s²`,
      );
      log.push(
        `到共速 t=${t.toFixed(3)} s，共同速度 V=${V.toFixed(3)} m/s，` +
          `理论摩擦生热 Q=μ1·m·g·s_rel=${q.toFixed(3)} J（相对滑动 s_rel=${(q / (mu1 * m * g)).toFixed(3)} m）`,
      );
    }
    log.push("注意：默认参数下木块/木板用到的摩擦是引擎的几何平均合成，见上注释");
    return null;
  },

  /**
   * 最高点断开（题目 (2)）：轨道在最高处断开，小球以水平速度 v_top 离开，
   * 之后只受重力 —— 从高度 2r 处做平抛。
   *
   * v_top 由能量守恒给出：½m·v_top² + mg·2r = mgh ⇒ v_top = √(2g(h−2r))
   * （h 为释放高度，相对圆轨道最低点）。若直接取 h = 5r/2（第 1 问临界），
   * 则 v_top = √(gr)。
   */
  loop_top_detach(log, args) {
    const r = Math.min(Math.max(Number(args["r"] ?? 1.0), 0.2), 20);
    const h = Math.max(0, Number(args["h"] ?? 2.5 * r));
    const g = 9.81;
    const R = 0.15;

    const err = begin(log, {
      gravity_x: 0,
      gravity_y: -g,
      ground_enabled: true,
      ground_y: 0,
      ground_friction: 0,
      ground_restitution: 0,
    });
    if (err) return err;

    if (h < 2 * r) {
      return `h=${h} < 2r=${2 * r}：小球到不了最高点，无法从最高处断开`;
    }
    const vTop = Math.sqrt(2 * g * (h - 2 * r));
    const cy = R + r;
    const yTop = cy + r; // 最高点（球心）

    const b = engineCall("world_add_body", {
      shape: "circle",
      x: 0,
      y: yTop,
      radius: R,
      mass: 1,
      material: "steel",
      friction_static: 0,
      friction_kinetic: 0,
      restitution: 0,
      linear_damping: 0,
      vx: vTop,
      vy: 0,
    });
    if (b.isError) return errorText(b);

    log.push(`轨道在最高点 (0, ${yTop.toFixed(2)}) 断开：小球以水平速度 v_top=${vTop.toFixed(3)} m/s 离开`);
    log.push(
      `理论：落地动能 Ek = mgh = ${(g * h).toFixed(3)} J（m=1 kg），` +
        `vx:vy = v_top : √(2g·2r) = ${vTop.toFixed(3)} : ${Math.sqrt(4 * g * r).toFixed(3)}`,
    );
    if (Math.abs(h - 2.5 * r) < 1e-9) {
      log.push("取 h=5r/2：v_top=√(gr)，落地 Ek=2.5mgr，vx:vy = 1:2");
    }
    return null;
  },

  /**
   * 综合题（按题目顺序）：斜面静止释放 → 圆形内轨（真实物体）→ 最高点断开/整圈
   * → 木块 + 长木板（第 3 问，放在右侧，与左侧演示互不干扰）。
   *
   * 与早先版本的区别：
   *   · 斜面不再是"能量折算成初速度"，而是真实三角形斜面：小球从 t=0 静止释放，
   *     由引擎逐帧积分 —— 摩擦力 μ3 也是在斜面上真实做的功（第 4 问）。
   *   · 圆轨道是**真实物体**「圆形内轨」（shape: circle_track）：球只从内侧接触，
   *     法向力只能指向圆心；支持力不足时球自然脱轨（内轨模型）。
   *   · "最高点断开"用弧段实现：轨道只保留 下半圈→右侧→最高点 这一段
   *     （arc_start_deg=-90, arc_deg=180），球到顶后水平飞出做平抛。
   *   · 木块+木板（第 3 问）：木块以 v0=√(2gh(1−μ3cotθ)) 的速度滑上木板。
   */
  problem_combo(log, args) {
    const r = Math.min(Math.max(Number(args["r"] ?? 1.0), 0.2), 20);
    const h = Math.max(0, Number(args["h"] ?? 2.5 * r));
    const thetaDeg = Math.min(Math.max(Number(args["theta_deg"] ?? 30), 5), 80);
    const mu3 = Math.max(0, Math.min(0.95, Number(args["mu3"] ?? 0)));
    const trackFriction = Boolean(args["track_friction"]);
    const breakTop = Boolean(args["break_top"]);
    const M = Math.min(Math.max(Number(args["M"] ?? 3), 0.01), 1000);
    const mu1 = Math.min(Math.max(Number(args["mu1"] ?? 0.4), 0), 5);
    const mu2 = Math.min(Math.max(Number(args["mu2"] ?? 0.05), 0.001), 5);
    const g = 9.81;
    const th = (thetaDeg * Math.PI) / 180;
    const m = 1;
    const R = 0.05;              // 小球半径（很小，近似质点）
    const yb = R + 0.05;         // 圆轨道最低点处球心高度（离地 5 cm，避免与地面接触）

    const err = begin(log, {
      gravity_x: 0,
      gravity_y: -g,
      ground_enabled: true,
      ground_y: 0,
      ground_friction: 0,
      ground_restitution: 0,
    });
    if (err) return err;

    const cy = yb + r;                                                  // 圆心高度（球心轨迹半径 = r）
    const pEntry = { x: r * Math.sin(th), y: yb + r * (1 - Math.cos(th)) }; // 切向进入点（球心）
    if (h <= r * (1 - Math.cos(th)) + 1e-9) {
      return `h=${h} 太小：斜面与圆轨道的切点已高于释放点（需 h > r(1−cosθ)=${(r * (1 - Math.cos(th))).toFixed(3)}）`;
    }

    // ── 斜面（真实三角形，旋转 2θ 使斜面向下指向圆轨道）──────────────────
    const sAlong = (h - r * (1 - Math.cos(th))) / Math.sin(th);   // 释放点沿斜面到切点的距离
    const fQ = { x: pEntry.x + sAlong * Math.cos(th), y: yb + h }; // 释放时球心
    const F = { x: pEntry.x + R * Math.sin(th), y: pEntry.y - R * Math.cos(th) };
    const xg = F.x - F.y / Math.tan(th);        // 斜面与地面交点（低端）
    const need = fQ.x + R * Math.sin(th) - xg;  // 斜面需要的水平跨度
    const w = Math.max(6, need + 1.5);
    const hT = w * Math.tan(th);
    const tri = engineCall("world_add_body", {
      shape: "triangle",
      x: xg + w / 2,
      y: hT / 2,
      width: w,
      height: hT,
      angle: 2 * th,
      static: true,
      material: "stone",
    });
    if (tri.isError) return errorText(tri);
    log.push(`斜面：倾角 θ=${thetaDeg}°，三角形（宽 ${w.toFixed(1)} m）；小球在斜面上高 h=${h} m 处静止释放`);

    // ── 圆轨道（真实物体「圆形内轨」）──────────────────────────────────
    const trackArgs: Record<string, unknown> = {
      shape: "circle_track",
      x: 0,
      y: cy,
      radius: r + R,             // 球心轨迹半径 = (r+R) − R = r
      material: "stone",
      friction_static: trackFriction ? mu3 : 0,
      friction_kinetic: trackFriction ? mu3 : 0,
      restitution: 0,
    };
    if (breakTop) {
      // 球从切点（角度 θ−90°）出发，在镜像斜面的布局里沿**顺时针**（角度减小）经最低点、左侧到最高点。
      // 弧段按"从 arc_start 起角度递增"约定：起点 = (θ−90) − (180+θ) = −270°，扫过 180+θ。
      trackArgs.arc_start_deg = -270;
      trackArgs.arc_deg = 180 + thetaDeg;
    }
    const tr = engineCall("world_add_body", trackArgs);
    if (tr.isError) return errorText(tr);
    log.push(
      breakTop
        ? `圆形内轨：r=${r} m，圆心 (0, ${cy.toFixed(2)})，弧段 下半圈→最高点（最高处断开）`
        : `圆形内轨：r=${r} m，圆心 (0, ${cy.toFixed(2)})，整圈`,
    );

    // ── 小球：静止释放 ───────────────────────────────────────────────────
    const ball = engineCall("world_add_body", {
      shape: "circle",
      x: fQ.x,
      y: fQ.y,
      radius: R,
      mass: m,
      material: "steel",
      friction_static: mu3,
      friction_kinetic: mu3,
      restitution: 0,
      linear_damping: 0,
      vx: 0,
      vy: 0,
    });
    if (ball.isError) return errorText(ball);
    log.push(`小球 m=${m} kg：从斜面上静止释放${mu3 > 0 ? `（斜面摩擦 μ3=${mu3}）` : "（斜面光滑）"}`);

    // ── 第 3 问：木块 + 长木板（放右侧，与左侧演示不干扰）──────────────────
    const v0sq = 2 * g * h * (mu3 > 0 ? 1 - mu3 / Math.tan(th) : 1);
    const v0 = Math.sqrt(Math.max(0, v0sq));
    const bxC = 13.0;
    const bh = 0.1;
    const board = engineCall("world_add_body", {
      shape: "box",
      x: bxC,
      y: bh,
      width: 9,
      height: 2 * bh,
      mass: M,
      friction_static: mu2,
      friction_kinetic: mu2,
      restitution: 0,
      linear_damping: 0,
    });
    if (board.isError) return errorText(board);
    const half = 0.15;
    const block = engineCall("world_add_body", {
      shape: "box",
      x: bxC - 4.0,
      y: 2 * bh + half,
      width: 2 * half,
      height: 2 * half,
      mass: m,
      friction_static: (mu1 * mu1) / mu2,
      friction_kinetic: (mu1 * mu1) / mu2,
      restitution: 0,
      linear_damping: 0,
      vx: v0,
      vy: 0,
    });
    if (block.isError) return errorText(block);
    const drive = mu1 * m * g;
    const resist = mu2 * (m + M) * g;
    if (drive <= resist) {
      log.push(`[第3问] 木板不动：Q=½mv0²=${(0.5 * m * v0 * v0).toFixed(3)} J（v0=${v0.toFixed(3)}）`);
    } else {
      const a1 = mu1 * g;
      const a2 = (drive - resist) / M;
      const t = v0 / (a1 + a2);
      const q = 0.5 * m * v0 * v0 * (a1 / (a1 + a2));
      log.push(
        `[第3问] 木块以 v0=${v0.toFixed(3)} m/s 滑上木板：a1=${a1.toFixed(3)}，a2=${a2.toFixed(3)}，` +
          `共速 t=${t.toFixed(3)} s，理论 Q=μ1mg·s_rel=${q.toFixed(3)} J`,
      );
    }

    // ── 理论对照 ─────────────────────────────────────────────────────────
    const eff = mu3 > 0 ? 1 - mu3 / Math.tan(th) : 1;
    const hmin = (2.5 * r) / eff;
    log.push(`理论：光滑圆轨道临界 h_min = 5r/2 = ${(2.5 * r).toFixed(3)} m；含斜面摩擦 h_min = ${hmin.toFixed(3)} m`);
    log.push(
      h >= hmin
        ? "当前 h ≥ h_min：小球应能走完圆轨道（→ 最高点）"
        : "当前 h < h_min：小球应在到达最高点前脱离轨道（内轨支持力不足）",
    );
    if (breakTop) {
      log.push("最高处断开：小球到顶后以水平速度 v_top=√(2g(h−2r)) 飞出做平抛（落地 Ek=mgh）");
    }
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
