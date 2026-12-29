// r_frame.c: Drawing one frame of the 3-D world (r_frame.h).

#include "r_frame.h"

#include "retal.h"
#include "m_value.h"
#include "r_local.h"
#include "r_render3d.h"
#include "v_video.h"
#include "i_video.h"
#include "r_view.h"
#include "s_combat.h"
#include "s_entity.h"
#include "s_objects.h"
#include "s_player.h"
#include "s_sortie.h"

FlightFrameResult g_flight_frame_result;

// Points the renderer at the current camera and viewport.
//
// The bottom bound is the first row below the viewport, not its last row. As
// in the original, the drawing primitives do not agree on what it means: a
// line may touch that row, while polygons and circles stop above it. So do not
// pass the last visible row here, or polygons that reach the bottom of the
// viewport lose a row.
static void BeginRenderer(void) {
  RendererBegin(&g_view.camera.matrix, g_view.viewport.center_x,
                g_view.viewport.center_y, g_view.viewport.right_x,
                g_view.viewport.bottom_y_exclusive);
}

// The first step of a frame: the background, then the list of what is in view.
// The player's own aircraft joins the list last. (LoadMissionAndFly, eff6.)
static inline void CullFrame(uint16_t flight_options, uint16_t player_alive) {
  // How far to each side of the camera to look for objects: the range of the
  // detail level plus the player's altitude, since y is negative in the air.
  // The higher the aircraft flies, the farther it sees.
  uint16_t cull_half_extent = (((uint16_t)g_scene_cull_range_hi << 8) -
                               (uint16_t)g_player.position.y.i);
  uint16_t dots_drawn = 0;

  BeginRenderer();
  ViewDrawHorizon();
  ViewDrawGroundDotGrid(flight_options, &dots_drawn);
  SceneRenderCullAndOrder(&g_player.position, cull_half_extent,
                          g_flight.player_state_flags);
  SceneRenderProjectPlayerAircraft(player_alive);
#if RETAL_FRAME_COUNTERS
  g_flight_frame_result.dots_drawn = dots_drawn;
#else
  (void)dots_drawn;
#endif  // RETAL_FRAME_COUNTERS
}

// The second step of a frame: the explosions join the list, and everything in
// it is drawn. The simulation has run since the first step, but has not
// touched the renderer, so pointing it at the view again changes nothing.
static inline void DrawCulledFrame(uint16_t add_explosions) {
  BeginRenderer();
  if (add_explosions) {
    uint16_t explosion_index;

    // Missiles and cannon rounds are Entities in search trees, so the first
    // step has already found them. Explosions are not, and only now are all of
    // this frame's known.
    explosion_index = g_combat.explosion_read_cursor;
    while (explosion_index != g_combat.explosion_write_cursor) {
      const CombatExplosion *explosion = &g_combat.explosions[explosion_index];

      if (explosion->active) {
        SceneRenderProjectExplosion(&explosion->position,
                                    explosion->expiry_tick, explosion->flags);
      }
      explosion_index =
          (uint8_t)((uint16_t)(explosion_index + 1) % kCombatExplosionCount);
    }
  }
  SceneRenderDraw();
#if RETAL_FRAME_COUNTERS
  g_flight_frame_result.visited_count = g_scene_render.visited_count;
  g_flight_frame_result.visible_count = g_scene_render.visible_count;
  g_flight_frame_result.rendered_count = g_scene_render.rendered_count;
#endif  // RETAL_FRAME_COUNTERS
}

// port-only: the profile switches' frame, with no combat entities.
void FlightFrameDrawFixed(uint16_t flight_options) {
  CullFrame(flight_options, 1);
  DrawCulledFrame(0);
}

void FlightFrameCullCombat(uint8_t flight_options) {
  CullFrame(flight_options, g_player_alive_flag);
}

void FlightFrameDrawCombat(void) {
  DrawCulledFrame(1);
}

// asm: DrawMfdMissileCamScene b4ff..b60d
// The picture is drawn as if the window were the top left corner of the
// screen. For that the first 52 entries of the row table point into the window,
// at row 146 and column 128, while it is drawn.
void FlightFrameDrawMissileMfd(void) {
  // The head of the active list is the missile launched last.
  ConstEntityPtr missile = g_scene.player_missile_pool.active.entity_list;
  ViewportState main_viewport;
  uint16_t saved_rows[52];
  uint16_t row;

  // Only the viewport is put back afterwards. The camera and the list of what
  // is in view stay as the missile's until the next frame, and are used until
  // then: the left MFD shows the locked target as the missile sees it, sounds
  // are as loud as they would be from the camera, and the T key looks for a
  // target among what the missile sees. The original has the same flaw.
  main_viewport = g_view.viewport;
  ViewPlaceCamBehindMissile(missile);
  for (row = 0; row < 52; ++row) {
    saved_rows[row] = g_display.RowOffsetTable[row];
    g_display.RowOffsetTable[row] = (g_display.RowOffsetTable[146 + row] + 128);
  }
  // The same middle and size as ViewPlaceCamBehindMissile sets.
  RendererBegin(&g_view.camera.matrix, 32, 26, 63, 52);
  ViewDrawHorizon();
  {
    // The missile sees objects up to 4000 units (3 miles) to each side of it.
    // The clouds it sees are those near the player, not those near it.
    FpVec3 player_position = PlayerEntity()->pos;

    SceneRenderCullAndOrder(&player_position, 4000,
                            g_flight.player_state_flags);
    SceneRenderDraw();
  }
  for (row = 0; row < 52; ++row) {
    g_display.RowOffsetTable[row] = saved_rows[row];
  }
  g_view.viewport = main_viewport;
  {
    PlanarPoint a;
    PlanarPoint b;

    PlanarBegin(319, 199);
    // A black crosshair in the middle of the window, which is (160, 172) on
    // the screen.
    DisplayHwSetFillColor(0);
    a.x = 145;
    a.y = 172;
    b.x = 175;
    b.y = 172;
    PlanarDrawClippedLine(a, b);
    a.x = 160;
    a.y = 157;
    b.x = 160;
    b.y = 187;
    PlanarDrawClippedLine(a, b);
  }
}
