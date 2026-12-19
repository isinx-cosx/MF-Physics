/**
 * Viewport2D.tsx — 二维物理视口。
 *
 * 布局对齐需求：
 *   上方是**放置区**（虚线框，可点击投放物体），下方有一条**地面**横线；
 *   点选任意物体 → 画出**受力分析图**（重力/支持力/摩擦力/合力），
 *   同一份数据也送进右侧的「受力分析」面板。
 *
 * 为什么用 Canvas 而不是 SVG：视口每帧全量重绘。SVG 要靠 DOM 节点 diff，
 * 几百个刚体时节点树比较的开销会超过物理计算本身。
 *
 * 坐标约定（必须与引擎一致）：
 *   世界：x 右、y 上、单位米，地面在 ground.y（默认 0）。
 *   屏幕：x 右、y 下、单位 CSS 像素。
 *   **y 只在一个地方翻转**（worldToScreen），别在别处再翻一次 ——
 *   两次翻转会互相抵消，表现为"点选总是偏到相反一侧"。
 */

import { useCallback, useEffect, useRef, useState } from "react";
import type {
  BodySnapshot,
  CeilingInfo,
  ConstraintInfo,
  GroundInfo,
  PulleyInfo,
  SpringInfo,
} from "../lib/engine/types";

/** 场景里的"元件"（非刚体）：天花板、弹簧、约束、滑轮。 */
export type SceneElements = {
  springs: SpringInfo[];
  constraints: ConstraintInfo[];
  pulleys: PulleyInfo[];
  ceiling?: CeilingInfo;
};

export const EMPTY_ELEMENTS: SceneElements = {
  springs: [],
  constraints: [],
  pulleys: [],
};

type Props = {
  bodies: BodySnapshot[];
  ground: GroundInfo;
  selectedId: number | null;
  onSelect: (id: number | null) => void;
  /** 在放置区内点击空白处 → 投放一个物体（世界坐标）。 */
  onPlace: (x: number, y: number) => void;
  /** 拖拽物体：把 id 移到世界坐标 (x, y)。 */
  onDragBody: (id: number, x: number, y: number) => void;
  /** 开始拖拽（引擎侧应把物体"拿住"：不受力、不积分）。 */
  onDragStart: (id: number) => void;
  /** 松开（恢复受力）。 */
  onDragEnd: (id: number) => void;
  showVelocity: boolean;
  showForces: boolean;
  /** 天花板 / 弹簧 / 约束 / 滑轮等非刚体元件。 */
  elements?: SceneElements;
};

const MIN_PPM = 4;
const MAX_PPM = 400;
const BASE_PPM = 46;
const PX_PER_MPS = 16;
const MAX_ARROW_PX = 150;

/**
 * 放置区 = **地面以上的整个空间**，没有 x 范围上限，也没有顶边。
 *
 * 早期版本画了一个固定世界坐标的虚线方框（x ∈ [-9,9]、顶边 y=8），
 * 结果框外明明也是"地面之上"，双击却没反应 —— 用户无法从界面上知道
 * 边界在哪，只能靠试。现在区域就是半平面 y > ground.y，
 * 用"贴着视口三条边、以地面为底边"的开放框来表达：缩放到哪里都能放。
 */
const PLACE_MARGIN = 6; // 框与视口边缘留白（CSS 像素）

const COLORS = {
  bg: "#fafbfc",
  gridMinor: "#eef2f6",
  gridMajor: "#dde5ee",
  axis: "#94a3b8",
  body: "#2563eb",
  bodyStatic: "#64748b",
  bodySelected: "#f97316",
  velocity: "#10b981",
  label: "#334155",
  faint: "#94a3b8",
  groundFill: "#e2e8f0",
  groundLine: "#475569",
  zone: "#93c5fd",
  forceGravity: "#dc2626",
  forceNormal: "#2563eb",
  forceFriction: "#d97706",
  forceDrag: "#64748b",
  forceSpring: "#0891b2",
  forceConstraint: "#4f46e5",
  forceContact: "#db2777",
  forceNet: "#7c3aed",
};

export default function Viewport2D({
  bodies,
  ground,
  selectedId,
  onSelect,
  onPlace,
  onDragBody,
  onDragStart,
  onDragEnd,
  showVelocity,
  showForces,
  elements = EMPTY_ELEMENTS,
}: Props) {
  const wrapRef = useRef<HTMLDivElement | null>(null);
  const canvasRef = useRef<HTMLCanvasElement | null>(null);

  const [size, setSize] = useState({ w: 0, h: 0 });
  const [ppm, setPpm] = useState(BASE_PPM);
  const [center, setCenter] = useState({ x: 0, y: 3 });

  const dragRef = useRef<{ px: number; py: number; cx: number; cy: number } | null>(null);
  /** 正在拖拽的物体（与"平移画布"互斥）。 */
  const dragBodyRef = useRef<{ id: number; ox: number; oy: number } | null>(null);

  // ── 尺寸跟随容器 ─────────────────────────────────────────────────────────
  useEffect(() => {
    const el = wrapRef.current;
    if (!el) return;
    const measure = () => {
      const r = el.getBoundingClientRect();
      setSize({
        w: Math.max(1, Math.floor(r.width)),
        h: Math.max(1, Math.floor(r.height)),
      });
    };
    measure();
    const ro = new ResizeObserver(measure);
    ro.observe(el);
    return () => ro.disconnect();
  }, []);

  // ── 绘制 ────────────────────────────────────────────────────────────────
  useEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas || size.w <= 0 || size.h <= 0) return;

    const dpr = window.devicePixelRatio || 1;
    canvas.width = Math.floor(size.w * dpr);
    canvas.height = Math.floor(size.h * dpr);
    canvas.style.width = `${size.w}px`;
    canvas.style.height = `${size.h}px`;

    const ctx = canvas.getContext("2d");
    if (!ctx) return;
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0); // DPR 只在这里处理一次

    drawScene(
      ctx,
      size,
      ppm,
      center,
      bodies,
      ground,
      selectedId,
      showVelocity,
      showForces,
      elements,
    );
  }, [size, ppm, center, bodies, ground, selectedId, showVelocity, showForces]);

  // ── 滚轮缩放：以光标为锚点 ───────────────────────────────────────────────
  const onWheel = useCallback(
    (e: React.WheelEvent<HTMLCanvasElement>) => {
      e.preventDefault();
      const canvas = canvasRef.current;
      if (!canvas) return;
      const rect = canvas.getBoundingClientRect();
      const px = e.clientX - rect.left;
      const py = e.clientY - rect.top;

      const before = screenToWorld(px, py, size, ppm, center);
      const factor = e.deltaY < 0 ? 1.15 : 1 / 1.15;
      const next = clamp(ppm * factor, MIN_PPM, MAX_PPM);
      if (next === ppm) return;

      setPpm(next);
      setCenter({
        x: before.x - (px - size.w / 2) / next,
        y: before.y + (py - size.h / 2) / next,
      });
    },
    [size, ppm, center],
  );

  const onPointerDown = useCallback(
    (e: React.PointerEvent<HTMLCanvasElement>) => {
      // 捕获指针，拖动时即使移出画布也能继续收到事件。
      // 用 try 包住：合成事件（自动化测试 / CDP 注入）没有真实 pointerId，
      // setPointerCapture 会抛 NotFoundError；那不应该是致命错误。
      try {
        (e.target as HTMLCanvasElement).setPointerCapture(e.pointerId);
      } catch {
        /* 合成指针没有真实 id，忽略 */
      }

      const canvas = canvasRef.current;
      if (!canvas) return;
      const rect = canvas.getBoundingClientRect();
      const px = e.clientX - rect.left;
      const py = e.clientY - rect.top;

      // 点中物体 → 进入**拖拽**（不是平移画布）。
      // 记下"指针与物体中心的偏移"，拖动时保持这个偏移，
      // 否则物体会瞬间跳到指针正下方，手感是"被吸过去"。
      const hit = hitTest(px, py, bodies, size, ppm, center);
      if (hit !== null) {
        const w = screenToWorld(px, py, size, ppm, center);
        const target = bodies.find((b) => b.id === hit);
        dragBodyRef.current = {
          id: hit,
          ox: target ? w.x - target.x : 0,
          oy: target ? w.y - target.y : 0,
        };
        onSelect(hit);
        // 通知上层"这个物体被抓住了"：引擎侧会把它变成静态，
        // 拖拽期间不受重力、不被挤压，受力面板也随之清空。
        onDragStart(hit);
        return;
      }

      dragRef.current = { px: e.clientX, py: e.clientY, cx: center.x, cy: center.y };
    },
    [bodies, size, ppm, center, onSelect],
  );

  const onPointerMove = useCallback(
    (e: React.PointerEvent<HTMLCanvasElement>) => {
      const dragging = dragBodyRef.current;
      if (dragging) {
        const canvas = canvasRef.current;
        if (!canvas) return;
        const rect = canvas.getBoundingClientRect();
        const w = screenToWorld(e.clientX - rect.left, e.clientY - rect.top, size, ppm, center);
        onDragBody(dragging.id, w.x - dragging.ox, w.y - dragging.oy);
        return;
      }

      const d = dragRef.current;
      if (!d) return;
      setCenter({
        x: d.cx - (e.clientX - d.px) / ppm,
        y: d.cy + (e.clientY - d.py) / ppm,
      });
    },
    [size, ppm, center, onDragBody],
  );

  const onPointerUp = useCallback(
    (e: React.PointerEvent<HTMLCanvasElement>) => {
      // 拖拽结束：让引擎把物体放回去（恢复受力），选中已在 pointerdown 时完成
      if (dragBodyRef.current) {
        const id = dragBodyRef.current.id;
        dragBodyRef.current = null;
        onDragEnd(id);
        return;
      }

      const d = dragRef.current;
      dragRef.current = null;
      if (!d) return;
      // 位移很小按"点击"处理，否则是平移手势
      if (Math.abs(e.clientX - d.px) + Math.abs(e.clientY - d.py) > 4) return;

      const canvas = canvasRef.current;
      if (!canvas) return;
      const rect = canvas.getBoundingClientRect();
      const px = e.clientX - rect.left;
      const py = e.clientY - rect.top;

      const hit = hitTest(px, py, bodies, size, ppm, center);
      if (hit !== null) {
        onSelect(hit);
        return;
      }
      // 空白处单击只取消选择。
      // 早期版本是"空白处单击就投放"，问题是：想点中一个球却差了几个像素时，
      // 会**悄悄多造一个球**，而且新球和原来的球重叠在一起（还没有球间碰撞），
      // 用户看到的是"球叠在一起了而我什么都没点"。投放改成双击，语义不再有歧义。
      onSelect(null);
    },
    [bodies, size, ppm, center, onSelect],
  );

  const onDoubleClick = useCallback(
    (e: React.MouseEvent<HTMLCanvasElement>) => {
      const canvas = canvasRef.current;
      if (!canvas) return;
      const rect = canvas.getBoundingClientRect();
      const px = e.clientX - rect.left;
      const py = e.clientY - rect.top;

      // 双击在物体上时不投放：否则会"在球里生出一个球"，
      // 而没有球间碰撞时它们会直接重叠，看起来像渲染错乱。
      if (hitTest(px, py, bodies, size, ppm, center) !== null) return;

      const w = screenToWorld(px, py, size, ppm, center);
      // 判据只有一条：在地面以上。x 与 y 的正向都没有上限。
      if (w.y > ground.y) onPlace(w.x, w.y);
    },
    [bodies, size, ppm, center, ground.y, onPlace],
  );

  const resetView = useCallback(() => {
    setPpm(BASE_PPM);
    setCenter({ x: 0, y: 3 });
  }, []);

  return (
    <div className="viewport" ref={wrapRef}>
      <canvas
        ref={canvasRef}
        className="viewport-canvas"
        onWheel={onWheel}
        onPointerDown={onPointerDown}
        onPointerMove={onPointerMove}
        onPointerUp={onPointerUp}
        onPointerCancel={onPointerUp}
        onDoubleClick={onDoubleClick}
      />
      <div className="viewport-hud">
        <span>{ppm.toFixed(0)} px/m</span>
        <span>
          ({center.x.toFixed(1)}, {center.y.toFixed(1)}) m
        </span>
        <span className="hud-hint">双击地面以上任意位置投放小球</span>
        <button type="button" onClick={resetView}>
          复位视图
        </button>
      </div>
      {bodies.length === 0 && (
        <div className="viewport-empty">
          <strong>场景为空</strong>
          <span>双击地面以上任意位置可投放小球，或从左侧载入一个场景。</span>
        </div>
      )}
    </div>
  );
}

// ── 坐标变换（y 只在这里翻转一次）──────────────────────────────────────────

type Size = { w: number; h: number };
type Point = { x: number; y: number };

function worldToScreen(wx: number, wy: number, size: Size, ppm: number, center: Point): Point {
  return {
    x: (wx - center.x) * ppm + size.w / 2,
    y: size.h / 2 - (wy - center.y) * ppm,
  };
}

function screenToWorld(px: number, py: number, size: Size, ppm: number, center: Point): Point {
  return {
    x: center.x + (px - size.w / 2) / ppm,
    y: center.y - (py - size.h / 2) / ppm,
  };
}

function clamp(v: number, lo: number, hi: number): number {
  return v < lo ? lo : v > hi ? hi : v;
}

// ── 绘制 ────────────────────────────────────────────────────────────────────

function drawScene(
  ctx: CanvasRenderingContext2D,
  size: Size,
  ppm: number,
  center: Point,
  bodies: BodySnapshot[],
  ground: GroundInfo,
  selectedId: number | null,
  showVelocity: boolean,
  showForces: boolean,
  elements: SceneElements,
): void {
  ctx.fillStyle = COLORS.bg;
  ctx.fillRect(0, 0, size.w, size.h);

  const x0 = center.x - size.w / (2 * ppm);
  const x1 = center.x + size.w / (2 * ppm);
  const y0 = center.y - size.h / (2 * ppm);
  const y1 = center.y + size.h / (2 * ppm);

  drawGrid(ctx, size, ppm, x0, x1, y0, y1);
  drawGround(ctx, size, ppm, center, ground);
  drawPlacementFrame(ctx, size, ppm, center, ground);
  drawAxes(ctx, size, ppm, center);

  for (const b of bodies) drawBody(ctx, b, size, ppm, center, b.id === selectedId);

  // 元件画在刚体之上：弹簧/绳要能从物体上面穿过去才看得清
  drawElements(ctx, size, ppm, center, bodies, elements);

  const sel = selectedId === null ? null : bodies.find((b) => b.id === selectedId) ?? null;

  if (showVelocity) {
    for (const b of bodies) {
      if (b.vx !== 0 || b.vy !== 0) drawVelocity(ctx, b, size, ppm, center);
    }
  }

  // 受力分析只画选中的那一个：全场都画会糊成一片，失去可读性
  if (showForces && sel && sel.forces && sel.forces.length > 0) {
    drawForces(ctx, sel, size, ppm, center);
  }
}

function drawGrid(
  ctx: CanvasRenderingContext2D,
  size: Size,
  ppm: number,
  x0: number,
  x1: number,
  y0: number,
  y1: number,
): void {
  const step = niceStep(40 / ppm);

  ctx.lineWidth = 1;
  ctx.strokeStyle = COLORS.gridMinor;
  ctx.beginPath();
  for (let x = Math.ceil(x0 / step) * step; x <= x1; x += step) {
    const sx = Math.round((x - x0) * ppm) + 0.5;
    ctx.moveTo(sx, 0);
    ctx.lineTo(sx, size.h);
  }
  for (let y = Math.ceil(y0 / step) * step; y <= y1; y += step) {
    const sy = Math.round(size.h - (y - y0) * ppm) + 0.5;
    ctx.moveTo(0, sy);
    ctx.lineTo(size.w, sy);
  }
  ctx.stroke();

  const major = step * 5;
  ctx.strokeStyle = COLORS.gridMajor;
  ctx.beginPath();
  for (let x = Math.ceil(x0 / major) * major; x <= x1; x += major) {
    const sx = Math.round((x - x0) * ppm) + 0.5;
    ctx.moveTo(sx, 0);
    ctx.lineTo(sx, size.h);
  }
  for (let y = Math.ceil(y0 / major) * major; y <= y1; y += major) {
    const sy = Math.round(size.h - (y - y0) * ppm) + 0.5;
    ctx.moveTo(0, sy);
    ctx.lineTo(size.w, sy);
  }
  ctx.stroke();

  ctx.fillStyle = COLORS.faint;
  ctx.font = "11px ui-monospace, Consolas, monospace";
  ctx.fillText(`网格 ${formatStep(step)} m`, 10, size.h - 10);
}

/** 地面：一条实线 + 下方的斜线填充（工程图里"实心地面"的惯用画法）。 */
function drawGround(
  ctx: CanvasRenderingContext2D,
  size: Size,
  ppm: number,
  center: Point,
  ground: GroundInfo,
): void {
  if (!ground.enabled) return;

  const gy = worldToScreen(0, ground.y, size, ppm, center).y;
  if (gy > size.h + 40) return; // 地面在视口下方很远，不用画

  // 填充
  ctx.fillStyle = COLORS.groundFill;
  ctx.fillRect(0, gy, size.w, Math.max(0, size.h - gy));

  // 地面线
  ctx.strokeStyle = COLORS.groundLine;
  ctx.lineWidth = 2.5;
  ctx.beginPath();
  ctx.moveTo(0, Math.round(gy) + 0.5);
  ctx.lineTo(size.w, Math.round(gy) + 0.5);
  ctx.stroke();

  // 斜线纹理
  ctx.strokeStyle = "#cbd5e1";
  ctx.lineWidth = 1;
  ctx.beginPath();
  const step = 16;
  for (let sx = -size.h; sx < size.w; sx += step) {
    ctx.moveTo(sx, gy + size.h);
    ctx.lineTo(sx + size.h, gy);
  }
  ctx.save();
  ctx.beginPath();
  ctx.rect(0, gy + 2, size.w, size.h - gy);
  ctx.clip();
  ctx.stroke();
  ctx.restore();

  // 标注
  ctx.fillStyle = COLORS.groundLine;
  ctx.font = "12px -apple-system, 'Microsoft YaHei', sans-serif";
  ctx.fillText(`地面 y = ${ground.y.toFixed(2)} m`, 12, Math.min(size.h - 8, gy + 20));
}

/**
 * 放置区边框。
 *
 * 画法：**三条边**（上、左、右）贴着视口内缘，底边留空 —— 因为底边就是地面线。
 * 这样表达的是"从地面往上的整片区域"，而不是一个闭合的小方框；
 * 缩放/平移到任何位置，框都跟着视口走，不会出现"框外也是地面上方却放不了"。
 */
function drawPlacementFrame(
  ctx: CanvasRenderingContext2D,
  size: Size,
  ppm: number,
  center: Point,
  ground: GroundInfo,
): void {
  if (!ground.enabled) return;

  const gy = worldToScreen(0, ground.y, size, ppm, center).y;
  const top = PLACE_MARGIN;
  const left = PLACE_MARGIN;
  const right = size.w - PLACE_MARGIN;
  // 地面在视口上方时没有可放置区域；地面在视口下方时框延伸到视口底部
  const bottom = Math.min(size.h - PLACE_MARGIN, gy);
  if (bottom <= top || right <= left) return;

  // 极淡的底色，告诉用户"这整块都能放"
  ctx.fillStyle = "rgba(59, 130, 246, 0.035)";
  ctx.fillRect(left, top, right - left, bottom - top);

  ctx.save();
  ctx.setLineDash([7, 5]);
  ctx.strokeStyle = COLORS.zone;
  ctx.lineWidth = 1.2;
  ctx.beginPath();
  ctx.moveTo(left, bottom);
  ctx.lineTo(left, top);
  ctx.lineTo(right, top);
  ctx.lineTo(right, bottom);
  ctx.stroke();
  ctx.restore();

  // 标签刻意短：右上角有 HUD（比例/中心/复位），长标签会压到它上面。
  // 完整说明在 HUD 里（"双击地面以上任意位置投放小球"），这里只标区域名。
  ctx.fillStyle = "#3b82f6";
  ctx.font = "12px -apple-system, 'Microsoft YaHei', sans-serif";
  ctx.fillText("放置区（地面以上）", left + 8, top + 16);
}

function drawAxes(
  ctx: CanvasRenderingContext2D,
  size: Size,
  ppm: number,
  center: Point,
): void {
  ctx.strokeStyle = COLORS.axis;
  ctx.lineWidth = 1;
  ctx.beginPath();
  const yAtZero = size.h / 2 + center.y * ppm;
  if (yAtZero >= 0 && yAtZero <= size.h) {
    ctx.moveTo(0, Math.round(yAtZero) + 0.5);
    ctx.lineTo(size.w, Math.round(yAtZero) + 0.5);
  }
  const xAtZero = size.w / 2 - center.x * ppm;
  if (xAtZero >= 0 && xAtZero <= size.w) {
    ctx.moveTo(Math.round(xAtZero) + 0.5, 0);
    ctx.lineTo(Math.round(xAtZero) + 0.5, size.h);
  }
  ctx.stroke();
}

function drawBody(
  ctx: CanvasRenderingContext2D,
  b: BodySnapshot,
  size: Size,
  ppm: number,
  center: Point,
  selected: boolean,
): void {
  const p = worldToScreen(b.x, b.y, size, ppm, center);
  const fill = b.kind === "static" ? COLORS.bodyStatic : COLORS.body;

  ctx.save();
  ctx.translate(p.x, p.y);
  ctx.rotate(-(b.angle ?? 0)); // 屏幕 y 向下，旋转方向相反

  ctx.fillStyle = selected ? COLORS.bodySelected : fill;
  ctx.globalAlpha = 0.85;

  if (b.shape === "triangle" && b.vertices && b.vertices.length === 3) {
    // 顶点来自引擎（局部坐标，y 向上）；屏幕 y 向下，所以取负
    ctx.beginPath();
    b.vertices.forEach((v, i) => {
      const px = v.x * ppm;
      const py = -v.y * ppm;
      if (i === 0) ctx.moveTo(px, py);
      else ctx.lineTo(px, py);
    });
    ctx.closePath();
    ctx.fill();
  } else if (b.shape === "box") {
    const w = (b.halfW ?? 0.5) * 2 * ppm;
    const h = (b.halfH ?? 0.5) * 2 * ppm;
    ctx.fillRect(-w / 2, -h / 2, w, h);
  } else if (b.shape === "circle_track") {
    // 圆形内轨：画成**有开口的圆弧**（入口 → 出口），球在内侧沿弧滑动。
    // 世界角度从 +x 逆时针起算；画布 y 向下，角度取负。
    const r = Math.max(2, (b.radius ?? 1) * ppm);
    const a0 = b.arcStart ?? -Math.PI / 2;
    const sw = b.arcSweep ?? Math.PI * 2;
    ctx.beginPath();
    ctx.arc(0, 0, r, -(a0 + sw), -a0, false);
    ctx.strokeStyle = selected ? COLORS.bodySelected : fill;
    ctx.lineWidth = Math.max(2, r * 0.06);
    ctx.stroke();
  } else {
    const r = Math.max(2, (b.radius ?? 0.5) * ppm);
    ctx.beginPath();
    ctx.arc(0, 0, r, 0, Math.PI * 2);
    ctx.fill();

    // 画一条半径线。
    // 不画的话圆转不转在屏幕上完全看不出——滚动是这次新加的行为，
    // 没有这条线就只能靠数字确认，等于没做可视化。
    ctx.beginPath();
    ctx.moveTo(0, 0);
    ctx.lineTo(r * 0.82, 0);
    ctx.strokeStyle = "rgba(255,255,255,0.75)";
    ctx.lineWidth = Math.max(1.5, r * 0.09);
    ctx.stroke();
    ctx.beginPath();
    ctx.arc(0, 0, Math.max(1.5, r * 0.1), 0, Math.PI * 2);
    ctx.fillStyle = "rgba(255,255,255,0.75)";
    ctx.fill();
  }

  ctx.globalAlpha = 1;
  ctx.lineWidth = selected ? 2.5 : 1.2;
  ctx.strokeStyle = selected ? COLORS.bodySelected : "rgba(15,23,42,0.45)";
  ctx.stroke();
  ctx.restore();

  // 质心十字（受力箭头都从这里出发，画出来才对得上）
  if (selected) {
    ctx.strokeStyle = COLORS.bodySelected;
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(p.x - 5, p.y);
    ctx.lineTo(p.x + 5, p.y);
    ctx.moveTo(p.x, p.y - 5);
    ctx.lineTo(p.x, p.y + 5);
    ctx.stroke();

    ctx.fillStyle = COLORS.label;
    ctx.font = "11px ui-monospace, Consolas, monospace";
    ctx.fillText(`#${b.id}`, p.x + 9, p.y - 9);
  }
}

/**
 * 画元件：天花板、弹簧（折线）、杆/绳、铰链、滑轮。
 *
 * 这些**不是刚体**，引擎里是"约束/边界"一类的东西，所以单独画：
 *   弹簧 —— 折线（锯齿），一眼区别于刚性杆
 *   绳   —— 细线
 *   杆   —— 粗实线
 *   铰链 —— 小圆点（长度≈0 的约束）
 *   滑轮 —— 圆 + 两段绳
 */
function drawElements(
  ctx: CanvasRenderingContext2D,
  size: Size,
  ppm: number,
  center: Point,
  bodies: BodySnapshot[],
  els: SceneElements,
): void {
  const endpoint = (id: number, ax: number, ay: number): Point | null => {
    if (id === 0) return { x: ax, y: ay };
    const b = bodies.find((x) => x.id === id);
    return b ? { x: b.x, y: b.y } : null;
  };

  // ── 天花板 ──
  if (els.ceiling?.enabled) {
    const sy = worldToScreen(0, els.ceiling.y, size, ppm, center).y;
    ctx.save();
    ctx.strokeStyle = "rgba(71,85,105,0.9)";
    ctx.lineWidth = 2;
    ctx.beginPath();
    ctx.moveTo(0, sy);
    ctx.lineTo(size.w, sy);
    ctx.stroke();
    // 斜线阴影，和地面区分开
    ctx.strokeStyle = "rgba(71,85,105,0.35)";
    ctx.lineWidth = 1;
    for (let x = 0; x < size.w; x += 14) {
      ctx.beginPath();
      ctx.moveTo(x, sy);
      ctx.lineTo(x + 8, sy - 8);
      ctx.stroke();
    }
    ctx.fillStyle = "rgba(71,85,105,0.85)";
    ctx.font = "11px ui-monospace, Consolas, monospace";
    ctx.fillText(`天花板 y = ${els.ceiling.y.toFixed(2)} m`, 8, sy - 12);
    ctx.restore();
  }

  // ── 弹簧：折线 ──
  for (const s of els.springs) {
    const p1 = endpoint(s.a, s.ax, s.ay);
    const p2 = endpoint(s.b, s.ax, s.ay);
    if (!p1 || !p2) continue;

    const a = worldToScreen(p1.x, p1.y, size, ppm, center);
    const b = worldToScreen(p2.x, p2.y, size, ppm, center);
    const dx = b.x - a.x;
    const dy = b.y - a.y;
    const len = Math.hypot(dx, dy);
    if (len < 1) continue;

    const ux = dx / len;
    const uy = dy / len;
    const px = -uy;   // 法向
    const py = ux;
    const coils = 8;
    const amp = Math.min(10, Math.max(4, len / (coils * 2)));

    ctx.save();
    ctx.strokeStyle = "rgba(14,116,144,0.95)";
    ctx.lineWidth = 1.6;
    ctx.beginPath();
    ctx.moveTo(a.x, a.y);
    for (let i = 1; i < coils * 2; ++i) {
      const t = i / (coils * 2);
      const sgn = i % 2 === 0 ? 1 : -1;
      ctx.lineTo(
        a.x + dx * t + px * amp * sgn,
        a.y + dy * t + py * amp * sgn,
      );
    }
    ctx.lineTo(b.x, b.y);
    ctx.stroke();
    ctx.restore();
  }

  // ── 绳 / 杆 / 铰链 ──
  for (const c of els.constraints) {
    const p1 = endpoint(c.a, c.ax, c.ay);
    const p2 = endpoint(c.b, c.ax, c.ay);
    if (!p1 || !p2) continue;
    const a = worldToScreen(p1.x, p1.y, size, ppm, center);
    const b = worldToScreen(p2.x, p2.y, size, ppm, center);

    ctx.save();
    if (c.kind === 2) {
      // 铰链：小圆点（约束长度≈0 时两端重合）
      ctx.fillStyle = "rgba(180,83,9,0.95)";
      ctx.beginPath();
      ctx.arc(a.x, a.y, 4, 0, Math.PI * 2);
      ctx.fill();
      ctx.strokeStyle = "rgba(180,83,9,0.5)";
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.arc(a.x, a.y, 7, 0, Math.PI * 2);
      ctx.stroke();
    } else if (c.kind === 1) {
      // 杆：粗实线
      ctx.strokeStyle = "rgba(71,85,105,0.95)";
      ctx.lineWidth = 3.5;
      ctx.beginPath();
      ctx.moveTo(a.x, a.y);
      ctx.lineTo(b.x, b.y);
      ctx.stroke();
    } else {
      // 绳：细线
      ctx.strokeStyle = "rgba(120,113,108,0.85)";
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.moveTo(a.x, a.y);
      ctx.lineTo(b.x, b.y);
      ctx.stroke();
    }
    ctx.restore();
  }

  // ── 滑轮：圆 + 两段绳 ──
  for (const p of els.pulleys) {
    const pa = endpoint(p.a, 0, 0);
    const pb = endpoint(p.b, p.bx, p.by);
    if (!pa || !pb) continue;

    const c = worldToScreen(p.cx, p.cy, size, ppm, center);
    const sa = worldToScreen(pa.x, pa.y, size, ppm, center);
    const sb = worldToScreen(pb.x, pb.y, size, ppm, center);

    ctx.save();
    ctx.strokeStyle = "rgba(120,113,108,0.85)";
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(sa.x, sa.y);
    ctx.lineTo(c.x, c.y);
    ctx.lineTo(sb.x, sb.y);
    ctx.stroke();

    ctx.fillStyle = "rgba(226,232,240,1)";
    ctx.strokeStyle = "rgba(71,85,105,0.95)";
    ctx.lineWidth = 1.8;
    const r = Math.max(5, p.radius * ppm);
    ctx.beginPath();
    ctx.arc(c.x, c.y, r, 0, Math.PI * 2);
    ctx.fill();
    ctx.stroke();
    // 轴心
    ctx.fillStyle = "rgba(71,85,105,0.95)";
    ctx.beginPath();
    ctx.arc(c.x, c.y, 2, 0, Math.PI * 2);
    ctx.fill();
    ctx.restore();
  }
}

function drawVelocity(
  ctx: CanvasRenderingContext2D,
  b: BodySnapshot,
  size: Size,
  ppm: number,
  center: Point,
): void {
  const p = worldToScreen(b.x, b.y, size, ppm, center);
  const mag = Math.hypot(b.vx, b.vy);
  if (mag < 1e-9) return;

  const lenPx = Math.min(mag * PX_PER_MPS, MAX_ARROW_PX);
  arrow(ctx, p.x, p.y, (b.vx / mag) * lenPx, -(b.vy / mag) * lenPx, COLORS.velocity, 1.8);
}

/**
 * 受力分析箭头。
 *
 * 缩放规则：以**本次最大的力**为基准，最长不超过 96 px。
 * 用固定比例会出问题 —— 重力 98 N 时摩擦 1 N 的箭头只有 1 px，看不见；
 * 而按最大值归一化后，力的**相对大小**仍然一目了然，这正是受力图要表达的。
 */
function drawForces(
  ctx: CanvasRenderingContext2D,
  b: BodySnapshot,
  size: Size,
  ppm: number,
  center: Point,
): void {
  const forces = b.forces ?? [];
  if (forces.length === 0) return;

  let maxMag = 0;
  for (const f of forces) maxMag = Math.max(maxMag, f.magnitude);
  if (maxMag <= 0) return;

  const p = worldToScreen(b.x, b.y, size, ppm, center);
  const scale = 96 / maxMag;

  for (const f of forces) {
    const dx = f.fx * scale;
    const dy = -f.fy * scale; // 世界 y 向上 → 屏幕 y 向下
    if (Math.hypot(dx, dy) < 2) continue;
    const color = forceColor(f.name);
    arrow(ctx, p.x, p.y, dx, dy, color, 2.2);
    labelAt(ctx, f.label, p.x + dx, p.y + dy, color);
  }

  // 合力：虚线，容易与分力区分
  if (b.net && b.net.magnitude > 1e-9) {
    const dx = b.net.x * scale;
    const dy = -b.net.y * scale;
    ctx.save();
    ctx.setLineDash([5, 4]);
    arrow(ctx, p.x, p.y, dx, dy, COLORS.forceNet, 2.2);
    ctx.restore();
    labelAt(ctx, "合力 ΣF", p.x + dx, p.y + dy, COLORS.forceNet);
  }

  // 地面接触标记（支持力从接触点画出才对，这里简化为质心出发并标注）
  if (b.grounded) {
    const half = b.shape === "box" ? (b.halfH ?? 0.5) : (b.radius ?? 0.5);
    const bottom = worldToScreen(b.x, b.y - half, size, ppm, center);
    ctx.fillStyle = COLORS.forceNormal;
    ctx.beginPath();
    ctx.arc(bottom.x, bottom.y, 3, 0, Math.PI * 2);
    ctx.fill();
  }
}

function forceColor(name: string): string {
  switch (name) {
    case "gravity":
      return COLORS.forceGravity;
    case "normal":
      return COLORS.forceNormal;
    case "friction":
      return COLORS.forceFriction;
    case "drag":
      return COLORS.forceDrag;
    case "spring":
      return COLORS.forceSpring;
    case "constraint":
      return COLORS.forceConstraint;
    case "contact":
      return COLORS.forceContact;
    default:
      return COLORS.label;
  }
}

function labelAt(
  ctx: CanvasRenderingContext2D,
  text: string,
  x: number,
  y: number,
  color: string,
): void {
  if (!text) return;
  ctx.font = "11px -apple-system, 'Microsoft YaHei', sans-serif";
  const w = ctx.measureText(text).width;
  // 靠右边缘时把标签往左推，避免被裁掉
  const px = Math.min(x + 6, ctx.canvas.clientWidth - w - 6);
  ctx.fillStyle = "rgba(255,255,255,0.82)";
  ctx.fillRect(px - 3, y - 12, w + 6, 15);
  ctx.fillStyle = color;
  ctx.fillText(text, px, y - 1);
}

function arrow(
  ctx: CanvasRenderingContext2D,
  x0: number,
  y0: number,
  dx: number,
  dy: number,
  color: string,
  width: number,
): void {
  const ex = x0 + dx;
  const ey = y0 + dy;

  ctx.strokeStyle = color;
  ctx.fillStyle = color;
  ctx.lineWidth = width;
  ctx.beginPath();
  ctx.moveTo(x0, y0);
  ctx.lineTo(ex, ey);
  ctx.stroke();

  const ang = Math.atan2(dy, dx);
  const head = Math.max(6, Math.min(10, 4 + width * 2));
  ctx.beginPath();
  ctx.moveTo(ex, ey);
  ctx.lineTo(ex - head * Math.cos(ang - 0.42), ey - head * Math.sin(ang - 0.42));
  ctx.lineTo(ex - head * Math.cos(ang + 0.42), ey - head * Math.sin(ang + 0.42));
  ctx.closePath();
  ctx.fill();
}

function hitTest(
  px: number,
  py: number,
  bodies: BodySnapshot[],
  size: Size,
  ppm: number,
  center: Point,
): number | null {
  // 从后往前测：后画的在上层，符合视觉直觉
  for (let i = bodies.length - 1; i >= 0; i--) {
    const b = bodies[i];
    const p = worldToScreen(b.x, b.y, size, ppm, center);
    // 拾取半径按**形状**取：圆用 radius，盒与三角形都用外接圆半径 hypot(hw,hh)
    // （三角形的三个顶点到中心的最大距离正好也是它）。
    // 早先这里对"非盒"一律用 radius，而三角形从不设置 radius，
    // 于是拾取半径恒为 0.5 m —— 大三角形只有正中一小块能点中，
    // 表现出来的现象就是"三角形拖不动"。
    const r =
      b.shape === "circle"
        ? (b.radius ?? 0.5) * ppm
        : Math.hypot(b.halfW ?? 0.5, b.halfH ?? 0.5) * ppm;
    const tol = Math.max(r, 9);
    if (Math.hypot(px - p.x, py - p.y) <= tol) return b.id;
  }
  return null;
}

/** 取"好看"的步长：1/2/5 × 10^n。 */
function niceStep(raw: number): number {
  const exp = Math.floor(Math.log10(Math.max(raw, 1e-9)));
  const base = Math.pow(10, exp);
  const n = raw / base;
  const mult = n <= 1 ? 1 : n <= 2 ? 2 : n <= 5 ? 5 : 10;
  return mult * base;
}

function formatStep(step: number): string {
  if (step >= 1) return String(Math.round(step));
  return step.toFixed(Math.max(0, -Math.floor(Math.log10(step))));
}
