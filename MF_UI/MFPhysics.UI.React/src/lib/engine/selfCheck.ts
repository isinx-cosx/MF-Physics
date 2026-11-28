/**
 * selfCheck.ts — 启动时与引擎对账。
 *
 * 做三件事：
 *   1. 探一次 `list_functions`，拿到引擎**真实**注册的 action 集合；
 *   2. 探一次 `physics_info`，拿到版本与单位约定；
 *   3. 把 `engineMap.MODES` 里每个 fn 拿去比对，算出"界面有、引擎无"的清单。
 *
 * 这个对账是整个界面可信度的基础：没有它，缺失的 action 只会表现为
 * "点了没反应"，用户无法区分"引擎没实现"和"程序卡住了"。
 */

import { bridgeAvailable, engineCall, isUsable } from "../bridge";
import { MODES } from "./engineMap";
import type { ModeSpec } from "./engineMap";
import { asFunctionList, asPhysicsInfo } from "./types";
import type { PhysicsInfo } from "./types";

export type EngineStatus = {
  /** 宿主桥是否注入。false 通常意味着在用浏览器调试 UI。 */
  bridge: boolean;
  /** 桥可用且 list_functions 成功。 */
  reachable: boolean;
  /** 引擎真实注册的 action 集合。 */
  functions: Set<string>;
  /** 引擎自报的 action 数量（与 functions.size 不一致说明清单被截断）。 */
  actionCount: number;
  info: PhysicsInfo | null;
  /** 一条给用户看的总体说明。 */
  message: string;
};

/** 界面上引用、但引擎尚未注册的 fn（去重后按字典序）。 */
export function missingFunctions(status: EngineStatus): string[] {
  const missing = new Set<string>();
  for (const m of MODES) {
    for (const fn of m.requires) {
      if (!status.functions.has(fn)) missing.add(fn);
    }
  }
  return [...missing].sort();
}

/**
 * 某个模式当前是否可用。
 *
 * 判据是**引擎真的注册了它需要的全部 action**，而不是"界面上有这个选项"。
 * scenario 模式需要的是一组 world_* —— 缺任何一个都不可用：
 * 半套初始条件会摆出一个物理上讲不通的局面（比如有物体但没有地面）。
 *
 * 桥不可达时一律不可用 —— 但那是环境状态，界面上要说明清楚，
 * 不能让人以为自己写错了参数。
 */
export function modeReady(status: EngineStatus, mode: ModeSpec): boolean {
  if (!status.reachable) return false;
  return mode.requires.every((fn) => status.functions.has(fn));
}

/** 单看某个 action 是否可用（给时间轴这类非模式控件用）。 */
export function fnReady(status: EngineStatus, fn: string): boolean {
  return status.reachable && status.functions.has(fn);
}

/** 兼容旧调用名：只判一个 fn。 */
export function modeAvailable(status: EngineStatus, fn: string): boolean {
  return fnReady(status, fn);
}

/** 探测引擎状态。同步执行 —— 桥调用本身就是同步的。 */
export function probeEngine(): EngineStatus {
  if (!bridgeAvailable()) {
    return {
      bridge: false,
      reachable: false,
      functions: new Set<string>(),
      actionCount: 0,
      info: null,
      message: "引擎桥未注入（浏览器调试模式）",
    };
  }

  const listEnv = engineCall("list_functions", {});
  if (!isUsable(listEnv)) {
    const why = typeof listEnv.value === "string" ? listEnv.value : "未知原因";
    return {
      bridge: true,
      reachable: false,
      functions: new Set<string>(),
      actionCount: 0,
      info: null,
      message: `引擎不可达：${why}`,
    };
  }

  const list = asFunctionList(listEnv.value);
  if (!list) {
    return {
      bridge: true,
      reachable: false,
      functions: new Set<string>(),
      actionCount: 0,
      info: null,
      message: "list_functions 返回的形状无法识别",
    };
  }

  const infoEnv = engineCall("physics_info", {});
  const info = isUsable(infoEnv) ? asPhysicsInfo(infoEnv.value) : null;

  // count 与数组长度不一致 → 清单可能被截断，必须显式提示而不是装作正常
  const truncated = list.count !== list.functions.length;
  const message = truncated
    ? `引擎可达，但清单长度不一致（count=${list.count}，实收 ${list.functions.length}）`
    : `引擎可达 · ${info?.version ?? "版本未知"} · ${list.functions.length} 个 action`;

  return {
    bridge: true,
    reachable: true,
    functions: new Set(list.functions),
    actionCount: list.functions.length,
    info,
    message,
  };
}
