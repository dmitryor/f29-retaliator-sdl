// s_local.h: What the simulation files share with one another and with
// nothing outside the simulation: damage and decoys, the head-to-head
// target, the scene's lists, trees and pools as combat and the head-to-head
// link change them, and the geometry and steering of Entities.
#ifndef RETAL_S_LOCAL_H
#define RETAL_S_LOCAL_H

#include <stdint.h>

#include "retal.h"
#include "m_value.h"
#include "s_entity.h"
#include "s_objects.h"

// Combat.

// Releases a decoy from an enemy aircraft, chaff if `chaff` is nonzero and a
// flare otherwise. The first missile of the list `lure` that is chasing the
// aircraft chases the decoy from then on.
void DropDecoyFromAircraft(EntityPtr aircraft, uint16_t chaff, EntityPtr lure);

// Shows and does what a weapon does where it hit, by its class. Each plays
// its blast.
//   CSW     damages every enemy tank, vehicle and train up to 1000 units
//           (4000 feet) away along each axis. If there is none it makes five
//           explosions instead.
//   MRASM   makes a line of seven explosions from south to north.
//   ASALM   makes a ring of eight.
//   others  make one explosion.
// Only the CSW does damage here. A missile's own hit does the rest.
void DispatchImpactByClass(EntityPtr weapon, uint16_t object_class);

// Knocks out one of the cockpit's three MFDs, each as likely as the others,
// three times in eight. Draws one random number every time.
void FailRandomMfd(void);

// Takes `damage` from an Entity's hit points. When they run out the Entity
// becomes a wreck or is gone, and the score is counted. `source_group` is the
// group the Entity is in.
void SceneApplyDamage(EntityPtr entity, SceneSpatialGroup *source_group,
                      int16_t damage);

// Flies every enemy fighter for one frame. `speed_bank_probe` stands for a
// byte that the original reads by mistake and is 0 in flight
// (ApplyAiSpeedEnvelope).
void SceneUpdateAiFighters(int8_t speed_bank_probe);

// Head to head: turns the player missile that has just hit `hit` into a
// report for the opponent, and scores the hit.
void ReportMissileHitToPeer(EntityPtr missile, EntityPtr hit,
                            int16_t damage_strength);

// The head-to-head target: the object both players are trying to destroy, as
// its class and position. It is part of the script of the head-to-head
// mission's objective, so setting it rewrites that script.
uint16_t MissionHeadToHeadTargetX(void);
uint16_t MissionHeadToHeadTargetZ(void);
void MissionSetHeadToHeadTarget(uint16_t object_class, uint16_t x, uint16_t z);

// Lists, trees and pools.

// Takes an Entity from a pool's free list, puts it at the head of the pool's
// active list and returns it, or 0 if none is free. So the active list runs
// from the newest to the oldest.
EntityPtr ActivatePoolEntity(SceneEntityPool *pool);

// Moves an Entity from one list to the head of another. The rest keep their
// order. Returns the Entity that followed it, so that a loop over the list
// can go on.
EntityPtr MoveEntityToList(EntityPtr *active_list, EntityPtr *destination,
                           EntityPtr entity);

// Puts an Entity of a pool's active list back on its free list. Returns the
// Entity that followed it.
EntityPtr RetirePoolEntity(SceneEntityPool *pool, EntityPtr entity);

// Carves `count` Entities of `node_size` bytes from the arena onto a pool's
// free list.
void SceneAllocatePoolNodes(SceneEntityPool *pool, uint8_t count,
                            uint16_t node_size);

// Adds one Entity to a search tree. The tree is never rebalanced, so its
// shape, and the order in which a walk meets the Entities, depend on the
// order they were added in.
void InsertEntityIntoSpatialTree(EntityPtr *root, EntityPtr inserted);

// Rebuilds a group's search tree from its list. Groups whose Entities move
// are rebuilt every frame.
void RebuildSpatialTree(SceneSpatialGroup *group);

// Removes an Entity from a group's list. Returns nonzero if it was found.
uint8_t UnlinkFromGroup(SceneSpatialGroup *group, EntityPtr entity);

// Counts an Entity's class as destroyed, takes it out of `source`, or out of
// the wrecks if it was one already, and puts it on `destination`. Returns the
// group it was in, whose tree the caller must rebuild.
SceneSpatialGroup *MoveDestroyedEntity(EntityPtr entity,
                                       SceneSpatialGroup *source,
                                       EntityPtr *destination);

// The same, to the list of what has been destroyed and to the wrecks. These
// two do rebuild the trees.
void TransferToDestroyed(EntityPtr entity, SceneSpatialGroup *source_group);
void TransferToWreckGroup(EntityPtr entity, SceneSpatialGroup *source_group);

// The scene's record of an Entity created from mission data, or 0.
SceneEntityRecord *SceneRecordForEntity(EntityPtr entity);

// The model of the weapon in weapon slot `weapon_slot`.
const SceneModelRef *SceneWeaponModel(uint16_t weapon_slot);

// Geometry.

// Finds the pitch and heading from an Entity toward a point. A positive pitch
// points down. The pitch is only near, because it takes the larger of the two
// horizontal distances for the whole of it. Differences of more than 32767
// units wrap, so a far point can appear on the wrong side.
void ComputeEntityDirectionAnglesToPoint(ConstEntityPtr entity,
                                         WorldCoordinate point_x,
                                         WorldCoordinate point_y,
                                         WorldCoordinate point_z, Angle *pitch,
                                         Angle *heading);

// The square of the distance from `position` to the point (x, y, z), each
// difference wrapping at 16 bits. Most callers compare only its high word: a
// high word of n is a distance of 256 times the square root of n units.
uint32_t CalcDistanceSqToEntity(const FpVec3 *position, int16_t x, int16_t y,
                                int16_t z);

// The square of the distance from `position` to the player.
uint32_t PlayerDistanceSquared(const FpVec3 *position);

// Motion.

// Moves an Entity along its nose, first saving its whole-unit position in
// old_pos. A `velocity` of 2 is one unit. It is taken as signed.
void IntegrateEntityPosition(EntityPtr entity, uint16_t velocity);

// Moves an Entity by its speed over the frame's time.
void MoveEntityForFrame(EntityPtr entity);

// Sets how the steering below goes about its random changes of speed and
// bank: their chance in 256, the clock's periods that have just turned, and
// the pilot's rank. The settings stay until the next call, so whatever steers
// next inherits them.
void SetSteeringJitter(uint16_t chance, uint16_t game_tick_periods_elapsed,
                       uint16_t pilot_rank);

// Steers an Entity for one frame. It pitches toward `pitch_error`, banks
// toward `heading_error` the short way round, and turns as far as its bank
// makes it, doubled for each step of `heading_shift`. Returns nonzero if the
// bank it wanted was more than its turn limit allows. The Entity's position
// does not change, and the caller moves it afterwards.
//
// A limited turn also draws one random number every 128 ticks, even when the
// chance set above is 0. A turn that is not limited never draws.
uint8_t SteerAndRotateEntity(EntityPtr entity, uint16_t pitch_error,
                             uint16_t heading_error, uint16_t heading_shift);

#endif  // RETAL_S_LOCAL_H
