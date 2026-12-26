import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {readFileSync,mkdtempSync,rmSync} from "node:fs";
import {join,resolve} from "node:path";
import {tmpdir} from "node:os";
import {fileURLToPath} from "node:url";
import {syncReplayEntities,interpolateReplay} from "../../web/src/world_replay.js";

const dir=mkdtempSync(join(tmpdir(),"fbt-world-"));
try {
  execFileSync(process.execPath,[fileURLToPath(new URL("../demo/world.mjs",import.meta.url)),
    "sample",resolve(process.argv[2]),dir],{timeout:100000,windowsHide:true});
  const text=readFileSync(join(dir,"garden.fbtdemo"),"utf8");
  const demo=openWorldDemo(text);
  assert.equal(demo.version,2);
  assert.equal(demo.times.length,220);
  const missile=[...demo.seek(0).values()].find(row=>row[2]===2 && row[13][6]);
  assert.ok(missile && missile[13][6][0]===0);
  assert.equal(missile[13][4][0],2); // in-flight Magic Missile
  assert.ok(demo.preview(0));
  const actor={snapshot:{entityGeneration:"7",entityType:2,pos:{x:1,y:5},angle:3},renderPos:{}};
  const poses=new Map([[3,actor]]);
  const next=[3,"7",0,2,0,0,0,11,1,0,0,-3];
  const changes=new Map([[3,next]]);
  interpolateReplay(poses,changes,.5);
  assert.deepEqual(actor.renderPos,{x:6,y:3});
  assert.ok(Math.abs(actor.renderAngle-Math.PI)<1e-6);
  next[1]="8";
  interpolateReplay(poses,changes,1);
  next[1]="7"; next[7]=1000;
  interpolateReplay(poses,changes,1);
  assert.deepEqual(actor.renderPos,{x:6,y:3});
  for(const t of [3,4,5,6]) {
    demo.seek(t);
    assert.equal(demo.hits.filter(hit=>hit[0]===13).reduce((sum,h)=>sum+h[5],0),t===5?0:3);
  }
  demo.seek(101);
  assert.ok(demo.terrain[1].some(w=>w[0]===100 && w[2]===102));
  demo.seek(0);
  assert.equal(demo.terrain[1].length,0);
  assert.deepEqual(demo.markers,[39,149]);
  const snapshot=t=>[...demo.seek(t).values()].sort((a,b)=>a[0]-b[0]);
  const reference=demo.times.map((_,i)=>snapshot(i));
  assert.ok(reference[0].length>=14);
  assert.notDeepEqual(reference[0][0].slice(7,9),reference[39][0].slice(7,9));
  for(const i of [100,99,39,0,219,201,199,149,101,1])
    assert.deepEqual(snapshot(i),reference[i]);
  assert.throws(()=>demo.seek(220));
  assert.throws(()=>openWorldDemo(text.slice(0,-9)));
  assert.throws(()=>openWorldDemo(text.replace("[1,1,0.05","[1,0,0.05")));
  assert.throws(()=>openWorldDemo(text.replace("[2,40]","[2,41]")));
  const mini=rows=>[["FBT",1,0,"1","test",0,0,[]],...rows,[3,rows.length]]
    .map(r=>JSON.stringify(r)).join("\n")+"\n";
  const a=reference[0][0].slice(0,13), b=[...a]; b[1]="18446744073709551615";
  const reused=openWorldDemo(mini([[1,1,.05,a],[1,0,.05,[a[0]]],[1,0,.05,b]]));
  assert.equal(reused.seek(1).size,0);
  assert.equal(reused.seek(2).get(a[0])[1],b[1]);
  assert.equal(reused.seek(0).get(a[0])[1],a[1]);
  const actors=new Map(), released=[];
  const show=t=>syncReplayEntities(actors,reused.seek(t),8,id=>released.push(id));
  show(0);
  const first=actors.get(a[0]);
  show(2);
  assert.notEqual(actors.get(a[0]),first);
  assert.equal(actors.get(a[0]).snapshot.entityGeneration,b[1]);
  show(1);
  assert.equal(actors.size,0);
  assert.deepEqual(released,[a[0],a[0]]);
  const petal=[7,"2",2,101,1,1,2,35,45,12,0,0,2];
  syncReplayEntities(actors,new Map([[7,petal]]),8,()=>assert.fail());
  assert.equal(actors.get(7).snapshot.entityType,101);
  assert.equal(actors.get(7).snapshot.flags,8);
  assert.equal(actors.get(7).replayHealth,0);
  assert.throws(()=>openWorldDemo(mini([[1,1,.05,a,a]])));
  assert.throws(()=>openWorldDemo(mini([[1,1,.05,a],[1,0,.05,[891]] ])));
  console.log("PASS world demo: native export, seek, markers, generation reuse, invalid data");
} finally { rmSync(dir,{recursive:true,force:true}); }
