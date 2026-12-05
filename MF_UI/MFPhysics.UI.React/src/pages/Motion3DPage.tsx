/**
 * Motion3DPage.tsx — 三维运动的说明页。
 *
 * 为什么这里没有 3D 画面：三维视口是**宿主的原生 D3D11 子窗口**，
 * 画在 WebView 右侧（见 host 的 src/render3d.rs）。网页这一侧
 * 无法把原生画面贴进来 —— Windows 上 WebView2 与原生子窗口不能叠加。
 *
 * 所以本页的职责是：说清楚三维现在支持什么、视口在哪、还缺什么。
 * 写清楚"缺什么"比假装完整更重要 —— 用户会以为是自己没找到按钮。
 */

import PageShell from "./PageShell";

const SUPPORTED = [
  { item: "球体", detail: "解析球-球、球-盒、球-地面碰撞" },
  { item: "棱柱（长方体）", detail: "OBB + SAT 面轴、顶点流形；盒-盒尚未接入" },
  { item: "地面 / 天花板", detail: "无限平面，法线 ±Y" },
];

const FORCES = [
  { item: "重力", detail: "G = m·g，恒定朝 -Y" },
  { item: "弹力", detail: "接触法向冲量折算的支持力 N ⊥ 接触面" },
  { item: "摩擦力", detail: "库仑锥内夹断，|f| ≤ μ·N，沿接触面切向" },
];

const TODO = [
  "WebView2 缩到左侧（现在原生视口压在网页右半边之上）",
  "引擎 world3d_* action：目前视口画的是硬编码测试场景",
  "鼠标输入路由：轨道旋转与射线拾取",
  "盒-盒碰撞接入（SAT 已实现，叠放仍有压穿 bug）",
];

export default function Motion3DPage() {
  return (
    <PageShell
      title="三维运动"
      subtitle="三维视口是宿主的原生 D3D11 子窗口，位于窗口右侧。"
    >
      <div className="page-split">
        <div className="page-body" style={{ padding: "16px 18px" }}>
          <h3 style={{ margin: "0 0 10px", fontSize: 14 }}>支持的形状</h3>
          <ul className="page-list">
            {SUPPORTED.map((s) => (
              <li key={s.item}>
                <b>{s.item}</b> —— {s.detail}
              </li>
            ))}
          </ul>

          <h3 style={{ margin: "18px 0 10px", fontSize: 14 }}>受力分析</h3>
          <ul className="page-list">
            {FORCES.map((f) => (
              <li key={f.item}>
                <b>{f.item}</b> —— {f.detail}
              </li>
            ))}
          </ul>
        </div>

        <div className="page-body" style={{ padding: "16px 18px" }}>
          <h3 style={{ margin: "0 0 10px", fontSize: 14 }}>还未完成</h3>
          <ul className="page-list">
            {TODO.map((t) => (
              <li key={t}>{t}</li>
            ))}
          </ul>
        </div>
      </div>
    </PageShell>
  );
}
