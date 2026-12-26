import assert from "node:assert/strict";
import {fileURLToPath} from "node:url";
import {chromium} from "../build/render-qa/node_modules/playwright-core/index.mjs";

const browser=await chromium.launch({headless:true,executablePath:
  process.env.FLORRBT_BROWSER_EXECUTABLE || "C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe"});
try {
  const page=await browser.newPage({viewport:{width:1080,height:690}});
  const errors=[],sockets=[];
  page.on("pageerror",e=>{console.log(e.message);errors.push(e.message)});
  page.on("websocket",ws=>sockets.push(ws.url()));
  const local=process.env.FBT_REPLAY_LOCAL==="1";
  if(!local) await page.route("**/*",async route=>{
    const url=new URL(route.request().url());
    if(url.hostname!=="replay.local")return route.abort();
    const path=url.pathname==="/"?"/index.html":url.pathname;
    const file=new URL((path.startsWith("/data/")?"..":"../web")+path,import.meta.url);
    return route.fulfill({path:fileURLToPath(file)}).catch(()=>route.abort());
  });
  await page.goto(local?"http://127.0.0.1:8080/?demo":"http://replay.local/?demo");
  const input=page.locator("#replay input[type=file]");
  // The browser-only job does not build the server. Exercise a player and
  // a visible Basic petal, then recycle its ID across a keyframe.
  const records=[["FBT",1,0,"1","garden",131072,131072,[]]];
  for(let i=0;i<220;i++) {
    records.push([1,Number(i%100===0),.05,
      [0,"1",1,6,0,1,1,10752,10752,36,55,0,1],
      [1,i<100?"2":"3",2,101,1,1,1,10872+i,10752,18,5,0,1]]);
    if(i===39 || i===149) records.push([2,i+1]);
  }
  records.push([3,220]);
  const upload=(rows)=>({name:"test.fbtdemo",mimeType:"application/octet-stream",
    buffer:Buffer.from(rows.map(x=>JSON.stringify(x)).join("\n")+"\n")});
  await input.setInputFiles(process.argv[2] || upload(records),{timeout:15000});
  await page.waitForFunction(()=>document.querySelector("#demoTitle")?.textContent.includes("帧"),null,{timeout:15000})
    .catch(async e=>{console.log(await page.locator("#demoTitle").textContent());throw e});
  await page.waitForTimeout(800);
  console.log(await page.locator("#replay output").textContent());
  if(process.argv[3])await page.screenshot({path:process.argv[3]});
  await page.locator("#game").click({position:{x:540,y:345}});
  await page.waitForFunction(()=>document.querySelector("#replay output").textContent.includes("#0"),null,{timeout:3000});
  const range=page.locator("#replay input[type=range]");
  await page.locator("#replay nav button").last().click();
  assert.equal(await range.inputValue(),"149");
  await page.keyboard.press("ArrowLeft");
  assert.equal(await range.inputValue(),"148");
  await page.click('[data-action=play]');
  await page.waitForFunction(()=>Number(document.querySelector("#replay input[type=range]").value)>148);
  await page.click('[data-action=play]');
  assert.equal(await page.evaluate(async()=>{
    const {state}=await import("/src/app_context.js");
    return !!state.map && state.entities.size>0 && !state.authenticated && !state.ws;
  }),true);
  await input.setInputFiles(upload(records.slice(0,-1)));
  await page.waitForFunction(()=>document.querySelector("#demoTitle").textContent.includes("Invalid"));
  await input.setInputFiles(upload([["FBT",1,0,"1","../invalid",131072,131072,[]],...records.slice(1)]));
  await page.waitForFunction(()=>document.querySelector("#demoTitle").textContent.includes("名称无效"));
  assert.deepEqual(errors,[]);assert.deepEqual(sockets,[]);
  console.log("PASS native client playback, seek and connection isolation");
} finally {await browser.close()}
