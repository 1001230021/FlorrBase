import {
  isDropEntity,
  isPetalEntity,
  petalTypeFromEntity,
} from "./protocol.js";
import { state } from "./app_context.js";
import { isChainSnapshot } from "./chain_renderer.js";
import { MOB_IDS } from './generated_ids.js';
import {
  bloodSacrificeEffectType,
  chainEntityType,
  dandelionMissileType,
  entityHasState,
  entityVisualVariantFromFlags,
  fireflyLarvaType,
  hornetMissileType,
  petalTrapperType,
  spiderWebZoneType,
  stateDigging,
} from "./game_ids.js";

export function createSceneRenderPasses() {
  return {
    ground: [],
    underlay: [],
    world: [],
    petals: [],
    overlays: [],
    bosses: [],
    owner: null,
  };
}

export function collectSceneRenderPasses({
  scale,
  isEntityInRenderView,
  isBoss,
  passes = createSceneRenderPasses(),
}) {
  passes.ground.length = passes.underlay.length = passes.world.length = 0;
  passes.petals.length = passes.overlays.length = passes.bosses.length = 0;
  passes.owner = null;
  const owner = state.entities.get(state.ownerEntityId) || null;
  let segmentSlots, segmentLayers;

  for (const entity of state.entities.values()) {
    const snap = entity.snapshot;
    // Aggregate connections are topology only. Only ordinary Linker chains draw a segment.
    if (!snap || (snap.entityType === chainEntityType && !isChainSnapshot(snap.name)) ||
        !isEntityInRenderView(entity, scale)) continue;
    if (snap.entityId === state.ownerEntityId) {
      if (entityHasState(snap, stateDigging)) passes.ground.push(entity);
      else passes.owner = entity;
      continue;
    }

    if (isDropEntity(snap.entityType) || entityHasState(snap, stateDigging)) {
      // 掉落卡片固定在地形层，淡出和旋转不因实体 ID 排序越过生物。
      passes.ground.push(entity);
    } else if (snap.entityType === chainEntityType) {
      passes.underlay.push(entity);
    } else if (
      snap.entityType === spiderWebZoneType ||
      snap.entityType === bloodSacrificeEffectType
    ) {
      passes.ground.push(entity);
    } else if (snap.entityType===hornetMissileType && (snap.flags&1024) && snap.presentation?.variant===1) {
      passes.overlays.push(entity);
    } else if (isHornetMissileLayerEntity(snap)) {
      passes.underlay.push(entity);
    } else if (isMountedPetalLayerEntity(snap)) {
      passes.underlay.push(entity);
    } else if (isPetalEntity(snap.entityType)) {
      passes.petals.push(entity);
    } else {
      if (connectedSegmentTypes.has(snap.entityType)) {
        segmentSlots ??= [];
        segmentLayers ??= [];
        const depth = entityVisualVariantFromFlags(snap.flags);
        (segmentLayers[depth] ??= []).push(entity);
        segmentSlots.push(passes.world.length);
      }
      passes.world.push(entity);
      if (isBoss?.(snap)) passes.bosses.push(entity);
    }
  }

  // Three bits of depth. Preserve input order within each layer and leave
  // unrelated entities at their original positions.
  if (segmentSlots?.length > 1) {
    let slot = 0;
    for (let depth = segmentLayers.length - 1; depth >= 0; --depth) {
      const layer = segmentLayers[depth];
      if (!layer) continue;
      for (const entity of layer) passes.world[segmentSlots[slot++]] = entity;
    }
  }

  if (
    owner &&
    !passes.owner &&
    !passes.ground.includes(owner) &&
    isEntityInRenderView(owner, scale)
  )
    passes.owner = owner;

  return passes;
}

const connectedSegmentTypes = new Set([fireflyLarvaType, MOB_IDS.centipede, MOB_IDS.evil_centipede,
  MOB_IDS.desert_centipede, MOB_IDS.hel_centipede, MOB_IDS.leech]);

function isMountedPetalLayerEntity(snap) {
  return (
    snap &&
    isPetalEntity(snap.entityType) &&
    petalTypeFromEntity(snap.entityType) === petalTrapperType
  );
}

function isHornetMissileLayerEntity(snap) {
  return (
    snap &&
    !isPetalEntity(snap.entityType) &&
    !isDropEntity(snap.entityType) &&
    (snap.entityType === hornetMissileType ||
      snap.entityType === dandelionMissileType)
  );
}
