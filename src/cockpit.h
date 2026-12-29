// cockpit.h: The cockpit: everything drawn over the 3-D view for the
// pilot. That is the head-up display (HUD) with its pitch ladder, readouts
// and weapon sight, the instrument panel's gauges and lamps, the three
// multi-function displays (MFDs) at its foot, and the text over the external
// views.
//
// Most of the panel is not redrawn every frame. The game draws on three
// pages in turn (v_video.h), and each page remembers what was last drawn on
// it, so a gauge or a lamp is drawn on a page only when it differs from what
// that page shows. Much of this module is that bookkeeping. "Page" always
// means one of those three. What an MFD shows is its display.
#ifndef RETAL_COCKPIT_H
#define RETAL_COCKPIT_H

#include <stdint.h>

// One MFD. (MfdPanel, structs.inc; the three records are at b3d8.)
typedef struct MfdPanel {
  // Which display it shows: 0 for a failed MFD, which is all static, or 1..3
  // (below). kMfdModeEjectPrompt is added while it shows that prompt.
  uint8_t mode;
  // The pages on which its background is up to date, a bit for each. Setting
  // it to 0 has the MFD drawn afresh on every page.
  uint8_t page_mask;
  uint16_t x;            // its left edge on the screen, a multiple of 8
  uint16_t static_seed;  // which part of the noise its static is taken from
} MfdPanel;

enum {
  kMfdModeEjectPrompt = 0x80
};

// The MFDs, with what each shows in modes 1, 2 and 3.
enum {
  kMfdLeft = 0,    // all-round radar, locked target, long-range radar
  kMfdCenter = 1,  // weapons, flight report, missile camera
  kMfdRight = 2,   // map with a heading line, artificial horizon, plain map
  kMfdCount = 3
};

// What the cockpit needs each frame and cannot read from the simulation's
// own state.
typedef struct CockpitInputs {
  // The low byte of the game tick for this frame. Everything that flashes
  // goes by it: bit 4 is 16 ticks on and 16 off, bit 5 is 32 and 32.
  uint8_t game_tick_snapshot;
  // The colour of the HUD, which the I key switches: 0x0f for white, 0x00
  // for black. (HudColor, e9ef.)
  uint8_t hud_color;
} CockpitInputs;

extern CockpitInputs g_cockpit;

// Two lamps in the word that CockpitSystemStatusReadouts returns. They are
// the cockpit's own, so CockpitPackSystemStatusReadouts leaves them as they
// are.
enum {
  kSysReadoutMasterArm = 0x1000,  // ARM: a target in range, a missile free
  kSysReadoutStarterRun = 0x4000  // RUN: the thrust is below 40 percent
};

// Works out the lamps across the top of the panel (FUE, ENG, ALT, RD, WEP
// and COM) from the aircraft's fuel, thrust, altitude and damage. Call it
// once a frame, before the cockpit is drawn.
void CockpitPackSystemStatusReadouts(void);

// Those six lamps, two bits each from bit 0 up in the order above, with ARM
// and RUN in bits 12 and 14.
uint16_t CockpitSystemStatusReadouts(void);

// Has the centre MFD drawn afresh if it is showing the weapons. Call it
// whenever a weapon has been used up or selected: that display is not
// redrawn by itself.
void RepaintLoadoutMfd(void);

// Has all three MFDs drawn afresh on every page.
void CockpitResetMfdPageMasks(void);

// The three MFDs. CockpitMfd returns one by index, or null for an index
// out of range.
extern MfdPanel g_mfd_panels[kMfdCount];
MfdPanel *CockpitMfd(uint8_t index);

// Switches an MFD to its next display, with a key click. The mode counts
// down, so the order is 1, 3, 2 and 1 again. A failed MFD, or one showing the
// eject prompt, keeps what it shows and makes no sound. `index` is not
// checked.
void CockpitCycleMfd(uint16_t index);

// The all-round radar's range. Reset selects the longest, with which every
// flight starts. Cycle steps to the next shorter one, and from the shortest
// back to the longest, with a key click. It does nothing while the radar has
// a temporary fault. CockpitRadarScopeShift tells the range as a number from
// 6 for the shortest to 9 for the longest.
void CockpitResetRadarRange(void);
void CockpitCycleRadarRange(void);
uint8_t CockpitRadarScopeShift(void);

// Draws the forward cockpit view: HUD, panel and MFDs. The flight loop calls
// CockpitRenderView instead, which chooses by the view.
void CockpitRender(void);

// Draws what belongs over the 3-D scene in view mode `view_mode` (r_view.h),
// so the scene must have been drawn. That is the cockpit in the forward
// cockpit views, the canopy frame in the rear ones, the line of text in the
// external views, with markings in the satellite view, and the parachute after
// ejecting. The views to the sides have nothing.
void CockpitRenderView(uint8_t view_mode);

// Ejecting takes two presses of the eject key within 2.56 seconds. The first
// arms it, and all three MFDs flash the eject prompt.
//
// CockpitArmEject is for each press. It returns 1 if this press armed it, or
// 0 if it was armed already, which makes this press the confirmation.
// CockpitTickEjectArm must be called every frame. It takes the prompt away
// once the time is up.
void CockpitTickEjectArm(void);
uint8_t CockpitArmEject(void);

// Posts a panel message (s_panelmsg.h) and has the message line drawn afresh
// even if it already shows that message. For messages whose text has just
// changed, such as the score.
void PostPanelMessageAndForceRepaint(uint8_t slot, uint16_t lifetime);

// Draws the message that UpdatePanelMessages chose. Only the forward cockpit
// view with its panel has a message line; in any other this does nothing.
void CockpitDrawPanelMessage(uint8_t winner);

// Draws the line that tells the pilot to press Esc once the aircraft has
// come to rest on a runway. Only the forward cockpit views show it, and in
// head to head only once the mission is complete.
void CockpitDrawGroundedBanner(void);

#endif  // RETAL_COCKPIT_H
