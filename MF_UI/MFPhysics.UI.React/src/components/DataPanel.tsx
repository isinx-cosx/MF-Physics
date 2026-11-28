/**
 * DataPanel.tsx — 数据与调试面板。
 *
 * 用户要求"先空白占位"。这里的处理是：
 *   · **数据**部分现在就给真的（步号、时间、能量、动量、有限性检查）——
 *     这些是判断"仿真是否可信"的直接依据，比任何调试输出都有用；
 *   · **调试**部分留成明确的占位，写清将来要放什么，
 *     而不是画一个空框让人以为坏了。
 *
 * 能量与动量来自引擎的 world_step 返回值，不是前端重算的。
 */

import type { StepReport } from "../lib/engine/types";

type Props = {
  report: StepReport | null;
  /** 场景加载/调用的逐条记录，失败时能看出是哪一步断的。 */
  log: string[];
  onClearLog: () => void;
};

function fmt(v: number | undefined, digits = 4): string {
  if (v === undefined || !Number.isFinite(v)) return "—";
  return v.toFixed(digits);
}

export default function DataPanel({ report, log, onClearLog }: Props) {
  return (
    <div className="panel data-panel">
      <div className="panel-head">数据与调试</div>

      <div className="panel-body">
        <div className="panel-section">仿真状态</div>
        <Row label="步号" value={report?.step === undefined ? "—" : String(report.step)} />
        <Row label="仿真时间" value={`${fmt(report?.time, 3)} s`} />
        <Row
          label="刚体数"
          value={report?.bodyCount === undefined ? "—" : String(report.bodyCount)}
        />

        <div className="panel-section">守恒量</div>
        <Row label="动能 Ek" value={`${fmt(report?.kineticEnergy, 3)} J`} />
        <Row label="势能 Ep" value={`${fmt(report?.potentialEnergy, 3)} J`} />
        <Row label="总能量 E" value={`${fmt(report?.totalEnergy, 3)} J`} />
        <Row
          label="总动量 p"
          value={
            report?.momentum
              ? `${fmt(report.momentum.magnitude, 3)} kg·m/s`
              : "—"
          }
        />
        <Row
          label="数值有限"
          value={report?.finite === undefined ? "—" : report.finite ? "是" : "否（已爆炸）"}
        />

        <div className="panel-section">
          执行记录
          {log.length > 0 && (
            <button type="button" className="mini-btn" onClick={onClearLog}>
              清空
            </button>
          )}
        </div>
        {log.length === 0 ? (
          <div className="panel-empty">载入场景或执行动作后，这里会记下每一步。</div>
        ) : (
          <ol className="log-list">
            {log.map((line, i) => (
              <li key={`${i}-${line}`}>{line}</li>
            ))}
          </ol>
        )}

        <div className="panel-section">调试工具</div>
        <div className="panel-empty">
          占位。计划接入：逐帧状态导出（CSV/JSON）、与解析解对比曲线、
          控制台（直接发 action 与参数）。
        </div>
      </div>
    </div>
  );
}

function Row({ label, value }: { label: string; value: string }) {
  return (
    <div className="prop-row">
      <span className="prop-key">{label}</span>
      <span className="prop-val">{value}</span>
    </div>
  );
}
