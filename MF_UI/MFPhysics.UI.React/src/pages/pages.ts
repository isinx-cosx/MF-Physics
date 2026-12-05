/**
 * pages.ts — 功能页注册表。
 *
 * 一个模式 id 对应一个整页组件。这里刻意保持**数据驱动**：
 * 新增一个功能页 = 往这张表里加一行，不需要动 App 的布局代码。
 */

import type { ComponentType } from "react";

import EngineInfoPage from "./EngineInfoPage";
import FunctionListPage from "./FunctionListPage";
import Motion3DPage from "./Motion3DPage";

/** 模式 id → 页面组件。没有登记的模式仍然走原来的工作页。 */
export const PAGE_BY_MODE: Record<string, ComponentType> = {
  list_functions: FunctionListPage,
  physics_info: EngineInfoPage,
  dim_space3d: Motion3DPage,
};

/** 工作页里"返回"时回到哪个模式。 */
export const DEFAULT_WORK_MODE = "scn_free_fall";
