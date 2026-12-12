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
      subtitle="场景与推进由这里控制；画面在独立窗口 mf-view3d.exe 里，点右侧按钮启动。"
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

      {/* 三维画面已迁到独立进程 mf-view3d.exe，这里不再留视口槽位。 */}
      <article className="page-article">
        <h2>为什么三维画面要单独开一个窗口</h2>

        <p>
          这个页面负责三维场景的<strong>数据</strong>（加什么物体、推进多少步、受力多大），
          但<strong>画面</strong>不在这里 —— 它由另一个程序 <code>mf-view3d.exe</code> 绘制。
          点上面的「打开三维窗口」就会启动它。
        </p>

        <h3>一、WebView2 与原生画面无法可靠叠加</h3>
        <p>
          主界面是网页（WebView2），三维视口是 Direct3D 画面。
          Windows 里这两者属于不同的呈现路径，业界称为
          <strong>airspace（空域）问题</strong>：原生窗口无法保证叠在
          网页元素之上或之下，滚动、缩放、切换标签时会出现闪烁、
          被遮挡、错位。
        </p>
        <p>
          我们试过把 D3D11 子窗口嵌进网页：画面能出来，但必须
          每几帧强制置顶，否则会被 WebView2 盖掉；一旦网页重绘，
          又要把窗口抬起来 —— 这不是稳定的做法。
        </p>

        <h3>二、嵌入带来的连锁成本</h3>
        <ul>
          <li>
            <strong>DPI 换算</strong>：网页坐标是逻辑像素，Win32 窗口用物理像素。
            125% 缩放下差 1.25 倍，一开始尺寸全错（844 被算成 675）。
          </li>
          <li>
            <strong>事件路由</strong>：鼠标拖动要自己从子窗口转成相机旋转，
            还得处理"鼠标移出窗口后松手"收不到抬起消息的情况 ——
            表现就是"没按住也在转"。
          </li>
          <li>
            <strong>跟随滚动</strong>：原生窗口不会跟着网页滚动，
            必须由前端每 200 毫秒上报一次位置。
          </li>
        </ul>
        <p>这三件事没有一件是物理问题，全是跨界集成的成本。</p>

        <h3>三、独立窗口换来了什么</h3>
        <ul>
          <li>没有 airspace：三维窗口自己就是顶层窗口，想怎么画就怎么画</li>
          <li>没有 DPI 换算：窗口尺寸就是像素尺寸</li>
          <li>没有事件转发：键盘鼠标直接到自己的消息循环</li>
          <li>没有跟随滚动：它本来就不在网页里</li>
          <li>互不干扰：主界面崩了，三维窗口还在；反之亦然</li>
        </ul>

        <h3>四、代价</h3>
        <ul>
          <li>多一个进程、多一个可执行文件</li>
          <li>
            两个窗口各持一份三维世界 —— 目前<strong>不做单实例去重</strong>，
            点两次就是两个互不相干的场景
          </li>
          <li>界面观感要单独做（用的是 ImGui，不是网页的样式体系）</li>
        </ul>

        <p className="page-article-note">
          一句话：<strong>这不是为了好看，是为了把"跨窗口集成"的成本降为零。</strong>
          三维画面本来就是 GPU 直出，让它待在自己的窗口里，比塞进网页再想办法
          对齐，代价小得多。
        </p>
      </article>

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
