// s_combat.c: Combat (s_combat.h, and s_local.h for what only the simulation
// uses). In this order: the weapon tables, explosions and their sounds, the
// engine's sound, hit tests, decoys, firing and guiding, damage to the player,
// the enemy's missiles, target lock, damage to everything else, area damage,
// the animation scripts, and what the enemy fighters do.

#include "s_combat.h"

#include <limits.h>
#include <string.h>

#include "cockpit.h"
#include "m_math.h"
#include "retal.h"
#include "m_sfx.h"
#include "m_value.h"
#include "r_render3d.h"
#include "r_view.h"
#include "s_armament.h"
#include "s_condition.h"
#include "s_entity.h"
#include "s_link.h"
#include "s_objects.h"
#include "s_player.h"
#include "s_local.h"
#include "s_panelmsg.h"
#include "s_sortie.h"

CombatState g_combat;

// The weapons, by slot. A weapon has a row in each of these four tables.
//
// Changing how far a weapon goes takes three numbers. A missile flies
// speed * lifetime / 512 units and is gone. The range is separate: it only
// decides how far the HUD marks a target as in range and the search for one
// looks. As it is, every missile can fly beyond its range except the
// Backwinder, which falls short of it.
//
// All missiles steer alike, and nothing here says how one is guided. That
// only matters for those fired at the player, and their model tells: the
// AMRAAM's or the SAM's is radar, the ASRAAM's infrared. The decoy that draws
// one off and the warning go by it.
//
// In the lifetimes and the speeds the last row is not the cannon's. It is
// that of every missile fired at the player, a fighter's of either kind and
// a SAM. A cannon round's own numbers are in CombatFireSelectedWeapon and
// CombatIntegrate. (WeaponTargetKindTable, fb41, and those after it.)
static const uint8_t kWeaponTargetKind[kCombatWeaponCount] = {
    kTargetKindAir,     // 0 AIAAM Firebolt
    kTargetKindAir,     // 1 AMRAAM
    kTargetKindAir,     // 2 AIM-9M-R Sidewinder
    kTargetKindAir,     // 3 ASRAAM
    kTargetKindAir,     // 4 Backwinder 9X
    kTargetKindGround,  // 5 Maverick
    kTargetKindNone,    // 6 CSW
    kTargetKindGround,  // 7 MRASM
    kTargetKindGround,  // 8 ASALM
    kTargetKindCannon   // 9 the cannon
};
// How long a missile flies, in ticks.
static const uint16_t kMissileLifetime[kCombatWeaponCount] = {
    400,  // 0 AIAAM: 4 seconds
    240,  // 1 AMRAAM
    225,  // 2 Sidewinder
    250,  // 3 ASRAAM
    150,  // 4 Backwinder: 1.5 seconds
    400,  // 5 Maverick
    425,  // 6 CSW
    900,  // 7 MRASM: 9 seconds
    920,  // 8 ASALM
    250   // 9 the enemy's missiles: 2.5 seconds
};
// The range the HUD shows, in units of Entity.view, which are eight feet.
static const uint16_t kWeaponMaxRange[kCombatWeaponCount] = {
    5600,   // 0 AIAAM: 8.5 miles
    3120,   // 1 AMRAAM: 4.7
    2193,   // 2 Sidewinder: 3.3
    2437,   // 3 ASRAAM: 3.7
    2333,   // 4 Backwinder: 3.5
    2600,   // 5 Maverick: 3.9
    2762,   // 6 CSW: 4.2
    5850,   // 7 MRASM: 8.9
    10000,  // 8 ASALM: 15.2
    3120    // 9 the cannon: 4.7, though a round flies only 4 miles
};
// The speed, 8 to the mph (Entity.speed), and how far it reaches with the
// lifetime above. The mph are those of the airspeed readout, and everything
// in the game covers about four times as much ground as they say. A negative
// speed is for a missile fired backwards, which only the Backwinder is.
static const int16_t kMissileSpeed[kCombatWeaponCount] = {
    15250,   // 0 AIAAM: 1906 mph, 9.0 miles
    13875,   // 1 AMRAAM: 1734 mph, 4.9 miles
    12437,   // 2 Sidewinder: 1555 mph, 4.1 miles
    12750,   // 3 ASRAAM: 1594 mph, 4.7 miles
    -12250,  // 4 Backwinder: 1531 mph, 2.7 miles
    10625,   // 5 Maverick: 1328 mph, 6.3 miles
    8666,    // 6 CSW: 1083 mph, 5.4 miles
    8125,    // 7 MRASM: 1016 mph, 10.8 miles
    12500,   // 8 ASALM: 1563 mph, 17.0 miles
    12750    // 9 the enemy's missiles: 1594 mph, 4.7 miles
};
// Which classes are targets on the ground: 1 if an air-to-ground weapon can
// lock on to one, and if making a wreck of one counts in head to head. The
// score of a mission has nothing to do with it, and is in the models
// (ModelDescriptor.damage_score). A class beyond the table is no target.
// (GroundTargetClassTable, fb87.)
enum {
  kGroundTargetClassCount = 105
};
static const uint8_t kGroundTargetClass[kGroundTargetClassCount] = {
    0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 0, 1, 0, 0,  // 0x00
    0, 1, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0,  // 0x10
    0, 0, 1, 1, 1, 0, 0, 0, 1, 1, 1, 1, 0, 1, 1, 0,  // 0x20
    1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1,  // 0x30
    0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 1, 1, 1, 1, 0, 1,  // 0x40
    0, 0, 0, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,  // 0x50
    1, 1, 1, 0, 1, 1, 1, 1, 1};                      // 0x60

// asm: SpawnExplosionAtEntity 40a6..412c
// asm: SpawnExplosionAtPlayer 412c..4198
void CombatSpawnExplosion(const FpVec3 *position, uint8_t flags) {
  CombatExplosion *explosion =
      &g_combat.explosions[g_combat.explosion_write_cursor];

  explosion->position = *position;
  // Only the whole units of the position are kept.
  explosion->position.x.f = 0;
  explosion->position.y.f = 0;
  explosion->position.z.f = 0;
  // It lasts 63 ticks (0.6 seconds). The first picture stays for 13 ticks and
  // the five others for 10 each, which RenderExplosion counts back from the
  // end, so a longer life only makes the first picture stay longer.
  explosion->expiry_tick = g_game_tick + 63;
  explosion->active = 1;
  if (flags != kCombatExplosionKeepFlags) {
    // Only the size bits change. The rest are the last explosion's.
    explosion->flags = (explosion->flags & 0xfc) | (flags & 3);
  }
  g_combat.explosion_write_cursor =
      (g_combat.explosion_write_cursor + 1) % kCombatExplosionCount;
  // The ring is full, so the oldest explosion goes out early.
  if (g_combat.explosion_write_cursor == g_combat.explosion_read_cursor) {
    g_combat.explosions[g_combat.explosion_read_cursor].active = 0;
    g_combat.explosion_read_cursor =
        (g_combat.explosion_read_cursor + 1) % kCombatExplosionCount;
  }
}

// Plays the blast of an explosion at `position` on the engine channel, louder
// the nearer it is to the camera, in eight steps. From 8192 units (6 miles)
// on there is nothing to hear. A smaller explosion sounds farther away than
// it is: `size_class` doubles the squared distance for a cannon round, which
// makes it 1.4 times as far, and takes it eightfold for a shell burst, 2.8
// times as far. A blast silences the attack tone. (PlayBlastSfxByRange,
// 4134.)
static void PlayBlastSfxByRange(const FpVec3 *position, uint8_t size_class) {
  enum {
    // The high word of the squared distance: 1024 is 8192 units. From
    // 512, 5800 units, on it is all the quietest step.
    kBlastRangeSilent = 1024,
    kBlastRangeFar = 512,
    kBlastRangeFarthest = 511
  };
  uint16_t range;

  // The attack tone, if it is sounding, stops.
  if ((uint8_t)SfxCue(kSfxGetChannelCue, kSfxChannelEvent) ==
      kSfxCueAttackTone) {
    PlayEventCueGated(kSfxCueNone);
  }
  range = HiU16(CalcDistanceSqToEntity(position, g_view.camera.position.x.i,
                                       g_view.camera.position.y.i,
                                       g_view.camera.position.z.i));
  if (range >= kBlastRangeSilent) {
    return;
  }
  // Bit 1 only counts together with bit 0.
  if ((size_class & kBlastSizeCannon) != 0) {
    range <<= 1;
    if ((size_class & kBlastSizeSmallerBit) != 0) {
      range <<= 2;
    }
  }
  if (range >= kBlastRangeSilent) {
    return;
  }
  if (range >= kBlastRangeFar) {
    range = kBlastRangeFarthest;
  }
  // Eight steps, 0 the nearest. The cues are numbered from the farthest.
  SfxCue(kSfxSetChannelCue | (kSfxCueBlastNear - (range >> 6)),
         kSfxChannelEngine);
}

// The blast of a full-size explosion. (PlayBlastSfx, 4132.)
static void PlayBlastSfx(const FpVec3 *position) {
  PlayBlastSfxByRange(position, kBlastSizeNear);
}

// The small burst where a cannon round strikes. (SpawnCannonImpactExplosion,
// 4110.)
static void SpawnCannonImpactExplosion(EntityPtr round) {
  FpVec3 position = round->pos;

  PlayBlastSfxByRange(&round->pos, kBlastSizeCannon);
  CombatSpawnExplosion(&position, kBlastSizeCannon);
}

// The Entity of cannon round `index`.
static inline EntityPtr CannonRound(uint16_t index) {
  return EntityAt(kSceneCannonRoundEntities + index * kSceneFixedEntitySize);
}

void SpawnExplosionAtPlayer(void) {
  CombatSpawnExplosion(&g_player.position, kBlastSizeNear);
  PlayBlastSfx(&g_player.position);
}

// asm: UpdateEngineSound 4198..4209
// Chooses the engine's sound for where the camera is. Its pitch follows the
// g-load and the thrust.
void UpdateEngineSound(uint8_t flight_options) {
  enum {
    // The base of the pitch, before g-load and thrust.
    kEnginePitchBaseOutside = 925,
    kEnginePitchBaseCockpit = 2175,
    // The height, 80 units (320 feet), above which an engine that is idling
    // is heard from outside.
    kEngineIdleCameraY = -80
  };
  uint8_t playing = SfxCue(kSfxGetChannelCue, kSfxChannelEngine);
  uint8_t cue = kSfxCueNone;
  uint16_t thrust;
  uint16_t pitch;

  // A blast is left to finish.
  if (playing > kSfxCueEngineCockpit) {
    return;
  }
  // The compare must be signed, so that kSoundModeSilent, 0x80, is below
  // kSoundModeAllSounds.
  if ((int8_t)flight_options >= (int8_t)kSoundModeAllSounds) {
    thrust = g_flight.engine_thrust;
    pitch = (int16_t)g_flight.load_factor << 1;
    if (g_view.mode < kViewModeFullScreen ||
        (g_view.mode >= kViewModeCockpitNoPanel &&
         g_view.mode < kViewModeEjected)) {
      // From the cockpit, with or without the panel. The thrust counts twice.
      thrust <<= 1;
      if (thrust != 0) {
        cue = kSfxCueEngineCockpit;
        pitch += kEnginePitchBaseCockpit;
      }
    } else if (g_view.mode < kViewModeEjected && thrust != 0) {
      cue = kSfxCueEngineOutside;
      pitch += kEnginePitchBaseOutside;
    } else if ((uint16_t)g_view.camera.position.y.i <
               (uint16_t)kEngineIdleCameraY) {
      // Idling, or gone: the pilot is on the parachute. As the compare is
      // unsigned, a camera on the ground would hear it too.
      cue = kSfxCueEngineInaudible;
    }
  }
  // Only a change of cue is sent, but the pitch every time.
  if (playing != cue) {
    SfxCue(kSfxSetChannelCue | cue, kSfxChannelEngine);
  }
  if (cue >= kSfxCueEngineOutside) {
    SfxCue(kSfxSetCueDivisor | kSfxChannelEngine, (pitch - thrust) << 2);
  }
}

// Whether a point that moved by `delta` to reach `current` came within
// `extent` of `target` on one axis. It misses only when the target is more
// than `extent` to the same side of it before the move and after. So a fast
// missile cannot jump over a thin target.
static uint8_t AxisSweepOverlaps(int16_t target, int16_t current, int16_t delta,
                                 int16_t extent) {
  int16_t difference = SubI16(target, current);

  if (difference < 0) {
    difference = AddI16(difference, extent);
    if (difference < 0 && AddI16(difference, delta) < 0) {
      return 0;
    }
  } else {
    difference = SubI16(difference, extent);
    if (difference >= 0 && AddI16(difference, delta) >= 0) {
      return 0;
    }
  }
  return 1;
}

// The groups a sweep searches for something solid. The order counts: the
// first Entity found is hit, and it need not be the nearest.
static const uint8_t kCollisionScanGroups[] = {
    kSceneGroupStatic,         kSceneGroupWreck,
    kSceneGroupEnemyArmor,     kSceneGroupRouteTraffic,
    kSceneGroupTrain,          kSceneGroupShipAndFriendlyArmor,
    kSceneGroupScriptedFlight, kSceneGroupAiFighter};

// The sweep in progress: a round, missile or aircraft that moved this frame,
// and what the search for something in its path needs. There is only one at a
// time, so it is a static and not an argument passed down the walk.
typedef struct SweptHitState {
  // Where the source is now, and how far it came this frame, in whole units.
  int16_t pos_x;
  int16_t pos_y;
  int16_t pos_z;
  int16_t delta_x;
  int16_t delta_y;
  int16_t delta_z;
  // The square around the source that the search is confined to.
  AaBbWindow window;
  uint16_t source_class;
  // The damage a hit does, which is the strength of the source's model. 0 is
  // for a sweep that only looks.
  int16_t damage_strength;
  // How much smaller than its box a target counts in x and z: by
  // extent >> extent_shift, so 2 takes off a quarter and 5 a thirty-second.
  // 0 takes off nothing.
  uint8_t extent_shift;
  // What an Entity inside the window must pass, a kWalkTest value.
  uint8_t walk_test;
  // The group that a CSW is now queueing the Entities of.
  SceneSpatialGroup *queue_group;
  // Set when a CSW goes off, and cleared by the first Entity it queues. Still
  // set afterwards means that it caught nothing.
  uint8_t area_warhead_no_hit;
} SweptHitState;

static SweptHitState g_swept_hit;

// What an Entity inside the sweep's window must pass:
//
//   kWalkTestSweptModel       The source went through its model's box. A
//     model with no height is not solid, except a runway (class 0x2a) to an
//     MRASM, and an Entity waiting for area damage is passed over.
//     (SweptHitVisitor, 96db.)
//   kWalkTestProximity        The source came within 40 units (160 feet) of
//     it, whatever its model. (PoolSweptHitVisitor, 97a1.)
//   kWalkTestWindowOnly       Nothing more: the first one found is taken.
//     (SamLaunchSiteVisitor, 3f20.)
//   kWalkTestQueueAreaDamage  Nothing more, and the walk goes on, so that
//     every one is queued. (QueueAreaDamage, 3fcc.)
enum {
  kWalkTestWindowOnly = 0,
  kWalkTestProximity = 1,
  kWalkTestSweptModel = 2,
  kWalkTestQueueAreaDamage = 3
};

static void QueueAreaDamage(EntityPtr node);

// Whether the sweep's source came within the given distances of `node` on all
// three axes.
static uint8_t SweepOverlapsAll(EntityPtr node, int16_t extent_x,
                                int16_t extent_y, int16_t extent_z) {
  return AxisSweepOverlaps(node->pos.y.i, g_swept_hit.pos_y,
                           g_swept_hit.delta_y, extent_y) &&
         AxisSweepOverlaps(node->pos.z.i, g_swept_hit.pos_z,
                           g_swept_hit.delta_z, extent_z) &&
         AxisSweepOverlaps(node->pos.x.i, g_swept_hit.pos_x,
                           g_swept_hit.delta_x, extent_x);
}

// The kWalkTestSweptModel test.
static inline uint8_t SweptModelHits(EntityPtr node) {
  ConstModelDescriptorPtr descriptor = ModelDescriptorAt(node->model_desc);
  int16_t extent_x = descriptor->extent_x;
  int16_t extent_y = descriptor->extent_y;
  int16_t extent_z = descriptor->extent_z;

  if (g_swept_hit.extent_shift != 0) {
    extent_x = SubI16(
        extent_x, (int16_t)((uint16_t)extent_x >> g_swept_hit.extent_shift));
    extent_z = SubI16(
        extent_z, (int16_t)((uint16_t)extent_z >> g_swept_hit.extent_shift));
  }
  return SweepOverlapsAll(node, extent_x, extent_y, extent_z) &&
         (extent_y != 0 || (descriptor->obj_class == kEntityClassRunway &&
                            g_swept_hit.source_class == kEntityClassMrasm)) &&
         (node->flags & kEntityFlagDamageQueued) == 0;
}

// asm: WalkSpatialTreeInBox 31b3..3369
// Applies the sweep's test to one Entity in the window. Nonzero stops the
// walk there. Queueing area damage never stops it.
static uint8_t SweptHitVisitor(EntityPtr node) {
  if (g_swept_hit.walk_test == kWalkTestQueueAreaDamage) {
    QueueAreaDamage(node);
    return 0;
  }
  return g_swept_hit.walk_test == kWalkTestWindowOnly ||
         (g_swept_hit.walk_test == kWalkTestProximity
              ? SweepOverlapsAll(node, 40, 40, 40)
              : SweptModelHits(node));
}

// The first Entity of the tree at `root`, in the tree's order, that the
// sweep's test accepts, or 0.
static EntityPtr WalkAaBbFirstHit(EntityPtr root) {
  return WalkSpatialTreeInBox(root, &g_swept_hit.window, SweptHitVisitor);
}

// asm: PrepareSweptHitScan 9672..96af
// Sets up a sweep for one moving source: where it is and where it was, its
// class, its model, whose strength is the damage it does, and how much
// smaller than its box a target counts (extent_shift above). The search
// window is not set here, but by each scan.
static void PrepareSweptHitScan(const FpVec3 *position, const Vec3 *old_pos,
                                ConstModelDescriptorPtr descriptor,
                                uint16_t source_class, uint8_t extent_shift) {
  g_swept_hit.pos_x = position->x.i;
  g_swept_hit.pos_y = position->y.i;
  g_swept_hit.pos_z = position->z.i;
  g_swept_hit.delta_x = SubI16(g_swept_hit.pos_x, old_pos->x);
  g_swept_hit.delta_y = SubI16(g_swept_hit.pos_y, old_pos->y);
  g_swept_hit.delta_z = SubI16(g_swept_hit.pos_z, old_pos->z);
  g_swept_hit.source_class = source_class;
  g_swept_hit.damage_strength =
      ModelDescriptorHandle(descriptor) == 0 ? 0 : descriptor->strength;
  g_swept_hit.extent_shift = extent_shift;
}

// Sets the search window to `half_extent` either side of the source. Near the
// edge of the world the window is cut off rather than wrapped.
static void SetSweptHitCullWindow(uint16_t half_extent) {
  g_swept_hit.window.x_min = SatSubI16(g_swept_hit.pos_x, half_extent);
  g_swept_hit.window.x_max = SatAddI16(g_swept_hit.pos_x, half_extent);
  g_swept_hit.window.z_min = SatSubI16(g_swept_hit.pos_z, half_extent);
  g_swept_hit.window.z_max = SatAddI16(g_swept_hit.pos_z, half_extent);
}

// asm: ScanRootsForSweptHit 96af..9788
// Finds the first Entity the source went through and deals it the sweep's
// damage. Returns it, or 0 if nothing was hit. Only Entities whose middle is
// within 1024 units (4096 feet) of the source along x and z are looked at.
static EntityPtr ScanRootsForSweptHit(void) {
  uint8_t group_index;

  SetSweptHitCullWindow(1024);
  g_swept_hit.walk_test = kWalkTestSweptModel;
  for (group_index = 0;
       group_index < (uint8_t)(sizeof(kCollisionScanGroups) /
                               sizeof(kCollisionScanGroups[0]));
       ++group_index) {
    SceneSpatialGroup *group =
        &g_scene.groups[kCollisionScanGroups[group_index]];
    EntityPtr target = WalkAaBbFirstHit(group->spatial_root);

    if (target != 0) {
      SceneApplyDamage(target, group, g_swept_hit.damage_strength);
      return target;
    }
  }
  return 0;
}

// asm: ScanPoolForSweptHit 9788..980c
// Whether the sweep's source came close to an Entity of `pool`. The one found
// is used up, with no explosion and no damage, which the caller sees to.
static inline uint8_t ScanPoolForSweptHit(SceneEntityPool *pool) {
  EntityPtr hit;

  SetSweptHitCullWindow(256);
  g_swept_hit.walk_test = kWalkTestProximity;
  hit = WalkAaBbFirstHit(pool->active.spatial_root);
  if (hit == 0) {
    return 0;
  }
  (void)RetirePoolEntity(pool, hit);
  return 1;
}

// asm: ScanCannonRoundsForHits 3b41..3b85
// Finds what the cannon rounds in flight have hit. A round that hits something
// does the damage of its own model, bursts, and is ready to be fired again.
static inline void ScanCannonRoundsForHits(void) {
  uint16_t index;

  for (index = 0; index < kCombatCannonSlotCount; ++index) {
    EntityPtr round = CannonRound(index);

    if ((round->flags & kCannonRoundReady) != 0) {
      continue;
    }
    PrepareSweptHitScan(&round->pos, &round->old_pos,
                        ModelDescriptorAt(round->model_desc), round->obj_class,
                        0);
    if (ScanRootsForSweptHit() != 0) {
      round->flags |= kCannonRoundReady;
      SpawnCannonImpactExplosion(round);
    }
  }
}

void CombatRestart(const ArmamentLoadout *loadout, uint8_t finite_ammo,
                   uint16_t cannon_ammo_tens) {
  g_combat.chaff_remaining = 9;
  g_combat.flare_remaining = 9;
  // The caller sets the selected weapon.
  g_combat.loadout = *loadout;
  g_combat.loadout.weapon_counts[kArmamentPodOrCannonSlot] = cannon_ammo_tens;
  g_combat.finite_ammo = finite_ammo;
  g_flight.damaged_systems_flags = 0;
  g_combat.missile_launch_alert = 0;
  g_scene.enemy_has_lock = 0;
  g_combat.score_delta = 0;
}

// asm: InitCannonAndExplosionPools 38ae..3a64
// asm: AllocPlayerMissilesAndDecoys 3b85..3be4
void CombatInitialize(const ArmamentLoadout *loadout, uint16_t finite_ammo,
                      uint16_t cannon_ammo_tens, uint16_t mission_id,
                      uint16_t comms_baud_rate_index) {
  uint8_t player_missile_count = kCombatPlayerMissileCount;
  uint16_t cannon_model;
  uint16_t index;

  memset(&g_combat, 0, sizeof(g_combat));
  CombatRestart(loadout, finite_ammo, cannon_ammo_tens);
  g_combat.launch_lateral_offset = 84;
  // The cannon rounds, all ready to fire. Firing one does not set its class,
  // model or draw routine again.
  cannon_model = SceneWeaponModel(kWeaponSlotCannon)->blob.offset;
  for (index = 0; index < kCombatCannonSlotCount; ++index) {
    EntityPtr round = CannonRound(index);

    round->obj_class = kEntityClassCannonRound;
    round->model_desc = cannon_model;
    round->draw_fn = kEntityDrawDirect;
    round->flags = kCannonRoundReady;
  }
  g_scene.cannon_spatial_root = 0;
  g_combat.area_damage_write = AreaDamageRingStart();
  g_combat.area_damage_read = g_combat.area_damage_write;
  // The Entities for missiles and decoys. The enemy fighters' are not among
  // them: each fighter brought its own when the scene was loaded
  // (InitializeAiFighter).
  if (IS_HEAD_TO_HEAD(mission_id)) {
    SceneEntityPool mission_nodes;

    // Head to head has four for the opponent's missiles, and as many for the
    // player's as the link can keep up with: one at 300 baud, three at 1200
    // and four above.
    mission_nodes.free_list = 0;
    SceneAllocatePoolNodes(&mission_nodes, 4, kSceneOrientedEntitySize);
    g_scene.peer_missile_free_list = mission_nodes.free_list;
    player_missile_count = comms_baud_rate_index < 1    ? 1
                           : comms_baud_rate_index == 1 ? 3
                                                        : 4;
  }
  SceneAllocatePoolNodes(&g_scene.player_missile_pool, player_missile_count,
                         kSceneOrientedEntitySize);
  // The opponent's decoys.
  if (IS_HEAD_TO_HEAD(mission_id)) {
    SceneAllocatePoolNodes(&g_scene.ai_decoy_pool, kCombatDecoyCount,
                           kSceneTimedEntitySize);
  }
  SceneAllocatePoolNodes(&g_scene.flare_pool, kCombatDecoyCount,
                         kSceneTimedEntitySize);
  SceneAllocatePoolNodes(&g_scene.chaff_pool, kCombatDecoyCount,
                         kSceneTimedEntitySize);
}

// asm: ScanPlayerMissilesForHits 3e94..3eb0
// Draws one missile off `source`: the first in the list that is chasing it
// and is not of `spared_class` chases `decoy` from now on. (3e94.)
static void RelinkIncomingMissiles(EntityPtr missile, EntityPtr source,
                                   EntityPtr decoy, uint16_t spared_class) {
  while (missile != 0) {
    if (MissileNav(missile)->target_node == EntityLinkOf(source) &&
        missile->obj_class != spared_class) {
      MissileNav(missile)->target_node = EntityLinkOf(decoy);
      return;
    }
    missile = EntityAt(missile->next);
  }
}

// asm: SpawnDecoy 3e6c..3e94
// Puts a decoy from `pool` where `source` is, and draws one missile of
// `lure_list` off the source onto it. The decoy lasts 256 ticks (2.6
// seconds). Returns 0 when the pool has no free Entity. (3e6c.)
static uint8_t SpawnDecoy(SceneEntityPool *pool, uint8_t chaff,
                          EntityPtr source, EntityPtr lure_list,
                          uint16_t spared_class) {
  EntityPtr decoy = ActivatePoolEntity(pool);

  if (decoy == 0) {
    return 0;
  }
  decoy->draw_fn = kEntityDrawDirect;
  decoy->model_desc = g_scene.base_models[chaff ? 5 : 6].blob.offset;
  decoy->expiry_tick = g_game_tick + 256;
  decoy->pos = source->pos;
  RelinkIncomingMissiles(lure_list, source, decoy, spared_class);
  return 1;
}

// asm: DropDecoyFromAircraft 3644..38ae
// No class of missile is spared.
void DropDecoyFromAircraft(EntityPtr aircraft, uint16_t chaff, EntityPtr lure) {
  SpawnDecoy(&g_scene.ai_decoy_pool, chaff, aircraft, lure, 0);
}

// asm: ScanPlayerMissilesForHits 3e59..3e6c
// The player releases a decoy, chaff or a flare. It is spent even if there is
// no Entity free for it, and with none left nothing happens. Returns whether
// a decoy was put out. (3e59.)
static uint8_t ReleaseDecoy(uint8_t *remaining, SceneEntityPool *pool,
                            uint16_t chaff, uint16_t spared_class) {
  if (*remaining == 0) {
    return 0;
  }
  // For a head-to-head opponent, 2 for chaff and 1 for a flare. It is set in
  // every mission, linked or not.
  g_head_to_head.pending_decoy_command = chaff ? 2 : 1;
  --*remaining;
  RepaintLoadoutMfd();
  PlayEventCueGated(kSfxCueDecoy);
  return SpawnDecoy(pool, chaff, PlayerEntity(),
                    g_scene.ai_missile_pool.active.entity_list, spared_class);
}

// asm: KeyReleaseChaff 3e20..3e42
// The original does not test whether an Entity was free for the chaff before it
// draws off a SAM. It need not: there are nine, and one life has nine chaff. In
// head to head a new life can begin while the last one's still falls, but there
// are no SAMs.
void CombatReleaseChaff(void) {
  uint8_t spawned = ReleaseDecoy(&g_combat.chaff_remaining, &g_scene.chaff_pool,
                                 1, kEntityClassAsraam);

  // Chaff also draws off one SAM. The class spared is that of the infrared
  // missiles, so of the fighters' missiles chaff draws off a radar-guided one.
  if (spawned != 0) {
    RelinkIncomingMissiles(
        g_scene.sam_missile_pool.active.entity_list, PlayerEntity(),
        g_scene.chaff_pool.active.entity_list, kEntityClassAsraam);
  }
}

// asm: KeyReleaseFlare 3e42..3e59
// A flare spares the class of the radar-guided missiles, and so draws off an
// infrared one.
void CombatReleaseFlare(void) {
  (void)ReleaseDecoy(&g_combat.flare_remaining, &g_scene.flare_pool, 0,
                     kEntityClassAmraam);
}

// Whether the weapons system is out, for good or until the next
// self-diagnostics.
static inline uint8_t WeaponsDamaged(void) {
  uint16_t folded = (uint8_t)g_flight.damaged_systems_flags |
                    (g_flight.damaged_systems_flags >> 8);

  return (folded & kDamagedSysWeapons) != 0;
}

// asm: SelectWeaponIfWorking 9ea8..9ec2
void CombatSelectWeapon(uint16_t weapon_slot) {
  // An empty slot cannot be selected.
  if (g_combat.loadout.weapon_counts[weapon_slot] == 0) {
    return;
  }
  // The lock is dropped even if the weapons system is damaged and the
  // selection fails.
  g_combat.active_target = 0;
  if (WeaponsDamaged()) {
    return;
  }
  g_combat.selected_weapon = weapon_slot;
  RepaintLoadoutMfd();
  PlaySelectCue();
}

// asm: KeyCycleWeapon 9e8e..9ec2
void CombatCycleWeapon(void) {
  uint8_t old = g_combat.selected_weapon;
  uint8_t next = old;

  for (;;) {
    next = next == kCombatWeaponCount - 1 ? 0 : next + 1;
    if (next == old) {
      break;
    }
    if (g_combat.loadout.weapon_counts[next] != 0) {
      break;
    }
  }
  g_combat.active_target = 0;
  if (WeaponsDamaged()) {
    return;
  }
  // With nothing else to select, the selection stands and there is no sound.
  if (next != old) {
    g_combat.selected_weapon = next;
    RepaintLoadoutMfd();
    PlaySelectCue();
  }
}

// Gives a launched missile its model, with that model's strength and class,
// and the lifetime and speed of its slot. It flies straight for `arm_delay`
// ticks, then steers with `turn_limit`. The caller has set its three angles.
// (@@ApplyTypeTables, 3a9e.)
static void ApplyMissileTypeTables(EntityPtr missile,
                                   const SceneModelRef *model, uint16_t slot,
                                   uint8_t turn_limit, uint16_t arm_delay) {
  ConstModelDescriptorPtr descriptor = ModelDescriptorAt(model->blob.offset);
  int16_t speed = kMissileSpeed[slot];

  MissileNav(missile)->steer_tick = g_game_tick + arm_delay;
  missile->expiry_tick = g_game_tick + kMissileLifetime[slot];
  // A missile fired backwards. It is turned to face the other way, and then
  // flies along its nose like any other.
  if (speed < 0) {
    speed = NegI16(speed);
    missile->heading_idx ^= kAngleHalfTurn;
    missile->pitch_idx ^= kAngleEvenMask;
  }
  SteerView(missile)->turn_limit = turn_limit;
  missile->speed = speed;
  SteerView(missile)->heading_idx_x32 = missile->heading_idx << 5;
  SteerView(missile)->pitch_idx_frac = 0;
  SteerView(missile)->roll_idx_frac = 0;
  missile->model_desc = model->blob.offset;
  missile->hit_points = descriptor->strength;
  missile->obj_class = descriptor->obj_class;
  BuildEntityMatrixFromAngles(missile);
}

// asm: IsAmmoLimited 3a64..3af8 -> none: this is the 3a64..3a78
//   test, which returns; the 3af5 jmp ends InitMissileAtPlayer's path.
// Zulu Alert and head to head have no limit.
uint8_t IsAmmoLimited(uint8_t mission_id, uint8_t pilot_rank) {
  if (mission_id >= kMissionZuluAlert || g_cheat_mode_flag != 0) {
    return 0;
  }
  return pilot_rank != 0;
}

// asm: InitCannonAndExplosionPools 38ae..3a64
void CombatFireSelectedWeapon(void) {
  uint16_t slot = g_combat.selected_weapon;

  if (g_combat.loadout.weapon_counts[slot] == 0) {
    return;
  }
  if (slot == kWeaponSlotCannon) {
    uint16_t index = 0;
    EntityPtr round;
    int16_t cos_pitch;

    // The first of the four rounds that is ready. If all are in flight,
    // nothing is fired.
    while (((round = CannonRound(index))->flags & kCannonRoundReady) == 0) {
      if (++index == kCombatCannonSlotCount) {
        return;
      }
    }
    round->flags ^= kCannonRoundReady;
    round->expiry_tick = g_game_tick + 110;
    // It flies along the player's nose, for 110 ticks (1.1 seconds). The
    // player's angles have to be used here, because those of the player's
    // Entity are the other way round.
    cos_pitch = TrigCos(g_player.pitch);
    round->rot.forward.y = NegI16(TrigSin(g_player.pitch));
    round->rot.forward.x =
        NegI16(Imul16Q15(TrigSin(g_player.heading), cos_pitch));
    round->rot.forward.z = Imul16Q15(TrigCos(g_player.heading), cos_pitch);
    PlayEventCueGated(kSfxCueCannon);
    if (g_combat.finite_ammo) {
      // The count is in tens, so one shot costs ten rounds.
      --g_combat.loadout.weapon_counts[kArmamentPodOrCannonSlot];
      RepaintLoadoutMfd();
    }
    round->pos = g_player.position;
    return;
  }
  if ((g_flight.damaged_systems_flags & kDamagedSysWeapons) != 0) {
    // With the weapons system out for good only the cannon fires. It is
    // selected instead and the lock is dropped, if it has rounds left.
    if (g_combat.loadout.weapon_counts[kArmamentPodOrCannonSlot] != 0) {
      g_combat.selected_weapon = kWeaponSlotCannon;
      RepaintLoadoutMfd();
      PlaySelectCue();
      g_combat.active_target = 0;
    }
    return;
  }
  {
    EntityPtr missile = ActivatePoolEntity(&g_scene.player_missile_pool);
    ConstEntityPtr player = PlayerEntity();
    const SceneModelRef *model;

    if (missile == 0) {
      return;
    }
    // For the head-to-head link: the missile is new, and its first packet has
    // to say so (HeadToHeadWireView.packet_flags, which is the low byte of
    // update_fn).
    ((EntityBytePtr)missile)[0x49] = 0xff;
    PlayEventCueGated(kSfxCueLaunch);
    model = SceneWeaponModel(slot);
    if (model->blob.offset == 0) {
      (void)RetirePoolEntity(&g_scene.player_missile_pool, missile);
      return;
    }
    MissileNav(missile)->target_node = EntityLinkOf(g_combat.active_target);
    if (g_combat.active_target != 0) {
      EntityPtr target = g_combat.active_target;

      // An enemy fighter learns at once that a missile is after it, and may
      // drop decoys (MaybeDropDecoy).
      if (target->obj_class == kEntityClassMig29 ||
          target->obj_class == kEntityClassSu27) {
        FighterView(target)->ai_flags |= kAiFlagMissileInbound;
      }
    }
    missile->pos = g_player.position;
    // Slots 0..5 leave from a wing, 42 units (168 feet) from the middle, on
    // the other side each time. The others leave from the middle: they are
    // moved by the aircraft's `up` taken as a fraction, less than one unit.
    if (slot < 6) {
      g_combat.launch_lateral_offset = NegI16(g_combat.launch_lateral_offset);
      missile->pos.x.bits +=
          Imul16(player->rot.right.x, g_combat.launch_lateral_offset);
      missile->pos.y.bits +=
          Imul16(player->rot.right.y, g_combat.launch_lateral_offset);
      missile->pos.z.bits +=
          Imul16(player->rot.right.z, g_combat.launch_lateral_offset);
    } else {
      missile->pos.x.bits += (uint16_t)player->rot.up.x;
      missile->pos.y.bits += (uint16_t)player->rot.up.y;
      missile->pos.z.bits += (uint16_t)player->rot.up.z;
    }
    // It points as the player does, whose angles are the other way round. It
    // can bank up to 90 degrees and steers after 5 ticks.
    missile->pitch_idx = g_player.pitch ^ kAngleEvenMask;
    missile->heading_idx = g_player.heading ^ kAngleEvenMask;
    missile->roll_idx = g_player.roll;
    ApplyMissileTypeTables(missile, model, slot, 0xff, 5);
    missile->old_pos.x = missile->pos.x.i;
    missile->old_pos.y = missile->pos.y.i;
    missile->old_pos.z = missile->pos.z.i;
    if (g_combat.finite_ammo) {
      (void)RemoveWeaponFromLoadout(&g_combat.loadout, slot);
      RepaintLoadoutMfd();
    }
    return;
  }
}

// asm: TickMissiles 3be4..3de3
// Steers one missile for a frame and moves it. It is the same for the
// player's missiles, the fighters' and SAMs.
//
// A missile aims about 128 units (512 feet) ahead of an aircraft and straight
// at anything else. A target more than 90 degrees to the side is lost for
// good, and the missile flies straight on for the rest of its life. (@@Guide,
// 3c4a.)
static void GuideMissile(EntityPtr missile, uint16_t heading_shift) {
  EntityPtr target = EntityAt(MissileNav(missile)->target_node);
  WorldCoordinate target_x;
  WorldCoordinate target_y;
  WorldCoordinate target_z;
  Angle target_pitch;
  Angle target_heading;
  uint16_t pitch_error;
  uint16_t heading_error;

  if (target != 0 && SubI16(MissileNav(missile)->steer_tick, g_game_tick) < 0) {
    target_x = target->pos.x.i;
    target_y = target->pos.y.i;
    target_z = target->pos.z.i;
    if (target == PlayerEntity() ||
        (uint16_t)(target->obj_class - kEntityClassMig29) <= 1) {
      target_x =
          AddI16(target_x, (int8_t)((uint16_t)target->rot.forward.x >> 8));
      target_z =
          AddI16(target_z, (int8_t)((uint16_t)target->rot.forward.z >> 8));
      target_y =
          AddI16(target_y, (int8_t)((uint16_t)target->rot.forward.y >> 8));
    }
    ComputeEntityDirectionAnglesToPoint(missile, target_x, target_y, target_z,
                                        &target_pitch, &target_heading);
    pitch_error = target_pitch - missile->pitch_idx;
    heading_error = target_heading - missile->heading_idx;
    // Is the target within a quarter turn of the missile's heading? Taking a
    // quarter turn (0x200) off the error puts the errors from -0x200 up to
    // +0x1ff in the half of the circle where bit 10 is set. Bits above 10 are
    // whole turns and are not looked at.
    if ((((uint16_t)(heading_error - kAngleQuarterTurn) >> 8) & 4) != 0) {
      (void)SteerAndRotateEntity(missile, pitch_error, heading_error,
                                 (uint8_t)heading_shift);
    } else {
      MissileNav(missile)->target_node = 0;
    }
  }

  MoveEntityForFrame(missile);
}

// asm: TickMissiles 3be4..3de3
// Moves the missiles of `pool`. One whose time is up disappears without a
// sound. One that has gone into the ground is set on it and bursts as its
// class does, and disappears on the next frame, for being at height 0.
// (@@TickMissileList, 3c0a.)
static void TickMissileChain(SceneEntityPool *pool, uint16_t heading_shift) {
  EntityPtr node = pool->active.entity_list;

  pool->active.spatial_root = 0;
  while (node != 0) {
    if (SubI16(node->expiry_tick, g_game_tick) < 0 || node->pos.y.i == 0) {
      node = RetirePoolEntity(pool, node);
      continue;
    }
    if (node->pos.y.i < 0) {
      GuideMissile(node, heading_shift);
    } else {
      node->pos.y.i = 0;
      DispatchImpactByClass(node, node->obj_class);
    }
    node = EntityAt(node->next);
  }
  InsertChainIntoSpatialTree(&pool->active.spatial_root,
                             pool->active.entity_list);
}

// asm: TickDecoys 3eb0..3ef1
// Moves the decoys of `pool`: they sink by a unit (4 feet) a tick, until
// their time is up or they reach the ground. (@@TickDecoyList, 3ebf.)
static void TickDecoyList(SceneEntityPool *pool) {
  EntityPtr node = pool->active.entity_list;

  pool->active.spatial_root = 0;
  while (node != 0) {
    if (SubI16(node->expiry_tick, g_game_tick) < 0) {
      node = RetirePoolEntity(pool, node);
      continue;
    }
    node->pos.y.i = AddI16(node->pos.y.i, (int8_t)(g_frame_delta >> 8));
    if (node->pos.y.i >= 0) {
      node = RetirePoolEntity(pool, node);
      continue;
    }
    node = EntityAt(node->next);
  }
  InsertChainIntoSpatialTree(&pool->active.spatial_root,
                             pool->active.entity_list);
}

// asm: TickMissiles 3be4..3de3
// Moves all missiles. With the player's ECM on, those of the enemy turn half
// as fast.
static inline void TickMissiles(void) {
  uint8_t heading_shift = 4;

  // Missiles never change speed or turn limit at random. The steering still
  // draws a random number for it.
  SetSteeringJitter(0, g_game_tick_periods_elapsed, 0);
  TickMissileChain(&g_scene.player_missile_pool, heading_shift);
  if ((g_flight.panel_lamp_flags & kPanelLampEcm) != 0) {
    --heading_shift;
  }
  TickMissileChain(&g_scene.ai_missile_pool, heading_shift);
  TickMissileChain(&g_scene.sam_missile_pool, heading_shift);
}

// asm: TickCannonRounds 3af8..3b41
// asm: TickDecoys 3eb0..3ef1
// asm: AddExplosionsToView 42db..431a
void CombatIntegrate(void) {
  uint16_t index;

  // Explosions whose time is up go out.
  for (index = 0; index < kCombatExplosionCount; ++index) {
    if (g_combat.explosions[index].active &&
        SubI16(g_combat.explosions[index].expiry_tick, g_game_tick) < 0) {
      g_combat.explosions[index].active = 0;
    }
  }
  while (g_combat.explosion_read_cursor != g_combat.explosion_write_cursor &&
         !g_combat.explosions[g_combat.explosion_read_cursor].active) {
    g_combat.explosion_read_cursor =
        (g_combat.explosion_read_cursor + 1) % kCombatExplosionCount;
  }
  // The cannon rounds. One whose time is up is ready to fire again at once. It
  // still moves this frame and can burst on the ground, but it can no longer
  // hit an object, because ScanCannonRoundsForHits passes it over.
  g_scene.cannon_spatial_root = 0;
  for (index = 0; index < kCombatCannonSlotCount; ++index) {
    EntityPtr round = CannonRound(index);
    uint16_t velocity;

    if ((round->flags & kCannonRoundReady) != 0) {
      continue;
    }
    if (SubI16(round->expiry_tick, g_game_tick) < 0) {
      round->flags |= kCannonRoundReady;
    }
    // 48 units (192 feet) a tick.
    velocity = g_frame_delta >> 1;
    velocity -= (velocity >> 2);
    IntegrateEntityPosition(round, velocity);
    if (round->pos.y.i >= 0) {
      round->flags |= kCannonRoundReady;
      SpawnCannonImpactExplosion(round);
      continue;
    }
    InsertEntityIntoSpatialTree(&g_scene.cannon_spatial_root, round);
  }
  TickMissiles();
  TickDecoyList(&g_scene.chaff_pool);
  TickDecoyList(&g_scene.flare_pool);
  TickDecoyList(&g_scene.ai_decoy_pool);
}

// asm: ScanPlayerMissilesForHits 3de3..3e20
// Finds what the player's cannon rounds, and then the missiles, have hit.
void CombatResolveHits(void) {
  EntityPtr missile;

  ScanCannonRoundsForHits();
  // The player's missiles. Targets count a thirty-second smaller than their
  // boxes.
  missile = g_scene.player_missile_pool.active.entity_list;
  while (missile != 0) {
    EntityPtr next = EntityAt(missile->next);
    EntityPtr hit;

    PrepareSweptHitScan(&missile->pos, &missile->old_pos,
                        ModelDescriptorAt(missile->model_desc),
                        missile->obj_class, 5);
    g_combat.hit_class_scores = 0;
    hit = ScanRootsForSweptHit();
    if (hit != 0) {
      // In head to head the missile is kept until the opponent has been told
      // of the hit.
      DispatchImpactByClass(missile, missile->obj_class);
      if (IS_HEAD_TO_HEAD(g_current_mission_id)) {
        ReportMissileHitToPeer(missile, hit, g_swept_hit.damage_strength);
        (void)MoveEntityToList(&g_scene.player_missile_pool.active.entity_list,
                               &g_scene.hit_report_list, missile);
      } else {
        (void)RetirePoolEntity(&g_scene.player_missile_pool, missile);
      }
    }
    missile = next;
  }
}

void CombatUpdate(void) {
  g_game_tick_periods_elapsed = 0;
  CombatIntegrate();
  g_current_mission_id = kMissionZuluAlert;
  CombatResolveHits();
}

// asm: FailRandomMfd 42bd..42db
void FailRandomMfd(void) {
  uint8_t roll = Random();

  uint8_t index = kMfdLeft;

  // 96 of 256 is three times in eight, 32 for each display.
  if (roll >= 96) {
    return;
  }
  if (roll < 32) {
    index = kMfdRight;
  } else if (roll < 64) {
    index = kMfdCenter;
  }
  // Mode 0 is the static of a failed display. The question EJECT stays up.
  g_mfd_panels[index].mode &= kMfdModeEjectPrompt;
}

// asm: SpawnExplosionAtEntity 40a6..412c
// An explosion at a whole-unit position. (SpawnExplosionAtPoint, 40af.)
static void SpawnExplosionAtPoint(int16_t x, int16_t y, int16_t z,
                                  uint8_t flags) {
  FpVec3 position;

  position.x.i = x;
  position.x.f = 0;
  position.y.i = y;
  position.y.f = 0;
  position.z.i = z;
  position.z.f = 0;
  CombatSpawnExplosion(&position, flags);
}

// asm: UpdateDamageEffects 4209..42bd
void CombatUpdatePlayerDamage(void) {
  uint8_t damage;
  uint8_t lamps;
  uint16_t random;
  uint16_t interval;

  damage = g_flight.damaged_systems_flags;
  if (damage == 0) {
    // The clocks start with the first damage: a burst is due at once, and
    // total failure after 1536 ticks (15 seconds).
    g_combat.next_hud_glitch_tick = g_game_tick;
    g_combat.total_failure_deadline_tick = g_game_tick + 1536;
    return;
  }
  // Only critical damage and fire do anything here. `damage` keeps what it
  // was on entry, so a total failure below does not shorten this frame's
  // interval.
  damage &= kDamagedSysFuelBleedMask;
  if (damage == 0) {
    return;
  }
  lamps = g_flight.panel_lamp_flags;
  // Critical damage that has lasted long enough takes everything with it. As
  // the deadline stays in the past, this happens again in every frame, and
  // sooner or later all three MFDs go blank.
  if ((damage & kDamagedSysCritical) != 0 &&
      SubI16(g_game_tick, g_combat.total_failure_deadline_tick) >= 0) {
    g_flight.damaged_systems_flags =
        ((g_flight.damaged_systems_flags & 0xff00) | 0x00ff);
    lamps |= kPanelLampFire;
    FailRandomMfd();
  }
  // Nothing more until the next burst is due. The FIRE lamps just lit are not
  // stored until then either.
  if (SubI16(g_game_tick, g_combat.next_hud_glitch_tick) < 0) {
    return;
  }
  // A burst at the aircraft. While neither FIRE lamp is lit it may light one
  // or both. The next one follows in 10 to 66 ticks if the aircraft is both
  // critical and on fire, and in twice that otherwise.
  random = Random();
  if (lamps < 0x40) {
    lamps |= (uint8_t)(HiU8(random) & kPanelLampFire);
  }
  interval = (random & 0x0038) + 10;
  if (damage != kDamagedSysFuelBleedMask) {
    interval <<= 1;
  }
  g_combat.next_hud_glitch_tick = g_game_tick + interval;
  SpawnExplosionAtPoint(g_player.position.x.i, g_player.position.y.i,
                        g_player.position.z.i, 0);
  g_flight.panel_lamp_flags = lamps;
}

// Lights the lamps that warn of a missile launch and of an enemy's lock. The
// first stays lit for 80 ticks after a launch, and the second for 50 (half a
// second) after a fighter last had the player nearly ahead of it. While a lamp
// is out its time is kept at now, so that it never looks like the future.
void CombatUpdateThreatLamps(void) {
  // Both are switched on, and then off again if their time is up.
  g_flight.panel_lamp_flags |= kPanelLampMissileLaunch | kPanelLampEnemyLock;
  if (g_combat.missile_launch_alert != 0) {
    if (IS_HEAD_TO_HEAD(g_current_mission_id)) {
      // In head to head the alert is the link's to clear, and the lamp is lit
      // for as long as it stands.
      g_combat.launch_lamp_hold_until_tick = g_game_tick;
    } else {
      g_combat.missile_launch_alert = 0;
      g_combat.launch_lamp_hold_until_tick = g_game_tick + 80;
    }
  } else if (SubI16(g_game_tick, g_combat.launch_lamp_hold_until_tick) >= 0) {
    g_combat.launch_lamp_hold_until_tick = g_game_tick;
    g_flight.panel_lamp_flags ^= kPanelLampMissileLaunch;
  }
  if (g_scene.enemy_has_lock != 0) {
    g_combat.lock_lamp_hold_until_tick = g_game_tick + 50;
  } else if (SubI16(g_game_tick, g_combat.lock_lamp_hold_until_tick) >= 0) {
    g_combat.lock_lamp_hold_until_tick = g_game_tick;
    g_flight.panel_lamp_flags ^= kPanelLampEnemyLock;
  }
}

// The damage of a collision, at random: each bit of one random word that is
// set is a system that fails, in the low byte for good and in the high byte
// for a while. An aircraft with nothing broken for good is let off lightly:
// each system then fails for good one time in four, and never the radio or by
// fire (bits 0 and 7). One already damaged, or with `always_blank_mfd`, takes
// the word as it is and may lose an MFD. (@@TakeHit, f0da.)
static void MergeCollisionDamage(uint8_t always_blank_mfd) {
  uint16_t random;

  SpawnExplosionAtPlayer();
  random = Random();
  if (always_blank_mfd || (uint8_t)g_flight.damaged_systems_flags != 0) {
    FailRandomMfd();
  } else {
    uint8_t low = random;

    low &= HiU8(random);
    low &= 0x7e;
    random = (random & 0xff00) | low;
  }
  g_flight.damaged_systems_flags |= random;
}

// The player's collisions for the frame: first with an enemy's missile that
// comes close, then with anything solid. (fly.inc f09f.)
//
// deliberate doc/game/collision.md 9769: the source class comes from the
//   player's body ModelDescriptor, the way AttachModelToEntity 44f8 fills every
//   other entity. Nothing in the original ever writes Entity.obj_class for the
//   player node, so 9769 reads whatever the loader left at SS:0c30. That
//   value only matters for the extent_y == 0 special case, which also demands
//   class 0x3ef, so neither reading makes flat ground objects solid to the
//   player.
void CombatCheckPlayerCollision(void) {
  ConstModelDescriptorPtr descriptor = ModelDescriptorAt(
      g_scene.aircraft_models[g_player_aircraft_model].body.offset);
  EntityPtr hit;

  // Things count a quarter smaller than their boxes along x and z, so a near
  // miss is a miss.
  PrepareSweptHitScan(
      &g_player.position, &g_flight.old_pos, descriptor,
      ModelDescriptorHandle(descriptor) == 0 ? 0 : descriptor->obj_class, 2);
  // What the player flies into takes no damage. Only an Entity with exactly 0
  // hit points left goes on to its next wreck.
  g_swept_hit.damage_strength = 0;
  // A missile is used up, and nothing else is looked at. So a missile never
  // ends the flight by itself.
  if ((g_collision_disable_flags & kCollisionDisableMissiles) == 0 &&
      (ScanPoolForSweptHit(&g_scene.sam_missile_pool) ||
       ScanPoolForSweptHit(&g_scene.ai_missile_pool))) {
    MergeCollisionDamage(0);
    return;
  }
  if ((g_collision_disable_flags & kCollisionDisableObjects) != 0) {
    return;
  }
  hit = ScanRootsForSweptHit();
  if (hit == 0) {
    return;
  }
  // Flying into an enemy fighter can be survived, though it costs more than a
  // missile does. Anything else ends the flight.
  {
    uint8_t fighter = (uint16_t)(hit->obj_class - kEntityClassMig29) <= 1;

    if (!fighter) {
      RaiseFlightExitEvent(kFlightExitCollision);
    }
    MergeCollisionDamage(fighter);
  }
}

// asm: IsAmmoLimited 3a64..3af8
//   -> CalcRotationFromEntityAngles
// Launches a missile at the player from an Entity that the caller has placed
// and pointed. The player's ECM makes it start steering 20 ticks later and
// bank only half as far, up to 45 degrees. Returns 0, having done nothing,
// when the model is not loaded. (InitMissileAtPlayer, 3a79.)
static uint8_t InitMissileAtPlayer(EntityPtr missile,
                                   const SceneModelRef *model) {
  uint16_t arm_delay = 0;
  uint8_t turn_limit = 0xff;

  if (model->blob.offset == 0) {
    return 0;
  }
  MissileNav(missile)->target_node = kPlayerEntityBase;
  g_combat.missile_launch_alert = 1;
  if ((g_flight.panel_lamp_flags & kPanelLampEcm) != 0) {
    arm_delay = 20;
    turn_limit >>= 1;
  }
  // The last row of the tables is every enemy missile's, whatever its model.
  ApplyMissileTypeTables(missile, model, kWeaponSlotCannon, turn_limit,
                         arm_delay);
  return 1;
}

// asm: DropDecoyFromAircraft 3644..38ae
// The missile starts where the fighter is and points as it does. It has the
// AMRAAM's model (slot 1) if it is guided by radar and the ASRAAM's (slot 3)
// if by infrared. (3796.)
void LaunchAiMissile(ConstEntityPtr fighter, uint8_t radar_shot) {
  uint8_t weapon_slot = radar_shot ? 1 : 3;
  EntityPtr missile = ActivatePoolEntity(&g_scene.ai_missile_pool);

  if (missile == 0) {
    return;
  }
  missile->pos = fighter->pos;
  missile->pitch_idx = fighter->pitch_idx;
  missile->heading_idx = fighter->heading_idx;
  missile->roll_idx = fighter->roll_idx;
  if (!InitMissileAtPlayer(missile, SceneWeaponModel(weapon_slot))) {
    (void)RetirePoolEntity(&g_scene.ai_missile_pool, missile);
    return;
  }
  // For the panel message (CombatState.incoming_missile_message).
  g_combat.incoming_missile_message =
      weapon_slot == 1 ? kIncomingRadarGuided : kIncomingInfrared;
}

// asm: TryLaunchSam 3ef1..3f62 -> none: the launch ends at its jmp (3f5b);
//   3f5f..3f62 is DispatchEntityImpact's entry (AX = obj_class), which
//   callers of DispatchImpactByClass do by passing the class.
// Launches a SAM at the player from a launcher near enough, but not in the
// first 20 seconds of a flight, and not while the player is at or below 220
// feet on the altimeter. The launcher itself becomes the missile, so it is gone
// afterwards.
void TryLaunchSam(void) {
  SceneSpatialGroup *launch = &g_scene.groups[kSceneGroupSamLaunch];
  SceneEntityRecord *record;
  EntityPtr node;
  Angle pitch;
  Angle heading;

  if (SubI16(g_game_tick, g_scene.enemy_missile_fire_start_tick) < 0 ||
      (g_game_tick_periods_elapsed & 0x0080) == 0) {
    return;
  }
  // Too low to be fired at, down to the ground, where y is -20.
  if ((uint16_t)g_player.position.y.i >= (uint16_t)-75) {
    return;
  }
  // The launcher has to be within 1024 units (3/4 mile) along x and z of a
  // pilot of rank 0, and within 1024 more for every rank, so nearly 4 miles
  // for a colonel.
  g_swept_hit.pos_x = g_player.position.x.i;
  g_swept_hit.pos_z = g_player.position.z.i;
  SetSweptHitCullWindow((uint16_t)(1 + g_current_pilot_rank) << 10);
  g_swept_hit.walk_test = kWalkTestWindowOnly;
  node = WalkAaBbFirstHit(launch->spatial_root);
  if (node == 0) {
    return;
  }
  (void)UnlinkFromGroup(launch, node);
  node->next = EntityLinkOf(g_scene.sam_missile_pool.active.entity_list);
  g_scene.sam_missile_pool.active.entity_list = node;
  record = SceneRecordForEntity(node);
  if (record != 0) {
    record->group = kSceneNoGroup;
  }
  ComputeEntityDirectionAnglesToPoint(node, g_player.position.x.i,
                                      g_player.position.y.i,
                                      g_player.position.z.i, &pitch, &heading);
  node->pitch_idx = pitch;
  node->heading_idx = heading;
  node->roll_idx = 0;
  (void)InitMissileAtPlayer(node, &g_scene.base_models[7]);
  // A SAM is always announced as radar-guided.
  g_combat.incoming_missile_message = kIncomingRadarGuided;
  RebuildSpatialTree(&g_scene.sam_missile_pool.active);
  RebuildSpatialTree(launch);
}

void CombatUpdateAttackTone(void) {
  enum {
    kAttackToneOutrankedOnEngine = 6
  };
  uint8_t event_cue;
  uint8_t bearing = g_scene.min_attacker_bearing;

  // A blast, or a more important cue, goes first.
  if ((uint8_t)SfxCue(kSfxGetChannelCue, kSfxChannelEngine) >=
      kAttackToneOutrankedOnEngine) {
    return;
  }
  event_cue = SfxCue(kSfxGetChannelCue, kSfxChannelEvent);
  if (event_cue > kSfxCueAttackTone) {
    return;
  }
  // kNoAttackerBearing is 0x80, and an attacker's is below 0x7e. The smaller
  // it is, the faster the tone beeps.
  if (g_view.mode != kViewModeEjected && (int8_t)bearing >= 0) {
    if (event_cue == kSfxCueNone) {
      SfxCue(kSfxSetChannelCue | kSfxCueAttackTone, kSfxChannelEvent);
    }
    SfxCue(kSfxSetCueBeepPeriod | kSfxChannelEvent, bearing >> 1);
    return;
  }
  if (event_cue != kSfxCueNone) {
    SfxCue(kSfxSetChannelCue | kSfxCueNone, kSfxChannelEvent);
  }
}

// asm: DropDecoyFromAircraft 3644..38ae
void CombatUpdateAiFighters(int8_t speed_bank_probe) {
  SceneUpdateAiFighters(speed_bank_probe);
}

// The target search in progress: what it has found so far, the lock it is
// checking, and how far it looks, in units of Entity.view.
static EntityPtr g_target_found;
static EntityPtr g_target_current;
static int16_t g_target_search_range;

// What a target search does at each Entity. Returning nonzero stops the walk.
typedef uint8_t (*TargetVisitorFn)(EntityPtr node);

// Visits every Entity of the frame's drawing order at `node`, the farthest
// first, until a visit returns nonzero. Returns whether one did.
static uint8_t WalkTreeNodes(EntityPtr node, TargetVisitorFn visit) {
  while (node != 0) {
    if (node->first_child != 0 &&
        WalkTreeNodes(EntityAt(node->first_child), visit)) {
      return 1;
    }
    if (visit(node)) {
      return 1;
    }
    node = EntityAt(node->next_sibling);
  }
  return 0;
}

// asm: WalkPassTree 339d..33be
// Visits the Entities that the last draw found in view, the farthest first.
static inline uint8_t WalkTreeAndCallFn(TargetVisitorFn visit) {
  return WalkTreeNodes(g_scene_render.pass_head, visit);
}

// asm: WalkCulledList 338b..339d
// Visits the Entities that the last draw found not to be in view, among them
// those behind the aircraft. Only the top level of the list is walked, and a
// visit cannot stop it.
static inline void WalkCulledListAndCallFn(TargetVisitorFn visit) {
  EntityPtr node = g_scene_render.fail_head;

  while (node != 0) {
    (void)visit(node);
    node = EntityAt(node->next_sibling);
  }
}

// Stops the walk at the Entity that is the current lock.
// (FindCurrentTargetVisitor, 95cc.)
static uint8_t FindCurrentTargetVisitor(EntityPtr node) {
  return node == g_target_current;
}

// Takes `node` as the target if it is nearer than the search range and within
// `half` of the line of sight, across and up, in units of Entity.view. The
// walk goes on, so the last one taken counts. In view that is the nearest, as
// the walk comes nearer all the time. What is out of view is in no such order.
// Depth has no lower limit, so an Entity behind the aircraft passes too, if
// the walk comes to it. (@@Match, 9603.)
static uint8_t KeepIfInAimBox(EntityPtr node, uint16_t half) {
  if (node->view.z.i < g_target_search_range &&
      (uint16_t)(node->view.x.i + half) < (uint16_t)(half * 2) &&
      (uint16_t)(node->view.y.i + half) < (uint16_t)(half * 2)) {
    g_target_found = node;
  }
  return 0;
}

// The air-to-ground search: something of a class that counts as a target, and
// that can still be damaged, within 40 view units (320 feet) of the line of
// sight. (FindTargetNearAimVisitor, 95d4.)
static uint8_t FindTargetNearAimVisitor(EntityPtr node) {
  if (node->hit_points < 0) {
    return 0;
  }
  if (node->obj_class >= kGroundTargetClassCount ||
      kGroundTargetClass[node->obj_class] == 0) {
    return 0;
  }
  return KeepIfInAimBox(node, 40);
}

// The air-to-air search: an enemy fighter or a cruise missile within 120 view
// units (960 feet) of the line of sight. The test of kCannonRoundReady turns
// nothing away, since only a cannon round has that bit.
// (FindAirTargetVisitor, 9619.)
static uint8_t FindAirTargetVisitor(EntityPtr node) {
  uint16_t offset;

  if ((node->flags & kCannonRoundReady) != 0) {
    return 0;
  }
  // The two fighters, or the cruise missile.
  offset = node->obj_class - kEntityClassMig29;
  if (offset > 1 && offset != kEntityClassCruiseMissile - kEntityClassMig29) {
    return 0;
  }
  return KeepIfInAimBox(node, 120);
}

// Looks for a target that suits the selected weapon among what the last draw
// found in view, out to one and a half times the weapon's range. Returns it,
// or 0. (@@FindNewTarget, 964e.)
static EntityPtr ScanForNewTarget(void) {
  uint8_t target_class = kWeaponTargetKind[g_combat.selected_weapon];
  uint16_t max_range = kWeaponMaxRange[g_combat.selected_weapon];

  g_target_found = 0;
  g_target_search_range = max_range + (max_range >> 1);
  if (target_class == kTargetKindNone) {
    // The CSW never locks.
    return 0;
  }
  if (target_class == kTargetKindAir) {
    // The Backwinder fires backwards, so it first looks among what is not in
    // view. A target there counts unless there is one in view as well. But a
    // lock is only kept on something in view, so CombatAcquireTarget drops it
    // on the next frame and finds it again on the one after, and lock and cue
    // flicker.
    if (g_combat.selected_weapon == kWeaponSlotBackwinder) {
      WalkCulledListAndCallFn(FindAirTargetVisitor);
    }
    (void)WalkTreeAndCallFn(FindAirTargetVisitor);
  } else {
    (void)WalkTreeAndCallFn(FindTargetNearAimVisitor);
  }
  return g_target_found;
}

// Makes `found` the lock, with the lock cue if there was none before.
static void StoreScannedLock(EntityPtr found) {
  if (found != 0 && g_combat.active_target == 0) {
    PlayEventCueGated(kSfxCueTargetLock);
  }
  g_combat.active_target = found;
}

// asm: TickTargetAcquisition 9593..9672
// This and the search go by whichever draw ran last. Called after the frame's
// main draw, that is the main view. CombatChangeTargetLock runs on the key,
// before the frame is drawn, and so sees the last draw of the frame before,
// which is the missile camera's when that was on.
void CombatAcquireTarget(void) {
  if (g_view.mode == kViewModeEjected ||
      g_combat.selected_weapon == kWeaponSlotCannon) {
    g_combat.active_target = 0;
    return;
  }
  // A lock is kept for as long as it is in view.
  if (g_combat.active_target != 0) {
    g_target_current = g_combat.active_target;
    if (WalkTreeAndCallFn(FindCurrentTargetVisitor)) {
      return;
    }
    // It has left the view. The search for another starts on the next frame.
    g_combat.active_target = 0;
    return;
  }
  StoreScannedLock(ScanForNewTarget());
}

// asm: KeyChangeTargetLock 964b..9672
// The T key goes straight to the search. With the cannon, whose kind is
// neither air nor none, that is the one for ground targets. The lock it makes
// is dropped again by the next CombatAcquireTarget.
void CombatChangeTargetLock(void) {
  PlayKeyClick();
  // With the CSW the lock is left as it is.
  if (kWeaponTargetKind[g_combat.selected_weapon] == kTargetKindNone) {
    return;
  }
  StoreScannedLock(ScanForNewTarget());
}

// asm: ApplyThrottleDelta 9ebb..9ec2
void CombatClearTargetLock(void) {
  g_combat.active_target = 0;
}

ConstEntityPtr CombatActiveTarget(void) {
  return g_combat.active_target;
}

uint16_t CombatWeaponMaxRange(void) {
  return kWeaponMaxRange[g_combat.selected_weapon];
}

uint8_t CombatWeaponTargetKind(void) {
  return kWeaponTargetKind[g_combat.selected_weapon];
}

// The y at which a model that takes another's place is put. It is -extent_y,
// where the box of the model just touches the ground. A model with more than
// 30 points, none of them below its origin, stands on its origin and is put
// at 0 instead. The points are those of its most detailed mesh. (9874.)
static int16_t DamageStageHeight(const SceneModelRef *model,
                                 ConstModelDescriptorPtr descriptor) {
  const GeometryView *geometry = &g_scene.geometry;
  uint16_t cursor;
  uint16_t remaining;
  int16_t height = NegI16(descriptor->extent_y);

  if (height == 0) {
    return height;
  }
  cursor = model->blob.offset + 0x12 + descriptor->lod[3].data_offset;
  remaining = geometry->bytes[cursor++];
  if (remaining < 30) {
    return height;
  }
  cursor += 2;
  while (remaining != 0) {
    int16_t marker = LoadLe16(geometry->bytes + cursor);

    // A point with a positive y is below the origin, and one is enough.
    if ((int16_t)(marker - 1) >= 0) {
      return height;
    }
    cursor += 6;
    --remaining;
  }
  return 0;
}

// Moves a damaged Entity to the wrecks. For head to head it also notes
// whether its class is one that counts, unless it was a wreck already.
// (@@MoveToWreckGroup, 98a9.)
static void MoveToWreckGroup(EntityPtr entity,
                             SceneSpatialGroup *source_group) {
  if (source_group != &g_scene.groups[kSceneGroupWreck]) {
    g_combat.hit_class_scores = entity->obj_class < kGroundTargetClassCount
                                    ? kGroundTargetClass[entity->obj_class]
                                    : 0;
  }
  TransferToWreckGroup(entity, source_group);
}

// What was destroyed or became a wreck is no longer the lock.
static void ClearActiveTarget(EntityPtr entity) {
  if (g_combat.active_target == entity) {
    g_combat.active_target = 0;
  }
}

// asm: ApplyDamageStageAndRebuild 9811..993e
// Takes `damage` off the Entity's hit points. When they run out:
//   - it becomes the wreck that its model names, or
//   - an enemy fighter starts to fall, or
//   - it is gone, if its model names no wreck or that one is not loaded.
// The hit model's damage_score is counted with `accumulate_score`. An Entity
// that is waiting for area damage, or that is a wreck with negative hit
// points, takes nothing.
//
// A wreck starts with its own strength less the damage left over. If that is
// below 0, the loop adds the strength again, and counts the score again, as
// often as it takes to reach 0. So a heavy hit can score more than once, but
// it never goes on to the wreck of the wreck, because the loop looks at the
// model that was hit every time.
//
// A bug of the original: with exactly nothing left over the same test fails
// until the sum wraps at 16 bits. A wreck with 10 hit points then scores 6554
// times. (ApplyDamageStageCore, 9824.)
static void ApplyDamageStageCore(EntityPtr target,
                                 SceneSpatialGroup *source_group,
                                 int16_t damage, uint8_t accumulate_score) {
  SceneEntityRecord *record;
  ConstModelDescriptorPtr first;
  EntityPtr entity = target;

  record = SceneRecordForEntity(entity);
  if (record == 0 || record->group == kSceneNoGroup ||
      (entity->flags & kEntityFlagDamageQueued) != 0 ||
      entity->hit_points < 0) {
    return;
  }
  entity->hit_points = SubI16(entity->hit_points, damage);
  if (entity->hit_points > 0) {
    return;
  }
  // The model that was hit. The loop below goes on using it even after the
  // Entity has another.
  first = ModelDescriptorAt(entity->model_desc);
  if (ModelDescriptorHandle(first) == 0) {
    TransferToDestroyed(entity, source_group);
    ClearActiveTarget(entity);
    return;
  }
  for (;;) {
    ConstModelDescriptorPtr descriptor;
    const SceneModelRef *next;
    uint16_t encoded_stage;
    uint16_t model_id;
    uint8_t preserve_height;
    uint16_t leftover;
    uint16_t replacement;
    uint16_t summed;

    if (accumulate_score) {
      g_combat.score_delta += first->damage_score;
    }
    // The number of the wreck, coded as ModelDescriptor.damage_stage says.
    encoded_stage = first->damage_stage;
    model_id = (~encoded_stage) & 0x1fff;
    preserve_height = ((~encoded_stage) & 0x4000) != 0;
    if ((encoded_stage & 0x8000) == 0 || model_id >= kSceneMaximumBlobTypes) {
      // A fighter falls, and stays in view and locked until it hits the
      // ground.
      if (entity->obj_class == kEntityClassMig29 ||
          entity->obj_class == kEntityClassSu27) {
        record->crashing = 1;
        entity->update_fn = kAiFighterShotDown;
        return;
      }
      TransferToDestroyed(entity, source_group);
      ClearActiveTarget(entity);
      return;
    }
    next = &g_scene.model_by_id[model_id];
    descriptor = ModelDescriptorAt(next->blob.offset);
    if (ModelDescriptorHandle(descriptor) == 0 ||
        next->blob.length < kModelDescriptorSize) {
      TransferToDestroyed(entity, source_group);
      ClearActiveTarget(entity);
      return;
    }
    leftover = entity->hit_points;
    entity->model_desc = next->blob.offset;
    if (!preserve_height) {
      entity->pos.y.i = DamageStageHeight(next, descriptor);
    }
    replacement = descriptor->strength;
    entity->hit_points = replacement;
    if ((int16_t)replacement < 0) {
      MoveToWreckGroup(entity, source_group);
      ClearActiveTarget(entity);
      return;
    }
    summed = replacement + leftover;
    entity->hit_points = summed;
    // Without a carry the wreck is still below 0, or nothing was left over.
    if (summed >= replacement) {
      continue;
    }
    MoveToWreckGroup(entity, source_group);
    ClearActiveTarget(entity);
    return;
  }
}

// asm: ApplyDamageStageAndRebuild 9811..993e
void SceneApplyDamage(EntityPtr target, SceneSpatialGroup *source_group,
                      int16_t damage) {
  ApplyDamageStageCore(target, source_group, damage, 1);
}

// asm: ApplyDamageStageNoAccum 980c..9811
// The same without the score, for what the other side's shells blow up. The
// player gets nothing for those.
// port-only: TransferToDestroyed and TransferToWreckGroup rebuild the source
//   group's tree, as 9817..9821 does for the scoring entry. This entry has
//   no such rebuild; its one caller's group is rebuilt at 482f after the
//   walk, so the tree ends the same.
static void ApplyDamageStageNoAccum(EntityPtr target,
                                    SceneSpatialGroup *source_group,
                                    int16_t damage) {
  ApplyDamageStageCore(target, source_group, damage, 0);
}

// asm: SpawnExplosionAtEntity 40a6..412c
void SpawnExplosionAtEntity(EntityPtr node) {
  SpawnExplosionAtPoint(node->pos.x.i, node->pos.y.i, node->pos.z.i, 0);
}

// asm: PlayBlastSfxAndSpawnExplosion 40a3..40a6 -> SpawnExplosionAtEntity
void PlayBlastSfxAndSpawnExplosion(EntityPtr node) {
  PlayBlastSfx(&node->pos);
  SpawnExplosionAtEntity(node);
}

// Where the explosions of the MRASM, seven in a line, and of the ASALM, eight
// in a ring of 200 units (800 feet), go: the distance from the weapon in x
// and z. (ExplosionStickOffsets, 4053, and ExplosionRingOffsets, 406f.)
typedef struct SpawnOffset {
  int16_t dpos_x;
  int16_t dpos_z;
} SpawnOffset;

// asm: DispatchImpactByClass 3f62..401c
static const SpawnOffset kExplosionStickOffsets[7] = {
    {0, -600}, {0, -450}, {0, -250}, {0, 0}, {0, 250}, {0, 450}, {0, 600}};
// asm: DispatchImpactByClass 3f62..401c
static const SpawnOffset kExplosionRingOffsets[8] = {
    {200, 0},   {141, 141},   {0, 200},  {-141, 141},
    {-200, 0}, {-141, -141}, {0, -200}, {141, -141}};

// asm: DispatchImpactByClass 3f62..401c
void DispatchImpactByClass(EntityPtr weapon, uint16_t object_class) {
  // What a CSW damages: tanks, road traffic and trains.
  static const uint8_t kAreaWarheadGroups[3] = {
      kSceneGroupEnemyArmor, kSceneGroupRouteTraffic, kSceneGroupTrain};
  const SpawnOffset *offset = kExplosionRingOffsets;
  uint8_t count = 8;
  uint16_t index;

  if (object_class == kEntityClassCsw) {
    g_swept_hit.area_warhead_no_hit = 1;
    // It reaches 1000 units (4000 feet) to each side.
    g_swept_hit.pos_x = weapon->pos.x.i;
    g_swept_hit.pos_z = weapon->pos.z.i;
    SetSweptHitCullWindow(1000);
    g_swept_hit.walk_test = kWalkTestQueueAreaDamage;
    for (index = 0; index < sizeof(kAreaWarheadGroups); ++index) {
      g_swept_hit.queue_group = &g_scene.groups[kAreaWarheadGroups[index]];
      (void)WalkAaBbFirstHit(g_swept_hit.queue_group->spatial_root);
    }
    if (g_swept_hit.area_warhead_no_hit == 0) {
      return;
    }
    // It caught nothing, so it bursts like the northern half of the ASALM.
    count = 5;
  } else if (object_class == kEntityClassMrasm) {
    offset = kExplosionStickOffsets;
    count = 7;
  } else if (object_class != kEntityClassAsalm) {
    // Any other weapon but the ASALM.
    PlayBlastSfxAndSpawnExplosion(weapon);
    return;
  }
  // One blast is heard for all of them. Only seven explosions can be shown at
  // once, so the first of the ASALM's eight is gone before it is seen.
  do {
    SpawnExplosionAtPoint(AddI16(weapon->pos.x.i, offset->dpos_x),
                          weapon->pos.y.i,
                          AddI16(weapon->pos.z.i, offset->dpos_z), 0);
    ++offset;
  } while (--count != 0);
  PlayBlastSfx(&weapon->pos);
}

// asm: DispatchImpactByClass 3f62..401c
// Queues 210 points of damage for `node`, unless it is queued already.
// (QueueAreaDamage, 3fcc.)
static inline void QueueAreaDamage(EntityPtr node) {
  AreaDamageEntryPtr entry = g_combat.area_damage_write;

  if ((node->flags & kEntityFlagDamageQueued) != 0) {
    return;
  }
  g_swept_hit.area_warhead_no_hit = 0;
  node->flags |= kEntityFlagDamageQueued;
  entry->damage_strength = 210;
  entry->node = EntityLinkOf(node);
  entry->spatial_group = (uint16_t)(g_swept_hit.queue_group - g_scene.groups);
  if (++entry >= AreaDamageRingEnd()) {
    entry = AreaDamageRingStart();
  }
  g_combat.area_damage_write = entry;
  if (g_combat.area_damage_read != entry) {
    return;
  }
  // The queue is full, so the oldest entry is dropped. A bug of the original:
  // it means to take the queued mark off the Entity that was dropped, but
  // clears that bit in the byte 0x32 past the write cursor instead. That byte
  // is part of a later entry or, near the end of the ring, of the first
  // Entity of the arena. The Entity that was dropped keeps its mark, and
  // nothing can damage it for the rest of the flight. (4007.)
  ((EntityBytePtr)entry)[0x32] &= 0xbf;
  if (++entry >= AreaDamageRingEnd()) {
    entry = AreaDamageRingStart();
  }
  g_combat.area_damage_read = entry;
}

// asm: ApplyQueuedAreaDamage 401c..40a3
void ApplyQueuedAreaDamage(void) {
  AreaDamageEntryPtr entry = g_combat.area_damage_read;
  EntityPtr node;

  // One every 16 ticks, which is six a second.
  if ((g_game_tick_periods_elapsed & 0x0010) == 0 ||
      entry == g_combat.area_damage_write) {
    return;
  }
  node = EntityAt(entry->node);
  // The mark has to come off first, because a marked Entity takes no damage.
  node->flags &= (uint8_t)~kEntityFlagDamageQueued;
  PlayBlastSfxAndSpawnExplosion(node);
  SceneApplyDamage(node, &g_scene.groups[entry->spatial_group],
                   entry->damage_strength);
  if (++entry >= AreaDamageRingEnd()) {
    entry = AreaDamageRingStart();
  }
  g_combat.area_damage_read = entry;
}

// The steps of an animation script: an opcode, then its operands, with words
// low byte first. "Home" is where the Entity stood when it got its script.
// (AnimOpcodeJumpTable, 46a5.)
enum {
  kAnimOpReturnHome = 0x00,  // move home and start the script again
  // byte: the speed of moves, in eighths of a unit a tick, so 8 is 400 feet a
  // second. Negative moves in reverse.
  kAnimOpSpeed = 0x02,
  kAnimOpMoveRel = 0x04,     // words x, z: move to home plus these
  kAnimOpMoveRelAlt = 0x06,  // words x, z, y: the same, to the height y
  kAnimOpMoveAbs = 0x08,     // words x, z: move to this point
  // bytes speed, n: go straight on at that speed for 4 * n ticks, or stand
  // still if it is kAnimStandStill.
  kAnimOpTimed = 0x0a,
  kAnimOpRotate = 0x0c,          // word: add to the heading
  kAnimOpSetLoop = 0x0e,         // byte: how often to go through the loop
  kAnimOpLoop = 0x10,            // the loop's end
  kAnimOpResetPos = 0x12,        // all that run this script back to their homes
  kAnimOpUnderEnemyFire = 0x14,  // a shell bursts near, or hits
  kAnimOpUnderFriendlyFire = 0x16,  // the same, from the friendly side
  kAnimOpNuke = 0x18,               // the flight ends: nuked
  kAnimStandStill = 0x80
};

// asm: TickAnimatedGroups 4809..4e86
// The 22 animation scripts, as the original holds them. An Entity has the
// original's address of its script in update_fn, and its place in it in
// anim_pc, a byte. So the scripts cannot be moved or change length without
// the addresses in s_combat.h, and none can be longer than 256 bytes. Points
// are x, z in world units, and "home +5000, -1000" is that far from home. A
// distance over 32767 is stored less 65536, and the world wraps there too.
// (CruiseMissileRouteSaviour, 48b7, and those after it.)
static const uint8_t kAnimScripts[kAnimScriptEnd - kAnimScriptBase] = {
    // kCruiseMissileRouteSaviour: the cruise missile of Saviour
    0x02, 0x30,                               // speed 48
    0x06, 0x88, 0x13, 0x00, 0x00, 0x78, 0xff, // to home +5000, +0, 136 up
    0x06, 0x10, 0x27, 0x18, 0xfc, 0xb0, 0xfe, // to home +10000, -1000, 336 up
    0x06, 0xb0, 0x36, 0x48, 0xf4, 0x4c, 0xfe, // to home +14000, -3000, 436 up
    0x06, 0x98, 0x3a, 0x8c, 0xf1, 0x4c, 0xfe, // to home +15000, -3700, 436 up
    0x04, 0x8c, 0x3c, 0xc0, 0xe0,             // to home +15500, -8000
    0x06, 0xb0, 0x36, 0x20, 0xd1, 0xb0, 0xfe, // to home +14000, -12000, 336 up
    0x04, 0xe0, 0x2e, 0xc8, 0xb5,             // to home +12000, -19000
    0x06, 0x28, 0x23, 0x40, 0xa2, 0x4c, 0xfe, // to home +9000, -24000, 436 up
    0x04, 0xa0, 0x0f, 0xb8, 0x8e,             // to home +4000, -29000
    0x04, 0x48, 0xf4, 0x00, 0x83,             // to home -3000, -32000
    0x04, 0x90, 0xe8, 0xa8, 0x80,             // to home -6000, -32600
    0x06, 0xe0, 0xb1, 0xd0, 0x8a, 0x4c, 0xfe, // to home -20000, -30000, 436 up
    0x06, 0xdc, 0x3d, 0xb0, 0xb9, 0xff, 0xff, // to home -49700, -18000, 1 up
    0x18,                                     // nuked: the flight ends
    0x00,                                     // home, and start again
    // kCruiseMissileRouteAbyss: the cruise missile of the first Abyss
    0x0a, 0x80, 0x3f,                         // wait 252 ticks
    0x02, 0x30,                               // speed 48
    0x06, 0x88, 0x13, 0x30, 0xf8, 0x90, 0xfb, // to home +5000, -2000, 1136 up
    0x06, 0x10, 0x27, 0x30, 0xf8, 0xb0, 0xfe, // to home +10000, -2000, 336 up
    0x06, 0xb0, 0x36, 0x18, 0xfc, 0x4c, 0xfe, // to home +14000, -1000, 436 up
    0x06, 0x98, 0x3a, 0x44, 0xfd, 0x4c, 0xfe, // to home +15000, -700, 436 up
    0x04, 0x14, 0x50, 0x98, 0x08,             // to home +20500, +2200
    0x04, 0x9c, 0x63, 0xc0, 0x12,             // to home +25500, +4800
    0x06, 0x60, 0x6d, 0xe0, 0x2e, 0xb0, 0xfe, // to home +28000, +12000, 336 up
    0x06, 0x78, 0x69, 0x00, 0x7d, 0x84, 0xfd, // to home +27000, +32000, 636 up
    0x06, 0xa8, 0x61, 0x40, 0x9c, 0xbc, 0xfc, // to home +25000, +40000, 836 up
    0x06, 0x20, 0x4e, 0xe0, 0xab, 0xbc, 0xfc, // to home +20000, +44000, 836 up
    0x06, 0xf0, 0xd8, 0x50, 0xc3, 0xbc, 0xfc, // to home -10000, +50000, 836 up
    0x06, 0x58, 0x9e, 0x76, 0xd6, 0x20, 0xfd, // to home -25000, +54902, 736 up
    0x06, 0xd0, 0x8a, 0xd8, 0xdc, 0xff, 0xff, // to home -30000, +56536, 1 up
    0x18,                                     // nuked: the flight ends
    0x00,                                     // home, and start again
    // kConvoyRouteHeat: along the road, and back
    0x12,                                     // the group back to its start
    0x02, 0x08,                               // speed 8
    0x08, 0x3e, 0xd5, 0x3a, 0x97,             // to -10946, -26822
    0x08, 0x68, 0xd8, 0x06, 0x95,             // to -10136, -27386
    0x08, 0x9c, 0xe0, 0x2c, 0x97,             // to -8036, -26836
    0x08, 0x98, 0xe9, 0x2c, 0x97,             // to -5736, -26836
    0x08, 0x60, 0xea, 0xc8, 0x96,             // to -5536, -26936
    0x08, 0x60, 0xea, 0x64, 0x96,             // to -5536, -27036
    0x08, 0x08, 0xe8, 0x38, 0x95,             // to -6136, -27336
    0x08, 0xa4, 0xe7, 0x00, 0x96,             // to -6236, -27136
    0x08, 0xa4, 0xe7, 0xc8, 0x96,             // to -6236, -26936
    0x08, 0x6c, 0xe8, 0x2c, 0x97,             // to -6036, -26836
    0x08, 0xd0, 0xe8, 0x3a, 0x97,             // to -5936, -26822
    0x04, 0x7a, 0x17, 0x00, 0x00,             // to home +6010, +0
    0x0a, 0x80, 0x3e,                         // wait 248 ticks
    0x08, 0x9c, 0xe0, 0x2c, 0x97,             // to -8036, -26836
    0x08, 0x68, 0xd8, 0x06, 0x95,             // to -10136, -27386
    0x08, 0x3e, 0xd5, 0x3a, 0x97,             // to -10946, -26822
    0x00,                                     // home, and start again
    // kSquareRoute: round a square of 1200 units (4800 feet)
    0x14,                                     // under enemy fire
    0x02, 0x0a,                               // speed 10
    0x04, 0x00, 0x00, 0xb0, 0x04,             // to home +0, +1200
    0x04, 0xb0, 0x04, 0xb0, 0x04,             // to home +1200, +1200
    0x14,                                     // under enemy fire
    0x04, 0xb0, 0x04, 0x00, 0x00,             // to home +1200, +0
    0x00,                                     // home, and start again
    // kEnemyTankBattleRoute0
    0x16,                                     // under friendly fire
    0x02, 0x0a,                               // speed 10
    0x04, 0x00, 0x00, 0xb0, 0x04,             // to home +0, +1200
    0x04, 0xb0, 0x04, 0xb0, 0x04,             // to home +1200, +1200
    0x16,                                     // under friendly fire
    0x04, 0xb0, 0x04, 0x00, 0x00,             // to home +1200, +0
    0x00,                                     // home, and start again
    // kFriendlyTankBattleRoute1
    0x14,                                     // under enemy fire
    0x02, 0x0a,                               // speed 10
    0x04, 0xf4, 0x01, 0xe8, 0x03,             // to home +500, +1000
    0x04, 0xfe, 0x01, 0xe8, 0x03,             // to home +510, +1000
    0x14,                                     // under enemy fire
    0x04, 0xdc, 0x05, 0xf4, 0x01,             // to home +1500, +500
    0x04, 0xdc, 0x05, 0xea, 0x01,             // to home +1500, +490
    0x04, 0xf4, 0x01, 0x00, 0x00,             // to home +500, +0
    0x00,                                     // home, and start again
    // kEnemyTankBattleRoute1
    0x16,                                     // under friendly fire
    0x02, 0x0a,                               // speed 10
    0x04, 0xf4, 0x01, 0xe8, 0x03,             // to home +500, +1000
    0x04, 0xfe, 0x01, 0xe8, 0x03,             // to home +510, +1000
    0x16,                                     // under friendly fire
    0x04, 0xdc, 0x05, 0xf4, 0x01,             // to home +1500, +500
    0x04, 0xdc, 0x05, 0xea, 0x01,             // to home +1500, +490
    0x04, 0xf4, 0x01, 0x00, 0x00,             // to home +500, +0
    0x00,                                     // home, and start again
    // kFriendlyTankBattleRoute2
    0x14,                                     // under enemy fire
    0x02, 0x0a,                               // speed 10
    0x04, 0x06, 0xff, 0xe8, 0x03,             // to home -250, +1000
    0x04, 0xfc, 0xfe, 0xe8, 0x03,             // to home -260, +1000
    0x14,                                     // under enemy fire
    0x04, 0x12, 0xfd, 0xf4, 0x01,             // to home -750, +500
    0x04, 0x12, 0xfd, 0xea, 0x01,             // to home -750, +490
    0x04, 0x06, 0xff, 0x00, 0x00,             // to home -250, +0
    0x00,                                     // home, and start again
    // kEnemyTankBattleRoute2
    0x16,                                     // under friendly fire
    0x02, 0x0a,                               // speed 10
    0x04, 0x06, 0xff, 0xe8, 0x03,             // to home -250, +1000
    0x04, 0xfc, 0xfe, 0xe8, 0x03,             // to home -260, +1000
    0x16,                                     // under friendly fire
    0x04, 0x12, 0xfd, 0xf4, 0x01,             // to home -750, +500
    0x04, 0x12, 0xfd, 0xea, 0x01,             // to home -750, +490
    0x04, 0x06, 0xff, 0x00, 0x00,             // to home -250, +0
    0x00,                                     // home, and start again
    // kFriendlyTankBattleRoute3
    0x02, 0x08,                               // speed 8
    0x04, 0x00, 0x00, 0x0a, 0x00,             // to home +0, +10
    0x14,                                     // under enemy fire
    0x0a, 0x80, 0x11,                         // wait 68 ticks
    0x04, 0x00, 0x00, 0x58, 0x02,             // to home +0, +600
    0x0c, 0xaa, 0x00,                         // turn 30 degrees
    0x0a, 0x06, 0x0e,                         // speed 6 for 56 ticks
    0x0c, 0xaa, 0x00,                         // turn 30 degrees
    0x0a, 0xfa, 0x0e,                         // speed -6 for 56 ticks
    0x14,                                     // under enemy fire
    0x04, 0x58, 0x02, 0x58, 0x02,             // to home +600, +600
    0x0c, 0xaa, 0x00,                         // turn 30 degrees
    0x0a, 0x06, 0x0e,                         // speed 6 for 56 ticks
    0x0c, 0xaa, 0x00,                         // turn 30 degrees
    0x0a, 0xfa, 0x0e,                         // speed -6 for 56 ticks
    0x04, 0x58, 0x02, 0x00, 0x00,             // to home +600, +0
    0x0c, 0xaa, 0x00,                         // turn 30 degrees
    0x0a, 0x06, 0x0e,                         // speed 6 for 56 ticks
    0x0c, 0xaa, 0x00,                         // turn 30 degrees
    0x0a, 0xfa, 0x0e,                         // speed -6 for 56 ticks
    0x00,                                     // home, and start again
    // kEnemyTankBattleRoute3
    0x02, 0x08,                               // speed 8
    0x04, 0x00, 0x00, 0x14, 0x00,             // to home +0, +20
    0x16,                                     // under friendly fire
    0x0a, 0x80, 0x19,                         // wait 100 ticks
    0x04, 0x00, 0x00, 0x58, 0x02,             // to home +0, +600
    0x0c, 0xaa, 0x00,                         // turn 30 degrees
    0x0a, 0x06, 0x0e,                         // speed 6 for 56 ticks
    0x0c, 0xaa, 0x00,                         // turn 30 degrees
    0x0a, 0xfa, 0x0e,                         // speed -6 for 56 ticks
    0x04, 0x58, 0x02, 0x58, 0x02,             // to home +600, +600
    0x16,                                     // under friendly fire
    0x0c, 0xaa, 0x00,                         // turn 30 degrees
    0x0a, 0x06, 0x0e,                         // speed 6 for 56 ticks
    0x0c, 0xaa, 0x00,                         // turn 30 degrees
    0x0a, 0xfa, 0x0e,                         // speed -6 for 56 ticks
    0x04, 0x58, 0x02, 0x00, 0x00,             // to home +600, +0
    0x0c, 0xaa, 0x00,                         // turn 30 degrees
    0x0a, 0x06, 0x0e,                         // speed 6 for 56 ticks
    0x0c, 0xaa, 0x00,                         // turn 30 degrees
    0x0a, 0xfa, 0x0e,                         // speed -6 for 56 ticks
    0x00,                                     // home, and start again
    // kEnemyTankBattleRoute4
    0x02, 0x08,                               // speed 8
    0x04, 0x64, 0x00, 0x64, 0x00,             // to home +100, +100
    0x04, 0xe1, 0x00, 0x96, 0x00,             // to home +225, +150
    0x04, 0x77, 0x01, 0x64, 0x00,             // to home +375, +100
    0x04, 0xdb, 0x01, 0x00, 0x00,             // to home +475, +0
    0x04, 0x0d, 0x02, 0x9c, 0xff,             // to home +525, -100
    0x04, 0xdb, 0x01, 0x06, 0xff,             // to home +475, -250
    0x04, 0x5e, 0x01, 0xd4, 0xfe,             // to home +350, -300
    0x04, 0xe1, 0x00, 0x06, 0xff,             // to home +225, -250
    0x04, 0xaf, 0x00, 0x6a, 0xff,             // to home +175, -150
    0x04, 0xaf, 0x00, 0xce, 0xff,             // to home +175, -50
    0x04, 0x7d, 0x00, 0x64, 0x00,             // to home +125, +100
    0x04, 0x4b, 0x00, 0xc8, 0x00,             // to home +75, +200
    0x04, 0xe7, 0xff, 0xfa, 0x00,             // to home -25, +250
    0x04, 0x51, 0xff, 0xc8, 0x00,             // to home -175, +200
    0x04, 0xed, 0xfe, 0x32, 0x00,             // to home -275, +50
    0x04, 0x1f, 0xff, 0x06, 0xff,             // to home -225, -250
    0x04, 0x83, 0xff, 0xa2, 0xfe,             // to home -125, -350
    0x16,                                     // under friendly fire
    0x04, 0x19, 0x00, 0x70, 0xfe,             // to home +25, -400
    0x04, 0x96, 0x00, 0xa2, 0xfe,             // to home +150, -350
    0x04, 0xaf, 0x00, 0x06, 0xff,             // to home +175, -250
    0x04, 0x19, 0x00, 0x6a, 0xff,             // to home +25, -150
    0x04, 0x00, 0x00, 0x9c, 0xff,             // to home +0, -100
    0x04, 0x6a, 0xff, 0xce, 0xff,             // to home -150, -50
    0x02, 0x04,                               // speed 4
    0x04, 0x51, 0xff, 0xce, 0xff,             // to home -175, -50
    0x0e, 0x08,                               // repeat 8 times
    0x0c, 0x30, 0x00,                         // turn 8 degrees
    0x0a, 0xfc, 0x0d,                         // speed -4 for 52 ticks
    0x0c, 0x30, 0x00,                         // turn 8 degrees
    0x0a, 0x04, 0x0d,                         // speed 4 for 52 ticks
    0x10,                                     // end of repeat
    0x16,                                     // under friendly fire
    0x02, 0x06,                               // speed 6
    0x00,                                     // home, and start again
    // kFriendlyTankBattleRoute4
    0x02, 0x09,                               // speed 9
    0x04, 0x64, 0x00, 0x64, 0x00,             // to home +100, +100
    0x04, 0xe1, 0x00, 0x96, 0x00,             // to home +225, +150
    0x04, 0x77, 0x01, 0x64, 0x00,             // to home +375, +100
    0x04, 0xdb, 0x01, 0x00, 0x00,             // to home +475, +0
    0x04, 0x0d, 0x02, 0x9c, 0xff,             // to home +525, -100
    0x04, 0xdb, 0x01, 0x06, 0xff,             // to home +475, -250
    0x04, 0x5e, 0x01, 0xd4, 0xfe,             // to home +350, -300
    0x04, 0xe1, 0x00, 0x06, 0xff,             // to home +225, -250
    0x04, 0xaf, 0x00, 0x6a, 0xff,             // to home +175, -150
    0x04, 0xaf, 0x00, 0xce, 0xff,             // to home +175, -50
    0x04, 0x7d, 0x00, 0x64, 0x00,             // to home +125, +100
    0x04, 0x4b, 0x00, 0xc8, 0x00,             // to home +75, +200
    0x04, 0xe7, 0xff, 0xfa, 0x00,             // to home -25, +250
    0x14,                                     // under enemy fire
    0x04, 0x51, 0xff, 0xc8, 0x00,             // to home -175, +200
    0x04, 0xed, 0xfe, 0x32, 0x00,             // to home -275, +50
    0x04, 0x1f, 0xff, 0x06, 0xff,             // to home -225, -250
    0x04, 0x83, 0xff, 0xa2, 0xfe,             // to home -125, -350
    0x04, 0x19, 0x00, 0x70, 0xfe,             // to home +25, -400
    0x04, 0x96, 0x00, 0xa2, 0xfe,             // to home +150, -350
    0x04, 0xaf, 0x00, 0x06, 0xff,             // to home +175, -250
    0x04, 0x19, 0x00, 0x6a, 0xff,             // to home +25, -150
    0x04, 0x00, 0x00, 0x9c, 0xff,             // to home +0, -100
    0x04, 0x6a, 0xff, 0xce, 0xff,             // to home -150, -50
    0x02, 0x04,                               // speed 4
    0x04, 0x51, 0xff, 0xce, 0xff,             // to home -175, -50
    0x0e, 0x06,                               // repeat 6 times
    0x0c, 0x40, 0x00,                         // turn 11 degrees
    0x0a, 0xfc, 0x0b,                         // speed -4 for 44 ticks
    0x0c, 0x40, 0x00,                         // turn 11 degrees
    0x0a, 0x04, 0x0b,                         // speed 4 for 44 ticks
    0x10,                                     // end of repeat
    0x14,                                     // under enemy fire
    0x02, 0x07,                               // speed 7
    0x00,                                     // home, and start again
    // kEnemyTankBattleRoute5
    0x02, 0x08,                               // speed 8
    0x04, 0x64, 0x00, 0xc8, 0x00,             // to home +100, +200
    0x04, 0xfa, 0x00, 0x2c, 0x01,             // to home +250, +300
    0x04, 0x5e, 0x01, 0xf4, 0x01,             // to home +350, +500
    0x04, 0x2c, 0x01, 0xbc, 0x02,             // to home +300, +700
    0x16,                                     // under friendly fire
    0x04, 0x96, 0x00, 0x20, 0x03,             // to home +150, +800
    0x04, 0xce, 0xff, 0xbc, 0x02,             // to home -50, +700
    0x04, 0x9c, 0xff, 0xf4, 0x01,             // to home -100, +500
    0x04, 0x00, 0x00, 0x4c, 0xff,             // to home +0, -180
    0x0e, 0x1e,                               // repeat 30 times
    0x0c, 0xe0, 0xff,                         // turn -6 degrees
    0x0a, 0x04, 0x07,                         // speed 4 for 28 ticks
    0x10,                                     // end of repeat
    0x16,                                     // under friendly fire
    0x0a, 0x80, 0x19,                         // wait 100 ticks
    0x02, 0x04,                               // speed 4
    0x00,                                     // home, and start again
    // kFriendlyTankBattleRoute5
    0x02, 0x07,                               // speed 7
    0x04, 0x64, 0x00, 0xc8, 0x00,             // to home +100, +200
    0x04, 0xfa, 0x00, 0x2c, 0x01,             // to home +250, +300
    0x04, 0x5e, 0x01, 0xf4, 0x01,             // to home +350, +500
    0x14,                                     // under enemy fire
    0x04, 0x2c, 0x01, 0xbc, 0x02,             // to home +300, +700
    0x04, 0x96, 0x00, 0x20, 0x03,             // to home +150, +800
    0x04, 0xce, 0xff, 0xbc, 0x02,             // to home -50, +700
    0x04, 0x9c, 0xff, 0xf4, 0x01,             // to home -100, +500
    0x04, 0x00, 0x00, 0x4c, 0xff,             // to home +0, -180
    0x0e, 0x14,                               // repeat 20 times
    0x0c, 0xd0, 0xff,                         // turn -8 degrees
    0x0a, 0x04, 0x08,                         // speed 4 for 32 ticks
    0x10,                                     // end of repeat
    0x14,                                     // under enemy fire
    0x0a, 0x80, 0x0d,                         // wait 52 ticks
    0x02, 0x05,                               // speed 5
    0x00,                                     // home, and start again
    // kTrainRun: 15 miles north, and back in reverse
    0x02, 0x15,                               // speed 21
    0x04, 0x00, 0x00, 0x20, 0x4e,             // to home +0, +20000
    0x02, 0xe9,                               // speed -23
    0x00,                                     // home, and start again
    // kTrainRunTestRange: 18 miles north, and back in reverse
    0x02, 0x16,                               // speed 22
    0x04, 0x00, 0x00, 0xc0, 0x5d,             // to home +0, +24000
    0x02, 0xea,                               // speed -22
    0x00,                                     // home, and start again
    // kConvoyRouteTitan: west, and back
    0x12,                                     // the group back to its start
    0x02, 0x08,                               // speed 8
    0x04, 0x3c, 0xe7, 0x00, 0x00,             // to home -6340, +0
    0x02, 0x10,                               // speed 16
    0x04, 0xc0, 0xb0, 0x00, 0x00,             // to home -20288, +0
    0x02, 0x0c,                               // speed 12
    0x04, 0xe4, 0xa1, 0x00, 0x00,             // to home -24092, +0
    0x02, 0x06,                               // speed 6
    0x04, 0xf0, 0x9c, 0x00, 0x00,             // to home -25360, +0
    0x04, 0xe4, 0xa1, 0x00, 0x00,             // to home -24092, +0
    0x02, 0x10,                               // speed 16
    0x04, 0x3c, 0xe7, 0x00, 0x00,             // to home -6340, +0
    0x02, 0x0a,                               // speed 10
    0x00,                                     // home, and start again
    // kConvoyRouteLizard: up the road, and back
    0x12,                                     // the group back to its start
    0x02, 0x0d,                               // speed 13
    0x08, 0xcc, 0xce, 0xe4, 0xe3,             // to -12596, -7196
    0x08, 0x34, 0xd0, 0x02, 0xe9,             // to -12236, -5886
    0x08, 0x34, 0xd0, 0xf6, 0x09,             // to -12236, 2550
    0x08, 0x0e, 0xce, 0x16, 0x12,             // to -12786, 4630
    0x08, 0x3e, 0xd0, 0x40, 0x15,             // to -12226, 5440
    0x02, 0x0a,                               // speed 10
    0x08, 0x20, 0xd0, 0x9c, 0x18,             // to -12256, 6300
    0x02, 0x08,                               // speed 8
    0x08, 0x52, 0xd0, 0xe2, 0x18,             // to -12206, 6370
    0x08, 0x61, 0xd0, 0xe2, 0x18,             // to -12191, 6370
    0x08, 0x3e, 0xd0, 0x40, 0x15,             // to -12226, 5440
    0x02, 0x0d,                               // speed 13
    0x08, 0x0e, 0xce, 0x16, 0x12,             // to -12786, 4630
    0x08, 0x34, 0xd0, 0xf6, 0x09,             // to -12236, 2550
    0x08, 0x34, 0xd0, 0x02, 0xe9,             // to -12236, -5886
    0x08, 0xcc, 0xce, 0xe4, 0xe3,             // to -12596, -7196
    0x02, 0x08,                               // speed 8
    0x08, 0xe0, 0xce, 0xa8, 0xde,             // to -12576, -8536
    0x08, 0xae, 0xce, 0xa8, 0xde,             // to -12626, -8536
    0x02, 0x0b,                               // speed 11
    0x00,                                     // home, and start again
    // kConvoyRouteLimelight: east, and back
    0x02, 0x10,                               // speed 16
    0x04, 0x50, 0x4f, 0x00, 0x00,             // to home +20304, +0
    0x00,                                     // home, and start again
    // kConvoyRouteRed: a short way north-east, and back
    0x12,                                     // the group back to its start
    0x02, 0x10,                               // speed 16
    0x04, 0x08, 0x07, 0x08, 0x07,             // to home +1800, +1800
    0x00,                                     // home, and start again
    // kConvoyRouteTestRange: along the highway, and back
    0x12,                                     // the group back to its start
    0x02, 0x10,                               // speed 16
    0x08, 0x30, 0x11, 0x10, 0x72,             // to 4400, 29200
    0x08, 0xda, 0x16, 0xd0, 0x70,             // to 5850, 28880
    0x08, 0xbc, 0x1b, 0xd0, 0x70,             // to 7100, 28880
    0x08, 0xa4, 0x1f, 0x74, 0x72,             // to 8100, 29300
    0x08, 0x34, 0x21, 0x2e, 0x72,             // to 8500, 29230
    0x04, 0xc4, 0x3b, 0x00, 0x00,             // to home +15300, +0
    0x08, 0x48, 0x21, 0x42, 0x72,             // to 8520, 29250
    0x08, 0xa4, 0x1f, 0x74, 0x72,             // to 8100, 29300
    0x08, 0xbc, 0x1b, 0xd0, 0x70,             // to 7100, 28880
    0x08, 0xda, 0x16, 0xe4, 0x70,             // to 5850, 28900
    0x08, 0x62, 0x11, 0x24, 0x72,             // to 4450, 29220
    0x00                                      // home, and start again
};

// asm: AnimOpResetPos 46bf..4809
// Moves the Entity along its nose for one frame, at a script's speed.
// (@@ScaleAndStep, 4700.)
static inline void AnimScaleAndStep(EntityPtr node, int8_t speed) {
  IntegrateEntityPosition(node, Imul16(speed, g_frame_delta) >> 10);
}

// asm: SpawnExplosionAtEntity 40a6..412c
// A shell burst at a point near `node`, with a faint blast. The original sets
// the size bits on `node` instead of the explosion, and so does this. So the
// explosion has whatever size the last one in the same place of the ring had,
// and when `node` is the player's Entity, bit 0 makes the aircraft show its
// landing gear. (SpawnShellBurst, 40fb.)
static inline void SpawnShellBurst(EntityPtr node, int16_t x, int16_t y,
                                   int16_t z) {
  node->flags |= kBlastSizeScripted;
  PlayBlastSfxByRange(&node->pos, kBlastSizeScripted);
  SpawnExplosionAtPoint(x, y, z, kCombatExplosionKeepFlags);
}

// A shell burst at a random point up to 128 units (512 feet) from `node` in x
// and in z. Returns the random word, which the callers use again.
// (@@BurstNear, 47ef.)
static uint16_t AnimBurstNear(EntityPtr node) {
  uint16_t random = Random();

  SpawnShellBurst(node, AddI16(node->pos.x.i, (int8_t)(random >> 8)),
                  node->pos.y.i, AddI16(node->pos.z.i, (int8_t)random));
  return random;
}

// asm: AnimOpResetPos 46bf..4809
// Something under fire: a tank of the battle, or what drives round
// kSquareRoute, ships included. If the player is near enough to see it, a
// shell bursts beside it, and mostly another beside the player. Then it may
// blow up. The chance in 256 is the number of live tanks on the
// other side, or half that when the friendly side is firing, so a side that
// loses tanks also hits less. Returns nonzero when it blew up.
// (AnimOpUnderEnemyFire, 4793, and AnimOpUnderFriendlyFire, 478b.)
static uint8_t AnimUnderFire(EntityPtr node, SceneSpatialGroup *group,
                             uint8_t chance) {
  uint32_t distance_squared = PlayerDistanceSquared(&node->pos);
  uint16_t distance = HiU16(distance_squared);
  uint16_t player_y = g_player.position.y.i;
  // Without a burst there is no random word, so the chance is taken by
  // whatever the original has in AL: here a byte of the squared distance.
  uint8_t roll = (uint8_t)distance_squared;

  if ((int16_t)distance <= 382) {
    // The player is within 5000 units (nearly 4 miles). Within 4096 (3 miles)
    // shells burst beside the player too. The test for a height over 5000
    // units has no effect on targets at ground level, since a player that high
    // is already too far away.
    if ((distance & 0xff00) == 0 && (int8_t)(player_y >> 8) <= -1) {
      if ((int16_t)player_y < -5000) {
        roll = (uint8_t)player_y;
        goto check_roll;
      }
      // The random byte is nearly always below the high byte of y, which is
      // 236 to 255 here, so nearly every shell brings one for the player. One
      // in 13 of those breaks some systems until the next self-diagnostics.
      if ((uint8_t)Random() < HiU8(player_y)) {
        uint16_t random = AnimBurstNear(PlayerEntity());
        uint8_t faults = (uint8_t)random | HiU8(random);

        if (faults < 80) {
          g_flight.damaged_systems_flags =
              g_flight.damaged_systems_flags | ((uint16_t)faults << 8);
        }
      }
    }
    // The burst beside the Entity.
    roll = (uint8_t)AnimBurstNear(node);
  }
check_roll:
  if (roll >= chance) {
    return 0;
  }
  // 10000 is more than any vehicle can take.
  PlayBlastSfxAndSpawnExplosion(node);
  ApplyDamageStageNoAccum(node, group, 10000);
  return 1;
}

// asm: TickAnimatedGroups 4809..4e86
// Starts a move to a point: turns the Entity to face it and notes where the
// move ends. (@@StartMove, 4866.)
static inline void AnimPoseToward(EntityPtr node, int16_t x, int16_t y,
                                  int16_t z) {
  Angle pitch;
  Angle heading;

  node->speed = (uint16_t)node->speed & 0x00ff;
  ComputeEntityDirectionAnglesToPoint(node, x, y, z, &pitch, &heading);
  // In reverse it faces away.
  if (((uint8_t)node->speed & 0x80) != 0) {
    heading ^= kAngleHalfTurn;
  }
  node->heading_idx = heading;
  node->pitch_idx = pitch;
  // The move ends when the coordinate it mostly runs along reaches the
  // point's. Adding an eighth turn (0x100) to the heading and testing bit 9
  // asks whether the heading is within an eighth turn of the x axis, either
  // way along it. If it is, that coordinate is x, otherwise z.
  AnimView(node)->anim_dest = ((uint8_t)((heading >> 8) + 1) & 2) != 0 ? x : z;
}

// asm: AnimOpResetPos 46bf..4809
// Puts every Entity from `node` on that runs the same script back to its home
// and at the script's second byte, after the reset. This keeps the vehicles
// of a convoy together. (@@ResetState, 46cd.)
static inline void AnimResetChainToHome(EntityPtr node) {
  uint16_t script = node->update_fn;

  do {
    if (node->update_fn == script) {
      AnimView(node)->anim_pc = 1;
      node->pos.x.i = AnimView(node)->home_x;
      node->pos.y.i = AnimView(node)->home_y;
      node->pos.z.i = AnimView(node)->home_z;
      node->pos.x.f = 0;
      node->pos.y.f = 0;
      node->pos.z.f = 0;
    }
    node = EntityAt(node->next);
  } while (node != 0);
}

// asm: AnimOpResetPos 46bf..4809
// asm: TickAnimatedGroups 4809..4e86
// Moves one Entity for a frame, and takes the next steps of its script when
// it has arrived. Entity.speed holds two signed bytes here: the speed of
// moves in the low one, and in the high one the speed of a timed step, which
// is 0 while there is none.
//
// Returns nonzero when the script has put the whole group back to its start,
// which ends the frame for the group. (StepEntityAnimation, 4737.)
static uint8_t StepEntityAnimation(EntityPtr node, SceneSpatialGroup *group,
                                   uint8_t reset_spent) {
  // A step that starts a move goes round once more, to begin it at once.
  for (;;) {
    uint8_t control = node->speed;
    int8_t timed = (uint16_t)node->speed >> 8;
    const uint8_t *script;
    const uint8_t *pc;
    uint8_t opcode;
    int16_t x;
    int16_t z;
    int16_t y;
    uint16_t expiry = 0;

    // A timed step goes on until its time is up.
    if (SubI16(g_game_tick, node->expiry_tick) < 0) {
      if ((uint8_t)timed != kAnimStandStill) {
        AnimScaleAndStep(node, timed);
      }
      return 0;
    }
    // A move goes on until the Entity has passed the coordinate it ends at
    // (AnimPoseToward).
    if (timed == 0) {
      uint8_t octant = node->heading_idx >> 8;
      int16_t along;

      if ((int8_t)control < 0) {
        octant ^= 4;
      }
      ++octant;
      along = (octant & 2) != 0 ? node->pos.x.i : node->pos.z.i;
      if ((int16_t)((octant & 4) != 0
                        ? AnimView(node)->anim_dest - along
                        : along - AnimView(node)->anim_dest) < 0) {
        AnimScaleAndStep(node, control);
        return 0;
      }
    }
    script = &kAnimScripts[node->update_fn - kAnimScriptBase];
    pc = script + AnimView(node)->anim_pc;
    // It has arrived. The steps that take no time run one after another.
    for (;;) {
      opcode = *pc++;
      if (opcode == kAnimOpSpeed) {
        node->speed = ((uint16_t)node->speed & 0xff00) | *pc++;
      } else if (opcode == kAnimOpNuke) {
        RaiseFlightExitEvent(kFlightExitNuked);
      } else if (opcode == kAnimOpUnderEnemyFire ||
                 opcode == kAnimOpUnderFriendlyFire) {
        // An Entity that has blown up may be on another list by now, so its
        // script does not go on.
        if (AnimUnderFire(
                node, group,
                opcode == kAnimOpUnderEnemyFire
                    ? g_scene.entity_class_alive[kEntityClassEnemyTank]
                    : g_scene.entity_class_alive[kEntityClassFriendlyTank] >>
                          1)) {
          return 0;
        }
      } else if (opcode == kAnimOpSetLoop) {
        AnimView(node)->anim_loop_n = *pc++;
        AnimView(node)->anim_loop_pc = pc - script;
      } else if (opcode == kAnimOpLoop) {
        if (--AnimView(node)->anim_loop_n != 0) {
          pc = script + AnimView(node)->anim_loop_pc;
        }
      } else if (opcode == kAnimOpRotate) {
        node->heading_idx = ((node->heading_idx + LoadLe16(pc)) & kAngleMask);
        pc += 2;
      } else if (opcode == kAnimOpResetPos) {
        // Only the first Entity of the group can do this in a frame. The
        // others go on with the step after it.
        if (reset_spent == 0) {
          AnimResetChainToHome(node);
          return 1;
        }
      } else {
        break;
      }
    }
    if (opcode == kAnimOpTimed) {
      // The count is a signed byte, so no more than 127.
      node->speed = ((uint16_t)node->speed & 0x00ff) | ((uint16_t)pc[0] << 8);
      expiry = (int16_t)(int8_t)pc[1] << 2;
      pc += 2;
    } else {
      x = AnimView(node)->home_x;
      y = AnimView(node)->home_y;
      z = AnimView(node)->home_z;
      if (opcode == kAnimOpReturnHome) {
        // Home, and the script starts again.
        pc = script;
      } else {
        // All moves are at the height of home, unless the step gives another.
        // A script has no other steps than these.
        if (opcode == kAnimOpMoveAbs) {
          x = 0;
          z = 0;
        }
        x = AddI16(x, (int16_t)LoadLe16(pc));
        z = AddI16(z, (int16_t)LoadLe16(pc + 2));
        pc += 4;
        if (opcode == kAnimOpMoveRelAlt) {
          y = LoadLe16(pc);
          pc += 2;
        }
      }
      AnimPoseToward(node, x, y, z);
    }
    node->expiry_tick = expiry + g_game_tick;
    AnimView(node)->anim_pc = pc - script;
    BuildEntityMatrixFromAngles(node);
  }
}

// asm: TickAnimatedGroups 4809..4e86
void InstallAnimScript(EntityPtr entity, uint16_t script, uint16_t game_tick) {
  entity->update_fn = script;
  AnimView(entity)->home_x = entity->pos.x.i;
  AnimView(entity)->home_y = entity->pos.y.i;
  AnimView(entity)->home_z = entity->pos.z.i;
  AnimView(entity)->anim_dest = entity->pos.z.i;
  entity->expiry_tick = game_tick;
  BuildEntityMatrixFromAngles(entity);
}

// asm: TickAnimatedGroups 4809..4e86
void TickAnimatedGroups(void) {
  // The groups whose Entities run scripts.
  static const uint8_t kAnimatedGroups[5] = {
      kSceneGroupEnemyArmor, kSceneGroupRouteTraffic, kSceneGroupTrain,
      kSceneGroupShipAndFriendlyArmor, kSceneGroupScriptedFlight};
  uint16_t index;

  for (index = 0; index < sizeof(kAnimatedGroups); ++index) {
    SceneSpatialGroup *group = &g_scene.groups[kAnimatedGroups[index]];
    EntityPtr node = group->entity_list;
    // Set once an Entity of the group has had its turn. Only the first may put
    // the group back to its start.
    uint8_t reset_spent = 0;

    while (node != 0) {
      // The next one is read first, because an Entity that blows up leaves the
      // group's list.
      EntityPtr next = EntityAt(node->next);

      if (StepEntityAnimation(node, group, reset_spent) != 0) {
        break;
      }
      node = next;
      reset_spent = 1;
    }
    RebuildSpatialTree(group);
  }
}

// asm: AiMissilesByPlayerRank 357b..3580
// The missiles an enemy fighter carries, by the player's rank 0..4. Each
// attack fires one.
static const uint8_t kAiMissilesByPlayerRank[5] = {1, 2, 3, 4, 4};

// asm: CullAndSortScene 343e..357b
// Sets up an enemy fighter: on patrol at 500 mph, with its missiles and four
// decoys, and a route of four points around where it was placed, 1024 units
// (4096 feet) out to the west, north, east and south.
// (InitAiFighterSpawn, 34f4.)
static inline void InitializeAiFighter(uint16_t index, uint16_t game_tick,
                                       uint8_t pilot_rank) {
  EntityPtr entity = SceneGetEntity(index);
  EntityVec3Ptr waypoints;
  uint16_t waypoint_offset;
  int16_t x = entity->pos.x.i;
  int16_t y = entity->pos.y.i;
  int16_t z = entity->pos.z.i;

  BuildEntityMatrixFromAngles(entity);
  entity->update_fn = kAiFighterPatrol;
  FighterView(entity)->decoys_left = 10;
  entity->speed = MPH(500);
  entity->expiry_tick = game_tick + SECONDS(2);
  // The rank is not checked. It is 0..4 unless the pilot's file was changed
  // outside the game.
  FighterView(entity)->ammo = kAiMissilesByPlayerRank[pilot_rank];
  // Its missiles go to the pool that all fighters share.
  SceneAllocatePoolNodes(&g_scene.ai_missile_pool,
                         kAiMissilesByPlayerRank[pilot_rank],
                         kSceneOrientedEntitySize);
  // A bug of the original: the route is written to the arena without taking
  // up its room, and then the four decoys are carved from the same place. So
  // the route lies inside the first of these decoys, and is spoiled twice.
  // The decoy's link in the free list takes the place of waypoint 0's x, which
  // is why that is not set below, so the fighter first heads for a wrong
  // place. And when some fighter drops this decoy, its links and position
  // overwrite the other points, and the fighter flies off after them.
  waypoint_offset = g_scene.arena_used;
  SceneAllocatePoolNodes(&g_scene.ai_decoy_pool, 4, kSceneTimedEntitySize);
  waypoints = (EntityVec3Ptr)Seg3At(waypoint_offset);
  PatrolNav(entity)->wp_base = waypoint_offset;
  PatrolNav(entity)->wp_end = (waypoint_offset + sizeof(Vec3) * 4);
  PatrolNav(entity)->wp_cur = waypoint_offset;
  // The points east and west are 512 units (2048 feet) higher.
  waypoints[1].x = x;
  waypoints[1].y = y;
  waypoints[1].z = AddI16(z, 1024);
  waypoints[3].x = x;
  waypoints[3].y = y;
  waypoints[3].z = SubI16(z, 1024);
  waypoints[0].y = SubI16(y, 512);
  waypoints[0].z = z;
  waypoints[2].x = AddI16(x, 1024);
  waypoints[2].y = SubI16(y, 512);
  waypoints[2].z = z;
}

// Where a fighter shot down comes down, on one axis: as far ahead of it, in
// units, as its speed is in Entity.speed, which is 512 ticks (5 seconds) of
// flight.
static inline int16_t CrashDestinationAxis(Fp16_16 position, int16_t forward,
                                           int16_t speed) {
  uint32_t product = Imul16(forward, (uint16_t)speed << 1);

  return (position.bits + product) >> 16;
}

// A fighter shot down begins to fall. It picks the point ahead that it dives
// at, forgets its attack, and may bank as steeply as it likes.
static inline void BeginFighterCrash(EntityPtr entity) {
  CrashNav(entity)->crash_x =
      CrashDestinationAxis(entity->pos.x, entity->rot.forward.x, entity->speed);
  CrashNav(entity)->crash_z =
      CrashDestinationAxis(entity->pos.z, entity->rot.forward.z, entity->speed);
  FighterView(entity)->ai_flags = 0;
  SteerView(entity)->turn_limit = 0xff;
  entity->update_fn = kAiFighterFalling;
}

// Sets the fighter's speed to `target`, kept within its limits. With a probe
// of 0 those are 384 and 672 mph. The speed changes at
// once. The step added to it, half a mph for each tick of the frame, only
// makes it miss the target by that much, as in the original: a fighter that
// was slower ends below it and one that was faster above it.
static void ApplyAiSpeedEnvelope(EntityPtr entity, uint16_t target,
                                 int8_t speed_bank_probe) {
  int16_t speed_bank = speed_bank_probe;
  uint16_t ceiling;
  int16_t step = (int8_t)(g_frame_delta >> 8);

  // gap 384a: the caller supplies one probe (zero in flight) instead of
  //   reading CS:((fighter offset + 0x3985) & 0xffff), which is what the
  //   original does by a wrong index. So here all fighters have the same
  //   limits, and those that the original gets from its own changing code are
  //   not reproduced. See doc/game/combat.md.
  //
  // The sums below may wrap and the compares are unsigned, as in the
  // original.
  speed_bank = (uint16_t)speed_bank << 4;
  speed_bank = AddI16(speed_bank, MPH(384));
  if (target < (uint16_t)speed_bank) {
    target = speed_bank;
  }
  ceiling = AddI16(NegI16(speed_bank), MPH(384) + MPH(672));
  if (target >= ceiling) {
    target = ceiling;
  }
  if (target >= (uint16_t)entity->speed) {
    step = NegI16(step);
  }
  step = (uint16_t)step << 2;
  entity->speed = AddI16((int16_t)target, step);
}

// The chance in 256 that a fighter changes its speed or turn limit, every 128
// ticks of a limited turn (SteerAndRotateEntity). One that is falling has
// none.
enum {
  kSteerSpeedJitterChance = 99
};

// Turns the fighter toward a point and moves it for the frame. If the point is
// more than a quarter turn off its nose, it is no longer ready to fire.
// Returns how far off its nose the point is, signed, but not brought round to
// the shorter way. (@@SteerToward, 3891.)
static int16_t SteerToward(EntityPtr entity, int16_t x, int16_t y, int16_t z,
                           uint8_t jitter_chance, uint16_t heading_shift) {
  Angle target_pitch;
  Angle target_heading;
  int16_t heading_error;

  ComputeEntityDirectionAnglesToPoint(entity, x, y, z, &target_pitch,
                                      &target_heading);
  heading_error = target_heading - entity->heading_idx;
  // The quarter turn is tested as in GuideMissile.
  if ((((uint16_t)(heading_error - kAngleQuarterTurn) >> 8) & 4) == 0) {
    FighterView(entity)->ai_flags &= (uint8_t)~kAiFlagAimReady;
  }
  SetSteeringJitter(jitter_chance, g_game_tick_periods_elapsed,
                    g_current_pilot_rank);
  (void)SteerAndRotateEntity(entity, target_pitch - entity->pitch_idx,
                             heading_error, (uint8_t)heading_shift);
  MoveEntityForFrame(entity);
  return heading_error;
}

// asm: UpdateAiFighters 3580..3644 -> DropDecoyFromAircraft
// A fighter with a missile after it may drop a decoy, chaff and a flare in
// turn, with a chance of rank + 1 in 8: 2 in 8 against a captain, up to 5 in
// 8 against a colonel, and none against a pilot of rank 0. When it does not,
// it takes no more notice of this missile. It also stops at the tenth decoy.
// (@@MaybeDropDecoy, 3618.)
//
// The count goes back to ten only when it runs out, so it is shared by all
// the missiles that are fired at the fighter.
static inline void MaybeDropDecoy(EntityPtr entity) {
  uint8_t chaff;

  if (g_current_pilot_rank == 0 ||
      (uint8_t)(Random() & 7) >= (uint8_t)(g_current_pilot_rank + 1)) {
    FighterView(entity)->ai_flags &= (uint8_t)~kAiFlagMissileInbound;
    return;
  }
  if (--FighterView(entity)->decoys_left == 0) {
    FighterView(entity)->ai_flags &= (uint8_t)~kAiFlagMissileInbound;
    FighterView(entity)->decoys_left = 10;
  }
  FighterView(entity)->ai_flags ^= kAiFlagDecoyPhase;
  chaff = FighterView(entity)->ai_flags & kAiFlagDecoyPhase;
  // Only chaff draws off a missile. The original gives a flare no list of
  // missiles, so it is for show.
  DropDecoyFromAircraft(
      entity, chaff,
      chaff ? g_scene.player_missile_pool.active.entity_list : 0);
}

// asm: UpdateAiFighters 3580..3644 -> DropDecoyFromAircraft
// asm: DropDecoyFromAircraft 3644..38ae
// Flies every enemy fighter for a frame. It patrols, turns on the player and
// fires, or falls after being shot down. Two things come out of it for the
// cockpit: enemy_has_lock, for the lamp, and min_attacker_bearing, for the
// attack tone.
void SceneUpdateAiFighters(int8_t speed_bank_probe) {
  EntityPtr entity;
  EntityPtr next;

  g_scene.min_attacker_bearing = kNoAttackerBearing;
  g_scene.enemy_has_lock = 0;
  // The tree is rebuilt at the end from those that are left.
  g_scene.groups[kSceneGroupAiFighter].spatial_root = 0;
  if (g_scene.groups[kSceneGroupAiFighter].entity_list == 0) {
    return;
  }
  // The order of the list must stay as it is, since all fighters draw from
  // one sequence of random numbers. The next one is read first, because a
  // fighter that hits the ground leaves the list.
  for (entity = g_scene.groups[kSceneGroupAiFighter].entity_list; entity != 0;
       entity = next) {
    next = EntityAt(entity->next);
    // Every 128 ticks (1.3 seconds) it may drop a decoy.
    if ((g_game_tick_periods_elapsed & 0x0080) != 0 &&
        (FighterView(entity)->ai_flags & kAiFlagMissileInbound) != 0) {
      MaybeDropDecoy(entity);
    }
    // Shot down: it sets up its fall on the first frame, then dives.
    if (entity->update_fn == kAiFighterShotDown ||
        entity->update_fn == kAiFighterFalling) {
      if (entity->update_fn == kAiFighterShotDown) {
        BeginFighterCrash(entity);
        // This frame it only flies on.
        MoveEntityForFrame(entity);
        continue;
      }
      if (entity->pos.y.i >= 0) {
        // It has hit the ground. The tree need not be rebuilt here.
        PlayBlastSfxAndSpawnExplosion(entity);
        if (g_combat.active_target == entity) {
          CombatClearTargetLock();
        }
        (void)MoveDestroyedEntity(entity, &g_scene.groups[kSceneGroupAiFighter],
                                  &g_scene.destroyed_list);
        SceneRecordForEntity(entity)->group = kSceneNoGroup;
        PostPanelMessage(kPanelMessageSplashOneLizard, 180);
        ++g_combat.mission_kills;
        continue;
      }
      // It dives at its crash point, turning 16 times as hard as a fighter
      // that flies.
      (void)SteerToward(entity, CrashNav(entity)->crash_x, 2,
                        CrashNav(entity)->crash_z, 0, 4);
      continue;
    }
    {
      // How near the player must be for it to attack, as the high word of the
      // squared distance (256 times its square root is the distance in units).
      // The player's ECM gives the aircraft away, even with stealth on.
      //
      //                        rank 0,             a colonel,
      //                        first two theatres  last two
      //   stealth, no ECM      1.2 miles           3.3 miles
      //   neither              2.7                 4.1
      //   ECM                  4.4                 5.3
      uint16_t distance_high = HiU16(PlayerDistanceSquared(&entity->pos));
      uint16_t detection_range = g_current_pilot_rank << 5;
      uint8_t engage = entity->update_fn == kAiFighterAttackRun;

      detection_range |= 0x0200;
      if (g_current_theatre >= 2) {
        detection_range += 120;
      }
      if ((g_flight.panel_lamp_flags & kPanelLampEcm) == 0) {
        detection_range -= 474;
        if ((g_flight.panel_lamp_flags & kPanelLampStealth) == 0) {
          detection_range += 158;
        }
      }
      // It attacks if the player is no nearer than 512 units, and not in the
      // first 20 seconds of the flight. It makes up its mind every 64 ticks.
      if (!engage && distance_high < detection_range && distance_high >= 4 &&
          SubI16(g_game_tick, g_scene.enemy_missile_fire_start_tick) >= 0 &&
          (g_game_tick_periods_elapsed & 0x0040) != 0) {
        FighterView(entity)->ai_flags &= (uint8_t)~kAiFlagAimReady;
        entity->update_fn = kAiFighterAttackRun;
        PostPanelMessage(kPanelMessageEnemyClosing, SECONDS(1));
        engage = 1;
      }
      // Its nose was on the player in the last frame, so it fires, if it has
      // a missile left, and goes back to its patrol. It does not fire at a
      // player who is dead.
      if (!engage) {
        goto patrol;
      }
      if (g_player_alive_flag != 1) {
        goto restore_patrol;
      }
      if ((FighterView(entity)->ai_flags & kAiFlagAimReady) != 0) {
        if (FighterView(entity)->ammo != 0) {
          --FighterView(entity)->ammo;
          LaunchAiMissile(
              entity, (FighterView(entity)->ai_flags & kAiFlagRadarShot) != 0);
        }
        goto restore_patrol;
      }
      // Nearer than 256 units (1024 feet) it breaks off.
      if (distance_high == 0) {
        goto restore_patrol;
      }
      {
        int16_t heading_error;
        uint16_t abs_heading_error;
        uint16_t adjusted_distance = distance_high - 16;
        uint8_t steer_without_attack;

        // It would fire a radar-guided missile from 2534 units (1.9 miles) on
        // and an infrared one nearer than that. The subtraction wraps nearer
        // than 1024 units, which counts as too far below, so there it follows
        // the player without firing.
        if (adjusted_distance >= 82) {
          FighterView(entity)->ai_flags |= kAiFlagRadarShot;
        } else {
          FighterView(entity)->ai_flags &= (uint8_t)~kAiFlagRadarShot;
        }

        heading_error =
            SteerToward(entity, g_player.position.x.i, g_player.position.y.i,
                        g_player.position.z.i, kSteerSpeedJitterChance, 0);
        // To aim, the player must be within 3396 units (2.6 miles), inside the
        // war zone, and less than 0x7e (22 degrees) off its nose. A bug of the
        // original: the angle is not brought round to the shorter way, so when
        // due north lies between its nose and the player, a small angle looks
        // like nearly a whole turn and it does not fire.
        steer_without_attack =
            adjusted_distance >= 160 ||
            (g_flight.player_state_flags & kPlayerStateOutOfWarZone) != 0;
        abs_heading_error = heading_error < 0 ? (uint16_t)NegI16(heading_error)
                                              : (uint16_t)heading_error;
        if (!steer_without_attack && abs_heading_error < 0x7e) {
          // Below 128 units (512 feet) it breaks off.
          if (entity->pos.y.i >= -128) {
            goto restore_patrol;
          }
          if ((uint8_t)abs_heading_error < g_scene.min_attacker_bearing) {
            g_scene.min_attacker_bearing = abs_heading_error;
          }
          // Within 0x54 (15 degrees) it has a lock and flies 2 mph faster than
          // the player. Within 1 it fires on its next update.
          if (abs_heading_error < 0x54) {
            g_scene.enemy_has_lock = 1;
            if (abs_heading_error <= 1) {
              FighterView(entity)->ai_flags |= kAiFlagAimReady;
            }
            ApplyAiSpeedEnvelope(entity, (g_flight.airspeed + MPH(2)),
                                 speed_bank_probe);
          }
          continue;
        }
        // It cannot aim, so it follows at full speed, which is what 0x63.. is
        // held down to. Below 256 units (1024 feet) it breaks off instead.
        if ((int8_t)((uint16_t)entity->pos.y.i >> 8) < -1) {
          ApplyAiSpeedEnvelope(entity, 0x6300 | (uint8_t)g_player.position.x.i,
                               speed_bank_probe);
          continue;
        }
      }
    }
    // It has broken off, and goes on with its patrol at once.
  restore_patrol:
    entity->update_fn = kAiFighterPatrol;
  patrol: {
    uint16_t waypoint_offset = PatrolNav(entity)->wp_cur;
    EntityVec3Ptr waypoint = (EntityVec3Ptr)Seg3At(waypoint_offset);
    EntityPtr leader = g_scene.groups[kSceneGroupScriptedFlight].entity_list;

    // A fighter placed at an even height escorts the cruise missile, if the
    // mission has one, at full speed, instead of flying round its waypoints.
    // All four have the same bit 0, since their heights differ by 512.
    if ((waypoint->y & 1) == 0 && leader != 0) {
      ApplyAiSpeedEnvelope(entity, MPH(768), speed_bank_probe);
      (void)SteerToward(entity, leader->pos.x.i, leader->pos.y.i,
                        leader->pos.z.i, kSteerSpeedJitterChance, 0);
      continue;
    }
    // Within 4096 units (3 miles) of its waypoint it turns to the next one. As
    // the points are only 1024 units out, it changes its mind in every frame
    // until it has strayed that far.
    if ((HiU16(CalcDistanceSqToEntity(&entity->pos, waypoint->x, waypoint->y,
                                      waypoint->z)) &
         0xff00) == 0) {
      waypoint_offset += sizeof(Vec3);
      if (waypoint_offset == PatrolNav(entity)->wp_end) {
        waypoint_offset = PatrolNav(entity)->wp_base;
      }
      PatrolNav(entity)->wp_cur = waypoint_offset;
      waypoint = (EntityVec3Ptr)Seg3At(waypoint_offset);
    }
    (void)SteerToward(entity, waypoint->x, waypoint->y, waypoint->z,
                      kSteerSpeedJitterChance, 0);
  }
  }
  RebuildSpatialTree(&g_scene.groups[kSceneGroupAiFighter]);
}

void SpawnAiFighter(uint16_t index, const SceneLoadInputs *inputs) {
  InitializeAiFighter(index, inputs->game_tick, inputs->pilot_rank);
}
