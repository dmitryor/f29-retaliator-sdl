// s_objects.c: The scene (s_objects.h, and s_local.h for what only the
// simulation uses): loading a mission's objects, the arena, groups, spatial
// trees and pools, and the geometry of Entities.

#include "s_objects.h"

#include <stddef.h>
#include <string.h>

#include "m_math.h"
#include "retal.h"
#include "m_segments.h"
#include "m_value.h"
#include "r_render3d.h"
#include "resource.h"
#include "s_entity.h"
#include "s_player.h"
#include "s_local.h"
#include "s_sortie.h"

SceneRuntime g_scene;

// SceneLoad copies entries of blob_index straight into both model tables.
STATIC_ASSERT(sizeof(SceneAircraftModelSet) == 2 * sizeof(SceneBlobRef),
              AircraftModelSetIsTwoBlobs);
STATIC_ASSERT(sizeof(SceneModelRef) == sizeof(SceneBlobRef), ModelRefIsOneBlob);
STATIC_ASSERT(offsetof(SceneEntityRecord, entity) == 0,
              SceneEntityRecordPointerOffsetCheck);

// A world x or z as mission data store it, with the sign bit inverted. A
// macro because it is used in static initializers.
#define XZPACK(value) ((int16_t)((uint16_t)(value) ^ 0x8000u))

// The 23 MiG-29s of Zulu Alert, the quick-start flight, which has no objects
// of its own in the game's files. Each is a position as mission data store
// it. The heights, 519 to 919 units, are 2100 to 3700 feet.
// (ZuluAlertSceneObjects, 43e0.)
static const Vec3 kZuluAlertSceneObjects[23] = {
    {XZPACK(15616), -519, XZPACK(-23296)},
    {XZPACK(32128), -519, XZPACK(-21760)},
    {XZPACK(-21888), -519, XZPACK(-12672)},
    {XZPACK(-27392), -519, XZPACK(18304)},
    {XZPACK(-10496), -519, XZPACK(8960)},
    {XZPACK(-22912), -519, XZPACK(-3968)},
    {XZPACK(12160), -619, XZPACK(-1920)},
    {XZPACK(-13952), -619, XZPACK(-8576)},
    {XZPACK(16656), -919, XZPACK(18334)},
    {XZPACK(-12272), -919, XZPACK(17054)},
    {XZPACK(24336), -919, XZPACK(10526)},
    {XZPACK(25360), -919, XZPACK(19230)},
    {XZPACK(25616), -919, XZPACK(27422)},
    {XZPACK(-13680), -819, XZPACK(-22242)},
    {XZPACK(-31856), -819, XZPACK(-6114)},
    {XZPACK(9872), -819, XZPACK(-15842)},
    {XZPACK(7440), -819, XZPACK(-28898)},
    {XZPACK(-5232), -819, XZPACK(-14818)},
    {XZPACK(-880), -819, XZPACK(1566)},
    {XZPACK(-25200), -819, XZPACK(1950)},
    {XZPACK(21520), -819, XZPACK(-12258)},
    {XZPACK(-9200), -819, XZPACK(-27746)},
    {XZPACK(400), -819, XZPACK(32670)}};

// Empties the scene: no Entities, no groups, no pools, and the arena back at
// its start. Two of the memsets clear several fields at once, so the fields
// must stay next to each other in SceneRuntime: the two class counts, and the
// six pools.
static void ResetLiveState(void) {
  g_scene.arena_used = kSceneEntityPoolStart;
  g_scene.entity_count = 0;
  g_scene.enemy_has_lock = 0;
  // No enemy fires in the first 20 seconds of a flight.
  g_scene.enemy_missile_fire_start_tick = SECONDS(20);
  memset(g_scene.entity_class_destroyed, 0,
         sizeof(g_scene.entity_class_destroyed) +
             sizeof(g_scene.entity_class_alive));
  memset(g_scene.groups, 0, sizeof(g_scene.groups));
  // The pools were carved out of the arena too, so their lists go with it.
  memset(&g_scene.player_missile_pool, 0,
         sizeof(g_scene.player_missile_pool) + sizeof(g_scene.ai_missile_pool) +
             sizeof(g_scene.sam_missile_pool) + sizeof(g_scene.chaff_pool) +
             sizeof(g_scene.flare_pool) + sizeof(g_scene.ai_decoy_pool));
  g_scene.peer_missile_free_list = 0;
  g_scene.peer_missile_spatial_root = 0;
  g_scene.hit_report_list = 0;
  g_scene.destroyed_list = 0;
}

// Forgets every model that was known by its id.
static inline void ResetModelRefs(void) {
  memset(g_scene.model_by_id, 0, sizeof(g_scene.model_by_id));
}

void SceneInitialize(void) {
  g_scene.geometry.bytes = Seg2At(0);
  g_scene.geometry.length = kSeg2PrimaryResourceBufferOffset;
  g_scene.seg2_cursor = kSeg2PrimaryResourceBufferOffset;
  ResetLiveState();
}

// asm: MarkAllModelTypesUnused 4484..4490
// Marks every model type as not wanted. Until a container is unpacked an
// offset of 1 means "not wanted" and 0 "wanted, not loaded yet".
static void ResetBlobIndex(void) {
  uint16_t type;

  for (type = 0; type < kSceneMaximumBlobTypes; ++type) {
    g_scene.blob_index[type].offset = 1;
    g_scene.blob_index[type].length = 0;
  }
}

// asm: UnpackBlobContainer 4490..451d -> none: this is a piece of the
//   unpack loop, which returns at 44f7, not the 451a ZeroStaticEntity entry.
// Marks a model type as wanted by the mission.
static inline void MarkBlobTypeUsed(uint16_t type) {
  g_scene.blob_index[type].offset = 0;
}

// asm: UnpackBlobContainer 4490..451d -> none: the loop returns at 44f7;
//   the 451a ZeroStaticEntity entry, which falls into
//   WriteCxZeroBytesAtSsBp, is AllocateEntity's kSceneSmallEntitySize.
// Unpacks the container of models that has just been loaded at the geometry
// cursor, keeping only the models that are wanted, or all of them with
// `retain_all`. A container is a run of models, each after a word with its
// length, and a length of 0 ends it. A model's place in the run is its type.
// The models kept are moved down over the rest, and the cursor is left after
// the last.
//
// Wrecks are asked for by number instead of type. A model that is kept may
// name, in damage_stage, the number of the model that takes its place when it
// is destroyed. That model has the same number in its obj_class and is kept
// as well when the walk comes to it. So a wreck must come after everything
// that turns into it.
static void WalkBlobContainer(uint8_t retain_all) {
  Seg2BytePtr bytes = Seg2At(0);
  uint16_t source = g_scene.seg2_cursor;
  uint16_t destination = source;
  uint16_t type = 0;

  type = 0;
  for (;;) {
    uint16_t length;
    uint8_t retain;
    uint16_t byte_index;

    length = LoadLe16(bytes + source);
    source += 2;
    if (length == 0) {
      g_scene.seg2_cursor = destination;
      g_scene.geometry.length = destination;
      return;
    }
    retain = retain_all || g_scene.blob_index[type].offset == 0;
    if (length >= kModelDescriptorSize) {
      ConstModelDescriptorPtr descriptor = ModelDescriptorAt(source);
      uint16_t object_class = descriptor->obj_class;

      if ((object_class & 0x8000) != 0) {
        uint16_t model_id = (~object_class) & 0x7fff;

        if (model_id < kSceneMaximumBlobTypes &&
            g_scene.model_by_id[model_id].blob.offset >= 1) {
          g_scene.model_by_id[model_id].blob.offset = destination;
          g_scene.model_by_id[model_id].blob.length = length;
          retain = 1;
        }
      }
      if (retain) {
        uint16_t encoded_stage = descriptor->damage_stage;

        if ((encoded_stage & 0x8000) != 0) {
          uint16_t model_id = (~encoded_stage) & 0x1fff;

          if (model_id < kSceneMaximumBlobTypes &&
              g_scene.model_by_id[model_id].blob.offset < 1) {
            g_scene.model_by_id[model_id].blob.offset = 1;
          }
        }
      }
    }
    if (retain) {
      g_scene.blob_index[type].offset = destination;
      g_scene.blob_index[type].length = length;
      for (byte_index = 0; byte_index < length; ++byte_index) {
        bytes[destination + byte_index] = bytes[source + byte_index];
      }
      destination += length;
    }
    source += length;
    ++type;
  }
}

// Loads a resource into Seg2 at the geometry cursor.
static void LoadResourceAtCursor(uint16_t selector) {
  uint16_t image_end;

  ReadResourceFromRetalFile(selector, Seg2At(0), g_scene.seg2_cursor,
                            &image_end);
}

// asm: LoadSceneObjects 431a..438d
// Marks as wanted the model type of every object in one section of the
// mission stream. An object is a type byte and six bytes of position, and
// 0xff ends the section. (MarkMissionObjectTypesUsed, 446a.)
static void MarkMissionTypes(MissionBytePtr stream, uint16_t cursor) {
  for (;;) {
    uint8_t type;

    type = stream[cursor++];
    if (type == 0xff) {
      return;
    }
    MarkBlobTypeUsed(type);
    cursor += 6;
  }
}

// Decides what an object of a given class becomes in this mission. The
// mission's spawn list names the dispatch records that count in it. If one is
// for the object's class, it gives the object's group and spawn routine, and
// the size of its Entity, which is a fighter's for records 0 and 1. Any other
// object is scenery.
//
// (SpawnSceneObject, 4576.)
static void ResolveDispatch(const SceneDispatchTable *table,
                            uint16_t mission_id, uint16_t object_class,
                            uint8_t *group, uint8_t *allocation_size,
                            EntityDrawFn *draw_fn, SceneSpawnFn *spawn_init) {
  uint8_t offset = table->type_codes[kSpawnListOffsetsStart + mission_id];

  while (offset < table->type_code_count) {
    uint8_t entry = table->type_codes[offset++];
    uint16_t record_index = (uint8_t)((entry & 0x7f) / 3);
    const DispatchRecord *record = &table->records[record_index];

    if (record->object_class == object_class) {
      *group = record->group;
      *allocation_size =
          record_index < 2 ? kSceneAiEntitySize : kSceneOrientedEntitySize;
      *draw_fn = table->matched_draw_fn;
      *spawn_init = record->spawn_init;
      return;
    }
    if ((entry & 0x80) != 0) {
      break;
    }
  }
  // Scenery.
  *group = kSceneGroupStatic;
  *allocation_size = kSceneSmallEntitySize;
  *draw_fn = table->direct_draw_fn;
  *spawn_init = SceneSpawnNoOp;
}

void SceneSpawnNoOp(uint16_t index, const SceneLoadInputs *inputs) {
  (void)index;
  (void)inputs;
}

EntityPtr SceneGetEntity(uint16_t index) {
  return g_scene.entities[index].entity;
}

SceneEntityRecord *SceneRecordForEntity(EntityPtr entity) {
  uint16_t index;

  for (index = 0; index < g_scene.entity_count; ++index) {
    if (g_scene.entities[index].entity == entity) {
      return &g_scene.entities[index];
    }
  }
  return 0;
}

// Takes `size` zeroed bytes from the Entity arena for a new Entity.
static EntityPtr CarveZeroedEntity(uint16_t size) {
  EntityBytePtr bytes = Seg3At(g_scene.arena_used);
  uint16_t index;

  for (index = 0; index < size; ++index) {
    bytes[index] = 0;
  }
  g_scene.arena_used += size;
  return (EntityPtr)bytes;
}

// asm: WriteCxZeroBytesAtSsBp 451d..46bf
// Makes a new Entity of the given size with a model, a group and a draw
// routine. Its hit points and class are the model's, and its class is counted
// as alive. Returns its index. The game's files are trusted: nothing checks
// how many Entities there are or where the arena ends.
static uint16_t AllocateEntity(uint8_t allocation_size, SceneBlobRef blob,
                               uint8_t group, EntityDrawFn draw_fn) {
  SceneEntityRecord *record;
  EntityPtr entity;
  uint16_t index;

  index = g_scene.entity_count++;
  record = &g_scene.entities[index];
  record->entity = entity = CarveZeroedEntity(allocation_size);
  record->group = group;
  record->crashing = 0;
  entity->model_desc = blob.offset;
  entity->draw_fn = draw_fn;
  {
    ConstModelDescriptorPtr descriptor = ModelDescriptorAt(blob.offset);

    entity->hit_points = descriptor->strength;
    entity->obj_class = descriptor->obj_class;
  }
  if (entity->obj_class < kSceneEntityClassCount) {
    ++g_scene.entity_class_alive[entity->obj_class];
  }
  return index;
}

EntityPtr SceneAllocatePeerAircraft(uint16_t body_model) {
  SceneEntityRecord *record;
  EntityPtr peer;

  // A whole Entity, as a fighter has. It gets a record so that the damage
  // code finds it as it finds any fighter, but its class is not counted.
  record = &g_scene.entities[g_scene.entity_count++];
  record->entity = peer = CarveZeroedEntity(kSceneAiEntitySize);
  record->group = kSceneGroupAiFighter;
  record->crashing = 0;
  g_scene.groups[kSceneGroupAiFighter].entity_list = peer;
  g_scene.groups[kSceneGroupAiFighter].spatial_root = peer;
  // It is a MiG-29 by class, whichever plane it shows.
  peer->model_desc = body_model;
  peer->draw_fn = kEntityDrawOriented;
  peer->obj_class = kEntityClassMig29;
  BuildEntityMatrixFromAngles(peer);
  return peer;
}

// asm: InsertEntityIntoSpatialTree 3160..31ab
// The tree compares x at its root, z one level down, and so on in turn. An
// Entity no greater than a node goes under the node's tree_low, a greater one
// under its tree_high.
void InsertEntityIntoSpatialTree(EntityPtr *root, EntityPtr inserted) {
  EntityPtr current;
  uint16_t compare_z = 0;

  inserted->tree_low = 0;
  inserted->tree_high = 0;
  if (*root == 0) {
    *root = inserted;
    return;
  }
  current = *root;
  for (;;) {
    EntityPtr next;

    if (!compare_z) {
      if (inserted->pos.x.i > current->pos.x.i) {
        next = EntityAt(current->tree_high);
        if (next == 0) {
          current->tree_high = EntityLinkOf(inserted);
          return;
        }
        current = next;
        compare_z = 1;
      } else {
        next = EntityAt(current->tree_low);
        if (next == 0) {
          current->tree_low = EntityLinkOf(inserted);
          return;
        }
        current = next;
        compare_z = 1;
      }
    } else if (inserted->pos.z.i > current->pos.z.i) {
      next = EntityAt(current->tree_high);
      if (next == 0) {
        current->tree_high = EntityLinkOf(inserted);
        return;
      }
      current = next;
      compare_z = 0;
    } else {
      next = EntityAt(current->tree_low);
      if (next == 0) {
        current->tree_low = EntityLinkOf(inserted);
        return;
      }
      current = next;
      compare_z = 0;
    }
  }
}

// Whether a group keeps a search tree. All do but the clouds, even the SAM
// launchers, whose tree is not drawn but is searched for one to launch.
static inline uint8_t GroupHasSpatialRoot(uint8_t group) {
  return group != kSceneGroupClouds;
}

// Puts a new Entity at the head of its group's list and, if the group has
// one, into its tree.
static inline void InsertAtGroupHead(uint16_t index) {
  SceneEntityRecord *record = &g_scene.entities[index];
  SceneSpatialGroup *group = &g_scene.groups[record->group];
  EntityPtr entity = record->entity;

  entity->next = EntityLinkOf(group->entity_list);
  group->entity_list = entity;
  if (GroupHasSpatialRoot(record->group)) {
    InsertEntityIntoSpatialTree(&group->spatial_root, entity);
  }
}

// asm: InsertChainIntoSpatialTree 314e..3160
void InsertChainIntoSpatialTree(EntityPtr *root, EntityPtr chain_head) {
  EntityPtr entity = chain_head;

  while (entity != 0) {
    EntityPtr next = EntityAt(entity->next);

    InsertEntityIntoSpatialTree(root, entity);
    entity = next;
  }
}

// The tree walk's stack: each node whose lower branch is being walked, and
// whether that node compares z.
typedef struct SpatialWalkFrame {
  EntityPtr node;
  uint8_t compare_z;
} SpatialWalkFrame;

static SpatialWalkFrame g_spatial_walk[kSceneMaximumEntities];

// asm: WalkSpatialTreeInBox 31b3..3369
// At a node that compares x, the lower branch can only have something in the
// window if the node itself is not to the left of it. And once a node is to
// the right of the window, so is everything under its tree_high. A node that
// compares z is treated the same way in z. The two kinds alternate, which is
// why the code is written out twice.
EntityPtr WalkSpatialTreeInBox(EntityPtr root, const AaBbWindow *window,
                               SpatialTreeVisitor visit) {
  SpatialWalkFrame *frame = g_spatial_walk;
  EntityPtr entity = root;

  if (entity == 0) {
    return 0;
  }
x_level:
  if (entity->pos.x.i < window->x_min) {
    goto x_higher;
  }
  if (entity->tree_low != 0) {
    frame->node = entity;
    frame->compare_z = 0;
    ++frame;
    entity = EntityAt(entity->tree_low);
    goto z_level;
  }
x_after_lower:
  if (entity->pos.x.i > window->x_max) {
    goto pop;
  }
  if (entity->pos.z.i >= window->z_min && entity->pos.z.i <= window->z_max &&
      visit(entity)) {
    return entity;
  }
x_higher:
  entity = EntityAt(entity->tree_high);
  if (entity == 0) {
    goto pop;
  }
z_level:
  if (entity->pos.z.i < window->z_min) {
    goto z_higher;
  }
  if (entity->tree_low != 0) {
    frame->node = entity;
    frame->compare_z = 1;
    ++frame;
    entity = EntityAt(entity->tree_low);
    goto x_level;
  }
z_after_lower:
  if (entity->pos.z.i > window->z_max) {
    goto pop;
  }
  if (entity->pos.x.i >= window->x_min && entity->pos.x.i <= window->x_max &&
      visit(entity)) {
    return entity;
  }
z_higher:
  entity = EntityAt(entity->tree_high);
  if (entity != 0) {
    goto x_level;
  }
pop:
  if (frame == g_spatial_walk) {
    return 0;
  }
  --frame;
  entity = frame->node;
  if (frame->compare_z) {
    goto z_after_lower;
  }
  goto x_after_lower;
}

// (RebuildSpatialTree, 3146.)
void RebuildSpatialTree(SceneSpatialGroup *group) {
  group->spatial_root = 0;
  InsertChainIntoSpatialTree(&group->spatial_root, group->entity_list);
}

// Missiles are given the routine that draws them, going by their size. A
// decoy gets its own when it is released. (AllocMoverEntities, 3b68, and
// AllocTimedEntities, 3bcb.)
void SceneAllocatePoolNodes(SceneEntityPool *pool, uint8_t count,
                            uint16_t node_size) {
  while (count-- != 0) {
    EntityPtr node = CarveZeroedEntity(node_size);

    node->next = EntityLinkOf(pool->free_list);
    pool->free_list = node;
    if (node_size == kSceneOrientedEntitySize) {
      node->draw_fn = kEntityDrawOriented;
    }
  }
}

// asm: ActivatePoolEntity 30fa..310b
// The newest Entity heads the active list, so it is the root of the pool's
// tree at the next rebuild.
EntityPtr ActivatePoolEntity(SceneEntityPool *pool) {
  EntityPtr node = pool->free_list;

  if (node == 0) {
    return 0;
  }
  pool->free_list = EntityAt(node->next);
  node->next = EntityLinkOf(pool->active.entity_list);
  pool->active.entity_list = node;
  return node;
}

// asm: RetirePoolEntity 310b..3130
// (MoveEntityToList, 312a.)
EntityPtr MoveEntityToList(EntityPtr *active_list, EntityPtr *destination,
                           EntityPtr entity) {
  EntityPtr next = EntityAt(entity->next);
  EntityPtr current = *active_list;

  entity->next = EntityLinkOf(*destination);
  *destination = entity;
  if (current == entity) {
    *active_list = next;
    return next;
  }
  while (current != 0) {
    if (current->next == EntityLinkOf(entity)) {
      current->next = EntityLinkOf(next);
      break;
    }
    current = EntityAt(current->next);
  }
  return next;
}

// asm: RetirePoolEntity 310b..3130
EntityPtr RetirePoolEntity(SceneEntityPool *pool, EntityPtr entity) {
  return MoveEntityToList(&pool->active.entity_list, &pool->free_list, entity);
}

// asm: UnlinkEntityFromList 3130..314e -> none: the unlink returns at 3145;
//   the 3146..314d entries that fall into InsertChainIntoSpatialTree are
//   RebuildSpatialTree's.
uint8_t UnlinkFromGroup(SceneSpatialGroup *group, EntityPtr entity) {
  EntityPtr previous = 0;
  EntityPtr current = group->entity_list;

  while (current != 0) {
    if (current == entity) {
      if (previous == 0) {
        group->entity_list = EntityAt(entity->next);
      } else {
        previous->next = entity->next;
      }
      entity->next = 0;
      return 1;
    }
    previous = current;
    current = EntityAt(current->next);
  }
  return 0;
}

// asm: MoveDestroyedEntity 98f2..9925
// A wreck can be hit again, so an Entity that is not in `source` is looked for
// among the wrecks.
SceneSpatialGroup *MoveDestroyedEntity(EntityPtr entity,
                                       SceneSpatialGroup *source,
                                       EntityPtr *destination) {
  SceneSpatialGroup *wreck = &g_scene.groups[kSceneGroupWreck];

  if (entity->obj_class < kSceneEntityClassCount) {
    ++g_scene.entity_class_destroyed[entity->obj_class];
    --g_scene.entity_class_alive[entity->obj_class];
  }
  if (!UnlinkFromGroup(source, entity) && UnlinkFromGroup(wreck, entity)) {
    source = wreck;
  }
  entity->next = EntityLinkOf(*destination);
  *destination = entity;
  return source;
}

void TransferToWreckGroup(EntityPtr entity, SceneSpatialGroup *source_group) {
  SceneSpatialGroup *wreck = &g_scene.groups[kSceneGroupWreck];
  SceneSpatialGroup *unlinked_group;

  // A wreck that becomes another wreck stays where it is.
  if (source_group == wreck) {
    return;
  }
  unlinked_group =
      MoveDestroyedEntity(entity, source_group, &wreck->entity_list);
  if (unlinked_group != wreck) {
    RebuildSpatialTree(unlinked_group);
  }
  SceneRecordForEntity(entity)->group = kSceneGroupWreck;
  RebuildSpatialTree(wreck);
}

void TransferToDestroyed(EntityPtr entity, SceneSpatialGroup *source_group) {
  RebuildSpatialTree(
      MoveDestroyedEntity(entity, source_group, &g_scene.destroyed_list));
  SceneRecordForEntity(entity)->group = kSceneNoGroup;
}

// asm: LoadSceneObjects 431a..438d
// Makes the theatre's clouds, `count` of them, each from three words of
// position in the stream. They are linked in the stream's order.
static inline void LoadClouds(MissionBytePtr stream, uint16_t *cursor,
                              uint8_t count, SceneBlobRef blob,
                              const SceneLoadInputs *inputs) {
  EntityPtr previous = 0;
  uint8_t item;

  for (item = 0; item < count; ++item) {
    uint16_t index;
    EntityPtr entity;
    EntityVec3Ptr record;

    index = AllocateEntity(kSceneSmallEntitySize, blob, kSceneGroupClouds,
                           inputs->dispatch->direct_draw_fn);
    entity = SceneGetEntity(index);
    // Unlike an object's, a cloud's position is stored as it is.
    record = (EntityVec3Ptr)(stream + *cursor);
    entity->pos.x.i = record->x;
    entity->pos.y.i = record->y;
    entity->pos.z.i = record->z;
    *cursor = *cursor + 6;
    if (previous == 0) {
      g_scene.groups[kSceneGroupClouds].entity_list =
          g_scene.entities[index].entity;
    } else {
      previous->next = EntityLinkOf(g_scene.entities[index].entity);
    }
    previous = g_scene.entities[index].entity;
  }
}

// asm: LoadSceneObjects 431a..438d
// Makes an Entity for every object in one section of the mission stream. Each
// joins its group's list and tree, and then its spawn routine runs.
static void LoadGroundRecords(MissionBytePtr stream, uint16_t *cursor,
                              const SceneLoadInputs *inputs) {
  for (;;) {
    SceneBlobRef blob;
    uint16_t index;
    EntityPtr entity;
    uint8_t allocation_size;
    uint8_t group;
    SceneSpawnFn spawn_init;
    EntityDrawFn draw_fn;
    uint16_t type;
    uint16_t object_class;
    EntityVec3Ptr record;

    type = stream[(*cursor)++];
    if (type == 0xff) {
      return;
    }
    blob = g_scene.blob_index[type];
    object_class = (ModelDescriptorAt(blob.offset))->obj_class;
    ResolveDispatch(inputs->dispatch, inputs->mission_id, object_class, &group,
                    &allocation_size, &draw_fn, &spawn_init);
    index = AllocateEntity(allocation_size, blob, group, draw_fn);
    entity = SceneGetEntity(index);
    // x and z are stored with the sign bit inverted.
    record = (EntityVec3Ptr)(stream + *cursor);
    entity->pos.x.i = (uint16_t)record->x ^ 0x8000u;
    entity->pos.y.i = record->y;
    entity->pos.z.i = (uint16_t)record->z ^ 0x8000u;
    *cursor = *cursor + 6;
    // It joins the tree where it stands now. A spawn routine may still move
    // it, and then the tree is out of date until the group's next rebuild.
    InsertAtGroupHead(index);
    spawn_init(index, inputs);
  }
}

// asm: LoadSceneVariant 438d..4484
// Makes the enemy fighters of Zulu Alert. The table is first written into the
// mission stream, as objects of type 0, so that it is read the way any
// mission's objects are. (@@ZuluAlertTemplate, 43c7.)
static inline void LoadZuluAlertTemplate(MissionBytePtr stream,
                                         uint16_t *cursor,
                                         const SceneLoadInputs *inputs) {
  uint16_t write = *cursor;
  uint8_t item;

  for (item = 0; item < sizeof(kZuluAlertSceneObjects) /
                            sizeof(kZuluAlertSceneObjects[0]);
       ++item) {
    stream[write++] = 0;
    *(EntityVec3Ptr)(stream + write) = kZuluAlertSceneObjects[item];
    write += sizeof(Vec3);
  }
  stream[write] = 0xff;
  LoadGroundRecords(stream, cursor, inputs);
}

// asm: LoadSceneVariant 438d..4484
// Moves the cursor past `section_count` sections of the mission stream. A
// section is a run of seven-byte objects, ended by 0xff.
static void SkipVariantSections(MissionBytePtr stream, uint16_t *cursor,
                                uint8_t section_count) {
  uint8_t section;

  for (section = 0; section < section_count; ++section) {
    for (;;) {
      uint8_t type;

      type = stream[(*cursor)++];
      if (type == 0xff) {
        break;
      }
      *cursor = *cursor + 6;
    }
  }
}

// asm: LoadSceneVariant 438d..4484
// Builds the mission's scene from four containers of models, each loaded
// after what was kept of the one before:
//   0x208  the models every flight has, among them the clouds'
//   0x209  the theatre's fixed objects
//   0x20a  the mission's own objects: fighters, vehicles, ships
//   0x20b  the wrecks, which must come last, because the models above say
//          which of them are wanted
// The stream says where the objects are. Its sections are the fixed objects,
// then the clouds, then the missions' own objects, a section at a time.
void SceneLoad(const SceneLoadInputs *inputs) {
  SceneBlobRef cloud_blob;
  MissionBytePtr stream = Seg3At(kTheatreInstanceStreamBufferOffset);
  uint16_t cursor = 0;
  uint16_t ground_start;
  uint16_t cloud_count;

  ResetLiveState();
  ResetModelRefs();
  g_scene.seg2_cursor = kSeg2PrimaryResourceBufferOffset;
  g_scene.geometry.length = kSeg2PrimaryResourceBufferOffset;
  // The first container is kept whole.
  ResetBlobIndex();
  LoadResourceAtCursor(kBaseGeometryResource);
  WalkBlobContainer(1);
  // Its first models are copied out, since the index of types is reset for
  // each later container.
  memcpy(g_scene.aircraft_models, g_scene.blob_index,
         sizeof(g_scene.aircraft_models));
  memcpy(g_scene.base_models, g_scene.blob_index, sizeof(g_scene.base_models));
  cloud_blob = g_scene.blob_index[kSceneCloudBlobIndex];
  // The clouds follow the stream's first section.
  SkipVariantSections(stream, &cursor, 1);
  cloud_count = stream[cursor++];
  LoadClouds(stream, &cursor, cloud_count, cloud_blob, inputs);
  // The theatre's fixed objects.
  ResetBlobIndex();
  MarkMissionTypes(stream, 0);
  LoadResourceAtCursor(kGroundGeometryResource);
  WalkBlobContainer(0);
  ground_start = 0;
  LoadGroundRecords(stream, &ground_start, inputs);
  // The mission's own objects, or the fighters of Zulu Alert.
  LoadResourceAtCursor(kVariantGeometryResource);
  if (inputs->include_variant) {
    if (inputs->mission_id == kMissionZuluAlert) {
      ResetBlobIndex();
      MarkBlobTypeUsed(0);
      WalkBlobContainer(0);
      LoadZuluAlertTemplate(stream, &cursor, inputs);
    } else {
      SkipVariantSections(stream, &cursor, inputs->variant_section);
      if (stream[cursor] != 0xff) {
        ResetBlobIndex();
        MarkMissionTypes(stream, cursor);
        WalkBlobContainer(0);
        LoadGroundRecords(stream, &cursor, inputs);
      }
    }
  }
  // The wrecks. No type is marked, so only the models asked for by number are
  // kept.
  ResetBlobIndex();
  LoadResourceAtCursor(kWreckGeometryResource);
  WalkBlobContainer(0);
}

// The weapons' models are base models 8..17, by weapon slot.
const SceneModelRef *SceneWeaponModel(uint16_t weapon_slot) {
  return &g_scene.base_models[8 + weapon_slot];
}

// asm: CalcRotationFromEntityAngles 1f3a..1f43
//   -> CalcAndSetEntityRotationMatrix
void BuildEntityMatrixFromAngles(EntityPtr entity) {
  BuildEntityRotationMatrix(&entity->rot, entity->pitch_idx,
                            entity->heading_idx, entity->roll_idx);
}

// asm: CalcAndSetEntityRotationMatrix 1f43..1ff7
void BuildEntityRotationMatrix(Mat3 *matrix, Angle pitch, Angle heading,
                               Angle roll) {
  Fp1_15 cos_pitch = TrigCosInline(pitch);
  Fp1_15 sin_pitch = TrigSinInline(pitch);
  Fp1_15 cos_heading = TrigCosInline(heading);
  Fp1_15 sin_heading = TrigSinInline(heading);
  Fp1_15 cos_roll = TrigCosInline(roll);
  Fp1_15 sin_roll = TrigSinInline(roll);
  Fp1_15 sin_heading_sin_roll = Imul16Q15Inline(sin_heading, sin_roll);
  Fp1_15 cos_heading_sin_roll = Imul16Q15Inline(cos_heading, sin_roll);
  Fp1_15 sin_heading_cos_roll = Imul16Q15Inline(sin_heading, cos_roll);
  Fp1_15 cos_heading_cos_roll = Imul16Q15Inline(cos_heading, cos_roll);

  matrix->right.y = NegI16(Imul16Q15Inline(cos_pitch, sin_roll));
  matrix->up.y = Imul16Q15Inline(cos_pitch, cos_roll);
  matrix->forward.x = Imul16Q15Inline(sin_heading, cos_pitch);
  matrix->forward.z = Imul16Q15Inline(cos_heading, cos_pitch);
  matrix->forward.y = sin_pitch;
  matrix->up.z = NegI16(AddI16(Imul16Q15Inline(sin_pitch, cos_heading_cos_roll),
                               sin_heading_sin_roll));
  matrix->right.z = SubI16(Imul16Q15Inline(sin_pitch, cos_heading_sin_roll),
                           sin_heading_cos_roll);
  matrix->right.x = AddI16(Imul16Q15Inline(sin_pitch, sin_heading_sin_roll),
                           cos_heading_cos_roll);
  matrix->up.x = SubI16(cos_heading_sin_roll,
                        Imul16Q15Inline(sin_pitch, sin_heading_cos_roll));
}

// asm: CalcHeadingAndPitch 13a3..13c5 -> Atan2
void ComputeEntityDirectionAnglesToPoint(ConstEntityPtr entity,
                                         WorldCoordinate point_x,
                                         WorldCoordinate point_y,
                                         WorldCoordinate point_z, Angle *pitch,
                                         Angle *heading) {
  int16_t dy = SubI16(point_y, entity->pos.y.i);
  int16_t dx = SubI16(point_x, entity->pos.x.i);
  int16_t dz = SubI16(point_z, entity->pos.z.i);
  uint16_t abs_x = dx < 0 ? (0u - (uint16_t)dx) : (uint16_t)dx;
  uint16_t abs_z = dz < 0 ? (0u - (uint16_t)dz) : (uint16_t)dz;
  int16_t horizontal = abs_x > abs_z ? abs_x : abs_z;

  *heading = Atan2(dx, dz);
  *pitch = Atan2(dy, horizontal);
}

// asm: PlayerDistanceSquared 1378..1383 -> CalcDistanceSqToEntity
uint32_t PlayerDistanceSquared(const FpVec3 *position) {
  return CalcDistanceSqToEntity(position, g_player.position.x.i,
                                g_player.position.y.i, g_player.position.z.i);
}

// asm: CalcDistanceSqToEntity 1383..13a3
uint32_t CalcDistanceSqToEntity(const FpVec3 *position, int16_t x, int16_t y,
                                int16_t z) {
  int16_t dx = SubI16(x, position->x.i);
  int16_t dy = SubI16(y, position->y.i);
  int16_t dz = SubI16(z, position->z.i);
  uint32_t sum = Imul16(dx, dx);

  sum += (uint32_t)Imul16(dz, dz);
  sum += (uint32_t)Imul16(dy, dy);
  return sum;
}

void MoveEntityForFrame(EntityPtr entity) {
  IntegrateEntityPosition(entity, Mul16(g_frame_delta, entity->speed) >> 16);
}

void IntegrateEntityPosition(EntityPtr entity, uint16_t velocity) {
  // Each axis moves by the nose's component along it times the distance.
  entity->old_pos.x = entity->pos.x.i;
  entity->pos.x.bits += Imul16(entity->rot.forward.x, velocity);
  entity->old_pos.z = entity->pos.z.i;
  entity->pos.z.bits += Imul16(entity->rot.forward.z, velocity);
  entity->old_pos.y = entity->pos.y.i;
  entity->pos.y.bits += Imul16(entity->rot.forward.y, velocity);
}

// Moves an angle, with its 16-bit fraction, by `error` times `rate`. Returns
// the new angle in the high word and the new fraction in the low. The sum is
// the original's: the high word of the product is doubled but its low word is
// not, and one is always added before the angle is cut to its even values.
static uint32_t AdvanceSteeringAccumulator(uint16_t angle, uint16_t fraction,
                                           uint16_t error, uint16_t rate) {
  uint32_t product = Imul16(error << 5, rate);
  uint16_t product_low = product;
  uint16_t next_fraction = fraction + product_low;
  uint16_t carry = next_fraction < fraction;
  uint16_t product_high = (uint16_t)(product >> 16) << 1;

  angle = (angle + product_high + 1 + carry) & kAngleEvenMask;
  return ((uint32_t)angle << 16) | next_fraction;
}

// The settings of SetSteeringJitter.
static uint8_t g_steer_jitter_chance;
static uint16_t g_steer_game_tick_periods_elapsed;
static uint8_t g_steer_pilot_rank;

void SetSteeringJitter(uint16_t chance, uint16_t game_tick_periods_elapsed,
                       uint16_t pilot_rank) {
  g_steer_jitter_chance = chance;
  g_steer_game_tick_periods_elapsed = game_tick_periods_elapsed;
  g_steer_pilot_rank = pilot_rank;
}

// How the steering feels. The pitch closes on its error, faster the larger it
// is. The bank does the same toward the heading error itself, up to the turn
// limit, so an Entity rolls level as it comes round to its target. The bank
// then turns the heading by a fixed amount in every *frame*, whatever the
// frame took, so on a faster machine everything that steers turns tighter.
// Pitch, roll and movement do go by the time.
//
// Every 128 ticks (1.3 seconds) an Entity whose bank is limited may change
// its mind, with the chance that SetSteeringJitter gave: five times in six it
// takes a new turn limit, and otherwise a new speed.
// (SteerAndIntegrateEntity, 3cb1.)
uint8_t SteerAndRotateEntity(EntityPtr entity, uint16_t pitch_error,
                             uint16_t heading_error, uint16_t heading_shift) {
  uint16_t rate = g_frame_delta;
  uint32_t angle_and_fraction;
  uint16_t heading_complement;
  uint16_t desired_roll;
  uint16_t turn_cap;
  int16_t roll_error;
  uint16_t roll_rate;
  int16_t signed_roll;
  uint8_t turn_is_limited = 0;

  pitch_error &= kAngleEvenMask;
  heading_error &= kAngleEvenMask;
  // A frame longer than ten ticks steers as if it took ten.
  if ((rate >> 8) >= 10) {
    rate = (rate & 0x00ff) | 0x0a00;
  }
  angle_and_fraction = AdvanceSteeringAccumulator(
      entity->pitch_idx, SteerView(entity)->pitch_idx_frac, pitch_error,
      rate >> 3);
  SteerView(entity)->pitch_idx_frac = angle_and_fraction;
  entity->pitch_idx = angle_and_fraction >> 16;
  // The bank to aim for: what is left to turn, but not more than the turn
  // limit to either side. Within the limit, a tight limit is eased to 0x34
  // (18 degrees of bank).
  heading_complement = kAngleEvenMask - heading_error;
  desired_roll = heading_complement;
  turn_cap = (uint16_t)SteerView(entity)->turn_limit << 1;
  if (desired_roll >= turn_cap && heading_error >= turn_cap) {
    turn_is_limited = 1;
    desired_roll = turn_cap;
    if (heading_complement >= kAngleHalfTurn) {
      desired_roll ^= kAngleEvenMask;
    }
  } else if (SteerView(entity)->turn_limit < 0x34) {
    SteerView(entity)->turn_limit = 0x34;
  }
  // The roll goes three times as fast as the pitch, and half of that once it
  // is within 0x40 (11 degrees) of the bank it aims for.
  roll_rate = ((uint32_t)(rate >> 1) + rate) >> 2;
  roll_error = desired_roll - entity->roll_idx;
  if ((uint16_t)(roll_error + 0x40) < 0x80) {
    roll_rate >>= 1;
  }
  angle_and_fraction = AdvanceSteeringAccumulator(
      entity->roll_idx, SteerView(entity)->roll_idx_frac, roll_error,
      roll_rate);
  SteerView(entity)->roll_idx_frac = angle_and_fraction;
  entity->roll_idx = angle_and_fraction >> 16;
  // The heading turns by the bank: half the roll, the other way round, times
  // two for each step of heading_shift, in 32nds of an angle unit.
  signed_roll = (~entity->roll_idx) & kAngleMask;
  if (((uint16_t)signed_roll & kAngleHalfTurn) != 0) {
    signed_roll = (uint16_t)signed_roll | 0xf800;
  }
  signed_roll >>= 1;
  SteerView(entity)->heading_idx_x32 =
      (SteerView(entity)->heading_idx_x32 +
       ((uint16_t)signed_roll << heading_shift));
  entity->heading_idx =
      (SteerView(entity)->heading_idx_x32 >> 5) & kAngleEvenMask;
  BuildEntityMatrixFromAngles(entity);
  // The change of mind. The random number is drawn before the chance is
  // looked at, and has to be, since the draws of a chance of 0 count too.
  if (turn_is_limited && (g_steer_game_tick_periods_elapsed & 0x0080) != 0) {
    uint16_t random = Random();
    uint8_t random_low = random;

    if (HiU8(random) < g_steer_jitter_chance) {
      if (random_low >= 44) {
        SteerView(entity)->turn_limit = random_low;
      } else {
        uint16_t speed_target = (((uint16_t)random_low * 0x0101u) >> 2);

        speed_target += (speed_target >> 1);
        // The mean of its speed and a random one: 190 to 710 mph, or 32 more
        // against a pilot of rank 3 or 4.
        speed_target = speed_target + (g_steer_pilot_rank < 3 ? 1536 : 1792);
        entity->speed = (uint16_t)(speed_target + (uint16_t)entity->speed) >> 1;
      }
    }
  }
  return turn_is_limited;
}
