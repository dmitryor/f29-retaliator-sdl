// s_mission.h: Mission objectives: what has to be destroyed for a mission to
// count as completed, and the test of whether it has been.
//
// Every mission has a script: a short list of conditions, such as "at least
// three of this class destroyed", "none of this class left" or "the one at this
// place destroyed", and then the mission's score. All the conditions have to
// hold.
//
// The flight asks every 256 ticks (2.6 seconds) until the objective is met, and
// once more for the debrief.
#ifndef RETAL_S_MISSION_H
#define RETAL_S_MISSION_H

#include <stdint.h>

// Tests the current mission's objective. Returns the mission's score if it is
// met, and otherwise 0. For head to head the score is 0 too, so ask
// MissionObjectiveMet there.
//
// `*trailing_byte`, which may be null, gets the score too. If the objective is
// not met it gets the last byte of the condition that failed, as in the
// original, which the debrief does not use.
uint8_t MissionObjectiveEvaluate(uint8_t *trailing_byte);

// Whether mission `mission_id`'s objective holds.
uint8_t MissionObjectiveMet(uint8_t mission_id);

#endif  // RETAL_S_MISSION_H
