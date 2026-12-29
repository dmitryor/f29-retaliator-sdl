// s_condition.h: Bit and code values that describe the player's flight: the
// player state flags, the damaged systems, the warning lamps, and the reasons
// a flight ends. They are apart from the modules that own the variables,
// because the campaign and the frontend need the values without the
// simulation.
#ifndef RETAL_S_CONDITION_H
#define RETAL_S_CONDITION_H

// The player state flags: where the aircraft is, and what the pilot has
// switched. (g_flight.player_state_flags, s_player.h.)
enum {
  // Off the map. Worked out from the position every frame until the pilot
  // ejects.
  kPlayerStateOutOfWarZone = 0x01,
  // The Z key: the throttle runs up to full by itself, and then this ends.
  kPlayerStateSupercruise = 0x02,
  kPlayerStateMfdsOff = 0x04,  // the M key
  kPlayerStateMissionComplete = 0x08,
  // Down on a runway. A flight starts with it set, or its first frame on the
  // ground would be judged as a landing.
  kPlayerStateOnRunway = 0x10,
  // The aircraft is being brought level: by the autopilot, by the L key, or
  // because the pilot has passed out.
  kPlayerStateLevelWings = 0x20,
  kPlayerStateHudOff = 0x40,  // the H key
  // The '.' key: after a slow frame the controls move no further than they
  // would in 8 game ticks.
  kPlayerStateControlDamping = 0x80
};

// The aircraft's damaged systems. The low byte is damage that lasts for the
// rest of the flight. The high byte has the same bits for temporary faults,
// which the next self-diagnostics clears. (g_flight.damaged_systems_flags.)
enum {
  kDamagedSysComms = 0x0001,    // most panel messages stop
  kDamagedSysWeapons = 0x0002,  // no missiles or bombs; the cannon still fires
  kDamagedSysRadar = 0x0004,    // nothing on the radars and the target display
  kDamagedSysEngine = 0x0008,   // the throttle is dead, the thrust runs down
  // Has an effect only as a temporary fault, in the high byte: static on the
  // missile camera.
  kDamagedSysCamera = 0x0010,
  // After 15 seconds everything fails, and any touch of the ground is a
  // crash.
  kDamagedSysCritical = 0x0020,
  // The HUD goes blank. As a temporary fault it loses only the pitch ladder.
  kDamagedSysInstruments = 0x0040,
  kDamagedSysOnFire = 0x0080,         // the fire alarm, and the message EJECT
  kDamagedSysFuelBleedMask = 0x00a0,  // either of these leaks fuel
  // A temporary fault of the radar (kDamagedSysRadar in the high byte): the R
  // key does not change its range.
  kDamagedSysRadarFault = 0x0400
};

// The panel's warning lamps, in the order of kPanelLamps in cockpit.c, which
// has a row for each bit. (g_flight.panel_lamp_flags.)
enum {
  // Worked out by the cockpit while it draws, and never set in
  // g_flight.panel_lamp_flags: a scope shows an enemy, or one has a lock.
  kPanelLampThreat = 0x01,
  // These two are the switches as well as the lamps: setting the bit turns
  // the system on.
  kPanelLampStealth = 0x02,
  kPanelLampEcm = 0x04,
  kPanelLampStall = 0x08,          // too slow to fly
  kPanelLampMissileLaunch = 0x10,  // for 0.8 seconds after a launch
  kPanelLampEnemyLock = 0x20,      // for half a second after the last lock
  // The two FIRE lamps, the lower in bit 6 and the upper in bit 7. While the
  // aircraft is burning or critically damaged, one or both come on at random.
  // Total systems failure sets both. They then flash for the rest of the
  // flight.
  kPanelLampFire = 0xc0
};

// Why a flight ended. If there are several reasons in one frame the highest
// code counts, so the order matters. (g_flight_exit_event, s_sortie.h.)
enum {
  kFlightExitEjected = 1,
  kFlightExitEndedOnGround = 5,  // Esc, stopped on a runway
  kFlightExitGroundCrash = 7,    // hit the ground, or a landing went wrong
  kFlightExitCollision = 9,      // flew into something
  kFlightExitNuked = 12,         // caught in a nuclear explosion
  kFlightExitLandingFault = 15,  // landed too fast, or braked under power
  // Head to head: added to the code once the opponent has acknowledged the
  // player's death.
  kFlightExitPeerEcho = 0x80
};

#endif  // RETAL_S_CONDITION_H
