// Execute the native deterministic scenario, or render/compare a saved trace offline.
import {execFileSync} from 'node:child_process';
import {readFileSync, writeFileSync, mkdirSync} from 'node:fs';
import {resolve, join} from 'node:path';
import {fileURLToPath} from 'node:url';
import assert from 'node:assert/strict';

const root = fileURLToPath(new URL('../../', import.meta.url));
const fields = ['tick','stance','hostile','x','y','vx','vy','orbitX','orbitY','targetX','targetY','targetRadius','locked','hold'];
const [action, source, other, ...extra] = process.argv.slice(2);
function validate(tape) {
  assert.equal(tape.format, 'fbt.orbit/1');
  assert.equal(tape.seed, 20261226);
  assert.equal(tape.stepMs, 50);
  assert.deepEqual(tape.fields, fields);
  assert.ok(Array.isArray(tape.frames) && tape.frames.length === 200);
  tape.frames.forEach((row, index) => {
    assert.ok(Array.isArray(row) && row.length === fields.length && row.every(Number.isFinite), 'Invalid frame ' + index);
    assert.equal(row[0], index);
    assert.ok([-1,0,1].includes(row[1]) && [0,1].includes(row[2]) && [0,1].includes(row[12]));
    assert.ok(row[11] >= 0 && row[13] >= 0 && row[13] <= .200001);
  });
  return tape;
}
function load(file) { return validate(JSON.parse(readFileSync(file, 'utf8'))); }
function record(executable) {
  const stdout = execFileSync(resolve(executable), ['CombatDemoOrbitTape'], {
    cwd: root, encoding: 'utf8', windowsHide: true, timeout: 60000, env: {...process.env, FBT_ORBIT_TRACE:'1'}
  });
  const frames = stdout.split(/\r?\n/).filter(line => line.startsWith('FBT_ORBIT '))
    .map(line => line.trim().split(/\s+/).slice(1).map(Number));
  return validate({format:'fbt.orbit/1', stepMs:50, seed:20261226, fields, frames});
}
function render(tape, output) {
  const html = readFileSync(new URL('./orbit.html', import.meta.url), 'utf8');
  // Only validated numeric rows enter the static player.
  writeFileSync(output, html.replace('/*TRACE*/[]', JSON.stringify(tape.frames)), {flag:'wx'});
  console.log(resolve(output));
}
if (extra.length || !source || !other || !['record','view','compare'].includes(action)) {
  console.error('orbit.mjs record <RuntimeTests> <new-directory> | view <trace.json> <output.html> | compare <baseline.json> <current.json>');
  process.exitCode = 2;
} else if (action === 'record') {
  const tape = record(source);
  mkdirSync(other, {recursive:true});
  writeFileSync(join(other,'orbit.json'), JSON.stringify(tape) + '\n', {flag:'wx'});
  render(tape, join(other,'orbit.html'));
} else if (action === 'view') {
  render(load(source), other);
} else {
  const a = load(source), b = load(other);
  outer: for (const [tick, frame] of a.frames.entries()) {
    for (const [index, value] of frame.entries()) {
      const actual = b.frames[tick][index];
      if (value === actual) continue;
      console.error(JSON.stringify({tick,field:fields[index],expected:value,actual,delta:actual-value,
        previous:tick ? b.frames[tick-1] : null}, null, 2));
      process.exitCode = 1;
      break outer;
    }
  }
  if (!process.exitCode) console.log('PASS 200 frames · 14 fields · exact match');
}
