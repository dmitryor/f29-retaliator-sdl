// s_panelmsg.c: The panel's message line (s_panelmsg.h): the slots' texts and
// expiry times, posting, and the per-frame choice of the message to show.

#include "s_panelmsg.h"

#include "m_math.h"
#include "m_sfx.h"
#include "m_script.h"
#include "r_view.h"
#include "s_condition.h"
#include "s_player.h"
#include "s_sortie.h"

uint16_t g_panel_message_expiry[kPanelMessageSlotCount];

// The texts, one after the other. (PanelMessagePool, b1f0.)
//
// The bytes 0x0a..0x1f move the pen right by the byte less 9 pixels, which
// puts the shorter texts in the middle of the line. Some letters
// are blanks, filled in before they are shown: WR and WJ after SCORE, L and W
// after LIVES, and HI and the zeros, which become the target's map square and
// its name.
//
// The length of every text counts: PanelMsgPtr_Base and the offsets in
// s_panelmsg.h go by it.
uint8_t PanelMessagePool[] =
    "\x13\x13" "LAST LIFE\xa1"
    "GET BACK IN THE SKY\xa1"
    "=SCRAMBLE==SCRAMBLE\xbd"
    TEXT_VM_ABORT
    TEXT_VM_COLOR("\x0a") "=EJECT=EJECT=EJECT\xbd"
    TEXT_VM_COLOR("\x0a") "I.R. GUIDED \xec"
    TEXT_VM_COLOR("\x0a") "RAD. GUIDED \xec"
    "\x0d" "SPLASH ONE LIZAR\xc4"
    "\x15" TEXT_VM_ENEMY "CLOSIN\xc7"
    "WELL DONE COMMANDE\xd2"
    "SELF DIAGNOSTICS O\xcb"
    "HI: \x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
    "SCORE: YOU=WR HIM=WJ" TEXT_VM_ABORT
    "LIVES: YOU=L  HIM=W" TEXT_VM_ABORT
    "\x15" TEXT_VM_ENEMY "IN SIGH\xd4"
    "\x15" "RETURN TO BAS\xc5"
    TEXT_VM_COLOR("\x0a") "MAJOR STRUCTURE DM\xc7"
    "\x11" "OUT OF WAR ZON\xc5";

const uint16_t PanelMsgPtr_Base[kPanelMessageSlotCount] = {
    0x0000,  // LAST LIFE!
    0x000c,  // GET BACK IN THE SKY!
    0x0020,  // SCRAMBLE
    0x0034,  // the blank one
    0x0035,  // EJECT
    0x004a,  // I.R. GUIDED MISSILE
    0x0059,  // RAD. GUIDED MISSILE
    0x0068,  // SPLASH ONE LIZARD
    0x00bb,  // SCORE, just changed
    0x00d0,  // LIVES, just changed
    0x007a,  // ENEMY CLOSING
    0x0083,  // WELL DONE COMMANDER
    0x0096,  // SELF DIAGNOSTICS OK
    0x00a9,  // the head-to-head target: map square and name
    0x00bb,  // SCORE
    0x00d0,  // LIVES
    0x00e4,  // ENEMY IN SIGHT
    0x00ee,  // RETURN TO BASE
    0x00fd,  // MAJOR STRUCTURE DMG
    0x0112   // OUT OF WAR ZONE
};

// asm: PostPanelMessage b1d7..b1e2
void PostPanelMessage(uint8_t slot, uint16_t lifetime) {
  g_panel_message_expiry[slot] = lifetime + g_game_tick;
}

// asm: PostPanelMessageWithChime b1c9..b1d7 -> PostPanelMessage
void PostPanelMessageWithChime(uint8_t slot, uint16_t lifetime) {
  if (g_view.mode != kViewModeEjected) {
    PlayEventCueGated(kSfxCueChime);
  }
  PostPanelMessage(slot, lifetime);
}

// asm: PlayKeyClick 9e0c..9e11
void PlayKeyClick(void) {
  PlayEventCueGated(kSfxCueKeyClick);
}

// asm: PlaySelectCue 9df4..9df9
void PlaySelectCue(void) {
  PlayEventCueGated(kSfxCueSelect);
}

// asm: ClearPanelMessages b1e2..b367
// A slot that runs out at the current tick is no longer live.
void ClearPanelMessages(void) {
  uint16_t slot;

  for (slot = 0; slot < kPanelMessageSlotCount; ++slot) {
    g_panel_message_expiry[slot] = g_game_tick;
  }
}

// asm: ShowPanelMessage b134..b17a
// asm: ShowPanelMessage b1b2..b1b8
// deliberate D022 b17a: return the selected slot instead of falling into
//   drawing; a_fly.c passes it to cockpit.c:CockpitDrawPanelMessage
//   (b17a..b1b2) at fly.inc f255. Expiry, blink scheduling and RNG run
//   before that part's view and page-cache gates.
uint8_t UpdatePanelMessages(void) {
  uint16_t game_tick = g_game_tick;
  uint8_t winner = kPanelMessageBlank;
  uint8_t slot = kPanelMessageSlotCount;

  // From the last slot to the first, so that the most important live one is
  // what remains. The time of a finished message is kept up to date: left
  // alone, it would look like the future once the 16-bit clock came round, and
  // the message would return.
  while (slot-- != 0) {
    if (SubI16(game_tick, g_panel_message_expiry[slot]) < 0) {
      winner = slot;
    } else {
      g_panel_message_expiry[slot] = game_tick;
    }
  }
  // Trouble with communications. Lasting damage makes the blank slot live for
  // 16384 ticks (164 seconds), and this does it again when they are over. A
  // temporary fault makes it live for 39 to 102 ticks, whenever the clock
  // passes a multiple of 128.
  if (winner > kPanelMessageBlank) {
    if ((g_flight.damaged_systems_flags & kDamagedSysComms) != 0) {
      g_panel_message_expiry[kPanelMessageBlank] = game_tick + 16384;
      winner = kPanelMessageBlank;
    } else if ((HiU8(g_flight.damaged_systems_flags) & 1) != 0 &&
               (g_game_tick_periods_elapsed & 0x0080) != 0) {
      g_panel_message_expiry[kPanelMessageBlank] =
          ((Random() & 0x003f) + 39 + game_tick);
      winner = kPanelMessageBlank;
    }
  }
  return winner;
}
