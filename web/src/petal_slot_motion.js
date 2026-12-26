const SLOT_MOTION_REFERENCE_DISTANCE = 180;
const SLOT_MOTION_MAX_FRACTION = 0.24;
const SLOT_MOTION_MAX_PREDICTION_SECONDS = 0.25;

export function petalCopyTookDamage(previousCopy, currentCopy, threshold = 0.002) {
  return !!previousCopy && !previousCopy.loading && !currentCopy?.loading &&
    Number.isFinite(previousCopy.progress) && Number.isFinite(currentCopy?.progress) &&
    currentCopy.progress < previousCopy.progress - Math.max(0, threshold);
}

// Normal orbit motion belongs to the world sprite. In the card, show only
// deviation from that orbit; its nominal position/velocity cancel out.
export function petalSlotMotionOffset(copy, slotSize, elapsedSeconds = 0) {
  const { residualX = 0, residualY = 0, residualVx = 0, residualVy = 0 } = copy || {};
  if (!copy || copy.loading ||
    ![slotSize, elapsedSeconds, residualX, residualY, residualVx, residualVy].every(Number.isFinite) || slotSize <= 0)
    return { x: 0, y: 0 };
  const scale = slotSize / SLOT_MOTION_REFERENCE_DISTANCE;
  const t = Math.max(0, Math.min(SLOT_MOTION_MAX_PREDICTION_SECONDS, elapsedSeconds));
  const x = residualX + residualVx * t;
  const y = residualY + residualVy * t;
  const distance = Math.hypot(x, y);
  if (!Number.isFinite(distance) || distance === 0) return { x: 0, y: 0 };
  // Preserve the old slope near rest, then gradually compress larger contacts.
  const length = Math.min(slotSize * SLOT_MOTION_MAX_FRACTION,
    scale * 12 * Math.log1p(distance / 12));
  const factor = length / distance;
  return { x: x * factor, y: y * factor };
}
