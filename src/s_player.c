// s_player.c: The player's aircraft (s_player.h): the controls, the flight
// model with its tables, the switches, damage, and the rules for landing,
// crashing and ejecting. The units are in s_player.h.
//
// The aircraft moves the way its nose points, and lift and gravity only raise
// or lower it besides. There is no angle of attack. Whether the wing carries
// the aircraft, and whether it stalls, goes by speed, height and g-load.

#include "s_player.h"

#include <string.h>

#include "m_math.h"
#include "retal.h"
#include "m_sfx.h"
#include "m_value.h"
#include "r_view.h"
#include "i_input.h"
#include "s_condition.h"
#include "s_entity.h"
#include "s_panelmsg.h"
#include "s_sortie.h"

FlightModelState g_flight;
FlightControlState g_flight_controls;
PlayerPose g_player;

// How much g the wing can give, in tenths, by altitude and airspeed. It holds
// back only the load that comes from banking (ComputeGLoad). The stick can ask
// for more. A row is 2048 units of altitude and a column 64 mph, starting at 0.
// From 640 mph up, FlightModelStep uses 1.5 g.
static const uint8_t kAeroMaxGLoad[8][10] = {
    // From 0, 64, 128 ... 576 mph.
    {15, 20, 33, 62, 83, 75, 15, 15, 15, 15},   // from 0 ft
    {15, 20, 30, 50, 70, 60, 15, 15, 15, 15},   // from 8,100 ft
    {15, 20, 26, 40, 60, 49, 38, 30, 15, 15},   // from 16,300 ft
    {15, 15, 15, 27, 45, 37, 36, 35, 32, 15},   // from 24,500 ft
    {15, 15, 15, 20, 29, 28, 28, 30, 30, 30},   // from 32,700 ft
    {15, 15, 15, 15, 20, 20, 20, 23, 24, 23},   // from 40,900 ft
    {15, 15, 15, 15, 15, 15, 15, 15, 20, 16},   // from 49,100 ft
    {15, 15, 15, 15, 15, 15, 15, 15, 15, 15}};  // from 57,300 ft

// The stall speed by altitude and g-load, in steps of 4 mph. A row is 1024
// units of altitude. The first column is for up to 1.4 g, and each of the
// others for 1 g more, the last for 7.5 g and over. kAeroSpeedCap has the same
// rows and columns, so change both together.
static const uint8_t kAeroStallSpeed[9][8] = {
    // To 1.4 g, 2.4 g ... 7.4 g, and over.
    {23, 44, 57, 68, 78, 88, 98, 109},          // from 0 ft
    {27, 47, 61, 74, 85, 95, 105, 115},         // from 4,000 ft
    {30, 54, 71, 85, 146, 163, 180, 187},       // from 8,100 ft
    {37, 64, 85, 105, 126, 163, 180, 187},      // from 12,200 ft
    {44, 78, 98, 105, 126, 163, 180, 187},      // from 16,300 ft
    {54, 88, 115, 126, 163, 187, 187, 204},     // from 20,400 ft
    {57, 105, 126, 163, 187, 187, 204, 238},    // from 24,500 ft
    {102, 187, 187, 204, 238, 255, 255, 255},   // from 28,600 ft
    {173, 187, 204, 221, 238, 255, 255, 255}};  // from 32,700 ft

// The highest speed that the aircraft can hold, in the same steps of 4 mph,
// rows and columns. Above it the aircraft slows down. With 0 it loses speed for
// as long as it pulls that much g at that height.
static const uint8_t kAeroSpeedCap[9][8] = {
    // To 1.4 g, 2.4 g ... 7.4 g, and over.
    {153, 149, 146, 143, 139, 0, 0, 0},  // from 0 ft
    {173, 166, 160, 149, 143, 0, 0, 0},  // from 4,000 ft
    {197, 194, 180, 156, 126, 0, 0, 0},  // from 8,100 ft
    {224, 214, 190, 156, 0, 0, 0, 0},    // from 12,200 ft
    {245, 231, 194, 0, 0, 0, 0, 0},      // from 16,300 ft
    {252, 231, 177, 0, 0, 0, 0, 0},      // from 20,400 ft
    {252, 214, 0, 0, 0, 0, 0, 0},        // from 24,500 ft
    {235, 0, 0, 0, 0, 0, 0, 0},          // from 28,600 ft
    {190, 0, 0, 0, 0, 0, 0, 0}};         // from 32,700 ft

// asm: AngleToSinCosIndex 5565..5571
// A raw angle as a table angle.
static uint16_t AngleToSinCosIndex(uint16_t raw) {
  return (raw >> 5) & kAngleEvenMask;
}

// The arrow keys in KbKeysDown: Down in byte 10 and the others in byte 9.
enum {
  kUpKeyBit = 0x80,
  kLeftKeyBit = 0x10,
  kRightKeyBit = 0x04,
  kDownKeyBit = 0x80
};

// What one pair of arrow keys asks for, of a full rate of `rate`: all of it,
// one way or the other. Both keys together ask for half, in the direction that
// the aircraft last went.
static int16_t KeyPairTarget(uint8_t positive, uint8_t negative, int16_t rate,
                             int16_t last_command) {
  if (positive && negative) {
    rate >>= 1;
    return last_command < 0 ? -rate : rate;
  }
  if (positive) {
    return rate;
  }
  return negative ? -rate : 0;
}

// How fast the arrow keys ask the aircraft to roll and pull. One key asks for a
// roll of 83 degrees a second, and Ctrl doubles that.
static void KeyboardTargets(const InputState *input, int16_t *roll_target,
                            int16_t *pitch_target) {
  uint8_t held = input->KbKeysDown[9];
  uint8_t down = input->KbKeysDown[10] & kDownKeyBit;
  int16_t roll = 4864;
  int16_t pitch = 4096;

  if (KEY_IS_DOWN(input, kScancodeCtrl) != 0) {
    roll = 9728;
    pitch = 6144;
  }
  *roll_target = KeyPairTarget(held & kLeftKeyBit, held & kRightKeyBit, roll,
                               g_flight_controls.roll_rate);
  // Down pulls the nose up, which is positive.
  *pitch_target = KeyPairTarget(down, held & kUpKeyBit, pitch,
                                g_flight_controls.pitch_scaled);
}

void FlightControlInitialize(void) {
  memset(&g_flight_controls, 0, sizeof(g_flight_controls));
}

// settled doc/game/divide-unwind.md 55dd: a range test stands in for the divide
//   fault. A quotient past 16 bits returns 0, as the unwind to 55b2
//   drops both rates for the keys.
// What one joystick axis asks for: its reading, averaged with the last one, as
// a share of `scale` at full travel. Below `dead_zone` it counts as 0. Returns
// 0 if the result does not fit 16 bits.
static uint8_t StickAxisRate(int16_t reading, int16_t *previous, int16_t scale,
                             int16_t centre, uint16_t dead_zone,
                             int16_t *rate) {
  int16_t average = AddI16(SarI16(SubI16(reading, *previous), 1), *previous);
  int32_t quotient;

  *previous = reading;
  quotient = (int32_t)average * scale / centre;
  if (quotient < -0x8000L || quotient > 0x7fffL) {
    return 0;
  }
  *rate = (int16_t)quotient;
  // The compare is unsigned, so that -0x8000, which has no positive, is not
  // lost.
  if (AbsI16(*rate) < dead_zone) {
    *rate = 0;
  }
  return 1;
}

// asm: ReadFlightControls 5571..571e
// The mouse, the joystick or the arrow keys: the first that asks for anything
// is the one that counts.
void ReadFlightControls(const InputState *input, const JoystickState *joystick,
                        uint16_t panel_lamp_flags) {
  // The longer the frame, the more the controls move in it. Control damping
  // stops that at 8 ticks, so that they stay fine on a slow machine. The
  // division at the end still takes the whole frame.
  uint16_t control_delta = g_frame_delta;
  int16_t new_roll_target;
  int16_t new_pitch_target;
  int16_t roll_target;
  int16_t pitch_target;
  int16_t pitch_scaled;
  int16_t roll_rate;
  uint16_t damping_step;
  int16_t mouse;
  int32_t dividend;
  int32_t quotient;

  if ((g_flight.player_state_flags & kPlayerStateControlDamping) != 0 &&
      control_delta >= 0x0800) {
    control_delta = 0x0800;
  }
  // The mouse: twice the distance that it moved since the last frame. Moving it
  // left rolls left, and pulling it back raises the nose.
  mouse = input->MouseX;
  roll_rate = (uint16_t)SubI16(g_flight_controls.mouse_x_previous, mouse) << 1;
  g_flight_controls.mouse_x_previous = mouse;
  mouse = input->MouseY;
  pitch_scaled = (uint16_t)SubI16(g_flight_controls.mouse_y_previous, mouse)
                 << 1;
  g_flight_controls.mouse_y_previous = mouse;
  // Then the joystick, if it is on. Full travel gives 28 for each tick, a roll
  // of 123 degrees a second, and the first seventh of the way does nothing.
  if ((roll_rate | pitch_scaled) == 0 && (joystick->AxisMask & 3) != 0) {
    uint16_t scale = control_delta >> 3;
    uint16_t dead_zone = scale >> 3;

    scale -= dead_zone;
    if (!StickAxisRate(NegI16(joystick->Axes[0]),
                       &g_flight_controls.roll_axis_previous, scale,
                       joystick->Centres[0], dead_zone, &roll_rate) ||
        !StickAxisRate(joystick->Axes[1],
                       &g_flight_controls.pitch_axis_previous, scale,
                       joystick->Centres[1], dead_zone, &pitch_scaled)) {
      roll_rate = 0;
      pitch_scaled = 0;
    }
  }
  // Then the arrow keys. A key takes hold gradually, by 128 a tick, and lets go
  // twice as fast.
  if ((roll_rate | pitch_scaled) == 0) {
    KeyboardTargets(input, &new_roll_target, &new_pitch_target);
    roll_target = AddI16(
        g_flight_controls.roll_target_previous,
        SarI16(SubI16(new_roll_target, g_flight_controls.roll_target_previous),
               1));
    pitch_target = AddI16(
        g_flight_controls.pitch_target_previous,
        SarI16(
            SubI16(new_pitch_target, g_flight_controls.pitch_target_previous),
            1));
    g_flight_controls.roll_target_previous = new_roll_target;
    g_flight_controls.pitch_target_previous = new_pitch_target;

    damping_step = roll_target != 0 ? control_delta >> 1 : control_delta;
    g_flight_controls.damped_roll =
        MoveTowardI16(g_flight_controls.damped_roll, roll_target, damping_step);
    damping_step = pitch_target != 0 ? control_delta >> 1 : control_delta;
    g_flight_controls.damped_pitch = MoveTowardI16(
        g_flight_controls.damped_pitch, pitch_target, damping_step);

    pitch_scaled = Imul16Hi(control_delta, g_flight_controls.damped_pitch);
    roll_rate = Imul16Hi(control_delta, g_flight_controls.damped_roll);
  }
  // In a stall the controls do nothing. The caller lights this lamp for an
  // ejected pilot too.
  if ((panel_lamp_flags & kPanelLampStall) != 0) {
    pitch_scaled = 0;
    roll_rate = 0;
  }
  g_flight_controls.pitch_scaled = pitch_scaled;
  g_flight_controls.roll_rate = roll_rate;
  // The pull for each tick, times 128. A result that does not fit 16 bits
  // becomes the largest that does, which happens easily: with a mouse, 256
  // counts in a frame of two ticks are enough.
  // settled doc/game/divide-unwind.md 5715: a range test stands in for the
  //   divide fault; the saturated result is the same.
  dividend = (int32_t)g_flight_controls.pitch_scaled << 15;
  if (g_frame_delta != 0) {
    quotient = dividend / (int16_t)g_frame_delta;
    if (quotient >= -0x8000L && quotient <= 0x7fffL) {
      g_flight_controls.pitch_rate = quotient;
      return;
    }
  }
  g_flight_controls.pitch_rate =
      g_flight_controls.pitch_scaled < 0 ? (int16_t)0x8000 : 0x7fff;
}

// asm: InitPlayerFlightState 4e86..4ea9 -> ResetGStrainPaletteAndRoll
// asm: ResetGStrainPaletteAndRoll 4ea9..4eb6
// asm: LoadMissionAndFly eeb2..eeb8
// asm: LoadMissionAndFly ef9e..efa2
// deliberate src/a_fly.c 4ea9: leaves the display's note of the g-strain that
//   its palette is tinted for. The player sees no difference. RunFlight selects
//   the untinted palette, the strain starts at 0, and the first frame tints
//   afresh if the note says anything else.
void FlightModelInitialize(int16_t position_x, int16_t position_z,
                           uint8_t current_mission_id, uint8_t fuel_pod_count,
                           uint8_t aircraft) {
  uint8_t fuel_loads;

  memset(&g_flight, 0, sizeof(g_flight));
  // On the ground at the given place, facing south, at 1 g.
  g_player.position.x.f = 0;
  g_player.position.y.f = 0;
  g_player.position.z.f = 0;
  g_player.position.x.i = position_x;
  g_player.position.z.i = position_z;
  g_flight.altitude = kFlightModelGroundAltitude;
  g_player.position.y.i = -kFlightModelGroundAltitude;
  g_flight.heading_raw = 0x8000;
  g_player.heading = kAngleHalfTurn;
  g_flight.load_factor = 10;
  // Four loads of 2090 pounds of fuel, and one more for each pod. Four loads
  // last 11 minutes at full throttle.
  fuel_loads = current_mission_id < kMissionZuluAlert ? fuel_pod_count : 0;
  fuel_loads += 4;
  g_flight.fuel = Mul16((uint16_t)(int8_t)fuel_loads, 2090U);
  g_flight.brakes_flags = kFlightControlExtended;
  g_flight.landing_gear_flags = kFlightControlExtended;
  // Bit 0 shows the landing gear on the aircraft's model.
  PlayerEntity()->flags = 1;
  // Without this the first frame would count as a touchdown, and at no speed
  // that is a crash.
  g_flight.player_state_flags |= kPlayerStateOnRunway;
  // The F-22, or else the F-29, which has a little less drag and better brakes,
  // and whose autopilot looks at the speed twice as often.
  if (aircraft == 0) {
    g_flight.plane_drag_coefficient = 6;
    g_flight.plane_brake_drag = 153;
    g_flight.autopilot_brake_period_mask = 0x40;
  } else {
    g_flight.plane_drag_coefficient = 5;
    g_flight.plane_brake_drag = 159;
    g_flight.autopilot_brake_period_mask = 0x20;
  }
  // Zulu Alert starts in the air: 12,000 feet over the middle of the map, in a
  // dive of 22.5 degrees, at 400 mph and full throttle.
  if (current_mission_id == kMissionZuluAlert) {
    g_player.position.x.i = 0;
    g_player.position.y.i = -3000;
    g_player.position.z.i = 0;
    g_flight.altitude = 3000;
    g_flight.pitch_raw = 0xf000;
    g_player.pitch = 0x0780;
    g_flight.engine_thrust = kFlightModelMaximumThrust;
    g_flight.airspeed = MPH(400);
    g_flight.brakes_flags = 0;
    g_flight.landing_gear_flags = 0;
    PlayerEntity()->flags = 0;
  }
  // What lies above the 16 bits of x and z. Only bit 0 of each means anything,
  // and here it is the sign: the aircraft starts inside the map.
  {
    uint16_t packed_top = ((uint16_t)g_player.position.x.i & 0xff00) |
                          ((uint16_t)g_player.position.z.i >> 8);
    packed_top = ((packed_top << 1) | (packed_top >> 15));
    g_flight.position_x_top = packed_top;
    g_flight.position_z_top = packed_top >> 8;
  }
}

// asm: ApplyThrottleDelta 9e6b..9e7f
uint16_t FlightModelApplyThrottleDelta(int16_t delta) {
  uint16_t thrust = (g_flight.engine_thrust + (uint16_t)delta);

  if (thrust >= kFlightModelMaximumThrust) {
    if (SubI16(thrust, kFlightModelMaximumThrust) < 0) {
      thrust = 0;
    } else {
      thrust = kFlightModelMaximumThrust;
    }
  }
  g_flight.engine_thrust = thrust;
  return g_flight.engine_thrust;
}

// asm: ApplyThrottleKeyStep 9e57..9e6b -> ApplyThrottleDelta
uint16_t FlightModelApplyManualThrottleDelta(int16_t delta) {
  // A throttle key ends supercruise even if the thrust then cannot change.
  g_flight.player_state_flags &= (uint8_t)~kPlayerStateSupercruise;
  if (g_flight.fuel == 0 ||
      (g_flight.damaged_systems_flags & kDamagedSysEngine) != 0) {
    return g_flight.engine_thrust;
  }
  return FlightModelApplyThrottleDelta(delta);
}

// asm: KeyEngageSupercruise 9f6e..9f85
void FlightModelEngageSupercruise(void) {
  if (g_flight.fuel != 0 &&
      (g_flight.damaged_systems_flags & kDamagedSysEngine) == 0) {
    g_flight.player_state_flags |= kPlayerStateSupercruise;
    PlayKeyClick();
  }
}

// asm: KeyToggleBrakes 9ee3..9eeb
void FlightModelToggleBrakes(void) {
  g_flight.brakes_flags ^= kFlightControlExtended;
  PlayKeyClick();
}

// asm: KeyToggleFlaps 9eeb..9efd
void FlightModelToggleFlaps(void) {
  if ((g_flight.flaps_flags & kFlightControlJammed) == 0) {
    g_flight.flaps_flags ^= kFlightControlExtended;
    PlayKeyClick();
  }
}

// asm: KeyToggleLandingGear 9efd..9f1f
void FlightModelToggleLandingGear(void) {
  // The gear moves only in the air. World Y points down.
  if (g_player.position.y.i < -kFlightModelGroundAltitude &&
      (g_flight.landing_gear_flags & kFlightControlJammed) == 0) {
    g_flight.landing_gear_flags ^= kFlightControlExtended;
    // Show or hide the gear on the aircraft's model. This flips the bit and
    // does not copy it, so the two have to start out alike
    // (FlightModelInitialize).
    PlayerEntity()->flags ^= 1;
    PlayKeyClick();
  }
}

// asm: KeyToggleAutopilot 9ec7..9ee3
void FlightModelToggleAutopilot(void) {
  PlayKeyClick();
  g_flight.autopilot_flags ^= kFlightControlExtended;
  if (g_flight.autopilot_flags == 0) {
    g_flight.brakes_flags &= (uint8_t)~kFlightControlExtended;
    return;
  }
  g_flight.player_state_flags |= kPlayerStateLevelWings;
  g_flight.autopilot_speed = g_flight.airspeed;
}

// asm: KeySetLevelWings 9f2f..9f37
void FlightModelSetLevelWings(void) {
  g_flight.player_state_flags |= kPlayerStateLevelWings;
  PlayKeyClick();
}

// Whether the flaps are out, and still there.
static uint8_t FlapsAffectAerodynamics(void) {
  return (g_flight.flaps_flags & kFlightControlSettingMask) ==
         kFlightControlExtended;
}

// The flags of the flaps or the gear, after the test against their two speeds.
// While they are out, they are marked overspeed from the first speed up. At the
// second they are torn off, for the rest of the flight.
// port-only: byte saver; the original repeats this at each use.
static uint8_t ControlSurfaceWarning(uint8_t flags, uint16_t overspeed,
                                     uint16_t jam) {
  uint8_t setting = flags & kFlightControlSettingMask;

  if ((setting & kFlightControlExtended) != 0) {
    if (g_flight.airspeed >= overspeed) {
      setting |= kFlightControlOverspeed;
    }
    if (g_flight.airspeed >= jam) {
      setting = kFlightControlJammed | kFlightControlExtended |
                kFlightControlOverspeed;
    }
  }
  return setting;
}

// Tests the flaps, which warn at 260 mph and tear off at 365, and the gear, 242
// and 325 mph.
static inline void UpdateControlSurfaceWarnings(void) {
  g_flight.flaps_flags =
      ControlSurfaceWarning(g_flight.flaps_flags, MPH(260), MPH(365));
  g_flight.landing_gear_flags =
      ControlSurfaceWarning(g_flight.landing_gear_flags, MPH(242), MPH(325));
}

// asm: ComputeBankGLoad 5450..5565
// The g-load of holding the bank, in tenths: 1.0 level, 1.4 at 60 degrees, 4.8
// at 80. It is 1 over the cosine, with a correction that makes a gentle bank
// cheap. Near 90 degrees, where that has no limit, it is 99.
static inline int8_t ComputeBankGLoad(uint16_t roll_index) {
  int16_t cosine = TrigCos(roll_index);
  int16_t quotient;
  int16_t product;
  uint16_t correction;

  if (cosine >= -9 && cosine <= 9) {
    return 99;
  }
  quotient = 327679L / cosine;
  if (quotient < 0) {
    quotient = NegI16(quotient);
  }
  if ((uint16_t)quotient >= 100) {
    return 99;
  }
  product = 20 * (int8_t)((uint16_t)cosine >> 8);
  product = AddI16(product, 0x0080);
  correction = (uint8_t)(0xf6 + (uint8_t)quotient + HiU8((uint16_t)product));
  return correction;
}

// asm: ComputeGLoad 5416..5450
// The g-load that the pilot pulls, in tenths, from -30 to 90: what the stick
// asks for, plus the load of holding the bank. If the bank asks for more than
// `threshold`, the most that the wing can give, only half of the excess counts.
static inline int8_t ComputeGLoad(int8_t threshold, uint16_t roll_index) {
  int16_t limited = SarI16_1(g_flight_controls.pitch_rate);
  int16_t sum;
  int8_t correction;
  int8_t base;

  if (limited >= 128 * 90) {
    limited = 128 * 90 - 1;
  }
  if (limited <= -128 * 90) {
    limited = -128 * 90 + 1;
  }
  base = limited / 90;
  correction = ComputeBankGLoad(roll_index);
  if (threshold < correction) {
    correction = (uint8_t)(correction + threshold) >> 1;
  }
  sum = (int16_t)correction + base;
  if (sum < -30) {
    return -30;
  }
  if (sum > 90) {
    return 90;
  }
  return sum;
}

// asm: StorePitchWithGroundLimit 53cd..5416
// Stores a new pitch. On the ground the nose sinks back to level by itself, and
// it cannot be raised or lowered far. The limit grows with the airspeed, to at
// most 11 degrees up (from 128 mph) or 1.4 degrees down.
static void StorePitchWithGroundLimit(uint16_t requested) {
  int16_t pitch = requested;
  uint16_t limit;

  if ((int16_t)g_flight.altitude > kFlightModelGroundAltitude) {
    g_flight.pitch_raw = requested;
    return;
  }
  // The nose settles: by 9 degrees a second from above, and by 35 from below.
  if (pitch >= 0) {
    uint16_t resistance = g_frame_delta >> 4;
    if ((uint16_t)pitch < resistance) {
      pitch = 0;
    } else {
      pitch = SubI16(pitch, (int16_t)resistance);
    }
  } else {
    uint32_t sum = (uint32_t)(uint16_t)pitch + (g_frame_delta >> 2);
    pitch = (uint16_t)sum;
    if (sum > 0xffffUL) {
      pitch = 0;
    }
  }
  limit = g_flight.airspeed << 1;
  if ((limit >> 8) >= 8) {
    limit = 0x07ff;
  }
  // A nose-up pitch below the limit stands. As an unsigned number a nose-down
  // one is always above it, so it gets here too, and has a limit of its own.
  if ((uint16_t)pitch >= limit) {
    if (pitch > (int16_t)limit) {
      pitch = limit;
    } else {
      if ((limit >> 8) >= 1) {
        limit = 0x0100;
      }
      if (pitch < (int16_t)(-(int16_t)limit)) {
        pitch = -(int16_t)limit;
      }
    }
  }
  g_flight.pitch_raw = pitch;
}

// What gravity takes off the high byte of the lift. That is a fall of 300 feet
// a second when there is no lift.
enum {
  kGravity = 12
};

// Takes gravity off the lift.
static int16_t ApplyAeroLiftGravityBias(uint16_t value) {
  uint16_t high = HiU8(value);

  high = (uint8_t)(high - kGravity);
  return (value & 0x00ff) | (high << 8);
}

// asm: ComputeAeroLiftAndStall 52ff..53cd
// Returns the lift less gravity, which is how fast the aircraft rises besides
// what it climbs along its nose. Also sets the speed that it can hold, and the
// STALL lamp.
//
// Above the stall speed, lift grows with the speed. Wings and nose level, 195
// mph above it carries the aircraft. Below it, lift fades to nothing at three
// quarters of the stall speed, and there the aircraft stalls. In a stall the
// nose drops by 35 degrees a second until it points straight down. From then
// on, whatever roll there is turns the aircraft's heading instead.
//
// An oddity: right below the stall speed there is enough lift to fly level,
// whatever the bank and the pitch, and right above it there is none.
static inline int16_t ComputeAeroLiftAndStall(uint16_t roll_index,
                                              uint16_t pitch_index) {
  uint8_t abs_load = g_flight.load_factor;
  uint16_t column;
  uint16_t row;
  uint16_t stall_speed;
  uint16_t speed_cap;
  uint16_t coefficient;
  int16_t roll_cos;
  int8_t pitch_cos_high;
  int8_t roll_cos_high;

  g_flight.panel_lamp_flags &= (uint8_t)~kPanelLampStall;
  if (g_flight.load_factor < 0) {
    abs_load = 0 - abs_load;
  }
  // The row and the column in the two tables. The last ones stand for
  // everything beyond them.
  abs_load = abs_load >= 5 ? (uint8_t)(abs_load - 5) : 0;
  column = abs_load / 10;
  if (column > 7) {
    column = 7;
  }
  row = HiU8(g_flight.altitude);
  row = (uint8_t)(row << 1);
  if (row >= 0x48) {
    row = 0x40;
  }
  row = (uint8_t)((row & 0x78) >> 3);
  stall_speed = (uint16_t)kAeroStallSpeed[row][column] << 5;
  if (FlapsAffectAerodynamics()) {
    stall_speed -= (23u << 5);
  }
  speed_cap = (uint16_t)kAeroSpeedCap[row][column] << 5;
  g_flight.aero_speed_cap = speed_cap;

  // The wing lifts toward the aircraft's own top, so a bank, or a steep nose,
  // takes some of the lift away.
  roll_cos = TrigCos(roll_index);
  roll_cos_high = (uint16_t)roll_cos >> 8;
  pitch_cos_high = (uint16_t)TrigCos(pitch_index) >> 8;
  coefficient = pitch_cos_high * roll_cos_high;
  coefficient <<= 1;

  if (g_flight.airspeed >= stall_speed) {
    uint16_t excess = g_flight.airspeed - stall_speed;
    int8_t scaled_speed;
    int8_t lift_high = coefficient >> 8;
    uint16_t lift;

    excess <<= 1;
    excess <<= 1;
    scaled_speed = excess >> 8;
    lift = scaled_speed * lift_high;
    return ApplyAeroLiftGravityBias(lift);
  } else {
    uint16_t deficit = g_flight.airspeed - stall_speed;
    uint16_t quarter = stall_speed >> 2;
    uint32_t sum = (uint32_t)deficit + quarter;

    // Not yet three quarters down: some lift is left.
    if (sum > 0xffffUL) {
      uint16_t quotient = ((uint32_t)(uint16_t)sum << 16) / stall_speed;
      uint16_t reduced = quotient >> 3;
      reduced = (reduced >> 1) + reduced;
      return ApplyAeroLiftGravityBias(reduced);
    }
  }

  // Stalled.
  {
    uint16_t requested = (g_flight.pitch_raw - (g_frame_delta >> 2));

    if ((int16_t)requested <= (int16_t)0xc001) {
      uint16_t old_roll = g_flight.roll_raw;
      g_flight.roll_raw = 0;
      g_flight.heading_raw += old_roll;
      requested = 0xc001;
    }
    StorePitchWithGroundLimit(requested);
    g_flight.panel_lamp_flags |= kPanelLampStall;
  }
  return -(kGravity << 8);
}

// Adds `delta` to a position, with the byte above it, so that the aircraft can
// leave the map and come back.
static void AddPositionAxis(Fp16_16 *position, uint8_t *top, int32_t delta) {
  uint32_t before = position->bits;

  position->bits += (uint32_t)delta;
  *top += (uint8_t)(position->bits < before) + (delta < 0 ? 0xff : 0);
}

// asm: IntegrateAirspeed 5260..52ff
// Changes the airspeed by the thrust less everything that slows the aircraft.
// Each point of `acceleration` is 0.4 mph a second: full thrust at 1 g is worth
// 114 mph a second, the ground 20, the brakes 60 and the flaps 6. Pointing
// straight up costs 99, and straight down gives as much.
//
// The thrust is divided by the g-load, so a hard turn costs speed. Of the 500
// of thrust, the first 135 do nothing.
static inline void IntegrateAirspeed(uint16_t pitch_index) {
  // The air gets thinner with height.
  uint8_t density = 63 - HiU8(g_flight.altitude);
  uint16_t speed_for_drag = g_flight.airspeed;
  uint32_t drag_product;
  uint16_t drag;
  int16_t acceleration;
  uint16_t load_magnitude;
  int32_t product;
  uint32_t speed_bits;
  int16_t new_speed;

  // From 580 mph up the drag is that of an aircraft 10 mph faster.
  if (speed_for_drag >= MPH(580)) {
    speed_for_drag += MPH(10);
  }
  speed_for_drag >>= 1;
  drag_product = Mul16(g_flight.plane_drag_coefficient, speed_for_drag);
  drag = (uint16_t)density + (uint8_t)(drag_product >> 8);

  acceleration = g_flight.engine_thrust - 135;
  if (acceleration < 0) {
    acceleration = 0;
  }
  // The thrust, divided by the g-load, but never by less than 1 g.
  load_magnitude = g_flight.load_factor < 0
                       ? (uint8_t)(0 - (uint8_t)g_flight.load_factor)
                       : (uint8_t)g_flight.load_factor;
  if (load_magnitude < 10) {
    load_magnitude = 10;
  }
  acceleration = ((int32_t)acceleration << 3) / (int16_t)load_magnitude;
  acceleration =
      SubI16(acceleration, (2 * (int8_t)((uint16_t)TrigSin(pitch_index) >> 8)));
  acceleration = SubI16(acceleration, (int16_t)drag);
  acceleration = SubI16(acceleration, (int16_t)(drag >> 2));
  if (g_flight.altitude <= kFlightModelGroundAltitude) {
    acceleration = SubI16(acceleration, 50);
  }
  if ((g_flight.brakes_flags & kFlightControlExtended) != 0) {
    acceleration = SubI16(acceleration, (int16_t)g_flight.plane_brake_drag);
  }
  if (FlapsAffectAerodynamics()) {
    acceleration = SubI16(acceleration, 15);
  }

  acceleration = (uint16_t)acceleration << 2;
  product = Imul16(g_frame_delta, acceleration);
  speed_bits = g_flight.airspeed_bits + ((uint32_t)product << 1);
  g_flight.airspeed_fraction = speed_bits;
  new_speed = speed_bits >> 16;
  if (new_speed < 0) {
    g_flight.airspeed = 0;
  } else if ((uint16_t)new_speed > kFlightModelMaximumAirspeed) {
    g_flight.airspeed = kFlightModelMaximumAirspeed;
  } else {
    g_flight.airspeed = new_speed;
  }
}

// Moves an angle toward level by `amount`, and not past it.
// port-only: byte saver; the original repeats this at each use.
static int16_t DecayTowardZero(int16_t value, uint16_t amount) {
  uint16_t magnitude = AbsI16(value);

  magnitude = magnitude >= amount ? (magnitude - amount) : 0;
  return value < 0 ? (0 - magnitude) : magnitude;
}

// Levels the aircraft: first the nose, by 18 degrees a second, then the wings,
// by 70. When both are level it is over.
static inline void DecayLevelWings(uint16_t frame_ticks) {
  uint16_t amount = frame_ticks << 5;

  g_flight.pitch_raw = DecayTowardZero(g_flight.pitch_raw, amount);
  if (g_flight.pitch_raw != 0) {
    return;
  }
  g_flight.roll_raw = DecayTowardZero(g_flight.roll_raw, amount << 2);
  if (g_flight.roll_raw == 0) {
    g_flight.player_state_flags &= (uint8_t)~kPlayerStateLevelWings;
  }
}

// asm: FlightModelUpdate 4eb6..5260
// The order of the steps matters: each uses what those before it have left. The
// old roll serves for the pitch, the heading and the lift, and the new roll
// comes only at the end.
void FlightModelStep(void) {
  uint16_t frame_ticks = HiU8(g_frame_delta);
  uint16_t old_roll_index;
  uint16_t pitch_index;
  uint16_t heading_index;
  int16_t pitch_command;
  int32_t product;
  int32_t projected;
  int16_t pitch_delta_rate;
  int16_t adjusted_roll;
  int8_t load_limit = 15;
  int8_t target_load;
  int16_t aero_lift_term;
  uint16_t path_step;
  Fp16_16 altitude;
  uint16_t previous_stall = g_flight.panel_lamp_flags & kPanelLampStall;

  UpdateControlSurfaceWarnings();
  // Supercruise adds 4 to the thrust each tick, and is over at full thrust.
  if ((g_flight.player_state_flags & kPlayerStateSupercruise) != 0) {
    int16_t supercruise_delta = ((int8_t)(g_frame_delta >> 8) * 4);
    uint16_t requested_thrust =
        (g_flight.engine_thrust + (uint16_t)supercruise_delta);

    FlightModelApplyThrottleDelta(supercruise_delta);
    if (requested_thrust >= kFlightModelMaximumThrust) {
      g_flight.player_state_flags &= (uint8_t)~kPlayerStateSupercruise;
    }
  }
  // At full strain the pilot has passed out, and the aircraft levels itself.
  if (HiU8(g_flight.load_strain) == 100) {
    g_flight.player_state_flags |= kPlayerStateLevelWings;
  }
  // The autopilot holds the speed that it was switched on at, but only with the
  // brakes: out when too fast, in when not. It never touches the throttle, so
  // it cannot keep the aircraft from slowing down.
  if ((g_game_tick_periods_elapsed & g_flight.autopilot_brake_period_mask) !=
          0 &&
      (g_flight.autopilot_flags & kFlightControlExtended) != 0 &&
      (int16_t)g_flight.altitude > kFlightModelGroundAltitude) {
    g_flight.brakes_flags &= (uint8_t)~kFlightControlExtended;
    if (g_flight.airspeed >= g_flight.autopilot_speed) {
      g_flight.brakes_flags |= kFlightControlExtended;
    }
  }
  // Levelling, which waits while the aircraft is in a stall.
  if ((g_flight.player_state_flags & kPlayerStateLevelWings) != 0 &&
      previous_stall == 0) {
    DecayLevelWings(frame_ticks);
  }
  // Fuel burns with the thrust, 12 pounds a second at full. With no fuel, or a
  // damaged engine, the thrust runs down instead, by 50 a second.
  {
    uint32_t burn = (uint32_t)g_flight.engine_thrust * 16 * frame_ticks;
    uint32_t fuel_bits = g_flight.fuel_bits;
    uint32_t fuel_left = fuel_bits - burn;
    uint16_t fuel_high = fuel_left >> 16;
    uint8_t decay = 1;

    if ((g_flight.damaged_systems_flags & kDamagedSysEngine) == 0) {
      g_flight.fuel_fraction = (uint16_t)fuel_left;
      decay = burn > fuel_bits || fuel_high == 0;
      g_flight.fuel = decay ? 0 : fuel_high;
    }
    if (decay) {
      uint16_t thrust_decay = frame_ticks >> 1;

      if (g_flight.engine_thrust < thrust_decay) {
        g_flight.engine_thrust = 0;
      } else {
        g_flight.engine_thrust = (g_flight.engine_thrust - thrust_decay);
      }
    }
  }
  // How fast the pull turns the nose. A pull is an acceleration, so the faster
  // the aircraft, the slower the turn, and below 250 mph the turn gets no
  // quicker. What counts is the part of the pull that a bank leaves pointing
  // up. With the wings within 45 degrees of vertical only a quarter of the pull
  // counts, unless the nose is steeper than 45 degrees.
  old_roll_index = AngleToSinCosIndex(g_flight.roll_raw);
  pitch_command = g_flight_controls.pitch_rate;
  if (((HiU8(old_roll_index) + 1) & 2) != 0 &&
      ParityEvenBits2(HiU8(g_flight.pitch_raw), 0x60)) {
    pitch_command = SarI16_2(pitch_command);
  }
  product = Imul16(pitch_command, TrigCos(old_roll_index));
  if (product >= 0x10000000L) {
    product = 0x10000000L;
  } else if (product < -0x10000000L) {
    product = -0x10000000L;
  }
  projected = SarI32_1(product);
  {
    uint16_t speed =
        g_flight.airspeed < MPH(250) ? MPH(250) : g_flight.airspeed;
    pitch_delta_rate = projected / (int32_t)(uint16_t)(speed << 2);
  }
  // The g-load that the controls ask for.
  {
    uint16_t altitude_band = (g_flight.altitude >> 8) & 0x38;
    uint8_t row_offset = altitude_band + (altitude_band >> 2);
    uint16_t speed_column = g_flight.airspeed >> 9;

    if (speed_column < 10) {
      load_limit = ((const uint8_t *)kAeroMaxGLoad)[row_offset + speed_column];
    }
  }
  target_load = ComputeGLoad(load_limit, old_roll_index);
  // Rolling slowly on the ground is always 1 g.
  if (g_flight.altitude <= kFlightModelGroundAltitude &&
      g_flight.airspeed < MPH(70)) {
    target_load = 10;
  }
  // The g-load follows by at most 0.1 g a tick. This is done in bytes, and a
  // difference of 12.8 g or more would wrap.
  {
    uint8_t excess = target_load - g_flight.load_factor;

    if ((int8_t)excess < 0) {
      excess = -excess;
    }
    if (excess > frame_ticks) {
      excess -= frame_ticks;
      if ((int8_t)(target_load - g_flight.load_factor) >= 0) {
        excess = -excess;
      }
      target_load += excess;
    }
    g_flight.load_factor = target_load;
  }
  // The new pitch. A nose that has gone past straight up or down comes back
  // from the other side, with the heading and the roll turned by half a circle.
  g_flight.pitch_raw =
      (g_flight.pitch_raw +
       (uint16_t)HiI16Shl(Imul16(pitch_delta_rate, (int16_t)g_frame_delta), 3));
  if (!ParityEvenBits2(HiU8(g_flight.pitch_raw), 0xc0)) {
    g_flight.heading_raw = AddHiU8(g_flight.heading_raw, 0x80);
    g_flight.roll_raw = AddHiU8(g_flight.roll_raw, 0x80);
    g_flight.pitch_raw = ~g_flight.pitch_raw;
    g_flight.pitch_raw = AddHiU8(g_flight.pitch_raw, 0x80);
  }
  StorePitchWithGroundLimit(g_flight.pitch_raw);
  g_player.pitch = AngleToSinCosIndex(g_flight.pitch_raw);
  pitch_index = g_player.pitch;
  // A banked aircraft turns, by a 64th of its bank in each frame, less with a
  // steep nose. An oddity: the length of the frame is not in this, so a bank
  // turns the aircraft faster on a faster machine. An aircraft on its back
  // counts as banked from there.
  adjusted_roll = g_flight.roll_raw;
  if (!ParityEvenBits2(HiU8(adjusted_roll), 0xc0)) {
    adjusted_roll = NegI16(adjusted_roll);
    adjusted_roll = AddHiU8(adjusted_roll, 0x80);
  }
  g_flight.heading_raw =
      (g_flight.heading_raw +
       (uint16_t)SarI16(Imul16Hi(adjusted_roll, TrigCos(pitch_index)), 5));
  // The part of the pull that a bank points sideways turns the heading too,
  // unless the nose is steeper than 45 degrees.
  if (ParityEvenBits2(HiU8(pitch_index), 3)) {
    uint16_t low;
    int16_t high;
    uint32_t bits;
    int8_t product_high_byte;

    product = Imul16(g_flight_controls.pitch_rate, TrigSin(old_roll_index));
    low = product;
    high = HiI16(product);
    product_high_byte = (uint16_t)high >> 8;
    if (product_high_byte >= 16) {
      high = 0x0fff;
      low = (low & 0x00ff) | 0xff00;
    } else if (product_high_byte < -16) {
      high = 0xf000;
      low &= 0x00ff;
    }
    bits = ((uint32_t)(uint16_t)high << 16) | low;
    bits <<= 3;
    g_flight.heading_raw =
        (g_flight.heading_raw + (uint16_t)Imul16Hi(bits >> 16, g_frame_delta));
  }
  // The new altitude: the lift less gravity, and the climb along the nose. The
  // distance flown is about four times what the airspeed stands for: 2500 feet
  // a second at 400 mph. The ground stops the aircraft, and ends a stall. The
  // ceiling is 65,500 feet.
  aero_lift_term = ComputeAeroLiftAndStall(old_roll_index, pitch_index);
  product = Imul16(aero_lift_term, g_frame_delta >> 4);
  altitude.bits = g_flight.altitude_bits + (uint32_t)product;

  g_player.heading = AngleToSinCosIndex(g_flight.heading_raw);
  heading_index = g_player.heading;
  product = Imul16(g_frame_delta, g_flight.airspeed);
  path_step = HiI16(product);
  product = Imul16(TrigSin(pitch_index), path_step);
  altitude.bits += (uint32_t)product;
  if (altitude.i <= kFlightModelGroundAltitude) {
    altitude.f = 0;
    altitude.i = kFlightModelGroundAltitude;
    g_flight.panel_lamp_flags &= (uint8_t)~kPanelLampStall;
  } else if (HiU8((uint16_t)altitude.i) >= 64) {
    altitude.f = 0xffff;
    altitude.i = 16383;
  }
  g_flight.altitude_bits = altitude.bits;
  // World Y is the altitude with its sign turned. Each old_pos has to be taken
  // before its coordinate moves.
  g_flight.old_pos.y = g_player.position.y.i;
  g_player.position.y.bits = 0UL - altitude.bits;
  // The new x and z: what is left of the way for the ground, along the heading.
  product = Imul16(TrigCos(pitch_index), path_step);
  path_step = HiI16Shl(product, 1);
  product = Imul16(NegI16(TrigSin(heading_index)), path_step);
  g_flight.old_pos.x = g_player.position.x.i;
  AddPositionAxis(&g_player.position.x, &g_flight.position_x_top, product);
  product = Imul16(TrigCos(heading_index), path_step);
  g_flight.old_pos.z = g_player.position.z.i;
  AddPositionAxis(&g_player.position.z, &g_flight.position_z_top, product);
  // The new roll. On the ground the same command steers, from 32 mph up.
  {
    int16_t roll_rate = g_flight_controls.roll_rate;
    int16_t delta_limit = g_frame_delta;

    if (roll_rate > delta_limit) {
      roll_rate = delta_limit;
    }
    if (roll_rate < NegI16(delta_limit)) {
      roll_rate = NegI16(delta_limit);
    }
    if (g_flight.altitude <= kFlightModelGroundAltitude) {
      if (HiU8(g_flight.airspeed) != 0) {
        g_flight.heading_raw += roll_rate;
      }
      roll_rate = 0;
    }
    g_flight.roll_raw = (g_flight.roll_raw + ((uint16_t)roll_rate << 3));
    g_player.roll = AngleToSinCosIndex(g_flight.roll_raw);
  }
  // The new airspeed. Above the speed that the aircraft can hold it falls by 75
  // mph a second.
  IntegrateAirspeed(pitch_index);
  if ((int16_t)g_flight.airspeed > (int16_t)g_flight.aero_speed_cap) {
    uint16_t decay = frame_ticks * 6;
    if ((uint16_t)(g_flight.airspeed - g_flight.aero_speed_cap) < decay) {
      g_flight.airspeed = g_flight.aero_speed_cap;
    } else {
      g_flight.airspeed -= decay;
    }
  }
}

void FlightModelPlayWarnings(void) {
  enum {
    kWarningPeriod64 = 0x40,
    kWarningPeriod128 = 0x80
  };
  uint8_t periods = g_game_tick_periods_elapsed;

  if ((periods & kWarningPeriod64) == 0) {
    return;
  }
  if ((g_flight.panel_lamp_flags & kPanelLampStall) != 0) {
    PlayEventCueGated(kSfxCueStallWarning);
  } else if ((g_flight.player_state_flags & kPlayerStateLevelWings) != 0 ||
             ((periods & kWarningPeriod128) != 0 &&
              (g_flight.autopilot_flags & kFlightControlExtended) != 0)) {
    PlayEventCueGated(kSfxCueAutopilot);
  }
}

// The war zone is the whole map, which is as far as 16-bit coordinates go.
// Beyond the edge a coordinate wraps to the other side, and its top bit then no
// longer agrees with bit 0 of the byte above it.
void FlightModelUpdateWarZoneFlag(void) {
  uint8_t crossed =
      (g_flight.position_x_top ^ ((uint16_t)g_player.position.x.i >> 15)) |
      (g_flight.position_z_top ^ ((uint16_t)g_player.position.z.i >> 15));

  g_flight.player_state_flags &= (uint8_t)~kPlayerStateOutOfWarZone;
  if ((crossed & 1) != 0) {
    g_flight.player_state_flags |= kPlayerStateOutOfWarZone;
  }
}

// How long the messages about damage stay, 325 seconds. The low byte is free
// for what the original puts there.
enum {
  kDamageMessageTime = 0x7f00
};

// asm: UpdateDamageEffects 4209..42bd
void FlightModelUpdateDamage(void) {
  uint16_t bleed;

  if ((uint8_t)g_flight.damaged_systems_flags == 0) {
    return;
  }
  if ((g_flight.damaged_systems_flags & kDamagedSysFuelBleedMask) == 0) {
    // Neither critical nor on fire: just say so, for the next 5 minutes.
    // (4214.)
    PostPanelMessage(kPanelMessageStructureDamage, kDamageMessageTime);
    return;
  }
  // Critical or on fire: the fuel leaks, 800 pounds a second, so that full
  // tanks are empty in 10 seconds.
  bleed = (int16_t)(int8_t)(g_frame_delta >> 8) << 3;
  if (g_flight.fuel < bleed) {
    g_flight.fuel = 0;
  } else {
    g_flight.fuel -= bleed;
  }
  // On fire: sound the alarm, close the gate to every other sound, and tell the
  // pilot to eject. The low bytes of this message's time and of the one below
  // are what the original happened to have in a register.
  if ((g_flight.damaged_systems_flags & kDamagedSysOnFire) != 0) {
    g_flight.player_state_flags &= (uint8_t)~kPlayerStateSupercruise;
    if (g_view.mode == kViewModeEjected) {
      return;
    }
    PlayEventCueGated(kSfxCueFireAlarm);
    g_event_cue_gate_open >>= 1;
    PostPanelMessage(kPanelMessageEject, kDamageMessageTime | kSfxCueFireAlarm);
    return;
  }
  PostPanelMessage(kPanelMessageStructureDamage,
                   (kDamageMessageTime | (bleed & 0xff)));
}

// asm: IntegrateGStrain 571e..575d
// From 5.0 g up the pilot blacks out, and from -2.4 g down sees red, in 2
// seconds. In between it fades as fast. The low byte goes to -100 for the first
// and 100 for the second, and the high byte counts from 0 to 100 for either.
void FlightModelIntegrateGStrain(void) {
  int8_t direction = g_flight.load_strain;
  uint8_t magnitude = g_flight.load_strain >> 8;

  if (g_flight.load_factor <= -24) {
    if ((uint8_t)direction != 100) {
      ++direction;
    }
    if (magnitude < 100) {
      ++magnitude;
    }
  } else if (g_flight.load_factor >= 50) {
    if ((uint8_t)direction != (uint8_t)-100) {
      --direction;
    }
    if (magnitude < 100) {
      ++magnitude;
    }
  } else {
    if (direction < 0) {
      ++direction;
    } else if (direction > 0) {
      --direction;
    }
    if (magnitude > 0) {
      --magnitude;
    }
  }
  g_flight.load_strain =
      (uint16_t)(uint8_t)direction | ((uint16_t)magnitude << 8);
}

uint8_t g_event_cue_gate_open;

void PlayEventCueGated(uint8_t cue) {
  if (g_event_cue_gate_open == kSfxGateOpen) {
    SfxCue(kSfxSetChannelCue | cue, kSfxChannelEvent);
  }
}

// 0 while the aircraft is stopped on a runway, and 0xff otherwise.
// CheckGroundContact sets this every frame, and EjectKeyEndsFlight reads it.
// (SharedScratchByte, fb3d.)
static uint8_t g_shared_scratch_byte = 0xff;

// Ends the flight by `event`, unless the ground is switched off. Returns 0, for
// CheckGroundContact.
static uint8_t EndFlightOnGround(uint8_t event) {
  if ((g_collision_disable_flags & kCollisionDisableGround) == 0) {
    RaiseFlightExitEvent(event);
  }
  return 0;
}

// Which of the theatre's five airstrips the player is over: 5 for base 0, down
// to 1 for base 4, or 0 for none. Each is 600 feet to either side of the base's
// point, and from 200 feet north of it to 2 miles south. The runway in the
// picture is not what is tested. The bases' positions are in s_sortie.c.
static inline uint8_t AirstripUnderPlayer(void) {
  uint16_t remaining;

  for (remaining = 5; remaining != 0; --remaining) {
    AirbasePosition base =
        SortieAirbasePosition(g_current_theatre, (5 - remaining));

    if ((uint16_t)(base.x - g_player.position.x.i + 150) < 300 &&
        (uint16_t)(base.z - g_player.position.z.i + 50) < 2600) {
      break;
    }
  }
  return remaining;
}

// asm: CheckGroundContact 9460..953f
// The order of the tests decides which exit event a bad landing gets.
// deliberate D022 953f: return 1 replaces the fallthrough to banner drawing;
//   a_fly.c calls cockpit.c:CockpitDrawGroundedBanner (953f..9593) only on that
//   result, at the original fly.inc call site at f267.
uint8_t CheckGroundContact(void) {
  uint8_t airstrip;
  uint16_t pitch_window;

  g_shared_scratch_byte = 0xff;
  if (g_player_alive_flag != 1) {
    return 0;
  }
  // In the air.
  if (g_player.position.y.i < -kFlightModelGroundAltitude) {
    g_flight.player_state_flags &= (uint8_t)~kPlayerStateOnRunway;
    return 0;
  }
  // A critically damaged aircraft breaks up.
  if ((g_flight.damaged_systems_flags & kDamagedSysCritical) != 0) {
    return EndFlightOnGround(kFlightExitGroundCrash);
  }
  airstrip = AirstripUnderPlayer();
  if (airstrip == 0) {
    return EndFlightOnGround(kFlightExitGroundCrash);
  }
  g_landing_airbase_loop_count = airstrip;  // the debrief reads it so
  // The wings must be level, within 5 degrees.
  if (((g_player.roll + 0x001c) & kAngleMask) >= 0x0038) {
    return EndFlightOnGround(kFlightExitGroundCrash);
  }
  g_flight.roll_raw = 0;
  // So must the nose, the more so the slower the aircraft: within 10 degrees
  // from 110 mph up, and 1 degree at 11 mph.
  pitch_window =
      ((g_flight.airspeed < MPH(110) ? g_flight.airspeed : MPH(110)) >> 4);
  if (((g_player.pitch + pitch_window) & kAngleMask) >
      (uint16_t)(pitch_window << 1)) {
    // That does not count once the aircraft is rolling, or it could not take
    // off.
    if ((g_flight.player_state_flags & kPlayerStateOnRunway) != 0) {
      return 0;
    }
    return EndFlightOnGround(kFlightExitGroundCrash);
  }
  if ((g_flight.player_state_flags & kPlayerStateOnRunway) == 0) {
    // Coming down at less than 5 mph is falling, not landing.
    if (g_flight.airspeed < MPH(5)) {
      return EndFlightOnGround(kFlightExitGroundCrash);
    }
    // This sounds even if one of the tests below ends in a crash.
    PlayEventCueGated(kSfxCueTouchdown);
  }
  // Braking against 70 percent of the thrust or more.
  if ((g_flight.brakes_flags & kFlightControlExtended) != 0 &&
      g_flight.engine_thrust >= THRUST_PERCENT(70)) {
    return EndFlightOnGround(kFlightExitLandingFault);
  }
  // The gear must be down.
  if (((g_flight.landing_gear_flags ^ 2) & 3) != 0) {
    return EndFlightOnGround(kFlightExitGroundCrash);
  }
  // Faster than 326 mph. The gear is torn off at 325, so this hardly ever
  // counts.
  if (g_flight.airspeed > MPH(326)) {
    return EndFlightOnGround(kFlightExitLandingFault);
  }
  g_flight.player_state_flags |= kPlayerStateOnRunway;
  if (g_flight.airspeed != 0) {
    return 0;
  }
  // Stopped. The eject key can now end the flight.
  g_shared_scratch_byte = 0;
  return 1;
}

// asm: KeyEject 9fb9..9fca
// asm: KeyEject a01b..a02b -> RaiseFlightExitEvent
uint8_t EjectKeyEndsFlight(uint8_t under_parachute) {
  if (g_shared_scratch_byte == 0) {
    // Head to head, with targets left, this is an ordinary press of the eject
    // key.
    if (!IS_HEAD_TO_HEAD(g_current_mission_id) ||
        (g_flight.player_state_flags & kPlayerStateMissionComplete) != 0) {
      RaiseFlightExitEvent(kFlightExitEndedOnGround);
      return 1;
    }
  }
  if (under_parachute) {
    RaiseFlightExitEject();
    return 1;
  }
  return 0;
}

// asm: KeyEject 9fd2..9ff9
uint8_t EjectKeyConfirm(void) {
  // Head to head has no parachute.
  if (IS_HEAD_TO_HEAD(g_current_mission_id)) {
    RaiseFlightExitEject();
    return 0;
  }
  // What the debrief goes by: the damage, and which half of the map the
  // aircraft is over. Bit 7 is set in the west, and bit 6 in the south.
  g_debrief_eject_damage_flags = g_flight.damaged_systems_flags;
  {
    uint16_t packed = LoadLe16(&g_flight.position_x_top);
    uint16_t high = packed >> 8;

    high = (uint8_t)((high >> 1) | (uint8_t)(high << 7));
    packed = (high << 8) | (packed & 0x00ff);
    packed = (packed >> 1) | ((packed & 1u) << 15);
    g_debrief_ejection_map_bits = packed >> 8;
  }
  // Stop the fire alarm. Only an open gate lets the silence through.
  if (g_event_cue_gate_open == kSfxGateClosed) {
    ++g_event_cue_gate_open;
    PlayEventCueGated(kSfxCueNone);
  }
  return 1;
}
