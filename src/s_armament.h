// s_armament.h: The loadout: what an aircraft carries, and on which pylon.
//
// There are ten kinds of store, nine weapons and the fuel pod, and seven
// pylons, numbered from the left wing tip to the right with 3 in the middle. A
// pylon carries one kind at a time. Each kind has a list of the pylons that can
// take it, and a limit on each. Adding a store puts it on the first pylon in
// its list that has room, and removing one takes it from the last that has any.
//
//   0  AIAAM     4  Backwinder   8  ASALM
//   1  AMRAAM    5  Maverick     9  fuel pod (in flight: the cannon)
//   2  AIM 9     6  CSW
//   3  ASRAAM    7  MRASM
#ifndef RETAL_S_ARMAMENT_H
#define RETAL_S_ARMAMENT_H

#include <stdint.h>

enum {
  kArmamentWeaponOptionCount = 10,
  kArmamentPylonCount = 7,
  kArmamentLoadoutBytes = 0x0059,
  // The last count means the fuel pods on the loadout screen and in the pilot
  // log, and the cannon's rounds, in tens, during a flight.
  kArmamentPodOrCannonSlot = kArmamentWeaponOptionCount - 1
};

// A loadout. The four parts have to agree: change it only through the functions
// below. These 0x59 bytes are the start of the pilot log file, so their layout
// is fixed.
#pragma pack(push, 1)
typedef struct ArmamentLoadout {
  // How many of each store are carried.
  uint8_t weapon_counts[kArmamentWeaponOptionCount];
  // How many of each store are on each pylon.
  uint8_t WeaponPylonLoadoutCounts[kArmamentWeaponOptionCount]
                                  [kArmamentPylonCount];
  // The weight of the stores in pounds. It is only shown to the player, and
  // neither limits what is carried nor slows the aircraft.
  uint16_t LoadoutWeightTotal;
  // How many stores are on each pylon, as ASCII digits, which the screens draw
  // as they are.
  uint8_t PylonLoadoutCountsAscii[kArmamentPylonCount];
} ArmamentLoadout;
#pragma pack(pop)

enum ArmamentSelectStatus {
  kArmamentSelectAdded = 0,
  kArmamentSelectRemoved,
  kArmamentSelectNoAvailablePylon
};

// The stores' short names: eleven pieces of text (m_script.h), the ten stores
// in order and then the cannon.
extern const uint8_t WeaponMenuAbbrevScriptList[];

// Where the name of each weapon starts in that list. Entry 9 is the cannon's
// and not the fuel pod's. A change to the length of a name changes the offsets
// after it.
extern const uint8_t WeaponAbbrevOffsets[kArmamentWeaponOptionCount];

// Empties a loadout. Use this and not memset alone: an empty pylon has the
// digit '0'.
void ClearLoadout(ArmamentLoadout *loadout);

// Adds one of store `option`, 0 to 9 and not checked, to the first pylon in its
// list that is empty, or already carries it, and has room. Returns
// kArmamentSelectAdded, or kArmamentSelectNoAvailablePylon with nothing
// changed.
enum ArmamentSelectStatus SelectArmamentOption(ArmamentLoadout *loadout,
                                               uint16_t option);

// Removes one of store `option` from the last pylon in its list that has any.
// Returns kArmamentSelectRemoved, or kArmamentSelectNoAvailablePylon if there
// is none.
enum ArmamentSelectStatus RemoveWeaponFromLoadout(ArmamentLoadout *loadout,
                                                  uint16_t option);

#endif  // RETAL_S_ARMAMENT_H
