// Shared by the offline player and the CLI. Index text, retain only the current state.
function openWorldDemo(text) {
  function check(value, line = 0) {
    if (!value) throw Error("Invalid FBT world demo at line " + (line + 1));
  }
  const uint = n => Number.isSafeInteger(n) && n >= 0;
  const generation = s => typeof s === "string" && /^[1-9]\d{0,19}$/.test(s) && BigInt(s) <= 18446744073709551615n;
  check(text.length <= 128 * 1024 * 1024 + 64 && text.endsWith("\n"));
  const lines = text.split("\n");
  lines.pop();
  check(lines.length >= 3 && lines.length <= 500258);
  function parse(i) {
    const line = lines[i];
    check(line.length <= 8388608, i);
    const row = JSON.parse(line);
    check(Array.isArray(row), i);
    return row;
  }
  const header = parse(0);
  const [magic, version, world, instance, name, width, height, walls] = header;
  check(header.length === 8 && magic === "FBT" && [1,2].includes(version) && uint(world) && generation(instance));
  check(typeof name === "string" && uint(width) && uint(height) && Array.isArray(walls));
  for (const wall of walls)
    check(Array.isArray(wall) && wall.length % 2 === 1 && [0,1].includes(wall[0]) && wall.every(Number.isFinite));
  const frames = [], times = [], markers = [];
  const offset = version === 2 ? 4 : 3;
  const tuple = (a,n) => Array.isArray(a) && a.length===n && a.every(Number.isFinite);
  const list = (a,fn) => Array.isArray(a) && a.every(fn);
  const ref = a => a===null || (Array.isArray(a) && a.length===3 && uint(a[0]) && generation(a[1]) && uint(a[2]));
  function visual(v) {
    return Array.isArray(v) && v.length===10 && Number.isFinite(v[0]) && Number.isFinite(v[1]) &&
      uint(v[2]) && v[2]<=65535 && (v[3]===null || Number.isFinite(v[3])) &&
      (v[4]===null || tuple(v[4],6)) && list(v[5],s=>tuple(s,3)) && ref(v[6]) && ref(v[7]) &&
      (v[8]===null || tuple(v[8],3)) && list(v[9],s=>Array.isArray(s) && s.length>=3 &&
        s.slice(0,3).every(uint) && s.slice(3).every(c=>tuple(c,3)));
  }
  function extras(meta,key) {
    if(!Array.isArray(meta) || meta.length!==2) return false;
    const [scene,hits]=meta;
    return ((scene===null && !key) || (Array.isArray(scene) && scene.length===2 &&
      list(scene[0],t=>tuple(t,4) && t.every(uint) && t[3]<=4294967295) &&
      list(scene[1],w=>tuple(w,4)))) && Array.isArray(hits) && hits.length<=256 &&
      hits.every(h=>Array.isArray(h) && h.length===9 && uint(h[0]) && generation(h[1]) &&
        h.slice(2).every(Number.isFinite) && h[4]>=0 && h[5]>0);
  }
  const ids = new Set();
  let duration = 0;
  for (let i = 1; i < lines.length - 1; i++) {
    const data = parse(i);
    if (data[0] === 2) {
      check(data.length === 2 && frames.length && data[1] === frames.length &&
        markers.length < 256 && markers.at(-1) !== frames.length - 1, i);
      markers.push(frames.length - 1);
      continue;
    }
    const key = frames.length % 100 === 0;
    check(data[0] === 1 && data[1] === Number(key) && Number.isFinite(data[2]) && data[2] > 0, i);
    if (version===2) check(extras(data[3],key),i);
    if (key) ids.clear();
    const seen = new Set();
    for (let j = offset; j < data.length; j++) {
      const row = data[j];
      check(Array.isArray(row) && uint(row[0]) && !seen.has(row[0]), i);
      seen.add(row[0]);
      if (row.length === 1) {
        check(!key && ids.delete(row[0]), i);
        continue;
      }
      check(row.length === (version===2?14:13) && (version===1 || visual(row[13])) && generation(row[1]) && row.slice(2,6).every(v=>uint(v) && v<=255) &&
        Number.isSafeInteger(row[6]) && row.slice(7,12).every(Number.isFinite) &&
        Math.abs(row[7]) <= 1e10 && Math.abs(row[8]) <= 1e10 && row[9] >= 0 && row[9] <= 1e10 && uint(row[12]) && row[12] <= 3, i);
      ids.add(row[0]);
    }
    frames.push(i);
    times.push(duration);
    duration += data[2];
    check(Number.isFinite(duration) && frames.length <= 500000, i);
  }
  const end = parse(lines.length-1);
  check(end.length === 2 && end[0] === 3 && frames.length > 0 && end[1] === frames.length, lines.length-1);
  const entities = new Map();
  let current = -1, terrain=null, hits=[], next=null;
  const upcoming = new Map();
  function preview(tick) {
    if(tick!==current) seek(tick);
    if(!next && tick+1<frames.length) {
      next=parse(frames[tick+1]);
      upcoming.clear();
      for(let i=offset;i<next.length;i++) upcoming.set(next[i][0],next[i]);
    }
    return next ? upcoming : null;
  }
  function seek(tick) {
    check(uint(tick) && tick < frames.length);
    const key = tick - tick % 100;
    if (tick < current || current < key) {current = key - 1; next=null;}
    while (current < tick) {
      current++;
      const frame = next || parse(frames[current]);
      next=null;
      if(version===2) {
        if(frame[3][0]) terrain=frame[3][0];
        hits=frame[3][1];
      }
      if (frame[1]) entities.clear();
      for (let j = offset; j < frame.length; j++) {
        const row = frame[j];
        if (row.length === 1) entities.delete(row[0]);
        else entities.set(row[0], row);
      }
    }
    return entities;
  }
  return {version, world, instance, name, width, height, walls, markers, times, duration, seek, preview,
    get terrain(){return terrain}, get hits(){return hits}};
}
// A classic script for file:// playback and an ES module through the browser entry.
Object.defineProperty(globalThis, "openWorldDemo", {value: openWorldDemo});
