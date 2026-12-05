/**
 * FunctionListPage.tsx — 函数清单页。
 *
 * 数据来自引擎的 list_functions，**不在前端写死**。
 * 前端写死清单的后果是：引擎加了 action，界面还显示旧的，
 * 而且没人会发现 —— 这正是 engineMap.ts 要与 list_functions 对账的原因。
 */

import { useCallback, useEffect, useMemo, useState } from "react";

import { engineCall, errorText } from "../lib/bridge";
import PageShell from "./PageShell";

type Props = { onClose: () => void };

/** 从引擎返回里取出函数名数组；形状不符时给出空表而不是崩。 */
function parseFunctions(value: unknown): string[] {
  if (!value || typeof value !== "object") return [];
  const raw = (value as Record<string, unknown>).functions;
  if (!Array.isArray(raw)) return [];
  return raw.filter((v): v is string => typeof v === "string");
}

export default function FunctionListPage({ onClose }: Props) {
  const [names, setNames] = useState<string[]>([]);
  const [error, setError] = useState<string | null>(null);
  const [query, setQuery] = useState("");
  const [selected, setSelected] = useState<string | null>(null);
  const [exists, setExists] = useState<boolean | null>(null);

  const load = useCallback(() => {
    const env = engineCall("list_functions", {});
    if (env.isError) {
      setError(errorText(env));
      setNames([]);
      return;
    }
    setError(null);
    setNames(parseFunctions(env.value));
  }, []);

  useEffect(() => {
    load();
  }, [load]);

  // 选中一项时问引擎"它真的在吗"。
  // 这一步不是为了好看：list_functions 有名字、function_exists 为 false
  // 是真实存在过的故障（注册器被链接器丢弃），必须能当场看出来。
  useEffect(() => {
    if (!selected) {
      setExists(null);
      return;
    }
    const env = engineCall("function_exists", { name: selected });
    setExists(!env.isError && env.value === true);
  }, [selected]);

  const filtered = useMemo(() => {
    const q = query.trim().toLowerCase();
    if (!q) return names;
    return names.filter((n) => n.toLowerCase().includes(q));
  }, [names, query]);

  return (
    <PageShell
      title="函数清单"
      subtitle="引擎已注册的全部 action —— 界面据此判断哪些模式可用。"
      onClose={onClose}
      toolbar={
        <>
          <input
            className="page-search"
            type="search"
            placeholder="搜索函数名…"
            value={query}
            onChange={(e) => setQuery(e.target.value)}
          />
          <span className="page-count">
            {filtered.length} / {names.length}
          </span>
          <button type="button" className="page-btn" onClick={load}>
            重新读取
          </button>
        </>
      }
    >
      {error && <div className="page-error">读取失败：{error}</div>}

      {!error && names.length === 0 && (
        <div className="page-empty">引擎未返回任何函数。先确认引擎已加载。</div>
      )}

      {names.length > 0 && (
        <table className="page-table">
          <thead>
            <tr>
              <th style={{ width: 48 }}>#</th>
              <th>函数名</th>
              <th style={{ width: 120 }}>存在性</th>
            </tr>
          </thead>
          <tbody>
            {filtered.map((n, i) => (
              <tr
                key={n}
                className={n === selected ? "is-selected" : ""}
                onClick={() => setSelected(n)}
              >
                <td className="num">{i + 1}</td>
                <td className="mono">{n}</td>
                <td>
                  {n === selected
                    ? exists === null
                      ? "查询中…"
                      : exists
                        ? "✓ 存在"
                        : "✗ 未找到"
                    : ""}
                </td>
              </tr>
            ))}
          </tbody>
        </table>
      )}
    </PageShell>
  );
}
