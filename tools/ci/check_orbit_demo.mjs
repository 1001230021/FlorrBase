import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { mkdtempSync, readFileSync, writeFileSync, rmSync } from "node:fs";
import { join, resolve } from "node:path";
import { tmpdir } from "node:os";
import { fileURLToPath } from "node:url";

assert.ok(process.argv[2], "Pass a built FlorrBt_RuntimeTests executable");
const test = resolve(process.argv[2]);
const cli = fileURLToPath(new URL("../demo/orbit.mjs", import.meta.url));
const scratch = mkdtempSync(join(tmpdir(), "fbt-orbit-"));
const a = join(scratch, "a"), b = join(scratch, "b");
const trace = directory => join(directory, "orbit.json");

function run(expected, ...args) {
  const result = spawnSync(process.execPath, [cli, ...args], {
    cwd: scratch, encoding: "utf8", timeout: 90000, windowsHide: true,
  });
  if (result.error) throw result.error;
  assert.equal(result.status, expected, result.stderr || result.stdout);
  return result.stderr;
}
try {
  for (const out of [a, b]) run(0, "record", test, out);
  run(0, "compare", trace(a), trace(b));
  const view = join(scratch, "preview.html");
  run(0, "view", trace(a), view);
  assert.equal(readFileSync(view, "utf8"), readFileSync(join(a, "orbit.html"), "utf8"));
  const tape = JSON.parse(readFileSync(trace(b), "utf8"));
  tape.frames[37][3] += 1;
  tape.frames[42][4] += 2;
  writeFileSync(trace(b), JSON.stringify(tape));
  const diff = JSON.parse(run(1, "compare", trace(a), trace(b)));
  assert.equal(diff.tick, 37);
  assert.equal(diff.field, "x");
  assert.equal(diff.delta, 1);
  console.log("PASS two independent native runs, offline render and first divergence at tick 37");
} finally {
  rmSync(scratch, {recursive: true, force: true});
}
