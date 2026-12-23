import { isPetalEntity } from "./protocol.js";
import { clientRuntimeConfig as config } from "./client_config.js";

const snapshotWindow = .12;

export function syncEntityRenderToSnapshot(entity, snap) {
  if (!entity || !snap?.pos) return;
  entity.renderPos = { x: snap.pos.x, y: snap.pos.y };
  entity.interpolatedPos = null;
  entity.prediction = null;
  if (entity.gait) entity.gait = null;
  if (Number.isFinite(snap.angle)) entity.renderAngle = snap.angle;
  entity.renderRadius = snap.radius;
  entity.radiusMotion = null;
  entity.positionMotion = null;
}

export function sampleSnapshotRadius(entity, snap, previous) {
  if (!Number.isFinite(snap?.radius) || snap.radius < 0 || snap.radius === previous?.radius) return;
  entity.radiusMotion = { from: Number.isFinite(entity.renderRadius) ? entity.renderRadius : previous?.radius ?? snap.radius,
    to: snap.radius, age: 0 };
}

export function stepSnapshotRadius(entity, dt) {
  const motion = entity.radiusMotion;
  if (!motion) { entity.renderRadius = entity.snapshot?.radius; return; }
  motion.age = Math.min(snapshotWindow, motion.age + Math.max(0, Number(dt) || 0));
  entity.renderRadius = motion.from + (motion.to - motion.from) * (motion.age / snapshotWindow);
  if (motion.age >= snapshotWindow) entity.radiusMotion = null;
}

// Normalize the FBT response curve over a finite window. A new sample
// on one axis does not delay the other. Never extrapolate past the target.
function stepRemotePosition(entity, target, dx, dy, time) {
  const m = entity.positionMotion ??= { x:0, y:0, leftX:0, leftY:0 };
  if (m.x !== target.x || !m.leftX) { m.x = target.x; m.leftX = snapshotWindow; }
  if (m.y !== target.y || !m.leftY) { m.y = target.y; m.leftY = snapshotWindow; }
  const rate = config.entityRenderLerpRate;
  const response = -Math.expm1(-rate*time);
  const kx = time >= m.leftX - 1e-12 ? 1 : response / -Math.expm1(-rate*m.leftX);
  const ky = m.leftY === m.leftX ? kx :
    time >= m.leftY - 1e-12 ? 1 : response / -Math.expm1(-rate*m.leftY);
  entity.renderPos.x = kx === 1 ? target.x : entity.renderPos.x + dx*kx;
  entity.renderPos.y = ky === 1 ? target.y : entity.renderPos.y + dy*ky;
  m.leftX = dx && kx < 1 ? m.leftX-time : 0;
  m.leftY = dy && ky < 1 ? m.leftY-time : 0;
}

// 所有目标均来自已确认快照；输入、速度和收包年龄不参与位置计算。
export function stepSnapshotPose(entity, dt, isOwner = false) {
  const snap = entity?.snapshot;
  if (!snap?.pos || !Number.isFinite(snap.pos.x) || !Number.isFinite(snap.pos.y)) return;
  if (!entity.renderPos || !Number.isFinite(entity.renderPos.x) || !Number.isFinite(entity.renderPos.y)) {
    syncEntityRenderToSnapshot(entity, snap); return true;
  }
  const dx = snap.pos.x - entity.renderPos.x, dy = snap.pos.y - entity.renderPos.y;
  if (entity.positionMotion && (isOwner || (dx === 0 && dy === 0))) entity.positionMotion = null;
  if (dx === 0 && dy === 0 && snap.angle === entity.renderAngle) return;
  const time = Number.isFinite(dt) ? Math.max(0, dt) : 0;
  const petal = isPetalEntity(snap.entityType);
  const threshold = (isOwner ? config.ownerRenderSnapBaseDistance : config.renderSnapBaseDistance) + Math.max(0, snap.radius || 0) * 3;
  if (dx * dx + dy * dy >= threshold * threshold) {
    syncEntityRenderToSnapshot(entity, snap); return true;
  }
  if (petal || isOwner) {
    const rate = petal ? config.petalRenderLerpRate : config.ownerRenderLerpRate;
    const k = -Math.expm1(-rate * time);
    entity.renderPos.x += dx * k; entity.renderPos.y += dy * k;
  } else if (dx || dy) {
    stepRemotePosition(entity, snap.pos, dx, dy, time);
  }
  if (!Number.isFinite(snap.angle) || snap.angle === entity.renderAngle) return;
  if (!Number.isFinite(entity.renderAngle)) { entity.renderAngle = snap.angle; return; }
  const angleRate = petal ? config.petalAngleLerpRate : isOwner ? config.ownerAngleLerpRate : config.entityAngleLerpRate;
  const delta = Math.atan2(Math.sin(snap.angle - entity.renderAngle), Math.cos(snap.angle - entity.renderAngle));
  entity.renderAngle += delta * -Math.expm1(-angleRate * time);
}
