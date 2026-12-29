// s_entity.c: Checks, made as the program is compiled, that the shared
// records (s_entity.h, m_value.h) have the original's layout. The game's
// data files, and code that reaches a field by its offset, depend on it.
// There is no code here.

#include "s_entity.h"

#include <stddef.h>

#include "m_value.h"
#include "retal.h"

STATIC_ASSERT(sizeof(Fp16_16) == 4, Fp16_16SizeCheck);
STATIC_ASSERT(offsetof(Fp16_16, i) == 2, Fp16_16IntegerOffsetCheck);
STATIC_ASSERT(sizeof(WorldCoordinate) == 2, WorldCoordinateSizeCheck);
STATIC_ASSERT(sizeof(Fp1_15) == 2, Fp1_15SizeCheck);
STATIC_ASSERT(sizeof(Angle) == 2, RetalAngleSizeCheck);
STATIC_ASSERT(sizeof(Vec3) == 6, Vec3SizeCheck);
STATIC_ASSERT(offsetof(Vec3, y) == 2, Vec3YOffsetCheck);
STATIC_ASSERT(offsetof(Vec3, z) == 4, Vec3ZOffsetCheck);
STATIC_ASSERT(sizeof(Fp1_15Vec3) == 6, Fp1_15Vec3SizeCheck);
STATIC_ASSERT(offsetof(Fp1_15Vec3, y) == 2, Fp1_15Vec3YOffsetCheck);
STATIC_ASSERT(offsetof(Fp1_15Vec3, z) == 4, Fp1_15Vec3ZOffsetCheck);
STATIC_ASSERT(sizeof(FpVec3) == 12, FpVec3SizeCheck);
STATIC_ASSERT(offsetof(FpVec3, y) == 4, FpVec3YOffsetCheck);
STATIC_ASSERT(offsetof(FpVec3, z) == 8, FpVec3ZOffsetCheck);
STATIC_ASSERT(sizeof(Mat3) == 18, Mat3SizeCheck);
STATIC_ASSERT(offsetof(Mat3, up) == 6, Mat3UpOffsetCheck);
STATIC_ASSERT(offsetof(Mat3, forward) == 12, Mat3ForwardOffsetCheck);
STATIC_ASSERT(sizeof(EntityTail) == 0x10, EntityTailSizeCheck);
// The Entity and its tails, from structs.inc.
STATIC_ASSERT(sizeof(EntitySteerView) == 7, EntitySteerViewSizeCheck);
STATIC_ASSERT(offsetof(EntitySteerView, turn_limit) == 6,
              EntitySteerViewTurnLimitCheck);
STATIC_ASSERT(sizeof(EntityMissileNav) == 11, EntityMissileNavSizeCheck);
STATIC_ASSERT(sizeof(EntityAnimView) == 11, EntityAnimViewSizeCheck);
STATIC_ASSERT(sizeof(EntityFighterView) == 16, EntityFighterViewSizeCheck);
STATIC_ASSERT(sizeof(EntityPatrolNav) == 6, EntityPatrolNavSizeCheck);
STATIC_ASSERT(sizeof(EntityCrashNav) == 4, EntityCrashNavSizeCheck);
STATIC_ASSERT(sizeof(Entity) == kEntityFullSize, EntitySizeCheck);
STATIC_ASSERT(sizeof(EntityLink) == 2, EntityLinkSizeCheck);
STATIC_ASSERT(sizeof(EntityDrawFn) == 2, EntityDrawFnSizeCheck);
STATIC_ASSERT(offsetof(Entity, next) == 0x00, EntityNextOffsetCheck);
STATIC_ASSERT(offsetof(Entity, sort_key) == 0x02, EntitySortKeyOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tree_low) == 0x04, EntityTreeLowOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tree_high) == 0x06, EntityTreeHighOffsetCheck);
STATIC_ASSERT(offsetof(Entity, next_sibling) == 0x08,
              EntityNextSiblingOffsetCheck);
STATIC_ASSERT(offsetof(Entity, first_child) == 0x0a,
              EntityFirstChildOffsetCheck);
STATIC_ASSERT(offsetof(Entity, pos) == 0x0c, EntityPosOffsetCheck);
STATIC_ASSERT(offsetof(Entity, view) == 0x18, EntityViewOffsetCheck);
STATIC_ASSERT(offsetof(Entity, pitch_idx) == 0x24, EntityRotIndex0OffsetCheck);
STATIC_ASSERT(offsetof(Entity, heading_idx) == 0x26,
              EntityRotIndex1OffsetCheck);
STATIC_ASSERT(offsetof(Entity, roll_idx) == 0x28, EntityRotIndex2OffsetCheck);
STATIC_ASSERT(offsetof(Entity, model_desc) == 0x2a,
              EntityModelDescriptorOffsetCheck);
STATIC_ASSERT(offsetof(Entity, draw_fn) == 0x2c, EntityDrawFnOffsetCheck);
STATIC_ASSERT(offsetof(Entity, hit_points) == 0x2e, EntityHitPointsOffsetCheck);
STATIC_ASSERT(offsetof(Entity, obj_class) == 0x30,
              EntityObjectClassOffsetCheck);
STATIC_ASSERT(offsetof(Entity, flags) == 0x32, EntityFlagsOffsetCheck);
STATIC_ASSERT(offsetof(Entity, expiry_tick) == 0x33,
              EntityExpiryTickOffsetCheck);
STATIC_ASSERT(offsetof(Entity, rot) == 0x35, EntityRotationOffsetCheck);
STATIC_ASSERT(offsetof(Entity, speed) == 0x47, EntitySpeedOffsetCheck);
STATIC_ASSERT(offsetof(Entity, update_fn) == 0x49, EntityUpdateFnOffsetCheck);
STATIC_ASSERT(offsetof(Entity, old_pos) == 0x4b, EntityOldPosOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail) == 0x51, EntityTailOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.steering.pitch_idx_frac) == 0x51,
              EntitySteeringPitchIdxFracOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.steering.heading_idx_x32) == 0x53,
              EntitySteeringHeadingIdxX32OffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.steering.roll_idx_frac) == 0x55,
              EntitySteeringRollIdxFracOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.steering.turn_limit) == 0x57,
              EntitySteeringTurnLimitOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.missile.target_node) == 0x58,
              EntityMissileTargetNodeOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.missile.steer_tick) == 0x5a,
              EntityMissileSteerTickOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.fighter.navigation.patrol.wp_base) == 0x58,
              EntityPatrolWpBaseOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.fighter.navigation.patrol.wp_end) == 0x5a,
              EntityPatrolWpEndOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.fighter.navigation.patrol.wp_cur) == 0x5c,
              EntityPatrolWpCurOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.fighter.navigation.crash.crash_x) == 0x58,
              EntityCrashXOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.fighter.navigation.crash.crash_z) == 0x5a,
              EntityCrashZOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.fighter.decoys_left) == 0x5e,
              EntityFighterDecoysLeftOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.fighter.ai_flags) == 0x5f,
              EntityFighterAiFlagsOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.fighter.ammo) == 0x60,
              EntityFighterAmmoOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.script.anim_pc) == 0x51,
              EntityScriptAnimPcOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.script.anim_dest) == 0x52,
              EntityScriptAnimDestOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.script.anim_loop_n) == 0x54,
              EntityScriptAnimLoopNOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.script.anim_loop_pc) == 0x55,
              EntityScriptAnimLoopPcOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.script.home_x) == 0x56,
              EntityScriptHomeXOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.script.home_y) == 0x58,
              EntityScriptHomeYOffsetCheck);
STATIC_ASSERT(offsetof(Entity, tail.script.home_z) == 0x5a,
              EntityScriptHomeZOffsetCheck);

// The model descriptor, which is at the start of each model in the game's
// geometry files.
STATIC_ASSERT(sizeof(ModelLodEntry) == 4, ModelLodEntrySizeCheck);
STATIC_ASSERT(offsetof(ModelLodEntry, data_offset) == 2,
              ModelLodDataOffsetCheck);
STATIC_ASSERT(sizeof(ModelDescriptor) == kModelDescriptorSize,
              ModelDescriptorSizeCheck);
STATIC_ASSERT(offsetof(ModelDescriptor, dot1_threshold) == 0x00,
              ModelDot1ThresholdOffsetCheck);
STATIC_ASSERT(offsetof(ModelDescriptor, dot1_pixel) == 0x02,
              ModelDot1PixelOffsetCheck);
STATIC_ASSERT(offsetof(ModelDescriptor, dot2_threshold) == 0x03,
              ModelDot2ThresholdOffsetCheck);
STATIC_ASSERT(offsetof(ModelDescriptor, dot2_pixel) == 0x05,
              ModelDot2PixelOffsetCheck);
STATIC_ASSERT(offsetof(ModelDescriptor, lod) == 0x06, ModelLodTableOffsetCheck);
STATIC_ASSERT(offsetof(ModelDescriptor, obj_class) == 0x1c,
              ModelObjectClassOffsetCheck);
STATIC_ASSERT(offsetof(ModelDescriptor, damage_score) == 0x1e,
              ModelDamageScoreOffsetCheck);
STATIC_ASSERT(offsetof(ModelDescriptor, strength) == 0x20,
              ModelStrengthOffsetCheck);
STATIC_ASSERT(offsetof(ModelDescriptor, damage_stage) == 0x22,
              ModelDamageStageOffsetCheck);
STATIC_ASSERT(offsetof(ModelDescriptor, extent_x) == 0x16,
              ModelExtentXOffsetCheck);
STATIC_ASSERT(offsetof(ModelDescriptor, extent_y) == 0x18,
              ModelExtentYOffsetCheck);
STATIC_ASSERT(offsetof(ModelDescriptor, extent_z) == 0x1a,
              ModelExtentZOffsetCheck);
STATIC_ASSERT(sizeof(ProjectedVertex) == kProjectedVertexSize,
              ProjectedVertexSizeCheck);
