/**
 * EngineInfoPage.tsx — 引擎信息页。
 *
 * 引擎的 physics_info 返回的是**声明**（单位、坐标、确定性），
 * 这些是"契约"，不是"当下状态"。单独成页的意义在于：用户能一眼核对自己
 * 对单位的假设是否与引擎一致（例如角度是不是弧度）。
 */

import { useCallback, useEffect, useState } from "react";

import { engineCall, errorText } from "../lib/bridge";
import PageShell from "./PageShell";

type Props = { onClose: () => void };

type Row = { key: string; value: string };

/** 把任意返回摊平成"键 / 值"两列，嵌套对象压成 JSON 文本。 */
function flatten(value: unknown, prefix = ""): Row[] {
  if (value === null || value === undefined) return [];
  if (typeof value !== "object") {
    return [{ key: prefix || "(值)", value: String(value) }];
  }
  const out: Row[] = [];
  for (const [k, v] of Object.entries(value as Record<string, unknown>)) {
    const key = prefix ? `${prefix}.${k}` : k;
    if (v && typeof v === "object") {
      const nested = flatten(v, key);
      if (nested.length > 0) out.push(...nested);
      else out.push({ key, value: "{}" });
    } else {
      out.push({ key, value: String(v) });
    }
  }
  return out;
}

export default function EngineInfoPage({ onClose }: Props) {
  const [rows, setRows] = useState<Row[]>([]);
  const [error, setError] = useState<string | null>(null);
  const [actionCount, setActionCount] = useState<number | null>(null);

  const load = useCallback(() => {
    const env = engineCall("physics_info", {});
    if (env.isError) {
      setError(errorText(env));
      setRows([]);
      return;
    }
    setError(null);
    setRows(flatten(env.value));

    const list = engineCall("list_functions", {});
    if (!list.isError && list.value && typeof list.value === "object") {
      const raw = (list.value as Record<string, unknown>).functions;
      setActionCount(Array.isArray(raw) ? raw.length : null);
    }
  }, []);

  useEffect(() => {
    load();
  }, [load]);

  return (
    <PageShell
      title="引擎信息"
      subtitle="版本、单位约定、坐标系与确定性声明 —— 这些是契约，不是当下状态。"
      onClose={onClose}
      toolbar={
        <>
          {actionCount !== null && <span className="page-count">已注册 {actionCount} 个 action</span>}
          <button type="button" className="page-btn" onClick={load}>
            重新读取
          </button>
        </>
      }
    >
      {error && <div className="page-error">读取失败：{error}</div>}

      {!error && rows.length === 0 && <div className="page-empty">引擎未返回任何信息。</div>}

      {rows.length > 0 && (
        <table className="page-table">
          <thead>
            <tr>
              <th style={{ width: 260 }}>字段</th>
              <th>值</th>
            </tr>
          </thead>
          <tbody>
            {rows.map((r) => (
              <tr key={r.key}>
                <td className="mono">{r.key}</td>
                <td>{r.value}</td>
              </tr>
            ))}
          </tbody>
        </table>
      )}
    </PageShell>
  );
}
