// a_fly.h: The flight: loading a mission, running it frame by frame until it
// ends, and returning what happened.
//
// A frame runs in this order. The controls are read and the player's aircraft
// moves. The camera is placed, the background drawn, and the objects in sight
// are listed. Traffic, missiles and decoys move. The world is drawn. Then come
// hits and damage, the enemy fighters, the mission's objective, the cockpit,
// and the test for landing or crashing. Last, the keys are acted on. The flight
// ends when something has raised a flight exit event (s_sortie.h). If it goes
// on, the next frame begins by showing this one.
//
// Keep this order. The steps share one stream of random numbers, so moving a
// step that draws one changes everything that happens after it.
#ifndef RETAL_A_FLY_H
#define RETAL_A_FLY_H

#include <stdint.h>

#include "c_campaign.h"

// 1 in the profiling images, which measure flights and print the result when
// the program ends (a_profile.h).
#ifndef RETAL_PROFILE_OUTPUT
#define RETAL_PROFILE_OUTPUT 0
#endif  // RETAL_PROFILE_OUTPUT

// Options for the flights of this run of the program, set once from the command
// line. The original has none of them. All but the collision switch fly a fixed
// number of frames for profiling or testing, and then the program ends. A count
// of 0 means that the option is off.
typedef struct FlightSessionOptions {
  // Frames of a banked arc, drawn but never shown. The pose at the end is
  // printed, to compare it with the DOS program's (tools/regress.py).
  uint16_t profile_frames;
  // Frames of the same arc on the screen, with the view keys working.
  uint16_t arc_watch_frames;
  // Ends the flight after its first frame.
  uint8_t one_frame;
  // A test flight of one frame with the cannon fired, an explosion ahead and
  // the missile camera selected.
  uint8_t combat_smoke;
  // The collisions that the /N switch turns off, as kCollisionDisable bits
  // (s_sortie.h, doc/game/collision.md).
  uint8_t collision_disable_flags;
  // port-only: diagnostic sampler through the complete interactive frame.
  uint16_t game_profile_frames;
  // port-only: timed live frames with the normal IRQs, tick sampling and flip.
  uint16_t live_flight_frames;
} FlightSessionOptions;
extern FlightSessionOptions g_flight_session;

// The grid of dots on the ground, which the X key switches: bit 0 of the pilot
// log's flight options byte. Bits 6 and 7 of the same byte are the sound mode
// (m_sfx.h), so change only this bit.
enum {
  kFlightOptionGroundGrid = 0x01
};

// Mutes the speaker if the pilot log's sound mode is silent, and unmutes it
// otherwise.
void ApplySoundModeFromOptions(void);

// Flies Zulu Alert, the quick-start mission, straight from the command line, as
// a pilot of rank 1 in the F-22 over theatre 0 (Arizona). It sets the machine
// up and restores it itself. Its result is the program's exit code.
int RunZuluAlert(void);

// Flies the mission that `request` describes, from loading it to the frame on
// which it ends, and fills in `result` for the debrief. A head-to-head match is
// one call, with all its lives. The display and the interrupts must already be
// set up, and are left as they are. Returns kMissionRunOk, or a nonzero status
// if the flight could not start.
int RunCampaignMission(const MissionLaunchRequest *request,
                       MissionFlightResult *result);

#endif  // RETAL_A_FLY_H
