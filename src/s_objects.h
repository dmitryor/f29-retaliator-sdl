// s_objects.h: The scene: all the Entities of a flight and how they are
// organized. This module creates Entities from the mission's data, keeps
// them in lists and search trees, and works out their geometry: positions,
// orientation matrices, bearings and distances. What an Entity does is in
// s_combat.c.
//
// Entities are carved one after another from an arena in the Seg3 region
// and are never freed one by one. Each belongs to a group, a list of the
// Entities of one kind. Most groups also have a search tree over the same
// Entities, which finds those inside a rectangle of the ground without
// visiting all of them. Missiles and decoys come and go during a flight, so
// they are pooled: a pool is a list of free Entities and a group of those in
// use.
#ifndef RETAL_S_OBJECTS_H
#define RETAL_S_OBJECTS_H

#include <stdint.h>

#include "s_entity.h"
#include "retal.h"
#include "m_segments.h"
#include "m_value.h"

enum {
  kSceneMaximumEntities = 512,
  kSceneMaximumBlobTypes = 256,  // models in a container, or model numbers
  kSceneAircraftModelCount = 2,
  kSceneCloudBlobIndex = 4,  // of the first geometry container
  // How much of the Entity record each kind is given (s_entity.h).
  kSceneSmallEntitySize = 0x33,     // scenery and clouds
  kSceneTimedEntitySize = 0x35,     // a decoy, which also has an expiry_tick
  kSceneOrientedEntitySize = 0x5c,  // a missile or an object with a script
  kSceneAiEntitySize = 0x61,        // an enemy fighter
  // Fixed places in the Seg3 region: the player's Entity, its shadow and the
  // four cannon rounds, one after another, then the explosions and the queue
  // of area damage, and then the arena that all other Entities are carved
  // from. (07object.inc FixedEntitySize, PlayerShadowEntity,
  // CannonRoundEntities.)
  kSceneEntityPoolStart = 0x1006,
  kSceneFixedEntitySize = 0x51,
  kScenePlayerShadowEntity = kPlayerEntityBase + kSceneFixedEntitySize,
  kSceneCannonRoundEntities = kScenePlayerShadowEntity + kSceneFixedEntitySize,
  kSceneRenderScratchStart = 0xd000,
  // Where geometry starts in the Seg2 region.
  kSeg2PrimaryResourceBufferOffset = 0x0a20,
  // The classes below 0x97 are counted, alive and destroyed.
  kSceneEntityClassCount = 151,
  kSceneNoGroup = 0xff
};

// port-only: name the player's ground shadow, the fixed Entity after the
//   player's, without allocating state. (07object.inc PlayerShadowEntity.)
static inline EntityPtr PlayerShadowEntity(void) {
  return EntityAt(kScenePlayerShadowEntity);
}

// The groups of scene objects. The hit tests, the radar and the animation
// scripts each go through some of the groups and not the others.
enum SceneGroup {
  kSceneGroupClouds = 0,            // the one group without a tree
  kSceneGroupStatic,                // scenery: whatever has no other group
  kSceneGroupAiFighter,             // enemy fighters, or the opponent
  kSceneGroupSamLaunch,             // SAM launchers that have not fired
  kSceneGroupShipAndFriendlyArmor,  // warships and friendly tanks
  kSceneGroupEnemyArmor,            // enemy tanks, and the convoy of Heat
  kSceneGroupScriptedFlight,        // cruise missiles
  kSceneGroupRouteTraffic,          // trucks, landing craft, Lizard's column
  kSceneGroupTrain,                 // trains
  // Wrecks. A destroyed object that leaves one moves here from its own group.
  // It is still drawn and can be hit again.
  kSceneGroupWreck,
  kSceneGroupCount
};

// A blob is one loaded model, given by where it lies in the Seg2 region.
typedef struct SceneBlobRef {
  uint16_t offset;
  uint16_t length;
} SceneBlobRef;

typedef struct SceneModelRef {
  SceneBlobRef blob;
} SceneModelRef;

// The two models of a player aircraft.
typedef struct SceneAircraftModelSet {
  SceneBlobRef body;
  SceneBlobRef shadow;
} SceneAircraftModelSet;

// A group: the list of its Entities, linked through Entity.next, and the
// root of the spatial tree over the same Entities, 0 if it has none.
typedef struct SceneSpatialGroup {
  EntityPtr entity_list;
  EntityPtr spatial_root;
} SceneSpatialGroup;

// A pool: the Entities not in use, and the group of those that are. The free
// list stands directly before the group, as in the original. (structs.inc
// SceneEntityPool.)
typedef struct SceneEntityPool {
  EntityPtr free_list;
  SceneSpatialGroup active;
} SceneEntityPool;

// port-only bookkeeping for one Entity created from mission data.
typedef struct SceneEntityRecord {
  EntityPtr entity;
  uint8_t group;     // the group it is in, or kSceneNoGroup when in none
  uint8_t crashing;  // nonzero for a fighter that has been shot down
} SceneEntityRecord;

// The state of the scene. (Most of it is the original's SceneRuntimeState,
// structs.inc.)
typedef struct SceneRuntime {
  uint16_t arena_used;    // the Seg3 offset of the arena's first free byte
  uint16_t entity_count;  // how many of `entities` are in use
  SceneSpatialGroup groups[kSceneGroupCount];
  // The pools, all carved from the same arena as the scene's objects.
  SceneEntityPool player_missile_pool;
  SceneEntityPool ai_missile_pool;
  // The SAM pool starts with no free Entities. When a SAM is launched, the
  // launcher itself becomes the missile and joins the active group, and when
  // the missile is spent it is put on this free list for good. So a launcher
  // fires once in a mission.
  SceneEntityPool sam_missile_pool;
  // The player's decoys, nine of chaff and nine flares.
  SceneEntityPool chaff_pool;
  SceneEntityPool flare_pool;
  // The enemy fighters' decoys. Each fighter brings four, and all share them.
  SceneEntityPool ai_decoy_pool;
  // Head to head only: the free Entities that the opponent's missiles are
  // received into, and the tree they are drawn from.
  EntityPtr peer_missile_free_list;
  EntityPtr peer_missile_spatial_root;
  // The tree of the cannon rounds in flight, rebuilt every frame.
  EntityPtr cannon_spatial_root;
  // Head to head only: player missiles that have hit something and are held
  // until the opponent has been told.
  EntityPtr hit_report_list;
  // The Entities destroyed so far, which mission objectives are checked
  // against.
  EntityPtr destroyed_list;
  // The loaded geometry, and the Seg2 offset where the next resource is
  // loaded.
  GeometryView geometry;
  uint16_t seg2_cursor;
  // The models that every mission has, saved from the first geometry
  // container before the next one takes over the index below: the two player
  // aircraft, F-22 and F-29, and then the whole set. In base_models the first
  // four are the player aircraft's again, body and shadow, and the rest are
  // 4 the cloud, 5 chaff, 6 the flare, 7 the SAM and 8..17 the weapons, by
  // weapon slot.
  SceneAircraftModelSet aircraft_models[kSceneAircraftModelCount];
  SceneModelRef base_models[18];
  // The models that take the place of a destroyed one, by the number that
  // ModelDescriptor.damage_stage refers to them by.
  SceneModelRef model_by_id[kSceneMaximumBlobTypes];
  // The models of the geometry container being unpacked, by place in it.
  SceneBlobRef blob_index[kSceneMaximumBlobTypes];
  SceneEntityRecord entities[kSceneMaximumEntities];
  // How many Entities of each class have been destroyed, and how many are
  // left. They are bytes and wrap.
  uint8_t entity_class_destroyed[kSceneEntityClassCount];
  uint8_t entity_class_alive[kSceneEntityClassCount];
  // Nonzero while an enemy fighter on its attack run has the player nearly
  // ahead of it. It lights the enemy lock lamp.
  uint8_t enemy_has_lock;
  // How far off the nose of the best-aimed attacking fighter the player is,
  // as an angle, or kNoAttackerBearing when no fighter is attacking. The
  // smaller it is, the faster the attack tone beeps. (Smc_MinAttackerBearing,
  // 382a.)
  uint8_t min_attacker_bearing;
  // The clock time before which no enemy fighter attacks and no SAM is
  // launched.
  uint16_t enemy_missile_fire_start_tick;
} SceneRuntime;

enum {
  kNoAttackerBearing = 0x80
};

// What becomes of an object of the mission when the scene is loaded. Its
// class is looked up in a dispatch table. A record for the class names the
// group the new Entity joins and a routine that finishes setting it up. An
// object without a record is plain scenery. The table is a_catalogue.c's, and
// reaches the loader through SceneLoadInputs. (ObjectDispatchTable, 4dec.)
typedef struct SceneLoadInputs SceneLoadInputs;

// Finishes the set-up of the Entity just created, entry `index` of
// SceneRuntime.entities.
typedef void (*SceneSpawnFn)(uint16_t index, const SceneLoadInputs *inputs);

typedef struct DispatchRecord {
  uint16_t object_class;
  uint8_t group;  // enum SceneGroup
  SceneSpawnFn spawn_init;
} DispatchRecord;

typedef struct SceneDispatchTable {
  const DispatchRecord *records;
  // The routines that draw a new Entity: an object that has a record is drawn
  // turned as it stands, scenery and clouds always square to the world. They
  // are given here so that this module does not depend on the renderer.
  EntityDrawFn matched_draw_fn;
  EntityDrawFn direct_draw_fn;
  // Each mission's spawn list: which records its objects are looked up in.
  // The lists come first. Then, from kSpawnListOffsetsStart + 1 on, comes one
  // byte for each mission, from mission 1, that says where in the array its
  // list starts.
  // An entry of a list is a record's number times 3, and the last entry of a
  // list has bit 7 set. (MissionSpawnLists, 4603, and
  // MissionSpawnListOffsets, 4642.)
  const uint8_t *type_codes;
  uint8_t type_code_count;
} SceneDispatchTable;

// Where the missions' part of type_codes begins, less one because there is no
// mission 0. It has to follow the table (kMissionSpawnLists, a_catalogue.c).
enum {
  kSpawnListOffsetsStart = 0x3e
};

// What a scene is loaded from, besides the mission's resources.
struct SceneLoadInputs {
  const SceneDispatchTable *dispatch;
  uint8_t mission_id;
  uint8_t include_variant;  // nonzero: with the mission's own objects
  uint8_t variant_section;  // which section of the theatre's file has them
  uint16_t game_tick;
  uint8_t pilot_rank;
  // How far the tanks of the tank battle are moved from where the file has
  // them, in world units.
  int16_t battle_site_offset_x;
  int16_t battle_site_offset_z;
};

// Adds every Entity of the list that starts at `chain_head` to the search
// tree at `*root`. The root is not cleared first.
void InsertChainIntoSpatialTree(EntityPtr *root, EntityPtr chain_head);

// A rectangle of the ground, inclusive at both ends of both axes.
typedef struct AaBbWindow {
  int16_t x_min;
  int16_t x_max;
  int16_t z_min;
  int16_t z_max;
} AaBbWindow;

// Called for each Entity a tree walk finds. A nonzero result stops the
// walk.
typedef uint8_t (*SpatialTreeVisitor)(EntityPtr node);

// Calls `visit` for every Entity of the tree at `root` that lies inside
// `window`, skipping the branches that cannot have any. The order is the
// tree's own (lower branch, node, higher branch), which has nothing to do
// with distance. Returns the Entity at which the visitor stopped the walk, or
// 0 if it ran to the end.
EntityPtr WalkSpatialTreeInBox(EntityPtr root, const AaBbWindow *window,
                               SpatialTreeVisitor visit);

// Creates the opponent's aircraft for head to head, with the given model. It
// is a MiG-29 by class and the only one of the enemy fighters.
EntityPtr SceneAllocatePeerAircraft(uint16_t body_model);

// Empties the scene and points it at the Seg2 region.
void SceneInitialize(void);

// A spawn routine that does nothing, for classes that need no set-up.
void SceneSpawnNoOp(uint16_t index, const SceneLoadInputs *inputs);

// Loads a mission's scene: reads its geometry and object list from the
// mission's resources and creates an Entity for each object.
void SceneLoad(const SceneLoadInputs *inputs);

// The Entity of entry `index` of SceneRuntime.entities, unchecked.
EntityPtr SceneGetEntity(uint16_t index);

// Based pointer types for bytes and vectors in the two regions.
typedef uint8_t *Seg2BytePtr;
typedef uint8_t *EntityBytePtr;
typedef Vec3 *EntityVec3Ptr;
typedef uint8_t *MissionBytePtr;

// Builds the orientation matrix for the three angles, into any segment. Its
// elements are Fp1_15 products (m_math.h Imul16Q15), truncated and not
// rounded.
void BuildEntityRotationMatrix(Mat3 *matrix, Angle pitch, Angle heading,
                               Angle roll);

// Sets an Entity's matrix from its own three angles.
void BuildEntityMatrixFromAngles(EntityPtr entity);

// The scene.
extern SceneRuntime g_scene;

#endif  // RETAL_S_OBJECTS_H
