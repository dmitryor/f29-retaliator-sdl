// r_frame.h: Drawing one frame of the 3-D world: the horizon, the ground
// dots, the scene's objects, the player's aircraft and the explosions, in
// the order that makes nearer things cover farther ones.
//
// A frame is drawn in two steps. The first draws the background and lists
// the objects in view, sorted by depth. The second draws them. The world
// moves in between, so an object is drawn where it was before it moved, but
// an explosion that starts in this frame already shows.
#ifndef RETAL_R_FRAME_H
#define RETAL_R_FRAME_H

#include <stdint.h>

// Diagnostic counts of the last frame drawn.
typedef struct FlightFrameResult {
  uint16_t dots_drawn;      // ground dots drawn
  uint16_t visited_count;   // objects examined
  uint16_t visible_count;   // of those, in view
  uint16_t rendered_count;  // objects drawn
} FlightFrameResult;

// Written only in builds with RETAL_FRAME_COUNTERS (retal.h).
extern FlightFrameResult g_flight_frame_result;

// The first step: draws the sky, the ground and its grid of dots, then lists
// what the camera sees. Bit 0 of `flight_options` turns the grid on. It also
// gives the player's Entity this frame's position, which enemy missiles
// steer by, so it must come before the missiles move. ViewSetup must have
// placed the camera.
void FlightFrameCullCombat(uint8_t flight_options);

// The second step: adds the explosions to the list and draws it.
void FlightFrameDrawCombat(void);

// Both steps at once, without explosions, with the player's aircraft always
// drawn. Not part of the game: the profile switches use it to draw a frame
// from a fixed pose.
void FlightFrameDrawFixed(uint16_t flight_options);

// Draws the view from the most recently fired player missile into the
// 64 x 52 window of the missile MFD, with a crosshair. A player missile must
// be in flight. It leaves the camera on the missile, and the list of what is
// in view as the missile sees it, until the next frame.
void FlightFrameDrawMissileMfd(void);

#endif  // RETAL_R_FRAME_H
