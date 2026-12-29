// a_catalogue.c: The mission object catalogue (a_catalogue.h). It is in the
// app module, not the simulation, because each record names both the
// simulation's routine that sets a class up and the renderer's that draws it.

#include "a_catalogue.h"

#include "m_math.h"
#include "r_render3d.h"
#include "s_combat.h"
#include "s_entity.h"
#include "s_objects.h"

// Which objects of each mission are more than scenery. First come the lists,
// one to a row, with the offset each starts at. An entry is the number of a
// record of kObjectDispatchRecords times 3, and 0x80 in the last one ends the
// list. The last is always record 0, so any mission can have MiG-29s. A row
// without a last entry runs on into the next. Then comes, for each mission,
// the offset of its list.
//
// Adding to a list moves everything after it, so the offsets below change, and
// kSpawnListOffsetsStart (s_objects.h) with them. A record's number can be 42
// at most. (MissionSpawnLists, 4603, and
// MissionSpawnListOffsets, 4642.)
static const uint8_t kMissionSpawnLists[162] = {
    0x48, 0x80,                                // 00 Red: trucks
    0x1b, 0x80,                                // 02 Limelight: trucks
    0x1e, 0x80,                                // 04 Titan: trucks
    0x12, 0x80,                                // 06 Saviour: cruise missile
    0x21, 0x80,                                // 08 Test Range 2: trucks
    0x45, 0x36, 0x3f, 0x39, 0x3c, 0x42, 0x80,  // 0a Test Range 3: the train
    0x06, 0x0f, 0x80,                          // 11 Drop-In: SAMs, warship
    0x0f, 0x18, 0x80,                          // 14 Strike Back: warships
    0x2a, 0x2d, 0x80,                          // 17 Lizard: tanks, trucks
    0x09, 0x27, 0x06, 0x80,                    // 1a Charlie: SAMs only
    0x30, 0x33, 0x09, 0x80,                    // 1e Heat: tanks, no trucks
    0x09, 0x0c, 0x27, 0x80,                    // 22 Vice: tank battle, trucks
    0x15, 0x80,                                // 26 Abyss: cruise missile
    0x39, 0x3f, 0x42, 0x45, 0x06, 0x80,        // 28 Express, Saturn: train, SAM
    0x06,                                      // 2e Arc: SAMs, then 2f
    0x0f, 0x24, 0x80,                          // 2f Splash: ship, landing craft
    0x18,                                      // 32 Revenge: warships, then 33
    0x06,                                      // 33 Warmup: SAMs, then 34
    0x0f, 0x80,                                // 34 Knock-Out: warships
    0x03, 0x80,                                // 36 Su-27s
    0x06,                                      // 38 SAMs, then 39
    0x09, 0x0c, 0x80,                          // 39 the tank battle
    0x03,                                      // 3c Su-27s, then 3d
    0x06,                                      // 3d SAMs
    0x80,                                      // 3e MiG-29s only
    // Where the list of each mission starts, by the numbers above. Europe.
    0x3e,  //  1 Mig Cap
    0x36,  //  2 Bomb Cap
    0x36,  //  3 Intercept
    0x39,  //  4 Tom Cat
    0x38,  //  5 Aggressor
    0x39,  //  6 Firehand
    0x3d,  //  7 Ironhand
    0x3d,  //  8 Backbreaker
    0x02,  //  9 Limelight
    0x3d,  // 10 Linebacker III
    0x3d,  // 11 Jawbreaker
    0x3d,  // 12 Four Star
    0x3d,  // 13 Big Ear
    0x3e,  // 14 Deep Throat
    0x3e,  // 15 Strike Out
    0x38,  // 16 Tin Can Alley
    0x3d,  // 17 Iron
    0x04,  // 18 Titan
    0x39,  // 19 Snake Eye
    0x3d,  // 20 Grind
    0x3d,  // 21 Lights Out
    0x3d,  // 22 Fly By
    0x3e,  // 23 Operation Wolf
    0x38,  // 24 Avenger
    0x3d,  // 25 Operation Tbolt
    0x3d,  // 26 Operation Bear
    0x28,  // 27 Express
    0x36,  // 28 Untouchables
    0x3e,  // 29 Venus
    0x3e,  // 30 Venus 2
    0x39,  // 31 Counter
    0x3d,  // 32 Backache
    0x3d,  // 33 Trax
    0x3d,  // 34 Flame
    0x3d,  // 35 Burst
    0x3d,  // 36 Mercury
    0x38,  // 37 Man Hunt
    0x3d,  // 38 On-Line
    0x28,  // 39 Saturn
    0x3d,  // 40 Mars
    0x06,  // 41 Saviour
    0x3e,  // 42 Retaliator
    0x3d,  // 43 Hour Glass
    // Arizona.
    0x3e,  // 44 Test Range 1
    0x08,  // 45 Test Range 2
    0x0a,  // 46 Test Range 3
    0x3d,  // 47 Test Range 4
    0x3d,  // 48 Test Range 5
    0x3e,  // 49 Test Range 6
    0x39,  // 50 Test Range 7
    0x3e,  // 51 Test Range 8
    0x3e,  // 52 Test Range 9
    0x3d,  // 53 Test Range 10
    // The Pacific.
    0x3e,  // 54 Scramble
    0x3e,  // 55 Firebolt
    0x11,  // 56 Drop-In
    0x3e,  // 57 Plunge
    0x2f,  // 58 Splash
    0x33,  // 59 Warmup
    0x3e,  // 60 Deep Heat
    0x3e,  // 61 Beta-1
    0x32,  // 62 Revenge
    0x2e,  // 63 Arc
    0x14,  // 64 Strike Back
    0x3d,  // 65 Stamps
    0x34,  // 66 Knock-Out
    0x32,  // 67 Fight-Back
    0x34,  // 68 Hand Shake
    // The Middle East.
    0x38,  // 69 Bravo
    0x3e,  // 70 Bogie
    0x3d,  // 71 Alpha
    0x3c,  // 72 Foxstrike
    0x17,  // 73 Lizard
    0x1a,  // 74 Charlie
    0x3c,  // 75 Moonstruck
    0x3d,  // 76 Rogue
    0x39,  // 77 Pincer
    0x3d,  // 78 Torch
    0x3c,  // 79 Crossfire
    0x3e,  // 80 Mayday
    0x38,  // 81 Lord
    0x3d,  // 82 Torture
    0x3d,  // 83 Romeo
    0x1e,  // 84 Heat
    0x3e,  // 85 Juno
    0x3d,  // 86 Warrior
    0x38,  // 87 Gold
    0x3e,  // 88 Ajax
    0x3d,  // 89 Dawn
    0x38,  // 90 Zeus
    0x00,  // 91 Red
    0x3c,  // 92 Standstill
    0x22,  // 93 Vice
    0x3e,  // 94 Thunder
    0x26,  // 95 Abyss
    0x3e,  // 96 Abyss
    0x3d,  // 97 Abyss
    // Anywhere.
    0x3e,  // 98 Zulu Alert
    0x3e   // 99 head to head
};

// Puts a new object on an animation script. Its place in the script starts at
// 0, since a new Entity is all zeros. The routines that follow each name one
// script.
static void InstallAnimScriptAt(uint16_t index, const SceneLoadInputs *inputs,
                                uint16_t script) {
  InstallAnimScript(SceneGetEntity(index), script, inputs->game_tick);
}

// asm: TickAnimatedGroups 4809..4e86
// The convoy of tanks of mission Heat. (4d6f.)
static void SpawnOnConvoyRouteHeat(uint16_t index,
                                   const SceneLoadInputs *inputs) {
  InstallAnimScriptAt(index, inputs, kConvoyRouteHeat);
}

// asm: TickAnimatedGroups 4809..4e86
// The column of tanks and trucks of mission Lizard. (4d74.)
static void SpawnOnConvoyRouteLizard(uint16_t index,
                                     const SceneLoadInputs *inputs) {
  InstallAnimScriptAt(index, inputs, kConvoyRouteLizard);
}

// asm: TickAnimatedGroups 4809..4e86
// The trucks of Test Range 2. (4d79.)
static void SpawnOnConvoyRouteTestRange(uint16_t index,
                                        const SceneLoadInputs *inputs) {
  InstallAnimScriptAt(index, inputs, kConvoyRouteTestRange);
}

// asm: TickAnimatedGroups 4809..4e86
// The cruise missile of mission Saviour. (4d7e.)
static void SpawnOnCruiseMissileSaviour(uint16_t index,
                                        const SceneLoadInputs *inputs) {
  InstallAnimScriptAt(index, inputs, kCruiseMissileRouteSaviour);
}

// asm: TickAnimatedGroups 4809..4e86
// The cruise missile of the first mission of Abyss. (4d83.)
static void SpawnOnCruiseMissileRouteAbyss(uint16_t index,
                                           const SceneLoadInputs *inputs) {
  InstallAnimScriptAt(index, inputs, kCruiseMissileRouteAbyss);
}

// asm: TickAnimatedGroups 4809..4e86
// The trucks of mission Red. (4d88.)
static void SpawnOnConvoyRouteRed(uint16_t index,
                                  const SceneLoadInputs *inputs) {
  InstallAnimScriptAt(index, inputs, kConvoyRouteRed);
}

// asm: TickAnimatedGroups 4809..4e86
// The trucks of mission Limelight. (4d8d.)
static void SpawnOnConvoyRouteLimelight(uint16_t index,
                                        const SceneLoadInputs *inputs) {
  InstallAnimScriptAt(index, inputs, kConvoyRouteLimelight);
}

// asm: TickAnimatedGroups 4809..4e86
// The trucks of mission Titan. (4d92.)
static void SpawnOnConvoyRouteTitan(uint16_t index,
                                    const SceneLoadInputs *inputs) {
  InstallAnimScriptAt(index, inputs, kConvoyRouteTitan);
}

// asm: TickAnimatedGroups 4809..4e86
// Ships, landing craft and trucks that go round a square. (4da6.)
static void SpawnOnSquareRoute(uint16_t index, const SceneLoadInputs *inputs) {
  InstallAnimScriptAt(index, inputs, kSquareRoute);
}

// asm: TickAnimatedGroups 4809..4e86
// A car or the locomotive of a train, which runs along its line and back. The
// line is longer in mission 46, Test Range 3. (4d97.)
static void SpawnOnTrainRun(uint16_t index, const SceneLoadInputs *inputs) {
  InstallAnimScriptAt(
      index, inputs, inputs->mission_id == 46 ? kTrainRunTestRange : kTrainRun);
}

// asm: TickAnimatedGroups 4809..4e86
// The routes that the tanks of a battle can take: six for the friendly side,
// then six for the enemy. (FriendlyTankBattleScripts, 4d57, and
// EnemyTankBattleScripts, 4d63.)
static const uint16_t kTankBattleScripts[12] = {
    kSquareRoute,              kFriendlyTankBattleRoute1,
    kFriendlyTankBattleRoute2, kFriendlyTankBattleRoute3,
    kFriendlyTankBattleRoute4, kFriendlyTankBattleRoute5,
    kEnemyTankBattleRoute0,    kEnemyTankBattleRoute1,
    kEnemyTankBattleRoute2,    kEnemyTankBattleRoute3,
    kEnemyTankBattleRoute4,    kEnemyTankBattleRoute5};

// asm: TickAnimatedGroups 4809..4e86
// Sets up a tank of the battle. The front moves as the war goes, so the tank
// is first moved to where the battle now is, and its route starts from there.
// Then it takes one of the six routes of `table`, all as likely. (4dd2.)
static void SpawnOnRandomBattleRoute(uint16_t index,
                                     const SceneLoadInputs *inputs,
                                     const uint16_t *table) {
  EntityPtr entity = SceneGetEntity(index);
  uint16_t pick;

  entity->pos.x.i = AddI16(entity->pos.x.i, inputs->battle_site_offset_x);
  entity->pos.z.i = AddI16(entity->pos.z.i, inputs->battle_site_offset_z);
  pick = HiU8((uint8_t)Random() * 12u);
  InstallAnimScriptAt(index, inputs, table[pick >> 1]);
}

// asm: TickAnimatedGroups 4809..4e86
// A friendly tank of the battle. (4dca.)
static void SpawnFriendlyBattleTank(uint16_t index,
                                    const SceneLoadInputs *inputs) {
  SpawnOnRandomBattleRoute(index, inputs, &kTankBattleScripts[0]);
}

// asm: TickAnimatedGroups 4809..4e86
// An enemy tank of the battle. (4dcf.)
static void SpawnEnemyBattleTank(uint16_t index,
                                 const SceneLoadInputs *inputs) {
  SpawnOnRandomBattleRoute(index, inputs, &kTankBattleScripts[6]);
}

// asm: TickAnimatedGroups 4809..4e86
// What an object of the scene can become: its class, the group it joins and
// the routine that sets it up. The spawn lists above refer to the records by
// their numbers, so a new one goes at the end. Records 0 and 1 must stay the
// fighters, because only those two are given a fighter's larger Entity
// (ResolveDispatch). A mission's list may name only one record of a class, as
// the first one found is taken. (ObjectDispatchTable, 4dec.)
static const DispatchRecord kObjectDispatchRecords[25] = {
    // 0 MiG-29
    {kEntityClassMig29, kSceneGroupAiFighter, SpawnAiFighter},
    // 1 Su-27
    {kEntityClassSu27, kSceneGroupAiFighter, SpawnAiFighter},
    // 2 SAM launcher
    {kEntityClassSamLaunch, kSceneGroupSamLaunch, SceneSpawnNoOp},
    // 3 friendly tank
    {kEntityClassFriendlyTank, kSceneGroupShipAndFriendlyArmor,
     SpawnFriendlyBattleTank},
    // 4 enemy tank
    {kEntityClassEnemyTank, kSceneGroupEnemyArmor, SpawnEnemyBattleTank},
    // 5 warship
    {kEntityClassWarship, kSceneGroupShipAndFriendlyArmor, SpawnOnSquareRoute},
    // 6 cruise missile, Saviour
    {kEntityClassCruiseMissile, kSceneGroupScriptedFlight,
     SpawnOnCruiseMissileSaviour},
    // 7 cruise missile, Abyss
    {kEntityClassCruiseMissile, kSceneGroupScriptedFlight,
     SpawnOnCruiseMissileRouteAbyss},
    // 8 friendly warship
    {0x0046, kSceneGroupShipAndFriendlyArmor, SpawnOnSquareRoute},
    // 9 truck, Limelight
    {kEntityClassTruck, kSceneGroupRouteTraffic, SpawnOnConvoyRouteLimelight},
    // 10 truck, Titan
    {kEntityClassTruck, kSceneGroupRouteTraffic, SpawnOnConvoyRouteTitan},
    // 11 truck, Test Range 2
    {kEntityClassTruck, kSceneGroupRouteTraffic, SpawnOnConvoyRouteTestRange},
    // 12 landing craft
    {kEntityClassLandingCraft, kSceneGroupRouteTraffic, SpawnOnSquareRoute},
    // 13 truck
    {kEntityClassTruck, kSceneGroupRouteTraffic, SpawnOnSquareRoute},
    // 14 tank, Lizard
    {kEntityClassEnemyTank, kSceneGroupRouteTraffic, SpawnOnConvoyRouteLizard},
    // 15 truck, Lizard
    {kEntityClassTruck, kSceneGroupRouteTraffic, SpawnOnConvoyRouteLizard},
    // 16 truck, Heat, whose scene has none
    {kEntityClassTruck, kSceneGroupEnemyArmor, SpawnOnConvoyRouteHeat},
    // 17 tank, Heat
    {kEntityClassEnemyTank, kSceneGroupEnemyArmor, SpawnOnConvoyRouteHeat},
    // 18 train car
    {kEntityClassTrainCar1, kSceneGroupTrain, SpawnOnTrainRun},
    // 19 train car
    {kEntityClassTrainCar2, kSceneGroupTrain, SpawnOnTrainRun},
    // 20 train car
    {kEntityClassTrainCar3, kSceneGroupTrain, SpawnOnTrainRun},
    // 21 train car
    {kEntityClassTrainCar4, kSceneGroupTrain, SpawnOnTrainRun},
    // 22 train car
    {kEntityClassTrainCar5, kSceneGroupTrain, SpawnOnTrainRun},
    // 23 locomotive
    {kEntityClassLocomotive, kSceneGroupTrain, SpawnOnTrainRun},
    // 24 truck, Red
    {kEntityClassTruck, kSceneGroupRouteTraffic, SpawnOnConvoyRouteRed}
};

const SceneDispatchTable kMissionObjectDispatch = {
    kObjectDispatchRecords, kEntityDrawOriented, kEntityDrawDirect,
    kMissionSpawnLists, sizeof(kMissionSpawnLists)};
