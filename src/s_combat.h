// s_combat.h: Combat: the player's weapons and decoys, everything that
// flies and explodes, the enemy fighters, hits and damage, and the scripted
// movement of ground and air traffic.
//
// Cannon rounds, missiles and decoys are Entities (s_entity.h), most of them
// from the scene's pools (s_objects.h). A decoy is chaff or a flare. Each
// frame they are moved, missiles are steered at their targets, and the path
// each covered during the frame is tested against the objects it could hit. A
// hit takes hit points from its target, and a target that runs out becomes
// its damaged model or is gone. Explosions are not Entities. They are a short
// list of places, each with the time at which it goes out.
#ifndef RETAL_S_COMBAT_H
#define RETAL_S_COMBAT_H

#include <stdint.h>

#include "m_segments.h"
#include "m_value.h"
#include "s_armament.h"
#include "s_entity.h"
#include "s_objects.h"

enum {
  // The weapons, by slot. The tables at the top of s_combat.c have the same
  // order: 0 AIAAM, 1 AMRAAM, 2 AIM-9M-R, 3 ASRAAM, 4 Backwinder 9X,
  // 5 Maverick, 6 CSW, 7 MRASM, 8 ASALM, 9 the cannon. 0..4 are the
  // air-to-air missiles and 5..8 the air-to-ground weapons.
  kCombatWeaponCount = 10,
  kWeaponSlotBackwinder = 4,  // fires backwards
  // The cannon. Before a flight this place in the loadout counts the fuel pods.
  kWeaponSlotCannon = kArmamentPodOrCannonSlot,
  // The cannon has four rounds in flight at most, each a fixed Entity
  // (kSceneCannonRoundEntities). Bit 7 of a round's flags is set while it is
  // ready to fire and clear while it flies.
  kCombatCannonSlotCount = 4,
  kCannonRoundReady = 0x80,
  // Bit 6 of a scene Entity's flags: it is waiting in the queue of area
  // damage.
  kEntityFlagDamageQueued = 0x40,
  // How many of the player's missiles fly at once, except in head to head,
  // and how many decoys of each kind there are.
  kCombatPlayerMissileCount = 8,
  kCombatDecoyCount = 9,
  kCombatExplosionCount = 8,  // one place is always free, so 7 at a time
  // In place of an explosion's flags: keep those that the last explosion in
  // the same place of the list had.
  kCombatExplosionKeepFlags = 0xfe
};

// How a missile fired at the player is guided. Every SAM is by radar.
enum {
  kIncomingInfrared = 0x0a,
  kIncomingRadarGuided = 0x0c
};

// What a weapon can lock on to (CombatWeaponTargetKind).
enum TargetKind {
  kTargetKindAir = 0,     // enemy fighters and cruise missiles
  kTargetKindGround = 1,  // the classes of kGroundTargetClass
  kTargetKindCannon = 2,  // nothing: the cannon keeps no lock
  kTargetKindNone = 3     // nothing: the CSW does not even search
};

// An explosion's size, in bits 0..1 of its flags. A smaller one is drawn, and
// is heard, as if it were farther away than it is.
enum BlastSize {
  kBlastSizeNear = 0,        // full size
  kBlastSizeCannon = 1,      // a cannon round: drawn at 2 times, heard at 1.4
  kBlastSizeSmallerBit = 2,  // added to the one before it, smaller still; by
                             // itself it does nothing
  kBlastSizeScripted = 3     // a shell burst by a script: heard at 2.8 times
};

// Area damage is what a CSW does to every vehicle near its impact. It is not
// dealt at once: the vehicles are queued, and blow up one after another. The
// queue is a ring of twenty entries at a fixed place in Seg3, just before the
// arena of Entities. It is empty when both cursors are equal, so it holds
// nineteen.
enum {
  kAreaDamageRingStart = 0x0f8e,
  kAreaDamageRingEnd = kSceneEntityPoolStart
};

// One queued object. The place and the layout of the ring must stay as they
// are, because a bug of the original clears a bit 0x32 bytes past the write
// cursor, and that has to hit the same bytes (QueueAreaDamage). (structs.inc
// AreaDamageEntry.) The original has the address of the group here, not its
// number.
#pragma pack(push, 1)
typedef struct AreaDamageEntry {
  int16_t damage_strength;
  EntityLink node;         // the object to damage
  uint16_t spatial_group;  // the group it is in
} AreaDamageEntry;
#pragma pack(pop)
typedef AreaDamageEntry *AreaDamageEntryPtr;

// port-only: name the ring's first entry and the address one past its
//   last as entries, without allocating state. (07object.inc
//   AreaDamageRingStart, AreaDamageRingEnd.)
static inline AreaDamageEntryPtr AreaDamageRingStart(void) {
  return (AreaDamageEntryPtr)Seg3At(kAreaDamageRingStart);
}

static inline AreaDamageEntryPtr AreaDamageRingEnd(void) {
  return (AreaDamageEntryPtr)Seg3At(kAreaDamageRingEnd);
}

// The animation scripts: byte-code programs that move convoys, trains, tanks
// and cruise missiles along their routes (kAnimScripts in s_combat.c). An
// Entity names its script by the address it has in the original, so these are
// those addresses.
enum {
  kAnimScriptBase = 0x48b7,
  kCruiseMissileRouteSaviour = 0x48b7,
  kCruiseMissileRouteAbyss = 0x490c,
  kConvoyRouteHeat = 0x496a,
  kSquareRoute = 0x49bc,
  kEnemyTankBattleRoute0 = 0x49d0,
  kFriendlyTankBattleRoute1 = 0x49e4,
  kEnemyTankBattleRoute1 = 0x4a02,
  kFriendlyTankBattleRoute2 = 0x4a20,
  kEnemyTankBattleRoute2 = 0x4a3e,
  kFriendlyTankBattleRoute3 = 0x4a5c,
  kEnemyTankBattleRoute3 = 0x4a9c,
  kEnemyTankBattleRoute4 = 0x4adc,
  kFriendlyTankBattleRoute4 = 0x4b6c,
  kEnemyTankBattleRoute5 = 0x4bfc,
  kFriendlyTankBattleRoute5 = 0x4c37,
  kTrainRun = 0x4c72,
  kTrainRunTestRange = 0x4c7c,
  kConvoyRouteTitan = 0x4c86,
  kConvoyRouteLizard = 0x4cb2,
  kConvoyRouteLimelight = 0x4d0b,
  kConvoyRouteRed = 0x4d13,
  kConvoyRouteTestRange = 0x4d1c,
  kAnimScriptEnd = 0x4d57
};

typedef struct CombatExplosion {
  FpVec3 position;
  uint16_t expiry_tick;  // the clock time at which it ends
  uint8_t active;
  uint8_t flags;  // enum BlastSize in bits 0..1
} CombatExplosion;

typedef struct CombatState {
  // The stores the aircraft still carries.
  ArmamentLoadout loadout;
  // The explosions, a ring that is filled at one cursor and emptied at the
  // other.
  CombatExplosion explosions[kCombatExplosionCount];
  uint8_t selected_weapon;
  // Nonzero if firing uses ammunition up (IsAmmoLimited).
  uint8_t finite_ammo;
  uint8_t chaff_remaining;
  uint8_t flare_remaining;
  // How far to the side the next missile leaves the aircraft, in half units.
  // Its sign changes with every launch from a wing.
  int16_t launch_lateral_offset;
  // The Entity the player has locked on to, or 0.
  EntityPtr active_target;
  // The missile camera on the centre MFD shows static until the first tick.
  // Once the missile is gone it shows static until the second, half a second
  // after the last picture, and then TRACKING LOST.
  uint16_t missile_cam_static_until_tick;
  uint16_t missile_cam_tracking_lost_tick;
  // The score earned so far in the flight. It can be negative.
  int32_t score_delta;
  uint8_t explosion_write_cursor;
  uint8_t explosion_read_cursor;
  uint16_t mission_kills;  // enemy fighters that have hit the ground
  // An aircraft with critical damage or on fire: when it next bursts, and
  // when critical damage becomes the failure of every system
  // (CombatUpdatePlayerDamage).
  uint16_t next_hud_glitch_tick;
  uint16_t total_failure_deadline_tick;
  // How long the lamps for a missile launch and an enemy lock stay lit.
  uint16_t launch_lamp_hold_until_tick;
  uint16_t lock_lamp_hold_until_tick;
  // Nonzero when a missile has just been launched at the player. In head to
  // head the link sets and clears it (s_link.c).
  uint8_t missile_launch_alert;
  // Head to head: 1 if the player's missile has just made a wreck of a class
  // that counts (kGroundTargetClass). Cleared before each missile's hit test.
  // (Smc_HitClassScores, d1a5.)
  uint8_t hit_class_scores;
  // How the missile just launched at the player is guided: one of the
  // kIncoming values. The flight's panel message goes by it.
  // (Smc_IncomingMissileMessage, f1f4.)
  uint8_t incoming_missile_message;
  // The cursors of the area damage queue.
  AreaDamageEntryPtr area_damage_write;
  AreaDamageEntryPtr area_damage_read;
} CombatState;

extern CombatState g_combat;

// Starting a flight.

// Sets combat up for a flight: the loadout, and the player's missiles and
// decoys, carved out of the scene's arena. The scene must have been loaded
// before. In head to head the link's speed (`comms_baud_rate_index`) decides
// how many missiles the player can have in flight at once.
void CombatInitialize(const ArmamentLoadout *loadout, uint16_t finite_ammo,
                      uint16_t cannon_ammo_tens, uint16_t mission_id,
                      uint16_t comms_baud_rate_index);

// Whether weapons run out during this flight. They do in a campaign mission
// for any pilot above rank 0, unless the cheat is on.
uint8_t IsAmmoLimited(uint8_t mission_id, uint8_t pilot_rank);

// Head to head: gives a new life its decoys and loadout, no damage, no alerts
// and no score. What is in the air, and the target lock, are kept.
void CombatRestart(const ArmamentLoadout *loadout, uint8_t finite_ammo,
                   uint16_t cannon_ammo_tens);

// Sets up an enemy fighter that the scene has just created, for the dispatch
// table (s_objects.h).
void SpawnAiFighter(uint16_t index, const SceneLoadInputs *inputs);

// The player's weapons.

// Selects the next weapon that is not used up, or the one in a slot. Both
// drop the target lock, but choosing an empty slot does nothing.
void CombatCycleWeapon(void);
void CombatSelectWeapon(uint16_t weapon_slot);
// Fires the selected weapon, if there is one left and an Entity free for it.
void CombatFireSelectedWeapon(void);
// Drops a decoy, if one is left. It draws off one missile that is chasing the
// player: chaff a radar-guided one and also one SAM, a flare an infrared one.
void CombatReleaseChaff(void);
void CombatReleaseFlare(void);

// The range of the selected weapon, as the HUD marks it, in units of
// Entity.view, which are eight feet. It keeps no weapon from being fired. And
// the kind of target the weapon is for, a kTargetKind value.
uint16_t CombatWeaponMaxRange(void);
uint8_t CombatWeaponTargetKind(void);

// Target lock.

// Keeps or drops the target lock for one frame, or looks for a target if
// there is none. It goes by what was drawn last, so it must run after the
// main view is drawn. After ejecting there is no lock.
void CombatAcquireTarget(void);

// The T key: looks for a target afresh, even with one locked. The search is
// the same each time, so the key does not step from one target to the next,
// and it loses the lock when it finds nothing. With the CSW it does nothing.
// With the cannon it finds a ground target, which the next
// CombatAcquireTarget drops.
void CombatChangeTargetLock(void);
void CombatClearTargetLock(void);

// The locked target, or 0.
ConstEntityPtr CombatActiveTarget(void);

// The frame's steps, in the order the flight loop runs them.

// Moves everything that has an animation script, then rebuilds the trees of
// the groups concerned.
void TickAnimatedGroups(void);

// Moves the cannon rounds, missiles and decoys, steers the missiles, and
// rebuilds their trees. The enemy's missiles turn half as fast while the
// player's ECM is on.
void CombatIntegrate(void);

// Lets one SAM launcher near the player fire, at most once in every 128 ticks
// (1.3 seconds). It need not be the nearest: the order of the launchers'
// search tree decides.
void TryLaunchSam(void);

// Finds what the player's cannon rounds and missiles have hit since the last
// frame, and damages it. In head to head a missile's hit is also reported to
// the opponent.
void CombatResolveHits(void);

// Not used here: a frame of CombatIntegrate and CombatResolveHits. retal-c's
// tests call it; the game calls those two itself. It sets the mission to Zulu
// Alert, so that no hit is reported to a head-to-head opponent.
void CombatUpdate(void);

// Tests the player's own aircraft against the enemy's missiles and the
// scene's objects. A missile, or an enemy fighter, makes an explosion and
// damages systems at random. Flying into anything else also ends the flight.
// Not to be called when the player is dead or outside the war zone.
void CombatCheckPlayerCollision(void);

// Goes on with a damaged aircraft: bursts and FIRE lamps while it burns, and
// in the end the failure of every system. It must run after
// FlightModelUpdateDamage, which posts the message for the damage as it was
// before.
void CombatUpdatePlayerDamage(void);

// Lights the lamps that warn of a missile launch and of an enemy's lock. It
// uses up missile_launch_alert, so whoever reads that must do so before.
void CombatUpdateThreatLamps(void);

// Flies the enemy fighters for one frame (SceneUpdateAiFighters, s_local.h).
void CombatUpdateAiFighters(int8_t speed_bank_probe);

// Fires a fighter's missile at the player, guided by radar if `radar_shot`
// and by infrared otherwise. Does nothing if no missile is free.
void LaunchAiMissile(ConstEntityPtr fighter, uint8_t radar_shot);

// Blows up the vehicle that has been longest in the queue of area damage,
// one every 16 ticks.
void ApplyQueuedAreaDamage(void);

// Explosions and sound.

// Starts an explosion, silently. `flags` is its size, enum BlastSize, or
// kCombatExplosionKeepFlags.
void CombatSpawnExplosion(const FpVec3 *position, uint8_t flags);

// The same at an Entity, then with a blast that is quieter the farther it is
// from the camera, and then with the blast at the player's aircraft.
void SpawnExplosionAtEntity(EntityPtr node);
void PlayBlastSfxAndSpawnExplosion(EntityPtr node);
void SpawnExplosionAtPlayer(void);

// Keeps the attack tone going while a fighter is attacking. It beeps faster
// the more closely the best-aimed one points at the player. It is silent
// after ejecting, and gives way to blasts and to more important cues.
void CombatUpdateAttackTone(void);

// Keeps the engine sound in step with the flight. There is one from inside
// the cockpit, another from outside, and a third when the camera is outside
// an idling aircraft, or on the parachute, and above 80 units (320 feet). The
// pitch follows thrust and g-load. It plays only when `flight_options` asks
// for all sounds, and never cuts a blast short.
void UpdateEngineSound(uint8_t flight_options);

// Animation scripts.

// Gives an Entity the script at `script`, one of the addresses above. The
// Entity's present place becomes the script's home, and the first step starts
// at `game_tick`.
void InstallAnimScript(EntityPtr entity, uint16_t script, uint16_t game_tick);

#endif  // RETAL_S_COMBAT_H
