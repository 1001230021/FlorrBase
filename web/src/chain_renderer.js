import { drawFlowerDisc } from "./flower_renderer.js";
import { detachmentAppearance, detachmentGeometry } from "./native_ghost_renderer.js";

const CHAIN_PREFIX = "chain:";

export function parseChainSnapshot(name) {
  const parts = String(name || "").split(":");
  if ((parts.length !== 8 && parts.length !== 9) || parts[0] !== "chain") return null;
  const values = parts.slice(1).map(Number);
  if (values.some((value) => !Number.isFinite(value))) return null;
  const [aId, aGeneration, bId, bGeneration, maxLength, integrity, tension] = values;
  const elasticity = values.length >= 8 ? values[7] : -1;
  if (!Number.isSafeInteger(aId) || !Number.isSafeInteger(bId) || aId < 0 || bId < 0 ||
      aId > 0xffffffff || bId > 0xffffffff || !/^\d+$/.test(parts[2]) || !/^\d+$/.test(parts[4])) return null;
  const aGenerationExact = BigInt(parts[2]), bGenerationExact = BigInt(parts[4]);
  if (aGenerationExact <= 0n || bGenerationExact <= 0n ||
      aGenerationExact > 0xffffffffffffffffn || bGenerationExact > 0xffffffffffffffffn) return null;
  return { aId, aGeneration, bId, bGeneration, maxLength, integrity, tension, elasticity,
    aGenerationKey: aGenerationExact.toString(16).padStart(16, "0"),
    bGenerationKey: bGenerationExact.toString(16).padStart(16, "0") };
}

export function parsePallidNetworkSnapshot(name) {
  const parts = String(name || "").split(":");
  if (parts.length !== 7 || parts[0] !== "pallidchain") return null;
  const values = parts.slice(1).map(Number);
  if (values.some(value => !Number.isFinite(value))) return null;
  const [aId, aGeneration, bId, bGeneration, width, tension] = values;
  if (![aId,bId].every(value => Number.isSafeInteger(value) && value >= 0 && value <= 0xffffffff) ||
      !/^\d+$/.test(parts[2]) || !/^\d+$/.test(parts[4]) || width <= 0) return null;
  const aExact = BigInt(parts[2]), bExact = BigInt(parts[4]);
  if (aExact <= 0n || bExact <= 0n || aExact > 0xffffffffffffffffn || bExact > 0xffffffffffffffffn) return null;
  return { aId, bId, width, tension, aGenerationKey: aExact.toString(16).padStart(16,'0'),
    bGenerationKey: bExact.toString(16).padStart(16,'0') };
}

export function isChainSnapshot(name) {
  return String(name || "").startsWith(CHAIN_PREFIX);
}

export function drawChain(ctx, first, second, tension = 0) {
  if (!first || !second) return;
  const a = first.pos;
  const b = second.pos;
  const dx = b.x - a.x;
  const dy = b.y - a.y;
  const distance = Math.hypot(dx, dy);
  if (!(distance > 1)) return;

  ctx.save();
  ctx.lineCap = "round";
  ctx.lineJoin = "round";
  ctx.strokeStyle = tension > 0.65 ? "#f0f2f2" : "#d8dddd";
  ctx.lineWidth = 3.2;
  ctx.beginPath();
  ctx.moveTo(a.x, a.y);
  ctx.lineTo(b.x, b.y);
  ctx.stroke();
  ctx.restore();
}

const aggregatePalette = Object.freeze({ fill: "#e3dfd2", border: "#40444b" });

// A solid aggregate can use the same animated outline as a detached flower
// without warping a texture through two offscreen canvases.
export function drawAggregateBody(ctx, radius, worldRadius, time, seed, value) {
  if (!(radius > 0)) return;
  const { palette, opacity } = detachmentAppearance(aggregatePalette, value);
  const points = value > 0 ? detachmentGeometry(worldRadius, time, seed, value).points : null;
  ctx.save();
  ctx.globalAlpha *= opacity;
  drawFlowerDisc(ctx, radius, palette, false, points);
  ctx.restore();
}
