/**
 * Timeline.tsx — 播放控制。
 *
 * 关键约束（来自 docs/ARCHITECTURE.md §7）：
 *   前端的 requestAnimationFrame **只决定"什么时候发下一次 world_step"**，
 *   绝不用它的时间戳驱动物理。物理步长由这里选择的 dt 决定，
 *   引擎按 substeps 细分。否则帧率波动会直接变成物理时间波动，
 *   同一个场景在同一台机器上跑两次结果不同 —— 可复现性就没了。
 */

type Props = {
  playing: boolean;
  /** 引擎是否提供 world_step。false 时整条工具栏置灰并说明原因。 */
  enabled: boolean;
  disabledReason: string;
  dt: number;
  substeps: number;
  speed: number;
  onTogglePlay: () => void;
  onStepOnce: () => void;
  onReset: () => void;
  onDtChange: (v: number) => void;
  onSubstepsChange: (v: number) => void;
  onSpeedChange: (v: number) => void;
  /** 引擎返回的步序号与累计时间。 */
  stepIndex?: number;
  simTime?: number;
};

const SPEEDS = [0.25, 0.5, 1, 2, 4];

export default function Timeline({
  playing,
  enabled,
  disabledReason,
  dt,
  substeps,
  speed,
  onTogglePlay,
  onStepOnce,
  onReset,
  onDtChange,
  onSubstepsChange,
  onSpeedChange,
  stepIndex,
  simTime,
}: Props) {
  return (
    <div className={`timeline${enabled ? "" : " is-disabled"}`}>
      <div className="timeline-controls">
        <button
          type="button"
          className="btn btn-primary"
          onClick={onTogglePlay}
          disabled={!enabled}
          title={enabled ? (playing ? "暂停" : "播放") : disabledReason}
        >
          {playing ? "⏸ 暂停" : "▶ 播放"}
        </button>
        <button
          type="button"
          className="btn"
          onClick={onStepOnce}
          disabled={!enabled || playing}
          title={enabled ? "推进一个固定步长" : disabledReason}
        >
          单步
        </button>
        <button type="button" className="btn" onClick={onReset} disabled={!enabled}>
          重置
        </button>
      </div>

      <div className="timeline-field">
        <label htmlFor="tl-dt">步长 dt</label>
        <input
          id="tl-dt"
          type="number"
          min={0.001}
          max={0.05}
          step={0.001}
          value={dt}
          disabled={!enabled || playing}
          onChange={(e) => onDtChange(Number(e.target.value))}
        />
        <span className="unit">秒</span>
      </div>

      <div className="timeline-field">
        <label htmlFor="tl-sub">子步</label>
        <input
          id="tl-sub"
          type="number"
          min={1}
          max={64}
          step={1}
          value={substeps}
          disabled={!enabled || playing}
          onChange={(e) => onSubstepsChange(Number(e.target.value))}
        />
      </div>

      <div className="timeline-field">
        <label htmlFor="tl-speed">倍速</label>
        <select
          id="tl-speed"
          value={speed}
          disabled={!enabled}
          onChange={(e) => onSpeedChange(Number(e.target.value))}
        >
          {SPEEDS.map((s) => (
            <option key={s} value={s}>
              {s}×
            </option>
          ))}
        </select>
      </div>

      <div className="timeline-readout">
        <span>
          步号 <strong>{stepIndex ?? "—"}</strong>
        </span>
        <span>
          仿真时间 <strong>{simTime === undefined ? "—" : simTime.toFixed(3)}</strong> 秒
        </span>
      </div>

      {!enabled && <div className="timeline-note">{disabledReason}</div>}
    </div>
  );
}
