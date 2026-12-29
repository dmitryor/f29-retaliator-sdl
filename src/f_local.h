// f_local.h: What the files of the menus share, and nothing else may use:
// what the player has chosen, drawing a page, waiting for a key, and the
// pages themselves.
//
//   f_menu.c       the main menu and its pages, and Mission Control
//   f_pilot.c      what the keys of the enrol page do
//   f_campaign.c   the campaign's pages
//   f_debrief.c    the debrief
//   f_authorize.c  the Pilot Authorisation page
//   f_comms.c      head to head
#ifndef RETAL_F_LOCAL_H
#define RETAL_F_LOCAL_H

#include <stdint.h>

#include "c_campaign.h"
#include "f_menu.h"
#include "v_palette.h"
#include "v_video.h"

enum MenuInputStatus {
  kMenuInputNone = 0,
  kMenuInputEscape,
  kMenuInputOption
};

// What a key means on a page of numbered options. Keys 1..9 and 0 stand for
// options 0..9, and so do F1..F10, with Ctrl or without. An option below
// `option_limit` is stored in `*option`. A key that means nothing here leaves
// `*option` as it is.
enum MenuInputStatus SelectMenuOption(uint8_t key, uint8_t option_limit,
                                      uint8_t *option);

// What the player has chosen since the program started.
typedef struct MenuSession {
  uint8_t selected_plane_type;   // enum PilotAircraft
  uint8_t Smc_CurrentBaseIndex;  // the airbase to take off from
  uint8_t CurrentTheatreIndex;   // 0..3, or kNoTheatre before there is one
  uint8_t WarUpdatePendingFlag;  // a war update is due to be shown
  uint8_t Smc_CurrentMissionId;  // the mission chosen, 0 for none
  // The debrief ended the pilot's career, so the enrol page comes next.
  uint8_t debrief_requires_pilot_selection;
  // A byte for each mission, kMissionStateCompleted if the active pilot has
  // completed it.
  uint8_t mission_state[kCampaignMissionCount];
} MenuSession;

extern MenuSession g_menu_session;

enum {
  kNoTheatre = 0x3f
};

// The cursor behind a text being typed: its character, '`', with bit 7 set,
// which also ends the text.
enum {
  kCursorTerminator = 0x80 | '`'
};

// The blits of v_video.h, with the source given once by MenuBindBlit for all
// that follow. The arguments mean the same as there.
typedef BlitProc *MenuBlitProc;
void MenuBindBlit(const uint8_t *source);
void MenuBlitVia(MenuBlitProc proc, uint16_t offset, uint16_t y, uint16_t x,
                 uint16_t groups, uint16_t rows);
void MenuBlitStencil(uint16_t offset, uint16_t y, uint16_t x, uint16_t groups,
                     uint16_t rows, uint16_t color0, uint16_t color1,
                     uint16_t color2);

// Replaces `count` colours of a palette: colour `slots[n]` becomes
// `entries[n]`. `count` must not be 0.
void PatchPalettePreset(PalettePreset *preset, const uint8_t *slots,
                        const PalettePatchEntry *entries, uint8_t count);

// Drawing a page.

// Shows the page just drawn, in the colours of the current theatre.
void SetCampaignPaletteAndFlip(void);

// Clears the page and draws what every campaign page has: the border, the
// file reference and the active pilot's rank and name.
void DrawPageFrameWithPilotId(void);

// Only the rank, the name and the border. The text starts at the pen, and
// `glyph` follows the name.
void DrawPilotIdAndPageBorder(uint8_t glyph);

// Only the border.
void DrawPageBorder(void);

// DrawPageFrameWithPilotId, and then the page's own text in the proportional
// font.
void DrawPageFrameAndScript(const uint8_t *script);

// Draws the active pilot's rank in full, at the pen.
void DrawFullPilotRank(void);

// Draws a theatre's name, centred on the page if `skip` is 0, or at the pen if
// it is 2. No other value is of use.
void DrawTheatreName(uint8_t theatre, uint8_t skip);
void DrawCurrentTheatreName(uint8_t skip);

// Waiting for the player.

// Waits for a key, however long it takes, and returns it.
uint8_t ReadMenuKey(void);

// Reads a key for a line of text, if one was pressed, into `*key`, and says
// what kind of key it is.
enum {
  kTextKeyCharacter = 0,  // a character to type, which is made a capital
  kTextKeyControl = 1,    // a control key or a function key
  kTextKeyNone = 0xff     // nothing to act on
};
uint8_t ClassifyKeyInput(uint8_t *key);

// WaitKbOrJoystickNonSticky (f_menu.h), except that a key or button that is
// already down counts at once.
uint16_t WaitKbOrJoystickKeyPressed(uint16_t ticks);

// WaitKbOrJoystickNonSticky for at most two minutes.
uint16_t WaitKbOrJoystickPressedOr2min(void);

// The same, after showing the page just drawn.
uint16_t FlipPageAndWaitForInput(void);

// The session.

// Fills `state` with the missions that the log's active pilot has completed.
void LoadCurrentMissionState(uint8_t state[kCampaignMissionCount]);

// Makes the log's active pilot the one being played. Whatever was changed in
// the record and not saved is lost, and no mission is chosen.
void LoadCurrentPilotFromLog(void);

// Makes `theatre` the current one. If that is a change, the theatre's map is
// loaded, a war update is due, no mission is chosen, and the base is the first
// one open to the pilot.
void SyncTheatre(uint8_t theatre);

// SyncTheatre for the theatre the active pilot has chosen.
void SyncPilotTheatre(void);

// Mission Control, from which the player reaches the campaign's other pages
// and starts missions. Returns when the player leaves it for the main menu.
enum MenuStatus MissionControlPage(void);

// Flies the chosen mission, without a debrief. The flight's art is left in the
// memory of the main menu's, so the caller must go on to code that loads it
// again.
enum MenuStatus RunMissionFlight(uint8_t theatre, MissionFlightResult *result);

// The campaign's pages (f_campaign.c).

// The names of each theatre's airbases, and the code names of the missions, as
// text chunks one behind the other (m_script.h).
extern const uint8_t *const TheatreBaseNamesPool[kCampaignTheatreCount];
extern const uint8_t MissionCodenamePool[];

// Draws the names of the pilot's medals, one to a line from (x, y). Only the
// medals in `mask` are drawn, and bit 0 is the Purple Heart.
void DrawAwardNames(uint8_t mask, uint16_t x, uint16_t y);

// Shows the closing page of the current theatre's campaign if the campaign is
// over, and returns 1 when the player has left it. Otherwise returns 0.
uint8_t TryShowTheatreMilestonePage(
    const uint8_t mission_state[kCampaignMissionCount]);

// Goes to Mission Control from the main menu, by way of the war update if one
// is due.
enum MenuStatus MissionControl(void);

// Mission Control's own pages: choose a mission, read the war update, choose
// a base, and read the pilot's log.
void ShowMissionSelectPage(void);
void DisplayWarUpdate(void);
void SelectBase(void);
void ViewPilotsLog(void);

// Shows the debrief of the flight just ended, and does to the pilot what the
// flight deserves (f_debrief.c).
void RunDebrief(MissionFlightResult *result);

// Shows the Pilot Authorisation page at the start (f_authorize.c). Any answer
// is accepted.
void RunPilotAuthorizationPrompt(void);

#endif  // RETAL_F_LOCAL_H
