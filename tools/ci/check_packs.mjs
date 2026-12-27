import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {cpSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join, resolve} from "node:path";

const server = resolve(process.argv[2]);
const source = resolve(process.argv[3] ?? "data/packs");
const scratch = mkdtempSync(join(tmpdir(), "fbt-packs-"));
const root = join(scratch,"data/packs");
const write = (file, data) => writeFileSync(join(root,file), JSON.stringify(data,null,2)+"\n");
const read = file => JSON.parse(readFileSync(join(root,file),"utf8"));
let checks = 0;
function check(pattern, flag = "--check-packs") {
  const run = spawnSync(server,[flag],{cwd:scratch,encoding:"utf8",timeout:30000,windowsHide:true});
  assert.equal(run.status,pattern ? 1 : 0,run.error?.message ?? run.stderr + run.stdout);
  if (pattern) assert.match(run.stderr,pattern);
  ++checks;
  return run.stdout;
}
function tools(args, fail = false) {
  const run = spawnSync(server,["--packs",...args],{cwd:scratch,encoding:"utf8",timeout:30000,windowsHide:true});
  assert.equal(run.status,fail ? 1 : 0,run.error?.message ?? run.stderr + run.stdout);
  if (fail) assert.equal(run.stdout,"");
  ++checks;
  return fail ? run.stderr : run.stdout;
}
function reject(file, edit, pattern) {
  const original = read(file);
  const changed = structuredClone(original);
  edit(changed);
  write(file,changed);
  check(pattern);
  write(file,original);
}
try {
  cpSync(source,root,{recursive:true});
  mkdirSync(join(scratch,"data/maps"));
  writeFileSync(join(scratch,"data/maps/garden.tmj"),"");
  const expected = check();
  const manifest = check(null,"--content-manifest");
  const base = "base/pack.json", mobs = "base/mobs.json", petals = "base/petals.json";
  mkdirSync(join(root,"traits"));
  write("traits/pack.json",{format:1,namespace:"traits",revision:2,dependencies:{},content:["mobs","petals"]});
  write("traits/mobs.json",{format:1,mobs:[
    {id:"soldier",abstract:true,controller:"melee",growth:{profile:"soldier_mass",mass_factor:5}}
  ]});
  write("traits/petals.json",{format:1,petals:[{id:"projectile",abstract:true,builder:"missile"}]});
  write(base,{...read(base),dependencies:{traits:2}});
  const creatures = read(mobs);
  const beetle = creatures.mobs.find(row=>row.id==="base:beetle");
  delete beetle.controller;
  beetle.extends = "traits:soldier";
  delete beetle.growth.profile;
  write(mobs,creatures);
  const flowers = read(petals);
  flowers.petals.push({id:"local",abstract:true,extends:"traits:projectile"});
  const missile = flowers.petals.find(row=>row.id==="base:missile");
  delete missile.builder;
  missile.extends = "local";
  write(petals,flowers);
  assert.equal(check(),expected);
  assert.equal(check(null,"--content-manifest"),manifest);
  const overlay = (name,priority,content) => {
    mkdirSync(join(root,name));
    write(name+"/pack.json",{format:1,namespace:name,revision:1,priority,
      dependencies:{base:1,garden:1},content:["overrides"]});
    write(name+"/overrides.json",{format:1,...content});
  };
  const phases = read("garden/modes/score_race.json").phases;
  phases[0].victory.score_limit = 15;
  overlay("zlow",10,{
    mobs:{"base:beetle":{stats:{damage:12},growth:{mass_factor:7}}},
    petals:{"base:missile":{params:{damage_scale:1.1}}},
    mob_drops:{"base:beetle":{Common:{PrivetBerry:{Unusual:0.25}}}},
    modes:{"garden:score_race":{revision:2,phases}}
  });
  overlay("ahigh",20,{mobs:{"base:beetle":{stats:{damage:18}}}});
  overlay("peer",10,{mobs:{"base:beetle":{stats:{radius:16}}}});
  assert.equal(check(),expected);
  assert.match(tools(["list"]),/traits r2[\s\S]*base r1[\s\S]*ahigh r1 priority=20/);
  assert.match(tools(["tree","garden"]),/garden r1[\s\S]*base r1[\s\S]*traits r2/);
  assert.match(tools(["tree"]),/shared/);
  assert.match(tools(["inspect","base"]),/requires traits>=2[\s\S]*required by garden/);
  assert.match(tools(["inspect","mobs","base:beetle"]),/damage": 18[\s\S]*traits\/mobs.json#traits:soldier[\s\S]*ahigh\/overrides.json/);
  assert.match(tools(["inspect","modes","garden:score_race"]),/score_limit": 15/);
  assert.match(tools(["inspect","mob_drops","base:beetle"]),/Unusual": 0.25/);
  assert.match(tools(["inspect","petals","base:missile"]),/damage_scale": 1.1/);
  assert.match(tools(["inspect","bad"],true),/unknown namespace/);
  assert.match(tools(["inspect","mobs","base:absent"],true),/unknown concrete/);
  assert.match(tools(["export","bad"],true),/packs list/);
  assert.match(tools(["conflicts"]),/no conflicts/);
  const serialized = tools(["export"]);
  assert.equal(tools(["--root",root,"export"]),serialized);
  assert.match(tools(["--root",join(scratch,"absent"),"list"],true),/directory/);
  assert.equal(tools(["export"]),serialized);
  const output = JSON.parse(serialized);
  assert.equal(output.source,"disk");
  assert.deepEqual(output.mobs.find(row=>row.id==="base:beetle").stats,{damage:18,radius:16});
  assert.equal(output.modes["garden:score_race"].revision,2);
  assert.equal(output.petals.find(row=>row.id==="base:missile").params.damage_scale,1.1);
  assert.equal(output.mob_drops["base:beetle"].Common.PrivetBerry.Unusual,0.25);
  assert.ok(!serialized.includes('"extends"') && !serialized.includes('"abstract"'));
  const original = read("peer/overrides.json");
  write("peer/overrides.json",{format:1,mobs:{"base:beetle":{stats:{damage:6},growth:{mass_factor:2}}}});
  const errors = tools(["conflicts"],true);
  assert.match(errors,/stats\/damage.*peer.*zlow/);
  assert.match(errors,/growth\/mass_factor.*peer.*zlow/);
  assert.match(tools(["export"],true),/conflict/);
  assert.match(tools(["list"]),/peer/);
  write("peer/overrides.json",original);
  const trace = check(null,"--trace-packs");
  assert.equal(trace,check(null,"--trace-packs"));
  assert.ok(trace.indexOf("load zlow ") < trace.indexOf("load ahigh "));
  for (const line of [
    "mobs/base:beetle/stats/damage <- ahigh/overrides.json@20",
    "mobs/base:beetle/stats/radius <- peer/overrides.json@10",
    "mobs/base:beetle/growth/profile <- traits/mobs.json#traits:soldier",
    "mobs/base:beetle/growth/mass_factor <- zlow/overrides.json@10",
    "petals/base:missile/params/damage_scale <- zlow/overrides.json@10",
    "mob_drops/base:beetle/Common/PrivetBerry/Unusual <- zlow/overrides.json@10",
    "modes/garden:score_race/phases <- zlow/overrides.json@10"
  ]) assert.ok(trace.includes(line),line);
  assert.equal(check(null,"--content-manifest"),manifest);
  reject("ahigh/pack.json",x=>x.priority=10,/conflict mobs\/base:beetle\/stats\/damage.*ahigh.*zlow/);
  reject("ahigh/pack.json",x=>x.priority=-1,/priority/);
  reject("ahigh/pack.json",x=>x.priority=1.5,/priority/);
  reject("ahigh/pack.json",x=>delete x.dependencies.base,/direct dependency/);
  reject("base/pack.json",x=>x.priority=100,/priority below/);
  const patch = "ahigh/overrides.json";
  reject(patch,x=>x.mobs["base:unknown"]={stats:{damage:1}},/unknown target/);
  reject(patch,x=>x.mobs["base:beetle"].id="base:bee",/protected/);
  reject(patch,x=>x.mobs["base:beetle"].extends="bee",/protected/);
  reject(patch,x=>x.mobs["base:beetle"].stats.damage=-1,/damage/);
  reject("peer/overrides.json",x=>x.mobs["base:beetle"].stats=1,/conflict.*stats/);
  reject("zlow/overrides.json",x=>x.modes["garden:score_race"].revision=1,/increase revision/);
  if (process.argv[4]) cpSync(root,resolve(process.argv[4]),{recursive:true,force:false,errorOnExist:true});
  for (const name of ["zlow","ahigh","peer"]) rmSync(join(root,name),{recursive:true});
  assert.equal(check(),expected);
  assert.doesNotMatch(check(null,"--trace-packs"),/overrides.json/);
  reject(base,x=>x.dependencies.traits=3,/requires traits/);
  reject(base,x=>x.dependencies.unknown=1,/requires unknown/);
  reject(base,x=>x.dependencies={},/undeclared/);
  reject(base,x=>x.dependencies.garden=1,/dependency cycle/);
  reject(base,x=>x.namespace="foreign",/namespace/);
  reject(base,x=>x.content.push("mobs"),/repeated/);
  reject(base,x=>x.revision=0,/revision/);
  reject(base,x=>x.extra=true,/unknown field/);
  reject("traits/pack.json",x=>x.content.push("mob_drops"),/mob_drops.json/);
  reject("base/mob_drops.json",x=>x.drops.beetle={},/duplicate drops/);
  reject("base/mob_drops.json",x=>x.drops["traits:bee"]={},/foreign/);
  reject("traits/mobs.json",x=>x.mobs[0].abstract=1,/abstract flag/);
  reject(petals,x=>x.petals.at(-1).extends="missile",/cycle/);
  reject(petals,x=>x.petals.at(-1).extends="traits:soldier",/unknown prototype/);
  reject(petals,x=>x.petals.push({id:"basic"}),/duplicate/);
  reject(petals,x=>x.petals.push({id:"traits:bad"}),/foreign/);
  reject(petals,x=>x.petals.push({id:"../bad"}),/invalid pack/);
  reject(petals,x=>{
    for(let i=0;i<17;++i) x.petals.push({id:"p"+i,abstract:true,extends:i?"p"+(i-1):"local"});
  },/depth/);
  reject("traits/mobs.json",x=>x.mobs[0].growth.profile="invalid",/profile|growth/);
  reject("traits/petals.json",x=>x.petals[0].builder="carrot",/missile|builder/);
  reject("garden/modes/control.json",x=>x.id="base:control",/namespace/);
  mkdirSync(join(scratch,"data/content"));
  writeFileSync(join(scratch,"data/content/petals.json"),"invalid legacy content");
  assert.equal(check(),expected);
  write(base,{format:1,namespace:"base",revision:1,dependencies:{},content:[]});
  assert.match(check(null,"--check-petals"),/Basic static/);
  assert.match(check(null,"--check-mobs"),/Bee static/);
  assert.ok(JSON.parse(tools(["export"])).static_defaults.mobs.includes("Bee"));
  assert.match(check(null,"--trace-packs"),/mobs\/Bee <- static/);
  assert.equal(check(null,"--content-manifest"),manifest);
  console.log("PASS",checks,"catalog checks");
} finally {
  rmSync(scratch,{recursive:true,force:true});
}
