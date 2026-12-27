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
  if (process.argv[4]) cpSync(root,resolve(process.argv[4]),{recursive:true,force:false,errorOnExist:true});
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
  assert.equal(check(null,"--content-manifest"),manifest);
  console.log("PASS",checks,"catalog checks");
} finally {
  rmSync(scratch,{recursive:true,force:true});
}
