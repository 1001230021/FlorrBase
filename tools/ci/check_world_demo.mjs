import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {readFileSync,mkdtempSync,rmSync} from "node:fs";
import {join,resolve} from "node:path";
import {tmpdir} from "node:os";
import {fileURLToPath} from "node:url";
import {syncReplayEntities} from "../../web/src/world_replay.js";

const dir=mkdtempSync(join(tmpdir(),"fbt-world-"));
try {
  execFileSync(process.execPath,[fileURLToPath(new URL("../demo/world.mjs",import.meta.url)),
    "sample",resolve(process.argv[2]),dir],{timeout:100000,windowsHide:true});
  const text=readFileSync(join(dir,"garden.fbtdemo"),"utf8");
  const demo=openWorldDemo(text);
  assert.equal(demo.times.length,220);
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
  const a=reference[0][0], b=[...a]; b[1]="18446744073709551615";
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
