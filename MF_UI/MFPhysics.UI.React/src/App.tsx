/**
 * App.tsx — 应用外壳。
 *
 * 布局：左侧模式树 / 中央视口 + 时间轴 / 右侧属性 + 输出 / 底部状态栏。
 *
 * 三条贯穿全局的规则：
 *   1. 侧栏哪些模式能点，由**引擎真实注册的 action 集合**决定，
 *      不由界面自己猜。见 selfCheck.ts。
 *   2. 帧循环只决定"何时发 world_step"，物理步长由 dt 决定（见 Timeline.tsx）。
 *   3. 物理量不在前端缓存：每次 world_state 拿全量快照直接覆盖。
 */

import { useCallback, useEffect, useMemo, useRef, useState } from "react";
import Viewport2D from "./components/Viewport2D";
import Timeline from "./components/Timeline";
import PropertyPanel from "./components/PropertyPanel";
import StatusBar from "./components/StatusBar";
import {
  MODE_GROUPS,
  MODES,
  buildArgs,
  modeById,
  modesOf,
} from "./lib/engine/engineMap";
import type { ModeSpec } from "./lib/engine/engineMap";
import {
  missingFunctions,
  modeAvailable,
  probeEngine,
} from "./lib/engine/selfCheck";
import type { EngineStatus } from "./lib/engine/selfCheck";
import { asWorldSnapshot } from "./lib/engine/types";
import type { Envelope, WorldSnapshot } from "./lib/engine/types";
import { engineCall, errorText } from "./lib/bridge";

const EMPTY_WORLD: WorldSnapshot = { bodies: [] };

export default function App() {
  const [status, setStatus] = useState<EngineStatus>(() => probeEngine());
  const [selectedModeId, setSelectedModeId] = useState<string>("physics_info");
  const [argValues, setArgValues] = useState<
    Record<string, number | boolean | string>
  >({});

  const [snapshot, setSnapshot] = useState<WorldSnapshot>(EMPTY_WORLD);
  const [selectedBodyId, setSelectedBodyId] = useState<number | null>(null);

  const [playing, setPlaying] = useState(false);
  const [dt, setDt] = useState(0.016);
  const [substeps, setSubsteps] = useState(4);
  const [speed, setSpeed] = useState(1);
  const [showVelocity, setShowVelocity] = useState(true);

  const [output, setOutput] = useState<{ fn: string; env: Envelope } | null>(null);
  const [lastError, setLastError] = useState<string | null>(null);

  const mode: ModeSpec = useMemo(
    () => modeById(selectedModeId) ?? MODES[0],
    [selectedModeId],
  );

  // ── 启动自检（只做一次）────────────────────────────────────────────────
  const probedRef = useRef(false);
  useEffect(() => {
    if (probedRef.current) return;
    probedRef.current = true;
    setStatus(probeEngine());
  }, []);

  // ── 切换模式时重置参数默认值 ───────────────────────────────────────────
  useEffect(() => {
    const init: Record<string, number | boolean | string> = {};
    for (const a of mode.args) {
      if (a.def !== undefined) init[a.key] = a.def;
    }
    setArgValues(init);
  }, [mode.id]);

  const missing = useMemo(() => missingFunctions(status), [status]);
  const stepEnabled = modeAvailable(status, "world_step");
  const resetEnabled = modeAvailable(status, "world_reset");
  const editEnabled = modeAvailable(status, "world_set_body");

  const stepDisabledReason = stepEnabled
    ? ""
    : status.bridge
      ? "引擎尚未提供 world_step（Phase 1.2），时间轴暂不可用。"
      : "引擎桥未注入，物理仿真不可用（浏览器调试属正常状态）。";

  // ── 执行当前选中的模式 ─────────────────────────────────────────────────
  const runSelected = useCallback(() => {
    const env = engineCall(mode.fn, buildArgs(mode, argValues));
    setOutput({ fn: mode.fn, env });
    setLastError(env.isError ? errorText(env) : null);
  }, [mode, argValues]);

  // ── 单步推进 ───────────────────────────────────────────────────────────
  const stepOnce = useCallback(() => {
    const env = engineCall("world_step", { dt, substeps });
    if (env.isError) {
      setLastError(errorText(env));
      return;
    }
    const st = engineCall("world_state", {});
    if (st.isError) setLastError(errorText(st));
    else setSnapshot(asWorldSnapshot(st.value));
  }, [dt, substeps]);

  const resetWorld = useCallback(() => {
    setPlaying(false);
    if (resetEnabled) {
      const env = engineCall("world_reset", {});
      if (env.isError) setLastError(errorText(env));
    }
    setSnapshot(EMPTY_WORLD);
    setSelectedBodyId(null);
  }, [resetEnabled]);

  // ── 帧循环 ─────────────────────────────────────────────────────────────
  //
  // 用累加器把"墙钟经过的时间"换算成"要推进多少个固定步长"。
  // 切回后台标签页时 elapsed 可能达到几秒，必须夹住上限，否则一次循环里
  // 会推进上千步直接卡死界面。
  useEffect(() => {
    if (!playing || !stepEnabled) return;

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
      while (acc >= dt && stepped < MAX_STEPS_PER_FRAME) {
        const env = engineCall("world_step", { dt, substeps });
        if (env.isError) {
          setLastError(errorText(env));
          setPlaying(false);
          return;
        }
        acc -= dt;
        stepped += 1;
      }
      // 追赶不上就丢弃余量，避免 acc 无限增长后突然爆发
      if (acc > dt * MAX_STEPS_PER_FRAME) acc = 0;

      if (stepped > 0) {
        const st = engineCall("world_state", {});
        if (st.isError) {
          setLastError(errorText(st));
          setPlaying(false);
          return;
        }
        setSnapshot(asWorldSnapshot(st.value));
      }
      raf = requestAnimationFrame(loop);
    };

    raf = requestAnimationFrame(loop);
    return () => cancelAnimationFrame(raf);
  }, [playing, stepEnabled, dt, substeps, speed]);

  const selectedBody =
    selectedBodyId === null
      ? null
      : (snapshot.bodies.find((b) => b.id === selectedBodyId) ?? null);

  return (
    <div className="app">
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
            <div className="group-title">{group}</div>
            {modesOf(group).map((m) => {
              const available = modeAvailable(status, m.fn);
              return (
                <button
                  key={m.id}
                  type="button"
                  className={`mode${m.id === selectedModeId ? " is-active" : ""}${
                    available ? "" : " is-missing"
                  }`}
                  onClick={() => setSelectedModeId(m.id)}
                  title={
                    available
                      ? `${m.fn} — ${m.desc}`
                      : `引擎未注册 ${m.fn}：${m.desc}`
                  }
                >
                  <span className="mode-label">{m.label}</span>
                  {!available && <span className="mode-tag">未实现</span>}
                </button>
              );
            })}
          </div>
        ))}
      </aside>

      <main className="main">
        <div className="mode-bar">
          <div className="mode-bar-text">
            <strong>{mode.label}</strong>
            <code>{mode.fn}</code>
            <span>{mode.desc}</span>
          </div>
          <label className="toggle">
            <input
              type="checkbox"
              checked={showVelocity}
              onChange={(e) => setShowVelocity(e.target.checked)}
            />
            速度矢量
          </label>
          <button
            type="button"
            className="btn btn-primary"
            onClick={runSelected}
            disabled={!modeAvailable(status, mode.fn)}
          >
            运行
          </button>
        </div>

        {mode.args.length > 0 && (
          <div className="arg-row">
            {mode.args.map((a) => (
              <label className="arg" key={a.key}>
                <span>{a.label ?? a.key}</span>
                <input
                  type={a.kind === "number" || a.kind === "int" ? "number" : "text"}
                  step={a.kind === "int" ? 1 : "any"}
                  value={String(argValues[a.key] ?? "")}
                  onChange={(e) =>
                    setArgValues((prev) => ({
                      ...prev,
                      [a.key]:
                        a.kind === "number" || a.kind === "int"
                          ? Number(e.target.value)
                          : e.target.value,
                    }))
                  }
                />
              </label>
            ))}
          </div>
        )}

        <Viewport2D
          snapshot={snapshot}
          selectedId={selectedBodyId}
          onSelect={setSelectedBodyId}
          showVelocity={showVelocity}
        />

        <Timeline
          playing={playing}
          enabled={stepEnabled}
          disabledReason={stepDisabledReason}
          dt={dt}
          substeps={substeps}
          speed={speed}
          onTogglePlay={() => setPlaying((p) => !p)}
          onStepOnce={stepOnce}
          onReset={resetWorld}
          onDtChange={setDt}
          onSubstepsChange={setSubsteps}
          onSpeedChange={setSpeed}
          stepIndex={snapshot.step}
          simTime={snapshot.time}
        />
      </main>

      <aside className="rightbar">
        <PropertyPanel
          body={selectedBody}
          onClear={() => setSelectedBodyId(null)}
          editable={editEnabled}
        />

        <div className="panel">
          <div className="panel-head">引擎返回</div>
          <div className="panel-body">
            {output ? (
              <>
                <div className="output-fn">{output.fn}</div>
                <pre className="output-json">
                  {JSON.stringify(output.env, null, 2)}
                </pre>
              </>
            ) : (
              <div className="panel-empty">
                点「运行」后用引擎的**原始返回**填充这里 —— 不做美化，
                避免把错误信封渲染成看起来正常的结果。
              </div>
            )}
          </div>
        </div>
      </aside>

      <StatusBar
        status={status}
        missing={missing}
        lastError={lastError}
        onDismissError={() => setLastError(null)}
      />

      <footer className="app-footer">
        <span>MF-Physics · 引擎 C++17 / 宿主 Rust+Tauri / 界面 React 19</span>
        <span>
          <button
            type="button"
            className="linkbtn"
            onClick={() => setStatus(probeEngine())}
          >
            重新自检
          </button>
        </span>
      </footer>
    </div>
  );
}
