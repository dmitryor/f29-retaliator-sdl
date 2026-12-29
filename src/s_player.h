// s_player.h: The player's aircraft: the controls, the flight model that turns
// them into motion, the switches (brakes, flaps, landing gear, autopilot), what
// damage does to the aircraft, and the rules for landing, crashing and
// ejecting.
//
// Each frame ReadFlightControls turns the mouse, the stick and the keys into
// commands, and FlightModelStep moves the aircraft by them. CheckGroundContact
// then judges how it meets the ground.
//
// Units, here and in s_player.c:
//
//   airspeed       8 for 1 mph
//   altitude       world units of 4 feet, and 20 when on the ground
//   thrust         0 to 500
//   g-load         tenths of g
//   raw angle      0x10000 for the full circle, for exact arithmetic
//   g_frame_delta  the length of the frame, 256 for each tick (100 a second)
//
// Pitch is positive with the nose up, and roll and heading are positive to the
// left. g_player has the angles as the table angles that everything else reads
// (retal.h).
#ifndef RETAL_S_PLAYER_H
#define RETAL_S_PLAYER_H

#include <stdint.h>

#include "i_input.h"
#include "retal.h"
#include "m_value.h"

enum {
  // The limits of the flight model: on the ground, and 1024 mph.
  kFlightModelGroundAltitude = 20,
  kFlightModelMaximumAirspeed = 8191,
  kFlightModelMaximumThrust = 500,
  // Bits of the flags of the brakes, the flaps and the landing gear, and of the
  // autopilot, which uses only Extended.
  kFlightControlJammed = 0x01,     // torn off by speed, for good
  kFlightControlExtended = 0x02,   // out or down, or on
  kFlightControlOverspeed = 0x04,  // out, and the aircraft too fast for it
  kFlightControlSettingMask = 0x03
};

// A thrust given in percent of the most there is.
#define THRUST_PERCENT(percent) ((percent) * (kFlightModelMaximumThrust / 100))

// What the controls were on the last frame, and what they command on this one.
typedef struct FlightControlState {
  // The mouse's position, to tell how far it moves in a frame.
  int16_t mouse_x_previous;
  int16_t mouse_y_previous;
  // The joystick's last reading. The next is averaged with it.
  int16_t roll_axis_previous;
  int16_t pitch_axis_previous;
  // What the arrow keys asked for last. The next is averaged with it.
  int16_t roll_target_previous;
  int16_t pitch_target_previous;
  // Where the keys have got to, on the way to what they ask for.
  int16_t damped_roll;
  int16_t damped_pitch;
  // The commands: the roll for this frame, in steps of 8 raw angle units, the
  // pull for this frame, and the same pull for each tick, times 128.
  int16_t roll_rate;
  int16_t pitch_scaled;
  int16_t pitch_rate;
} FlightControlState;

// The state of the aircraft. Its position and table angles are in g_player.
typedef struct FlightModelState {
  // Where the aircraft was on the last frame. Hits are looked for along the
  // way from there to where it is now.
  Vec3 old_pos;
  // The byte above the 16 bits of the position's x and z. The aircraft is off
  // the map when bit 0 differs from the coordinate's top bit. Keep the two
  // together: ejecting reads them as one word.
  uint8_t position_x_top;
  uint8_t position_z_top;
  // Altitude, airspeed and fuel are kept to 1/65536: each is one 32-bit number
  // whose upper word is the value.
  union {
    struct {
      uint16_t altitude_fraction;
      uint16_t altitude;
    };
    uint32_t altitude_bits;
  };
  union {
    struct {
      uint16_t airspeed_fraction;
      uint16_t airspeed;
    };
    uint32_t airspeed_bits;
  };
  uint16_t pitch_raw;  // raw angles, as every _raw here
  uint16_t heading_raw;
  uint16_t roll_raw;
  int8_t load_factor;      // the g-load, in tenths of g
  uint16_t engine_thrust;  // 0..500
  union {
    struct {
      uint16_t fuel_fraction;
      uint16_t fuel;
    };
    uint32_t fuel_bits;
  };
  // kDamagedSys bits (s_condition.h): the low byte is broken for the rest of
  // the flight, the high byte has temporary faults.
  uint16_t damaged_systems_flags;
  uint16_t aero_speed_cap;  // the speed that can be held at this height and g
  // How far the pilot is into a blackout or a redout. The high byte is how far,
  // 0 to 100, and the low byte which: -100 for blackout to 100 for redout.
  uint16_t load_strain;
  uint8_t panel_lamp_flags;    // kPanelLamp bits (s_condition.h)
  uint8_t player_state_flags;  // kPlayerState bits (s_condition.h)
  uint8_t autopilot_flags;     // kFlightControl bits, as the next three
  uint8_t brakes_flags;
  uint8_t flaps_flags;
  uint8_t landing_gear_flags;
  // The first three of these depend on the aircraft, F-22 or F-29.
  uint8_t plane_drag_coefficient;
  uint8_t plane_brake_drag;
  uint8_t autopilot_brake_period_mask;  // how often it looks at the speed
  uint16_t autopilot_speed;             // the airspeed it holds
} FlightModelState;

// Puts the aircraft on the ground at (position_x, position_z), facing south and
// undamaged, ready for take-off. Zulu Alert starts in the air instead. A
// campaign mission adds a load of fuel for each of the `fuel_pod_count` pods.
// `aircraft` is 0 for the F-22, and anything else for the F-29.
void FlightModelInitialize(int16_t position_x, int16_t position_z,
                           uint8_t current_mission_id, uint8_t fuel_pod_count,
                           uint8_t aircraft);

// Forgets the control inputs that are remembered from frame to frame.
void FlightControlInitialize(void);

// Reads this frame's roll and pitch commands into g_flight_controls. The first
// of the mouse, the joystick and the arrow keys that moves the aircraft is the
// only one read. Nothing moves it while `panel_lamp_flags` has the STALL lamp
// on. The control damping of the '.' key keeps a slow frame from making the
// controls coarser.
void ReadFlightControls(const InputState *input, const JoystickState *joystick,
                        uint16_t panel_lamp_flags);

// Changes the thrust by `delta`, stopping at 0 and at the maximum, and returns
// the new thrust.
uint16_t FlightModelApplyThrottleDelta(int16_t delta);

// What the throttle keys do. It always ends supercruise. The thrust then
// changes by `delta`, unless the fuel is gone or the engine is damaged. Returns
// the thrust.
uint16_t FlightModelApplyManualThrottleDelta(int16_t delta);

// Runs the thrust up to full, over the next frames. It does nothing without
// fuel or with a damaged engine.
void FlightModelEngageSupercruise(void);

// The aircraft's switches. Each clicks, but a switch that cannot move does not.
// Flaps and gear that too much speed has torn off cannot, and the gear cannot
// on the ground. Switching the autopilot on levels the aircraft and holds its
// present speed; switching it off puts the brakes in.
void FlightModelToggleBrakes(void);
void FlightModelToggleFlaps(void);
void FlightModelToggleLandingGear(void);
void FlightModelToggleAutopilot(void);
void FlightModelSetLevelWings(void);

// Moves the aircraft by one frame: its angles, g-load, speed and position. Also
// burns fuel, tears off flaps or gear at too high a speed, and lights the STALL
// lamp. It does not judge a landing or a crash (CheckGroundContact), and makes
// no sound (FlightModelPlayWarnings). ReadFlightControls has to come first.
void FlightModelStep(void);

// Sounds the cockpit's warnings: the stall warning every 64 ticks, or else the
// autopilot's tone, every 64 ticks while levelling and every 128 with the
// autopilot on. Do not call it after ejecting.
void FlightModelPlayWarnings(void);

// Sets kPlayerStateOutOfWarZone while the aircraft is outside the square of the
// map, and clears it inside. Do not call it after ejecting: the debrief asks
// where the pilot left the aircraft.
void FlightModelUpdateWarZoneFlag(void);

// What damage goes on doing, for one frame: it leaks fuel, ends supercruise,
// sounds the fire alarm, and keeps the message about it on the panel. The rest
// is CombatUpdatePlayerDamage in s_combat.c, which must be called after this.
void FlightModelUpdateDamage(void);

// Builds the pilot's blackout or redout by one step, or lets it fade. Call it
// once for each odd tick, 50 times a second. In the original the timer
// interrupt does.
void FlightModelIntegrateGStrain(void);

// The aircraft's position and angles, for every module to read. FlightModelStep
// moves them.
extern PlayerPose g_player;

extern FlightModelState g_flight;
extern FlightControlState g_flight_controls;

// Whether PlayEventCueGated may play anything. The fire alarm closes this, so
// that no other sound cuts it off, and ejecting opens it again.
enum {
  kSfxGateClosed = 0,
  kSfxGateOpen = 1
};
extern uint8_t g_event_cue_gate_open;

// Plays `cue` on the channel of the event sounds, unless the fire alarm has it.
// kSfxCueNone silences the channel.
void PlayEventCueGated(uint8_t cue);

// Landing, crashing and ejecting.

// Judges how the aircraft meets the ground this frame. In the air it does
// nothing. On the ground it sets kPlayerStateOnRunway, or raises an exit event:
// a crash, or a landing fault. (kCollisionDisableGround stops only those
// events.) Returns 1 while the aircraft is stopped on a runway.
//
// For a good landing the aircraft must be on one of the theatre's five
// airstrips, level, with the gear down, at 5 to 326 mph, and not critically
// damaged. How fast it was coming down does not count.
//
// EjectKeyEndsFlight goes by this call's result, so this has to run before the
// frame's keys. In the original it also draws the "landed" banner. Here the
// caller does (D022).
uint8_t CheckGroundContact(void);

// The eject key where one press ends the flight: the aircraft is stopped on a
// runway, or the pilot is `under_parachute`. Head to head may leave from a
// runway only once all targets are done. Returns 1 if the press ended the
// flight, by an exit event.
uint8_t EjectKeyEndsFlight(uint8_t under_parachute);

// The second press of the eject key. In head to head it ends the flight and
// returns 0. Otherwise the pilot is out: it notes what the debrief needs
// (s_sortie.h), stops the fire alarm and returns 1, and the caller has to
// switch to the parachute's view.
uint8_t EjectKeyConfirm(void);

#endif  // RETAL_S_PLAYER_H
