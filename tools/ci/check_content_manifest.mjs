import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { statSync, mkdtempSync, mkdirSync, writeFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { resolve } from "node:path";
import { MOB_IDS, MOB_NAMES, PETAL_IDS, PETAL_NAMES, PETAL_ICON_IDS, RARITY_IDS } from "../../web/src/generated_ids.js";
import { petalAssetFor } from "../../web/src/petal_asset_catalog.js";

assert.ok(process.argv[2], "Pass a built server executable");
const rows = JSON.parse(execFileSync(resolve(process.argv[2]), ["--content-manifest"],
  { encoding: "utf8", timeout: 30000, windowsHide: true }));
// Start a fresh process for each source. The registry is intentionally frozen
// after first use, so recompiling in one process would not test publication.
const scratch = mkdtempSync(resolve(tmpdir(), "fbt-petals-"));
try {
  mkdirSync(resolve(scratch,"data/maps"), {recursive:true});
  writeFileSync(resolve(scratch,"data/maps/garden.tmj"), ""); // root marker only
  const options = {cwd:scratch, encoding:"utf8", timeout:30000, windowsHide:true, stdio:"pipe"};
  const run = (...args)=>execFileSync(resolve(process.argv[2]), args, options);
  assert.deepEqual(JSON.parse(run("--content-manifest")),rows);
  const file = resolve(scratch,"data/content/petals.json");
  mkdirSync(resolve(scratch,"data/content"));
  writeFileSync(file,JSON.stringify({format:1,petals:[]}));
  assert.deepEqual(JSON.parse(run("--content-manifest")),rows);
  assert.match(run("--check-petals"), /Basic static/);
  writeFileSync(file,JSON.stringify({format:1,petals:[{id:"base:basic",behavior:"light"}]}));
  assert.match(run("--check-petals"), /Basic json/);
  assert.deepEqual(JSON.parse(run("--content-manifest")),rows);
  writeFileSync(file,JSON.stringify({format:1,petals:[{id:"base:heavy",behavior:"basic"}]}));
  for (const option of ["--content-manifest","--check-petals"])
    assert.throws(()=>run(option),e=>e.status===1 && e.stderr.includes("base:heavy"));
} finally {
  rmSync(scratch,{recursive:true,force:true});
}

const web = new URL("../../web/", import.meta.url);
const names = new Set();
const keys = new Set();
for (const {kind, id, name, visual, reserved} of rows) {
  const key = kind + "/" + id;
  assert.ok(kind === "mob" || kind === "petal", key);
  assert.ok(!keys.has(key) && !names.has(kind + "/" + name), "Duplicate " + key + " " + name);
  keys.add(key);
  names.add(kind + "/" + name);
  assert.equal(Boolean(reserved), key === "mob/" + MOB_IDS.gambler || key === "petal/" + PETAL_IDS.disc,
    "Unexpected reservation status " + key);
  if (kind === "mob" && visual !== id) {
    assert.ok(!Object.values(MOB_IDS).includes(id), "Proxy masks native ID " + id);
    assert.ok(Object.values(MOB_IDS).includes(visual) && visual > 0, "Unknown proxy for " + name);
    continue;
  }
  assert.equal((kind === "petal" ? PETAL_NAMES : MOB_NAMES)[id], name, key);
  if (kind === "petal") {
    assert.equal(PETAL_IDS[PETAL_ICON_IDS[id]], id, key);
    for (const rarity of Object.values(RARITY_IDS)) {
      const path = petalAssetFor(id, rarity);
      assert.ok(path && statSync(new URL(path, web), {throwIfNoEntry: false})?.isFile(),
        "Missing icon for " + name + " " + path);
    }
  }
}
for (const [kind, ids] of [["mob", MOB_IDS], ["petal", PETAL_IDS]]) {
  assert.equal(new Set(Object.values(ids)).size, Object.keys(ids).length, "Duplicate client ID " + kind);
  for (const id of Object.values(ids)) if (id) assert.ok(keys.has(kind + "/" + id), "Unregistered " + kind + "/" + id);
  for (const row of rows.filter(r => r.kind === kind && r.visual === r.id))
    assert.ok(Object.values(ids).includes(row.id), "Missing client ID " + row.name);
}
console.log("PASS", rows.filter(r => r.kind === "petal" && !r.reserved).length, "petals,",
  rows.filter(r => r.kind === "mob" && !r.reserved).length, "mobs,",
  rows.filter(r => r.visual !== r.id).length, "proxies,", rows.filter(r => r.reserved).length, "reserved");
