// s_sortie.h: The flight in progress: which mission it is and who flies it, its
// clock, and the event that ends it.
//
// These are plain globals. They are set when a flight starts, or once a frame,
// and read all over the simulation.
#ifndef RETAL_S_SORTIE_H
#define RETAL_S_SORTIE_H

#include <stdint.h>

// Who flies what.

// The mission numbers past the 97 of the campaign. No higher number is used.
enum {
  kMissionZuluAlert = 98,  // the quick-start flight
  kMissionHeadToHead = 99
};

// Whether a mission is a match of two players over the serial link.
#define IS_HEAD_TO_HEAD(mission_id) ((mission_id) > kMissionZuluAlert)

// The mission being flown: 1 to 97 in the campaign, or one of the above.
extern uint8_t g_current_mission_id;

// The theatre: 0 for Arizona, 1 the Pacific, 2 the Middle East, 3 Europe.
extern uint8_t g_current_theatre;

// The pilot's rank, 0 to 4. The higher it is, the farther off enemies notice
// the player and the more often they drop decoys. Rank 0 never runs out of
// ammunition.
extern uint8_t g_current_pilot_rank;

// The player's aircraft: 0 for the F-22, 1 for the F-29.
extern uint8_t g_player_aircraft_model;

// 1 while the aircraft is still there. It turns to 0 only when an aircraft that
// the pilot has left comes to grief, while the pilot is still coming down.
extern uint8_t g_player_alive_flag;

// The collisions that the /N command-line switch has turned off, as
// kCollisionDisable bits (below). 0 in a normal game.
extern uint8_t g_collision_disable_flags;

// 0xff once a pilot has been named "LET DAY=1", until the program ends, and
// otherwise 0. With the cheat on, ammunition never runs out, and the pilot may
// skip to the next war update.
extern uint8_t g_cheat_mode_flag;

enum {
  kAirbaseTheatreCount = 4,
  kAirbasesPerTheatre = 5
};

// A point on the ground, in world units.
typedef struct AirbasePosition {
  int16_t x;
  int16_t z;
} AirbasePosition;

// Returns the point that stands for airbase `base_index`, 0 to 4, of `theatre`:
// flights start at it, and the airstrip to land on is measured from it. A
// theatre with fewer airbases repeats its last one. Neither index is checked.
AirbasePosition SortieAirbasePosition(uint16_t theatre, uint16_t base_index);

// The flight's clock. The real one runs in the timer interrupt (i_irq.h). These
// are copies taken once a frame, so that everything in a frame sees the same
// time.

// The time in game ticks, 100 a second. It wraps after 11 minutes, so compare
// two times by their difference.
extern uint16_t g_game_tick;

// The length of this frame, 256 for each tick. Whatever moves is scaled by it.
extern uint16_t g_frame_delta;

// For work that is due every so often. Bit n is set if the clock passed a
// multiple of 2^n during the last frame. Bit 6, for example, is for every 64
// ticks.
extern uint16_t g_game_tick_periods_elapsed;

// Why the flight is ending, or 0 while it goes on. If several things happen in
// one frame the highest code counts, so the codes are in order of severity. The
// flight loop looks at this once a frame, and the debrief reads it to say what
// happened. The codes (s_condition.h):
//
//    1  ejected, and the parachute is down or eject was pressed again; in head
//       to head, as soon as the pilot ejects
//    5  the player ended the flight, stopped on a runway
//    7  crashed into the ground, or came down where there is no airstrip
//    9  flew into something other than an enemy fighter
//   12  caught in a nuclear explosion
//   15  landing fault: braking against thrust, or touching down too fast
//
// Head to head adds 0x80 to the code once the opponent knows of our death. When
// the match is over, 0xfe says it is lost and 0xff that it is won.
extern uint8_t g_flight_exit_event;

// port-only: the /N switch (D015) turns off collisions for development.
// The bits of g_collision_disable_flags. With them set, a flight can pass
// through scenery and land anywhere without ending (doc/game/collision.md).
enum {
  kCollisionDisableObjects = 1,
  kCollisionDisableMissiles = 2,
  kCollisionDisableGround = 4,
  kCollisionDisableAll = 7
};

// What the debrief needs from the last moments of a flight.

// Which airbase the aircraft landed at, counted backwards: 5 for base 0, down
// to 1 for base 4.
extern uint8_t g_landing_airbase_loop_count;

// At the moment of ejecting: the damage flags, and which half of the map the
// aircraft was over. Of the second, bit 7 is set for the west and bit 6 for the
// south.
extern uint8_t g_debrief_eject_damage_flags;
extern uint8_t g_debrief_ejection_map_bits;

// Ends the flight, with this event unless a higher one has been raised already.
void RaiseFlightExitEvent(uint8_t event);

// Ends the flight as an ejection.
void RaiseFlightExitEject(void);

// Clears the flight exit event, for the start of a flight. The three values for
// the debrief are left alone.
void FlightExitReset(void);

#endif  // RETAL_S_SORTIE_H
