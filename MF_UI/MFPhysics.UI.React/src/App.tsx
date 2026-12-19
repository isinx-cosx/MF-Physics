/**
 * App.tsx — 应用外壳。
 *
 * 布局（按需求）：
 *   左：模式树 │ 中：放置区 + 地面 + 时间轴 │ 右1：属性 + 受力分析 │ 右2：数据与调试
 *
 * 三条贯穿全局的规则：
 *   1. 侧栏哪些模式能点，由**引擎真实注册的 action 集合**决定，不由界面自己猜。
 *   2. 帧循环只决定"何时发 world_step"，物理步长由用户选的 dt 决定。
 *   3. 物理量不在前端缓存：每次 world_state 拿全量快照直接覆盖。
 */

import { useCallback, useEffect, useMemo, useRef, useState } from "react";
import Viewport2D from "./components/Viewport2D";
import type { SceneElements } from "./components/Viewport2D";
import Timeline from "./components/Timeline";
import PropertyPanel from "./components/PropertyPanel";
import ForcePanel from "./components/ForcePanel";
import DataPanel from "./components/DataPanel";
import StatusBar from "./components/StatusBar";
import AddObjectPanel, {
  DEFAULT_SPEC,
  defaultPlacement,
  specToArgs,
} from "./components/AddObjectPanel";
import type { BodySpec } from "./components/AddObjectPanel";
import ElementPanel from "./components/ElementPanel";
import type { ElementKind } from "./components/ElementPanel";
import {
  DISCIPLINES,
  MODE_GROUPS,
  MODES,
  PLANNED_SCENES,
  buildArgs,
  modeById,
  modesOf,
} from "./lib/engine/engineMap";
import type { ModeSpec } from "./lib/engine/engineMap";
import { missingFunctions, modeReady, probeEngine } from "./lib/engine/selfCheck";
import type { EngineStatus } from "./lib/engine/selfCheck";
import { asStepReport, asWorldSnapshot } from "./lib/engine/types";
import type {
  BodySnapshot,
  Envelope,
  GroundInfo,
  StepReport,
} from "./lib/engine/types";
import { runScenario, seedIfEmpty } from "./lib/engine/scenarios";
import { engineCall, errorText, saveText } from "./lib/bridge";
import { PAGE_BY_MODE, DEFAULT_WORK_MODE } from "./pages/pages";

const DEFAULT_GROUND: GroundInfo = { enabled: true, y: 0 };

/**
 * 把一帧里某个刚体的运动量与受力分量拼成一行 CSV。
 *
 * 放成模块级函数而不是组件内联：它在**帧循环**里每帧调用，
 * 内联会随组件重建而重建，白白增加闭包分配。
 */
function csvRow(step: number, time: number, b: BodySnapshot): string {
  const fs = b.forces ?? [];
  const n = fs.find((f) => f.name === "normal");
  const fr = fs.find((f) => f.name === "friction");
  const num = (v: number | undefined) =>
    Number.isFinite(v) ? (v as number).toFixed(4) : "0";

  return [
    step,
    time.toFixed(4),
    b.id,
    b.shape ?? "",
    num(b.x),
    num(b.y),
    num(b.vx),
    num(b.vy),
    num(b.angle),
    num(b.angularVelocity),
    num(n?.magnitude),
    num(n?.fx),
    num(n?.fy),
    num(fr?.magnitude),
    num(fr?.fx),
    num(fr?.fy),
  ].join(",");
}

export default function App() {
  const [status, setStatus] = useState<EngineStatus>(() => probeEngine());
  const [selectedModeId, setSelectedModeId] = useState<string>(DEFAULT_WORK_MODE);
  /** 当前学科下的子功能（维度）。目前只有「平面运动」一项。 */
  const [dimensionId, setDimensionId] = useState<string>("planar");
  /** 当前选中的学科块。以后加流体力学/电磁学等，在这里多几个 id。 */
  const [disciplineId, setDisciplineId] = useState<string>("classical");
  const [argValues, setArgValues] = useState<
    Record<string, number | boolean | string>
  >({});

  const [bodies, setBodies] = useState<BodySnapshot[]>([]);
  /** 天花板 / 弹簧 / 约束 / 滑轮：非刚体元件，单独存一份给画布。 */
  const [elements, setElements] = useState<SceneElements>({
    springs: [],
    constraints: [],
    pulleys: [],
  });
  const [ground, setGround] = useState<GroundInfo>(DEFAULT_GROUND);
  const [report, setReport] = useState<StepReport | null>(null);
  const [selectedId, setSelectedId] = useState<number | null>(null);

  const [playing, setPlaying] = useState(false);
  const [dt, setDt] = useState(0.016);
  const [substeps, setSubsteps] = useState(4);
  const [speed, setSpeed] = useState(1);
  const [showVelocity, setShowVelocity] = useState(true);
  const [showForces, setShowForces] = useState(true);

  const [log, setLog] = useState<string[]>([]);
  const [output, setOutput] = useState<{ fn: string; env: Envelope } | null>(null);
  const [lastError, setLastError] = useState<string | null>(null);

  /** 「添加物体」面板的当前规格 —— 双击视口也按它投放。 */
  const [addSpec, setAddSpec] = useState<BodySpec>(DEFAULT_SPEC);

  const mode: ModeSpec = useMemo(
    () => modeById(selectedModeId) ?? MODES[0],
    [selectedModeId],
  );

  const stepReady = status.reachable && status.functions.has("world_step");
  const stateReady = status.reachable && status.functions.has("world_state");
  const addReady = status.reachable && status.functions.has("world_add_body");
  const editReady = status.reachable && status.functions.has("world_set_body");

  // ── 从引擎拉一次全量快照 ───────────────────────────────────────────────
  const refresh = useCallback((): void => {
    if (!stateReady) return;
    const env = engineCall("world_state", {});
    if (env.isError) {
      setLastError(errorText(env));
      return;
    }
    const snap = asWorldSnapshot(env.value);
    setBodies(snap.bodies);
    setElements({
      springs: snap.springs ?? [],
      constraints: snap.constraints ?? [],
      pulleys: snap.pulleys ?? [],
      ceiling: snap.ceiling,
    });
    if (snap.ground) setGround(snap.ground);
    setReport((prev) => ({
      ...prev,
      step: snap.step,
      time: snap.time,
      bodyCount: snap.bodyCount ?? snap.bodies.length,
    }));
  }, [stateReady]);

  // ── 启动：自检 + 空世界时载入示例 ──────────────────────────────────────
  const bootedRef = useRef(false);
  useEffect(() => {
    if (bootedRef.current) return;
    bootedRef.current = true;

    const st = probeEngine();
    setStatus(st);

    // 世界为空时摆一个示例，否则用户打开就看到一片空白，
    // 而"点物体看受力"根本无从触发。
    if (st.reachable && st.functions.has("world_add_body")) {
      const seedErr = seedIfEmpty();
      if (seedErr) setLastError(seedErr);
      else setLog(["启动：载入示例场景（自由落体）"]);
    }
  }, []);

  // 自检完成后再拉一次状态（seed 与 state 都是用同一引擎，顺序有依赖）
  useEffect(() => {
    if (status.reachable) refresh();
  }, [status.reachable, refresh]);

  // ── 切换模式时重置参数默认值 ───────────────────────────────────────────
  useEffect(() => {
    const init: Record<string, number | boolean | string> = {};
    for (const a of mode.args) {
      if (a.def !== undefined) init[a.key] = a.def;
    }
    setArgValues(init);
  }, [mode.id]);

  const missing = useMemo(() => missingFunctions(status), [status]);

  // ── 执行当前模式 ───────────────────────────────────────────────────────
  const runSelected = useCallback(() => {
    if (mode.kind === "scenario" && mode.scenario) {
      const r = runScenario(mode.scenario, argValues);
      setLog(r.log);
      if (!r.ok) setLastError(r.error ?? "场景加载失败");
      else setLastError(null);
      setSelectedId(null);
      setReport(null);
      refresh();
      return;
    }

    if (!mode.fn) return;
    const env = engineCall(mode.fn, buildArgs(mode, argValues));
    setLastError(env.isError ? errorText(env) : null);

    // world_state / world_step 每帧都在发，把它们的原文塞进面板既刷屏又没用；
    // 只保留低频的、能看出契约形状的那些。
    if (mode.fn !== "world_state" && mode.fn !== "world_step") {
      setOutput({ fn: mode.fn, env });
    }
    if (mode.fn === "world_step") setReport(asStepReport(env.value));
    refresh();
  }, [mode, argValues, refresh]);

  // ── 单步推进 ───────────────────────────────────────────────────────────
  const stepOnce = useCallback(() => {
    if (!stepReady) return;
    const env = engineCall("world_step", { dt, substeps });
    if (env.isError) {
      setLastError(errorText(env));
      return;
    }
    setReport(asStepReport(env.value));
    refresh();
  }, [stepReady, dt, substeps, refresh]);

  // ── 重置世界 ───────────────────────────────────────────────────────────
  const resetWorld = useCallback(() => {
    setPlaying(false);
    if (status.reachable && status.functions.has("world_reset")) {
      const env = engineCall("world_reset", {});
      if (env.isError) setLastError(errorText(env));
    }
    setBodies([]);
    setSelectedId(null);
    setReport(null);
    setLog(["已重置世界"]);
  }, [status]);

  // ── 在放置区内投放一个物体 ─────────────────────────────────────────────
  //
  // 放置区 = 地面以上的整片区域。y 仍要夹一次：双击落点离地面线很近时，
  // 物体会**生成时已经嵌进地面**，引擎下一帧把它弹起来，看起来像凭空跳了一下。
  // 夹到"底面刚好在地面上"的高度即可。斜块不夹 —— 它靠倾角摆在场景里，
  // 强行抬到贴地反而会破坏用户想要的摆位。
  const placeBody = useCallback(
    (x: number, y: number) => {
      if (!addReady) {
        setLastError("引擎尚未提供 world_add_body，无法投放物体。");
        return;
      }

      let safeY = y;
      if (addSpec.shape === "circle") {
        safeY = Math.max(y, ground.y + addSpec.radius + 1e-3);
      } else if (addSpec.shape === "box") {
        safeY = Math.max(y, ground.y + addSpec.height / 2 + 1e-3);
      }

      const env = engineCall("world_add_body", specToArgs(addSpec, x, safeY));
      if (env.isError) {
        setLastError(errorText(env));
        return;
      }
      const shapeName =
        addSpec.shape === "circle" ? "球体" : addSpec.shape === "box" ? "方块" : addSpec.shape === "circle_track" ? "圆形内轨" : "三角形";
      setLog((prev) => [
        ...prev,
        `添加${shapeName}（${x.toFixed(2)}, ${safeY.toFixed(2)}）μk=${addSpec.muK}`,
      ]);
      setLastError(null);
      refresh();
    },
    [addReady, addSpec, ground.y, refresh],
  );

  /** 面板上的「添加」按钮：按几何算出合适的默认落点。 */
  const addAtDefault = useCallback(() => {
    const p = defaultPlacement(addSpec, ground);
    placeBody(p.x, p.y);
  }, [addSpec, ground, placeBody]);

  // ── 拖拽物体 ───────────────────────────────────────────────────────────
  // 走 world_set_body（直接改位置），不是用弹簧/力去拉：
  // 拖拽是**编辑**操作，用物理去拉会让物体像果冻一样弹簧式跟随，
  // 而且松手后还带着速度飞出去。world_set_body 同时把速度清零。
  const dragBody = useCallback(
    (id: number, x: number, y: number) => {
      const env = engineCall("world_set_body", { id, x, y });
      if (env.isError) {
        setLastError(errorText(env));
        return;
      }
      refresh();
    },
    [refresh],
  );

  // 拖拽期间把物体设成**静态**：不积分、不受重力、不被挤压，受力面板随之清空。
  // 松手时恢复它原本的动静状态。
  //
  // 记下原来的 kind 是必须的 —— 用户可能拖的就是一个本来就"固定"的物体，
  // 松手时不能把它变成动态（那会凭空解除用户设的固定）。
  const dragWasStatic = useRef(false);

  const dragStart = useCallback(
    (id: number) => {
      const b = bodies.find((x) => x.id === id);
      dragWasStatic.current = b?.kind === "static";
      const env = engineCall("world_set_body", { id, static: true });
      if (env.isError) setLastError(errorText(env));
      refresh();
    },
    [bodies, refresh],
  );

  const dragEnd = useCallback(
    (id: number) => {
      const env = engineCall("world_set_body", {
        id,
        static: dragWasStatic.current,
        vx: 0,
        vy: 0,
      });
      if (env.isError) setLastError(errorText(env));
      refresh();
    },
    [refresh],
  );

  // ── 改属性 / 删除 ──────────────────────────────────────────────────────
  //
  // 改完一律重新读世界状态：引擎才是真值，前端不回显自己构造的值。
  const patchBody = useCallback(
    (patch: Record<string, number | boolean>) => {
      if (selectedId === null) return;
      const env = engineCall("world_set_body", { id: selectedId, ...patch });
      if (env.isError) {
        setLastError(errorText(env));
        return;
      }
      setLastError(null);
      setLog((prev) => [...prev, `修改 #${selectedId}：${Object.keys(patch).join(", ")}`]);
      refresh();
    },
    [selectedId, refresh],
  );

  // ── 添加元件（弹簧 / 绳 / 杆 / 铰链 / 滑轮）─────────────────────────────
  //
  // 统一规则：挂在**选中物体**与它上方 2.5 m 的锚点之间。
  // 为什么不弹对话框问锚点坐标：这一层的目的是"快速搭一个能看的装置"，
  // 精确摆位交给拖拽与属性面板，加元件时少一步是一步。
  const addElement = useCallback(
    (kind: ElementKind) => {
      if (selectedId === null) {
        setLastError("先选中一个物体，再添加元件。");
        return;
      }
      const b = bodies.find((x) => x.id === selectedId);
      if (!b) return;

      const ay = b.y + 2.5;
      let env;

      if (kind === "spring") {
        env = engineCall("world_add_spring", {
          a: selectedId,
          anchor_x: b.x,
          anchor_y: ay,
          k: 40,
          rest: 2,
          damping: 0.2,
        });
      } else if (kind === "pulley") {
        env = engineCall("world_add_pulley", {
          a: selectedId,
          center_x: b.x + 2.5,
          center_y: ay,
          anchor_x: b.x - 2.5,
          anchor_y: b.y,
          radius: 0.18,
        });
      } else {
        const ckind = kind === "rod" ? 1 : kind === "hinge" ? 2 : 0;
        // 铰链 = 把物体钉在它**当前**位置上，所以锚点就是它自己，长度取极小值
        const ax = kind === "hinge" ? b.x : b.x;
        const ayy = kind === "hinge" ? b.y : ay;
        const length =
          kind === "hinge" ? 0.001 : Math.hypot(ax - b.x, ayy - b.y);
        env = engineCall("world_add_constraint", {
          a: selectedId,
          anchor_x: ax,
          anchor_y: ayy,
          length,
          kind: ckind,
        });
      }

      if (env.isError) {
        setLastError(errorText(env));
        return;
      }
      setLog((prev) => [...prev, `添加元件：${kind}（挂在 #${selectedId}）`]);
      setLastError(null);
      refresh();
    },
    [selectedId, bodies, refresh],
  );

  const deleteSelected = useCallback(() => {    if (selectedId === null) return;
    const env = engineCall("world_remove_body", { id: selectedId });
    if (env.isError) {
      setLastError(errorText(env));
      return;
    }
    setLog((prev) => [...prev, `删除 #${selectedId}`]);
    setLastError(null);
    setSelectedId(null);
    refresh();
  }, [selectedId, refresh]);

  // ── 数据记录与 CSV 导出 ────────────────────────────────────────────────
  //
  // 记录发生在**帧循环里**：每推进若干步就抓一帧世界状态，把每个刚体的
  // 运动量与受力分量写一行。不做"导出时重跑一遍"—— 那会破坏用户当前的场景，
  // 而且重跑得到的轨迹和屏幕上看到的未必一致。
  const recRows = useRef<string[]>([]);
  const recordingRef = useRef(false);
  const [recording, setRecording] = useState(false);
  const [recCount, setRecCount] = useState(0);

  /** 当前学科与它下面的维度、模板。 */
  const discipline = useMemo(
    () => DISCIPLINES.find((d) => d.id === disciplineId) ?? DISCIPLINES[0],
    [disciplineId],
  );
  const dimension = useMemo(
    () => discipline.dimensions.find((d) => d.id === dimensionId) ?? discipline.dimensions[0],
    [discipline, dimensionId],
  );
  const templateModes = useMemo(() => modesOf(dimension.group), [dimension.group]);

  /**
   * 点模板 = 选中 + 立即载入（用**该模板自己的默认参数**，不是上一个模式的）。
   *
   * 为什么要在切换时重建 argValues：参数是按模式定义的，
   * 拿斜面的倾角去载入单摆，会把界面上残留的值带进新场景。
   */
  const loadTemplate = useCallback(
    (m: ModeSpec) => {
      setSelectedModeId(m.id);

      const init: Record<string, number | boolean | string> = {};
      for (const a of m.args) {
        if (a.def !== undefined) init[a.key] = a.def;
      }
      setArgValues(init);

      if (m.kind === "scenario" && m.scenario && modeReady(status, m)) {
        const r = runScenario(m.scenario, init);
        setLog(r.log);
        setSelectedId(null);
        setReport(null);
        setLastError(r.ok ? null : (r.error ?? "场景加载失败"));
        refresh();
      }
    },
    [status, refresh],
  );

  const startRecording = useCallback(() => {
    recRows.current = [];
    setRecCount(0);
    setRecording(true);
    recordingRef.current = true;
    setLog((prev) => [...prev, "开始记录：每帧一行，停止时导出 CSV"]);
  }, []);

  const stopAndExport = useCallback(() => {
    recordingRef.current = false;
    setRecording(false);

    const rows = recRows.current;
    if (rows.length === 0) {
      setLastError("没有记录到数据：先点「播放」或「单步」再停止导出。");
      return;
    }

    const header = [
      "# MF-Physics 数据导出",
      `# 场景: ${mode.label} (${mode.id})`,
      `# 参数: ${JSON.stringify(argValues)}`,
      `# dt=${dt}s  子步=${substeps}  行数=${rows.length}`,
      "# 单位: m / kg / s / N；角度 rad；N 为垂直接触面的支持力，f 为沿接触面的摩擦力",
      "step,time,id,shape,x,y,vx,vy,angle,omega,N_mag,Nx,Ny,f_mag,fx,fy",
    ].join("\n");

    const name = `mfphysics-${new Date().toISOString().replace(/[:.]/g, "-")}.csv`;
    const env = saveText(name, header + "\n" + rows.join("\n") + "\n");
    if (env.isError) {
      setLastError(errorText(env));
      return;
    }
    setLog((prev) => [...prev, `已导出 ${rows.length} 行 → ${String(env.value)}`]);
    setLastError(null);
    setRecCount(rows.length);
  }, [mode.label, mode.id, argValues, dt, substeps]);

  // ── 帧循环 ─────────────────────────────────────────────────────────────
  //
  // 用累加器把"墙钟经过的时间"换算成"要推进几个固定步长"。
  // 切回后台标签页时 elapsed 可达数秒，必须夹上限，否则一次循环推进上千步卡死。
  useEffect(() => {
    if (!playing || !stepReady) return;

    let raf = 0;
    let last = performance.now();
    let acc = 0;
    const MAX_STEPS_PER_FRAME = 8;
    const MAX_ELAPSED = 0.25;

    const loop = (now: number) => {
      const elapsed = Math.min((now - last) / 1000, MAX_ELAPSED);
      last = now;
      acc += elapsed * speed;

      let stepped = 0;
      let lastReport: StepReport | null = null;
      while (acc >= dt && stepped < MAX_STEPS_PER_FRAME) {
        const env = engineCall("world_step", { dt, substeps });
        if (env.isError) {
          setLastError(errorText(env));
          setPlaying(false);
          return;
        }
        lastReport = asStepReport(env.value);
        acc -= dt;
        stepped += 1;
      }
      if (acc > dt * MAX_STEPS_PER_FRAME) acc = 0;

      if (stepped > 0) {
        if (lastReport) setReport(lastReport);
        const st = engineCall("world_state", {});
        if (st.isError) {
          setLastError(errorText(st));
          setPlaying(false);
          return;
        }
        const snap = asWorldSnapshot(st.value);
        setBodies(snap.bodies);
        setElements({
          springs: snap.springs ?? [],
          constraints: snap.constraints ?? [],
          pulleys: snap.pulleys ?? [],
          ceiling: snap.ceiling,
        });
        if (snap.ground) setGround(snap.ground);

        if (recordingRef.current) {
          const stepNo = lastReport?.step ?? 0;
          const tNow = lastReport?.time ?? 0;
          for (const b of snap.bodies) {
            recRows.current.push(csvRow(stepNo, tNow, b));
          }
          setRecCount(recRows.current.length);
        }
      }
      raf = requestAnimationFrame(loop);
    };

    raf = requestAnimationFrame(loop);
    return () => cancelAnimationFrame(raf);
  }, [playing, stepReady, dt, substeps, speed]);

  const selectedBody =
    selectedId === null ? null : (bodies.find((b) => b.id === selectedId) ?? null);

  const runLabel = mode.kind === "scenario" ? "载入场景" : "运行";

  return (
    <div className={`app${PAGE_BY_MODE[selectedModeId] ? " is-page" : ""}`}>
      <header className="app-header">
        <div className="brand">
          <span className="brand-mark">MF</span>
          <span className="brand-name">Physics</span>
        </div>
        <div className="header-meta">
          {status.info?.version && <span>引擎 {status.info.version}</span>}
          {status.info?.phase && <span>Phase {status.info.phase}</span>}
          {status.info?.units && <span title="引擎约定的单位">{status.info.units}</span>}
        </div>
      </header>

      <aside className="sidebar">
        {MODE_GROUPS.map((group) => (
          <div className="group" key={group}>
            <div className="group-title">{group === "经典力学" ? "学科" : group}</div>
            {group === "经典力学" ? (
              <>
                {/* 学科是**选择块**：点哪个就进哪个学科的工作页。
                    目前只有经典力学，后面的学科在这里追加即可。 */}
                {DISCIPLINES.map((d) => (
                  <button
                    key={d.id}
                    type="button"
                    className={`mode${
                      d.id === disciplineId &&
                      modesOf(d.dimensions[0]?.group ?? "").some(
                        (m) => m.id === selectedModeId,
                      )
                        ? " is-active"
                        : ""
                    }`}
                    onClick={() => {
                      setDisciplineId(d.id);
                      const dim = d.dimensions[0];
                      if (dim) {
                        setDimensionId(dim.id);
                        const first = modesOf(dim.group)[0];
                        if (first) setSelectedModeId(first.id);
                      }
                    }}
                  >
                    <span className="mode-label">{d.label}</span>
                  </button>
                ))}
                <div className="group-hint">
                  维度与展示模板在右侧工作页顶部选择
                </div>
              </>
            ) : (
              modesOf(group).map((m) => {
                const ready = modeReady(status, m);
                return (
                  <button
                    key={m.id}
                    type="button"
                    className={`mode${m.id === selectedModeId ? " is-active" : ""}${
                      ready ? "" : " is-missing"
                    }`}
                    onClick={() => setSelectedModeId(m.id)}
                    title={ready ? m.desc : `引擎未就绪：${m.desc}`}
                  >
                    <span className="mode-label">{m.label}</span>
                    {!ready && <span className="mode-tag">未就绪</span>}
                  </button>
                );
              })
            )}
          </div>
        ))}

        {PLANNED_SCENES.length > 0 && (
          <div className="group">
            <div className="group-title">待实现</div>
            {PLANNED_SCENES.map((p) => (
              <div className="mode is-planned" key={p.label} title={p.missing}>
                <span className="mode-label">{p.label}</span>
                <span className="mode-tag">缺引擎能力</span>
              </div>
            ))}
          </div>
        )}
      </aside>

      <main className="main">
        {/* 功能页挂在工作区内部：覆盖的只有中间这一列，
            侧边栏与右侧面板照常可见可用。 */}
        {(() => {
          // 维度本身也可以是一页：三维运动没有 2D 视口，
          // 它的画面在宿主右侧的原生子窗口里。
          const Page =
            PAGE_BY_MODE[selectedModeId] ??
            (dimensionId === "space3d" ? PAGE_BY_MODE["dim_space3d"] : undefined);
          if (!Page) return null;
          return (
            <div className="page-overlay">
              <Page />
            </div>
          );
        })()}
        {/* 学科工作页的页头：维度下拉框在这里，不在侧边栏 */}
        <div className="work-head">
          <span className="work-title">{discipline.label}</span>
          <label className="work-dim">
            <span>维度</span>
            <select
              className="dim-select"
              value={dimension.id}
              onChange={(e) => {
                setDimensionId(e.target.value);
                const d = discipline.dimensions.find((x) => x.id === e.target.value);
                const first = d ? modesOf(d.group)[0] : undefined;
                if (first) setSelectedModeId(first.id);
              }}
            >
              {discipline.dimensions.map((d) => (
                <option key={d.id} value={d.id}>
                  {d.label}
                </option>
              ))}
            </select>
          </label>
          <span className="work-note">目前仅支持平面运动</span>
        </div>

        <div className="template-bar">
          <span className="template-title">展示模板</span>
          <div className="template-chips">
            {templateModes.map((m) => (
              <button
                key={m.id}
                type="button"
                className={`chip${m.id === selectedModeId ? " is-active" : ""}`}
                onClick={() => loadTemplate(m)}
                title={m.desc}
              >
                {m.label}
              </button>
            ))}
          </div>
        </div>

        <div className="mode-bar">
          <div className="mode-bar-text">
            <strong>{mode.label}</strong>
            <code>{mode.fn ?? `scenario:${mode.scenario}`}</code>
            <span>{mode.desc}</span>
          </div>

          <label className="toggle">
            <input
              type="checkbox"
              checked={showForces}
              onChange={(e) => setShowForces(e.target.checked)}
            />
            受力
          </label>
          <label className="toggle">
            <input
              type="checkbox"
              checked={showVelocity}
              onChange={(e) => setShowVelocity(e.target.checked)}
            />
            速度
          </label>

          <button
            type="button"
            className="btn btn-primary"
            onClick={runSelected}
            disabled={!modeReady(status, mode)}
          >
            {runLabel}
          </button>
        </div>

        {/* 世界控制：引擎动作的直连入口。
            放在工作页而不是侧栏 —— 侧栏是导航（切维度/切模板），
            这些是"对当前世界做一件事"，语义不同。 */}
        {dimensionId !== "space3d" && (
          <div className="world-ctl">
            {modesOf("世界控制").map((m) => (
              <button
                key={m.id}
                type="button"
                className={`btn${m.id === selectedModeId ? " is-active" : ""}`}
                title={m.desc}
                disabled={!modeReady(status, m)}
                onClick={() => setSelectedModeId(m.id)}
              >
                {m.label}
              </button>
            ))}
          </div>
        )}
        {mode.args.length > 0 && (
          <div className="arg-row">
            {mode.args.map((a) => (
              <label className="arg" key={a.key}>
                <span>{a.label ?? a.key}</span>
                <input
                  type={
                    a.kind === "bool"
                      ? "checkbox"
                      : a.kind === "number" || a.kind === "int"
                        ? "number"
                        : "text"
                  }
                  step={a.kind === "int" ? 1 : "any"}
                  {...(a.kind === "bool"
                    ? { checked: argValues[a.key] === true }
                    : { value: String(argValues[a.key] ?? "") })}
                  onChange={(e) => {
                    const v =
                      a.kind === "bool"
                        ? e.target.checked
                        : a.kind === "number" || a.kind === "int"
                          ? Number(e.target.value)
                          : e.target.value;
                    const next = { ...argValues, [a.key]: v };
                    setArgValues(next);

                    // 场景参数一改就**立即重载** —— 斜面倾角这种参数，
                    // 用户要的就是"拖动时 N 与 f 的方向跟着变"，
                    // 让他再点一次「载入场景」等于把这个交互做废了。
                    if (
                      mode.kind === "scenario" &&
                      mode.scenario &&
                      modeReady(status, mode)
                    ) {
                      const r = runScenario(mode.scenario, next);
                      setLog(r.log);
                      setSelectedId(null);
                      setReport(null);
                      setLastError(r.ok ? null : (r.error ?? "场景加载失败"));
                      refresh();
                    }
                  }}
                />
              </label>
            ))}
          </div>
        )}

        <Viewport2D
          bodies={bodies}
          ground={ground}
          selectedId={selectedId}
          onSelect={setSelectedId}
          onPlace={placeBody}
          onDragBody={dragBody}
          onDragStart={dragStart}
          onDragEnd={dragEnd}
          showVelocity={showVelocity}
          showForces={showForces}
          elements={elements}
        />

        <Timeline
          playing={playing}
          enabled={stepReady}
          disabledReason={
            stepReady
              ? ""
              : status.reachable
                ? "引擎尚未提供 world_step，时间轴不可用。"
                : "引擎桥未注入，物理仿真不可用（浏览器调试属正常状态）。"
          }
          dt={dt}
          substeps={substeps}
          speed={speed}
          onTogglePlay={() => setPlaying((p) => !p)}
          onStepOnce={stepOnce}
          onReset={resetWorld}
          onDtChange={setDt}
          onSubstepsChange={setSubsteps}
          onSpeedChange={setSpeed}
          stepIndex={report?.step}
          simTime={report?.time}
        />

        <div className="record-bar">
          <button
            type="button"
            className={recording ? "btn btn-danger" : "btn"}
            onClick={recording ? stopAndExport : startRecording}
            disabled={!stepReady}
            title="记录逐帧运动与受力，导出 CSV 到 exe 同目录 exports/"
          >
            {recording ? `停止并导出（已记 ${recCount} 行）` : "开始记录"}
          </button>
          <span className="record-hint">
            导出 CSV：step,time,id,x,y,vx,vy,angle,omega,N,f
          </span>
        </div>
      </main>

      {/*
        * 右侧面板只属于**平面运动**。
        *
        * 为什么以前会漏：这些面板是在只有二维时写的，后来加了三维维度，
        * 只换了中间那栏（PAGE_BY_MODE → Motion3DPage），两侧 aside 没加条件。
        * 结果三维运动下照样显示，而且点「添加物体」加的是**看不见的二维刚体** ——
        * 这些面板调的全是 world_add_body / world_state / world_forces。
        */}
      {dimensionId !== "space3d" && (
        <aside className="rightbar">
          <AddObjectPanel
            spec={addSpec}
            enabled={addReady}
            disabledReason="引擎尚未提供 world_add_body，无法添加物体。"
            onChange={setAddSpec}
            onAdd={addAtDefault}
          />
          <ElementPanel
            enabled={selectedId !== null}
            disabledReason="先在视口里选中一个物体，再添加元件。"
            onAdd={addElement}
          />
          <PropertyPanel
            body={selectedBody}
            editable={editReady}
            onClear={() => setSelectedId(null)}
            onPatch={patchBody}
            onDelete={deleteSelected}
          />
          <ForcePanel
            body={selectedBody}
            enabled={stateReady}
            disabledReason={
              stateReady ? "" : "引擎尚未提供 world_state，拿不到受力数据。"
            }
          />
        </aside>
      )}

      {dimensionId !== "space3d" && (
        <aside className="rightbar2">
          <DataPanel
            report={report}
            log={log}
            onClearLog={() => setLog([])}
          />

        <div className="panel">
          <div className="panel-head">引擎返回</div>
          <div className="panel-body">
            {output ? (
              <>
                <div className="output-fn">{output.fn}</div>
                <pre className="output-json">{JSON.stringify(output.env, null, 2)}</pre>
              </>
            ) : (
              <div className="panel-empty">
                低频动作的原始返回会显示在这里。world_state / world_step
                每帧都在发，不在此列 —— 它们的数据在上方面板里。
              </div>
            )}
          </div>
        </div>
        </aside>
      )}

      <StatusBar
        status={status}
        missing={missing}
        lastError={lastError}
        onDismissError={() => setLastError(null)}
      />

      <footer className="app-footer">
        <span>MF-Physics · 引擎 C++17 / 宿主 Rust+Tauri / 界面 React 19</span>
        <span>
          <button type="button" className="linkbtn" onClick={() => setStatus(probeEngine())}>
            重新自检
          </button>
        </span>
      </footer>
    </div>
  );
}
