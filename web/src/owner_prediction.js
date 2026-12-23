import { clientRuntimeConfig as config } from "./client_config.js";
import { entityHasState, stateDigging, stateHallucinogenic, statePincerSpeedReduce,
  stateWebSpeedReduce, flagDead, playerFlowerType } from "./game_ids.js";

// Mirror the server's WallImpactFraction for a display-only sweep. A tangent
// to a round endpoint must not act like an infinite wall beyond the segment.
function capLimit(x, y, dx, dy, travelSq, radiusSq) {
  const toward = -(x*dx + y*dy);
  if (toward <= 0) return 1;
  const cross = x*dy - y*dx;
  const disc = radiusSq*travelSq - cross*cross;
  // Roundoff in the squared cross product can turn a tangent into a hit.
  if (disc <= 8*Number.EPSILON*radiusSq*travelSq) return 1;
  const hit = (toward - Math.sqrt(disc)) / travelSq;
  return hit >= 0 ? hit : 1;
}

function wallLimit(cache, walls, pos, radius, dx, dy) {
  const travelSq = dx*dx + dy*dy;
  if (!travelSq) return 1;
  const radiusSq = radius*radius;
  const range = radius + config.ownerPredictionMax;
  if (cache.source !== walls || Math.abs(pos.x-cache.x) + range > cache.range ||
      Math.abs(pos.y-cache.y) + range > cache.range) {
    cache.source = walls;
    cache.x = pos.x;
    cache.y = pos.y;
    cache.range = range + 256;
    const nearby = walls.nearbySolid?.(pos.x, pos.y, cache.range) ?? walls;
    cache.segments = [];
    for (const wall of nearby) {
      if (wall.shortcut || wall.minX > pos.x + cache.range || wall.maxX < pos.x - cache.range ||
          wall.minY > pos.y + cache.range || wall.maxY < pos.y - cache.range) continue;
      const points = wall.vertices;
      for (let j = wall.closed ? 0 : 1; j < points.length; j++) {
        const a = points[j];
        const b = points[j ? j-1 : points.length-1];
        const x = a.x-b.x, y = a.y-b.y;
        cache.segments.push({ b, x, y, lengthSq:x*x+y*y, length:Math.hypot(x,y) });
      }
    }
  }
  let fraction = 1;
  for (const s of cache.segments) {
    const x = pos.x-s.b.x, y = pos.y-s.b.y;
    const t = s.lengthSq ? Math.max(0, Math.min(1,(x*s.x+y*s.y)/s.lengthSq)) : 0;
    const nx = x-t*s.x, ny = y-t*s.y;
    const d2 = nx*nx+ny*ny;
    if (d2 > range*range || nx*dx+ny*dy >= 0) continue;
    if (d2 <= radiusSq) return 0;

    const side = s.x*y - s.y*x;
    const change = s.x*dy - s.y*dx;
    if (side*change < 0) {
      const hit = (Math.sign(side)*radius*s.length - side) / change;
      if (hit >= 0 && hit <= fraction) {
        const along = (x+dx*hit)*s.x + (y+dy*hit)*s.y;
        if (along >= 0 && along <= s.lengthSq) {
          fraction = hit;
          continue;
        }
      }
    }
    fraction = Math.min(fraction, capLimit(x,y,dx,dy,travelSq,radiusSq),
      capLimit(x-s.x,y-s.y,dx,dy,travelSq,radiusSq));
  }
  return fraction;
}

export function stepOwnerPrediction(owner, state, dt, now) {
  const snap = owner.snapshot, map = state.map;
  const input = state.localMoveInput;
  const radius = snap.radius;
  if (!state.connected || !state.authenticated || !map?.geometryReady || map.geometryPending ||
      !map.collisionWalls || !input || !Number.isFinite(input.x) || !Number.isFinite(input.y) ||
      !Number.isFinite(dt) || dt < 0 || dt > .25 || !(radius > 0) || !Number.isFinite(radius) ||
      snap.entityType !== playerFlowerType || (snap.flags & flagDead) || owner.dying ||
      !Number.isFinite(owner.snapshotAt) || now-owner.snapshotAt > .25 ||
      state.digging || entityHasState(snap,stateDigging) || entityHasState(snap,stateHallucinogenic)) {
    owner.prediction = null;
    return null;
  }
  let p = owner.prediction;
  if (!p || p.map !== map) {
    p = owner.prediction = {map, x:0, y:0, walls:{}, idle:0};
  }
  const moving = input.x !== 0 || input.y !== 0;
  if (!moving && !p.x && !p.y) { p.idle = 0; return null; }
  const tick = state.serverTickInterval || config.serverFixedDt;
  const age = Math.min(.2, Math.max(tick, (state.baseAgeTicks || 1)*tick));
  const velocity = owner.snapshotVelocity;
  const speed = owner.ownerSpeed ?? Math.hypot(velocity?.x || 0, velocity?.y || 0);
  // Bound initial response before a new snapshot arrives. Once moving, sample
  // effective speed so terrain and equipment modifiers stay server-owned.
  p.idle = moving && speed < 1 ? p.idle + dt : 0;
  const opposed = velocity && velocity.x*input.x + velocity.y*input.y < -30;
  let distance = Math.min(config.ownerPredictionMax, radius*.22,
    (speed < 1 ? 90 : speed) * (.016 + .25*age));
  if (opposed || speed > 600) {
    p.x = p.y = 0;
    return null;
  }
  if (p.idle > age+.1) distance = 0;
  if (entityHasState(snap,statePincerSpeedReduce) || entityHasState(snap,stateWebSpeedReduce)) distance *= .5;
  // Clip the target before smoothing. After a turn the chord between two
  // valid offsets can cross a cap, so check the displayed offset as well.
  const wallRadius = Math.max(radius,owner.renderRadius || 0);
  let scale = distance / Math.max(1,Math.hypot(input.x,input.y));
  scale *= wallLimit(p.walls,map.collisionWalls,owner.renderPos,wallRadius,input.x*scale,input.y*scale);
  const k = -Math.expm1(-config.ownerPredictionRate*dt);
  p.x += (input.x*scale-p.x)*k;
  p.y += (input.y*scale-p.y)*k;
  if (Math.abs(p.x)+Math.abs(p.y)<.001) { p.x=p.y=0; return null; }
  const limit = wallLimit(p.walls,map.collisionWalls,owner.renderPos,wallRadius,p.x,p.y);
  p.x *= limit; p.y *= limit;
  return p;
}

// Keep the unshifted interpolation object intact across render passes.
export function displayWithOffset(entity, offset) {
  if (!offset || !entity.renderPos || entity.dying) return;
  const base = entity.renderPos;
  const shown = entity.offsetPos ??= {x:0,y:0};
  shown.x = base.x + offset.x;
  shown.y = base.y + offset.y;
  entity.interpolatedPos = base;
  entity.renderPos = shown;
}
export function restorePose(entity) {
  if (entity.interpolatedPos && entity.renderPos === entity.offsetPos) entity.renderPos = entity.interpolatedPos;
  entity.interpolatedPos = null;
}
