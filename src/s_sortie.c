// s_sortie.c: The flight in progress (s_sortie.h): its identity, its clock
// and its exit event.

#include "s_sortie.h"

#include "s_condition.h"

uint8_t g_current_mission_id;
uint8_t g_current_theatre;
uint8_t g_current_pilot_rank;
uint8_t g_player_aircraft_model;
uint8_t g_player_alive_flag;
uint8_t g_collision_disable_flags;
uint8_t g_cheat_mode_flag;

// The airbases. The runways that are drawn are objects of the scene, with
// positions of their own, so moving a base here does not move them.
static const AirbasePosition AirbasePositions[kAirbaseTheatreCount]
                                             [kAirbasesPerTheatre] = {
    // Arizona.
    {{-14254, -4102},
     {21438, 4994},
     {12622, -20302},
     {12622, -20302},
     {12622, -20302}},
    // The Pacific.
    {{-2322, 14202},
     {-4570, -26154},
     {-4570, -26154},
     {-4570, -26154},
     {-4570, -26154}},
    // The Middle East.
    {{-29597, 30446},
     {-31018, -22430},
     {28320, 24248},
     {29790, -21950},
     {29790, -21950}},
    // Europe.
    {{-27970, 20226},
     {-30910, -27492},
     {20634, -29972},
     {30302, -12254},
     {30206, 12154}},
};

AirbasePosition SortieAirbasePosition(uint16_t theatre, uint16_t base_index) {
  return AirbasePositions[theatre][base_index];
}

uint16_t g_game_tick;
uint16_t g_game_tick_periods_elapsed;
uint16_t g_frame_delta;

uint8_t g_flight_exit_event;
uint8_t g_landing_airbase_loop_count;
uint8_t g_debrief_eject_damage_flags;
uint8_t g_debrief_ejection_map_bits;

// asm: RaiseFlightExitEvent a02b..a039
void RaiseFlightExitEvent(uint8_t event) {
  if (g_flight_exit_event < event) {
    g_flight_exit_event = event;
  }
}

// asm: RaiseFlightExitEject a8f4..a8f9 -> RaiseFlightExitEvent
void RaiseFlightExitEject(void) {
  RaiseFlightExitEvent(kFlightExitEjected);
}

void FlightExitReset(void) {
  g_flight_exit_event = 0;
}
