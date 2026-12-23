// Tauri doesn't have a Node.js server to do proper SSR
// so we use adapter-static with a fallback to index.html to put the site in SPA mode
// See: https://svelte.dev/docs/kit/single-page-apps
// See: https://v2.tauri.app/start/frontend/sveltekit/ for more info
import { readFileSync } from "node:fs";
import adapter from "@sveltejs/adapter-static";
import { vitePreprocess } from "@sveltejs/vite-plugin-svelte";

/** @type {import('@sveltejs/kit').Config} */
const config = {
  preprocess: vitePreprocess(),
  kit: {
    adapter: adapter({
      fallback: "index.html",
    }),
    // GitHub Pages serves the web app under the repository name
    paths: { base: process.env.BASE_PATH ?? "" },
    // the time of the build by default, taken once for the page and once for its code: when the two differed, the app
    // opened to an empty window
    version: { name: JSON.parse(readFileSync(new URL("package.json", import.meta.url), "utf8")).version },
  },
};

export default config;
