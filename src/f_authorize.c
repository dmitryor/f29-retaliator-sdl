// f_authorize.c: The Pilot Authorisation page. After the title pages, the game
// asks which sector of the map one of the missions in the manual is about.

#include "m_math.h"
#include "m_script.h"
#include "f_local.h"
#include "f_pilot.h"
#include "i_input.h"
#include "v_text.h"
#include "v_video.h"

// The missions asked about, a byte each: the theatre in bits 6..7, the war
// update less 1 in bits 3..5, and the mission less 1 in bits 0..2.
// (PilotAuthorizationQuestionTable, 2fd4.)
static const uint8_t PilotAuthorizationQuestionTable[] = {
    0x00, 0x03, 0x04, 0x07, 0x02, 0x42, 0x43, 0x49, 0x4b, 0x50,
    0x53, 0x58, 0x80, 0x82, 0x83, 0x85, 0x88, 0x8b, 0x8c, 0x90,
    0x92, 0x99, 0x9a, 0xa1, 0xa3, 0xa8, 0xaa, 0xc2, 0xc3, 0xc4,
    0xc5, 0xc6, 0xc7, 0xc8, 0xca, 0xc9, 0xd1, 0xd3, 0xd5, 0xd8,
    0xda, 0xdb, 0xdd, 0xe1, 0xe3, 0xe4, 0xe8, 0xeb, 0xec, 0xed,
};

static const uint8_t kAuthorisationScript[] =
    "\x28\x2f" TEXT_VM_COLORS("\x05", "\x0d") TEXT_VM_LINE_HEIGHT("\x08")
    "PILOT AUTHORISATION" TEXT_VM_AT("\x50", "\x08")
    TEXT_VM_END_COLORS("\x06", "\x0e");

// The page adds the numbers of the mission and of the war update to the '1' in
// this text and the one below. That works only once, which is enough.
static uint8_t g_authorisation_question[] =
    TEXT_VM_NEWLINE TEXT_VM_MISSION " 1" TEXT_VM_NEWLINE TEXT_VM_NEWLINE
    "WHICH SECTOR DOES THIS " TEXT_VM_MISSION " CONCERN?" TEXT_VM_NEWLINE
    TEXT_VM_NEWLINE "SECTOR:" TEXT_VM_AT("\xa8", "\x0c") TEXT_VM_THE
    "NUMBER-LETTER COMBINATION CAN BE" TEXT_VM_AT("\xb0", "\x07")
    "FOUND IN YOUR MANUAL'S " TEXT_VM_MISSION " DESCRIPTIONS"
    TEXT_VM_END_AT("\x48", "\x08");

static const uint8_t AuthTitleTestRange[] =
    "TEST RANG\xc5";

static uint8_t g_auth_title_war_update[] =
    "WAR UPDATE \xb1";

// Where those digits are. A change to the texts may move them.
enum {
  kAuthMissionDigit = 3,
  kAuthWarUpdateDigit = 11
};

// asm: RunPilotAuthorizationPrompt 2e62..3038
// deliberate src/f_authorize.c 2fa7..2fbd: any answer is accepted, as in the
//   version on Steam.
void RunPilotAuthorizationPrompt(void) {
  uint16_t question;
  uint8_t theatre;
  uint8_t length = 0;

  ClearDrawPage();
  DrawPageBorder();
  // One of the 50 at random.
  question = PilotAuthorizationQuestionTable[HiU8((Random() & 0xff) * 50u)];
  g_authorisation_question[kAuthMissionDigit] =
      g_authorisation_question[kAuthMissionDigit] + (question & 7);
  g_auth_title_war_update[kAuthWarUpdateDigit] =
      g_auth_title_war_update[kAuthWarUpdateDigit] + ((question >> 3) & 7);
  theatre = question >> 6;
  (void)TextVmRunScriptInProportionalFont(kAuthorisationScript);
  (void)TextVmRunChunk(theatre == 0 ? AuthTitleTestRange
                                    : g_auth_title_war_update);
  (void)TextVmRunChunk(g_authorisation_question);
  DrawTheatreName(theatre, 2);
  SetCampaignPaletteAndFlip();
  SwapDrawPageWithSavedPage();  // draw the answer straight onto the screen
  // The answer is typed into the enrol page's name field, which nobody needs
  // yet.
  g_pilot_selection.input[0] = kCursorTerminator;
  for (;;) {
    uint8_t key;
    uint8_t kind;

    g_text.cursor_x = 72;
    g_text.cursor_y = 120;
    (void)TextVmRunStyledChunk(0x0e06, g_pilot_selection.input);
    // Wait for a character, up to two of them, or for Backspace or Enter once
    // there is something typed.
    for (;;) {
      kind = ClassifyKeyInput(&key);
      if (kind == kTextKeyCharacter && length < 2) {
        break;
      }
      if (kind == kTextKeyControl && length != 0 &&
          (key == kKeyBackspace || key == kKeyEnter)) {
        break;
      }
    }
    TextVmEraseCharAndStepBack('`');
    if (kind == kTextKeyCharacter) {
      g_pilot_selection.input[length++] = key;
      g_pilot_selection.input[length] = kCursorTerminator;
    } else if (key == kKeyBackspace) {
      TextVmEraseCharAndStepBack(g_pilot_selection.input[--length]);
      g_pilot_selection.input[length] = kCursorTerminator;
    } else {
      SwapDrawPageWithSavedPage();
      return;
    }
  }
}
