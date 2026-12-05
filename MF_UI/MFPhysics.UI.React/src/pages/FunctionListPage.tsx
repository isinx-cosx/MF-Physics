/**
 * FunctionListPage.tsx — 函数清单（只读，形态对齐数学项目的分类页）。
 *
 * 布局：左侧分类（带计数）+ 右侧函数列表 + 顶部搜索。
 * 与数学项目 MFMath.UI 的 views 一致 —— 那边也是按学科分类列函数。
 *
 * **本页不提供调用入口**：
 *   · 数据只来自 list_functions 这一个查询；
 *   · 不再逐行探测 function_exists，也不给任何"运行/传参"的按钮。
 *   · 想调 action 请回工作页 —— 那里有参数校验与错误信封。
 *
 * 为什么不在这里放一个"运行"按钮：这个页面是**查阅**用的。
 * 一旦能执行，就会出现"在这里跑成功了、回工作页又失败"的两套路径，
 * 而参数从哪来、错误怎么显示都会分叉。查阅与执行分开，是刻意的。
 */

import { useCallback, useEffect, useMemo, useState } from "react";

import { engineCall, errorText } from "../lib/bridge";
import PageShell from "./PageShell";

type Props = { onClose: () => void };

/** 从 list_functions 的返回里取出函数名；形状不符时返回空表而不是崩。 */
function parseFunctions(value: unknown): string[] {
  if (!value || typeof value !== "object") return [];
  const raw = (value as Record<string, unknown>).functions;
  if (!Array.isArray(raw)) return [];
  return raw.filter((v): v is string => typeof v === "string").sort();
}

/** 按名字前缀分组（world_ / physics_ / …）；没有下划线的归入「引擎」。 */
function groupOf(name: string): string {
  const i = name.indexOf("_");
  if (i <= 0) return "引擎";
  return name.slice(0, i);
}

const GROUP_LABELS: Record<string, string> = {
  world: "世界与世界状态",
  physics: "引擎信息",
  引擎: "引擎信息",
  function: "能力探测",
  list: "能力探测",
  scn: "场景",
};

export default function FunctionListPage({ onClose }: Props) {
  const [names, setNames] = useState<string[]>([]);
  const [error, setError] = useState<string | null>(null);
  const [query, setQuery] = useState("");
  const [activeGroup, setActiveGroup] = useState<string>("*");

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

  const groups = useMemo(() => {
    const map = new Map<string, string[]>();
    for (const n of names) {
      const g = groupOf(n);
      const bucket = map.get(g);
      if (bucket) bucket.push(n);
      else map.set(g, [n]);
    }
    return [...map.entries()].sort((a, b) => a[0].localeCompare(b[0]));
  }, [names]);

  const visible = useMemo(() => {
    const q = query.trim().toLowerCase();
    const base = activeGroup === "*" ? names : names.filter((n) => groupOf(n) === activeGroup);
    return q ? base.filter((n) => n.toLowerCase().includes(q)) : base;
  }, [names, query, activeGroup]);

  const label = (g: string) => GROUP_LABELS[g] ?? g;

  return (
    <PageShell
      title="函数清单"
      subtitle="引擎已注册的全部 action。本页只供查阅，不提供调用入口。"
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
            {visible.length} / {names.length} 个
          </span>
          <button type="button" className="page-btn" onClick={load}>
            重新读取
          </button>
          <span className="page-ro">只读</span>
        </>
      }
    >
      {error && <div className="page-error">读取失败：{error}</div>}

      {!error && names.length === 0 && (
        <div className="page-empty">引擎未返回任何函数。先确认引擎已加载。</div>
      )}

      {names.length > 0 && (
        <div className="page-split">
          <nav className="page-nav">
            <button
              type="button"
              className={`nav-item${activeGroup === "*" ? " is-active" : ""}`}
              onClick={() => setActiveGroup("*")}
            >
              <span>全部</span>
              <span className="nav-count">{names.length}</span>
            </button>
            {groups.map(([g, list]) => (
              <button
                key={g}
                type="button"
                className={`nav-item${activeGroup === g ? " is-active" : ""}`}
                onClick={() => setActiveGroup(g)}
                title={`${label(g)}（${g}_*）`}
              >
                <span>{label(g)}</span>
                <span className="nav-count">{list.length}</span>
              </button>
            ))}
          </nav>

          <div className="page-body">
            <table className="page-table">
              <thead>
                <tr>
                  <th style={{ width: 56 }}>#</th>
                  <th>函数名</th>
                </tr>
              </thead>
              <tbody>
                {visible.map((n, i) => (
                  <tr key={n}>
                    <td className="num">{i + 1}</td>
                    <td className="mono">{n}</td>
                  </tr>
                ))}
                {visible.length === 0 && (
                  <tr>
                    <td colSpan={2} className="page-empty">
                      没有匹配的函数。
                    </td>
                  </tr>
                )}
              </tbody>
            </table>
          </div>
        </div>
      )}
    </PageShell>
  );
}
