import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { fileURLToPath } from "node:url";
import { chromium } from "../build/render-qa/node_modules/playwright-core/index.mjs";

const browser = await chromium.launch({ headless: true, executablePath:
  process.env.FLORRBT_BROWSER_EXECUTABLE || "C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe" });
try {
  const page = await browser.newPage({ viewport: { width: 840, height: 520 }, deviceScaleFactor: 2 });
  const errors = [];
  page.on("pageerror", e => errors.push(e.message));
  await page.route("**/*", async route => {
    const url = new URL(route.request().url());
    if (url.hostname !== "frame.local") return route.abort();
    const file = new URL("../web" + (url.pathname === "/" ? "/index.html" : url.pathname), import.meta.url);
    if (url.pathname === "/src/game.js") {
      // Sample immediately after tick, before another animation frame can hide a blank canvas.
      const source = (await readFile(file, "utf8")).replace("function tick(now) {", `
        function tick(now) {
          const width = dom.canvas.width;
          runFrame(now);
          if (window.probe && width !== dom.canvas.width) {
            window.probe.push([width, dom.canvas.width, ctx.getImageData(20,20,1,1).data[3]]);
          }
        }
        function runFrame(now) {
      `).replace("noteRenderFrameCost(performance.now()", "noteRenderFrameCost(window.probe ? 50 : performance.now()");
      return route.fulfill({body:source, contentType:"application/javascript"});
    }
    return route.fulfill({path:fileURLToPath(file)}).catch(() => route.abort());
  });
  await page.goto("http://frame.local/");
  await page.evaluate(async () => {
    const {state} = await import("/src/app_context.js");
    state.renderScaleMode = "auto";
    state.adaptiveDpr = 2;
    (await import("/src/viewport.js")).resizeCanvas();
    window.probe = [];
  });
  await page.waitForFunction(() => window.probe.length > 0, null, {timeout:10000});
  const frames = await page.evaluate(() => window.probe);
  console.log({frames, errors});
  assert.deepEqual(errors, []);
  assert.ok(frames.every(([before, after, alpha]) => before > after && alpha === 255));
} finally { await browser.close(); }
