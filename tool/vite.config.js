import { readFileSync } from "node:fs";
import adapter from "@sveltejs/adapter-static";
import { sveltekit } from "@sveltejs/kit/vite";
import { defineConfig } from "vite";

const host = process.env.TAURI_DEV_HOST;

// https://vite.dev/config/
export default defineConfig(async () => ({
  plugins: [
    sveltekit({
      alias: { $lib: "src/lib" },
      // Tauri has no Node.js server: a static page, with index.html for every path
      adapter: adapter({ fallback: "index.html" }),
      // GitHub Pages serves the web app under the repository name
      paths: { base: /** @type {"" | `/${string}`} */ (process.env.BASE_PATH ?? "") },
      // the time of the build by default, taken once for the page and once for its code: when the two differed, the app
      // opened to an empty window
      version: { name: JSON.parse(readFileSync(new URL("package.json", import.meta.url), "utf8")).version },
    }),
  ],

  test: { setupFiles: ['src/lib/test-time.ts'] },

  // Vite options tailored for Tauri development and only applied in `tauri dev` or `tauri build`
  //
  // 1. prevent Vite from obscuring rust errors
  clearScreen: false,
  // 2. tauri expects a fixed port, fail if that port is not available
  server: {
    port: 1420,
    strictPort: true,
    host: host || false,
    hmr: host
      ? {
          protocol: "ws",
          host,
          port: 1421,
        }
      : undefined,
    watch: {
      // 3. tell Vite to ignore watching `src-tauri`
      ignored: ["**/src-tauri/**"],
    },
  },
}));
