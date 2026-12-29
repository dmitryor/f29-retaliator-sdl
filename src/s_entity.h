// s_entity.h: The Entity record and the model descriptor: the two layouts
// the whole game shares.
//
// Everything in the world is an Entity: aircraft, missiles, cannon rounds,
// buildings, vehicles, clouds. Entities live in the Seg3 region and refer to
// one another by 16-bit offsets within it. An Entity names its shape by the
// offset of a ModelDescriptor in the Seg2 region, where the geometry is
// loaded. Explosions are not Entities, except in the frame's drawing
// (s_combat.h).
//
// An Entity is only as long as its kind needs, so code must not touch the
// fields past the size it was carved with (s_objects.h kScene...EntitySize).
// The longest have a 16-byte tail that means one thing for a guided missile,
// another for an enemy fighter and a third for an object moved by an
// animation script.
//
// Both records keep the original's packed layouts (structs.inc), which
// s_entity.c checks at compile time.
#ifndef RETAL_S_ENTITY_H
#define RETAL_S_ENTITY_H

#include <stdint.h>

#include "m_math.h"
#include "retal.h"
#include "m_segments.h"
#include "m_value.h"

// A speed in mph, on the scale of Entity.speed and of the player's airspeed.
#define MPH(mph) ((mph) * 8)

enum {
  // The size of an Entity up to and including a given field.
  kEntityPrefixSize = 0x33,  // `flags`: scenery
  kEntityStaticSize = 0x51,  // `old_pos`: a cannon round
  kEntityGuidedSize = 0x5c,  // the missile's or the script's tail
  kEntityFullSize = 0x61,    // everything: an enemy fighter
  kModelLodCount = 4,
  kModelDescriptorSize = 0x24,
  kProjectedVertexSize = 6
};

// What an enemy fighter is doing, as stored in Entity.update_fn. The numbers
// are the addresses of the original's routines for each state. Here they are
// only compared, never called.
enum {
  kAiFighterShotDown = 0x3664,  // just hit; the fall is not set up yet
  kAiFighterFalling = 0x3695,   // diving at its crash point
  kAiFighterPatrol = 0x36d9,    // flying round its waypoints
  kAiFighterAttackRun = 0x377f  // turning on the player to fire
};

// Entity classes (Entity.obj_class): those that the code or a mission's
// objectives ask for. A class says what kind of thing an Entity is, and comes
// from its model's descriptor. (equates.inc EntityClass_*.)
enum {
  // The enemy fighters. They must stay adjacent, since one range test covers
  // both.
  kEntityClassMig29 = 0x52,
  kEntityClassSu27 = 0x53,
  // The two sides of the tank battle.
  kEntityClassEnemyTank = 0x54,
  kEntityClassFriendlyTank = 0x55,
  // The cruise missile of Saviour and the first Abyss, on a scripted route.
  kEntityClassCruiseMissile = 0x96,

  kEntityClassTrussBridge = 0x08,
  kEntityClassCoolingTower = 0x0d,
  kEntityClassPowerStation = 0x17,
  kEntityClassFactory = 0x18,
  kEntityClassArchBridge = 0x23,
  kEntityClassLandingCraft = 0x28,
  kEntityClassEnemyCarrier = 0x29,
  kEntityClassRunway = 0x2a,  // only an MRASM harms one
  kEntityClassStorageTank = 0x2e,
  kEntityClassRadarStation = 0x30,
  kEntityClassSamSite = 0x3f,  // the building, not what fires
  kEntityClassWarship = 0x45,
  kEntityClassSuperTanker = 0x56,
  // The cars of a train. Only the locomotive counts for an objective.
  kEntityClassTrainCar1 = 0x5a,
  kEntityClassTrainCar2 = 0x5b,
  kEntityClassTrainCar3 = 0x5c,
  kEntityClassTrainCar4 = 0x5d,
  kEntityClassTrainCar5 = 0x5e,
  kEntityClassLocomotive = 0x5f,
  kEntityClassTruck = 0x60,
  kEntityClassCanvasTarget = 0x61,
  kEntityClassCommandCentre = 0x62,
  kEntityClassSamLaunch = 0x64,  // a SAM ready to go, which becomes the missile
  kEntityClassShortArchBridge = 0x68
};

enum {
  // What the ten weapon slots fire: slot n has the first of these plus n.
  // CSW, MRASM and ASALM have an impact pattern of their own
  // (DispatchImpactByClass).
  kEntityClassAiaam = 0x03e8,
  kEntityClassAmraam = 0x03e9,  // also the enemy's radar-guided missile
  kEntityClassAim9 = 0x03ea,
  kEntityClassAsraam = 0x03eb,  // also the enemy's infrared missile
  kEntityClassBackwinder = 0x03ec,
  kEntityClassMaverick = 0x03ed,
  kEntityClassCsw = 0x03ee,
  kEntityClassMrasm = 0x03ef,
  kEntityClassAsalm = 0x03f0,
  kEntityClassCannonRound = 0x03f1
};

// The bits of an enemy fighter's `ai_flags`. (structs.inc AiFlag_*.)
enum {
  // The player has launched a missile at it, so it may drop decoys.
  kAiFlagMissileInbound = 0x01,
  // Its last decoy was chaff, so the next is a flare. They alternate.
  kAiFlagDecoyPhase = 0x02,
  // Its nose is on the player: it fires on its next update.
  kAiFlagAimReady = 0x04,
  // The player is far enough off for a radar-guided missile. Clear means an
  // infrared one.
  kAiFlagRadarShot = 0x08
};

typedef struct Entity Entity;

// Entity records live in Seg3 at their original offsets, packed at their
// original sizes (0x33, 0x51, 0x5c, 0x61 bytes) one after another, and link
// to one another by Seg3 offset: structs.inc EntityPtr is a 16-bit word.
// The game compares those words as addresses (missile guidance tests
// its target link against 0C00h, the player's node), so the links stay words
// and code holds an EntityPtr, a real address into g_seg3. No entity lives
// at Seg3:0000, so link 0 and the null EntityPtr both mean "none".
typedef Entity *EntityPtr;
typedef const Entity *ConstEntityPtr;
typedef uint16_t EntityLink;

static inline EntityPtr EntityAt(EntityLink link) {
  return link != 0 ? (EntityPtr)Seg3At(link) : (EntityPtr)0;
}

static inline EntityLink EntityLinkOf(ConstEntityPtr entity) {
  return entity != 0 ? Seg3Offset(entity) : 0;
}

// Entity.draw_fn: the original stores the CS offset of the routine
// DrawPassTree calls (3381). The port stores which of the scene's draw
// routines it is (r_render3d.c SceneDrawEntity dispatches on it).
typedef uint16_t EntityDrawFn;

enum EntityDrawKind {
  kEntityDrawNone = 0,
  kEntityDrawDirect,
  kEntityDrawOriented,
  kEntityDrawPlanarOriented,
  kEntityDrawExplosion
};

#pragma pack(push, 1)

// Converts a 16.16 position to a signed value with 8 fraction bits by
// dropping the low fraction byte: the precision the projection's divide
// works at.
static inline int32_t Fp16_16ToSigned24(uint32_t bits) {
  return SarI32_8(bits);
}

// The tail of an Entity that steers itself, a missile or an enemy fighter:
// the parts of its three angles that are too fine for the Entity's own
// fields, and how hard it may bank. (structs.inc, Entity +0x51..0x57.)
typedef struct EntitySteerView {
  uint16_t pitch_idx_frac;   // fraction below pitch_idx
  uint16_t heading_idx_x32;  // heading_idx at 32 times its precision
  uint16_t roll_idx_frac;    // fraction below roll_idx
  // Half the steepest bank it turns with: 0xff allows 90 degrees and 0x34
  // allows 18. The steering changes it as it goes (SteerAndRotateEntity).
  uint8_t turn_limit;
} EntitySteerView;

// A guided missile's tail: the steering, then what it homes on and when. In
// structs.inc this name covers only the last two fields, at Entity
// +0x58..0x5b.
typedef struct EntityMissileNav {
  EntitySteerView steering;
  EntityLink target_node;  // what it homes on, or 0 to fly straight
  uint16_t steer_tick;     // it flies straight until the clock passes this
} EntityMissileNav;

// A patrolling fighter's route: four points in the world that it flies round
// for ever, given by their offsets in Seg3. (structs.inc, Entity
// +0x58..0x5d.)
typedef struct EntityPatrolNav {
  uint16_t wp_base;  // the first
  uint16_t wp_end;   // one past the last, where the route starts again
  uint16_t wp_cur;   // the one it is flying to
} EntityPatrolNav;

// The point on the ground that a fighter which has been shot down dives at.
// (structs.inc, Entity +0x58..0x5b.)
typedef struct EntityCrashNav {
  int16_t crash_x;
  int16_t crash_z;
} EntityCrashNav;

// An enemy fighter's tail. (structs.inc, Entity +0x51..0x60.)
typedef struct EntityFighterView {
  EntitySteerView steering;
  // The same bytes serve two purposes, and the fighter's state says which:
  // `crash` once it is falling, `patrol` before that.
  union {
    EntityPatrolNav patrol;
    EntityCrashNav crash;
  } navigation;
  // How many more decoys it may drop at the missile that is after it. It
  // starts at ten, and a try counts even when no decoy is free. At 0 the
  // fighter gives up and the count is ten again.
  uint8_t decoys_left;
  uint8_t ai_flags;  // kAiFlag bits
  uint8_t ammo;      // missiles left
} EntityFighterView;

// The tail of an Entity moved by an animation script, a small byte-code
// program (s_combat.c). The script's address is in Entity.update_fn.
// (structs.inc, Entity +0x51..0x5b.)
typedef struct EntityAnimView {
  uint8_t anim_pc;       // the next instruction, from the script start
  int16_t anim_dest;     // the x or z at which the current move ends
  uint8_t anim_loop_n;   // repeats left of the current loop
  uint8_t anim_loop_pc;  // the instruction the loop returns to
  int16_t home_x;        // where it started; moves are relative to it
  int16_t home_y;
  int16_t home_z;
} EntityAnimView;

// The tail's storage. Code reaches it through the macros below, SteerView
// and the rest.
typedef union EntityTail {
  EntitySteerView steering;
  EntityMissileNav missile;
  EntityFighterView fighter;
  EntityAnimView script;
  uint8_t raw[0x10];
} EntityTail;

struct Entity {
  // The next Entity in the list this one is on: a group's, or a pool's free
  // or active list.
  EntityLink next;
  // What the frame's drawing order goes by: the greater, the farther away,
  // and the sooner drawn.
  uint16_t sort_key;
  // Its children in its group's search tree. The tree splits the ground on x
  // at one level and on z at the next: the Entities at a lower or equal
  // position are under tree_low, those at a higher one under tree_high.
  EntityLink tree_low;
  EntityLink tree_high;
  // Its links in the tree of what to draw this frame: under first_child what
  // is farther than this one, along next_sibling what is not.
  EntityLink next_sibling;
  EntityLink first_child;
  FpVec3 pos;  // place in the world
  // Place as the camera sees it: x to the right, z ahead, y down. It is at
  // half scale, so one of these units is eight feet.
  FpVec3 view;
  Angle pitch_idx;  // its three angles
  Angle heading_idx;
  Angle roll_idx;
  // The Seg2 offset of its ModelDescriptor, or 0 for none.
  uint16_t model_desc;
  EntityDrawFn draw_fn;
  // What it can still take, at first its model's `strength`. A hit takes off
  // the strength of whatever hit it. At 0 or below it changes to its damaged
  // model or is gone (SceneApplyDamage). A negative value left in place marks
  // a wreck that no longer takes damage.
  int16_t hit_points;
  uint16_t obj_class;  // what kind of thing it is (kEntityClass...)
  // Bits whose meaning depends on the kind of Entity. For a mesh the low ones
  // switch optional parts on, such as an aircraft's landing gear. Bit 6 is
  // kEntityFlagDamageQueued and bit 7, on a cannon round, kCannonRoundReady
  // (s_combat.h).
  uint8_t flags;
  // --- kEntityPrefixSize ends here ---
  // The clock time of its next event: when it disappears, or when the timed
  // step of its animation script ends.
  uint16_t expiry_tick;
  Mat3 rot;  // orientation
  // Speed along rot.forward, on the scale of the player's airspeed, 8 to the
  // mph. It covers speed / 512 units in a tick. An animation script keeps two
  // speeds of its own here instead, one in each byte (StepEntityAnimation).
  int16_t speed;
  // An enemy fighter's state (kAiFighter...), or the address of an animation
  // script.
  uint16_t update_fn;
  // Where it was on the previous frame, in whole units. The hit tests sweep
  // from here to its present place.
  Vec3 old_pos;
  // --- kEntityStaticSize ends here ---
  EntityTail tail;
};

// Each view below names the tail as one kind of Entity sees it, borrowing a
// domain view of the packed Seg3 record's tail. structs.inc declares the
// views and its code reads their fields directly; the accessors are the
// port's way to name the view at a site. They are macros used with `->`,
// as in retal-c.
#define SteerView(entity) (&(entity)->tail.steering)

#define MissileNav(entity) (&(entity)->tail.missile)

#define FighterView(entity) (&(entity)->tail.fighter)

#define PatrolNav(entity) (&(entity)->tail.fighter.navigation.patrol)

#define CrashNav(entity) (&(entity)->tail.fighter.navigation.crash)

#define AnimView(entity) (&(entity)->tail.script)

// The player's own Entity is at a fixed place in Seg3. (equates.inc
// PlayerEntityBase.)
enum {
  kPlayerEntityBase = 0x0c00
};

// port-only: name the original fixed player identity without allocating state.
static inline EntityPtr PlayerEntity(void) {
  return EntityAt(kPlayerEntityBase);
}

// One level of detail of a model: a mesh, and how far off it is used.
typedef struct ModelLodEntry {
  // It is drawn while the depth is above this. What counts as the depth
  // depends on the detail setting (r_render3d.h, GeometrySelectLod).
  int16_t threshold;
  uint16_t data_offset;  // from the start of this entry to its mesh
} ModelLodEntry;

// A model: how one kind of object looks at each distance, and its properties
// as a target. Far away it is a dot, and closer one of four meshes. The two
// dot records are three bytes each, which is why the layout is packed.
typedef struct ModelDescriptor {
  // With that depth above the first threshold it is a single pixel of the
  // first colour, and above the second a dot of 2 x 2.
  int16_t dot1_threshold;
  uint8_t dot1_pixel;
  int16_t dot2_threshold;
  uint8_t dot2_pixel;
  // The meshes, from the coarsest to the most detailed. The last one is drawn
  // whenever the others are not, so its threshold serves another purpose: it
  // is the model's radius, by which the Entity is found to be in view or not.
  ModelLodEntry lod[kModelLodCount];
  // Half the size of the box that collisions are tested against, along each
  // axis of the world. With an extent_y of 0 the object is flat and nothing
  // collides with it, except an MRASM with a runway.
  int16_t extent_x;
  int16_t extent_y;
  int16_t extent_z;
  // The class of an Entity that starts with this model. A model that only
  // replaces another has its own number here instead, coded as in
  // damage_stage.
  uint16_t obj_class;
  int16_t damage_score;  // added to the score when it is destroyed; may be < 0
  int16_t strength;      // hit points, and also the damage it does by hitting
  // The model that takes this one's place when its hit points run out: the
  // number of that model with every bit inverted. With bit 15 clear there is
  // none. With bit 14 clear the Entity keeps its height, and otherwise it is
  // put on the ground.
  uint16_t damage_stage;
} ModelDescriptor;

// A vertex after projection: screen x and y, and depth.
typedef Vec3 ProjectedVertex;

// A pointer to a ModelDescriptor in the Seg2 region. An Entity holds only its
// 16-bit offset, the handle, in which 0 means none. Offset 0 is a real address,
// though, so test the handle and not the pointer that ModelDescriptorAt gives.
typedef ModelDescriptor *ModelDescriptorPtr;
typedef const ModelDescriptor *ConstModelDescriptorPtr;

static inline ModelDescriptorPtr ModelDescriptorAt(uint16_t handle) {
  return (ModelDescriptorPtr)Seg2At(handle);
}

static inline uint16_t ModelDescriptorHandle(ConstModelDescriptorPtr model) {
  return (uint16_t)((const uint8_t *)model - g_seg2);
}

// The loaded geometry the renderer reads: the Seg2 region.
typedef struct GeometryView {
  const uint8_t *bytes;
  uint16_t length;
} GeometryView;

#pragma pack(pop)

#endif  // RETAL_S_ENTITY_H
