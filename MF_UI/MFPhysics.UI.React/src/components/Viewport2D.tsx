/**
 * Viewport2D.tsx — 二维物理视口。
 *
 * 为什么用 Canvas 而不是 SVG：
 *   物理视口每帧**全量重绘**。SVG 要靠 DOM 节点 diff 更新，几百个刚体时
 *   节点树比较的开销会超过物理计算本身；Canvas 是同步的一次绘制，
 *   成本与物体数线性相关且完全可控。
 *
 * 坐标约定（必须与引擎一致）：
 *   世界坐标：x 向右、y 向上、单位米。
 *   屏幕坐标：x 向右、y 向下、单位 CSS 像素。
 *   所以 y 必须翻转 —— 只在一个地方翻（worldToScreen），别在别处再翻一次。
 */

import { useCallback, useEffect, useRef, useState } from "react";
import type { BodySnapshot, WorldSnapshot } from "../lib/engine/types";

type Props = {
  snapshot: WorldSnapshot;
  selectedId: number | null;
  onSelect: (id: number | null) => void;
  showVelocity: boolean;
};

const MIN_PPM = 4; // 每米最少像素（缩小极限）
const MAX_PPM = 400; // 每米最多像素（放大极限）
const BASE_PPM = 60;
/** 速度箭头：1 m/s 对应多少像素。固定比例而非自适应，才能一眼看出快慢变化。 */
const PX_PER_MPS = 18;
const MAX_ARROW_PX = 160;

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
  empty: "#94a3b8",
};

export default function Viewport2D({
  snapshot,
  selectedId,
  onSelect,
  showVelocity,
}: Props) {
  const wrapRef = useRef<HTMLDivElement | null>(null);
  const canvasRef = useRef<HTMLCanvasElement | null>(null);

  const [size, setSize] = useState({ w: 0, h: 0 });
  /** 每米像素数。 */
  const [ppm, setPpm] = useState(BASE_PPM);
  /** 视口中心对应的世界坐标。 */
  const [center, setCenter] = useState({ x: 0, y: 0 });

  const dragRef = useRef<{ px: number; py: number; cx: number; cy: number } | null>(
    null,
  );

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
    // 之后所有坐标都按 CSS 像素算，DPR 只在这里处理一次
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);

    drawScene(ctx, size, ppm, center, snapshot, selectedId, showVelocity);
  }, [size, ppm, center, snapshot, selectedId, showVelocity]);

  // ── 缩放：以光标位置为锚点 ───────────────────────────────────────────────
  const onWheel = useCallback(
    (e: React.WheelEvent<HTMLCanvasElement>) => {
      e.preventDefault();
      const canvas = canvasRef.current;
      if (!canvas) return;
      const rect = canvas.getBoundingClientRect();
      const px = e.clientX - rect.left;
      const py = e.clientY - rect.top;

      // 缩放前该像素对应的世界坐标
      const before = screenToWorld(px, py, size, ppm, center);
      const factor = e.deltaY < 0 ? 1.15 : 1 / 1.15;
      const next = clamp(ppm * factor, MIN_PPM, MAX_PPM);
      if (next === ppm) return;

      // 缩放后要让同一个世界坐标仍落在同一个像素上 → 反解新的 center
      const cx = before.x - (px - size.w / 2) / next;
      const cy = before.y + (py - size.h / 2) / next;

      setPpm(next);
      setCenter({ x: cx, y: cy });
    },
    [size, ppm, center],
  );

  // ── 拖拽平移 ────────────────────────────────────────────────────────────
  const onPointerDown = useCallback(
    (e: React.PointerEvent<HTMLCanvasElement>) => {
      (e.target as HTMLCanvasElement).setPointerCapture(e.pointerId);
      dragRef.current = { px: e.clientX, py: e.clientY, cx: center.x, cy: center.y };
    },
    [center],
  );

  const onPointerMove = useCallback(
    (e: React.PointerEvent<HTMLCanvasElement>) => {
      const d = dragRef.current;
      if (!d) return;
      const dxPx = e.clientX - d.px;
      const dyPx = e.clientY - d.py;
      setCenter({
        x: d.cx - dxPx / ppm,
        y: d.cy + dyPx / ppm,
      });
    },
    [ppm],
  );

  const onPointerUp = useCallback(
    (e: React.PointerEvent<HTMLCanvasElement>) => {
      const d = dragRef.current;
      dragRef.current = null;
      if (!d) return;
      // 位移很小按"点击"处理，否则是平移手势
      const moved = Math.abs(e.clientX - d.px) + Math.abs(e.clientY - d.py);
      if (moved > 4) return;

      const canvas = canvasRef.current;
      if (!canvas) return;
      const rect = canvas.getBoundingClientRect();
      const hit = hitTest(
        e.clientX - rect.left,
        e.clientY - rect.top,
        snapshot,
        size,
        ppm,
        center,
      );
      onSelect(hit);
    },
    [snapshot, size, ppm, center, onSelect],
  );

  const resetView = useCallback(() => {
    setPpm(BASE_PPM);
    setCenter({ x: 0, y: 0 });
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
      />
      <div className="viewport-hud">
        <span>{ppm.toFixed(0)} px/m</span>
        <span>
          中心 ({center.x.toFixed(1)}, {center.y.toFixed(1)}) m
        </span>
        <button type="button" onClick={resetView}>
          复位视图
        </button>
      </div>
      {snapshot.bodies.length === 0 && (
        <div className="viewport-empty">
          <strong>场景为空</strong>
          <span>引擎尚未提供 world_* 动作（Phase 1.2）。</span>
          <span>左侧「引擎诊断 → 函数清单」可核对当前真实可用的动作。</span>
        </div>
      )}
    </div>
  );
}

// ── 坐标变换（y 只在这里翻转一次）──────────────────────────────────────────

type Size = { w: number; h: number };
type Point = { x: number; y: number };

function worldToScreen(
  wx: number,
  wy: number,
  size: Size,
  ppm: number,
  center: Point,
): Point {
  return {
    x: (wx - center.x) * ppm + size.w / 2,
    y: size.h / 2 - (wy - center.y) * ppm,
  };
}

function screenToWorld(
  px: number,
  py: number,
  size: Size,
  ppm: number,
  center: Point,
): Point {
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
  snapshot: WorldSnapshot,
  selectedId: number | null,
  showVelocity: boolean,
): void {
  ctx.fillStyle = COLORS.bg;
  ctx.fillRect(0, 0, size.w, size.h);

  const x0 = center.x - size.w / (2 * ppm);
  const x1 = center.x + size.w / (2 * ppm);
  const y0 = center.y - size.h / (2 * ppm);
  const y1 = center.y + size.h / (2 * ppm);

  drawGrid(ctx, size, ppm, x0, x1, y0, y1);
  drawAxes(ctx, size, ppm, center);

  for (const b of snapshot.bodies) {
    drawBody(ctx, b, size, ppm, center, b.id === selectedId);
    if (showVelocity && (b.vx !== 0 || b.vy !== 0)) {
      drawVelocity(ctx, b, size, ppm, center);
    }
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
  // 网格间距按缩放自适应：保证相邻线至少 40 px，否则线会挤成一片实色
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

  // 每 5 格一条略深的线，给比例感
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

  // 比例尺文字
  ctx.fillStyle = COLORS.label;
  ctx.font = "11px ui-monospace, SFMono-Regular, Consolas, monospace";
  ctx.fillText(`网格 ${formatStep(step)} m`, 10, size.h - 10);
}

function drawAxes(
  ctx: CanvasRenderingContext2D,
  size: Size,
  ppm: number,
  center: Point,
): void {
  ctx.strokeStyle = COLORS.axis;
  ctx.lineWidth = 1.5;
  ctx.beginPath();
  // x 轴（世界 y = 0）
  const yAtZero = size.h / 2 + center.y * ppm;
  if (yAtZero >= 0 && yAtZero <= size.h) {
    ctx.moveTo(0, Math.round(yAtZero) + 0.5);
    ctx.lineTo(size.w, Math.round(yAtZero) + 0.5);
  }
  // y 轴（世界 x = 0）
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

  if (b.shape === "box") {
    const w = (b.halfW ?? 0.5) * 2 * ppm;
    const h = (b.halfH ?? 0.5) * 2 * ppm;
    ctx.fillRect(-w / 2, -h / 2, w, h);
  } else {
    const r = Math.max(2, (b.radius ?? 0.5) * ppm);
    ctx.beginPath();
    ctx.arc(0, 0, r, 0, Math.PI * 2);
    ctx.fill();
  }

  ctx.globalAlpha = 1;
  ctx.lineWidth = selected ? 2.5 : 1.2;
  ctx.strokeStyle = selected ? COLORS.bodySelected : "rgba(15,23,42,0.45)";
  ctx.stroke();
  ctx.restore();

  // 静止刚体标注 id，方便与属性面板对上
  if (selected) {
    ctx.fillStyle = COLORS.label;
    ctx.font = "11px ui-monospace, Consolas, monospace";
    ctx.fillText(`#${b.id}`, p.x + 8, p.y - 8);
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
  const ux = b.vx / mag;
  const uy = b.vy / mag;
  // 屏幕 y 向下 → vy 取负
  const ex = p.x + ux * lenPx;
  const ey = p.y - uy * lenPx;

  ctx.strokeStyle = COLORS.velocity;
  ctx.fillStyle = COLORS.velocity;
  ctx.lineWidth = 1.8;
  ctx.beginPath();
  ctx.moveTo(p.x, p.y);
  ctx.lineTo(ex, ey);
  ctx.stroke();

  // 箭头
  const ang = Math.atan2(ey - p.y, ex - p.x);
  const head = 7;
  ctx.beginPath();
  ctx.moveTo(ex, ey);
  ctx.lineTo(ex - head * Math.cos(ang - 0.4), ey - head * Math.sin(ang - 0.4));
  ctx.lineTo(ex - head * Math.cos(ang + 0.4), ey - head * Math.sin(ang + 0.4));
  ctx.closePath();
  ctx.fill();
}

function hitTest(
  px: number,
  py: number,
  snapshot: WorldSnapshot,
  size: Size,
  ppm: number,
  center: Point,
): number | null {
  // 从后往前测：后画的在上层，符合视觉直觉
  for (let i = snapshot.bodies.length - 1; i >= 0; i--) {
    const b = snapshot.bodies[i];
    const p = worldToScreen(b.x, b.y, size, ppm, center);
    const r =
      b.shape === "box"
        ? Math.hypot(b.halfW ?? 0.5, b.halfH ?? 0.5) * ppm
        : (b.radius ?? 0.5) * ppm;
    const tol = Math.max(r, 8);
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
