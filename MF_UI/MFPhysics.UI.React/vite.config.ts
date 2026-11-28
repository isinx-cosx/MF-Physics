import { defineConfig } from "vite";
import react from "@vitejs/plugin-react";

/**
 * MF-Physics 桌面端界面构建配置。
 *
 * 这里**只** import 两个包，不碰 node: 内置模块 —— 原因见 tsconfig.json 的注释：
 * 没有 @types/node，一旦引入 node:url 做路径别名，类型检查就会有一条必红。
 *
 * base: "./" 是硬要求。宿主通过 WebView2 虚拟主机（或 file://）加载 dist/，
 * 绝对路径 "/assets/..." 在这些加载方式下会 404，表现为**整页白屏**。
 */
export default defineConfig({
  plugins: [react()],
  base: "./",
  server: {
    host: "127.0.0.1",
    port: 5173,
    strictPort: true,
    // 监听排除构建产物：dist/ 在 build 时会被清空重建，
    // 让 watcher 去 watch 刚删又刚建的文件会命中 EBUSY 打崩 dev server。
    watch: { ignored: ["**/dist/**", "**/node_modules/**"] },
  },
  build: {
    outDir: "dist",
    emptyOutDir: true,
    // WebView2 (Chromium) 的版本由随系统分发的运行时决定，
    // 目标定在 chrome110 可以覆盖 Windows 10/11 上任何在役的 WebView2。
    target: "chrome110",
  },
});
