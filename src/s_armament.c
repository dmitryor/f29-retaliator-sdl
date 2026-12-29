// s_armament.c: The loadout (s_armament.h): the pylon tables, and adding
// and removing stores.

#include "s_armament.h"

#include <string.h>

#include "retal.h"

STATIC_ASSERT(sizeof(ArmamentLoadout) == kArmamentLoadoutBytes,
              ArmamentLoadoutSizeCheck);

// asm: IndexStorePylonRow de1e..e0ac
// How many of each store a pylon can carry, for pylons 0 to 6. The lists below
// have to name exactly the pylons that are not 0 here.
static const uint8_t WeaponPylonCapacityTable[kArmamentWeaponOptionCount]
                                         [kArmamentPylonCount] = {
    {0, 1, 1, 1, 1, 1, 0},  // AIAAM
    {0, 1, 2, 0, 2, 1, 0},  // AMRAAM
    {1, 1, 1, 0, 1, 1, 1},  // AIM 9
    {1, 3, 3, 3, 3, 3, 1},  // ASRAAM
    {1, 0, 0, 0, 0, 0, 1},  // Backwinder
    {0, 3, 3, 0, 3, 3, 0},  // Maverick
    {0, 0, 1, 1, 1, 0, 0},  // CSW
    {0, 0, 0, 1, 0, 0, 0},  // MRASM
    {0, 0, 0, 1, 0, 0, 0},  // ASALM
    {0, 0, 1, 1, 1, 0, 0},  // fuel pod
};

// For each store, the pylons that can carry it, in the order they are filled. A
// list's last pylon has bit 7 set.
static const uint8_t WeaponPylonCandidateLists[] = {
    5, 4, 2, 1, 0x83,        // AIAAM
    4, 2, 1, 0x85,           // AMRAAM
    1, 5, 2, 4, 6, 0x80,     // AIM 9
    2, 4, 1, 5, 6, 3, 0x80,  // ASRAAM
    0, 0x86,                 // Backwinder
    5, 1, 4, 0x82,           // Maverick
    2, 4, 0x83,              // CSW
    0x83,                    // MRASM
    0x83,                    // ASALM
    4, 2, 0x83,              // fuel pod
};

// The weight of one of each store, in pounds. A fuel pod's is also the fuel in
// it (FlightModelInitialize).
static const uint16_t WeaponWeightTable[] = {
    980,   // AIAAM
    326,   // AMRAAM
    172,   // AIM 9
    156,   // ASRAAM
    180,   // Backwinder
    375,   // Maverick
    2700,  // CSW
    2825,  // MRASM
    3100,  // ASALM
    2090,  // fuel pod
};

// The start of store `option`'s pylon list.
static inline const uint8_t *FirstPylonInOptionRow(uint8_t option) {
  const uint8_t *cursor = WeaponPylonCandidateLists;

  while (option != 0) {
    do {
      ++cursor;
    } while ((cursor[-1] & 0x80) == 0);
    --option;
  }
  return cursor;
}

const uint8_t WeaponMenuAbbrevScriptList[] =
    "AIAA\xcd" "AMRAA\xcd" "AIM 9\xd2" "ASRAA\xcd" "B-WIN\xc4" "M-RIC\xcb"
    "CS\xd7" "MRAS\xcd" "ASAL\xcd" "FUE\xcc" "CANNO\xce";

const uint8_t WeaponAbbrevOffsets[kArmamentWeaponOptionCount] = {
    0x00, 0x05, 0x0b, 0x11, 0x17, 0x1d, 0x23, 0x26, 0x2b, 0x34};

// asm: ClearLoadout e0f3..e106
void ClearLoadout(ArmamentLoadout *loadout) {
  memset(loadout, 0, sizeof(*loadout));
  memset(loadout->PylonLoadoutCountsAscii, '0',
         sizeof(loadout->PylonLoadoutCountsAscii));
}

enum ArmamentSelectStatus SelectArmamentOption(ArmamentLoadout *loadout,
                                               uint16_t option) {
  const uint8_t *cursor = FirstPylonInOptionRow(option);

  for (;;) {
    uint16_t pylon = *cursor & 0x7f;
    uint8_t count = loadout->WeaponPylonLoadoutCounts[option][pylon];

    if ((count != 0 || loadout->PylonLoadoutCountsAscii[pylon] == '0') &&
        count < WeaponPylonCapacityTable[option][pylon]) {
      ++loadout->WeaponPylonLoadoutCounts[option][pylon];
      ++loadout->PylonLoadoutCountsAscii[pylon];
      ++loadout->weapon_counts[option];
      loadout->LoadoutWeightTotal =
          (loadout->LoadoutWeightTotal + WeaponWeightTable[option]);
      return kArmamentSelectAdded;
    }
    if ((*cursor & 0x80) != 0) {
      return kArmamentSelectNoAvailablePylon;
    }
    ++cursor;
  }
}

// asm: RemoveWeaponFromLoadout e0bd..e0f3
enum ArmamentSelectStatus RemoveWeaponFromLoadout(ArmamentLoadout *loadout,
                                                  uint16_t option) {
  const uint8_t *first;
  const uint8_t *cursor;

  // Go through the store's list from its end.
  first = FirstPylonInOptionRow(option);
  cursor = first;
  while ((*cursor & 0x80) == 0) {
    ++cursor;
  }
  for (;;) {
    uint16_t pylon = *cursor & 0x7f;

    if (loadout->WeaponPylonLoadoutCounts[option][pylon] != 0) {
      --loadout->WeaponPylonLoadoutCounts[option][pylon];
      --loadout->PylonLoadoutCountsAscii[pylon];
      --loadout->weapon_counts[option];
      loadout->LoadoutWeightTotal =
          (loadout->LoadoutWeightTotal - WeaponWeightTable[option]);
      return kArmamentSelectRemoved;
    }
    if (cursor == first) {
      break;
    }
    --cursor;
  }
  return kArmamentSelectNoAvailablePylon;
}
