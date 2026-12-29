// r_render3d.c: The 3-D renderer (r_render3d.h, r_local.h).
//
// In the order of the file: how much detail a model gets, the cull, the draw
// routines and the walk that calls them, the face stream, the two front ends
// that prepare a mesh's vertices for it, and the cut at the near plane.

#include "r_render3d.h"

#include <setjmp.h>
#include <string.h>

#include "m_math.h"
#include "retal.h"
#include "m_segments.h"
#include "m_value.h"
#include "r_local.h"
#include "v_video.h"
#include "r_view.h"
#include "s_entity.h"
#include "s_objects.h"
#include "s_player.h"
#include "s_sortie.h"

enum {
  // The depth of the near plane: 64 units (256 feet). The number is written
  // out in other places, which have to change with it: NearClipToPlane, as
  // half of it with 8 fraction bits (4096); NearClampAxis, as a shift by 5;
  // kGroundDotNearDepth in r_view.c; and the target's marker and scope in
  // cockpit.c (DrawTargetBox and DrawMfdTargetIntel).
  kRendererNearClipDepth = 32
};

SceneRenderState g_scene_render;
Renderer g_renderer;

// One size of the explosion's picture. The offsets are in the units that
// BlitSpriteCentered takes, in the Seg6 region.
typedef struct ExplosionSpriteLod {
  uint16_t source_offset;  // the first of its six frames
  uint16_t frame_stride;   // from one frame to the next
  uint8_t half_width;      // pixels
  uint8_t half_height;     // rows
} ExplosionSpriteLod;

// The eight sizes of the explosion, and how far away it is drawn in each.
// DrawExplosionSprite has the distances, as depths. (ExplosionSpriteLodTable,
// bb0e.)
static const ExplosionSpriteLod kExplosionSpriteLod[8] = {
    {0x404c, 0x0480, 24, 24},  // 48 x 48, to 1.2 miles
    {0x5b4c, 0x0200, 16, 16},  // 32 x 32, to 1.7
    {0x674c, 0x0120, 12, 12},  // 24 x 24, to 2.3
    {0x6e0c, 0x0080, 8, 8},    // 16 x 16, to 3.5
    {0x710c, 0x0060, 8, 6},    // 16 x 12, to 4.7
    {0x734c, 0x0020, 4, 4},    //  8 x 8,  to 7.0
    {0x740c, 0x0018, 4, 3},    //  8 x 6,  to 9.3
    {0x749c, 0x0010, 4, 2}};   //  8 x 4,  to 12.4

// The search trees the cull goes through, each table ending in 0. The first
// table is for the war zone, the second for outside it, where only what the
// player has fired or dropped is drawn. The main view's cull runs before this
// frame's simulation, so it finds the trees as the last frame left them. The
// missile camera's runs after it. (SceneCullRoots, 30d8, and
// OutOfWarZoneCullRoots, 30ce.)
static EntityPtr *const kSceneCullRoots[] = {
    &g_scene.cannon_spatial_root,
    &g_scene.peer_missile_spatial_root,
    &g_scene.ai_missile_pool.active.spatial_root,
    &g_scene.player_missile_pool.active.spatial_root,
    &g_scene.chaff_pool.active.spatial_root,
    &g_scene.flare_pool.active.spatial_root,
    &g_scene.ai_decoy_pool.active.spatial_root,
    &g_scene.sam_missile_pool.active.spatial_root,
    &g_scene.groups[kSceneGroupStatic].spatial_root,
    &g_scene.groups[kSceneGroupWreck].spatial_root,
    &g_scene.groups[kSceneGroupEnemyArmor].spatial_root,
    &g_scene.groups[kSceneGroupRouteTraffic].spatial_root,
    &g_scene.groups[kSceneGroupTrain].spatial_root,
    &g_scene.groups[kSceneGroupShipAndFriendlyArmor].spatial_root,
    &g_scene.groups[kSceneGroupScriptedFlight].spatial_root,
    &g_scene.groups[kSceneGroupAiFighter].spatial_root,
    0};
static EntityPtr *const kOutOfWarZoneCullRoots[] = {
    &g_scene.cannon_spatial_root,
    &g_scene.player_missile_pool.active.spatial_root,
    &g_scene.chaff_pool.active.spatial_root,
    &g_scene.flare_pool.active.spatial_root, 0};

uint8_t g_scene_cull_range_hi = 40;
uint8_t g_lod_depth_halve = 1;

// The offset of entry `n` of ModelDescriptor.lod, and whether the depth is
// beyond its threshold.
#define LodEntryOffset(n) (6 + (n) * sizeof(ModelLodEntry))
#define LodExceeded(n) (lod_depth > LoadLeI16(model + LodEntryOffset(n)))

// asm: SelectLodAndRenderMesh bb91..bbf2
void GeometrySelectLod(uint16_t model_offset, int16_t view_depth,
                       GeometryLodSelection *selection) {
  const uint8_t *model = g_scene.geometry.bytes + model_offset;
  uint16_t entry_offset;
  uint16_t lod_offset;
  uint16_t vertex_bytes;
  // Half the depth at full detail, which puts off the change to a simpler
  // mesh. The two lower settings go by the whole depth.
  int16_t lod_depth =
      g_lod_depth_halve != 0 ? SarI16_1(view_depth) : view_depth;
  int16_t threshold;
  uint16_t vertex_count_minus_one;

  if (lod_depth > LoadLeI16(model)) {
    selection->kind = kGeometryLodDot1;
    selection->pixel = model[2];
    return;
  }
  if (lod_depth > LoadLeI16(model + 3)) {
    selection->kind = kGeometryLodDot2;
    selection->pixel = model[5];
    return;
  }
  // The first threshold that the depth exceeds gives the mesh. If it exceeds
  // none, the model is within four times its radius (twice at the lower
  // settings), because the last threshold is the radius. It then may reach
  // past the camera, so the near front end draws it.
  selection->kind = kGeometryLodFar;
  if (LodExceeded(0)) {
    entry_offset = LodEntryOffset(0);
  } else if (LodExceeded(1)) {
    entry_offset = LodEntryOffset(1);
  } else if (LodExceeded(2)) {
    entry_offset = LodEntryOffset(2);
  } else {
    entry_offset = LodEntryOffset(3);
    threshold = LoadLeI16(model + entry_offset);
    if (lod_depth <= threshold) {
      // Wholly behind the camera. This never happens in the game, since the
      // cull has already left such models out.
      if ((int16_t)((uint16_t)lod_depth << 1) <
          SubI16(0u, (uint16_t)threshold)) {
        selection->kind = kGeometryLodCulled;
        return;
      }
      selection->kind = kGeometryLodNear;
    }
  }
  lod_offset = model_offset + entry_offset + LoadLe16(model + entry_offset + 2);
  // In place of a mesh there may be another dot: 0xff and its colour.
  vertex_count_minus_one = g_scene.geometry.bytes[lod_offset];
  if (vertex_count_minus_one == 0xff) {
    selection->kind = kGeometryLodDot2;
    selection->pixel = g_scene.geometry.bytes[lod_offset + 1];
    return;
  }
  vertex_bytes = (vertex_count_minus_one + 1) * kProjectedVertexSize;
  selection->pixel = 0;
  selection->vertex_count_minus_one = vertex_count_minus_one;
  selection->vertex_offset = lod_offset + 1;
  selection->face_stream_offset = (selection->vertex_offset + vertex_bytes);
}

#undef LodExceeded
#undef LodEntryOffset

// The draw takes nothing but Entities, and the explosions are not Entities
// here (CombatExplosion). So each gets one for the frame, in a scratch area
// of the Seg3 region.
static inline EntityPtr ScratchEntity(uint16_t index) {
  return EntityAt(kSceneRenderScratchStart + index * kEntityFullSize);
}

// The scratch Entity of explosion `index` of this frame.
static inline EntityPtr ExplosionEntity(uint16_t index) {
  return ScratchEntity((uint8_t)(kSceneRenderFirstExplosionEntity + index));
}

static void ZeroEntity(EntityPtr entity) {
  memset(entity, 0, kEntityFullSize);
}

// Empties the two lists of the cull and clears its counters.
// port-only: byte saver; the original repeats this at each use.
static void ClearCullLists(void) {
  g_scene_render.pass_head = 0;
  g_scene_render.fail_head = 0;
#if RETAL_FRAME_COUNTERS
  g_scene_render.visited_count = 0;
  g_scene_render.visible_count = 0;
  g_scene_render.culled_count = 0;
  g_scene_render.rendered_count = 0;
#endif  // RETAL_FRAME_COUNTERS
  g_scene_render.explosion_count = 0;
}

void SceneRenderInitialize(void) {
  ClearCullLists();
}

// Adds an Entity to the pass tree (SceneRenderState). Of two with the same key
// the one added last is drawn last, over the other.
static inline void InsertPassEntity(EntityPtr new_entity, int16_t key) {
  EntityPtr current;

  new_entity->sort_key = key;
  new_entity->next_sibling = 0;
  new_entity->first_child = 0;
  if (g_scene_render.pass_head == 0) {
    g_scene_render.pass_head = new_entity;
    return;
  }
  current = g_scene_render.pass_head;
  for (;;) {
    EntityPtr next;

    if (key > (int16_t)current->sort_key) {
      next = EntityAt(current->first_child);
      if (next == 0) {
        current->first_child = EntityLinkOf(new_entity);
        return;
      }
    } else {
      next = EntityAt(current->next_sibling);
      if (next == 0) {
        current->next_sibling = EntityLinkOf(new_entity);
        return;
      }
    }
    current = next;
  }
}

// Adds an Entity to the list of those out of view.
static inline void InsertFailEntity(EntityPtr entity) {
  entity->next_sibling = EntityLinkOf(g_scene_render.fail_head);
  g_scene_render.fail_head = entity;
  RETAL_COUNT(g_scene_render.culled_count);
}

// asm: WalkSpatialTreeInBox 31b3..3369
// Works out where an Entity is as seen from the camera (Entity.view), and
// puts it in the pass tree if it is in view, or else on the list of the rest.
//
// The test is generous. It allows 45 degrees to each side, up and down, where
// the screen shows about 32 degrees to a side. On top of that comes the
// model's radius, which is in whole units and so counts double against the
// half scale of Entity.view.
//
// The sort key is the depth of the model's far side: its depth plus half the
// radius. What is not `solid`, a flat object such as a runway, is given a
// depth of 10000, farther than nearly anything else, so that whatever stands
// on it is drawn over it.
// (TransformEntityAndCull, 3254.)
static void ProjectAndClassifyEntityBounds(EntityPtr entity, int16_t radius,
                                           uint16_t solid) {
  Vec3 relative;
  int16_t x;
  int16_t y;
  int16_t key;

  // Subtract the fractions too: without their borrow the whole units can be
  // one too many.
  relative.x = (entity->pos.x.bits - g_view.camera.position.x.bits) >> 16;
  relative.y = (entity->pos.y.bits - g_view.camera.position.y.bits) >> 16;
  relative.z = (entity->pos.z.bits - g_view.camera.position.z.bits) >> 16;

  entity->view.x.bits =
      ScalarProductInline(&relative, &g_view.camera.matrix.right);
  entity->view.y.bits =
      ScalarProductInline(&relative, &g_view.camera.matrix.up);
  entity->view.z.bits =
      ScalarProductInline(&relative, &g_view.camera.matrix.forward);

  // Behind the camera by twice the radius or more: the key is at half scale.
  key = entity->view.z.i;
  if (key < 0) {
    key = NegI16(key);
    if (key >= radius) {
      InsertFailEntity(entity);
      return;
    }
    key = NegI16(key);
  }
  // Too far to a side, then too far up or down.
  x = entity->view.x.i;
  if (x < 0) {
    x = NegI16(x);
  }
  if (SubI16(x, radius) >= key) {
    InsertFailEntity(entity);
    return;
  }
  y = entity->view.y.i;
  if (y < 0) {
    y = NegI16(y);
  }
  if (SubI16(y, radius) >= key) {
    InsertFailEntity(entity);
    return;
  }
  // Behind the camera by more than the radius, so all of it is behind.
  radius = (uint16_t)radius >> 1;
  key = AddI16(key, radius);
  if (key < 0) {
    InsertFailEntity(entity);
    return;
  }
  if (!solid) {
    key = AddI16(10000, radius);
  }
  RETAL_COUNT(g_scene_render.visible_count);
  InsertPassEntity(entity, key);
}

// The same, with the radius (the last threshold) and whether it has a height
// taken from the Entity's model.
static void ProjectAndClassifyEntity(EntityPtr entity) {
  ConstModelDescriptorPtr descriptor = ModelDescriptorAt(entity->model_desc);

  ProjectAndClassifyEntityBounds(entity, descriptor->lod[3].threshold,
                                 descriptor->extent_y != 0);
}

// asm: WalkSpatialTreeInBox 31b3..3369
// What the cull does with each Entity that a tree walk finds near the camera.
// Returning 0 lets the walk go on.
static uint8_t CullVisitor(EntityPtr entity) {
  RETAL_COUNT(g_scene_render.visited_count);
  ProjectAndClassifyEntity(entity);
  return 0;
}

// asm: CullAndSortScene 343e..357b
// The cull's look at the clouds. They are in no search tree, and all have
// drifted alike (SceneRenderState).
static inline void VisitClouds(const FpVec3 *player_position,
                               uint16_t cull_half_extent) {
  EntityPtr entity = g_scene.groups[kSceneGroupClouds].entity_list;
  uint16_t expanded = cull_half_extent;
  uint16_t width;
  int16_t x_min;
  int16_t z_min;

  if (entity == 0) {
    return;
  }
  g_scene_render.cloud_drift_x +=
      Mul16(g_frame_delta, g_scene_render.cloud_drift_x_rate);
  g_scene_render.cloud_drift_z +=
      Mul16(g_frame_delta, g_scene_render.cloud_drift_z_rate);
  // Look 4096 units (3.1 miles) farther than for objects, but no farther
  // than 16383 (12.4 miles).
  expanded += 4096;
  if (expanded >= 16384) {
    expanded = 16383;
  }
  // The south-west corner of the square around the player. A cloud is drawn
  // at its stored position less the drift, so to compare stored positions the
  // drift is added here. In the loop, what is west or south of the corner
  // wraps to a large number and fails the same comparison.
  x_min = (uint16_t)player_position->x.i +
          (uint16_t)(g_scene_render.cloud_drift_x >> 16) - expanded;
  z_min = (uint16_t)player_position->z.i +
          (uint16_t)(g_scene_render.cloud_drift_z >> 16) - expanded;
  width = expanded << 1;
  // Moving the camera by the drift gives the same places in view as moving
  // each cloud back by it. It is moved back after the loop.
  g_view.camera.position.x.bits += g_scene_render.cloud_drift_x;
  g_view.camera.position.z.bits += g_scene_render.cloud_drift_z;
  while (entity != 0) {
    if ((uint16_t)(entity->pos.x.i - x_min) < width &&
        (uint16_t)(entity->pos.z.i - z_min) < width) {
      RETAL_COUNT(g_scene_render.visited_count);
      ProjectAndClassifyEntity(entity);
    }
    entity = EntityAt(entity->next);
  }
  g_view.camera.position.x.bits -= g_scene_render.cloud_drift_x;
  g_view.camera.position.z.bits -= g_scene_render.cloud_drift_z;
}

// asm: WalkSpatialTreeAroundPlayer 31ab..31b3 -> WalkSpatialTreeInBox
// asm: CullAndSortScene 343e..357b
void SceneRenderCullAndOrder(const FpVec3 *player_position,
                             uint16_t cull_half_extent,
                             uint8_t player_state_flags) {
  AaBbWindow window;
  EntityPtr *const *roots;

  window.x_min = SatSubI16(g_view.camera.position.x.i, cull_half_extent);
  window.x_max = SatAddI16(g_view.camera.position.x.i, cull_half_extent);
  window.z_min = SatSubI16(g_view.camera.position.z.i, cull_half_extent);
  window.z_max = SatAddI16(g_view.camera.position.z.i, cull_half_extent);

  ClearCullLists();
  // Bit 0 is kPlayerStateOutOfWarZone.
  for (roots = (player_state_flags & 0x01) != 0 ? kOutOfWarZoneCullRoots
                                                : kSceneCullRoots;
       *roots != 0; ++roots) {
    (void)WalkSpatialTreeInBox(**roots, &window, CullVisitor);
  }
  VisitClouds(player_position, cull_half_extent);
}

// asm: RenderExplosion ba77..bb3e
// Draws an explosion: a fireball that always faces the camera. It is a
// picture and not a model. Its distance picks one of eight sizes, and the
// time it has left one of six frames.
static inline void DrawExplosionSprite(ConstEntityPtr entity) {
  uint16_t depth;
  uint16_t flags;
  uint8_t lod_index = 0;
  const ExplosionSpriteLod *lod;
  int16_t age;
  uint16_t frame;
  uint16_t source_offset;
  PlanarPoint center;

  // Behind the camera, or closer than the near plane.
  if (entity->view.z.i < kRendererNearClipDepth) {
    return;
  }
  // A smaller blast is drawn as if it were farther away: the burst of a
  // cannon round (bit 0) at twice its depth. With bit 1 as well it would be
  // eight times, but no explosion has both. Bit 1 alone does nothing.
  // (enum BlastSize, s_combat.h.)
  depth = entity->view.z.i;
  flags = entity->flags;
  if ((flags & 1) != 0) {
    depth <<= 1;
    if ((flags & 2) != 0) {
      if ((depth >> 8) >= 32) {
        return;
      }
      depth <<= 2;
    }
  }
  // Too far to see: a depth of 8192 is 12.4 miles.
  if ((depth >> 8) >= 32) {
    return;
  }
  // The eight sizes end at depths 768, 1152, 1536, 2304, 3072, 4608, 6144 and
  // 8192. These double every second step, so three tests find the size, each
  // on a depth scaled down by the ones before.
  if ((depth >> 8) >= 9) {
    lod_index = 4;
    depth >>= 2;
  }
  if (depth >= 1152) {
    lod_index += 2;
    depth >>= 1;
  }
  if ((depth >> 8) >= 3) {
    ++lod_index;
  }
  lod = &kExplosionSpriteLod[lod_index];

  // The first frame stays until 50 ticks (half a second) before the end.
  // The other five follow, 10 ticks each.
  age = g_game_tick - entity->expiry_tick;
  if (age >= 0) {
    return;
  }
  age = AddI16(age, 50);
  frame = age < 0 ? 0 : (uint8_t)(1 + (uint16_t)age / 10);
  source_offset = (lod->source_offset + frame * lod->frame_stride);
  center.x =
      Idiv32x16(Fp16_16ToSigned24(entity->view.x.bits), entity->view.z.i) +
      g_renderer.center_x;
  center.y =
      Idiv32x16(Fp16_16ToSigned24(entity->view.y.bits), entity->view.z.i) +
      g_renderer.center_y;
  BlitSpriteCentered(Seg6At(0), source_offset, center.y, center.x,
                     lod->half_width, lod->half_height, g_planar.right_x,
                     g_planar.bottom_y);
}

static inline void FinishMeshDraw(void) {
  RETAL_COUNT(g_scene_render.rendered_count);
}

// The four draw routines, one for each EntityDrawKind that Entity.draw_fn can
// hold. SceneDrawEntity below picks the one to call.
static void SceneDrawDirect(EntityPtr entity) {
  (void)RendererRenderMesh(entity);
  FinishMeshDraw();
}

static void SceneDrawOriented(EntityPtr entity) {
  (void)RendererRenderOrientedMesh(entity);
  FinishMeshDraw();
}

// For the shadow of the player's aircraft.
static void SceneDrawPlanarOriented(EntityPtr entity) {
  (void)RendererRenderOrientedPlanarMesh(entity);
  FinishMeshDraw();
}

static void SceneDrawExplosion(EntityPtr entity) {
  DrawExplosionSprite(entity);
  RETAL_COUNT(g_scene_render.rendered_count);
}

// The call through Entity.draw_fn (DrawPassTree 3381).
static void SceneDrawEntity(EntityPtr entity) {
  switch (entity->draw_fn) {
    case kEntityDrawDirect:
      SceneDrawDirect(entity);
      break;
    case kEntityDrawOriented:
      SceneDrawOriented(entity);
      break;
    case kEntityDrawPlanarOriented:
      SceneDrawPlanarOriented(entity);
      break;
    case kEntityDrawExplosion:
      SceneDrawExplosion(entity);
      break;
    default:
      break;
  }
}

// asm: UpdatePlayerEntityAndShadow 33be..343e
void SceneRenderProjectPlayerAircraft(uint8_t player_alive) {
  const SceneAircraftModelSet *models;
  EntityPtr player = PlayerEntity();
  EntityPtr shadow = PlayerShadowEntity();
  uint8_t mode_test;

  // This must happen in every view and even without an aircraft, because
  // enemy missiles steer by the player's Entity. An Entity's pitch and heading
  // run the opposite way from the player's, hence the inversion, which is
  // negation but for a third of a degree. The flags are left alone: they hold
  // the landing gear.
  player->pos = g_player.position;
  player->pitch_idx = (~g_player.pitch) & kAngleEvenMask;
  player->heading_idx = (~g_player.heading) & kAngleEvenMask;
  player->roll_idx = g_player.roll;
  BuildEntityMatrixFromAngles(player);

  // The views from inside the aircraft do not show it. They are those before
  // kViewModeBehindPlane and the two with no panel, for which mode_test
  // becomes 0.
  if (player_alive != 1 || g_view.mode < kViewModeBehindPlane) {
    return;
  }
  mode_test = g_view.mode - kViewModeCockpitNoPanel;
  mode_test >>= 1;
  if (mode_test == 0) {
    return;
  }
  models = &g_scene.aircraft_models[g_player_aircraft_model];

  player->model_desc = models->body.offset;
  player->draw_fn = kEntityDrawOriented;
  ProjectAndClassifyEntity(player);

  // The shadow lies under the aircraft, 8 units (32 feet) above the ground,
  // and turns with it. Set field by field, because the record is shorter than
  // an Entity (kSceneFixedEntitySize): clearing a whole one would wipe out
  // the first cannon round behind it.
  shadow->pos.x = g_player.position.x;
  shadow->pos.y.f = 0;
  shadow->pos.y.i = -8;
  shadow->pos.z = g_player.position.z;
  shadow->model_desc = models->shadow.offset;
  shadow->draw_fn = kEntityDrawPlanarOriented;
  shadow->rot = player->rot;
  ProjectAndClassifyEntity(shadow);
}

// asm: AddExplosionsToView 42db..431a
void SceneRenderProjectExplosion(const FpVec3 *position, uint16_t expiry_tick,
                                 uint8_t flags) {
  uint16_t index;
  EntityPtr entity;

  index = g_scene_render.explosion_count++;
  entity = ExplosionEntity((uint8_t)index);
  ZeroEntity(entity);
  entity->pos = *position;
  entity->expiry_tick = expiry_tick;
  entity->flags = flags;
  entity->draw_fn = kEntityDrawExplosion;
  // An explosion has no model. It counts as solid, with a radius of 10 units.
  ProjectAndClassifyEntityBounds(entity, 10, 1);
}

// asm: DrawPassTree 3369..338b
// Draws the pass tree from the farthest Entity to the nearest.
static void DrawPassTree(EntityPtr node) {
  while (node != 0) {
    if (node->first_child != 0) {
      DrawPassTree(EntityAt(node->first_child));
    }
    SceneDrawEntity(node);
    node = EntityAt(node->next_sibling);
  }
}

void SceneRenderDraw(void) {
#if RETAL_FRAME_COUNTERS
  g_scene_render.rendered_count = 0;
#endif  // RETAL_FRAME_COUNTERS
  DrawPassTree(g_scene_render.pass_head);
}

enum {
  kFaceColorPairCount = 34
};

// How a face is filled. The face stream gives a number, and these two tables
// turn it into a pair of colours, one from each, which selects the fill
// (SelectSpanFill, r_local.h). So a new entry goes into both. 0..15 are
// plain, 16..31 are checkerboards of two colours, 32 is black on one pixel in
// four and 33 white on every other pixel. (Seg2FaceColorPairTable, 09b8, for
// the VGA.)
static const uint8_t kFaceColorLow[kFaceColorPairCount] = {
    0x00, 0x0d, 0x09, 0x0b, 0x08, 0x03, 0x0e, 0x09,
    0x04, 0x0a, 0x06, 0x01, 0x02, 0x07, 0x0c, 0x0f,
    0x01, 0x01, 0x02, 0x07, 0x0c, 0x0b, 0x08, 0x0f,
    0x0e, 0x09, 0x04, 0x09, 0x03, 0x08, 0x0d, 0x0d,
    0x20, 0x1f};
static const uint8_t kFaceColorHigh[kFaceColorPairCount] = {
    0x00, 0x0d, 0x09, 0x0b, 0x08, 0x03, 0x0e, 0x09,
    0x04, 0x0a, 0x06, 0x01, 0x02, 0x07, 0x0c, 0x0f,
    0x00, 0x02, 0x07, 0x0c, 0x0f, 0x08, 0x03, 0x0e,
    0x09, 0x04, 0x01, 0x02, 0x02, 0x07, 0x06, 0x0f,
    0x20, 0x1f};

STATIC_ASSERT(sizeof(ViewVertexPrimary) == kProjectedVertexSize,
              ViewVertexPrimarySize);
STATIC_ASSERT(sizeof(ViewVertexSecondary) == kProjectedVertexSize,
              ViewVertexSecondarySize);
STATIC_ASSERT(sizeof(ViewVertexPrimary) * kRendererMaxVertices == 0x4b0,
              ViewVertexSecondaryPlaneOffset);
STATIC_ASSERT(sizeof(ViewVertexScratch) == 0x960, ViewVertexScratchSize);

void RendererBegin(const Mat3 *view_matrix, int16_t center_x, int16_t center_y,
                   int16_t right_x, int16_t bottom_y_exclusive) {
  g_renderer.view_matrix = *view_matrix;
  g_renderer.center_x = center_x;
  g_renderer.center_y = center_y;
  PlanarBegin(right_x, bottom_y_exclusive);
}

// The place on the screen of the middle of an Entity: 256 * x / depth from
// the middle of the view, and the same for y. Everything in this file is
// projected in this way.
static inline enum RendererStatus ProjectViewPoint(const Entity *entity,
                                                   PlanarPoint *point) {
  int32_t x_numerator = Fp16_16ToSigned24(entity->view.x.bits);
  int32_t y_numerator = Fp16_16ToSigned24(entity->view.y.bits);
  int16_t depth = entity->view.z.i;

  if (depth < kRendererNearClipDepth) {
    return kRendererProjectionTrap;
  }
  point->x = (Idiv32x16(x_numerator, depth) + g_renderer.center_x);
  point->y = (Idiv32x16(y_numerator, depth) + g_renderer.center_y);
  return kRendererOk;
}

// The byte offset of vertex `index`: six bytes each.
static inline uint16_t VertexSlotOffset(uint16_t index) {
  uint16_t doubled = index << 1;
  return (index + doubled) << 1;
}

// The projected vertex that a face stream names by its byte offset.
#define PROJECTED_AT_OPERAND(operand) \
  ((ProjectedVertex *)((uint8_t *)g_renderer.vtx.projected + (operand)))

// Which way three vertices run on the screen: positive for clockwise, a face
// seen from the front, and negative for one seen from behind.
static int32_t OrientationResult(const ProjectedVertex *v0,
                                 const ProjectedVertex *v1,
                                 const ProjectedVertex *v2) {
  uint32_t first;
  uint32_t second;

  first = Imul16((v2->y - v1->y), (v0->x - v1->x));
  second = Imul16((v1->y - v0->y), (v1->x - v2->x));
  return second - first;
}

static const ViewVertexPrimary *NearPrimary(uint16_t operand);
static const ViewVertexSecondary *NearSecondary(uint16_t operand);
static int16_t NearDepth(uint16_t operand);
static PlanarPoint NearProject(uint16_t operand);

// NearProject in place, for DrawNearFace's edge loop: the same two
// divides in the same order.
#define NearProjectInPlace(point, operand)                                  \
  do {                                                                      \
    int16_t depth_ = NearDepth(operand);                                    \
                                                                            \
    (point)->x =                                                            \
        Idiv32x16(NearPrimary(operand)->x, depth_) + g_renderer.center_x;   \
    (point)->y =                                                            \
        Idiv32x16(NearSecondary(operand)->y, depth_) + g_renderer.center_y; \
  } while (0)
static int32_t NearWinding(PlanarPoint v0, PlanarPoint v1, PlanarPoint v2);
static PlanarPoint NearEndpoint(uint16_t endpoint, uint16_t other);
static PlanarPoint NearClipToPlane(uint16_t front, uint16_t behind);

// asm: ClipAndProjectPolygonN 23b2..23b3 -> ClipAndProjectPolygon
// asm: ClipAndProjectPolygon 23b3..2431
// Cuts a face of a near mesh off at the near plane, and projects what is left.
// Returns how many corners that has: 0 if the whole face is too near, or up to
// count + 1.
static uint16_t ClipNearPolygon(const uint8_t *operands, uint16_t count,
                                PlanarPoint *clipped) {
  PlanarPoint *out = clipped;
  // Vertices are known by their byte offsets. The last edge leads back to the
  // first vertex.
  uint16_t first = LoadLe16(operands);
  uint16_t a = first;
  uint16_t remaining = count;

  // Each edge from `a` to `b` adds `a` if that is beyond the plane, and the
  // place where the edge crosses the plane if it does.
  while (remaining != 0) {
    uint16_t b = --remaining != 0 ? LoadLe16(operands += 2) : first;

    if (NearDepth(a) >= kRendererNearClipDepth) {
      NearProjectInPlace(out, a);
      ++out;
      if (NearDepth(b) < kRendererNearClipDepth) {
        *out++ = NearClipToPlane(a, b);
      }
    } else if (NearDepth(b) >= kRendererNearClipDepth) {
      *out++ = NearClipToPlane(b, a);
    }
    a = b;
  }
  return out - clipped;
}

// asm: RunMeshFaceStream c163..c368
// Draws a face of a near mesh.
static void DrawNearFace(const uint8_t *operands, uint16_t count) {
  PlanarPoint clipped[32];
  uint16_t clipped_count = ClipNearPolygon(operands, count, clipped);

  if (clipped_count >= 3 && clipped_count <= kRendererMaxPolygonVertices) {
    if (PolyBBoxOfPoints(clipped, clipped_count)) {
      BuildPolySpans(clipped, clipped_count);
    }
  }
}

// asm: RunMeshFaceStream c163..c368
// Whether a triangle of a near mesh is seen from behind, or is too near to be
// seen at all. If the near plane cuts it, the first three corners of what is
// left decide. (@@OrientationGuardNear, c1fa.)
static uint8_t NearTriangleIsHidden(const uint8_t *operands) {
  PlanarPoint clipped[4];

  return ClipNearPolygon(operands, 3, clipped) == 0 ||
         NearWinding(clipped[0], clipped[1], clipped[2]) < 0;
}

// asm: DrawPolygonFromRefs 02b2..033d
// asm: RunMeshFaceStream c163..c368
// Draws a face of a far mesh, whose vertices are projected already.
static void DrawProjectedFace(const uint8_t *operands, uint16_t count) {
  // Collect the corners and their bounding box in one pass.
  {
    PlanarPoint *out = g_renderer.polygon;
    const PlanarPoint *end = out + count;
    const ProjectedVertex *vertex = PROJECTED_AT_OPERAND(LoadLe16(operands));

    out->x = vertex->x;
    out->y = vertex->y;
    g_poly_bbox.min_x = g_poly_bbox.max_x = vertex->x;
    g_poly_bbox.min_y = g_poly_bbox.max_y = vertex->y;
    g_poly_bbox.top = out;
    while (++out < end) {
      int16_t x;
      int16_t y;

      operands += 2;
      vertex = PROJECTED_AT_OPERAND(LoadLe16(operands));
      x = vertex->x;
      y = vertex->y;
      out->x = x;
      out->y = y;
      if (x < g_poly_bbox.min_x) {
        g_poly_bbox.min_x = x;
      }
      if (x > g_poly_bbox.max_x) {
        g_poly_bbox.max_x = x;
      }
      if (y < g_poly_bbox.min_y) {
        g_poly_bbox.min_y = y;
        g_poly_bbox.top = out;
      }
      if (y > g_poly_bbox.max_y) {
        g_poly_bbox.max_y = y;
      }
    }
  }
  // Skip a box that lies wholly to the left of the screen or above it.
  if ((int16_t)(g_poly_bbox.max_x | g_poly_bbox.max_y) >= 0) {
    BuildPolySpans(g_renderer.polygon, count);
  }
}

// asm: RunMeshFaceStream c163..c368
// Draws a mesh from its prepared vertices by running its face stream, which
// starts at `start` in the geometry. `flags` is Entity.flags. `near_path` says
// which front end prepared the vertices. `depth` counts nested sublists and
// is not used.
//
// Faces are drawn in the order of the stream and are not sorted. A face that
// is seen from behind is skipped, and the stream has tests that skip whole
// groups of them.
//
// An opcode is a byte, followed by its operands:
//
//   0x00, 0x18              end
//   0x04  skip              jump
//   0x08  skip              run the sublist there, then go on after `skip`
//   0x0c  mask, skip        jump if the Entity has none of the flags in mask
//   0x10  mask, skip        jump if it has any of them
//   0x14  v, v, v, skip     jump if the three vertices are seen from behind
//   0x1c  colour, v, v      a line
//   0x20  colour, v, size   a filled circle
//   0x24  fill, v, v, v     a triangle
//   0x28  fill, v, v, v, v  a face with four corners
//   0x2c  n, fill, v ...    a face with n corners
//
// `skip` is a word, counted from its own first byte. `v` is a word, six times
// the number of a vertex. `fill` is a byte, an entry of kFaceColorLow and
// kFaceColorHigh, and the colour of a circle is one too, but the colour of a
// line is a plain colour. `size` is a word, 128 times the radius in units; it
// must be below 0x8000.
static enum RendererStatus RunMeshFaceStream(uint16_t start, uint8_t flags,
                                             uint8_t near_path, uint8_t depth) {
  // The place in the stream. Each case reads its operands at fixed offsets
  // from the byte after the opcode.
  const uint8_t *at = g_scene.geometry.bytes + start;

  for (;;) {
    uint16_t opcode = *at++;

    // Faces are most of any stream, so they are taken before the switch.
    if ((uint16_t)(opcode - 0x24) < 0x0c) {
      uint16_t count;
      uint16_t color_index;

      if (opcode == 0x24) {
        count = 3;
      } else if (opcode == 0x28) {
        count = 4;
      } else {
        count = *at++;
      }
      color_index = *at++;
      SelectSpanFill(kFaceColorLow[color_index], kFaceColorHigh[color_index]);
      if (near_path) {
        DrawNearFace(at, count);
      } else {
        DrawProjectedFace(at, count);
      }
      at += count * 2;
      continue;
    }
    switch (opcode >> 2) {
      case 0:
      case 6:
        return kRendererOk;
      case 1:
      case 2: {
        uint16_t stride;

        stride = LoadLe16(at);
        if (opcode == 0x04) {
          at += stride;
        } else {
          enum RendererStatus status = RunMeshFaceStream(
              (uint16_t)(at - g_scene.geometry.bytes) + stride, flags,
              near_path, depth + 1);

          if (status != kRendererOk) {
            return status;
          }
          at += 2;
        }
        continue;
      }
      case 3:
      case 4: {
        uint8_t mask;
        uint16_t stride;

        mask = *at++;
        stride = LoadLe16(at);
        // 0x0c jumps when no flag matches, 0x10 when one does.
        if (((flags & mask) == 0) == (opcode == 0x0c)) {
          at += stride;
        } else {
          at += 2;
        }
        continue;
      }
      case 5: {
        uint8_t hidden;

        if (near_path) {
          hidden = NearTriangleIsHidden(at);
        } else {
          hidden =
              OrientationResult(PROJECTED_AT_OPERAND(LoadLe16(at)),
                                PROJECTED_AT_OPERAND(LoadLe16(at + 2)),
                                PROJECTED_AT_OPERAND(LoadLe16(at + 4))) < 0;
        }
        at += 6;
        if (hidden) {
          at += LoadLe16(at);
        } else {
          at += 2;
        }
        continue;
      }
      case 7: {
        uint8_t color;
        uint16_t first;
        uint16_t second;

        color = at[0];
        first = LoadLe16(at + 1);
        second = LoadLe16(at + 3);
        if (near_path) {
          if (NearDepth(first) >= kRendererNearClipDepth ||
              NearDepth(second) >= kRendererNearClipDepth) {
            PlanarLine(NearEndpoint(first, second), NearEndpoint(second, first),
                       color);
          }
        } else {
          PlanarPoint a;
          PlanarPoint b;

          a.x = PROJECTED_AT_OPERAND(first)->x;
          a.y = PROJECTED_AT_OPERAND(first)->y;
          b.x = PROJECTED_AT_OPERAND(second)->x;
          b.y = PROJECTED_AT_OPERAND(second)->y;
          PlanarLine(a, b, color);
        }
        at += 5;
        continue;
      }
      case 8: {
        uint16_t color_index;
        uint16_t operand;
        uint16_t radius_numerator;

        color_index = at[0];
        SelectSpanFill(kFaceColorLow[color_index], kFaceColorHigh[color_index]);
        operand = LoadLe16(at + 1);
        radius_numerator = LoadLe16(at + 3);
        // The radius on the screen is the size over the depth. With bit 15 of
        // the size set the original's divide would overflow.
        if (near_path) {
          int16_t vertex_depth = NearDepth(operand);

          if (vertex_depth >= kRendererNearClipDepth) {
            if ((radius_numerator & 0x8000) != 0) {
              return kRendererProjectionTrap;
            }
            PlanarCircle(NearProject(operand),
                         (radius_numerator / (uint16_t)vertex_depth));
          }
        } else {
          ProjectedVertex *vertex = PROJECTED_AT_OPERAND(operand);
          PlanarPoint center;

          if (vertex->z == 0 || (radius_numerator & 0x8000) != 0) {
            return kRendererProjectionTrap;
          }
          center.x = vertex->x;
          center.y = vertex->y;
          PlanarCircle(center, (radius_numerator / (uint16_t)vertex->z));
        }
        at += 5;
        continue;
      }
      default:
        return kRendererMalformed;
    }
  }
}

// asm: RenderDirectMeshNear bfa0..c081
// asm: RenderDirectMeshFar c081..c163 -> caller RunMeshFaceStream
// Prepares the vertices of a mesh, for either front end: turns each by the
// matrix and adds the Entity's own place in view. The far front end then
// projects it, and the near one stores it as it is. The matrix is the
// camera's for a model that never turns, or else the product of
// ComposeObjectMatrix.
static inline void TransformFullVertices(const Entity *entity,
                                         const GeometryLodSelection *selection,
                                         const Mat3 *matrix, uint16_t count,
                                         uint16_t far_path) {
  const uint8_t *vertex_base =
      g_scene.geometry.bytes + selection->vertex_offset;
  // One pointer serves the projected vertices and both halves of the near
  // ones. All are six bytes, the first two start at the same place and the
  // second half lies a fixed 0x4b0 bytes on. The loop goes from the last
  // vertex to the first.
  uint8_t *slot_base = (uint8_t *)g_renderer.vtx.projected;
  uint16_t last = VertexSlotOffset((uint8_t)(count - 1));
  uint8_t *slot = slot_base + last;
  const uint8_t *model = vertex_base + last;
  uint32_t view_x = entity->view.x.bits;
  uint32_t view_y = entity->view.y.bits;
  uint32_t view_z = entity->view.z.bits;
  Mat3 m = *matrix;

  for (;;) {
    const Vec3 *source = (const Vec3 *)model;
    int16_t model_x = source->x;
    int16_t model_y = source->y;
    int16_t model_z = source->z;
    uint32_t x_accumulator = view_x;
    uint32_t y_accumulator = view_y;
    uint32_t z_accumulator = view_z;
    int16_t depth;

    x_accumulator += Imul16(model_x, m.right.x);
    x_accumulator += Imul16(model_y, m.right.y);
    x_accumulator += Imul16(model_z, m.right.z);
    y_accumulator += Imul16(model_x, m.up.x);
    y_accumulator += Imul16(model_y, m.up.y);
    y_accumulator += Imul16(model_z, m.up.z);
    z_accumulator += Imul16(model_x, m.forward.x);
    z_accumulator += Imul16(model_y, m.forward.y);
    z_accumulator += Imul16(model_z, m.forward.z);
    depth = z_accumulator >> 16;
    if (far_path) {
      ProjectedVertex *destination = (ProjectedVertex *)slot;

      // Nothing tests the depth or the result. If a divide overflows, none of
      // the mesh is drawn, since the faces come later
      // (doc/game/divide-unwind.md).
      destination->x = (Idiv32x16(Fp16_16ToSigned24(x_accumulator), depth) +
                        g_renderer.center_x);
      destination->y = (Idiv32x16(Fp16_16ToSigned24(y_accumulator), depth) +
                        g_renderer.center_y);
      destination->z = depth;
    } else {
      ViewVertexPrimary *primary = (ViewVertexPrimary *)slot;
      ViewVertexSecondary *secondary =
          (ViewVertexSecondary *)(slot + sizeof(g_renderer.vtx.view.primary));

      primary->x = Fp16_16ToSigned24(x_accumulator);
      secondary->y = Fp16_16ToSigned24(y_accumulator);
      primary->depth = depth;
      secondary->depth_fraction = (uint16_t)z_accumulator >> 8;
    }
    if (slot == slot_base) {
      break;
    }
    slot -= kProjectedVertexSize;
    model -= kProjectedVertexSize;
  }
}

// The same for the shadow: the height of each vertex is ignored, and all of
// them get the y in view of the Entity itself. That makes the shadow lie flat
// only while the camera is level; the more it tilts or banks, the less it
// does.
static inline void TransformPlanarVertices(
    const Entity *entity, const GeometryLodSelection *selection,
    const Mat3 *matrix, uint16_t count, uint16_t far_path) {
  const uint8_t *vertex_base =
      g_scene.geometry.bytes + selection->vertex_offset;
  // One pointer for all three, as in TransformFullVertices.
  uint8_t *slot_base = (uint8_t *)g_renderer.vtx.projected;
  uint16_t last = VertexSlotOffset((uint8_t)(count - 1));
  uint8_t *slot = slot_base + last;
  const uint8_t *model = vertex_base + last;
  uint32_t view_x = entity->view.x.bits;
  int32_t view_y = Fp16_16ToSigned24(entity->view.y.bits);
  uint32_t view_z = entity->view.z.bits;

  for (;;) {
    const Vec3 *source = (const Vec3 *)model;
    int16_t model_x = source->x;
    int16_t model_z = source->z;
    uint32_t x_accumulator = view_x;
    uint32_t z_accumulator = view_z;
    int16_t depth;

    x_accumulator += Imul16(model_x, matrix->right.x);
    x_accumulator += Imul16(model_z, matrix->right.z);
    z_accumulator += Imul16(model_x, matrix->forward.x);
    z_accumulator += Imul16(model_z, matrix->forward.z);
    depth = z_accumulator >> 16;
    if (far_path) {
      ProjectedVertex *destination = (ProjectedVertex *)slot;

      destination->x = (Idiv32x16(Fp16_16ToSigned24(x_accumulator), depth) +
                        g_renderer.center_x);
      destination->y = (Idiv32x16(view_y, depth) + g_renderer.center_y);
      destination->z = depth;
    } else {
      ViewVertexPrimary *primary = (ViewVertexPrimary *)slot;
      ViewVertexSecondary *secondary =
          (ViewVertexSecondary *)(slot + sizeof(g_renderer.vtx.view.primary));

      primary->x = Fp16_16ToSigned24(x_accumulator);
      secondary->y = view_y;
      primary->depth = depth;
      secondary->depth_fraction = (uint16_t)z_accumulator >> 8;
    }
    if (slot == slot_base) {
      break;
    }
    slot -= kProjectedVertexSize;
    model -= kProjectedVertexSize;
  }
}

// asm: RenderOrientedPlanarMeshNear bc31..bcfb
// asm: RenderOrientedPlanarMeshFar bcfb..bdca -> caller
//   RunMeshFaceStream
// asm: RenderOrientedMeshNear bdca..beb2
// asm: RenderOrientedMeshFar beb2..bfa0 -> caller RunMeshFaceStream
// Nothing checks that a mesh has no more than kRendererMaxVertices.
static inline void TransformVertices(const Entity *entity,
                                     const GeometryLodSelection *selection,
                                     const Mat3 *matrix, uint16_t near_path,
                                     uint16_t planar) {
  uint16_t count = (uint8_t)(selection->vertex_count_minus_one + 1);

  if (planar) {
    TransformPlanarVertices(entity, selection, matrix, count, !near_path);
  } else {
    TransformFullVertices(entity, selection, matrix, count, !near_path);
  }
}

// The first half of a near vertex, by its byte offset.
static inline const ViewVertexPrimary *NearPrimary(uint16_t operand) {
  return (
      const ViewVertexPrimary *)((const uint8_t *)g_renderer.vtx.view.primary +
                                 operand);
}

// Its second half.
static inline const ViewVertexSecondary *NearSecondary(uint16_t operand) {
  return (const ViewVertexSecondary *)((const uint8_t *)
                                           g_renderer.vtx.view.secondary +
                                       operand);
}

// Its depth, the whole part.
static inline int16_t NearDepth(uint16_t operand) {
  return NearPrimary(operand)->depth;
}

// Its depth with 8 fraction bits.
static inline int32_t NearDepth24(uint16_t operand) {
  int16_t depth = NearPrimary(operand)->depth;

  return JoinU32(depth >> 8, ((uint16_t)depth << 8) |
                                 NearSecondary(operand)->depth_fraction);
}

// asm: ClipAndProjectPolygon 23b3..2431
// The place on the screen of a near vertex, which must be at the near plane or
// beyond it.
static PlanarPoint NearProject(uint16_t operand) {
  const ViewVertexPrimary *primary = NearPrimary(operand);
  const ViewVertexSecondary *secondary = NearSecondary(operand);
  int16_t depth = primary->depth;
  PlanarPoint point;

  point.x = (Idiv32x16(primary->x, depth) + g_renderer.center_x);
  point.y = (Idiv32x16(secondary->y, depth) + g_renderer.center_y);
  return point;
}

// Projects one coordinate of a point on the near plane: divided by the depth
// there, which is 32. A result of 30720 pixels or more from the middle would
// be too large to work with further, so it becomes 16383 or -16383, without
// `center`.
static int16_t NearClampAxis(int32_t accumulator, int16_t center) {
  int8_t high = accumulator >> 16;

  if (high >= 15) {
    return 16383;
  }
  if (high < -15) {
    return -16383;
  }
  return (accumulator >> 5) + center;
}

// asm: ClipEdgeToNearPlaneAndProject 2431..2545
// The place on the screen where an edge crosses the near plane. `front` is
// the end beyond the plane, which can be seen, and `behind` the other.
//
// It starts at `front` and closes in on the plane with steps of half the
// edge, then a quarter and so on, forward or back, until it is on the plane or
// the steps are used up. `depth` is what is left to go, in units twice as
// large as those of NearDepth24.
static PlanarPoint NearClipToPlane(uint16_t front, uint16_t behind) {
  const ViewVertexPrimary *front_primary = NearPrimary(front);
  const ViewVertexPrimary *behind_primary = NearPrimary(behind);
  const ViewVertexSecondary *front_secondary = NearSecondary(front);
  const ViewVertexSecondary *behind_secondary = NearSecondary(behind);
  int32_t front_depth24 = NearDepth24(front);
  int32_t behind_depth24 = NearDepth24(behind);
  int32_t accumulator_x = front_primary->x;
  int32_t accumulator_y = front_secondary->y;
  int32_t delta_x = front_primary->x - behind_primary->x;
  int32_t delta_y = front_secondary->y - behind_secondary->y;
  int32_t depth = (front_depth24 >> 1) - kRendererNearClipDepth * 128;
  int32_t step = ((front_depth24 - behind_depth24) + 1) >> 1;
  PlanarPoint point;

  for (;;) {
    if (depth == 0) {
      break;
    }
    step >>= 1;
    if (step == 0) {
      break;
    }
    delta_x >>= 1;
    delta_y >>= 1;
    if (depth >= 0) {
      accumulator_x -= delta_x;
      accumulator_y -= delta_y;
      depth -= step;
    } else {
      accumulator_x += delta_x;
      accumulator_y += delta_y;
      depth += step;
    }
  }
  point.x = NearClampAxis(accumulator_x, g_renderer.center_x);
  point.y = NearClampAxis(accumulator_y, g_renderer.center_y);
  return point;
}

// OrientationResult for points on the screen.
static inline int32_t NearWinding(PlanarPoint v0, PlanarPoint v1,
                                  PlanarPoint v2) {
  uint32_t first = Imul16((v2.y - v1.y), (v0.x - v1.x));
  uint32_t second = Imul16((v1.y - v0.y), (v1.x - v2.x));

  return second - first;
}

// The place on the screen of one end of a line. If that end is nearer than
// the near plane it is where the line crosses the plane, so the `other` end
// must be beyond it.
static inline PlanarPoint NearEndpoint(uint16_t endpoint, uint16_t other) {
  if (NearDepth(endpoint) >= kRendererNearClipDepth) {
    return NearProject(endpoint);
  }
  return NearClipToPlane(other, endpoint);
}

// One element of the product below: the dot product of one of the camera's
// axes and one of the object's.
static Fp1_15 ComposeObjectCoefficient(const Fp1_15Vec3 *camera_axis,
                                       const Fp1_15Vec3 *object_axis) {
  uint32_t accumulator = Imul16(object_axis->x, camera_axis->x);

  accumulator += Imul16(object_axis->y, camera_axis->y);
  accumulator += Imul16(object_axis->z, camera_axis->z);
  return (int16_t)((accumulator << 1) >> 16);
}

// asm: ComposeObjectMatrixFar 20fe..2258
// asm: ComposeObjectMatrixNear 2258..23b2
// Combines the camera's matrix with an object's orientation, giving a matrix
// that turns the object's model straight into the camera's axes. It has the
// form of the camera's own: a row for each of the camera's axes, with the
// factors of the model's x, y and z.
static inline void ComposeObjectMatrix(const Mat3 *camera, const Mat3 *object,
                                       Mat3 *composed) {
  composed->right.x = ComposeObjectCoefficient(&camera->right, &object->right);
  composed->right.y = ComposeObjectCoefficient(&camera->right, &object->up);
  composed->right.z =
      ComposeObjectCoefficient(&camera->right, &object->forward);
  composed->up.x = ComposeObjectCoefficient(&camera->up, &object->right);
  composed->up.y = ComposeObjectCoefficient(&camera->up, &object->up);
  composed->up.z = ComposeObjectCoefficient(&camera->up, &object->forward);
  composed->forward.x =
      ComposeObjectCoefficient(&camera->forward, &object->right);
  composed->forward.y = ComposeObjectCoefficient(&camera->forward, &object->up);
  composed->forward.z =
      ComposeObjectCoefficient(&camera->forward, &object->forward);
}

// How a mesh is turned.
enum MeshTransformKind {
  kMeshTransformDirect = 0,     // not at all
  kMeshTransformOriented,       // by its Entity's orientation
  kMeshTransformOrientedPlanar  // the same, and flattened: the shadow
};

// asm: DrawMeshAsSinglePixel bb4e..bb8b -> DrawPixel
// asm: SelectLodAndRenderMesh bb91..bc31 -> DrawDoublePixel
// Draws an Entity's model in the form that suits its depth. All three of the
// public ways to draw a model come here.
static enum RendererStatus RenderMeshWithTransform(
    const Entity *entity, enum MeshTransformKind transform_kind) {
  GeometryLodSelection selection;
  Mat3 composed;
  const Mat3 *matrix = &g_renderer.view_matrix;

  GeometrySelectLod(entity->model_desc, entity->view.z.i, &selection);
  if (selection.kind == kGeometryLodCulled) {
    return kRendererOk;
  }
  if (selection.kind == kGeometryLodDot1 ||
      selection.kind == kGeometryLodDot2) {
    PlanarPoint point;
    enum RendererStatus status;

    if (entity->view.z.i < kRendererNearClipDepth) {
      return kRendererOk;
    }
    status = ProjectViewPoint(entity, &point);
    if (status != kRendererOk) {
      return status;
    }
    if (selection.kind == kGeometryLodDot1) {
      if (point.x >= 0 && point.x <= g_planar.right_x && point.y >= 0 &&
          point.y < g_planar.bottom_y) {
        DrawPixel(point.x, point.y, selection.pixel);
      }
    } else {
      if (point.x >= 0 && point.x <= g_planar.right_x && point.y >= 0 &&
          point.y < (int16_t)(g_planar.bottom_y - 1)) {
        DrawDoublePixel(point.x, point.y, selection.pixel);
      }
    }
    return kRendererOk;
  }
  if (transform_kind != kMeshTransformDirect) {
    ComposeObjectMatrix(&g_renderer.view_matrix, &entity->rot, &composed);
    matrix = &composed;
  }
  {
    uint16_t near_path = selection.kind == kGeometryLodNear;

    TransformVertices(entity, &selection, matrix, near_path,
                      transform_kind == kMeshTransformOrientedPlanar);
    return RunMeshFaceStream(selection.face_stream_offset, entity->flags,
                             near_path, 0);
  }
}

// asm: SelectLodAndRenderMesh bb91..bb95
// asm: DivideOverflowHandler f85a..f85f
// bb95 saves SP in the divide-error handler's operand before anything that
// can divide. A divide error inside the mesh reloads it and RETs: the rest of
// the mesh is abandoned and the caller carries on as if it had returned.
// Idiv32x16 raises the error (MeshDivideFault); the saved SP is a jmp_buf.
static jmp_buf g_mesh_divide_landing;
static uint8_t g_mesh_divide_armed;

void MeshDivideFault(void) {
  if (g_mesh_divide_armed) {
    longjmp(g_mesh_divide_landing, 1);
  }
}

typedef enum RendererStatus MeshBody(const Entity *entity);

static enum RendererStatus RenderMeshGuarded(MeshBody *body,
                                             const Entity *entity) {
  enum RendererStatus status = kRendererOk;

  g_mesh_divide_armed = 1;
  if (setjmp(g_mesh_divide_landing) == 0) {
    status = body(entity);
  }
  g_mesh_divide_armed = 0;
  return status;
}

// asm: RenderDirectMesh bb8b..bb91 -> SelectLodAndRenderMesh
// The bodies of the public RendererRender functions. Do not call these three
// directly: the public ones first set the place to which a divide overflow in
// the mesh returns.
static enum RendererStatus RenderDirectMesh(const Entity *entity) {
  return RenderMeshWithTransform(entity, kMeshTransformDirect);
}

// asm: RenderOrientedMesh bb3e..bb46 -> SelectLodAndRenderMesh
static enum RendererStatus RenderOrientedMesh(const Entity *entity) {
  return RenderMeshWithTransform(entity, kMeshTransformOriented);
}

// asm: RenderOrientedPlanarMesh bb46..bb4e -> SelectLodAndRenderMesh
static enum RendererStatus RenderOrientedPlanarMesh(const Entity *entity) {
  return RenderMeshWithTransform(entity, kMeshTransformOrientedPlanar);
}

enum RendererStatus RendererRenderMesh(const Entity *entity) {
  return RenderMeshGuarded(RenderDirectMesh, entity);
}

enum RendererStatus RendererRenderOrientedMesh(const Entity *entity) {
  return RenderMeshGuarded(RenderOrientedMesh, entity);
}

enum RendererStatus RendererRenderOrientedPlanarMesh(const Entity *entity) {
  return RenderMeshGuarded(RenderOrientedPlanarMesh, entity);
}
