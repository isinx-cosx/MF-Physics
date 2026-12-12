/**
 * Motion3DPage.tsx — 三维运动的入口页。
 *
 * 这一页**既不画三维、也不控制三维**。
 *
 * 为什么把原来的按钮和计算逻辑全删了：
 *   · 三维画面与它的侧边栏控件现在都在独立进程 mf-view3d.exe 里
 *     （加球 / 加棱柱 / 播放 / 单步 / 帧率 / 相机，全在那边）；
 *   · 这里再留一套按钮就成了**两个控制台管同一个世界**：
 *     用户在网页点了"加球"，独立窗口里看不到这一下，
 *     只会觉得其中一个坏了；
 *   · 页面职责收敛为一件：解释为什么单独开窗口，并把它拉起来。
 *
 * 所以这里**没有任何 engineCall** —— 打开窗口走宿主对象 mf.Open3DWindow()。
 */

import { useState } from "react";

import { open3DWindow } from "../lib/bridge";
import PageShell from "./PageShell";

export default function Motion3DPage() {
  const [hint, setHint] = useState<string | null>(null);

  return (
    <PageShell
      title="三维运动"
      subtitle="画面在独立窗口 mf-view3d.exe 里；这一页只负责说明与启动。"
    >
      <article className="page-article">
        <h2>为什么三维画面要单独开一个窗口</h2>

        <p>
          这一页不画三维。三维画面由另一个程序 <code>mf-view3d.exe</code> 绘制，
          加物体、播放、单步也都在那个窗口的侧边栏里。点下面的按钮启动它。
        </p>

        <p>
          <button
            type="button"
            className="page-btn page-btn-primary"
            onClick={() => {
              const env = open3DWindow();
              setHint(
                env.isError
                  ? `启动失败：${String(env.value)}`
                  : "已启动三维窗口（不做单实例去重，点两次会有两个）",
              );
            }}
          >
            打开三维窗口
          </button>
          {hint && <span className="page-article-note"> {hint}</span>}
        </p>

        <h3>一、WebView2 与原生画面无法可靠叠加</h3>
        <p>
          主界面是网页（WebView2），三维视口是 Direct3D 画面。
          Windows 里这两者属于不同的呈现路径，业界称为
          <strong>airspace（空域）问题</strong>：原生窗口无法保证叠在
          网页元素之上或之下，滚动、缩放、切换标签时会出现闪烁、被遮挡、错位。
        </p>
        <p>
          我们试过把 D3D11 子窗口嵌进网页：画面能出来，但必须每几帧强制置顶，
          否则会被 WebView2 盖掉；一旦网页重绘，又要把窗口抬起来 ——
          这不是稳定的做法。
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
          三维画面本来就是 GPU 直出，让它待在自己的窗口里，
          比塞进网页再想办法对齐，代价小得多。
        </p>
      </article>
    </PageShell>
  );
}
