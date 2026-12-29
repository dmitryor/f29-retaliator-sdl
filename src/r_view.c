// r_view.c: The view (r_view.h, r_local.h): the view modes, how much of the
// screen each has, the picture of the instrument panel, where the camera
// goes, and the background of sky, ground and grid of dots.
//
// To change how a view looks, start at the tables below.

#include "r_view.h"

#include "m_math.h"
#include "retal.h"
#include "m_segments.h"
#include "m_value.h"
#include "r_local.h"
#include "v_video.h"
#include "s_entity.h"
#include "s_objects.h"
#include "s_player.h"

ViewState g_view;

// The grid of dots on the ground, in world units.
enum {
  kGroundDotGridOrigin = -3072,  // six dots to the west or south of the camera
  kGroundDotGridSide = 12,       // dots along each side
  kGroundDotGridStep = 512,      // from one dot to the next: 2048 feet
  kGroundDotNearDepth = 32       // the near plane (r_render3d.h)
};

// What sets the views apart, one entry in each table for every enum
// ViewMode.
//
// How many rows of the screen the instrument panel takes. The 3-D view gets
// the rest. The two views with no panel still show its top 4 rows.
static const uint8_t kPanelHeights[kViewModeCount] = {
    88, 92, 48, 48,  // cockpit: ahead, rear, left, right
    0,                       // full screen
    0, 0, 0, 0, 0,           // behind plane, north, south, satellite, missile
    4, 4,                    // no panel: ahead, rear
    0};                      // ejected

// The screen row of whatever is straight ahead of the camera. With no panel
// it is 84 and 88 rows lower than over the panel. The HUD and the canopy
// frame have to move by the same amounts, which cockpit.c has on its own
// (kNoPanelHudRowOffset and the calls of DrawRearViewSprites).
static const uint8_t kCameraYCenters[kViewModeCount] = {
    56, 68, 88, 88,       // cockpit: ahead, rear, left, right
    108,                  // full screen
    98, 98, 98, 100, 98,  // behind plane, north, south, satellite,
                          // missile
    140, 156,             // no panel: ahead, rear
    100};                 // ejected

// Where the picture of the panel starts in the Seg4 region. A row of it is
// 160 bytes, and the four pictures follow one another, each as tall as
// kPanelHeights says. Not used where that height is 0.
// (ViewModePanelArtTable, a6a5.)
static const uint16_t kPanelArtOffsets[kViewModeCount] = {
    0x0000, 0x3700, 0x7080, 0x8e80,          // cockpit: ahead, rear, left,
                                             // right
    0x0000,                                  // full screen
    0x0000, 0x0000, 0x0000, 0x0000, 0x0000,  // the views from outside
    0x0000, 0x3700,                          // no panel: ahead, rear
    0x0000};                                 // ejected

enum {
  // The panel picture spans the screen's width: 40 groups from column 0.
  kPanelStripGroups = 40,
  kPanelStripX = 0,
  kScreenHeightPx = 200,
  // What a page's record says when its message line is blank: twice the
  // number of the blank message (kPanelMessageBlank, s_panelmsg.h).
  kBlankMessageOffset = 6
};

// asm: ComputeViewMatrix 1ff7..2000 -> ComputeViewMatrixFromAngles
// asm: ComputeViewMatrixFromAngles 2000..20fe
// Level and facing north, this is the unit matrix, with 0x7ffc for 1 because
// the products are cut off and not rounded.
void ViewComputeMatrix(CameraState *camera) {
  Mat3 *matrix = &camera->matrix;
  Angle pitch = camera->pitch_idx;
  Angle heading = camera->heading_idx;
  Angle roll = camera->roll_idx;
  int16_t cos_pitch;
  int16_t sin_pitch;
  int16_t cos_heading;
  int16_t sin_heading;
  int16_t cos_roll;
  int16_t sin_roll;
  int16_t sin_heading_sin_roll;
  int16_t cos_heading_sin_roll;
  int16_t sin_heading_cos_roll;
  int16_t cos_heading_cos_roll;

  cos_pitch = TrigCos(pitch);
  sin_pitch = TrigSin(pitch);
  cos_heading = TrigCos(heading);
  sin_heading = TrigSin(heading);
  cos_roll = TrigCos(roll);
  sin_roll = TrigSin(roll);

  matrix->right.y = Imul16Q15(sin_roll, cos_pitch);
  matrix->up.y = Imul16Q15(cos_roll, cos_pitch);
  matrix->forward.x = NegI16(Imul16Q15(sin_heading, cos_pitch));
  matrix->forward.z = Imul16Q15(cos_heading, cos_pitch);
  matrix->forward.y = NegI16(sin_pitch);

  sin_heading_sin_roll = Imul16Q15(sin_heading, sin_roll);
  cos_heading_sin_roll = Imul16Q15(cos_heading, sin_roll);
  sin_heading_cos_roll = Imul16Q15(sin_heading, cos_roll);
  cos_heading_cos_roll = Imul16Q15(cos_heading, cos_roll);

  matrix->up.z =
      SubI16(Imul16Q15(sin_pitch, cos_heading_cos_roll), sin_heading_sin_roll);
  matrix->right.z =
      AddI16(Imul16Q15(sin_pitch, cos_heading_sin_roll), sin_heading_cos_roll);
  matrix->right.x =
      SubI16(cos_heading_cos_roll, Imul16Q15(sin_pitch, sin_heading_sin_roll));
  matrix->up.x = SubI16(NegI16(Imul16Q15(sin_pitch, sin_heading_cos_roll)),
                        cos_heading_sin_roll);
}

// Sets how much of the screen the view has. The original does it only the
// first time a page shows the mode. Doing it every frame gives the same
// values.
static void SetupViewport(uint16_t mode) {
  uint16_t height = kPanelHeights[mode];

  g_view.viewport.right_x = 319;
  g_view.viewport.bottom_y_exclusive = kScreenHeightPx - height;
  g_view.viewport.center_x = 160;
  g_view.viewport.center_y = kCameraYCenters[mode];
  g_view.viewport.panel_art_offset = kPanelArtOffsets[mode];
}

// asm: InvalidatePanelPageCaches a70e..a713 -> caller ResetMfdPageMasks
void ViewClearPanelArtPageMask(void) {
  g_display.panel_art_page_mask = 0;
}

// asm: ConfigureViewMode a71f..a782
// Draws the mode's instrument panel on the draw page, unless that page shows
// it already. Drawing it every frame would wipe out the MFDs and gauges on
// top of it, which are only redrawn when they change. For the same reason the
// page's record of what the gauges show is cleared here: they have just been
// covered, and are all drawn again in this frame.
static inline void SetupPanelArt(uint8_t mode) {
  DrawPageState *page;
  uint8_t height = kPanelHeights[mode];

  page = &g_display.DrawPageStateTable[g_display.active_draw_page];
  if ((page->page_mask & g_display.panel_art_page_mask) != 0) {
    return;
  }
  g_display.panel_art_page_mask =
      g_display.panel_art_page_mask | page->page_mask;
  if (height == 0) {
    return;
  }
  Blit(Seg4At(0), g_view.viewport.panel_art_offset, kScreenHeightPx - height,
       kPanelStripX, kPanelStripGroups, height);
  page->control_readout_state = 0;
  page->system_readout_state = 0;
  page->throttle_bar_level = 0;
  page->fuel_bar_level = 0;
  page->panel_lamp_state = 0;
  page->message_offset = kBlankMessageOffset;
}

// asm: PlaceCamBehindMissile a782..a8f4
// Puts the camera at a position with the given angles. The functions below
// each work out one of the views and end here. In the original they are entry
// points into one routine with this as its common end.
static void CommitCameraPose(const FpVec3 *position, Angle pitch, Angle heading,
                             Angle roll) {
  g_view.camera.position = *position;
  g_view.camera.pitch_idx = pitch;
  g_view.camera.heading_idx = heading;
  g_view.camera.roll_idx = roll;
}

// asm: PlaceCamBehindMissile a782..a8f4
// The four cameras in the cockpit are where the player's aircraft is. Ahead
// has the player's own pitch and heading. The player's roll grows the opposite
// way from the camera's, so it is reversed. (PlaceCamForward, a81a.)
static inline void SetupForwardCamera(void) {
  CommitCameraPose(&g_player.position, g_player.pitch, g_player.heading,
                   NegI16(g_player.roll) & kAngleMask);
}

// asm: PlaceCamBehindMissile a782..a8f4
// Facing back, the camera tilts down when the nose goes up, and the two
// reversals of roll cancel. (PlaceCamRear, a864.)
static inline void SetupRearCamera(void) {
  CommitCameraPose(&g_player.position, NegI16(g_player.pitch) & kAngleMask,
                   g_player.heading ^ kAngleHalfTurn,
                   g_player.roll & kAngleMask);
}

// asm: PlaceCamBehindMissile a782..a8f4
// Seen from the side, the aircraft's roll is a pitch and its pitch is a roll.
// (PlaceCamLookLeft, a87a.)
static inline void SetupLeftCamera(void) {
  CommitCameraPose(&g_player.position, NegI16(g_player.roll) & kAngleMask,
                   (g_player.heading + kAngleQuarterTurn) & kAngleMask,
                   NegI16(g_player.pitch) & kAngleMask);
}

// asm: PlaceCamBehindMissile a782..a8f4
// The mirror image of the left. (PlaceCamLookRight, a895.)
static inline void SetupRightCamera(void) {
  CommitCameraPose(&g_player.position, g_player.roll,
                   (g_player.heading - kAngleQuarterTurn) & kAngleMask,
                   g_player.pitch & kAngleMask);
}

// asm: PlaceCamBehindMissile a782..a8f4
// Puts the camera `external_distance` units behind a position, level, and
// looking along `view_heading`. It stands 8 angle units (1.4 degrees) round to
// the left of straight behind, so what it follows is a little to the right of
// the middle.
static void SetupChaseCameraFromPose(const FpVec3 *position,
                                     uint16_t view_heading,
                                     uint16_t external_distance) {
  FpVec3 camera = *position;
  uint16_t angle = (uint16_t)(NegI16(view_heading) + 8) & kAngleMask;

  camera.z.bits -= Imul16Shl1(TrigCos(angle), external_distance);
  camera.x.bits -= Imul16Shl1(TrigSin(angle), external_distance);
  CommitCameraPose(&camera, 0, view_heading, 0);
}

// asm: PlaceCamBehindMissile a782..a8f4
// The camera behind the player's aircraft and 16 units (64 feet) above it.
// It stays level whatever the aircraft does.
static void SetupChaseCamera(uint16_t external_distance) {
  FpVec3 position = g_player.position;

  position.y.i = SubI16(position.y.i, 16);
  SetupChaseCameraFromPose(&position, g_player.heading, external_distance);
}

// asm: PlaceCamBehindMissile a782..a8f4
// The camera 16 units (64 feet) above the player and `z_offset` units north
// of it, level, with the given heading: from the south looking north, or from
// the north looking south. (PlaceCamLookingNorth, a8aa, and
// PlaceCamLookingSouth, a8c1.)
static void SetupLookingAlongZCamera(int16_t z_offset, uint16_t heading) {
  FpVec3 position = g_player.position;

  position.y.i = SubI16(position.y.i, 16);
  position.z.i = AddI16(position.z.i, z_offset);
  CommitCameraPose(&position, 0, heading, 0);
}

// asm: PlaceCamBehindMissile a782..a8f4
// The camera `satellite_altitude` units above the player, looking straight
// down (a pitch of 0x600). It turns with the aircraft, so that the nose always
// points up the screen. (PlaceCamSatellite, a809.)
static inline void SetupSatelliteCamera(uint16_t satellite_altitude) {
  FpVec3 position = g_player.position;

  position.y.i = SubI16(position.y.i, satellite_altitude);
  CommitCameraPose(&position, 0x0600, g_player.heading, 0);
}

// asm: PlaceCamBehindMissile a782..a8f4
// The camera behind a missile and level with it, 20 units (80 feet) closer
// than behind the aircraft. With no missile it is the camera behind the
// aircraft.
static inline void SetupBehindMissileCamera(ConstEntityPtr active_missile,
                                            uint16_t external_distance) {
  if (active_missile == 0) {
    SetupChaseCamera(external_distance);
    return;
  }
  {
    // The pose is copied out of the entity: the chase helper takes a pose.
    FpVec3 missile_position = active_missile->pos;

    SetupChaseCameraFromPose(&missile_position,
                             NegI16(active_missile->heading_idx) & kAngleMask,
                             (external_distance - 20));
  }
}

uint8_t ViewKeyToMode(uint8_t key, uint8_t *mode) {
  uint16_t index;

  if ((key & 0x80) == 0) {
    return 0;
  }
  index = key & 0x7f;
  if (index >= 12) {
    return 0;
  }
  // F10 and F11 are modes 10 and 11, and F12 is the missile view, mode 9.
  if (index >= 9) {
    if (index == 11) {
      index = kViewModeBehindMissile - 1;
    }
    ++index;
  }
  *mode = index;
  return 1;
}

uint16_t ViewApplyKey(uint16_t key) {
  uint8_t mode;

  if (g_view.mode >= kViewModeEjected || !ViewKeyToMode(key, &mode)) {
    return 0;
  }
  if (mode == g_view.mode) {
    g_view.hide_external_view_text = ~g_view.hide_external_view_text;
  } else {
    g_view.mode = mode;
  }
  return 1;
}

// 180 units (720 feet) and 1792 units (7168 feet) to begin with. A new flight
// keeps what the zoom keys have made of them.
uint16_t g_external_cam_distance = 180;
uint16_t g_satellite_cam_height = 1792;

// asm: SetViewModeAndInvalidatePanels a70b..a70e -> none: this runs every
//   frame with the mode already set, so it changes nothing; the mode changes
//   in ViewApplyKey, ViewEnterEjected and a_fly.c InitializePlayerFlight
//   (ef67), and a_fly.c invalidates after each
// asm: ConfigureViewMode a71f..a782
void ViewSetup(uint8_t mode) {
  uint16_t external_distance = g_external_cam_distance;

  g_view.mode = mode;
  SetupViewport(mode);
  SetupPanelArt(mode);
  if (mode == kViewModeCockpit || mode == kViewModeFullScreen ||
      mode == kViewModeCockpitNoPanel) {
    SetupForwardCamera();
  } else if (mode == kViewModeCockpitRear ||
             mode == kViewModeCockpitRearNoPanel) {
    SetupRearCamera();
  } else if (mode == kViewModeCockpitLeft) {
    SetupLeftCamera();
  } else if (mode == kViewModeCockpitRight) {
    SetupRightCamera();
  } else if (mode == kViewModeBehindPlane) {
    SetupChaseCamera(external_distance);
  } else if (mode == kViewModeLookingNorth) {
    SetupLookingAlongZCamera(NegI16(external_distance), 0);
  } else if (mode == kViewModeLookingSouth) {
    SetupLookingAlongZCamera(external_distance, kAngleHalfTurn);
  } else if (mode == kViewModeSatellite) {
    SetupSatelliteCamera(g_satellite_cam_height);
  } else if (mode == kViewModeBehindMissile) {
    SetupBehindMissileCamera(g_scene.player_missile_pool.active.entity_list,
                             external_distance);
  } else if (mode == kViewModeEjected) {
    // The ejected camera stays where ejecting put it and only descends
    // (ViewDescendParachuteCam). Placing it from the aircraft again would
    // tie it back to the aircraft.
  }
  ViewComputeMatrix(&g_view.camera);
}

// The missile's angles are negated, since an Entity's run the opposite way
// from the camera's. Exclusive or with 0x7fe gives -a - 2, a third of a degree
// off. The size of the window is written out again in r_frame.c
// FlightFrameDrawMissileMfd. (DrawMfdMissileCamScene, b52b.)
void ViewPlaceCamBehindMissile(ConstEntityPtr missile) {
  CameraState *camera = &g_view.camera;

  camera->position = missile->pos;
  camera->pitch_idx = missile->pitch_idx ^ kAngleEvenMask;
  camera->heading_idx = missile->heading_idx ^ kAngleEvenMask;
  camera->roll_idx = missile->roll_idx ^ kAngleEvenMask;
  ViewComputeMatrix(camera);
  g_view.viewport.right_x = 63;
  g_view.viewport.bottom_y_exclusive = 52;
  g_view.viewport.center_x = 32;
  g_view.viewport.center_y = 26;
}

void ViewEnterEjected(void) {
  g_view.mode = kViewModeEjected;
  SetupViewport(kViewModeEjected);
  SetupChaseCamera(100);
  ViewComputeMatrix(&g_view.camera);
}

// asm: PlaceCamBehindMissile a782..a8f4
uint8_t ViewDescendParachuteCam(uint16_t frame_delta_hi) {
  CameraState *camera = &g_view.camera;

  // Half a unit for each tick. y grows downward.
  camera->position.y.bits += (uint32_t)frame_delta_hi << 15;
  return camera->position.y.i >= (-40);
}

enum {
  kGroundColor = 11,  // differs by theatre
  kSkyColor = 13      // a pale blue
};

// Fills the rows from `first` up to but excluding `last` in one colour.
// port-only: byte saver; the original repeats this at each use.
static void FillSolidRows(uint16_t first, uint16_t last, uint16_t color) {
  PlanarFillSolidRows(first, last, g_view.viewport.right_x + 1, color);
}

// asm: InitDitherScratch 6518..6566
// asm: DrawHorizonBands a2f0..a45e
// asm: SetupHorizonEdgeAndClip a597..a60f -> ClipLineToViewport
// Paints whole rows above the horizon, then the rows it runs through, then
// whole rows below it. If the horizon is out of sight, the pitch tells whether
// everything is sky or ground.
void ViewDrawHorizon(void) {
  PlanarPoint a;
  PlanarPoint b;
  int16_t half_width;
  int16_t pitch_scale;
  int16_t roll_cos;
  int16_t roll_sin;
  int16_t center_x;
  int16_t center_y;
  uint16_t packed_modes;
  uint16_t mode1;
  uint16_t mode2;
  uint16_t top_color;
  uint16_t tail_color;
  uint16_t row;

  // Only the VGA is ported (D018). There the sky and the ground are one solid
  // colour each. On other adapters each is a pattern of two.

  // mode2 is the pitch in eighths of a circle, 0..7. mode1 is below 4 when
  // the view is upside down: a roll of 2..5 eighths, unless the pitch has
  // gone past the vertical as well.
  packed_modes =
      (g_view.camera.roll_idx & 0xff00) | (g_view.camera.pitch_idx >> 8);
  mode2 = (uint8_t)packed_modes;
  mode1 = (uint8_t)((packed_modes >> 8) ^ mode2);
  mode1 = (uint8_t)(mode1 - 2);
  --packed_modes;
  // pitch_scale is the tangent of the pitch. From 45 degrees up or down the
  // horizon is out of sight, so 1 or -1 will do there.
  if (((uint8_t)packed_modes & 2) == 0) {
    pitch_scale = ((uint8_t)packed_modes & 1) == 0 ? 0x7fff : (int16_t)0x8000;
  } else {
    uint16_t angle = g_view.camera.pitch_idx & 0x03ff;

    pitch_scale = TrigTan(angle);
    if ((angle & 0x0300) != 0) {
      angle ^= 0x03fe;
      pitch_scale = ~(uint16_t)TrigTan(angle);
    }
  }

  // The horizon runs through a point 256 * tan(pitch) pixels from the place of
  // a level one, below it when the nose is up, and turned with the roll. From
  // here on that point is (half_width, center_y). The ends of the line, a and
  // b, are 8192 pixels away on either side.
  half_width = (int16_t)(g_view.viewport.right_x + 1) >> 1;
  roll_cos = TrigCos(g_view.camera.roll_idx);
  center_x = SarI16_2(roll_cos);
  center_y = SarI16(Imul16Hi(roll_cos, pitch_scale), 6);
  roll_sin = TrigSin(g_view.camera.roll_idx);
  half_width += SarI16(Imul16Hi(roll_sin, pitch_scale), 6);
  a.x = half_width - center_x;
  b.x = half_width + center_x;
  center_y += g_view.viewport.center_y;
  roll_sin = SarI16_2(roll_sin);
  a.y = center_y + roll_sin;
  b.y = center_y - roll_sin;

  {
    uint8_t clipped = PlanarClipLineWithin(
        g_view.viewport.right_x, g_view.viewport.bottom_y_exclusive, &a, &b);

    if (!clipped) {
      // Out of sight: all ground when the nose is down, all sky when it is up.
      PlanarFillBegin();
      FillSolidRows(0, g_view.viewport.bottom_y_exclusive,
                    (int8_t)mode2 >= 4 ? kGroundColor : kSkyColor);
      PlanarFillEnd();
      return;
    }
  }

  // Upside down, the ground is on top. The rows are painted from the upper
  // end of the horizon to the lower.
  top_color = mode1 < 4 ? kGroundColor : kSkyColor;
  tail_color = (uint8_t)(top_color == kGroundColor ? kSkyColor : kGroundColor);
  {
    int16_t start_x = b.x;
    int16_t end_x = a.x;
    uint16_t start_y = b.y;
    uint16_t end_y = a.y;
    int16_t delta;

    if (end_y < start_y) {
      int16_t temporary_x = start_x;
      uint16_t temporary_y = start_y;

      start_x = end_x;
      end_x = temporary_x;
      start_y = end_y;
      end_y = temporary_y;
    }
    PlanarFillBegin();
    FillSolidRows(0, start_y, top_color);

    delta = end_x - start_x;
    if (end_y != start_y) {
      uint16_t height = end_y - start_y;
      uint16_t magnitude = delta < 0 ? (0u - (uint16_t)delta) : (uint16_t)delta;
      // The columns the horizon moves in a row, times 128.
      uint16_t quotient = (uint16_t)((magnitude + 1u) << 7) / height;
      // Whether it moves to the left going down. If it is straight up and
      // down, pitch and roll tell the sign the slope would have.
      uint8_t negative =
          delta < 0 || (delta == 0 && ((mode2 ^ mode1) & 2) != 0);
      uint16_t signed_quotient = negative ? (0u - quotient) : quotient;
      // The same as whole columns and a fraction of 8 bits: `step` and
      // `fraction_delta`, added to `boundary` and `fraction` in every row.
      uint16_t doubled = signed_quotient << 1;
      uint16_t fraction_delta = (uint8_t)doubled;
      uint16_t fraction = (uint8_t)(negative ? 0xff : 0);
      uint8_t step_high = negative ? 0xff : (uint8_t)(signed_quotient >> 15);
      int16_t step = ((uint16_t)step_high << 8) | (doubled >> 8);
      int16_t boundary = start_x;
      uint16_t right_color = (uint8_t)(negative ? kGroundColor : kSkyColor);
      uint16_t left_color;

      // Upside down, the colours change sides.
      if (mode1 < 4) {
        right_color =
            (uint8_t)(right_color == kGroundColor ? kSkyColor : kGroundColor);
      }
      left_color = right_color == kGroundColor ? kSkyColor : kGroundColor;

      for (row = start_y; row < end_y; ++row) {
        uint16_t fraction_sum;

        PlanarFillRow(row, boundary, left_color, right_color);
        fraction_sum = fraction + fraction_delta;
        fraction = (uint8_t)fraction_sum;
        boundary = (uint16_t)boundary + (uint16_t)step + (fraction_sum >> 8);
      }
    }
    FillSolidRows(end_y, g_view.viewport.bottom_y_exclusive, tail_color);
    PlanarFillEnd();
  }
}

// asm: DrawGroundDotGrid a17c..a2f0
// The dots are grey (colour 2) while the camera is up to 2000 units (8000
// feet) high, and a lighter grey (7) above that. Above 7000 units (28,000
// feet) there are none.
void ViewDrawGroundDotGrid(uint16_t flight_options, uint16_t *drawn_count) {
  const CameraState *camera = &g_view.camera;
  const Mat3 *matrix = &camera->matrix;
  uint16_t altitude_bits = camera->position.y.i;
  uint16_t color;
  uint16_t row;
  Vec3 position;
  uint32_t row_x;
  uint32_t row_y;
  uint32_t row_z;
  uint32_t row_step_x;
  uint32_t row_step_y;
  uint32_t row_step_z;
  uint32_t column_step_x;
  uint32_t column_step_y;
  uint32_t column_step_z;

#if RETAL_FRAME_COUNTERS
  if (drawn_count != 0) {
    *drawn_count = 0;
  }
#else
  (void)drawn_count;
#endif  // RETAL_FRAME_COUNTERS
  // Bit 0 is what the X key toggles. y is negative in the air, and as an
  // unsigned number it is below the limit both too high up and at or below the
  // ground.
  if ((flight_options & 1) == 0 || altitude_bits < (uint16_t)-7000) {
    return;
  }
  color = altitude_bits >= (uint16_t)-2000 ? 2 : 7;
  // Where the first dot is as seen from the camera, then how far that moves
  // from one dot to the next, east along a row (column_step) and north from
  // row to row (row_step). The camera's place within a square of 512 units is
  // taken off, so the dots stay where they are as it flies over them.
  position.x = kGroundDotGridOrigin - ((uint16_t)camera->position.x.i & 0x01ff);
  position.y = 0u - (uint16_t)camera->position.y.i;
  position.z = kGroundDotGridOrigin - ((uint16_t)camera->position.z.i & 0x01ff);
  row_x = ScalarProduct(&position, &matrix->right);
  row_y = ScalarProduct(&position, &matrix->up);
  row_z = ScalarProduct(&position, &matrix->forward);
  column_step_x = Imul16(matrix->right.x, kGroundDotGridStep);
  column_step_y = Imul16(matrix->up.x, kGroundDotGridStep);
  column_step_z = Imul16(matrix->forward.x, kGroundDotGridStep);
  row_step_x = Imul16(matrix->right.z, kGroundDotGridStep);
  row_step_y = Imul16(matrix->up.z, kGroundDotGridStep);
  row_step_z = Imul16(matrix->forward.z, kGroundDotGridStep);
  for (row = 0; row < kGroundDotGridSide; ++row) {
    uint32_t x_mac = row_x;
    uint32_t y_mac = row_y;
    uint32_t z_mac = row_z;
    uint16_t column;

    for (column = 0; column < kGroundDotGridSide; ++column) {
      int16_t depth = HiU16(z_mac);
      int16_t quotient;
      uint16_t screen_y;
      uint16_t screen_x;

      if (depth < kGroundDotNearDepth) {
        goto advance_column;
      }
      quotient = Idiv32x16(SarI32_8(y_mac), depth);
      screen_y = ((uint16_t)quotient + (uint16_t)g_view.viewport.center_y);
      if (screen_y >= g_view.viewport.bottom_y_exclusive) {
        goto advance_column;
      }
      quotient = Idiv32x16(SarI32_8(x_mac), depth);
      screen_x = ((uint16_t)quotient + (uint16_t)g_view.viewport.center_x);
      if (screen_x > (uint16_t)g_view.viewport.right_x) {
        goto advance_column;
      }
      DrawPixel(screen_x, screen_y, color);
#if RETAL_FRAME_COUNTERS
      if (drawn_count != 0) {
        ++*drawn_count;
      }
#endif  // RETAL_FRAME_COUNTERS
    // A dot that is not drawn still moves on to the next.
    advance_column:
      x_mac += column_step_x;
      y_mac += column_step_y;
      z_mac += column_step_z;
    }
    row_x += row_step_x;
    row_y += row_step_y;
    row_z += row_step_z;
  }
}
