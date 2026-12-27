// Run the packaged binary from outside the checkout. No account store or network needed.
import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { mkdtempSync, readFileSync, readdirSync, rmdirSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { basename, dirname, join, resolve } from "node:path";

assert.ok(process.argv[2], "Pass the path to the server executable");
const server = resolve(process.argv[2]);
const modes = resolve(process.argv[3] ?? "data/packs/garden/modes");
const scratch = mkdtempSync(join(tmpdir(), "fbt-modes-"));

function check(args, expected, pattern) {
  const result = spawnSync(server, ["--check-modes", ...args], {
    cwd: scratch, encoding: "utf8", timeout: 15000, windowsHide: true
  });
  if (result.error) throw result.error;
  assert.equal(result.status, expected, result.stderr || result.stdout || "server failed to start");
  assert.match(result.stdout + result.stderr, pattern);
}

try {
  check([modes], 0, /valid mode packs/);
  check([modes, "extra"], 2, /Usage/);
  check(["."], 1, /no .json packs/);
  const file = join(scratch, "sample.json");
  const pack = JSON.parse(readFileSync(join(modes, "score_race.json"), "utf8"));
  pack.id = "ci:sprint";
  pack.phases[0].duration_ms = 90000;
  const sample = JSON.stringify(pack);
  assert.equal(Buffer.byteLength(sample), sample.length, "expected ASCII preset fields");
  writeFileSync(file, sample.padEnd(65536));
  check(["."], 0, /ci:sprint/);
  writeFileSync(file, sample.padEnd(65537));
  check(["."], 1, /64 KiB/);
  writeFileSync(file, '{"id":"ci:a","id":"ci:b"}');
  check(["."], 1, /duplicate object key/i);
  writeFileSync(file, sample.replace('"duration_ms":90000', '"duration_ms":9e4'));
  check(["."], 1, /duration_ms/);
  // Run the same sub-step window through the deployed CLI, including its default.
  pack.phases[0].rules = [{
    when: "player_defeated", if: { remaining_ms_lte: 20 },
    then: { action: "add_score", target: "attacker", value: 1 }
  }];
  writeFileSync(file, JSON.stringify(pack));
  check(["."], 1, /bonus/);
  check([".", "50"], 1, /bonus/);
  check([".", "20"], 0, /ci:sprint/);
  for (const step of ["0", "-1", "20ms", "86400001"]) check([".", step], 2, /Usage/);
  const control=JSON.parse(readFileSync(join(modes,"control.json"),"utf8"));
  const data = basename(dirname(dirname(modes))) === "packs" ? resolve(modes,"../../..") : dirname(modes);
  const arena = JSON.parse(readFileSync(join(data,"maps/control.tmj"),"utf8"));
  const circles=arena.layers.find(layer=>layer.name==="control_points").objects;
  assert.deepEqual(circles.map(o=>({id:o.name,x:o.x+o.width/2,y:o.y+o.height/2,radius:o.width/2})),control.zones);
  for (const change of [
    p=>p.zones[1].x=p.zones[0].x,
    p=>p.phases[1].rules[4].if.zone="missing",
    p=>p.phases[1].rules[2].then.variable="unknown",
    p=>p.phases[1].rules[2].when="second",
    p=>p.phases[1].rules[4].then.value=101,
    p=>p.phases[0].on_timeout.action="finish_round",
    p=>p.teams.count=3,
    p=>p.variables.player.kills=1000001
  ]) {
    const invalid=JSON.parse(JSON.stringify(control));
    change(invalid);
    writeFileSync(file,JSON.stringify(invalid));
    check(["."],1,/./);
  }
  assert.deepEqual(readdirSync(scratch), ["sample.json"], "unexpected runtime files");
  console.log("PASS packaged modes, custom directory, bad input, size limits and exit codes");
} finally {
  rmSync(join(scratch, "sample.json"), { force: true });
  // Leave unexpected output intact for diagnosis.
  if (!readdirSync(scratch).length) rmdirSync(scratch);
}
