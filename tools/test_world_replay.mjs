import {readFileSync} from "node:fs";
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
    if(url.hostname!=="localhost")return route.abort();
    const path=url.pathname==="/"?"/index.html":url.pathname;
    const file=new URL((path.startsWith("/data/")?"..":"../web")+path,import.meta.url);
    return route.fulfill({path:fileURLToPath(file)}).catch(()=>route.abort());
  });
  await page.goto(local?"http://127.0.0.1:8080/?demo":"http://localhost/?demo");
  if (!local) {
    const library=page.locator(".demo-library");
    await library.locator(".watch:enabled").waitFor();
    assert.equal(await library.locator(".folder-bar span").textContent(),"Demos");
    assert.match(await library.locator(".demo-detail b").textContent(),/团队占点赛/);
    assert.ok(await library.locator("canvas").isVisible());
    await library.locator(".watch").click();
    await page.waitForSelector("#replay.ready");
    await page.locator(".replay-open").click();
    await library.locator(".watch:enabled").waitFor();
    const choose=page.waitForEvent("filechooser");
    await library.locator(".import").click();
    await (await choose).setFiles({name:"world-1-17770000000000000.fbtdemo",mimeType:"application/octet-stream",
      buffer:readFileSync(new URL("../web/assets/control.jsonl",import.meta.url))});
    await library.getByText("录制时间").waitFor();
    await page.reload();
    await library.getByText("录制时间").waitFor();
    assert.equal(await library.locator(".demo-list button").count(),1);
    await library.locator(".folder-bar button").click();
    await library.locator(".watch:enabled").waitFor();
    // Use a real, structured-cloneable directory handle without opening an OS dialog.
    await page.evaluate(async()=>{
      const root=await navigator.storage.getDirectory();
      const dir=await root.getDirectoryHandle("Fixtures",{create:true});
      const source=await (await fetch("/assets/control.jsonl")).blob();
      for (const name of ["second.fbtdemo","first.fbtdemo","ignore.txt"]) {
        const handle=await dir.getFileHandle(name,{create:true});
        await source.stream().pipeTo(await handle.createWritable());
      }
      window.showDirectoryPicker=async()=>dir;
    });
    await library.locator(".choose").click();
    await library.getByText("Fixtures",{exact:true}).waitFor();
    await library.locator(".watch:enabled").waitFor();
    assert.equal(await library.locator(".demo-list button").count(),2);
    await library.locator(".demo-list button").last().click();
    await library.locator(".watch:enabled").waitFor();
    await page.reload();
    await library.getByText("Fixtures",{exact:true}).waitFor();
    await library.locator(".watch:enabled").waitFor();
    await library.locator(".builtin").click();
    await library.getByText("录制时间").waitFor();
  }
  // A fractional camera and diagonal flips must not expose the ground between water cells.
  assert.equal(await page.evaluate(async()=>{
    const {buildWaterTiles,drawWater}=await import("/src/water_surface.js");
    const waterTiles=buildWaterTiles([{ref:{firstgid:1},tileset:{tiles:[{id:0,image:"water_c_1.svg"}]}}]);
    const ctx=new OffscreenCanvas(400,240).getContext("2d");
    ctx.scale(1.25,1.25);
    const tiles=Array.from({length:24},(_,i)=>1|((i%8)<<29));
    const map={tileWidth:128,tileHeight:128,width:6,height:4,waterTiles,
      renderLayers:[{tiles,width:6,height:4,opacity:1}]};
    for (const offset of [.3,1.2,3.75]) {
      ctx.clearRect(0,0,320,192);
      drawWater(ctx,map,{x:-offset,y:-.67},.736,320,192,offset*100);
      const data=ctx.getImageData(0,0,400,240).data;
      for(let i=3;i<data.length;i+=4) if(data[i]<250) return false;
    }
    return true;
  }),true);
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
  const markerRows = process.argv[2]
    ? readFileSync(process.argv[2],"utf8").split(/\r?\n/).filter(line=>line.startsWith("[2,")).map(line=>JSON.parse(line))
    : records.filter(row=>row[0]===2);
  assert.ok(markerRows.length, "the replay fixture must have a seek marker");
  const lastMarker = markerRows.at(-1)[1] - 1;
  assert.equal(await range.inputValue(),String(lastMarker));
  await page.keyboard.press("ArrowLeft");
  assert.equal(await range.inputValue(),String(lastMarker - 1));
  await page.click('[data-action=play]');
  await page.waitForFunction(t=>Number(document.querySelector("#replay input[type=range]").value)>=t,lastMarker);
  await page.click('[data-action=play]');
  assert.equal(await page.evaluate(async()=>{
    const {state}=await import("/src/app_context.js");
    return !!state.map && state.entities.size>0 && !state.authenticated && !state.ws;
  }),true);
  // Exercise the same world-space trail on a v2 curved flight. A manual
  // seek must discard the old actor even if id and generation are unchanged.
  const arc = [["FBT",2,0,"1","garden",131072,131072,[]]];
  for (let i=0;i<80;i++) {
    const angle=i*.14;
    arc.push([1,Number(!i),.05,[i ? null : [[],[]],[]],
      [0,"1",1,6,0,1,1,10752,10752,36,55,0,1,
        [1,0,0,Math.min(1.3,i*.05),null,[],null,null,null,[[77,1,0]]]],
      [1,"2",2,176,1,11,1,10752+230*Math.sin(angle),10752-230*Math.cos(angle),10,2,angle,1,
        [1,0,0,Math.min(1,i/30),[2,0,0,0,0,0],[],[0,"1",0],null,null,[]]]]);
  }
  arc.push([3,80]);
  await input.setInputFiles(upload(arc));
  await page.waitForFunction(()=>document.querySelector("#replay input[type=range]").max==="79");
  await page.click('[data-action=play]');
  await page.waitForFunction(async()=>{
    const {state}=await import("/src/app_context.js");
    const count=state.entities.get(1)?.missileTrail?.count;
    return count>1 && count<=16 && state.entities.get(1)?.snapshot.runtimeValue>=1;
  },null,{timeout:6000});
  assert.equal(await page.evaluate(async()=>{
    const {state}=await import("/src/app_context.js");
    return state.entities.get(1)?.particleBurstNextAt ?? null;
  }), null, "guided missiles use their trail without a second rarity emitter");
  await page.keyboard.press("ArrowLeft");
  await page.waitForFunction(async()=>{
    const {state}=await import("/src/app_context.js");
    return state.entities.get(1)?.missileTrail?.count===1;
  },null,{timeout:3000});
  await input.setInputFiles(upload(records.slice(0,-1)));
  await page.waitForFunction(()=>document.querySelector("#demoTitle").textContent.includes("Invalid"));
  await input.setInputFiles(upload([["FBT",1,0,"1","../invalid",131072,131072,[]],...records.slice(1)]));
  await page.waitForFunction(()=>document.querySelector("#demoTitle").textContent.includes("名称无效"));
  assert.deepEqual(errors,[]);assert.deepEqual(sockets,[]);
  console.log("PASS native client playback, charge feedback, trail reset, seek and connection isolation");
} finally {await browser.close()}
