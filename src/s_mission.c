// s_mission.c: Mission objectives (s_mission.h): the script of each mission,
// and the interpreter that tests one.
//
// To change what a mission asks for, edit its script below. All its conditions
// have to hold.

#include "s_mission.h"

#include "m_math.h"
#include "s_entity.h"
#include "s_objects.h"
#include "s_local.h"
#include "s_sortie.h"

// The low and the high byte of a word.
#define LE16_LO(value) ((uint8_t)((value) & 0xff))
#define LE16_HI(value) ((uint8_t)(((value) >> 8) & 0xff))

// The lines of a script. The first byte of each says what kind it is.

// At least `count` objects of the class have been destroyed, wherever they
// were. `count` is at most 127, because the bytes above that are other kinds of
// line.
#define KILLED(count, object_class) \
  (count), LE16_LO(object_class), LE16_HI(object_class)

// No object of the class is left.
#define NONE_LEFT(object_class) \
  0xfe, LE16_LO(object_class), LE16_HI(object_class)

// The object of the class that stands at (x, z) has been destroyed. The place
// has to be the one in the theatre's scene, to the unit.
#define DESTROYED_AT(object_class, x, z)                          \
  0xfd, LE16_LO(object_class), LE16_HI(object_class), LE16_LO(x), \
      LE16_HI(x), LE16_LO(z), LE16_HI(z)

// The end: what the mission is worth, before the debrief scales it by the
// pilot's rank.
#define SCORE(code) 0xff, (code)

// The scripts, by mission number, each under the mission's name and what it is
// about. X and Z are signed, so 0xee38 is -4552.

// Europe, war update 1.

// Mig Cap: MiG-29s.
static const uint8_t kScript01[] = {KILLED(2, kEntityClassMig29), SCORE(6)};
// Bomb Cap: Su-27s.
static const uint8_t kScript02[] = {KILLED(3, kEntityClassSu27), SCORE(9)};
// Intercept: Su-27s.
static const uint8_t kScript03[] = {NONE_LEFT(kEntityClassSu27), SCORE(7)};
// Tom Cat: MiG-29s.
static const uint8_t kScript04[] = {NONE_LEFT(kEntityClassMig29), SCORE(9)};
// Aggressor: tanks.
static const uint8_t kScript05[] = {KILLED(6, kEntityClassEnemyTank), SCORE(8)};
// Firehand: tanks.
static const uint8_t kScript06[] = {KILLED(3, kEntityClassEnemyTank), SCORE(5)};
// Ironhand: a radar station and its SAM sites.
static const uint8_t kScript07[] = {
    DESTROYED_AT(kEntityClassRadarStation, 0xee38, 0xd0a4),
    DESTROYED_AT(kEntityClassSamSite, 0xee2c, 0xd178),
    DESTROYED_AT(kEntityClassSamSite, 0xed5c, 0xd038),
    DESTROYED_AT(kEntityClassSamSite, 0xef3c, 0xd048), SCORE(10)};
// Backbreaker: a truss bridge.
static const uint8_t kScript08[] = {
    DESTROYED_AT(kEntityClassTrussBridge, 0xf86c, 0xfe68), SCORE(14)};
// Limelight: trucks.
static const uint8_t kScript09[] = {KILLED(4, kEntityClassTruck), SCORE(10)};
// Linebacker III: a runway.
static const uint8_t kScript10[] = {
    DESTROYED_AT(kEntityClassRunway, 0x525c, 0x860a), SCORE(20)};

// Europe, war update 2.

// Jawbreaker: an arch bridge.
static const uint8_t kScript11[] = {
    DESTROYED_AT(kEntityClassArchBridge, 0xf8da, 0x2874), SCORE(16)};
// Four Star: storage tanks.
static const uint8_t kScript12[] = {
    DESTROYED_AT(kEntityClassStorageTank, 0x3274, 0xa2a0),
    DESTROYED_AT(kEntityClassStorageTank, 0x3294, 0xa010),
    DESTROYED_AT(kEntityClassStorageTank, 0x33fc, 0xa168), SCORE(14)};
// Big Ear: a radar station and its SAM sites.
static const uint8_t kScript13[] = {
    DESTROYED_AT(kEntityClassRadarStation, 0xfa72, 0x624c),
    DESTROYED_AT(kEntityClassSamSite, 0xf84a, 0x626c),
    DESTROYED_AT(kEntityClassSamSite, 0xf972, 0x6104), SCORE(9)};
// Deep Throat: a runway.
static const uint8_t kScript14[] = {
    DESTROYED_AT(kEntityClassRunway, 0x7820, 0xcb40), SCORE(7)};
// Strike Out: MiG-29s.
static const uint8_t kScript15[] = {NONE_LEFT(kEntityClassMig29), SCORE(14)};
// Tin Can Alley: tanks.
static const uint8_t kScript16[] = {NONE_LEFT(kEntityClassEnemyTank),
                                    SCORE(11)};

// Europe, war update 3.

// Iron: a truss bridge.
static const uint8_t kScript17[] = {
    DESTROYED_AT(kEntityClassTrussBridge, 0x1cf4, 0x76a8), SCORE(16)};
// Titan: trucks.
static const uint8_t kScript18[] = {KILLED(6, kEntityClassTruck), SCORE(9)};
// Snake Eye: tanks.
static const uint8_t kScript19[] = {KILLED(3, kEntityClassEnemyTank),
                                    SCORE(11)};
// Grind: a power station.
static const uint8_t kScript20[] = {
    DESTROYED_AT(kEntityClassPowerStation, 0x7598, 0x0528), SCORE(13)};
// Lights Out: the cooling towers.
static const uint8_t kScript21[] = {
    DESTROYED_AT(kEntityClassCoolingTower, 0x7660, 0x0170),
    DESTROYED_AT(kEntityClassCoolingTower, 0x7588, 0x02e8), SCORE(18)};
// Fly By: MiG-29s.
static const uint8_t kScript22[] = {NONE_LEFT(kEntityClassMig29), SCORE(14)};

// Europe, war update 4.

// Operation Wolf: MiG-29s.
static const uint8_t kScript23[] = {NONE_LEFT(kEntityClassMig29), SCORE(14)};
// Avenger: tanks.
static const uint8_t kScript24[] = {KILLED(10, kEntityClassEnemyTank),
                                    SCORE(18)};
// Operation Tbolt: a factory and storage tanks.
static const uint8_t kScript25[] = {
    DESTROYED_AT(kEntityClassFactory, 0x64d0, 0x5578),
    DESTROYED_AT(kEntityClassStorageTank, 0x6624, 0x5770),
    DESTROYED_AT(kEntityClassStorageTank, 0x63e4, 0x5778), SCORE(16)};
// Operation Bear: a factory.
static const uint8_t kScript26[] = {
    DESTROYED_AT(kEntityClassFactory, 0x6fb4, 0xa3d8), SCORE(16)};
// Express: locomotives.
static const uint8_t kScript27[] = {NONE_LEFT(kEntityClassLocomotive),
                                    SCORE(10)};
// Untouchables: Su-27s.
static const uint8_t kScript28[] = {NONE_LEFT(kEntityClassSu27), SCORE(10)};

// Europe, war update 5.

// Venus: MiG-29s.
static const uint8_t kScript29[] = {NONE_LEFT(kEntityClassMig29), SCORE(10)};
// Venus 2: MiG-29s.
static const uint8_t kScript30[] = {NONE_LEFT(kEntityClassMig29), SCORE(10)};
// Counter: tanks.
static const uint8_t kScript31[] = {KILLED(3, kEntityClassEnemyTank), SCORE(9)};
// Backache: a short arch bridge.
static const uint8_t kScript32[] = {
    DESTROYED_AT(kEntityClassShortArchBridge, 0x6508, 0x4088), SCORE(16)};
// Trax: a factory.
static const uint8_t kScript33[] = {
    DESTROYED_AT(kEntityClassFactory, 0x628e, 0x7aeb), SCORE(20)};
// Flame: storage tanks.
static const uint8_t kScript34[] = {KILLED(1, kEntityClassStorageTank),
                                    SCORE(12)};

// Europe, war update 6.

// Burst: a runway.
static const uint8_t kScript35[] = {
    DESTROYED_AT(kEntityClassRunway, 0x77c0, 0x2a98), SCORE(25)};
// Mercury: MiG-29s.
static const uint8_t kScript36[] = {KILLED(5, kEntityClassMig29), SCORE(12)};
// Man Hunt: tanks.
static const uint8_t kScript37[] = {NONE_LEFT(kEntityClassEnemyTank), SCORE(9)};
// On-Line: a power station and the cooling towers.
static const uint8_t kScript38[] = {
    DESTROYED_AT(kEntityClassPowerStation, 0x77c6, 0x5273),
    DESTROYED_AT(kEntityClassCoolingTower, 0x7756, 0x5063),
    DESTROYED_AT(kEntityClassCoolingTower, 0x78e6, 0x5063), SCORE(18)};
// Saturn: locomotives.
static const uint8_t kScript39[] = {NONE_LEFT(kEntityClassLocomotive),
                                    SCORE(12)};
// Mars: a factory.
static const uint8_t kScript40[] = {
    DESTROYED_AT(kEntityClassFactory, 0x79f6, 0x7aab), SCORE(18)};

// Europe, war update 7.

// Saviour: cruise missiles.
static const uint8_t kScript41[] = {NONE_LEFT(kEntityClassCruiseMissile),
                                    SCORE(25)};
// Retaliator: MiG-29s.
static const uint8_t kScript42[] = {KILLED(7, kEntityClassMig29), SCORE(35)};
// Hour Glass: the command centre.
static const uint8_t kScript43[] = {NONE_LEFT(kEntityClassCommandCentre),
                                    SCORE(35)};

// Arizona, war update 1.

// Test Range 1: canvas targets.
static const uint8_t kScript44[] = {KILLED(2, kEntityClassCanvasTarget),
                                    SCORE(1)};
// Test Range 2: trucks.
static const uint8_t kScript45[] = {NONE_LEFT(kEntityClassTruck), SCORE(2)};
// Test Range 3: locomotives.
static const uint8_t kScript46[] = {NONE_LEFT(kEntityClassLocomotive),
                                    SCORE(2)};
// Test Range 4: a radar station and its SAM sites.
static const uint8_t kScript47[] = {
    DESTROYED_AT(kEntityClassRadarStation, 0xed24, 0x191c),
    DESTROYED_AT(kEntityClassSamSite, 0xebf4, 0x1afc),
    DESTROYED_AT(kEntityClassSamSite, 0xef1c, 0x1a3c),
    DESTROYED_AT(kEntityClassSamSite, 0xec90, 0x179c), SCORE(5)};
// Test Range 5: a truss bridge.
static const uint8_t kScript48[] = {
    DESTROYED_AT(kEntityClassTrussBridge, 0x31a0, 0x7238), SCORE(10)};
// Test Range 6: MiG-29s.
static const uint8_t kScript49[] = {KILLED(2, kEntityClassMig29), SCORE(9)};
// Test Range 7: tanks.
static const uint8_t kScript50[] = {KILLED(4, kEntityClassEnemyTank), SCORE(8)};
// Test Range 8: a factory.
static const uint8_t kScript51[] = {
    DESTROYED_AT(kEntityClassFactory, 0xd22c, 0x8ca6), SCORE(12)};
// Test Range 9: a runway.
static const uint8_t kScript52[] = {
    DESTROYED_AT(kEntityClassRunway, 0xca14, 0xeb18), SCORE(15)};
// Test Range 10: the command centre.
static const uint8_t kScript53[] = {NONE_LEFT(kEntityClassCommandCentre),
                                    SCORE(20)};

// Pacific, war update 1.

// Scramble: MiG-29s.
static const uint8_t kScript54[] = {KILLED(2, kEntityClassMig29), SCORE(9)};
// Firebolt: MiG-29s.
static const uint8_t kScript55[] = {KILLED(3, kEntityClassMig29), SCORE(14)};
// Drop-In: warships.
static const uint8_t kScript56[] = {NONE_LEFT(kEntityClassWarship), SCORE(16)};
// Plunge: storage tanks.
static const uint8_t kScript57[] = {KILLED(2, kEntityClassStorageTank),
                                    SCORE(15)};

// Pacific, war update 2.

// Splash: landing craft.
static const uint8_t kScript58[] = {NONE_LEFT(kEntityClassLandingCraft),
                                    SCORE(20)};
// Warmup: warships.
static const uint8_t kScript59[] = {KILLED(2, kEntityClassWarship), SCORE(10)};
// Deep Heat: MiG-29s.
static const uint8_t kScript60[] = {NONE_LEFT(kEntityClassMig29), SCORE(14)};
// Beta-1: super tankers.
static const uint8_t kScript61[] = {NONE_LEFT(kEntityClassSuperTanker),
                                    SCORE(17)};

// Pacific, war update 3.

// Revenge: warships.
static const uint8_t kScript62[] = {KILLED(2, kEntityClassWarship), SCORE(20)};
// Arc: MiG-29s.
static const uint8_t kScript63[] = {NONE_LEFT(kEntityClassMig29), SCORE(18)};
// Strike Back: warships.
static const uint8_t kScript64[] = {KILLED(2, kEntityClassWarship), SCORE(12)};
// Stamps: a factory.
static const uint8_t kScript65[] = {
    DESTROYED_AT(kEntityClassFactory, 0xecc8, 0x9d5c), SCORE(14)};

// Pacific, war update 4.

// Knock-Out: the enemy carrier.
static const uint8_t kScript66[] = {NONE_LEFT(kEntityClassEnemyCarrier),
                                    SCORE(25)};
// Fight-Back: warships.
static const uint8_t kScript67[] = {KILLED(1, kEntityClassWarship), SCORE(20)};

// Pacific, war update 5.

// Hand Shake: MiG-29s.
static const uint8_t kScript68[] = {KILLED(4, kEntityClassMig29), SCORE(30)};

// Middle East, war update 1.

// Bravo: tanks.
static const uint8_t kScript69[] = {KILLED(3, kEntityClassEnemyTank), SCORE(8)};
// Bogie: MiG-29s.
static const uint8_t kScript70[] = {KILLED(2, kEntityClassMig29), SCORE(8)};
// Alpha: a radar station.
static const uint8_t kScript71[] = {
    DESTROYED_AT(kEntityClassRadarStation, 0xef55, 0xf085), SCORE(6)};
// Foxstrike: an arch bridge.
static const uint8_t kScript72[] = {
    DESTROYED_AT(kEntityClassArchBridge, 0x345d, 0xc678), SCORE(12)};
// Lizard: trucks.
static const uint8_t kScript73[] = {KILLED(5, kEntityClassTruck), SCORE(12)};
// Charlie: a runway.
static const uint8_t kScript74[] = {
    DESTROYED_AT(kEntityClassRunway, 0x7620, 0xa560), SCORE(16)};

// Middle East, war update 2.

// Moonstruck: a factory.
static const uint8_t kScript75[] = {
    DESTROYED_AT(kEntityClassFactory, 0xb130, 0xd398), SCORE(13)};
// Rogue: a power station.
static const uint8_t kScript76[] = {
    DESTROYED_AT(kEntityClassPowerStation, 0x3f84, 0xb6ec), SCORE(14)};
// Pincer: tanks.
static const uint8_t kScript77[] = {NONE_LEFT(kEntityClassEnemyTank),
                                    SCORE(10)};
// Torch: a radar station.
static const uint8_t kScript78[] = {
    DESTROYED_AT(kEntityClassRadarStation, 0x8ff1, 0xe8db), SCORE(9)};
// Crossfire: storage tanks.
static const uint8_t kScript79[] = {KILLED(3, kEntityClassStorageTank),
                                    SCORE(13)};

// Middle East, war update 3.

// Mayday: MiG-29s.
static const uint8_t kScript80[] = {NONE_LEFT(kEntityClassMig29), SCORE(9)};
// Lord: tanks.
static const uint8_t kScript81[] = {KILLED(4, kEntityClassEnemyTank),
                                    SCORE(10)};
// Torture: an arch bridge.
static const uint8_t kScript82[] = {
    DESTROYED_AT(kEntityClassArchBridge, 0xb248, 0xb888), SCORE(14)};
// Romeo: a factory.
static const uint8_t kScript83[] = {
    DESTROYED_AT(kEntityClassFactory, 0x3290, 0x9958), SCORE(13)};

// Middle East, war update 4.

// Heat: tanks.
static const uint8_t kScript84[] = {KILLED(5, kEntityClassEnemyTank), SCORE(9)};
// Juno: MiG-29s.
static const uint8_t kScript85[] = {KILLED(4, kEntityClassMig29), SCORE(10)};
// Warrior: a factory.
static const uint8_t kScript86[] = {
    DESTROYED_AT(kEntityClassFactory, 0xce9b, 0x8f57), SCORE(14)};
// Gold: tanks.
static const uint8_t kScript87[] = {KILLED(8, kEntityClassEnemyTank),
                                    SCORE(14)};

// Middle East, war update 5.

// Ajax: a runway.
static const uint8_t kScript88[] = {
    DESTROYED_AT(kEntityClassRunway, 0x8898, 0xa380), SCORE(16)};
// Dawn: a factory.
static const uint8_t kScript89[] = {
    DESTROYED_AT(kEntityClassFactory, 0xe8cc, 0x93d8), SCORE(14)};
// Zeus: tanks.
static const uint8_t kScript90[] = {KILLED(3, kEntityClassEnemyTank), SCORE(8)};
// Red: MiG-29s.
static const uint8_t kScript91[] = {NONE_LEFT(kEntityClassMig29), SCORE(5)};

// Middle East, war update 6.

// Standstill: a factory.
static const uint8_t kScript92[] = {
    DESTROYED_AT(kEntityClassFactory, 0x87c8, 0x8d38), SCORE(16)};
// Vice: tanks.
static const uint8_t kScript93[] = {KILLED(4, kEntityClassEnemyTank), SCORE(8)};
// Thunder: MiG-29s.
static const uint8_t kScript94[] = {NONE_LEFT(kEntityClassMig29), SCORE(10)};

// Middle East, war update 7.

// Abyss: cruise missiles.
static const uint8_t kScript95[] = {NONE_LEFT(kEntityClassCruiseMissile),
                                    SCORE(25)};
// Abyss: MiG-29s.
static const uint8_t kScript96[] = {KILLED(6, kEntityClassMig29), SCORE(30)};
// Abyss: the command centre.
static const uint8_t kScript97[] = {NONE_LEFT(kEntityClassCommandCentre),
                                    SCORE(30)};

// Outside the campaign.

// Zulu Alert: MiG-29s.
static const uint8_t kScript98[] = {NONE_LEFT(kEntityClassMig29), SCORE(20)};

// Head to head: destroy the current target. MissionSetHeadToHeadTarget writes
// each target into bytes 1 to 6, which is why this script is not const.
static uint8_t kScript99[] = {DESTROYED_AT(0x0000, 0x0000, 0x0000), SCORE(0)};

// The script of each mission, by number. There is no mission 0, and its entry
// is the end of the last script, which would be met at once with a score of 0.
static const uint8_t *const kScripts[100] = {
    kScript99 + sizeof(kScript99) - 2,
    kScript01, kScript02, kScript03, kScript04, kScript05, kScript06,
    kScript07, kScript08, kScript09, kScript10, kScript11, kScript12,
    kScript13, kScript14, kScript15, kScript16, kScript17, kScript18,
    kScript19, kScript20, kScript21, kScript22, kScript23, kScript24,
    kScript25, kScript26, kScript27, kScript28, kScript29, kScript30,
    kScript31, kScript32, kScript33, kScript34, kScript35, kScript36,
    kScript37, kScript38, kScript39, kScript40, kScript41, kScript42,
    kScript43, kScript44, kScript45, kScript46, kScript47, kScript48,
    kScript49, kScript50, kScript51, kScript52, kScript53, kScript54,
    kScript55, kScript56, kScript57, kScript58, kScript59, kScript60,
    kScript61, kScript62, kScript63, kScript64, kScript65, kScript66,
    kScript67, kScript68, kScript69, kScript70, kScript71, kScript72,
    kScript73, kScript74, kScript75, kScript76, kScript77, kScript78,
    kScript79, kScript80, kScript81, kScript82, kScript83, kScript84,
    kScript85, kScript86, kScript87, kScript88, kScript89, kScript90,
    kScript91, kScript92, kScript93, kScript94, kScript95, kScript96,
    kScript97, kScript98, kScript99};

static inline uint16_t ReadWord(const uint8_t **cursor) {
  uint16_t value = LoadLe16(*cursor);

  *cursor += 2;
  return value;
}

// Whether an object of the class is at exactly (x, z) in the list that starts
// with `entity`.
static uint8_t FindEntity(EntityPtr entity, uint16_t object_class, uint16_t x,
                          uint16_t z) {
  while (entity != 0) {
    if (entity->pos.z.i == (int16_t)z && entity->pos.x.i == (int16_t)x &&
        entity->obj_class == object_class) {
      return 1;
    }
    entity = EntityAt(entity->next);
  }
  return 0;
}

// Runs a mission's script. Returns 1 if every condition holds, and 0 at the
// first that does not. `*trailing_byte` is the score, or what the original has
// in a register when a condition fails.
static uint8_t RunObjectiveScript(uint8_t mission_id, uint8_t *trailing_byte) {
  const uint8_t *cursor;

  cursor = kScripts[mission_id];
  for (;;) {
    uint8_t opcode = *cursor++;
    uint16_t object_class;

    if (opcode > 0xfe) {
      // SCORE
      *trailing_byte = *cursor;
      return 1;
    }
    object_class = ReadWord(&cursor);
    if (opcode == 0xfe) {
      // NONE_LEFT
      if (g_scene.entity_class_alive[object_class] != 0) {
        *trailing_byte = object_class;
        return 0;
      }
      continue;
    }
    if (opcode >= 0x80) {
      // DESTROYED_AT. What was destroyed is either gone, or stands there as a
      // wreck.
      uint16_t x;
      uint16_t z;

      x = ReadWord(&cursor);
      z = ReadWord(&cursor);
      if (!FindEntity(g_scene.destroyed_list, object_class, x, z) &&
          !FindEntity(g_scene.groups[kSceneGroupWreck].entity_list,
                      object_class, x, z)) {
        *trailing_byte = z;
        return 0;
      }
      continue;
    }
    // KILLED. Here the first byte is the count.
    if (g_scene.entity_class_destroyed[object_class] < opcode) {
      *trailing_byte = opcode;
      return 0;
    }
  }
}

// asm: CheckMissionObjectives 993e..9d4c
uint8_t MissionObjectiveEvaluate(uint8_t *trailing_byte) {
  uint8_t unused_trailing;

  if (trailing_byte == 0) {
    trailing_byte = &unused_trailing;
  }
  return RunObjectiveScript(g_current_mission_id, trailing_byte)
             ? *trailing_byte
             : 0;
}

// asm: CheckMissionObjectives 993e..9d4c
uint8_t MissionObjectiveMet(uint8_t mission_id) {
  uint8_t trailing;

  return RunObjectiveScript(mission_id, &trailing);
}

// asm: CheckMissionObjectives 993e..9d4c
// asm: ShowNextHeadToHeadTarget cfde..d18d
void MissionSetHeadToHeadTarget(uint16_t object_class, uint16_t x, uint16_t z) {
  StoreLe16(kScript99 + 1, object_class);
  StoreLe16(kScript99 + 3, x);
  StoreLe16(kScript99 + 5, z);
}

uint16_t MissionHeadToHeadTargetX(void) {
  return LoadLe16(kScript99 + 3);
}

uint16_t MissionHeadToHeadTargetZ(void) {
  return LoadLe16(kScript99 + 5);
}
