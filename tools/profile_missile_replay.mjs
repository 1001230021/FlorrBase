// Offline render benchmark. Only the test page receives the instrumentation.
// The replay supplies entity poses and slot snapshots. No server or account.
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {fileURLToPath} from "node:url";
import {chromium} from "../build/render-qa/node_modules/playwright-core/index.mjs";

const demo = process.argv[2] || "artifacts/test-demos/missile-load.fbtdemo";
const throttle = Number(process.argv[3] || 1);
assert.ok(throttle >= 1 && throttle <= 20);
const browser = await chromium.launch({headless:true, executablePath:
  process.env.FLORRBT_BROWSER_EXECUTABLE || "C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe"});
try {
  const page = await browser.newPage({viewport:{width:1920,height:900}});
  const session = await page.context().newCDPSession(page);
  const errors = [];
  page.on("pageerror", error => errors.push(error.message));
  page.on("websocket", () => errors.push("Unexpected network connection"));
  await page.route("**/*", route => {
    const url = new URL(route.request().url());
    if (url.hostname !== "replay.local") return route.abort();
    const path = url.pathname === "/" ? "/index.html" : url.pathname;
    const file = new URL((path.startsWith("/data/") ? ".." : "../web") + path, import.meta.url);
    if (path !== "/src/game.js")
      return route.fulfill({path:fileURLToPath(file)}).catch(() => route.abort());

    // Use normal scene passes instead of the inspection renderer. The replay
    // lacks an account inventory, so initialize the bar from the first frame.
    const source = readFileSync(process.env.FBT_PROFILE_GAME || file, "utf8").replaceAll("\r", "");
    const code = source
      .replace("if (replayMode) return;\n  if (sceneOccluded()", "if (sceneOccluded()")
      .replace("  updateOwnerSlotMotionVisuals();", `
        const startSlots = performance.now();
        updateOwnerSlotMotionVisuals();
        benchPhaseTimes.set("slots", (benchPhaseTimes.get("slots") || 0) + performance.now() - startSlots);`)
      .replace("draw(seconds, now) {", `draw(seconds, now) {
        const owner = state.entities.get(0)?.snapshot;
        if (!owner) return;
        if (!window.sample) {
          state.authenticated = true;
          state.ownerEntityId = 0;
          document.querySelector("#slotsPanel").style.setProperty("display","block","important");
          document.querySelector("#slotsPanel").classList.remove("hidden");
          benchPhaseTimes = new Map();
          window.sample = {times:[], costs:[], phases:benchPhaseTimes};
        }
        const sample = window.sample;
        const started = performance.now();
        if (owner.primarySlots !== sample.slots) {
          syncOwnerSlotsFromSnapshot(owner, now);
          state.ownerStateLoaded = true;
          sample.slots = owner.primarySlots;
        }
        drawScene(now);
        sample.times.push(now);
        sample.costs.push(performance.now() - started);
        return;`);
    return route.fulfill({body:code,contentType:"text/javascript"});
  });
  await page.goto("http://replay.local/?demo");
  await page.locator("#replay input[type=file]").setInputFiles(demo);
  await page.waitForFunction(() => window.sample?.times.length > 30 && window.sample.phases.has("slots"));
  await page.waitForTimeout(1000);
  assert.equal(await page.locator("#primarySlots > .slot:visible").count(), 10);
  assert.equal(await page.locator("#replay input[type=range]").getAttribute("max"), "399");
  await session.send("Performance.enable");
  await session.send("Emulation.setCPUThrottlingRate", {rate:throttle});
  const metrics = async () => Object.fromEntries((await session.send("Performance.getMetrics")).metrics.map(m=>[m.name,m.value]));
  const before = await metrics();
  await page.evaluate(() => {
    window.sample.times.length = window.sample.costs.length = 0;
    window.sample.phases.clear();
    document.querySelector('[data-action=play]').click();
  });
  await page.waitForFunction(() => document.querySelector("#replay input[type=range]").value === "399",
    null, {timeout:45000});
  const after = await metrics();
  const summary = await page.evaluate(() => {
    const {times, costs, phases} = window.sample;
    const gaps = times.slice(1).map((t,i)=>t-times[i]);
    const p95 = values => values.sort((a,b)=>a-b)[Math.ceil(values.length*.95)-1];
    const round = x => +x.toFixed(3);
    const avg = sum => round(sum/times.length);
    return {frames:times.length, fps:round(1000*gaps.length/(times.at(-1)-times[0])),
      frameGapP95:round(p95(gaps)), gapsOver33ms:gaps.filter(t=>t>33.33).length,
      drawMean:avg(costs.reduce((a,b)=>a+b)), drawP95:round(p95(costs)),
      phaseMean:Object.fromEntries([...phases].map(([name,sum])=>[name,avg(sum)]))};
  });
  assert.deepEqual(errors, []);
  assert.ok(summary.phaseMean.petals > 0 && summary.phaseMean.owner > 0);
  console.log(JSON.stringify({throttle, layouts:after.LayoutCount-before.LayoutCount,...summary},null,2));
} finally {
  await browser.close();
}
