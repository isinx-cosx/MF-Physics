/**
 * Motion3DPage.tsx — 三维运动：前端驱动真实的 3D 引擎。
 *
 * 画面在宿主右侧的原生子窗口（D3D11）。网页这一侧负责：
 *   1. 下发场景（加球 / 加棱柱 / 重置）
 *   2. 推进时间（world3d_step）
 *   3. 回显状态（体数、有限性、每个体的位置与竖直速度）
 *
 * 为什么网页不画 3D：Windows 上 WebView2 与原生子窗口不能叠加，
 * 网页没法把原生画面贴进来。渲染归宿主、控制归网页 —— 这条分工是硬的。
 */

import { useCallback, useEffect, useRef, useState } from "react";

import { engineCall, errorText, open3DWindow } from "../lib/bridge";
import PageShell from "./PageShell";

type Body3D = {
  id: number;
  x: number;
  y: number;
  z: number;
  shape: string;
  static: boolean;
  vy: number;
};

type State3D = { bodies: Body3D[]; bodyCount: number; finite: boolean };

const EMPTY: State3D = { bodies: [], bodyCount: 0, finite: true };

function num(o: Record<string, unknown>, k: string, d = 0): number {
  return typeof o[k] === "number" ? (o[k] as number) : d;
}

function parseState(value: unknown): State3D {
  if (!value || typeof value !== "object") return EMPTY;
  const raw = value as Record<string, unknown>;
  const list = Array.isArray(raw.bodies) ? raw.bodies : [];
  const bodies: Body3D[] = [];
  for (const item of list) {
    if (!item || typeof item !== "object") continue;
    const b = item as Record<string, unknown>;
    bodies.push({
      id: num(b, "id"),
      x: num(b, "x"),
      y: num(b, "y"),
      z: num(b, "z"),
      shape: typeof b.shape === "string" ? b.shape : "?",
      static: b.static === true,
      vy: num(b, "vy"),
    });
  }
  return {
    bodies,
    bodyCount: num(raw, "bodyCount", bodies.length),
    finite: raw.finite !== false,
  };
}

export default function Motion3DPage() {
  const [state, setState] = useState<State3D>(EMPTY);
  const [running, setRunning] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const timer = useRef<number | null>(null);
  const slotRef = useRef<HTMLDivElement | null>(null);

  const refresh = useCallback(() => {
    const env = engineCall("world3d_state", {});
    if (env.isError) {
      setError(errorText(env));
      return;
    }
    setError(null);
    setState(parseState(env.value));
  }, []);

  const reset = useCallback(() => {
    const env = engineCall("world3d_create", {
      reset: true,
      gravity_y: -9.81,
      ground_enabled: true,
      ground_y: 0,
    });
    if (env.isError) {
      setError(errorText(env));
      return;
    }
    // 一块静态台面 + 一个球：重置后立刻有内容可看
    engineCall("world3d_add_box", {
      x: 0,
      y: 0.5,
      z: 0,
      hx: 2,
      hy: 0.5,
      hz: 2,
      mass: 1,
      static: true,
    });
    engineCall("world3d_add_sphere", { x: 0, y: 4, z: 0, radius: 0.45, mass: 1 });
    refresh();
  }, [refresh]);

  const addSphere = useCallback(() => {
    const n = state.bodyCount;
    const env = engineCall("world3d_add_sphere", {
      x: ((n * 37) % 11) * 0.3 - 1.5,
      y: 3.5 + (n % 3) * 0.6,
      z: ((n * 17) % 11) * 0.3 - 1.5,
      radius: 0.45,
      mass: 1,
      restitution: 0.35,
    });
    if (env.isError) setError(errorText(env));
    refresh();
  }, [state.bodyCount, refresh]);

  const addBox = useCallback(() => {
    const n = state.bodyCount;
    const env = engineCall("world3d_add_box", {
      x: ((n * 23) % 7) * 0.5 - 1.5,
      y: 3.0 + (n % 4) * 0.8,
      z: ((n * 29) % 7) * 0.5 - 1.5,
      hx: 0.4,
      hy: 0.4,
      hz: 0.4,
      angle_y: (n % 5) * 0.3,
      mass: 1,
      restitution: 0.2,
    });
    if (env.isError) setError(errorText(env));
    refresh();
  }, [state.bodyCount, refresh]);

  const stepOnce = useCallback(() => {
    const env = engineCall("world3d_step", { dt: 0.008, substeps: 4 });
    if (env.isError) {
      setError(errorText(env));
      return;
    }
    refresh();
  }, [refresh]);

  // 播放：固定节拍推进物理时间。用 setInterval 而不是 rAF ——
  // 推进的是物理时间，与屏幕刷新率无关。
  useEffect(() => {
    if (!running) return;
    timer.current = window.setInterval(stepOnce, 16);
    return () => {
      if (timer.current !== null) {
        window.clearInterval(timer.current);
        timer.current = null;
      }
    };
  }, [running, stepOnce]);

  useEffect(() => {
    reset();
  }, [reset]);

  // 把槽位的**实时矩形**上报给宿主。
  //
  // 原生子窗口不会跟着网页滚动，所以滚动/缩放/布局变化时都必须重报；
  // 槽位完全滚出可视区时 visible=false，宿主据此隐藏并停止渲染。
  useEffect(() => {
    const push = () => {
      const el = slotRef.current;
      if (!el) return;
      const r = el.getBoundingClientRect();
      const vh = window.innerHeight || 1;
      const vw = window.innerWidth || 1;
      // 与可视区的交集：完全在外面就不渲染
      const visible = r.bottom > 0 && r.top < vh && r.right > 0 && r.left < vw;
      engineCall("world3d_viewport", {
        x: Math.round(r.left),
        y: Math.round(r.top),
        w: Math.round(r.width),
        h: Math.round(r.height),
        visible,
      });
    };

    push();
    const onScroll = () => push();
    window.addEventListener("scroll", onScroll, true);
    window.addEventListener("resize", onScroll);
    const t = window.setInterval(push, 200);
    return () => {
      window.removeEventListener("scroll", onScroll, true);
      window.removeEventListener("resize", onScroll);
      window.clearInterval(t);
      engineCall("world3d_viewport", { x: 0, y: 0, w: 0, h: 0, visible: false });
    };
  }, []);

  // 进出本页时开关原生视口。
  // 宿主不知道"当前是哪个维度"，只能由前端告知；否则视口会一直
  // 盖在二维画布上 —— 这正是之前的现象。
  useEffect(() => {
    engineCall("world3d_ui", { visible: true });
    const t = window.setInterval(() => {
      engineCall("world3d_ui", { visible: true });
    }, 500);
    return () => {
      window.clearInterval(t);
      engineCall("world3d_ui", { visible: false });
    };
  }, []);

  return (
    <PageShell
      title="三维运动"
      subtitle="场景与推进由这里控制，画面在宿主右侧的原生 D3D11 窗口里。"
      toolbar={
        <>
          <button type="button" className="page-btn" onClick={reset}>
            重置场景
          </button>
          <button type="button" className="page-btn" onClick={addSphere}>
            加球
          </button>
          <button type="button" className="page-btn" onClick={addBox}>
            加棱柱
          </button>
          <button
            type="button"
            className="page-btn"
            onClick={() => setRunning((v) => !v)}
          >
            {running ? "暂停" : "播放"}
          </button>
          <button
            type="button"
            className="page-btn page-btn-primary"
            onClick={() => {
              const env = open3DWindow();
              if (env.isError) setError(errorText(env));
            }}
          >
            打开三维窗口
          </button>
          <button type="button" className="page-btn" onClick={stepOnce}>
            单步
          </button>
          {/* 放大：目前是预留，点了没有用。
              接上后应把原生视口撑满工作区，并把 mr_orbit 的输入一起接管。 */}
          <button
            type="button"
            className="page-btn page-btn-wip"
            disabled
            title="放大（暂未实现）"
          >
            放大
          </button>
          <span className="page-count">
            {state.bodyCount} 个物体 · {state.finite ? "数值有限" : "出现非有限数"}
          </span>
        </>
      }
    >
      {error && <div className="page-error">引擎错误：{error}</div>}

      {/* 原生视口就盖在这块空位上：尺寸与平面运动的渲染区一致
          （207,248,844,491，来自 CDP 实测）。这里留空是为了让页面
          内容不要钻到视口底下。 */}
      <div className="viewport3d-slot" ref={slotRef} />

      <div className="page-body">
        <table className="page-table">
          <thead>
            <tr>
              <th style={{ width: 60 }}>id</th>
              <th style={{ width: 90 }}>形状</th>
              <th>位置 (x, y, z)</th>
              <th style={{ width: 120 }}>竖直速度</th>
              <th style={{ width: 80 }}>静态</th>
            </tr>
          </thead>
          <tbody>
            {state.bodies.map((b) => (
              <tr key={b.id}>
                <td className="num">{b.id}</td>
                <td>{b.shape === "sphere" ? "球" : "棱柱"}</td>
                <td className="mono">
                  {b.x.toFixed(2)}, {b.y.toFixed(2)}, {b.z.toFixed(2)}
                </td>
                <td className="num">{b.vy.toFixed(3)}</td>
                <td>{b.static ? "是" : ""}</td>
              </tr>
            ))}
            {state.bodies.length === 0 && (
              <tr>
                <td colSpan={5} className="page-empty">
                  场景为空，点「重置场景」开始。
                </td>
              </tr>
            )}
          </tbody>
        </table>
      </div>
    </PageShell>
  );
}
