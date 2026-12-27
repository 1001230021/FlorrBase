import "./world_demo_codec.js";
import {createReplayLibrary} from "./replay_library.js";

// Replay rows carry a wire type (including the petal offset) and raw HP.
// No network baseline, simulated input, account data or invented slot layout.
export function syncReplayEntities(entities, rows, flagDead, release) {
  for (const [id, actor] of entities) {
    const row = rows.get(id);
    if (!row || row[1] !== actor.snapshot.entityGeneration || row[3] !== actor.snapshot.entityType) {
      release(id);
      entities.delete(id);
    }
  }
  for (const [id, row] of rows) {
    const [,generation,,type,,rarity,team,x,y,radius,hp,angle,flags] = row;
    if (!type) continue;
    let actor = entities.get(id);
    if (!actor) {
      const pos = {x,y};
      actor = {
        snapshot: {entityId:id, entityGeneration:generation, entityType:type, name:"", pos,
          primarySlots:[], states:[], hallucinations:[], shieldPercent:0},
        renderPos:{x,y}, renderAngle:angle, snapshotVelocity:{x:0,y:0}, motionBlend:0,
        playerPrimarySlotRarity:0, dying:false, deathAge:0, hurtFlashAge:Infinity,
        hurtFlashReadyAt:0, bloodSacrificeSweeps:[],
      };
      entities.set(id,actor);
    }
    const snap = actor.snapshot;
    actor.snapshotMove = Math.hypot(x-snap.pos.x,y-snap.pos.y);
    snap.pos.x=x; snap.pos.y=y;
    actor.renderAngle = snap.angle = angle;
    snap.flags = flags & 2 ? flagDead : 0;
    snap.hpPercent = flags & 2 ? 0 : 1;
    snap.team=team; snap.radius=radius; snap.rarity=rarity;
    actor.renderPos.x=x; actor.renderPos.y=y;
    actor.replayHealth=hp;
    const visual=row[13];
    if (visual && actor.visual!==visual) {
      actor.visual=visual;
      const [health,shield,bits,runtime,p,states,owner,segment,pallid,slots]=visual;
      snap.hpPercent=health; snap.shieldPercent=shield; snap.flags=bits;
      snap.runtimeValue=runtime ?? undefined;
      snap.presentation=p && {action:p[0],variant:p[1],sequence:p[2],elapsed:p[3],duration:p[4],aimAngle:p[5]};
      snap.states=states.map(([type,rarity,value])=>({type,rarity,value}));
      snap.owner=owner && {entityId:owner[0],entityGeneration:owner[1]};
      snap.segment=segment && {rootId:segment[0],rootGeneration:segment[1],index:segment[2]};
      snap.pallid=pallid && {plane:pallid[0],phase:pallid[1],detachment:pallid[2]/255};
      snap.primarySlots=slots.map(([petalType,rarity,visualType,...copies])=>({
        petalType,rarity,visualType,copies:copies.map(([state,progress,visual])=>({state,loading:state===1,progress:progress/255,visual}))
      }));
      if(row[2]===4) snap.dropPetalType=team;
    }
  }
}

// Interpolate only the visual pose. Never mutate decoded rows or cross a reuse/teleport.
export function interpolateReplay(actors, next, alpha) {
  if (!next) return;
  for (const [id,actor] of actors) {
    const row=next.get(id), snap=actor.snapshot;
    if (!row || row[1]!==snap.entityGeneration || row[3]!==snap.entityType) continue;
    const dx=row[7]-snap.pos.x, dy=row[8]-snap.pos.y;
    if (dx*dx+dy*dy>512*512) continue;
    actor.renderPos.x=snap.pos.x+dx*alpha;
    actor.renderPos.y=snap.pos.y+dy*alpha;
    const angle=row[11]-snap.angle;
    actor.renderAngle=snap.angle+Math.atan2(Math.sin(angle),Math.cos(angle))*alpha;
  }
}

export function startWorldReplay({canvas,state,loadMap,worldScale,flagDead,playerFlowerType,drawMenuBackdrop,release,reset,draw,applyTerrain,hit}) {
  const panel = document.createElement("section");
  panel.id="replay";
  panel.innerHTML=`
    <div class="replay-status">
      <strong>录像回放</strong>
      <span id="demoTitle"></span>
      <output></output>
    </div>
    <button class="replay-open">录像库</button>
    <input type="file" hidden accept=".fbtdemo">
    <a class="replay-exit" href="./" title="返回主菜单" aria-label="返回主菜单"></a>
    <div class="replay-deck">
      <div class="replay-track">
        <input type="range" min="0" max="0" value="0" aria-label="录像进度">
        <nav aria-label="时间标记"></nav>
      </div>
      <button data-action="back" aria-label="上一帧" title="上一帧 (←)"></button>
      <button data-action="play" title="播放 / 暂停 (空格)">播放</button>
      <button data-action="next" aria-label="下一帧" title="下一帧 (→)"></button>
      <span id="demoTime"></span>
      <select aria-label="播放速度">
        ${[0.25,0.5,1,2,4].map(n=>'<option '+(n===1?'selected':'')+'>'+n+'×</option>').join("")}
      </select>
      <button data-action="home" title="回到现场" aria-label="回到现场"></button>
    </div>`;
  document.body.append(panel);
  const find = selector=>panel.querySelector(selector);
  const file=find('[type=file]'), range=find('[type=range]'), title=find("#demoTitle");
  const play=find('[data-action=play]'), speed=find("select"), info=find("output");
  let tape=null, tick=0, clock=0, last=0, running=false, follow=null, drag=null;
  let previousInfo="", previousTerrain=null;
  state.ownerEntityId=-1;
  state.renderViewZoomPercent=state.viewZoomPercent=100;
  state.deathViewFactor=1;
  const open=find(".replay-open");

  const stop=()=>{running=false;play.textContent="播放";play.classList.remove("playing")};
  const format=seconds=>Math.floor(seconds/60)+":"+String(Math.floor(seconds%60)).padStart(2,"0");
  function clear() {
    for (const id of state.entities.keys()) release(id);
    state.entities.clear();
    reset();
  }
  function home() {
    if (!tape) return;
    const actor=[...state.entities.values()].find(e=>e.snapshot.entityType===playerFlowerType)
      || state.entities.values().next().value;
    follow=null;
    state.camera.x=actor?.renderPos.x ?? tape.width/2;
    state.camera.y=actor?.renderPos.y ?? tape.height/2;
    state.viewRadius=1150;
  }
  function seek(target,manual=true) {
    if (!tape) return;
    const next=Math.min(tape.times.length-1,Math.max(0,target));
    if (manual) {stop();clock=tape.times[next]}
    if (manual) clear();
    const first=manual ? next : Math.max(tick+1,next-20);
    for(let i=first;i<=next;i++) {
      tape.seek(i);
      if (tape.hits.length) hit(tape.hits,tape.times[i]);
    }
    if (previousTerrain!==tape.terrain) {
      applyTerrain(tape.terrain,previousTerrain);
      previousTerrain=tape.terrain;
    }
    tick=next;
    syncReplayEntities(state.entities,tape.seek(tick),flagDead,release);
    range.value=tick;
    range.style.setProperty("--progress",100*tick/Math.max(1,tape.times.length-1)+"%");
    const time=format(tape.times[tick])+" / "+format(tape.duration);
    if (find("#demoTime").textContent!==time) find("#demoTime").textContent=time;
  }
  function toggle(){
    if (!tape) return;
    if (running) return stop();
    if (tick===tape.times.length-1) seek(0);
    running=true; last=performance.now(); play.textContent="暂停"; play.classList.add("playing");
  }
  async function loadRecording(input,cover) {
    panel.classList.remove("ready");
    open.disabled=file.disabled=true; file.value="";
    stop(); clear(); previousTerrain=null; tape=null; follow=null;
    range.value=0; range.max=0; find("#demoTime").textContent="";
    previousInfo=""; info.textContent="";
    canvas.getContext("2d").clearRect(0,0,state.canvasWidth,state.canvasHeight);
    find("nav").replaceChildren();
    title.textContent="正在读取录像…";
    try {
      if (input.size>134217792) throw Error("录像超过大小限制");
      const data=openWorldDemo(await input.text());
      if (!/^[A-Za-z0-9_-]+$/.test(data.name)) throw Error("地图名称无效");
      const map=await loadMap(data.name,{showLoading:false,freshInstance:true});
      if (!map || map.width*map.tileWidth!==data.width || map.height*map.tileHeight!==data.height)
        throw Error("本地地图缺失或尺寸不符，请使用离线播放器");
      tape=data;
      if (!cover) panel.classList.add("ready");
      title.textContent=data.name[0].toUpperCase()+data.name.slice(1)+"  ·  世界 "+data.world+"  ·  "+data.times.length+" 帧";
      range.max=data.times.length-1;
      for (const marker of data.markers) {
        const b=document.createElement("button");
        b.title="跳至 "+data.times[marker].toFixed(2)+" 秒";
        b.setAttribute("aria-label",b.title);
        b.style.left=100*marker/Math.max(1,data.times.length-1)+"%";
        b.onclick=()=>seek(marker);
        find("nav").append(b);
      }
      if (cover) {
        const sample=Math.min(data.times.length-1,data.markers[0] ?? Math.floor(data.times.length*.4));
        seek(sample);home();
        draw(clock,performance.now());
        const ratio=Math.min(canvas.width/cover.width,canvas.height/cover.height);
        const w=cover.width*ratio,h=cover.height*ratio;
        cover.getContext("2d").drawImage(canvas,(canvas.width-w)/2,(canvas.height-h)/2,w,h,0,0,cover.width,cover.height);
      }
      seek(0);home();
      return data;
    } catch(error) {
      tape=null;
      if (cover) throw error;
      title.textContent=error.message;
      info.textContent="请选择有效的 .fbtdemo 文件";
    } finally {open.disabled=file.disabled=false}
  };
  const library=createReplayLibrary(panel,()=>file.click(),loadRecording,()=>{
    if (!tape) return;
    panel.classList.add("ready");
    toggle();
  },format);
  open.onclick=()=>{
    stop();
    panel.classList.remove("ready");
    library.reopen();
  };
  file.onchange=async()=>{
    const input=file.files[0];
    if (!input) return;
    library.cancel();
    await loadRecording(input);
    if (!tape) panel.querySelector(".demo-cover span").textContent=title.textContent;
  };
  play.onclick=toggle;
  find('[data-action=back]').onclick=()=>seek(tick-1);
  find('[data-action=next]').onclick=()=>seek(tick+1);
  find('[data-action=home]').onclick=home;
  range.oninput=()=>seek(+range.value);
  window.addEventListener("keydown",e=>{
    if (e.target===speed || e.ctrlKey || e.metaKey || !panel.classList.contains("ready") || !tape) return;
    e.stopImmediatePropagation();
    if (!["Space","ArrowLeft","ArrowRight"].includes(e.code)) return;
    e.preventDefault();
    if (e.code==="Space") toggle(); else seek(tick+(e.code==="ArrowLeft"?-1:1));
  },true);
  canvas.addEventListener("wheel",e=>{
    e.preventDefault(); e.stopImmediatePropagation();
    state.viewRadius=Math.max(120,Math.min(4800,state.viewRadius*Math.exp(e.deltaY*.001)));
  },{capture:true,passive:false});
  canvas.addEventListener("pointerdown",e=>{
    canvas.setPointerCapture(e.pointerId);
    drag={x:e.clientX,y:e.clientY,cx:state.camera.x,cy:state.camera.y};
  });
  canvas.addEventListener("pointermove",e=>{
    if (!drag) return;
    follow=null;
    state.camera.x=drag.cx-(e.clientX-drag.x)/worldScale();
    state.camera.y=drag.cy-(e.clientY-drag.y)/worldScale();
  });
  canvas.addEventListener("pointercancel",()=>drag=null);
  canvas.addEventListener("pointerup",e=>{
    if (drag && Math.hypot(e.clientX-drag.x,e.clientY-drag.y)<5) {
      follow=null;
      let best=Infinity;
      const scale=worldScale();
      for (const actor of state.entities.values()) {
        const {pos,radius,entityId,entityGeneration}=actor.snapshot;
        const dist=Math.hypot((pos.x-state.camera.x)*scale+state.canvasWidth/2-e.offsetX,
          (pos.y-state.camera.y)*scale+state.canvasHeight/2-e.offsetY);
        if (dist<best && dist<=Math.max(10,radius*scale)) {best=dist;follow={entityId,entityGeneration}}
      }
    }
    drag=null;
  });
  function frame(now) {
    if (!tape || !panel.classList.contains("ready")) drawMenuBackdrop(now);
    else {
      if (running) {
        clock+=Math.max(0,now-last)*.001*parseFloat(speed.value);
        let next=tick;
        while (tape.times[next+1]<=clock) next++;
        if (next!==tick) seek(next,false);
        if (clock>=tape.duration) stop();
      }
      const end=tape.times[tick+1] ?? tape.duration;
      const time=Math.min(clock,end);
      if (time>tape.times[tick]) interpolateReplay(state.entities,tape.preview(tick),
        (time-tape.times[tick])/(end-tape.times[tick]));
      const actor=follow && state.entities.get(follow.entityId);
      if (actor && actor.snapshot.entityGeneration===follow.entityGeneration)
        Object.assign(state.camera,actor.renderPos);
      else follow=null;
      const description="帧 "+(tick+1)+"　"+state.entities.size+" 个实体　"+
        (follow?"#"+follow.entityId+"  HP "+actor.replayHealth.toFixed(1):"自由视角");
      if (description!==previousInfo) info.textContent=previousInfo=description;
      draw(time,now);
    }
    last=now;
    requestAnimationFrame(frame);
  }
  requestAnimationFrame(frame);
}
