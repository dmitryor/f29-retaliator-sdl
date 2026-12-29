// r_local.h: What the graphics files share only with one another: the steps
// of drawing a frame, and the drawing primitives that no other module uses.
#ifndef RETAL_R_LOCAL_H
#define RETAL_R_LOCAL_H

#include <stdint.h>

#include "m_value.h"
#include "v_video.h"
#include "i_video.h"
#include "s_entity.h"

// Points the renderer at a camera and a viewport: the camera's matrix, the
// screen position of whatever is straight ahead of it, and the viewport's
// last column and the first row below it, which also become the canvas of the
// drawing primitives (PlanarBegin).
void RendererBegin(const Mat3 *view_matrix, int16_t center_x, int16_t center_y,
                   int16_t right_x, int16_t bottom_y_exclusive);

// The cull: lists the objects the camera sees, sorted by depth. It looks at
// those in a square around the camera that reaches `cull_half_extent` world
// units to each side, whatever their height, works out Entity.view for each,
// and divides them into what is in view and what is not (g_scene_render).
// Clouds are taken from around `player_position` instead, 4096 units
// farther. Outside the war zone (bit 0 of `player_state_flags`) only the
// clouds and what the player has fired or dropped are looked at.
void SceneRenderCullAndOrder(const FpVec3 *player_position,
                             uint16_t cull_half_extent,
                             uint8_t player_state_flags);

// Draws the objects the last cull listed, farthest first.
void SceneRenderDraw(void);

// Adds an explosion to that list, if it is in view. `flags` has its size
// (enum BlastSize), and `expiry_tick` is when it ends.
void SceneRenderProjectExplosion(const FpVec3 *position, uint16_t expiry_tick,
                                 uint8_t flags);

// Adds the player's aircraft and its shadow to that list, in the views from
// outside and only while `player_alive` is exactly 1. In every case it first
// gives the player's Entity the aircraft's position and angles, which enemy
// missiles steer by.
void SceneRenderProjectPlayerAircraft(uint8_t player_alive);

// Draws a masked sprite centred on (center_x, center_y) at any pixel
// position, clipped to a viewport. The sprite is `half_width * 2` pixels
// wide and `half_height * 2` rows high. `source_offset` is in units of the
// sprite data as stored, before the mask bytes were added (resource.h).
void BlitSpriteCentered(const uint8_t *source, uint16_t source_offset,
                        int16_t center_y, int16_t center_x, uint8_t half_width,
                        uint8_t half_height, int16_t viewport_right_x,
                        int16_t viewport_bottom_y);

// Draws a 2 x 2 dot with its top left pixel at (x, y), unclipped.
void DrawDoublePixel(int16_t x, int16_t y, uint16_t color);

// Draws a filled circle with the span fill in effect, clipped to the
// canvas.
void PlanarCircle(PlanarPoint center, uint16_t radius);

// Row fills in the adapter's masked state, which PlanarFillBegin enters and
// PlanarFillEnd leaves. PlanarFillRow fills one row of the canvas in two
// colours, `left_color` left of `split_x` and `right_color` from it on.
// PlanarFillSolidRows fills rows `first` up to but excluding `last` in one
// colour.
void PlanarFillBegin(void);
void PlanarFillEnd(void);
void PlanarFillSolidRows(uint16_t first, uint16_t last, int16_t split_x,
                         uint16_t color);
void PlanarFillRow(int16_t y, int16_t split_x, uint16_t left_color,
                   uint16_t right_color);

// Draws the part of a line that lies inside the canvas, in `color`.
void PlanarLine(PlanarPoint a, PlanarPoint b, uint8_t color);

// Fills a convex polygon with the fill the colour pair selects
// (SelectSpanFill).
void PlanarPolygon(PlanarPoint *points, uint8_t count, uint8_t color_a,
                   uint8_t color_b);

// The span fill in effect: the writer that polygons and circles hand their
// spans to (i_video.h).
extern DisplayHwSpanWriter g_span_writer;

// A span writer that draws nothing. It stands in for the original's
// quarter-step writer, which no VGA colour pair selects (D018).
void QuarterStepSpans(uint16_t segment, const int16_t *endpoints,
                      uint16_t count, uint16_t row_offset, uint16_t odd_below);

// asm: RunMeshFaceStream c368..c3bb -> SetFillColor
// Selects the span fill for a face's colour pair. How the two bytes compare
// decides the fill:
//
//   different, low below 0x10    a checkerboard of the two colours
//   different, low 0x10 or more  not drawn, see QuarterStepSpans
//   equal, below 0x10            solid
//   equal, 0x10..0x1f            colour - 0x10 on every other pixel
//   equal, 0x20 or more          colour - 0x20 on one pixel in four
//
// The last two leave the pixels in between as they are, so what is behind
// shows through. Those and the solid fill also set the adapter's fill
// colour.
static inline void SelectSpanFill(uint8_t low, uint8_t high) {
  if (low != high) {
    if (low < 0x10) {
      DisplayHwSetHalfStepColors(low, high);
      g_span_writer = DisplayHwHalfStepSpans;
      return;
    }
    g_span_writer = QuarterStepSpans;
    return;
  }
  if (low < 0x10) {
    g_span_writer = DisplayHwSolidSpans;
    DisplayHwSetFillColor(high);
    return;
  }
  low -= 0x10;
  if (low < 0x10) {
    g_span_writer = DisplayHwStippleHalfSpans;
    DisplayHwSetFillColor(low);
    return;
  }
  g_span_writer = DisplayHwStippleQuarterSpans;
  DisplayHwSetFillColor(low - 0x10);
}

// A polygon's bounding box and its topmost vertex, the first one if several
// share the top row.
typedef struct PolyBBox {
  int16_t min_x;
  int16_t max_x;
  int16_t min_y;
  int16_t max_y;
  const PlanarPoint *top;
} PolyBBox;

// The box of the polygon about to be filled.
extern PolyBBox g_poly_bbox;

// Fills the convex polygon `points[0..count)` with the span fill in effect,
// if its corners run clockwise on the screen. A face of a mesh that is seen
// from behind runs the other way and is not drawn.
//
// The caller must first have put the polygon's box in g_poly_bbox, with
// `top` pointing into `points`, and must call this before computing any
// other box. The box must not lie wholly above or left of the screen, that
// is, (int16_t)(max_x | max_y) >= 0: that rejection is the caller's, and is
// not repeated here.
void BuildPolySpans(PlanarPoint *points, uint16_t count);

// asm: DrawPolygonFromPoints 033d..03ae -> caller BuildPolySpans
// Computes the box of `points[0..count)` into g_poly_bbox. Returns nonzero
// if the polygon may be visible, zero if its box lies wholly above or left
// of the screen.
static inline uint16_t PolyBBoxOfPoints(const PlanarPoint *points,
                                        uint16_t count) {
  const PlanarPoint *end = points + count;
  const PlanarPoint *point;
  const PlanarPoint *top = points;
  int16_t min_x = points[0].x;
  int16_t max_x = min_x;
  int16_t min_y = points[0].y;
  int16_t max_y = min_y;

  for (point = points + 1; point < end; ++point) {
    if (point->x < min_x) {
      min_x = point->x;
    }
    if (point->x > max_x) {
      max_x = point->x;
    }
    if (point->y < min_y) {
      min_y = point->y;
      top = point;
    }
    if (point->y > max_y) {
      max_y = point->y;
    }
  }
  g_poly_bbox.min_x = min_x;
  g_poly_bbox.max_x = max_x;
  g_poly_bbox.min_y = min_y;
  g_poly_bbox.max_y = max_y;
  g_poly_bbox.top = top;
  return (int16_t)(max_x | max_y) >= 0;
}

// Draws the grid of dots that marks the ground around the camera, if bit 0
// of `flight_options` is set: 12 by 12 dots, 512 units (2048 feet) apart. In
// builds with frame counters `*drawn_count` becomes the number drawn.
void ViewDrawGroundDotGrid(uint16_t flight_options, uint16_t *drawn_count);

// Puts the camera on a missile, looking the way it flies, and makes the
// viewport the 64 x 52 window of the missile MFD. The caller has to put the
// viewport back. The camera stays there until the next ViewSetup.
void ViewPlaceCamBehindMissile(ConstEntityPtr missile);

#endif  // RETAL_R_LOCAL_H
