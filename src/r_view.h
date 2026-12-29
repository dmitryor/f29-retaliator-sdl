// r_view.h: The view: which of the thirteen view modes is selected, the
// part of the screen the world is drawn in, and where the camera is and
// which way it looks.
//
// A view mode decides two things. One is the viewport: the cockpit modes
// keep the lower part of the screen for the instrument panel, the external
// modes use all of it. The other is the camera: in the pilot's seat looking
// forward, back or to a side; or outside the aircraft, behind it, to its
// north or south, high above it, or behind the last missile fired.
#ifndef RETAL_R_VIEW_H
#define RETAL_R_VIEW_H

#include <stdint.h>

#include "retal.h"
#include "m_value.h"

// The view modes, with the keys that select them (ViewKeyToMode). The order
// matters: the tables at the top of r_view.c go by it, and some code tests a
// range, such as "before kViewModeBehindPlane" for the views from inside the
// aircraft. (ViewModeCameraTable, a6bd.)
enum ViewMode {
  kViewModeCockpit = 0,         // F1   ahead, over the panel
  kViewModeCockpitRear,         // F2   back, over a panel of its own
  kViewModeCockpitLeft,         // F3   out of the left side
  kViewModeCockpitRight,        // F4   out of the right side
  kViewModeFullScreen,          // F5   ahead, with nothing of the cockpit
  kViewModeBehindPlane,         // F6   from behind the aircraft
  kViewModeLookingNorth,        // F7   from the south of it
  kViewModeLookingSouth,        // F8   from the north of it
  kViewModeSatellite,           // F9   straight down on it
  kViewModeBehindMissile,       // F12  from behind the last missile fired
  kViewModeCockpitNoPanel,      // F10  ahead, over only the panel's top rows
  kViewModeCockpitRearNoPanel,  // F11  back, the same
  kViewModeEjected,             // under the parachute, after ejecting
  kViewModeCount
};

// The part of the screen the world is drawn in. It starts at the top left
// corner of the screen.
typedef struct ViewportState {
  int16_t right_x;              // its last column
  uint16_t bottom_y_exclusive;  // the first row below it
  // Where a point straight ahead of the camera is drawn.
  int16_t center_x;
  int16_t center_y;
  // The offset, in the Seg4 region, of the instrument panel picture drawn
  // below the viewport.
  uint16_t panel_art_offset;
} ViewportState;

// The camera. Its angles run the opposite way from an Entity's. Its roll is
// also opposite to the player's, which grows as the right wing goes up.
typedef struct CameraState {
  FpVec3 position;
  Angle pitch_idx;    // grows as it tilts up
  Angle heading_idx;  // grows anticlockwise from north
  Angle roll_idx;     // grows as its right side goes down
  // Built from the angles (ViewComputeMatrix). It turns an offset from the
  // camera in the world into the camera's own axes: the dot product with
  // `right` is how far to the right the point is, with `up` how far down,
  // and with `forward` how far away.
  Mat3 matrix;
} CameraState;

typedef struct ViewState {
  uint8_t mode;  // enum ViewMode
  // Nonzero hides the text overlay of the external views. Pressing the key
  // of the view already selected toggles it. (HideExternalViewTextFlag,
  // fb3e.)
  uint8_t hide_external_view_text;
  ViewportState viewport;
  CameraState camera;
} ViewState;

// Gets view `mode` ready for the frame about to be drawn: sets the viewport,
// draws the instrument panel picture if the draw page does not show it yet,
// and places the camera. Called every frame, because the camera follows the
// aircraft. The missile view follows the most recently fired player missile,
// and is the view from behind the aircraft when there is none. In the
// ejected mode the camera is left where it is.
void ViewSetup(uint8_t mode);

// How far the external cameras stand from the aircraft, and how high the
// satellite camera is above it, in world units. The zoom keys change them
// and hold the limits (a_fly.c AdjustCamZoom): from 140 up to but not
// including 1000 units (560 to 4000 feet), and from 600 up to but not
// including 6000 units (2400 to 24,000 feet).
extern uint16_t g_external_cam_distance;
extern uint16_t g_satellite_cam_height;

// Enters the ejected mode: nothing of the cockpit, and the camera 100 units
// (400 feet) behind the aircraft.
void ViewEnterEjected(void);

// Brings the camera down with the parachute for one frame of
// `frame_delta_hi` ticks, at 50 units (200 feet) a second. Returns nonzero
// once it is 40 units above the ground or lower, which the altitude
// readout shows as 80 feet. The flight ends there.
uint8_t ViewDescendParachuteCam(uint16_t frame_delta_hi);

// Converts a function-key code, as the keyboard translation returns it for
// an unshifted F1..F12, to its view mode. Returns 0 for any other key.
uint8_t ViewKeyToMode(uint8_t key, uint8_t *mode);

// Acts on a view key: selects the key's mode, or, if that mode is already
// selected, toggles the external views' text. Returns nonzero if `key` was
// a view key. View keys do nothing once ejected.
uint16_t ViewApplyKey(uint16_t key);

// Forgets which pages show the instrument panel picture, so that every
// page draws it again.
void ViewClearPanelArtPageMask(void);

// Builds the camera's matrix from its three angles.
void ViewComputeMatrix(CameraState *camera);

// Fills the viewport with the sky and the ground, divided by the horizon as
// the camera's pitch and roll place it. The missile camera and the MFD's
// artificial horizon use it too, with a smaller viewport.
void ViewDrawHorizon(void);

// The view.
extern ViewState g_view;

#endif  // RETAL_R_VIEW_H
