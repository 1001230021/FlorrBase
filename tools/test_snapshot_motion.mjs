import assert from "node:assert/strict";
import { stepSnapshotPose, stepSnapshotRadius, syncEntityRenderToSnapshot } from "../web/src/snapshot_pose.js";
import { stepOwnerPrediction, displayWithOffset, restorePose } from "../web/src/owner_prediction.js";
import { readFileSync } from "node:fs";
import vm from "node:vm";
import { PETAL_IDS, MOB_IDS } from "../web/src/generated_ids.js";
import { packMapGeometry, unpackMapGeometry } from "../web/src/packed_map_geometry.js";
import { flagOwnedPetal, stateHallucinogenic } from "../web/src/game_ids.js";
const near = (a,b) => assert.ok(Math.abs(a-b) < 1e-7, `${a} != ${b}`);
// A fresh Y sample cannot restart an unchanged X timeline.
{
  const remote = {snapshot:{entityType:MOB_IDS.bee, pos:{x:120,y:0},angle:0,radius:20},
    renderPos:{x:0,y:0},renderAngle:0};
  stepSnapshotPose(remote,.06);
  assert.ok(remote.renderPos.x > 0 && remote.renderPos.x < 120);
  remote.snapshot.pos.y = 60;
  stepSnapshotPose(remote,.06);
  assert.equal(remote.renderPos.x,120);
  assert.ok(remote.renderPos.y > 0 && remote.renderPos.y < 60);
  const displayed = remote.renderPos.y;
  remote.snapshot.pos.y = -30;
  stepSnapshotPose(remote,0);
  near(remote.renderPos.y,displayed);
  for(let i=0;i<8;i++) stepSnapshotPose(remote,.015);
  assert.deepEqual(remote.renderPos,remote.snapshot.pos);
  remote.snapshot.pos.x=40;
  stepSnapshotPose(remote,.1);
  syncEntityRenderToSnapshot(remote,{pos:{x:0,y:0},angle:0,radius:20});
  stepSnapshotPose(remote,.03);
  assert.ok(remote.renderPos.x>0 && remote.renderPos.x<40);
}
for (const owner of [false, true]) for (const type of [1, 104]) {
  const entity = { snapshot: { entityType:type, pos:{x:100,y:50}, radius:30, angle:.7 },
    renderPos:{x:0,y:0}, renderAngle:0, snapshotVelocity:{x:1e6,y:1e6}, localMoveInput:{x:1,y:1} };
  const one = structuredClone(entity), many = structuredClone(entity);
  stepSnapshotPose(one, .12, owner);
  for(let i=0;i<8;i++) stepSnapshotPose(many,.015,owner);
  near(one.renderPos.x,many.renderPos.x); near(one.renderPos.y,many.renderPos.y);
  for(let i=0;i<600;i++) { stepSnapshotPose(entity,1/60,owner); assert(entity.renderPos.x<=100 && entity.renderPos.y<=50); }
  near(entity.renderPos.x,100);
  const stopped = structuredClone(entity.renderPos);
  for(let i=0;i<60;i++) stepSnapshotPose(entity,.05,owner);
  near(entity.renderPos.x,stopped.x); near(entity.renderPos.y,stopped.y);
  entity.snapshot.pos={x:5000,y:-2000}; stepSnapshotPose(entity,.016,owner);
  assert.deepEqual(entity.renderPos,entity.snapshot.pos,"teleport snaps without replaying input");
}
{
  const owner = { snapshot: {entityId:1,entityType:MOB_IDS.player_flower,flags:0,pos:{x:0,y:0}}, renderPos:{x:0,y:0} };
  const moon = { snapshot: {entityId:2,entityType:100+PETAL_IDS.moon,flags:0,pos:{x:1000,y:0},radius:10}, renderPos:{x:980,y:0} };
  const trapper = { snapshot: {entityId:3,entityType:100+PETAL_IDS.trapper,flags:0,pos:{x:1010,y:0}}, renderPos:{x:1010,y:0} };
  const state = {entities:new Map([[1,owner],[2,moon],[3,trapper]]),ownerEntityId:1,camera:{},authenticated:true};
  const source = readFileSync(new URL('../web/src/sim_entities.js',import.meta.url),'utf8');
  const body = source.slice(source.indexOf('export function updateRenderPositions('),source.indexOf('export function hasPlayerSnapPetal(')).replace(/^export /,'');
  const update = vm.runInNewContext(body+'\nupdateRenderPositions',{state,performance:{now:()=>0},flowerFaceTypes:new Set(),flagDead:4,
    stepOwnerPrediction,displayWithOffset,restorePose,flagOwnedPetal:1<<11,
    stepDeathViewFactor:x=>x,stepSnapshotPose,stepSnapshotRadius,stepEntityAppearance:()=>false,stepEntityGait(){},hurtFlashDuration:.1,serverFixedDt:.05});
  update(0);
  assert.deepEqual(trapper.renderPos,{x:1010,y:0},'nearby flowers/Moons cannot override an authoritative petal position');
  Object.assign(state,{connected:true,map:{geometryReady:true,collisionWalls:[]},localMoveInput:{x:1,y:0},baseAgeTicks:3});
  owner.snapshot.radius=30; owner.snapshotAt=0; owner.snapshotVelocity={x:150,y:0};
  moon.snapshot.flags=flagOwnedPetal; moon.renderPos={...moon.snapshot.pos};
  for(let j=0;j<120;j++) update(1/60);
  assert.ok(owner.renderPos.x>0 && owner.renderPos.x<=6.6);
  near(state.camera.x,owner.renderPos.x);
  near(moon.renderPos.x,1000+owner.renderPos.x);
  near(owner.interpolatedPos.x,0); near(owner.snapshot.pos.x,0);
  near(trapper.renderPos.x,1010);
  moon.snapshot.flags=0; update(.016);
  near(moon.renderPos.x,1000);
  owner.snapshot.pos.x=5000; update(.016);
  near(owner.renderPos.x,5000); near(state.camera.x,5000);
}
{
  const wall={minX:32,maxX:32,minY:-100,maxY:100,vertices:[{x:32,y:-100},{x:32,y:100}]};
  const sample=(fps,ticks,walls=[],speed=150)=>{
    const owner={snapshot:{entityType:MOB_IDS.player_flower,radius:30},renderPos:{x:0,y:0},
      snapshotVelocity:{x:speed,y:0},snapshotAt:1};
    const map={geometryReady:true,...unpackMapGeometry(packMapGeometry({collisionWalls:walls,
      minimapCollisionCells:[],spawnDifficultyCells:[]}))};
    const state={map,authenticated:true,connected:true,localMoveInput:{x:1,y:0},baseAgeTicks:ticks};
    for(let j=0;j<fps;j++) stepOwnerPrediction(owner,state,1/fps,1);
    return {owner,state,x:owner.prediction.x};
  };
  const low=sample(60,1), high=sample(60,4);
  near(high.x,sample(30,4).x); near(high.x,sample(120,4).x);
  assert.ok(high.x>low.x && high.x<=6.6 && sample(60,4,[],45).x<high.x);
  near(sample(60,4,[wall]).x,2);
  const endWall=(x,y)=>({minX:x,maxX:x,minY:y,maxY:100,vertices:[{x,y},{x,y:100}]});
  // At y=30 a horizontal sweep grazes the endpoint but never enters it.
  near(sample(60,4,[endWall(4,30)]).x,high.x);
  const cap=endWall(6,29.875);
  const contact=6-Math.sqrt(30**2-cap.minY**2);
  for (const fps of [30,60,120]) {
    near(sample(fps,4,[cap]).x,contact);
    near(sample(fps,4,[{...cap,vertices:[...cap.vertices].reverse()}]).x,contact);
  }
  near(sample(60,4,[cap,wall]).x,2);
  near(sample(60,4,[wall,cap]).x,2);
  near(sample(60,4,[endWall(-30,0)]).x,high.x);
  near(sample(60,4,[endWall(30,0)]).x,0);
  const corner=sample(60,4,[cap]);
  corner.state.localMoveInput={x:0,y:1};
  for(let i=0;i<20;i++) {
    const p=stepOwnerPrediction(corner.owner,corner.state,1/60,1);
    assert.ok(Math.hypot(6-p.x,cap.minY-p.y)>=30-1e-8);
  }
  near(sample(60,4,[{...wall,shortcut:true}]).x,high.x);
  near(sample(60,4,[],0).x,0);
  near(sample(60,4,[],-200).x,0);
  high.state.localMoveInput.x=0;
  assert.ok(stepOwnerPrediction(high.owner,high.state,.05,1).x<high.x);
  assert.equal(stepOwnerPrediction(high.owner,high.state,.05,1.3),null);
  low.owner.snapshot.states=[stateHallucinogenic];
  assert.equal(stepOwnerPrediction(low.owner,low.state,.05,1),null);
}
{
  const source = readFileSync(new URL('../web/src/game.js',import.meta.url),'utf8');
  const body = source.slice(source.indexOf('function resolveSnapshot('),source.indexOf('function requestFullSnapshot('));
  const resolve = vm.runInNewContext(body+'\nresolveSnapshot',{ServerType:{Snapshot:1},snapshotHistory:new Map(),
    snapshotHistoryLimit:2,FULL_SNAPSHOT_BASE_ID:0xffffffff,snapshotResetRequested:false});
  const msg = {type:1,baseSnapshotId:0xffffffff,snapshotId:10,serverTick:150,entities:[{entityId:4},{entityId:8}]};
  const full=resolve(msg);
  assert.equal(full.baseAgeTicks,0);
  const delta=resolve({...msg,baseSnapshotId:10,snapshotId:11,serverTick:153,entities:[],removedEntityIds:[4]});
  assert.equal(delta.baseAgeTicks,3);
  assert.equal(delta.entities.length,1);
  assert.equal(full.entities.length,2);
  assert.equal(resolve({...msg,baseSnapshotId:9}),null);
}
console.log("PASS snapshot history, pose isolation, bounded local prediction, attached petals, stale input, walls and teleport");
