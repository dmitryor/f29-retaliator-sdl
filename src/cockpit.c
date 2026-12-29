// cockpit.c: The cockpit (cockpit.h): the HUD, the panel's gauges and lamps,
// the MFDs, the overlays of the other views, and the record of what each page
// shows.
//
// In the order of the file: the tables of what goes where; the gauges; the
// HUD's ladder, status words and sight; what the keys change; the banner on
// the runway; the MFDs, each display with its table entry in kMfdHandlers;
// the HUD as a whole (DrawHudReadouts, with a sketch); the lamps; the external
// views; the message line; and last CockpitRender and CockpitRenderView,
// which put them together. To find a piece, start from those two.
//
// Positions on the screen are pixels from the top left corner, and mean the
// top left corner of what is drawn there. The small font is 4 pixels wide and
// starts only at a multiple of 4 (TextVmBlitGlyph). Art and cleared
// rectangles start only at a multiple of 8, and their widths are in groups of
// 8 pixels.

#include "cockpit.h"

#include <string.h>

#include "m_math.h"
#include "retal.h"
#include "m_segments.h"
#include "m_script.h"
#include "m_value.h"
#include "v_text.h"
#include "v_video.h"
#include "r_frame.h"
#include "r_view.h"
#include "i_video.h"
#include "s_armament.h"
#include "s_combat.h"
#include "s_condition.h"
#include "s_entity.h"
#include "s_link.h"
#include "s_objects.h"
#include "s_panelmsg.h"
#include "s_player.h"
#include "s_sortie.h"

CockpitInputs g_cockpit;

// Working values shared between the drawing routines below, which the original
// keeps in registers and in operands of its instructions.
//
// How many rows lower than usual the sprites and the weapon sights are drawn:
// 0 with the panel, more in the views without it.
static uint8_t g_hud_row_offset;
// Where a radar contact is, as seen from the player with the nose up: how far
// to the right, and how far behind, so that ahead is negative, which is up the
// screen. Both at half scale.
static int16_t g_offset_across;
static int16_t g_offset_along;
// The box around the player that a scope searches.
static AaBbWindow g_radar_window;
// The pitch ladder's current rung, from (x0, y0) to (x1, y1) in the ladder's
// own window (kLadderbar below), and the step from one rung to the next.
static int16_t g_rung_x0;
static int16_t g_rung_y0;
static int16_t g_rung_x1;
static int16_t g_rung_y1;
static int16_t g_rung_step_x;
static int16_t g_rung_step_y;
// The sine and cosine of the player's heading, for the scopes.
static int16_t g_heading_sin;
static int16_t g_heading_cos;
// The altitude in feet and the airspeed in mph, as the readouts show them.
static uint16_t g_readout_altitude;
static uint16_t g_readout_airspeed;
// The record of what is drawn on the page now being drawn to (Bind).
static DrawPageState *g_draw_page;
// The lamps across the top of the panel in one word, two bits each: FUE in
// bits 0 and 1, then ENG, ALT, RD, WEP and COM, which the flight has packed
// every frame. Bits 12 and 14 are the ARM and RUN lamps, which the drawing
// here sets.
static uint16_t g_system_readout_state;

// Offsets of the MFDs' and the panel's art, all in segment 4 except the map
// (segment 7) and the aircraft's mark on it (segment 5).
enum {
  kRwrScopeArtOffset = 0xb940,  // the face of the RWR
  kMfdRadarLongRangeBackdropOffset = 0xca00,
  kMfdWeaponLoadoutBackdropOffset = 0xc380,
  kMfdFlightReportBackdropOffset = 0xd080,
  kMfdTargetIntelBackdropOffset = 0xd700,
  kMfdRadarAllRoundBackdropOffset = 0xdd80,
  kMfdStaticArtBase = 0xe400,  // noise, for a failed MFD
  kMfdStaticSeedMask = 0xffe0,
  kMfdEjectArtOffset = 0xb800,  // the word EJECT, across a whole MFD
  kMfdMapSourceOffset = 0x2000,
  kMfdMapAircraftMarkOffset = 0x2e9a
};

// The radar warning receiver (RWR), the small round scope to the right of the
// panel's middle. These are signed, so they are safe to compare with a
// coordinate.
enum {
  kRwrScopeX = 224,
  kRwrScopeY = 115,
  kRwrScopeGroups = 4,
  kRwrScopeRows = 23
};

// The MFDs, 64 x 52 pixels each. The background of an MFD is one picture, so
// what is drawn over it, such as the scopes' sweeps, has to be moved together
// with the art.
enum {
  kMfdBackdropY = 146,
  kMfdBackdropGroups = 8,
  kMfdBackdropRows = 52,
  // The eject prompt: blank, the word EJECT, blank. The three heights add up
  // to the MFD's 52 rows.
  kMfdEjectTopRows = 22,
  kMfdEjectArtY = 168,
  kMfdEjectArtRows = 10,
  kMfdEjectBottomY = 178,
  kMfdEjectBottomRows = 20,
  // The map, a picture of 144 x 144 pixels, of which the right MFD shows the
  // part around the aircraft. The mark is in the middle of that MFD.
  kMfdMapSourceRowBytes = 72,
  kMfdMapPixels = 144,
  kMfdMapHalfExtent = 72,
  kMfdMapViewportX = 224,
  kMfdMapViewportWidth = kMfdBackdropGroups * 8,
  kMfdMapAircraftMarkX = 248,
  kMfdMapAircraftMarkY = 164,
  kMfdMapAircraftMarkGroups = 2,
  kMfdMapAircraftMarkRows = 15,
  // The sweeps of the two radars. A length here is twice the length in
  // pixels, because Imul16Hi with a sine gives half the product.
  kRadarMidNeedleLength = 44,
  kRadarLongNeedleLength = 70,
  // The centres the sweeps turn about. Contacts are plotted from a centre one
  // row lower, in both radars and in the original as well, so to move a scope
  // move both.
  kRadarMidCenterX = 64,
  kRadarMidCenterY = 172,
  kRadarLongCenterX = 63,
  kRadarLongCenterY = 190,
  kRadarRangeDigitX = 36,
  kRadarRangeDigitY = 191,
  kRadarMidBlipCenterY = 173,
  kRadarLongBlipCenterY = 191,
  // The RWR's middle.
  kRwrCenterX = 239,
  kRwrCenterY = 127,
  // The locked target's scope: its middle, which is also the middle of the
  // bar that shows the bank, and the upright line that sweeps across it.
  kTargetIntelCenterX = 64,
  kTargetIntelHorizonY = 172,
  kTargetIntelSweepY0 = 148,
  kTargetIntelSweepY1 = 195,
  kTargetIntelSweepBaseX = 40,
  kTargetIntelBearingX = 80  // the digits after BRG
};

enum {
  // How far a scope looks, in world units.
  kRadarScopeRangeInit = 20480,  // the all-round radar at first, 15.5 miles
  kRadarCullRangeFull = 32766,   // the long-range radar, 25 miles
  kRwrRange = 5120,              // the RWR, 3.9 miles
  // The radius of a scope in pixels, squared.
  kRadarMidBlipRadiusSq = 20 * 20,
  kRwrRadiusSq = 11 * 11
};

enum {
  // The weapon sights, stencils in segment 5.
  kGunSightArt = 0x2420,  // 32 x 23
  kAamSightArt = 0x24d8   // 48 x 37
};

// Where the HUD's numbers are. To move one, move its box in
// kPlotVmProgramHudReadoutBoxes too. The HUD's other texts carry their
// positions with them (DrawHudReadouts has a sketch and a list).
enum {
  // An angle times this, over 0x10000, is the angle in degrees: 32 is 0x10000
  // over the 0x800 of a full circle.
  kHeadingAngleScale = 360 * 32,
  // The digits of VECTOR 0120 FOR WAR ZONE, in the gap that
  // kVectorForWarZoneScript leaves for them.
  kVectorReturnBearingX = 140,
  kHudReadoutRow = 49,    // altitude and airspeed
  kHudAltitudeX = 204,    // in the right box
  kHudAirspeedX = 96,     // in the left box
  kHeadingDigitRow = 12,  // in the top box
  kHeadingDigitX = 152,
  // How much lower the whole HUD is in the view with no panel, because the
  // horizon is that much lower there. It must be even: rows of 40 bytes only
  // make a whole number of 16-byte paragraphs in pairs
  // (DrawHudFrameAndReadouts). kPlotVmProgramHudFrameNoPanel has it built in.
  kNoPanelHudRowOffset = 84
};

// The drawings below are plot programs. PlanarExecPlotVmProgram in v_video.h
// lists the commands. The comments say where a line ends.
//
// The HUD's frame: the top edge and the two sides in black, then the same one
// pixel further out in light grey. The bottom edge and the two top corners are
// sprites (kFrameSprites). The frame exists twice, here and lowered in
// kPlotVmProgramHudFrameNoPanel, so a change here has to be made there as well.
static const uint8_t kPlotVmProgramHudFrame[] = {
    PLOT_GOTO(96, 7),
    PLOT_HLINE(127),   // to (223,7)
    PLOT_GOTO(231, 16),
    PLOT_VLINE(88),    // to (231,104)
    PLOT_GOTO(88, 16),
    PLOT_VLINE(88),    // to (88,104)
    PLOT_COLOR(12),  // light grey
    PLOT_GOTO(96, 6),
    PLOT_HLINE(127),   // to (223,6)
    PLOT_GOTO(232, 16),
    PLOT_VLINE(88),    // to (232,104)
    PLOT_GOTO(87, 16),
    PLOT_VLINE(88),    // to (87,104)
    PLOT_END
};

// The same frame for the view with no panel, kNoPanelHudRowOffset (84) rows
// lower. Only the rows of the GOTOs differ. (The original has one program, and
// moves the start of the page instead.)
static const uint8_t kPlotVmProgramHudFrameNoPanel[] = {
    PLOT_GOTO(96, 91),
    PLOT_HLINE(127),   // to (223,91)
    PLOT_GOTO(231, 100),
    PLOT_VLINE(88),    // to (231,188)
    PLOT_GOTO(88, 100),
    PLOT_VLINE(88),    // to (88,188)
    PLOT_COLOR(12),  // light grey
    PLOT_GOTO(96, 90),
    PLOT_HLINE(127),   // to (223,90)
    PLOT_GOTO(232, 100),
    PLOT_VLINE(88),    // to (232,188)
    PLOT_GOTO(87, 100),
    PLOT_VLINE(88),    // to (87,188)
    PLOT_END
};

// The parachute's shroud lines in the ejected view. They fan out from the two
// sides of the pilot's harness up to the canopy, so they go with the two
// sprites of DrawEjectedViewOverlay.
static const uint8_t kPlotVmProgramParachuteShrouds[] = {
    PLOT_COLOR(2),
    PLOT_GOTO(150, 101),   // the left of the harness
    PLOT_SPOKE(-30, -56),  // to (120,45)
    PLOT_SPOKE(-16, -53),  // to (134,48)
    PLOT_SPOKE(-7, -53),   // to (143,48)
    PLOT_SPOKE(4, -52),    // to (154,49)
    PLOT_SPOKE(-18, -60),  // to (132,41)
    PLOT_SPOKE(-4, -64),   // to (146,37)
    PLOT_SPOKE(7, -65),    // to (157,36)
    PLOT_GOTO(164, 99),    // the right
    PLOT_SPOKE(1, -49),    // to (165,50)
    PLOT_SPOKE(11, -51),   // to (175,48)
    PLOT_SPOKE(31, -54),   // to (195,45)
    PLOT_SPOKE(5, -63),    // to (169,36)
    PLOT_SPOKE(18, -59),   // to (182,40)
    PLOT_END
};

// The satellite view's markings: a frame along each edge of the screen, and a
// square of corners and T marks round its middle.
static const uint8_t kPlotVmProgramSatelliteReticles[] = {
    PLOT_GOTO(27, 7),     // the frame at the top
    PLOT_RECT(266, 14),
    PLOT_GOTO(297, 29),   // at the right
    PLOT_RECT(16, 140),
    PLOT_GOTO(27, 178),   // at the bottom
    PLOT_RECT(266, 14),
    PLOT_GOTO(7, 29),     // at the left
    PLOT_RECT(16, 140),
    PLOT_GOTO(104, 35),   // the corner at the top left
    PLOT_CORNER(-8, 8),
    PLOT_GOTO(216, 35),   // at the top right
    PLOT_CORNER(8, 8),
    PLOT_GOTO(152, 35),   // the T at the top
    PLOT_HLINE(15),       // to (167,35)
    PLOT_MOVE(-8, 1),
    PLOT_VLINE(7),        // to (159,43)
    PLOT_GOTO(96, 91),    // the T at the left
    PLOT_VLINE(16),       // to (96,107)
    PLOT_MOVE(1, -8),
    PLOT_HLINE(7),        // to (104,99)
    PLOT_GOTO(224, 91),   // the T at the right
    PLOT_VLINE(16),       // to (224,107)
    PLOT_MOVE(-1, -8),
    PLOT_HLINE(-7),       // to (216,99)
    PLOT_GOTO(104, 163),  // the corner at the bottom left
    PLOT_CORNER(-8, -8),
    PLOT_GOTO(216, 163),  // at the bottom right
    PLOT_CORNER(8, -8),
    PLOT_GOTO(152, 163),  // the T at the bottom
    PLOT_HLINE(16),       // to (168,163)
    PLOT_MOVE(-8, 0),
    PLOT_VLINE(-8),       // to (160,155)
    PLOT_END
};

// A sprite drawn over the view (DrawSpriteList).
typedef struct CockpitFrameSprite {
  uint16_t x;
  uint8_t y;
  uint8_t rows;
  uint8_t width_groups;  // in groups of 8 pixels
  // Its art in segment 6, counted as 4 bytes a group although 5 are stored
  // (BlitInlineSpritePlanar).
  uint16_t source_offset;
} CockpitFrameSprite;

enum {
  kFrameSpriteCount = 3
};

// The parts of the HUD's frame that are not lines (kPlotVmProgramHudFrame).
static const CockpitFrameSprite kFrameSprites[kFrameSpriteCount] = {
    {88, 104, 8, 18, 0x35b0},  // (88,104) 144x8, the bottom edge
    {88, 7, 9, 1, 0x4004},     // (88,7) 8x9, the top left corner
    {224, 7, 9, 1, 0x4028}     // (224,7) 8x9, the top right corner
};

// One of the panel's eight warning lamps.
typedef struct PanelLampRecord {
  uint8_t rows;
  uint8_t width_groups;  // in groups of 8 pixels
  uint8_t screen_y;
  uint8_t half_screen_x;   // half its column, to fit a byte
  uint16_t bitmap_offset;  // its art, a stencil in segment 5
} PanelLampRecord;

// The eight lamps, in the order of the kPanelLamp bits.
// DrawPanelLampsAndReadouts lights the first four in green and the rest in
// red. (PanelLampTable, b0f2.)
static const PanelLampRecord kPanelLamps[8] = {
    {5, 4, 126, 128, 0x2260},   // (256,126)  THREAT
    {5, 2, 118, 137, 0x240c},   // (272,118)  STL, stealth; 274 rounds down
    {5, 2, 118, 128, 0x23f8},   // (256,118)  ECM
    {5, 3, 117, 16, 0x2288},    // (32,117)   STALL
    {7, 2, 129, 104, 0x23dc},   // (208,129)  LCH, a missile was launched
    {7, 2, 116, 104, 0x23c0},   // (208,116)  LOK, an enemy's lock
    {7, 3, 126, 44, 0x22a6},    // (88,126)   FIRE, the lower lamp
    {7, 3, 117, 44, 0x22a6}};   // (88,117)   FIRE, the upper lamp

// How to draw one group of small lamps, the column at the left of the panel
// or the row along its top. A lamp has one of four states, two bits in the
// group's word of states, with the first lamp lowest: 0 off, 1 on, 2 warning
// and 3 failed. It is a box with a label over it. All the art is in segment 5.
typedef struct PackedReadoutDescriptor {
  uint8_t glyphs[4];         // the label's colour in each state
  uint16_t background_off;   // the box of a lamp in state 0
  uint16_t background_on;    // the box in any other state
  uint16_t art_cursor_base;  // the first lamp's label
  uint16_t art_cursor_step;  // from one label to the next
  // Which lamps flash while in state 2: those whose low bit is clear here.
  uint16_t state_mask;
  // Where the first lamp is, as row * 256 + column / 2, and what to add for
  // the next. Rows and columns step in one addition, so a column that passes
  // 510 would run over into the row.
  uint16_t screen_pos;
  uint16_t screen_pos_step;
  uint8_t width_groups;  // in groups of 8 pixels
} PackedReadoutDescriptor;

// A small lamp's box is 11 rows high, and its label 5 rows, 3 rows down in it.
enum {
  kReadoutBackgroundRows = 11,
  kReadoutGlyphRows = 5,
  kReadoutGlyphYStep = 3
};

// The GEAR, FLAP, BRKS and AUTO lamps, down the left edge of the panel. None
// of them flashes: 0xff in the mask's low byte covers all four. (b0c4.)
static const PackedReadoutDescriptor kControlReadouts = {
    {1, 5, 9, 10},           // grey, green, amber, red
    // Box off, box on, the first label, and from one label to the next.
    0x212c, 0x20a8, 0x22d0, 0x001e,
    0xaaff, 0x9a00, 0x0b00,  // from (0,154), 11 rows down each time
    3};

// The FUE, ENG, ALT, RD, WEP and COM lamps, along the top of the panel. States
// 2 and 3 have the same red and differ only in that 2 flashes. (b0db.)
static const PackedReadoutDescriptor kSystemStatusReadouts = {
    {1, 9, 10, 10},          // grey, amber, red, red
    // Box off, box on, the first label, and from one label to the next.
    0x2208, 0x21b0, 0x2348, 0x0014,
    0xaaaa, 0x7738, 0x0008,  // from (112,119), 16 columns on each time
    2};

enum {
  kControlReadoutCount = 4,
  kSystemReadoutCount = 6
};

// The ARM lamp at the left edge of the panel, with its art in segment 4, and
// the RUN lamp near the right one, with its art in segment 5.
enum {
  kPanelMasterArmLampLit = 0xb680,
  kPanelMasterArmLampUnlit = 0xb740,
  kPanelMasterArmLampX = 0,
  kPanelMasterArmLampY = 139,
  kPanelMasterArmLampGroups = 4,
  kPanelStarterRunLampUnlit = 0x2018,
  kPanelStarterRunLampLit = 0x1f88,
  kPanelStarterRunLampX = 296,
  kPanelStarterRunLampY = 138,
  kPanelStarterRunLampGroups = 3,
  kPanelCueRows = 12
};

// RUN, the starter's light, is on while the thrust is below 200, which is 40
// percent.
enum {
  kStarterRunThreshold = 200
};

// Draws sprites, g_hud_row_offset rows lower than their records say. Those
// that must stay where they are, over the artificial horizon and in the
// ejected view, rely on that being 0.
static void DrawSpriteList(const CockpitFrameSprite *sprites, uint16_t count) {
  uint16_t index;

  for (index = 0; index < count; ++index) {
    const CockpitFrameSprite *sprite = &sprites[index];

    BlitInlineSpritePlanar(Seg6At(0), sprite->source_offset,
                           sprite->y + g_hud_row_offset, sprite->x,
                           sprite->width_groups, sprite->rows);
  }
}

static inline void DrawCockpitFrameSprites(void) {
  DrawSpriteList(kFrameSprites, kFrameSpriteCount);
}

// asm: DrawRearViewSprites a93b..a95a
// asm: DrawRearViewSpritesNoPanel a95a..a979
// The view back from the cockpit: the canopy frame with the pilot's head and
// shoulders, in three sprites one below the other. With no panel they go 88
// rows lower, where the forward view's HUD goes 84.
static void DrawRearViewSprites(uint8_t row_offset) {
  static const CockpitFrameSprite kRearSprites[3] = {
      {88, 2, 33, 18, 0x0000},
      {64, 35, 31, 24, 0x0948},
      {40, 66, 42, 30, 0x14e8}};

  g_hud_row_offset = row_offset;
  DrawSpriteList(kRearSprites, 3);
}

// The boxes round the HUD's three readouts. The numbers in them have positions
// of their own (kHeadingDigitX and its neighbours), so move both.
static const uint8_t kPlotVmProgramHudReadoutBoxes[] = {
    PLOT_GOTO(148, 10),  // heading
    PLOT_RECT(22, 8),
    PLOT_GOTO(92, 47),   // airspeed
    PLOT_RECT(26, 8),
    PLOT_GOTO(200, 47),  // altitude
    PLOT_RECT(26, 8),
    PLOT_END
};

// The world y at which the altimeter shows 0, which is where the aircraft
// stands on the ground: -20 units. It is negative, so it stays out of the
// enumeration above.
static const int16_t kAltitudeZeroRef = -20;

// The record of what is drawn on the page now being drawn to.
static inline DrawPageState *ActivePage(void) {
  return &g_display.DrawPageStateTable[g_display.active_draw_page];
}

// Notes which page is being drawn to. Every entry from outside must call it
// before anything that looks at g_draw_page.
static void Bind(void) {
  g_draw_page = ActivePage();
}

// Makes the whole screen the canvas.
static void BeginScreen(void) {
  PlanarBegin(319, 199);
}

// The colours of the two gauges' ten bars from left to right, as offsets into
// kBarGaugeSegTable. The fuel gauge has only two of its own. Its other eight
// are the first eight of the thrust gauge, so a change to those shows in both.
// (FuelBarConfig aac1, ThrustBarConfig aac3.)
static const uint8_t kGaugeConfigTable[12] = {
    4, 4,              // fuel: red when nearly empty
    12, 12, 8, 8, 8, 8, 8, 8,
    4, 4               // thrust: red near full
};

// The four pixels of a bar from the top down, in each colour.
static const uint8_t kBarGaugeSegTable[16] = {
    0,  0,  0, 0,  //  0  black, to erase
    4,  9, 10, 4,  //  4  red
    5, 12,  5, 2,  //  8  green
    6, 13,  6, 2   // 12  blue
};

// One bar of a gauge: four pixels down from (x, y).
static void DrawGaugeSegment(const uint8_t *colors, int16_t x, int16_t y) {
  uint16_t row;

  for (row = 0; row < 4; ++row) {
    DrawPixel(x, y + row, colors[row]);
  }
}

// asm: DrawGaugeBar aa45..aacd
// Moves the thrust or the fuel gauge to a new level. A gauge is a row of ten
// small bars, each worth `scale`. `cached_level` is how many this page shows,
// so only the bars that appear or go out are drawn.
static void DrawGauge(uint16_t value, uint16_t scale, uint8_t *cached_level,
                      const uint8_t *config, int16_t base_y) {
  uint16_t quotient = value / scale;
  uint16_t level = quotient > 10 ? 10 : (uint8_t)quotient;
  uint8_t previous_level = *cached_level;
  int8_t delta = (int16_t)level - previous_level;
  int16_t x = previous_level * 2 + 67;  // the bars are 2 apart

  *cached_level = level;
  if (delta == 0) {
    return;
  }
  if (delta > 0) {
    do {
      DrawGaugeSegment(&kBarGaugeSegTable[config[previous_level]], x, base_y);
      ++previous_level;
      x += 2;
    } while (--delta != 0);
  } else {
    do {
      x -= 2;
      DrawGaugeSegment(kBarGaugeSegTable, x, base_y);
    } while (++delta != 0);
  }
}

// The pitch ladder is drawn in a window of its own, 96 x 86 pixels with its
// top left corner at (112,10) on the screen. The rungs are ten degrees apart,
// which is 57 angle units and 57 pixels.
enum {
  kLadderbarPitchDivisor = 57,  // ten degrees
  // The middle of the window, about which the rungs turn.
  kLadderbarCenterX = 48,
  kLadderbarCenterY = 43,
  // Twice the 57 pixels between two rungs, because Imul16Hi with a sine gives
  // half the product.
  kLadderbarStepScale = 114,
  kLadderbarClipRightX = 95,
  kLadderbarClipBottomY = 85,
  // From the window to the screen, for the rungs and for their labels, which
  // are 4 rows lower. To move the ladder, change all four.
  kLadderbarScreenOffsetX = 112,
  kLadderbarScreenOffsetY = 10,
  kLadderbarLabelColumnOffset = 112,
  kLadderbarLabelRowOffset = 14,
  // A label is left out if its rung starts outside this.
  kLadderbarLabelBoundY = 82,
  kLadderbarLabelBoundX = 94,
  kLadderbarLabelCount = 36
};

// The pitch ladder's labels, one for every ten degrees of a full loop. They
// are printed as hex, so 0x10 is what the pilot reads as 10. The pitch stays
// within 90 degrees of level, so those past 11 are never seen.
// (PitchRungLabels, aef1.)
static const uint8_t kLadderbarPitchLabels[36] = {
    0x16, 0x17,                          // carries on from the last row
    0x18, 0x17, 0x16, 0x15, 0x14, 0x13,  // 18: upside down
    0x12, 0x11, 0x10,
    0x09, 0x08, 0x07, 0x06, 0x05, 0x04,  // 09: straight down
    0x03, 0x02, 0x01,
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05,  // 00: level flight
    0x06, 0x07, 0x08,
    0x09, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15  // 09: straight up
};

static void BlitCockpitStencil(uint16_t offset, uint16_t y, uint16_t x,
                               uint16_t groups, uint16_t rows, uint16_t c1,
                               uint16_t c2);

// A line from (x0, y0) to (x1, y1), clipped to the canvas, in the current
// colour.
static inline void DrawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1) {
  PlanarPoint a;
  PlanarPoint b;

  a.x = x0;
  a.y = y0;
  b.x = x1;
  b.y = y1;
  PlanarDrawClippedLine(a, b);
}

// The marker on the locked target: a square, and the same square turned by 45
// degrees, which makes a star of it. Each begins with a GOTO that PatchGoto
// fills in with the marker's top left corner, 6 pixels up and to the left of
// the target.
static uint8_t kPlotVmProgramHudTargetSquare[] = {
    PLOT_GOTO(0, 0),  // filled in by PatchGoto
    PLOT_RECT(11, 11),
    PLOT_END
};

static uint8_t kPlotVmProgramHudTargetRotSquare[] = {
    PLOT_GOTO(0, 0),      // filled in by PatchGoto
    PLOT_MOVE(6, -2),     // to the top
    PLOT_LINE_TO(7, 8),
    PLOT_LINE_TO(-7, 8),  // to the bottom
    PLOT_MOVE(-1, 0),
    PLOT_LINE_TO(-7, -8),
    PLOT_LINE_TO(7, -8),
    PLOT_END
};

// The sight of the air-to-ground weapons, a cross with its middle at (160,52).
static const uint8_t kPlotVmProgramHudCrosshair[] = {
    PLOT_GOTO(140, 52),
    PLOT_HLINE(40),  // to (180,52)
    PLOT_GOTO(160, 32),
    PLOT_VLINE(40),  // to (160,72)
    PLOT_END
};

// The large X across the HUD, for a target that is too close.
static const uint8_t kPlotVmProgramHudLockX[] = {
    PLOT_GOTO(112, 16),
    PLOT_SPOKE(96, 75),   // to (208,91)
    PLOT_GOTO(112, 91),
    PLOT_SPOKE(96, -75),  // to (208,16)
    PLOT_END
};

// Sets the position of a plot program's leading GOTO. Only the low byte of x
// is written, so x must be 0..255.
static void PatchGoto(uint8_t *prog, int16_t x, int16_t y) {
  prog[1] = x;
  prog[2] = y;
  prog[3] = (uint16_t)y >> 8;
}

static void ExecPlot(const uint8_t *program) {
  PlanarExecPlotVmProgram(program);
}

// Where a point falls on the screen on one axis, in pixels from the middle of
// the view: its view coordinate over its depth. A result that does not fit 16
// bits is cut to its low 16. The original's processor faults there.
static int16_t ProjectAxis(Fp16_16 axis, int16_t depth) {
  uint32_t bits = axis.bits;

  return Idiv32x16(Fp16_16ToSigned24(bits), depth);
}

// The status words of the HUD, in the order in which DrawWeaponAndSystemStatus
// takes the controls. It steps by their lengths of 4, 5 and 6 letters, so a
// word of another length needs a change there.
static const uint8_t kControlStatusLabels[] =
    "GEA\xd2" "FLAP\xd3" "BRAKE\xd3" "AUT\xcf";

// The weapons' names, by weapon slot. The cannon's begins with a move of 8
// pixels to the right (0x11), because its count is two digits longer.
static const uint8_t kWeaponNameStrings[] =
    "AIAA\xcd" "AMRAA\xcd" "AIM 9\xd2" "ASRAA\xcd" "BACKWINDE\xd2"
    "MAVERIC\xcb" "CS\xd7" "MRAS\xcd" "ASAL\xcd" "\x11" "CANNO\xce";

// asm: DrawCannonRoundsCount ac75..ac8a
// Prints how many cannon rounds are left, always as four digits. The game
// counts rounds in tens, so the last digit is a fixed 0. The first can only be
// 0 or 1, and from 2000 rounds up the number would print wrongly.
static void DrawCannonRoundsCount(uint8_t tens) {
  uint16_t hundreds = '0';

  if (tens >= 100) {
    tens -= 100;
    hundreds = '1';
  }
  TextVmRunByte(hundreds);
  TextVmDrawTwoDigits(tens);
  TextVmRunByte('0');
}

// asm: DrawWeaponAndSystemStatus abbc..ac75 -> RunTextChunk
// The status words at the right of the HUD, GEAR, FLAPS, BRAKES and AUTO, each
// while the control is in use and not wrecked. Then, at the left, how many of
// the selected weapon are left, and its name.
static inline void DrawWeaponAndSystemStatus(void) {
  const uint8_t *label = kControlStatusLabels;
  uint8_t flags[4];
  uint16_t remaining;
  uint16_t slot = g_combat.selected_weapon;

  flags[0] = g_flight.landing_gear_flags;
  flags[1] = g_flight.flaps_flags;
  flags[2] = g_flight.brakes_flags;
  flags[3] = g_flight.autopilot_flags;
  g_text.glyph = TextVmBlitGlyph;
  g_text.cursor_y = 82;
  for (remaining = 4; remaining != 0; --remaining) {
    if (((flags[4 - remaining] ^ 0x02) & 0x03) == 0) {
      g_text.cursor_x = 200;
      (void)TextVmRunChunk(label);
    }
    // On to the next word: 4, 5 and 6 bytes for GEAR, FLAPS and BRAKES.
    label += 8 - remaining;
    g_text.cursor_y += 6;
  }
  // The count and the name, which are placed apart: to move one, move both.
  // The HUD's left edge is at column 88, so the count, at 92, is as far left
  // as it can go. The view with no panel uses the same positions,
  // kNoPanelHudRowOffset rows lower. The weapons display on the centre MFD has
  // a count of its own (DrawMfdWeaponLoadout).
  g_text.cursor_x = 92;
  g_text.cursor_y = 88;
  if (slot < kArmamentPodOrCannonSlot) {
    TextVmDrawTwoDigits(g_combat.loadout.weapon_counts[slot]);
  } else {
    DrawCannonRoundsCount(g_combat.loadout.weapon_counts[slot]);
  }
  g_text.cursor_x = 104;
  g_text.cursor_y = 88;
  (void)TextVmRunNthChunk(kWeaponNameStrings, slot);
}

// asm: DrawWeaponSightAndTargetBox ace6..ad98 -> none: the lock X's two
//   DrawLine calls (ad86, ad95) are the plot program kPlotVmProgramHudLockX,
//   which draws the same two lines
// Marks the locked target on the HUD with a small square. Once the target is
// in range of the selected weapon the square flashes into a star, and the
// panel's ARM lamp lights if there is a missile free to fire. Closer than 3200
// feet a large X flashes across the HUD instead, and ARM stays dark.
//
// Depths here are in view units, which are half of the world's: 8 feet.
static inline void DrawTargetBox(void) {
  ConstEntityPtr target = CombatActiveTarget();
  int16_t depth;
  int16_t x;
  int16_t y;

  // ARM goes out, and is lit again below if there is a shot. With the HUD off
  // this function does not run, so the lamp stays as it last was.
  g_system_readout_state &= (uint16_t)~kSysReadoutMasterArm;
  if (target == 0) {
    return;
  }
  // Nothing for a target nearer than 256 feet, or behind the view.
  depth = target->view.z.i;
  if (depth < 32) {
    return;
  }
  // The top left corner of the marker, whose middle is the target. The middle
  // of the view is at (160,56), and half a marker is 6 pixels. The crosshair
  // is not there but 4 rows higher, at (160,52).
  //
  // A corner outside rows 10..83 or columns 96..211 draws nothing. Each test
  // takes the lower bound off and compares unsigned, so one comparison covers
  // both ends.
  //
  // The row comes first, as in the original. There the divide in ProjectAxis
  // faults for a target far to one side and close ahead, unless the row has
  // already ruled it out. Here the result is only cut to 16 bits.
  y = ProjectAxis(target->view.y, depth) + 50;
  if ((uint16_t)(y - 10) >= 74) {
    return;
  }
  x = ProjectAxis(target->view.x, depth) + 154;
  if ((uint16_t)(x - 96) >= 116) {
    return;
  }
  PatchGoto(kPlotVmProgramHudTargetSquare, x, y);
  ExecPlot(kPlotVmProgramHudTargetSquare);
  // With an air-to-air weapon the message line says IN SIGHT, renewed every
  // frame for a second.
  if (CombatWeaponTargetKind() == kTargetKindAir) {
    PostPanelMessage(kPanelMessageInSight, SECONDS(1));
  }
  // Out of range: the square is all.
  if (depth > (int16_t)CombatWeaponMaxRange()) {
    return;
  }
  // Closer than 400 (3200 feet) the X flashes, 16 ticks on and 16 off.
  if (depth < 400) {
    if ((g_cockpit.game_tick_snapshot & 0x10) != 0) {
      ExecPlot(kPlotVmProgramHudLockX);
    }
    return;
  }
  // ARM asks only for a free missile and does not look at damage: with the
  // weapons damaged it still lights, but no missile leaves.
  if (g_scene.player_missile_pool.free_list != 0) {
    g_system_readout_state |= kSysReadoutMasterArm;
  }
  // The second square flashes, 32 ticks on and 32 off, whether or not a
  // missile is free.
  if ((g_cockpit.game_tick_snapshot & 0x20) == 0) {
    return;
  }
  PatchGoto(kPlotVmProgramHudTargetRotSquare, x, y);
  ExecPlot(kPlotVmProgramHudTargetRotSquare);
}

// asm: DrawWeaponSightAndTargetBox ac8a..ace6
// The sight of the selected weapon, then the marker on the locked target. The
// three sights share their middle, column 160 and row 52. The two that are art
// need the HUD's row offset added, as sprites do. The crosshair is lines,
// which go through the canvas, and that has been moved already
// (DrawHudFrameAndReadouts).
static inline void DrawWeaponSight(void) {
  uint8_t slot = g_combat.selected_weapon;
  uint16_t color = g_cockpit.hud_color;

  // Slots 0 to 4 are air-to-air missiles, 5 to 8 air-to-ground weapons.
  if (slot >= kWeaponSlotCannon) {
    BlitCockpitStencil(kGunSightArt, 41 + g_hud_row_offset, 144, 4, 23, color,
                       color);
  } else if (slot >= 5) {
    ExecPlot(kPlotVmProgramHudCrosshair);
  } else {
    BlitCockpitStencil(kAamSightArt, 34 + g_hud_row_offset, 136, 6, 37, color,
                       color);
  }
  // The HUD's colour again, after the stencil.
  DisplayHwSetFillColor(color);
  DrawTargetBox();
}

// A quarter of a world coordinate, for a direction worked out off the map.
// There a coordinate needs a 17th bit, which is bit 0 of `top`, and the 16
// bits of `hi` alone would have wrapped.
static int16_t WarZoneVectorAxis(uint16_t hi, uint16_t top) {
  return SarI16_1((hi >> 1) | ((top & 1u) << 15));
}

// Flashed on the HUD outside the war zone. The gap after VECTOR is for the
// heading, at kVectorReturnBearingX.
static const uint8_t kVectorForWarZoneScript[] =
    "\x17\x38" "VECTOR" TEXT_VM_COLUMN("\x50") "FOR WAR ZON\xc5";

// Outside the war zone, flashes VECTOR 0120 FOR WAR ZONE on the HUD, 32 ticks
// on and 32 off. The number is the heading in degrees that leads back to the
// middle of the map.
static inline void DrawVectorForWarZone(void) {
  Angle bearing;

  if ((g_flight.player_state_flags & kPlayerStateOutOfWarZone) == 0 ||
      (g_cockpit.game_tick_snapshot & 0x20) == 0) {
    return;
  }
  (void)TextVmRunScriptInSmallFont(kVectorForWarZoneScript);
  // The direction from the middle of the map to the player, turned half round.
  bearing =
      (Atan2(
           WarZoneVectorAxis(g_player.position.x.i, g_flight.position_x_top),
           WarZoneVectorAxis(g_player.position.z.i, g_flight.position_z_top)) ^
       (uint16_t)kAngleHalfTurn);
  g_text.cursor_x = kVectorReturnBearingX;
  TextVmDrawFourDigits(Mul16(bearing, kHeadingAngleScale) >> 16);
}

// Whether the current rung's label is drawn, which goes by where the rung
// starts before it is clipped.
static inline uint8_t LadderbarLabelInBounds(void) {
  if ((uint16_t)g_rung_y0 >= kLadderbarLabelBoundY) {
    return 0;
  }
  if ((g_rung_y0 | g_rung_x0) < 0) {
    return 0;
  }
  return (uint16_t)g_rung_x0 < kLadderbarLabelBoundX;
}

// asm: DrawPitchRung af1d..af6e
// Draws the current rung, clipped to the ladder's window, with its pitch in
// tens of degrees at its left end. Every call moves on to the next label,
// drawn or not, so the rungs must be drawn in order.
static void DrawPitchRung(void) {
  PlanarPoint a;
  PlanarPoint b;
  uint8_t label;
  uint8_t packed;

  a.x = g_rung_x0;
  a.y = g_rung_y0;
  b.x = g_rung_x1;
  b.y = g_rung_y1;
  if (PlanarClipLineWithin(kLadderbarClipRightX, kLadderbarClipBottomY, &a,
                           &b)) {
    DrawLine((a.x + kLadderbarScreenOffsetX), (a.y + kLadderbarScreenOffsetY),
             (b.x + kLadderbarScreenOffsetX), (b.y + kLadderbarScreenOffsetY));
  }
  label = g_display.ladderbar_label_index + 1;
  if (label >= kLadderbarLabelCount) {
    label = 0;
  }
  g_display.ladderbar_label_index = label;
  if (!LadderbarLabelInBounds()) {
    return;
  }
  packed = kLadderbarPitchLabels[label];
  g_text.cursor_x = g_rung_x0 + kLadderbarLabelColumnOffset;
  g_text.cursor_y = g_rung_y0 + kLadderbarLabelRowOffset;
  TextVmDrawHexByte(packed);
}

// asm: StepAndDrawPitchRung af15..af1d
// Moves the rung one step up the ladder and draws it.
static void StepAndDrawPitchRung(void) {
  g_rung_x0 += g_rung_step_x;
  g_rung_y0 -= g_rung_step_y;
  g_rung_x1 += g_rung_step_x;
  g_rung_y1 -= g_rung_step_y;
  DrawPitchRung();
}

// asm: DrawPitchLadder ae75..af15
// The pitch ladder in the middle of the HUD: three rungs parallel to the
// horizon, ten degrees apart. They slide as the nose goes up and down, and
// tilt as the aircraft banks.
static inline void DrawLadderbar(void) {
  uint16_t numerator;
  uint16_t remainder;
  int16_t first_rung_offset;
  int16_t sin_roll;
  int16_t cos_roll;
  int16_t spread_x;
  int16_t origin_x;
  int16_t origin_y;
  int16_t half_step_x;
  int16_t half_step_y;

  // A temporary instrument fault hides the ladder alone. Lasting damage hides
  // all of the HUD but its frame and VECTOR, in DrawHudReadouts.
  if ((HiU8(g_flight.damaged_systems_flags) & kDamagedSysInstruments) != 0) {
    return;
  }
  // The quotient says which label comes first, and the remainder how far the
  // rungs have slid. The half turn is there because the labels start near
  // upside down.
  numerator = g_player.pitch ^ kAngleHalfTurn;
  g_display.ladderbar_label_index = numerator / kLadderbarPitchDivisor;
  remainder = (uint8_t)(numerator % kLadderbarPitchDivisor);
  // How far the first rung is below the middle of the window, doubled like
  // kLadderbarStepScale.
  first_rung_offset = (kLadderbarPitchDivisor + remainder) * 2;
  sin_roll = TrigSin(g_player.roll);
  cos_roll = TrigCos(g_player.roll);
  g_rung_step_x = Imul16Hi(sin_roll, kLadderbarStepScale);
  g_rung_step_y = Imul16Hi(cos_roll, kLadderbarStepScale);
  spread_x = Imul16Hi(sin_roll, first_rung_offset);
  origin_x = kLadderbarCenterX - spread_x;
  origin_y = kLadderbarCenterY + Imul16Hi(cos_roll, first_rung_offset);
  // The ends of a rung are half a step to either side of its middle.
  half_step_x = SarI16_1(g_rung_step_x);
  half_step_y = SarI16_1(g_rung_step_y);
  g_rung_x0 = origin_x - half_step_y;
  g_rung_y0 = origin_y - half_step_x;
  g_rung_x1 = origin_x + half_step_y;
  g_rung_y1 = origin_y + half_step_x;
  DrawPitchRung();
  StepAndDrawPitchRung();
  StepAndDrawPitchRung();
}

// asm: LoadHudReadoutValues ae4c..ae60 -> caller LoadAltitudeAndAirspeed
// The player's heading as the compass shows it, 0..359 degrees. The game's
// angles grow anticlockwise and the compass clockwise, so it is 360 less the
// angle, except that 0 stays 0.
static inline uint16_t CompassHeadingDegrees(void) {
  uint16_t high = Mul16(g_player.heading, kHeadingAngleScale) >> 16;

  return high == 0 ? 0 : (360u - high);
}

// asm: LoadAltitudeAndAirspeed ae60..ae75
// The altitude in feet and the airspeed in mph. A world unit is four feet, and
// the airspeed is kept in eighths of a mile an hour.
static void LoadAltitudeAndAirspeed(void) {
  uint16_t delta =
      ((uint16_t)kAltitudeZeroRef - (uint16_t)g_player.position.y.i);

  g_readout_altitude = delta << 2;
  g_readout_airspeed = g_flight.airspeed >> 3;
}

// asm: ClearRect 61db..625e
// Clears a rectangle of the page to black. `x` is in pixels, a multiple of 8,
// and the width in groups of 8. (The original's CGA and Tandy variants are for
// hardware that this port does not support.)
static void ClearRect(int16_t y, int16_t x, uint8_t width_groups,
                      uint8_t rows) {
  DisplayHwClearRows(g_planar.segment,
                     (uint16_t)(g_display.RowOffsetTable[y] + (uint16_t)x) >> 3,
                     width_groups, rows);
}

// The three MFDs. Mission setup gives each its first display. Until then they
// are in mode 0, as failed MFDs, which the keys do not change. (MfdLeft b3d8,
// MfdCenter b3e6, MfdRight b3f4.)
MfdPanel g_mfd_panels[kMfdCount] = {
    {0, 0, 32, 0},   // left
    {0, 0, 128, 0},  // centre
    {0, 0, 224, 0}   // right
};

// The last game tick at which a second press of the eject key still ejects.
static uint16_t g_eject_confirm_deadline;

// The all-round radar's range, in world units and as the shift, 6..9, that
// turns a distance into pixels. The two belong together, so only
// SetRadarScopeRange changes them. (Smc_RadarScopeRange b859,
// Smc_RadarScopeShift b9a3.)
static uint8_t g_radar_scope_shift = 9;
static uint16_t g_radar_scope_range = kRadarScopeRangeInit;

// The warning lamps for this frame. THREAT starts out dark, and every contact
// plotted on a scope lights it.
static uint8_t g_panel_lamp_work;

// The range as the all-round radar shows it, two characters for each shift
// from 6 up. They are rough if they mean miles: the ranges are 1.9, 3.9, 7.8
// and 15.5. (RadarRangeDigits, b8e3.)
static const uint8_t kRadarRangeDigits[8] = {' ', '2', ' ', '5',
                                             '1', '0', '2', '0'};

MfdPanel *CockpitMfd(uint8_t index) {
  return index < kMfdCount ? &g_mfd_panels[index] : 0;
}

// asm: RepaintLoadoutMfd b4b4..b4cf
void RepaintLoadoutMfd(void) {
  MfdPanel *mfd = &g_mfd_panels[kMfdCenter];

  if (mfd->mode != 1) {
    return;
  }
  mfd->page_mask = 0;
}

// asm: KeyCycleMfdLeft 9df9..9e0c
// asm: KeyCycleMfdCenter 9e11..9e1b
// The keys 1, 2 and 3. (KeyCycleMfdLeft, 9df9.)
void CockpitCycleMfd(uint16_t index) {
  MfdPanel *mfd = &g_mfd_panels[index];

  mfd->page_mask = 0;
  if ((int8_t)mfd->mode <= 0) {
    return;
  }
  // Down to 1, and then 3 again.
  --mfd->mode;
  if (mfd->mode == 0) {
    mfd->mode = 3;
  }
  PlayKeyClick();
}

// asm: SetRadarScopeRange 9f56..9f66
// Sets the all-round radar's range, `range_step` 0..3 for 1.9, 3.9, 7.8 or
// 15.5 miles. A contact at that distance is then 20 pixels from the middle,
// which is the scope's edge.
static void SetRadarScopeRange(uint8_t range_step) {
  uint16_t shift = (uint8_t)(range_step & 3);

  g_radar_scope_range = 2560u << shift;
  g_radar_scope_shift = shift + 6;
}

void CockpitResetRadarRange(void) {
  SetRadarScopeRange(3);
}

// asm: KeyCycleRadarRange 9f42..9f56 -> SetRadarScopeRange
void CockpitCycleRadarRange(void) {
  if ((g_flight.damaged_systems_flags & kDamagedSysRadarFault) != 0) {
    return;
  }
  PlayKeyClick();  // 9f49
  // One step shorter: the shift is 6 more than the step, and this takes off
  // one more.
  SetRadarScopeRange((g_radar_scope_shift - 7) & 3);
}

uint8_t CockpitRadarScopeShift(void) {
  return g_radar_scope_shift;
}

// asm: ResetMfdPageMasks a713..a71f
void CockpitResetMfdPageMasks(void) {
  uint16_t i;

  for (i = 0; i < kMfdCount; ++i) {
    g_mfd_panels[i].page_mask = 0;
  }
}

// asm: HandleFlightInput 9d4c..9d6f
void CockpitTickEjectArm(void) {
  uint16_t previous_right;

  // The prompt stays up through the deadline's own tick.
  if (SubI16(g_eject_confirm_deadline, g_game_tick) >= 0) {
    return;
  }
  // The time is up: all three lose the prompt, and are drawn afresh if they had
  // it.
  previous_right = g_mfd_panels[kMfdRight].mode;
  g_mfd_panels[kMfdLeft].mode &= (uint8_t)~kMfdModeEjectPrompt;
  g_mfd_panels[kMfdCenter].mode &= (uint8_t)~kMfdModeEjectPrompt;
  g_mfd_panels[kMfdRight].mode &= (uint8_t)~kMfdModeEjectPrompt;
  if ((int8_t)previous_right < 0) {
    CockpitResetMfdPageMasks();
  }
}

// asm: KeyEject 9fca..9fd2
// asm: KeyEject a004..a01b
uint8_t CockpitArmEject(void) {
  if ((g_mfd_panels[kMfdLeft].mode & kMfdModeEjectPrompt) != 0) {
    return 0;
  }
  g_mfd_panels[kMfdLeft].mode |= kMfdModeEjectPrompt;
  g_mfd_panels[kMfdCenter].mode |= kMfdModeEjectPrompt;
  g_mfd_panels[kMfdRight].mode |= kMfdModeEjectPrompt;
  g_eject_confirm_deadline = g_game_tick + 256;  // a010..a015
  PlayKeyClick();                                // a018
  CockpitResetMfdPageMasks();
  return 1;
}

// The two banners for an aircraft stopped on a runway.
static const uint8_t kQuitMissionChunk[] =
    TEXT_VM_HIT_ESC_TO "QUIT " "\xea";
static const uint8_t kWellDoneEndMissionChunk[] =
    "WELL DONE. " TEXT_VM_HIT_ESC_TO "END " "\xea";

// asm: CheckGroundContact 953f..9593
// HIT ESC TO QUIT MISSION, or WELL DONE. HIT ESC TO END MISSION once the
// mission is complete. When to draw it is decided by CheckGroundContact, in
// s_player.c, which in the original is one routine with this.
void CockpitDrawGroundedBanner(void) {
  int16_t row;
  int16_t column;
  const uint8_t *banner;

  // Row 23, and lower in the view with no panel, like the rest of the HUD.
  row = 23;
  if (g_view.mode != 0) {
    if (g_view.mode != kViewModeCockpitNoPanel) {
      return;
    }
    row = 107;
  }
  // Each banner has its own column, to be in the middle. Head to head
  // has no QUIT banner.
  if ((g_flight.player_state_flags & kPlayerStateMissionComplete) != 0) {
    column = 92;
    banner = kWellDoneEndMissionChunk;
  } else if (IS_HEAD_TO_HEAD(g_current_mission_id)) {
    return;
  } else {
    column = 112;
    banner = kQuitMissionChunk;
  }
  Bind();
  BeginScreen();
  DisplayHwSetFillColor(g_cockpit.hud_color);
  g_text.glyph = TextVmBlitGlyph;
  g_text.cursor_y = row;
  g_text.cursor_x = column;
  (void)TextVmRunChunk(banner);
}

// asm: MarkMfdDrawnOnPage b402..b410
// Notes that this MFD has been drawn on the current page. Returns 1 the first
// time, when all of it must be drawn, and 0 after that, when only what changes
// must be.
static uint8_t MarkMfdDrawnOnPage(MfdPanel *mfd) {
  uint8_t page_bit = g_draw_page->page_mask;

  if ((mfd->page_mask & page_bit) != 0) {
    return 0;
  }
  mfd->page_mask |= page_bit;
  return 1;
}

// Copies a rectangle of art from segment 4, the panel's and the MFDs', to the
// page.
static inline void BlitPanelArt(uint16_t offset, uint16_t y, uint16_t x,
                                uint16_t groups, uint16_t rows) {
  Blit(Seg4At(0), offset, y, x, groups, rows);
}

// Fills an MFD with a picture from segment 4.
static void BlitMfdBackground(const MfdPanel *mfd, uint16_t source_offset) {
  BlitPanelArt(source_offset, kMfdBackdropY, mfd->x, kMfdBackdropGroups,
               kMfdBackdropRows);
}

// Blanks a whole MFD.
static void DrawBlankMfd(MfdPanel *mfd) {
  ClearRect(kMfdBackdropY, mfd->x, kMfdBackdropGroups, kMfdBackdropRows);
}

// Draws a stencil from segment 5: weapon sights, lamps and labels. Pixels in
// its first layer alone are black, in the second alone `c1`, in both `c2`.
static void BlitCockpitStencil(uint16_t offset, uint16_t y, uint16_t x,
                               uint16_t groups, uint16_t rows, uint16_t c1,
                               uint16_t c2) {
  BlitStencil(Seg5At(0), offset, y, x, groups, rows, 0, c1, c2);
}

// Copies a rectangle of art from segment 5, which is stored in another plane
// order than segment 4's.
static inline void BlitLampArt(uint16_t offset, uint16_t y, uint16_t x,
                               uint16_t groups, uint16_t rows) {
  BlitPerPlane(Seg5At(0), offset, y, x, groups, rows);
}

// Draws the part of the map that falls inside the right MFD. (center_x,
// center_y) is where the middle of the map goes, in pixels from the MFD's top
// left corner. This is the original's BlitImageInWindow for this map and this
// place only, so its two halves, for a window that starts left of the map and
// for one that starts on it, are all the cases there are.
static inline void DrawMfdMapWindow(int16_t center_x, int16_t center_y) {
  PositionAdjustedBlit blit;
  int16_t src_x;
  int16_t src_y;
  int16_t first_row;
  int16_t last_row;
  uint16_t dest;
  uint16_t source_offset;

  // The MFD's top left corner, in the map's pixels. center_x is 32 less a
  // value in -64..63, so src_x is -24..103, and some of the map always shows
  // from side to side.
  src_x = kMfdMapHalfExtent - center_x;
  src_y = kMfdMapHalfExtent - center_y;
  first_row = src_y < 0 ? -src_y : 0;
  last_row = kMfdMapPixels - src_y;
  if (last_row > kMfdBackdropRows) {
    last_row = kMfdBackdropRows;
  }
  if (first_row >= last_row) {
    return;
  }
  blit.rows = last_row - first_row;
  src_y += first_row;
  blit.segment = (uint16_t)g_draw_page->draw_segment_high << 8;
  dest =
      (uint16_t)(g_display.RowOffsetTable[kMfdBackdropY] + kMfdMapViewportX) >>
      3;
  dest = dest + (uint16_t)first_row * DISPLAY_ROW_BYTES;
  source_offset = kMfdMapSourceOffset + (uint16_t)src_y * kMfdMapSourceRowBytes;
  DisplayHwBeginUnmasked();
  if (src_x < 0) {
    uint16_t lead = (uint8_t)-src_x;
    uint16_t first_col = (uint8_t)(lead >> 3);

    // The MFD starts left of the map. Whole groups before the map stay blank,
    // and the group that the map's left edge falls in is drawn under a partial
    // mask.
    blit.offset = dest + first_col;
    blit.columns = kMfdBackdropGroups - first_col;
    blit.rotate = lead & 7;
    blit.mask = (1u << blit.rotate) - 1u;
    blit.first_column_mask = (1u << (8 - blit.rotate)) - 1u;
    blit.trailing_mask = 0;
  } else {
    uint16_t shift = (uint8_t)src_x & 7;
    int16_t trail_x;

    blit.offset = dest;
    blit.columns = (int16_t)(kMfdMapPixels - src_x) >> 3;
    if (blit.columns > kMfdBackdropGroups) {
      blit.columns = kMfdBackdropGroups;
    }
    // `rotate` and `mask` treat a shift of 0 differently on purpose. The
    // adapter's rotate count has three bits, so 8 becomes 0. The mask selects
    // the bits that come from the previous source group, and at shift 0 that
    // is all of them, 0xff. Folding the mask's shift to 0 as well would select
    // the new group and draw the map one group too far.
    blit.rotate = (8u - shift) & 7u;
    blit.mask = (1u << (8u - shift)) - 1u;
    blit.first_column_mask = 0;
    blit.trailing_mask = 0;
    trail_x = src_x + blit.columns * 8;
    if (blit.columns < kMfdBackdropGroups && trail_x < kMfdMapPixels) {
      blit.trailing_mask = 0xffu << (8 - (uint8_t)(kMfdMapPixels - trail_x));
    }
    source_offset += ((uint16_t)src_x >> 3) * DISPLAY_PLANE_COUNT;
  }
  blit.source = Seg7At(source_offset);
  DisplayHwPositionAdjustedSpriteWindow(&blit);
  DisplayHwEndUnmasked();
}

// Near an edge of the map the MFD reaches past it, and that part has to be
// blanked: a strip above or below the map, then one to the left or right of
// what remains. The arguments are DrawMfdMapWindow's. A side strip is rounded
// up to whole groups, so it can cover the map's edge, and the map must be
// drawn after it.
static inline void ClearMfdMapMargins(int16_t center_x, int16_t center_y) {
  int16_t map_y = kMfdBackdropY;
  int16_t map_rows = kMfdBackdropRows;
  int16_t strip;
  int16_t margin;

  // Rows above the map.
  margin = center_y - kMfdMapHalfExtent;
  strip = map_y;
  if (margin > 0) {
    map_y += margin;
  } else {
    // Rows below it: 52 - (center_y + 72).
    margin = -20 - center_y;
    strip = kMfdBackdropY + kMfdBackdropRows - margin;
  }
  if (margin > 0) {
    ClearRect(strip, kMfdMapViewportX, kMfdBackdropGroups, margin);
    map_rows -= margin;
  }
  // Columns left of the map.
  margin = center_x - kMfdMapHalfExtent;
  strip = kMfdMapViewportX;
  if (margin <= 0) {
    // Columns right of it: 64 - (center_x + 72).
    margin = -8 - center_x;
    strip = kMfdMapViewportX + kMfdMapViewportWidth - margin;
  }
  if (margin > 0) {
    ClearRect(map_y, strip, (int16_t)(margin + 7) >> 3, map_rows);
  }
}

// asm: BlitImageInWindow 5ee5..6065
// asm: DrawMfdMapPlain b8eb..b99f
// Right MFD: the moving map, with the aircraft always in the middle. Blank
// outside the war zone, where there is no map to show.
static void DrawMfdMapPlain(MfdPanel *mfd) {
  int16_t center_x;
  int16_t center_y;

  if ((g_flight.player_state_flags & kPlayerStateOutOfWarZone) != 0) {
    DrawBlankMfd(mfd);
    return;
  }
  // The map moves one pixel for every 512 world units (0.4 mile): left as the
  // aircraft flies east, and down as it flies north.
  center_x = 32 - SarHi8_1(g_player.position.x.i);
  center_y = 26 + SarHi8_1(g_player.position.z.i);
  ClearMfdMapMargins(center_x, center_y);
  DrawMfdMapWindow(center_x, center_y);
}

// asm: DrawMfdMapWithHeading b60d..b65e -> DrawLine
// Right MFD: the map with a mark for the aircraft and a line that shows which
// way it is heading. Outside the war zone the map is blank, but the mark and
// the line are still drawn.
static void DrawMfdMapWithHeading(MfdPanel *mfd) {
  int16_t cos_delta;
  int16_t sin_delta;
  int16_t x0;
  int16_t y0;

  DrawMfdMapPlain(mfd);
  BlitCockpitStencil(kMfdMapAircraftMarkOffset, kMfdMapAircraftMarkY,
                     kMfdMapAircraftMarkX, kMfdMapAircraftMarkGroups,
                     kMfdMapAircraftMarkRows, 15, 15);
  // The line is 15 pixels long. It starts half its length ahead of the middle
  // of the mark, which is at (256,171).
  DisplayHwSetFillColor(15);
  cos_delta = -SarHi8_3(TrigCos(g_player.heading));
  sin_delta = -SarHi8_3(TrigSin(g_player.heading));
  x0 = SarI16_1(sin_delta) + 256;
  y0 = SarI16_1(cos_delta) + 171;
  DrawLine(x0, y0, (sin_delta + x0), (cos_delta + y0));
}

// asm: DrawMfdStatic b7ca..b803
// Static, like a television without a signal. A failed MFD shows it, and so do
// the left MFD's displays in stealth and the missile camera between pictures.
//
// It moves because every 8 ticks (0.08 seconds) it shows another part of the
// noise at the end of segment 4. The noise is 0x1380 bytes, and the furthest
// picture ends 0x1360 bytes into it. A factor above 0xd20 would read past it.
// Each MFD that shows static draws a number of its own from the
// random stream.
static void MfdFailedStatic(MfdPanel *mfd) {
  uint16_t source_offset;

  if ((g_game_tick_periods_elapsed & 0x0008) != 0) {
    uint16_t random = Random();
    uint32_t product = Mul16(random, 0x0d00);

    mfd->static_seed = product >> 16;
    mfd->page_mask = 0;
  }
  if (!MarkMfdDrawnOnPage(mfd)) {
    return;
  }
  source_offset = (kMfdStaticArtBase + (mfd->static_seed & kMfdStaticSeedMask));
  BlitMfdBackground(mfd, source_offset);
}

// One figure of the flight report: five digits, on the row above the last one.
static void DrawFlightDataDigits(uint16_t value) {
  g_text.cursor_y -= 7;
  g_text.cursor_x = 152;
  TextVmDrawFiveDigits(value);
}

// asm: DrawMfdFlightData b410..b454 -> DrawFiveDigits
// Centre MFD: the flight report. From the bottom up: altitude in feet,
// airspeed in mph, thrust in percent, and fuel.
static void DrawMfdFlightData(MfdPanel *mfd) {
  if (MarkMfdDrawnOnPage(mfd)) {
    BlitMfdBackground(mfd, kMfdFlightReportBackdropOffset);
  } else {
    // Only the column of numbers: 24 x 26 pixels at (152,164).
    ClearRect(164, 152, 3, 26);
  }
  // The altitude goes on row 185, 7 above this start, and each next figure 7
  // rows higher.
  DisplayHwSetFillColor(10);
  LoadAltitudeAndAirspeed();
  g_text.cursor_y = 192;
  DrawFlightDataDigits(g_readout_altitude);
  DrawFlightDataDigits(g_readout_airspeed);
  DrawFlightDataDigits((g_flight.engine_thrust / 5u));
  DrawFlightDataDigits(g_flight.fuel);
}

// asm: DrawMfdWeaponLoadout b454..b4b4 -> RunTextChunk
// Centre MFD: the weapons display, with the cannon's rounds, the chaff and
// flares left, the load on each of the seven pylons, and the selected weapon.
// It is drawn once on each page and then left, so whatever changes one of
// these must call RepaintLoadoutMfd. The HUD shows the selected weapon's count
// and name as well (DrawWeaponAndSystemStatus).
static void DrawMfdWeaponLoadout(MfdPanel *mfd) {
  // Where each pylon's count goes, x and y, in an arc under the wing.
  // (LoadoutCounterGlyphCoords, b4c1.)
  static const uint8_t kCounterXY[14] = {
      132, 179,  140, 171,  148, 165,  160, 163,  172, 165,  180, 171,
      188, 179};
  uint16_t index;

  if (!MarkMfdDrawnOnPage(mfd)) {
    return;
  }
  BlitMfdBackground(mfd, kMfdWeaponLoadoutBackdropOffset);
  DisplayHwSetFillColor(10);
  g_text.glyph = TextVmBlitGlyph;
  // The cannon's rounds.
  g_text.cursor_y = 178;
  g_text.cursor_x = 156;
  DrawCannonRoundsCount(
      g_combat.loadout.weapon_counts[kArmamentPodOrCannonSlot]);
  // Chaff, then flares, a digit each.
  g_text.cursor_y = 190;
  g_text.cursor_x = 152;
  TextVmRunByte('0' + g_combat.chaff_remaining);
  g_text.cursor_x = 168;
  TextVmRunByte('0' + g_combat.flare_remaining);
  for (index = 0; index < 7; ++index) {
    g_text.cursor_x = kCounterXY[index * 2];
    g_text.cursor_y = kCounterXY[index * 2 + 1];
    TextVmRunByte(g_combat.loadout.PylonLoadoutCountsAscii[index]);
  }
  // The selected weapon's abbreviation.
  g_text.cursor_y = 147;
  g_text.cursor_x = 128;
  (void)TextVmRunChunk(WeaponMenuAbbrevScriptList +
                       WeaponAbbrevOffsets[g_combat.selected_weapon]);
}

// What the missile camera shows once the missile is gone, on two lines.
static const uint8_t kTrackingLostScript[] =
    "\xa4\x48" TEXT_VM_COLOR("\x05") "TRACKING" TEXT_VM_AT("\xaa", "\x4c")
    "LOS\xd4";

// asm: DrawMfdMissileCameraPanel b4cf..b4e5 -> DrawMfdStatic
// asm: DrawMfdTrackingLost b4e5..b4ff
// asm: DrawMfdMissileCamScene b4ff..b60d
// Centre MFD: the view from the player's missile while one is in flight. Once
// it is gone, static for half a second, then TRACKING LOST.
static void DrawMfdMissileCameraPanel(MfdPanel *mfd) {
  uint16_t static_until = g_game_tick;

  if (g_scene.player_missile_pool.active.entity_list == 0) {
    g_combat.missile_cam_static_until_tick = static_until;
    if (SubI16(g_game_tick, g_combat.missile_cam_tracking_lost_tick) < 0) {
      MfdFailedStatic(mfd);
      return;
    }
    DrawBlankMfd(mfd);
    (void)TextVmRunScriptInSmallFont(kTrackingLostScript);
    return;
  }
  if (SubI16(g_game_tick, g_combat.missile_cam_static_until_tick) < 0) {
    MfdFailedStatic(mfd);
    return;
  }
  // A temporary camera fault: every 32 ticks (a third of a second) the picture
  // breaks up, for 6 to 21 ticks, after this frame.
  if ((g_game_tick_periods_elapsed & 0x0020) != 0 &&
      (HiU8(g_flight.damaged_systems_flags) & kDamagedSysCamera) != 0) {
    static_until += (Random() & 0x000f) + 6;
  }
  g_combat.missile_cam_static_until_tick = static_until;
  g_combat.missile_cam_tracking_lost_tick = static_until + 50;
  FlightFrameDrawMissileMfd();
}

// The artificial horizon: a view of 32 x 27 pixels inside the right MFD.
enum {
  kMfdHorizonRightX = 31,
  kMfdHorizonRows = 27,
  kMfdHorizonBaselineY = 14,  // the horizon's row in it when level
  kMfdHorizonScreenY = 160,
  kMfdHorizonScreenX = 256 - 16  // half its width left of column 256
};

// The aircraft symbol over the horizon, which does not move.
static const CockpitFrameSprite kMfdHorizonAircraft[1] = {
    {232, 152, 43, 6, 0x2898}};

// asm: DrawMfdArtificialHorizon b65e..b69d
// Right MFD: the artificial horizon. The routine that paints the main view's
// sky and ground paints a small one here, from the same view angles, under a
// fixed aircraft symbol.
//
// That routine always draws from row 0 and column 0. For the call, the first
// rows of the row table are therefore pointed at the MFD's place on the
// screen, as FlightFrameDrawMissileMfd does for the missile's view. The table
// and the viewport must be put back before anything else is drawn. (The
// original passes a screen position instead.)
static void DrawMfdArtificialHorizon(MfdPanel *mfd) {
  ViewportState main_viewport = g_view.viewport;
  uint16_t saved_rows[kMfdHorizonRows];
  uint16_t row;

  if (MarkMfdDrawnOnPage(mfd)) {
    DrawBlankMfd(mfd);
  }
  g_view.viewport.right_x = kMfdHorizonRightX;
  g_view.viewport.bottom_y_exclusive = kMfdHorizonRows;
  g_view.viewport.center_y = kMfdHorizonBaselineY;
  for (row = 0; row < kMfdHorizonRows; ++row) {
    saved_rows[row] = g_display.RowOffsetTable[row];
    g_display.RowOffsetTable[row] =
        g_display.RowOffsetTable[kMfdHorizonScreenY + row] + kMfdHorizonScreenX;
  }
  PlanarBegin(kMfdHorizonRightX, kMfdHorizonRows);
  ViewDrawHorizon();
  for (row = 0; row < kMfdHorizonRows; ++row) {
    g_display.RowOffsetTable[row] = saved_rows[row];
  }
  g_view.viewport = main_viewport;
  BeginScreen();
  DrawSpriteList(kMfdHorizonAircraft, 1);
}

// asm: RotateOffsetToPlayerHeading ba42..ba77
// Works out how far to the side and how far ahead of the player something is,
// into g_offset_across and g_offset_along, for the scopes that keep the nose
// up. Height plays no part. RadarBounds must have been called, because it
// looks up the sine and cosine of the heading.
static void RotateOffsetToPlayerHeading(int16_t pos_x, int16_t pos_z) {
  int16_t delta_x = SubI16(pos_x, g_player.position.x.i);
  int16_t delta_z = SubI16(pos_z, g_player.position.z.i);

  g_offset_along = SubI16(Imul16Hi(delta_x, g_heading_sin),
                          Imul16Hi(delta_z, g_heading_cos));
  g_offset_across = AddI16(Imul16Hi(delta_x, g_heading_cos),
                           Imul16Hi(delta_z, g_heading_sin));
}

// What a scope does with one contact, given its world position: plot it, if it
// falls on the scope.
typedef void (*RadarBlipFn)(int16_t pos_x, int16_t pos_y, int16_t pos_z,
                            uint8_t color);

// The plot routine and the colour for the walk in progress.
static RadarBlipFn g_radar_blip;
static uint8_t g_radar_color;

// Prepares a scope's search: the box `half` world units to either side of the
// player in X and Z, stopping at the ends of the 16-bit range, and the sine
// and cosine of the heading.
static void RadarBounds(uint16_t half) {
  int16_t x = (uint16_t)g_player.position.x.i;
  int16_t z = (uint16_t)g_player.position.z.i;

  g_radar_window.x_min = SatSubI16(x, half);
  g_radar_window.x_max = SatAddI16(x, half);
  g_radar_window.z_min = SatSubI16(z, half);
  g_radar_window.z_max = SatAddI16(z, half);
  g_heading_cos = TrigCos(g_player.heading);
  g_heading_sin = TrigSin(g_player.heading);
}

// A contact on a scope lights THREAT.
static void RaiseThreat(void) {
  g_panel_lamp_work |= kPanelLampThreat;
}

// Hands one Entity in the box to the scope's plot routine. Returning 0 keeps
// the walk going.
static uint8_t RadarVisitor(EntityPtr node) {
  g_radar_blip(node->pos.x.i, node->pos.y.i, node->pos.z.i, g_radar_color);
  return 0;
}

// Plots those Entities of one search tree that lie within `half_extent` world
// units of the player in X and Z.
static void WalkRadarTree(EntityPtr root, uint16_t half_extent,
                          RadarBlipFn blip, uint16_t color) {
  RadarBounds(half_extent);
  g_radar_blip = blip;
  g_radar_color = color;
  (void)WalkSpatialTreeInBox(root, &g_radar_window, RadarVisitor);
}

// asm: PlotRadarContacts b8d0..b8df
// The range to search. While the opponent in head to head is in stealth, no
// contact of any kind shows beyond 8192 units (6.2 miles).
static uint16_t ClampRadarCullRange(uint16_t range) {
  if ((g_head_to_head.peer_stealth_state & 0x80) != 0 && (range >> 8) >= 32) {
    return 8192;
  }
  return range;
}

// asm: PlotAllRoundScopeBlip b99f..b9d3 -> DrawPixel
// Plots a contact on the all-round radar if it is inside the scope, whose
// radius is 20 pixels. Those below the player are pale blue, the others white.
static void PlotAllRoundScopeBlip(int16_t pos_x, int16_t pos_y, int16_t pos_z,
                                  uint8_t color) {
  int16_t radius;

  (void)color;
  RotateOffsetToPlayerHeading(pos_x, pos_z);
  g_offset_across = SarI16(g_offset_across, g_radar_scope_shift);
  g_offset_along = SarI16(g_offset_along, g_radar_scope_shift);
  radius = Imul8Sq(g_offset_along) + Imul8Sq(g_offset_across);
  if ((uint16_t)radius >= kRadarMidBlipRadiusSq) {
    return;
  }
  RaiseThreat();
  DrawPixel(AddI16(kRadarMidCenterX, g_offset_across),
            AddI16(g_offset_along, kRadarMidBlipCenterY),
            g_player.position.y.i < pos_y ? 13 : 15);
}

// asm: PlotRwrContact b9d3..ba02
// Plots a contact on the RWR if it is inside the scope, whose radius is 11
// pixels of 512 world units each.
static void PlotRwrContact(int16_t pos_x, int16_t pos_y, int16_t pos_z,
                           uint8_t color) {
  int16_t screen_x;
  int16_t screen_z;
  int16_t radius;

  (void)pos_y;
  RotateOffsetToPlayerHeading(pos_x, pos_z);
  screen_z = (int8_t)((uint16_t)g_offset_along >> 8);
  screen_x = (int8_t)((uint16_t)g_offset_across >> 8);
  radius = Imul8Sq(screen_x) + Imul8Sq(screen_z);
  if ((uint16_t)radius >= kRwrRadiusSq) {
    return;
  }
  RaiseThreat();
  DrawPixel(AddI16(kRwrCenterX, screen_x), AddI16(screen_z, kRwrCenterY),
            color);
}

// asm: PlotLongRangeScopeBlip ba02..ba42 -> DrawPixel
// Plots a contact on the long-range radar if it is within 45 degrees of
// straight ahead, which is to say less far to the side than ahead.
static void PlotLongRangeScopeBlip(int16_t pos_x, int16_t pos_y, int16_t pos_z,
                                   uint8_t color) {
  int16_t x_hi;
  int16_t z_hi;
  int16_t screen_x;

  (void)pos_y;
  (void)color;
  RotateOffsetToPlayerHeading(pos_x, pos_z);
  if (g_offset_along >= 0 || g_offset_across <= g_offset_along) {
    return;
  }
  if (NegI16(g_offset_across) <= g_offset_along) {
    return;
  }
  // 3/8 of the high byte, which comes to about a mile a pixel.
  z_hi = SarHi8_2(g_offset_along);
  x_hi = SarHi8_2(g_offset_across);
  screen_x = AddI16(kRadarLongCenterX, x_hi);
  screen_x = AddI16(screen_x, SarI16_1(x_hi));
  RaiseThreat();
  DrawPixel(screen_x,
            AddI16(AddI16(z_hi, SarI16_1(z_hi)), kRadarLongBlipCenterY), 15);
}

// Draws a radar's sweep line in green, from its centre at `angle`. `length` is
// twice the length in pixels. Returns nonzero if the radar is to show no
// contacts, which is outside the war zone or with the radar damaged.
static uint8_t DrawRadarSweep(uint16_t angle, int16_t center_x,
                              int16_t center_y, int16_t length) {
  DisplayHwSetFillColor(5);
  DrawLine(center_x, center_y,
           AddI16(center_x, Imul16Hi(TrigSin(angle), length)),
           SubI16(center_y, Imul16Hi(TrigCos(angle), length)));
  if ((g_flight.player_state_flags & kPlayerStateOutOfWarZone) != 0) {
    return 1;
  }
  return (g_flight.damaged_systems_flags & kDamagedSysRadar) != 0;
}

// asm: DrawMfdRadarAllRound b803..b88e
// Left MFD: the radar all around the player, nose up, with a range that the R
// key changes (CockpitCycleRadarRange). In stealth it shows static.
static void DrawMfdRadarAllRound(MfdPanel *mfd) {
  uint16_t label_index;

  if ((g_flight.panel_lamp_flags & kPanelLampStealth) != 0) {
    MfdFailedStatic(mfd);
    return;
  }
  BlitMfdBackground(mfd, kMfdRadarAllRoundBackdropOffset);
  // The range. The shift is always 6..9, so the index stays inside the table.
  label_index = (uint16_t)(g_radar_scope_shift - 6) << 1;
  DisplayHwSetFillColor(10);
  g_text.cursor_y = kRadarRangeDigitY;
  g_text.cursor_x = kRadarRangeDigitX;
  TextVmBlitGlyph(kRadarRangeDigits[label_index]);
  TextVmBlitGlyph(kRadarRangeDigits[label_index + 1]);
  // The sweep goes round once in 512 ticks (5 seconds).
  if (DrawRadarSweep(((g_game_tick & 0x01f8) << 2), kRadarMidCenterX,
                     kRadarMidCenterY, kRadarMidNeedleLength) == 0) {
    // The enemy's fighters, cruise missiles, SAMs in the air, tanks, and
    // convoys. (all_round_radar_roots, 30b8.)
    static EntityPtr *const kAllRoundRadarRoots[] = {
        &g_scene.groups[kSceneGroupAiFighter].spatial_root,
        &g_scene.groups[kSceneGroupScriptedFlight].spatial_root,
        &g_scene.sam_missile_pool.active.spatial_root,
        &g_scene.groups[kSceneGroupEnemyArmor].spatial_root,
        &g_scene.groups[kSceneGroupRouteTraffic].spatial_root};
    uint16_t range = ClampRadarCullRange(g_radar_scope_range);
    uint16_t index;

    for (index = 0; index < 5; ++index) {
      WalkRadarTree(*kAllRoundRadarRoots[index], range, PlotAllRoundScopeBlip,
                    0);
    }
  }
}

// asm: DrawMfdRadarLongRange b88e..b8eb
// Left MFD: the long-range radar, a quarter circle straight ahead. It shows
// enemy fighters and cruise missiles only, up to 25 miles away whatever range
// is selected. In stealth it shows static.
static void DrawMfdRadarLongRange(MfdPanel *mfd) {
  uint8_t low;
  uint16_t angle;

  if ((g_flight.panel_lamp_flags & kPanelLampStealth) != 0) {
    MfdFailedStatic(mfd);
    return;
  }
  BlitMfdBackground(mfd, kMfdRadarLongRangeBackdropOffset);
  // The sweep goes from 45 degrees left to 45 right in 256 ticks (2.6 seconds)
  // and starts over. `low` is a byte so that the angle wraps from 0x7f0 to 0.
  angle = g_game_tick;
  angle >>= 3;
  angle &= 0x1f;
  low = angle + 0x70;
  low <<= 1;
  angle = low;
  angle <<= 3;
  if (DrawRadarSweep(angle, kRadarLongCenterX, kRadarLongCenterY,
                     kRadarLongNeedleLength) == 0) {
    uint16_t range = ClampRadarCullRange(kRadarCullRangeFull);

    WalkRadarTree(g_scene.groups[kSceneGroupAiFighter].spatial_root, range,
                  PlotLongRangeScopeBlip, 0);
    WalkRadarTree(g_scene.groups[kSceneGroupScriptedFlight].spatial_root, range,
                  PlotLongRangeScopeBlip, 0);
  }
}

// What the locked target is, and the label of its heading. Two bytes of
// position, then the text.
static const uint8_t kTargetIntelMig29Script[] =
    "\x92\x12" TEXT_VM_COLOR("\x0c") "MIG 2\xb9";
static const uint8_t kTargetIntelSu27Script[] =
    "\x92\x12" TEXT_VM_COLOR("\x0c") "SU 2\xb7";
static const uint8_t kTargetIntelBearingScript[] =
    "\x92\x20" TEXT_VM_COLOR("\x05") "BR\xc7";

// asm: DrawMfdTargetIntel b69d..b7ca -> DrawLine
// Left MFD: where the locked target is, what it is, and which way it is
// heading. A bar shows the player's bank, and an upright line sweeps to and
// fro. In stealth there is static instead.
//
// The target shows only near the middle of the view, inside the war zone, with
// the radar undamaged and an air-to-air weapon selected. The number labelled
// BRG is the way the target is heading, not the bearing to it. Anything that
// is not a MIG 29 is called SU 27, even a cruise missile.
static void DrawMfdTargetIntel(MfdPanel *mfd) {
  int16_t roll_sin;
  int16_t roll_cos;
  ConstEntityPtr target;
  int16_t depth;
  int16_t qx;
  int16_t qy;
  int16_t screen_x;
  int16_t screen_y;
  uint16_t sweep_byte;
  uint16_t sweep;

  if ((g_flight.panel_lamp_flags & kPanelLampStealth) != 0) {
    MfdFailedStatic(mfd);
    return;
  }
  BlitMfdBackground(mfd, kMfdTargetIntelBackdropOffset);
  // The bar, the sweep and the figures are green. The bar reaches 15 pixels to
  // either side.
  DisplayHwSetFillColor(5);
  roll_sin = SarI16_3Hi(TrigSin(g_player.roll));
  roll_cos = SarI16_3Hi(TrigCos(g_player.roll));
  DrawLine(SubI16(kTargetIntelCenterX, roll_cos),
           SubI16(kTargetIntelHorizonY, roll_sin),
           AddI16(kTargetIntelCenterX, roll_cos),
           AddI16(kTargetIntelHorizonY, roll_sin));
  if ((g_flight.player_state_flags & kPlayerStateOutOfWarZone) != 0) {
    goto draw_sweep;
  }
  if ((g_flight.damaged_systems_flags & kDamagedSysRadar) != 0) {
    goto draw_sweep;
  }
  if (CombatWeaponTargetKind() != kTargetKindAir) {
    goto draw_sweep;
  }
  target = CombatActiveTarget();
  if (target == 0) {
    goto draw_sweep;
  }
  {
    depth = target->view.z.i;
    if (depth <= 32) {
      goto draw_sweep;
    }
    // The scope shows the middle of the view at a quarter of its size, in a
    // circle of radius 16. The row is worked out from the top of the scope
    // first, where 23 is its middle, and 149 then moves it to the screen.
    qx = SarI16_2(ProjectAxis(target->view.x, depth));
    screen_x = AddI16(kTargetIntelCenterX, qx);
    if ((uint16_t)screen_x >= 96) {
      goto draw_sweep;
    }
    qy = SarI16_2(ProjectAxis(target->view.y, depth));
    screen_y = AddI16(23, qy);
    if ((uint16_t)screen_y >= 46) {
      goto draw_sweep;
    }
    screen_y = AddI16(screen_y, 149);
    if (HiU8((uint16_t)(Imul8Sq(qx) + Imul8Sq(qy))) != 0) {
      goto draw_sweep;
    }
    RaiseThreat();
    DrawPixel(screen_x, screen_y, 15);
    (void)TextVmRunScriptInSmallFont(target->obj_class == kEntityClassMig29
                                         ? kTargetIntelMig29Script
                                         : kTargetIntelSu27Script);
    (void)TextVmRunScriptInCurrentFont(kTargetIntelBearingScript);
    g_text.cursor_x = kTargetIntelBearingX;
    TextVmDrawFourDigits(Mul16(target->heading_idx, kHeadingAngleScale) >> 16);
  }
draw_sweep:
  // The sweep: 0..48 pixels to the right and back in 512 ticks (5 seconds).
  sweep_byte = AbsSarLo8_2(g_game_tick);
  sweep = (sweep_byte << 1) - (sweep_byte >> 1);
  DrawLine(kTargetIntelSweepBaseX + sweep, kTargetIntelSweepY0,
           kTargetIntelSweepBaseX + sweep, kTargetIntelSweepY1);
}

typedef void (*MfdHandler)(MfdPanel *mfd);

// What each MFD shows in modes 0 to 3. The keys go through 3, 2 and 1
// (CockpitCycleMfd). RepaintLoadoutMfd knows the weapons display by its
// number. (b3d8.)
static const MfdHandler kMfdHandlers[kMfdCount][4] = {
    {MfdFailedStatic, DrawMfdRadarAllRound, DrawMfdTargetIntel,
     DrawMfdRadarLongRange},
    {MfdFailedStatic, DrawMfdWeaponLoadout, DrawMfdFlightData,
     DrawMfdMissileCameraPanel},
    {MfdFailedStatic, DrawMfdMapWithHeading, DrawMfdArtificialHorizon,
     DrawMfdMapPlain}};

// asm: DrawMfdPanels b367..b402
// Draws the three MFDs. With the eject key armed each flashes the word EJECT,
// 32 ticks on and 32 off. Switched off with the M key, each is blanked once on
// each page.
//
// They go from right to left, and when more than one shows static that order
// decides which gets which random number.
static void DrawMfdPanels(void) {
  static const uint8_t kWalkOrder[kMfdCount] = {kMfdRight, kMfdCenter,
                                                kMfdLeft};
  uint16_t slot;

  for (slot = 0; slot < kMfdCount; ++slot) {
    uint8_t index = kWalkOrder[slot];
    MfdPanel *mfd = &g_mfd_panels[index];

    if ((mfd->mode & kMfdModeEjectPrompt) != 0) {
      // Have it drawn again every 16 ticks, or the flash would not show.
      if ((g_game_tick_periods_elapsed & 0x0010) != 0) {
        mfd->page_mask = 0;
      }
      if (!MarkMfdDrawnOnPage(mfd)) {
        continue;
      }
      if ((g_cockpit.game_tick_snapshot & 0x20) == 0) {
        DrawBlankMfd(mfd);
        continue;
      }
      ClearRect(kMfdBackdropY, mfd->x, kMfdBackdropGroups, kMfdEjectTopRows);
      BlitPanelArt(kMfdEjectArtOffset, kMfdEjectArtY, mfd->x,
                   kMfdBackdropGroups, kMfdEjectArtRows);
      ClearRect(kMfdEjectBottomY, mfd->x, kMfdBackdropGroups,
                kMfdEjectBottomRows);
      continue;
    }
    if ((g_flight.player_state_flags & kPlayerStateMfdsOff) != 0) {
      if (MarkMfdDrawnOnPage(mfd)) {
        DrawBlankMfd(mfd);
      }
      continue;
    }
    kMfdHandlers[index][mfd->mode](mfd);
  }
}

// Prints the altitude, the airspeed and the compass heading, for the HUD and
// for the external views.
static void DrawAltSpeedHeading(uint16_t alt_row, uint16_t alt_x,
                                uint16_t spd_x, uint16_t hdg_row,
                                uint16_t hdg_x) {
  LoadAltitudeAndAirspeed();
  g_text.cursor_y = alt_row;
  g_text.cursor_x = alt_x;
  TextVmDrawFiveDigits(g_readout_altitude);
  g_text.cursor_x = spd_x;
  TextVmDrawFiveDigits(g_readout_airspeed);
  g_text.cursor_y = hdg_row;
  g_text.cursor_x = hdg_x;
  TextVmDrawFourDigits(CompassHeadingDegrees());
}

// The HUD's G and SECTOR texts. Both have blanks that are filled in before
// they are drawn, at the positions below, so a change to the text moves those.
// What stands in the blanks now is never seen.
static uint8_t g_g_load_script[] =
    "\x52\x2e" "G " TEXT_VM_COLON_SELECT TEXT_VM_RED_ARMY ".G";
static uint8_t g_sector_script[] = "\x61\x48" "SECTOR OA\xc3";
enum {
  kSmcGReadoutSignChars = 4,  // the sign and the first digit
  kSmcGReadoutDigitChar = 7,  // the last digit, which ends the text
  kSmcSectorCodeChars = 9     // two characters, of which the second ends it
};

// asm: DrawHudReadouts aacd..abb1
// What the HUD shows inside its frame:
//
//                    x 88                            x 231
//   y 7             +------------------------------------+
//                   |               [0274]               |  heading
//                   |      VECTOR 0120 FOR WAR ZONE      |
//                   |           01 -----------           |  pitch ladder
//   airspeed, mph   | [00400]                    [12000] |  altitude, feet
//                   |                                    |
//                   |           00 -----------           |
//   g load          | G +1.0                     GEAR    |  controls in use
//   count, weapon   | 04 AIAAM                   FLAPS   |
//                   |              SECTOR 5C     BRAKES  |
//                   |                            AUTO    |
//                   +------------------------------------+
//
// The sight and the marker on the locked target go over that. VECTOR shows
// only outside the war zone, and SECTOR only inside it. With the HUD switched
// off (the H key), or the instruments damaged, only the frame and VECTOR are
// left.
//
// Where to move something:
//   heading, airspeed, altitude   kHeadingDigitX and its neighbours, and
//                                 kPlotVmProgramHudReadoutBoxes
//   VECTOR                        kVectorForWarZoneScript, and
//                                 kVectorReturnBearingX
//   pitch ladder                  kLadderbarScreenOffsetX and its neighbours
//   G, SECTOR                     the first two bytes of their texts, the row
//                                 and half the column
//   controls, weapon              DrawWeaponAndSystemStatus
//   sights, marker                DrawWeaponSight, DrawTargetBox
//
// All of it is also drawn in the view with no panel, kNoPanelHudRowOffset rows
// lower.
static inline void DrawHudReadouts(void) {
  uint16_t magnitude;
  uint8_t sign;
  uint16_t sector_code;

  DisplayHwSetFillColor(g_cockpit.hud_color);
  DrawVectorForWarZone();
  if ((g_flight.player_state_flags & kPlayerStateHudOff) != 0 ||
      (g_flight.damaged_systems_flags & kDamagedSysInstruments) != 0) {
    return;
  }
  DrawLadderbar();
  DrawWeaponAndSystemStatus();
  DrawWeaponSight();
  ExecPlot(kPlotVmProgramHudReadoutBoxes);
  DrawAltSpeedHeading(kHudReadoutRow, kHudAltitudeX, kHudAirspeedX,
                      kHeadingDigitRow, kHeadingDigitX);
  // The g-load, which is kept in tenths: level flight reads G +1.0.
  magnitude = (uint8_t)g_flight.load_factor;
  sign = '+';
  if ((int8_t)magnitude < 0) {
    magnitude = (uint8_t)(0 - magnitude);
    sign = '-';
  }
  g_g_load_script[kSmcGReadoutSignChars] = sign;
  g_g_load_script[kSmcGReadoutSignChars + 1] = '0' + magnitude / 10;
  g_g_load_script[kSmcGReadoutDigitChar] = (0x80 | '0') + magnitude % 10;
  (void)TextVmRunScriptInSmallFont(g_g_load_script);
  // The map square, as the missions name it: 5C is row 5, column C. The XOR
  // has the signed coordinates count up from the south-west corner of the map.
  if ((g_flight.player_state_flags & kPlayerStateOutOfWarZone) != 0) {
    return;
  }
  sector_code =
      EncodeSectorCode(((((uint16_t)g_player.position.z.i >> 8) << 8) |
                        HiU8((uint16_t)g_player.position.x.i)) ^
                       0x8080u);
  g_sector_script[kSmcSectorCodeChars] = sector_code;
  g_sector_script[kSmcSectorCodeChars + 1] = (sector_code >> 8) | 0x80;
  (void)TextVmRunScriptInSmallFont(g_sector_script);
}

// The radar warning receiver on the panel. It shows enemy fighters in white
// and their missiles in red, up to about four miles away. SAMs are only on the
// all-round radar. Outside the war zone there are no contacts, so the empty
// scope is drawn just once on each page.
static inline void DrawRwrScope(void) {
  DrawPageState *page = g_draw_page;

  if ((g_flight.player_state_flags & kPlayerStateOutOfWarZone) != 0) {
    if ((page->page_mask & g_display.rwr_empty_page_mask) != 0) {
      return;
    }
    g_display.rwr_empty_page_mask =
        g_display.rwr_empty_page_mask | page->page_mask;
  } else {
    g_display.rwr_empty_page_mask = 0;
  }
  BlitPanelArt(kRwrScopeArtOffset, kRwrScopeY, kRwrScopeX, kRwrScopeGroups,
               kRwrScopeRows);
  if ((g_flight.player_state_flags & kPlayerStateOutOfWarZone) == 0) {
    WalkRadarTree(g_scene.groups[kSceneGroupAiFighter].spatial_root, kRwrRange,
                  PlotRwrContact, 15);
    WalkRadarTree(g_scene.ai_missile_pool.active.spatial_root, kRwrRange,
                  PlotRwrContact, 10);
  }
}

// The state of one control's lamp: 0 off, 1 in use, 2 in use above its safe
// speed, 3 wrecked.
static inline uint8_t ControlReadoutCode(uint16_t flags) {
  if ((flags & 0x01) != 0) {
    return 3;
  }
  if ((flags & 0x02) == 0) {
    return 0;
  }
  return (flags & 0x04) != 0 ? 2 : 1;
}

// The states of the four control lamps, two bits each: GEAR in the lowest, then
// FLAP, BRKS and AUTO. It reads their flags as an array, so in FlightModelState
// (s_player.h) the four must stay next to each other, from autopilot_flags to
// landing_gear_flags.
static inline uint16_t PackControlReadouts(void) {
  const uint8_t *flags = &g_flight.autopilot_flags;
  uint16_t packed = 0;
  uint16_t i;

  for (i = 0; i < 4; ++i) {
    packed = (uint8_t)((packed << 2) | ControlReadoutCode(flags[i]));
  }
  return packed;
}

// asm: ApplyReadoutBlinkMask b122..b134
// Makes the lamps in state 2, warning, flash: for 16 ticks in every 32 they
// read as 0, off. A lamp whose low bit is set in `mask` never flashes.
//
// All eight fields are done at once. Where a field has its low bit clear both
// in the state and in the mask, its high bit is cleared, and that can only
// change a 2.
static uint16_t ApplyReadoutBlinkMask(uint16_t mask, uint16_t state) {
  uint16_t clear;

  if ((g_cockpit.game_tick_snapshot & 0x10) == 0) {
    return state;
  }
  clear = (~(mask | state)) << 1;
  clear &= state;
  return state ^ clear;
}

// What DrawPackedReadoutPanels leaves over when it has drawn its lamps: the
// bits above the last of them, and which of those have changed, both shifted
// down to bit 0. After the FUE to COM row these are the ARM and RUN lamps, so
// those must be drawn before it is called again.
static uint16_t g_readout_residual_state;
static uint16_t g_readout_residual_changed;

// asm: DrawPackedReadoutPanels b048..b0a9
// asm: DrawReadoutPanelComposite b0a9..b122 -> BlitStencil
// Draws one group of small lamps, `state` with two bits for each. Only those
// that differ from `cached`, what this page shows, are drawn.
static void DrawPackedReadoutPanels(const PackedReadoutDescriptor *d,
                                    uint8_t field_count, uint16_t state,
                                    uint16_t *cached) {
  uint16_t changed;
  uint16_t art_cursor = d->art_cursor_base;
  uint16_t screen_pos = d->screen_pos;
  uint16_t index;

  state = ApplyReadoutBlinkMask(d->state_mask, state);
  changed = *cached ^ state;
  *cached = state;
  for (index = 0; index < field_count; ++index) {
    if ((changed & 3) != 0) {
      uint16_t code = (uint8_t)(state & 3);
      uint16_t background = code == 0 ? d->background_off : d->background_on;
      uint8_t base_color = code == 0 ? 0 : 2;
      uint16_t y = screen_pos >> 8;
      uint16_t x = (screen_pos & 0x00ff) << 1;

      BlitLampArt(background, y, x, d->width_groups, kReadoutBackgroundRows);
      BlitCockpitStencil(art_cursor, (y + kReadoutGlyphYStep), x,
                         d->width_groups, kReadoutGlyphRows, base_color,
                         d->glyphs[code]);
    }
    art_cursor += d->art_cursor_step;
    screen_pos += d->screen_pos_step;
    changed >>= 2;
    state >>= 2;
  }
  g_readout_residual_state = state;
  g_readout_residual_changed = changed;
}

// asm: DrawPanelLampsAndReadouts af6e..b048
// All the lamps on the panel: the eight warning lamps, the GEAR to AUTO
// column, the FUE to COM row, and ARM and RUN. Only those that differ from
// what this page shows are drawn.
static inline void DrawPanelLampsAndReadouts(void) {
  DrawPageState *page = g_draw_page;
  uint8_t lamp_mask = g_panel_lamp_work;
  uint8_t changed;
  uint16_t index;
  uint16_t state;

  // RUN: the starter's light.
  g_system_readout_state &= (uint16_t)~kSysReadoutStarterRun;
  if ((int16_t)g_flight.engine_thrust < kStarterRunThreshold) {
    g_system_readout_state |= kSysReadoutStarterRun;
  }
  // An enemy's lock lights THREAT too, whatever the scopes show. A missile
  // launch was meant to as well, but it never does: CombatUpdateThreatLamps
  // has already cleared the alert by now, and in head to head, where the alert
  // stays up, it is not looked at.
  lamp_mask |= g_scene.enemy_has_lock;
  if (!IS_HEAD_TO_HEAD(g_current_mission_id)) {
    lamp_mask |= g_combat.missile_launch_alert;
  }
  // The two FIRE lamps flash, 16 ticks on and 16 off.
  if ((g_cockpit.game_tick_snapshot & 0x10) == 0) {
    lamp_mask &= (uint8_t)~kPanelLampFire;
  }
  // Lit, the first four are green and the others red. Unlit, all are grey.
  changed = lamp_mask ^ page->panel_lamp_state;
  page->panel_lamp_state = lamp_mask;
  for (index = 0; index < 8; ++index) {
    const PanelLampRecord *d = &kPanelLamps[index];
    uint16_t lit = (uint8_t)(lamp_mask & 1);
    uint8_t did = changed & 1;
    uint8_t color1;
    uint8_t color2;

    lamp_mask >>= 1;
    changed >>= 1;
    if (did == 0) {
      continue;
    }
    if (lit != 0) {
      color1 = 2;
      color2 = index < 4 ? 5 : 10;
    } else {
      color1 = 0;
      color2 = 1;
    }
    BlitCockpitStencil(d->bitmap_offset, d->screen_y,
                       (uint16_t)d->half_screen_x << 1, d->width_groups,
                       d->rows, color1, color2);
  }
  // The control lamps. (The original works them out earlier, in its flight
  // loop, from the same flags.)
  state = PackControlReadouts();
  DrawPackedReadoutPanels(&kControlReadouts, kControlReadoutCount, state,
                          &page->control_readout_state);
  // The system lamps. They must come second: ARM and RUN are what this call
  // leaves over.
  DrawPackedReadoutPanels(&kSystemStatusReadouts, kSystemReadoutCount,
                          g_system_readout_state, &page->system_readout_state);
  // The six lamps took bits 0..11, so ARM, bit 12, is now bit 0, and RUN, bit
  // 14, is bit 2.
  if ((g_readout_residual_changed & 1) != 0) {
    BlitPanelArt((g_readout_residual_state & 1) != 0 ? kPanelMasterArmLampLit
                                                     : kPanelMasterArmLampUnlit,
                 kPanelMasterArmLampY, kPanelMasterArmLampX,
                 kPanelMasterArmLampGroups, kPanelCueRows);
  }
  if ((g_readout_residual_changed & 4) != 0) {
    BlitLampArt((g_readout_residual_state & 4) != 0 ? kPanelStarterRunLampLit
                                                    : kPanelStarterRunLampUnlit,
                kPanelStarterRunLampY, kPanelStarterRunLampX,
                kPanelStarterRunLampGroups, kPanelCueRows);
  }
}

// The limits of the ALT and FUE lamps. The lamp's state is how many of its
// three limits the value is below: amber below the highest, flashing red below
// the next, and steady red below the lowest.
//
// The altitude is in world units above sea level, 20 more than the HUD counts,
// so the HUD reads 500, 200 and 48 feet there. Fuel is in the units of the
// flight report, where an aircraft without fuel pods starts with 8360. The
// order of the limits does not matter.
static const uint16_t kAltitudeBands[3] = {145, 70, 32};
static const uint16_t kFuelBands[3] = {1, 500, 2000};

// Appends to `packed` a two-bit field: how many of the three limits `value` is
// below.
static uint16_t AppendBandCount(uint16_t packed, uint16_t value,
                                const uint16_t *limits) {
  uint16_t index;

  packed <<= 2;
  for (index = 0; index < 3; ++index) {
    packed += (value < limits[index]);
  }
  return packed;
}

// asm: LoadMissionAndFly f16b..f1d2
// The lamps are appended from COM down to FUE, which ends up lowest. Bits
// 12..15, with ARM and RUN, are kept.
void CockpitPackSystemStatusReadouts(void) {
  uint16_t cue_nibble = g_system_readout_state & 0xf000;
  uint16_t packed = 0;
  uint16_t low = (uint8_t)g_flight.damaged_systems_flags;
  uint8_t high = g_flight.damaged_systems_flags >> 8;
  uint16_t engine_damaged;
  uint16_t index;
  uint16_t bit;

  // Comms, weapons, radar. A temporary fault makes the lamp amber (1), and
  // lasting damage steady red (3), because it sets the low bit as well. So
  // these three never flash.
  for (index = 0; index < 3; ++index) {
    bit = (uint8_t)(low & 1);
    low = (uint8_t)(low >> 1);
    if (bit != 0) {
      high |= 1;
    }
    packed = (packed << 1) | bit;
    packed = (packed << 1) | (uint8_t)(high & 1);
    high >>= 1;
  }
  // The altitude, which can take all four states.
  packed = AppendBandCount(packed, (0u - (uint16_t)g_player.position.y.i),
                           kAltitudeBands);
  // The engine: amber while it gives no thrust, and steady red when damaged.
  // It never flashes either.
  engine_damaged = (uint8_t)(low & 1);
  packed = (packed << 1) | engine_damaged;
  packed = (packed << 1) | (g_flight.engine_thrust < 1 ? 1u : engine_damaged);
  // The fuel.
  packed = AppendBandCount(packed, g_flight.fuel, kFuelBands);
  g_system_readout_state = packed | cue_nibble;
}

uint16_t CockpitSystemStatusReadouts(void) {
  return g_system_readout_state;
}

// asm: DrawHudFrameAndReadouts a995..a9bc -> DrawHudReadouts
// The complete HUD: its frame, and everything inside it, `row_offset` rows
// lower than usual. That is 0 over the panel, and kNoPanelHudRowOffset in the
// view without it. For any other offset the frame would need a program of its
// own.
static void DrawHudFrameAndReadouts(uint8_t row_offset) {
  g_hud_row_offset = row_offset;
  BeginScreen();
  ExecPlot(row_offset == 0 ? kPlotVmProgramHudFrame
                           : kPlotVmProgramHudFrameNoPanel);
  DrawCockpitFrameSprites();
  // What is inside the frame is lowered by moving the start of the page. A
  // segment counts in paragraphs of 16 bytes, so 84 rows of 40 bytes are 0xd2
  // of them. The page stays moved until the next BeginScreen.
  g_planar.segment =
      (g_planar.segment + (((uint16_t)row_offset * DISPLAY_ROW_BYTES) >> 4));
  DrawHudReadouts();
}

// The labels along the top of an external view. The numbers go beside them, at
// the positions in DrawExternalViewText.
static const uint8_t kExternalViewLabelsScript[] =
    "\x01\x04" "SPEED" TEXT_VM_COLUMN("\x2c") "ALTITUDE"
    TEXT_VM_COLUMN("\x54") "HEADIN\xc7";

// The name of each external view, in the order of the view modes from
// kViewModeFullScreen on. The first byte of each is half its column.
static const uint8_t *const kExternalViewCaptions[6] = {
    (const uint8_t *)"\x78" "FULL SCREEN VIE\xd7",
    (const uint8_t *)"\x80" "BEHIND PLAN\xc5",
    (const uint8_t *)"\x7e" "LOOKING NORT\xc8",
    (const uint8_t *)"\x7e" "LOOKING SOUT\xc8",
    (const uint8_t *)"\x7c" "SATELLITE VIE\xd7",
    (const uint8_t *)"\x7c" "BEHIND MISSIL\xc5"};

// asm: DrawSatelliteHud ad98..adb0
// asm: DrawBehindMissileHud adb0..adc2
// asm: DrawLookingNorthHud adc2..add3
// asm: DrawFullScreenViewText add3..ade7
// asm: DrawBehindPlaneHud ade7..adf7
// asm: DrawLookingSouthHud adf7..ae08
// asm: DiscardCaptionAndReturn ae08..ae09 -> SkipViewHud
// asm: SkipViewHud ae09..ae0a
// asm: DrawViewNameAndReadouts ae0a..ae4c
// An external view's line of text: speed, altitude, heading and the name of
// the view, in black. Pressing the key of the view that is already selected
// hides it. The satellite view's reticles stay.
static inline void DrawExternalViewText(uint8_t view_mode) {
  const uint8_t *caption =
      kExternalViewCaptions[(uint8_t)(view_mode - kViewModeFullScreen)];

  BeginScreen();
  if (view_mode == kViewModeSatellite) {
    PlanarExecPlotVmProgram(kPlotVmProgramSatelliteReticles);
  }
  if (g_view.hide_external_view_text == 0) {
    (void)TextVmRunScriptInSmallFont(kExternalViewLabelsScript);
    g_text.cursor_x = (uint16_t)caption[0] * 2;
    (void)TextVmRunChunk(caption + 1);
    DrawAltSpeedHeading(1, 124, 32, 1, 200);
  }
}

// The ejected view's text. The altitude goes after its label.
static const uint8_t kEjectedViewScript[] =
    "\x01\x04" "ALTITUDE" TEXT_VM_COLUMN("\x88") "EJECTIN\xc7";

// asm: DrawEjectedViewOverlay a8f9..a93b -> ExecPlotVmProgramAtSi
// The view after ejecting: the parachute above, the pilot hanging from it, the
// caption EJECTING, and the altitude counting down. The altitude is the
// camera's, because that is what comes down with the parachute.
static void DrawEjectedViewOverlay(void) {
  static const CockpitFrameSprite kEjectedSprites[2] = {
      // The canopy, then the pilot.
      {120, 9, 43, 10, 0x37f0},
      {144, 97, 29, 3, 0x3ea8}};
  uint16_t altitude;

  g_hud_row_offset = 0;
  BeginScreen();
  (void)TextVmRunScriptInSmallFont(kEjectedViewScript);
  altitude = (uint16_t)kAltitudeZeroRef - (uint16_t)g_view.camera.position.y.i;
  g_text.cursor_x = 44;
  TextVmDrawFiveDigits((altitude << 2));
  DrawSpriteList(kEjectedSprites, 2);
  ExecPlot(kPlotVmProgramParachuteShrouds);
}

// asm: PostPanelMessageAndForceRepaint b1b8..b1c9
// 0xff is no message's number, so every page draws its message line again.
void PostPanelMessageAndForceRepaint(uint8_t slot, uint16_t lifetime) {
  uint8_t page;

  PostPanelMessage(slot, lifetime);
  for (page = 0; page < DISPLAY_PAGE_COUNT; ++page) {
    g_display.DrawPageStateTable[page].message_offset = 0xff;
  }
}

// asm: ShowPanelMessage b17a..b1b2
// Choosing the message is UpdatePanelMessages, in s_panelmsg.c. In the
// original the two are one routine.
void CockpitDrawPanelMessage(uint8_t winner) {
  uint8_t offset;

  // The message line does not go off with the HUD or with damaged instruments.
  if (g_view.mode != kViewModeCockpit) {
    return;
  }
  Bind();
  offset = winner << 1;
  if (g_draw_page->message_offset == offset) {
    return;
  }
  g_draw_page->message_offset = offset;
  BeginScreen();
  // The message line is 80 pixels, or 20 letters, at (120,135), and is green
  // unless the message says otherwise.
  ClearRect(135, 120, 10, 5);
  DisplayHwSetFillColor(5);
  g_text.cursor_x = 120;
  g_text.cursor_y = 135;
  g_text.glyph = TextVmBlitGlyph;
  (void)TextVmRunChunk(PanelMessagePool + PanelMsgPtr_Base[winner]);
}

// asm: DrawCockpitHudWithPanel a9bc..aa45 -> DrawGaugeBar
// The MFDs and the RWR scope must come before the lamps, because a contact on
// any of them lights THREAT. ARM is worked out by the HUD, so that comes first
// of all.
void CockpitRender(void) {
  Bind();
  DrawHudFrameAndReadouts(0);
  BeginScreen();
  g_panel_lamp_work = g_flight.panel_lamp_flags & (uint8_t)~kPanelLampThreat;
  DrawMfdPanels();
  DrawRwrScope();
  DrawPanelLampsAndReadouts();
  // Full thrust is 500, and a full fuel gauge 8000.
  DrawGauge(g_flight.engine_thrust, 50, &g_draw_page->throttle_bar_level,
            kGaugeConfigTable + 2, 120);
  DrawGauge(g_flight.fuel, 800, &g_draw_page->fuel_bar_level, kGaugeConfigTable,
            126);
}

// asm: DrawCockpitHudNoPanel a979..a995
// asm: SkipViewHud ae09..ae0a
void CockpitRenderView(uint8_t view_mode) {
  Bind();
  // Black, for the HUD's frame and the external views' text.
  DisplayHwSetFillColor(0);
  if (view_mode == kViewModeCockpit) {
    CockpitRender();
    return;
  }
  if (view_mode == kViewModeCockpitRear) {
    DrawRearViewSprites(0);
    return;
  }
  if (view_mode == kViewModeCockpitLeft || view_mode == kViewModeCockpitRight) {
    return;
  }
  if (view_mode >= kViewModeFullScreen && view_mode <= kViewModeBehindMissile) {
    DrawExternalViewText(view_mode);
    return;
  }
  if (view_mode == kViewModeCockpitNoPanel) {
    DrawHudFrameAndReadouts(kNoPanelHudRowOffset);
    return;
  }
  if (view_mode == kViewModeCockpitRearNoPanel) {
    DrawRearViewSprites(88);
    return;
  }
  if (view_mode == kViewModeEjected) {
    DrawEjectedViewOverlay();
  }
}
