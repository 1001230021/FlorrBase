import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {resolve} from "node:path";
import {fileURLToPath} from "node:url";
import {parseServerMessage, ServerType} from "../../web/src/protocol.js";

assert.ok(process.argv[2], "Pass a runtime test executable");
const log = execFileSync(resolve(process.argv[2]), ["SnapshotDenseMobsAndMissilesRoundTrip"], {
  cwd:fileURLToPath(new URL("../../",import.meta.url)), windowsHide:true,
  encoding:"utf8",timeout:60000,env:{...process.env,FBT_DENSE_TRACE:"1"}
});
const trace = /^DENSE_TRACE ([0-9a-f]+)$/m.exec(log);
assert.ok(trace, "missing server trace");
const payload = Buffer.from(trace[1], "hex");
const snapshot = parseServerMessage(payload);
assert.equal(snapshot.type, ServerType.Snapshot);
assert.equal(snapshot.entities.length, 801);
const ids = new Set(snapshot.entities.map(e=>e.entityId));
assert.equal(ids.size,801);
assert.ok(ids.has(snapshot.ownerEntityId));
console.log("PASS native to web snapshot", ids.size, "entities", payload.length, "bytes");
