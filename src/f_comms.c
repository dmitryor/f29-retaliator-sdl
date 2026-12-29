// f_comms.c: The head-to-head page (f_comms.h). The player sets up the serial
// port, sends commands to a modem, chats with the opponent, and starts a match
// or waits for the other to start one.
//
// One computer calls and the other answers. The caller flies the F-22 and the
// other the F-29. The serial port itself is in i_serial.c, and what the two
// computers tell each other during the match is in s_link.c.

#include "f_comms.h"

#include <string.h>

#include "c_campaign.h"
#include "c_pilot.h"
#include "m_math.h"
#include "m_sfx.h"
#include "m_script.h"
#include "f_menu.h"
#include "f_local.h"
#include "v_text.h"
#include "v_video.h"
#include "i_dos.h"
#include "i_input.h"
#include "i_irq.h"
#include "i_serial.h"
#include "s_condition.h"
#include "s_link.h"
#include "s_mission.h"
#include "s_sortie.h"

enum {
  // Which menu the page shows. The value has a second purpose: it is the code
  // of the first key that is not an option of the menu, so F1..F7 work on the
  // main menu and F1..F4 on the baud rates. The ports take F5 as well, and
  // ignore it.
  kCommsPageMain = 0x87,
  kCommsPageComPort = 0x85,
  kCommsPageBaud = 0x84,
  // The line being typed holds up to 30 characters, and the cursor after them.
  kEntryLimit = 29,
  kEntryCapacity = 30,
  // The modem commands are in the pilot log (PILOT_LOG_COMMS_OFFSET). The last
  // one, F7's to hang up, starts where the twelve slots end.
  kCommsSlotStride = 15,
  kCommsHangUpSlot = PILOT_LOG_COMMS_OFFSET + 12 * kCommsSlotStride,
  // What the two computers tell each other outside a match. A message is three
  // bytes: 0xac, the code, and the code plus 1. Both computers must agree on
  // these values.
  kLinkControlLead = 0xac,
  kLinkHangUp = 0x1c,
  kLinkCall = 0x1d,  // first a call, and later that the player is ready
  kLinkAnswer = 0x1e
};

enum {
  kCommsNoPort = 0xff
};

// What the page does next.
enum PageAction {
  kPagePoll = 0,  // keep waiting
  kPageRedraw,
  kPageMainLoop,  // back to the main menu, with nothing typed
  kPageFly,       // start the match
  kPageExit       // leave the page
};

typedef struct CommsPage {
  uint8_t first_pass_latch;  // the page's palette has yet to be selected
  uint8_t menu_page;         // the menu showing: a kCommsPage value
  uint8_t selected_port;     // chosen on the port menu, 0..3
  uint16_t edit_target;      // the command being edited, by log offset, or 0
  uint16_t entered_length;   // of the line that CHANGE STRING? is about
  uint8_t chat_cursor;       // where the next received letter goes in `chat`
  // How much of a message from the other computer has come in. The low byte is
  // the last byte received, and the high byte the code, if that was next.
  uint16_t link_state;
  uint8_t entry[kEntryCapacity + 1];  // the line being typed, and its cursor
  uint8_t entry_length;
  uint8_t status_line[kEntryCapacity];  // the last line sent, or a message
  uint8_t chat[kEntryCapacity];         // the last line from the opponent
  uint8_t player_state_flags;  // from the last match: kPlayerState bits
} CommsPage;

static CommsPage g_comms;

// The four baud rates, in hundreds: 300, 1200, 2400 and 9600. The texts are in
// CommsBaudMenuText.
static const uint8_t kCommsBaudRateTable[4] = {3, 12, 24, 96};
// The I/O addresses of COM1..COM4.
static const uint16_t kCommPortIoBaseTable[4] = {0x03f8, 0x02f8, 0x03e8,
                                                 0x02e8};

// How a match ended, by number: 0 we lost our lives, 1 the opponent did, 2 more
// points, 3 fewer points, 4 a draw.
static const uint8_t CommsResultMsgPool[] =
    "YOU LOST- YOU DIDN'T LAST THE DISTANC\xc5"
    "YOU WON- HE DIDN'T LAST THE DISTANC\xc5" "YOU WON- WELL DONE\xa1"
    "YOU LOST- BAD LUCK\xa1" "IT'S A DRAW\xa1";

// The main menu. The two zero bytes near its end are the row and the glyph of a
// marker beside the command being edited, one of F3..F7. They are filled in
// before the menu is drawn, with a space for the glyph if there is none.
static uint8_t CommsMainMenuText[] =
    "F1:\x15PLAY HEAD TO HEAD" TEXT_VM_NEWLINE
    "F2:\x0fSET COMM PORT AND BAUD RATE" TEXT_VM_NEWLINE "F3:\x0fSEND HANDLE"
    TEXT_VM_NEWLINE "F4:\x0fINITIALISE MODEM" TEXT_VM_NEWLINE "F5:\x0f"
    "CALL YOUR OPPONENT" TEXT_VM_NEWLINE "F6:\x0fWAIT FOR A CALL"
    TEXT_VM_NEWLINE "F7:\x0fTERMINATE CALL AND EXIT" TEXT_VM_AT("\x00", "\x1c")
    "\x00" TEXT_VM_ABORT;

// Where those two bytes are. Any change to the length of the text above moves
// them.
enum {
  kCommsMenuCursorRow = 162,
  kCommsMenuCursorGlyph = 164
};

static const uint8_t CommsPortMenuText[] =
    "F1:\x15" "COM 1" TEXT_VM_NEWLINE "F2:\x0f" "COM 2" TEXT_VM_NEWLINE
    "F3:\x0f" "COM 3" TEXT_VM_NEWLINE "F4:\x0f" "COM \xb4";

static const uint8_t CommsBaudMenuText[] =
    "F1:\x15" "300 BAUD" TEXT_VM_NEWLINE "F2:\x0f" "1200 BAUD" TEXT_VM_NEWLINE
    "F3:\x0f" "2400 BAUD" TEXT_VM_NEWLINE "F4:\x0f" "9600 BAU\xc4";

static const uint8_t CommsChangeStringPrompt[] =
    "CHANGE STRING? (Y/N\xa9";

// Messages about the serial port. Their lengths are repeated where they are
// used, in ShowSelectPortStatus and OpenCommsPort.
static const uint8_t CommPortErrorMsg[] =
    TEXT_VM_COLORS("\x05", "\x0d") "COMM PORT ERROR\xa1";

static const uint8_t CommsPortOkMsg[] = "OK\xa1";

static const uint8_t CommsSelectPortMsg[] =
    "SELECT COMM PORT USING \"F2\xa2";

// The fixed text of the page, in the order it is drawn. TEXT_VM_COMMS_STATUS
// and TEXT_VM_H2H_CHAT stand for the status line and the opponent's chat.
static const uint8_t kHeadToHeadTitleScript[] =
    "\x1a\x39" TEXT_VM_COLORS("\x05", "\x0d") TEXT_VM_LINE_HEIGHT("\x08")
    "HEAD TO HEAD" TEXT_VM_AT("\x78", "\x08") "OPPONENT:"
    TEXT_VM_AT("\x98", "\x08") TEXT_VM_END_COLORS("\x06", "\x0e");

static const uint8_t kHeadToHeadLinesScript[] =
    "\xa2\x08" TEXT_VM_COMMS_STATUS TEXT_VM_AT("\x82", "\x08")
    TEXT_VM_COLORS("\x05", "\x0d") TEXT_VM_H2H_CHAT TEXT_VM_AT("\x32", "\x20")
    TEXT_VM_END_COLORS("\x06", "\x0e");

static const uint8_t kHeadToHeadFooterScript[] =
    "\xae\x08" TEXT_VM_ABORT;

static const uint8_t kHeadToHeadScoresScript[] =
    "\x2a\x50" "YOU" TEXT_VM_AT("\x38", "\x0c") "\x13POINTS SCORED:"
    TEXT_VM_NEWLINE "END GAME BONUS:" TEXT_VM_AT("\x4c", "\x19") "FINAL SCORE:"
    TEXT_VM_AT("\x68", "\x08") "PRESS F10 FOR OPTIONS"
    TEXT_VM_COLORS("\x05", "\x0d") TEXT_VM_AT("\x2a", "\x68") "HI\xcd";

static const uint8_t kHeadToHeadResultScript[] =
    "\x60\x08" TEXT_VM_ABORT;

// The two pages before a match.
static const uint8_t kPressFireScript[] =
    "\x60\x30" TEXT_VM_COLORS("\x06", "\x0e") "\xfa" /* PRESS_FIRE */;

static const uint8_t kWaitingForOpponentScript[] =
    "\x64\x30" TEXT_VM_COLORS("\x05", "\x0d") TEXT_VM_PRESS_FIRE
    TEXT_VM_AT("\x5c", "\x28") "WAITING FOR OPPONENT T\xcf";

// The serial port chosen, 0..3 for COM1..COM4, or kCommsNoPort.
static inline uint8_t CommsPortIndex(void) {
  return g_pilot_log.bytes[PILOT_LOG_COMMS_PORT_OFFSET];
}

// asm: EditCommsStringSlot c5b4..c6c5
// Sets the status line to the first `count` bytes of `text`, 0..30.
// (SetCommsStatusLine, c5ef.)
static void SetCommsStatusLine(const uint8_t *text, uint16_t count) {
  if (count == 0) {
    g_comms.status_line[0] = 5;  // TEXT_VM_ABORT: no text
    return;
  }
  memcpy(g_comms.status_line, text, count);
  g_comms.status_line[count - 1] |= 0x80;
}

// asm: EditCommsStringSlot c5b4..c6c5
// Tells the player to choose a port first. (ShowSelectPortStatus, c5e9.)
static void ShowSelectPortStatus(void) {
  SetCommsStatusLine(CommsSelectPortMsg, 27);
}

// asm: EditCommsStringSlot c5b4..c6c5
// Empties the line being typed. No command is being edited after this.
// (ResetCommsEntryLine, c5d8.)
static void ResetCommsEntryLine(void) {
  g_comms.edit_target = 0;
  g_comms.entry[0] = kCursorTerminator;
  g_comms.entry_length = 0;
  CommsMainMenuText[kCommsMenuCursorGlyph] = ' ';
}

// asm: EditCommsStringSlot c5b4..c6c5
// Opens the serial port and the baud rate chosen in the pilot log, and closes
// the one before. The status line says whether it worked. A port that does not
// work is forgotten, so the player has to choose again. (OpenCommsPort, c601.)
static void OpenCommsPort(void) {
  uint8_t *log = g_pilot_log.bytes;
  uint8_t port_index = log[PILOT_LOG_COMMS_PORT_OFFSET];
  uint16_t port;

  if ((port_index & 0x80) != 0) {
    ShowSelectPortStatus();
    return;
  }
  CloseCommsPort(g_serial_link.port_base);
  // 0x03 is 8 data bits, no parity and 1 stop bit. 0x07 is an interrupt for a
  // byte received, for a byte sent, and for an error.
  port = ProbeAndConfigureUart(
      kCommPortIoBaseTable[port_index],
      kCommsBaudRateTable[log[PILOT_LOG_COMMS_BAUD_OFFSET]], 0x03, 0x07);
  g_serial_link.port_base = port;
  {
    const uint8_t *message = CommsPortOkMsg;
    uint16_t x = 3;

    if (port == kSerialNoPort) {
      log[PILOT_LOG_COMMS_PORT_OFFSET] = port;
      message = CommPortErrorMsg;
      x = 19;
    }
    SetCommsStatusLine(message, x);
  }
  // COM1 and COM3, at 0x3f8 and 0x3e8, use IRQ4, and the other two IRQ3.
  if ((int8_t)(port >> 8) < 2) {
    return;
  }
  SerialInstallLinkIsr((port >> 8) > 2 ? 0x10 : 0x08);
}

// asm: PlayHeadToHead c6c5..cc8c
// Takes one received byte, if there is one. It is part of a message from the
// other computer, or else a character of the opponent's chat. Chat is shown
// when the line ends, by a carriage return or its thirtieth character.
// (ProcessSerialRxByte, cb02.)
static void ProcessSerialRxByte(void) {
  uint8_t value;

  if (!ReadSerialRxByte(&value)) {
    return;
  }
  if (value < 0x1c || value >= 0x20) {
    // Chat, or the 0xac that starts a message. That one is negative as a signed
    // byte, so it is remembered here but not shown.
    uint8_t cursor = g_comms.chat_cursor;

    g_comms.link_state = value;
    if ((int8_t)value >= ' ') {
      if (value >= '`') {  // small letters become capitals
        value -= 'a' - 'A';
      }
      g_comms.chat[cursor] = value | 0x80;
      if (cursor != 0) {
        g_comms.chat[cursor - 1] &= 0x7f;
      }
      ++cursor;
      if (cursor >= kEntryCapacity) {
        cursor = 0;
        SerialLinkSetFlags(kLinkFlagChatLine);
      }
    } else if (value == '\r') {
      cursor = 0;
      SerialLinkSetFlags(kLinkFlagChatLine);
    }
    g_comms.chat_cursor = cursor;
    return;
  }
  // The code of a message, or the byte that confirms it. Without a 0xac before
  // them they mean nothing.
  if ((uint8_t)g_comms.link_state != kLinkControlLead) {
    return;
  }
  if ((g_comms.link_state >> 8) == 0) {
    if (value > kLinkAnswer) {
      g_comms.link_state = value;
    } else {
      g_comms.link_state = (value << 8) | kLinkControlLead;
    }
    return;
  }
  {
    uint8_t code = g_comms.link_state >> 8;
    uint8_t difference = value - code - 1;

    if (difference != 0) {  // not confirmed: forget the message
      g_comms.link_state = difference;
      return;
    }
    // The codes 0x1e, 0x1d and 0x1c set kLinkFlagPeerAnswered, PeerReady and
    // PeerHungUp (i_serial.h).
    SerialLinkSetFlags(0x80 >> (kLinkAnswer - code));
  }
}

// asm: PlayHeadToHead c6c5..cc8c
// Sends a message to the other computer. (SendLinkControlSeq, c7c8.)
static void SendLinkControlSeq(uint8_t code) {
  QueueSerialTxByte(kLinkControlLead);
  QueueSerialTxByte(code);
  QueueSerialTxByte(code + 1);
}

// asm: PlayHeadToHead c6c5..cc8c
// Waits until nothing has been sent for `ticks` game ticks. The player can cut
// the wait short with Esc, and any other key is lost. (WaitSerialIdle, cc54.)
static void WaitSerialIdle(uint16_t ticks) {
  uint16_t deadline;

  if (CommsPortIndex() == kCommsNoPort) {
    return;
  }
restart:
  deadline = IrqServicesGameTickLow() + ticks;
  do {
    ProcessSerialRxByte();
    if (IrqServicesReadKeyboardInput() == kKeyEscape) {
      return;
    }
    if ((g_serial_link.flags & kLinkFlagTxBusy) != 0) {
      goto restart;
    }
  } while (SubI16(IrqServicesGameTickLow(), deadline) < 0);
}

// asm: PlayHeadToHead c6c5..cc8c
// Sends a line and a carriage return to the modem or the opponent. `text` ends
// with the cursor. The character ^ has a meaning:
//
//   ^A..^Z   sends that control code
//   ^<       sends Esc
//   ^>       waits for just over a second in which nothing is sent
//
// A modem takes +++ as a command only with such a pause on either side. F7's
// command to hang up needs that. (SendModemString, cc16.)
static inline void SendModemString(const uint8_t *text) {
  if (CommsPortIndex() == kCommsNoPort) {
    return;
  }
  for (;;) {
    uint8_t value = *text++;

    if (value == kCursorTerminator) {
      QueueSerialTxByte('\r');
      return;
    }
    if (value == '^') {
      uint8_t escaped = *text++;

      if (escaped == '<') {
        value = 0x1b;  // Esc
      } else if (escaped == '>') {
        WaitSerialIdle(101);
        continue;
      } else if (escaped >= 'A' && escaped <= 'Z') {
        value = escaped - 'A' + 1;  // Ctrl and the letter
      } else {
        --text;
      }
    }
    QueueSerialTxByte(value);
  }
}

// Draws a dash and leaves the pen where it was.
static void DrawScoreDash(void) {
  g_text.glyph('-');
  g_text.cursor_x -= 8;
}

// asm: PlayHeadToHead c6c5..cc8c
// Draws one player's points, the bonus of 0 or 1, and the sum, which goes back
// into `*score`. If the match was cut short, the player who did not last gets
// three dashes.
//
// This must be called exactly twice, for the opponent first. Bit 0 of the exit
// event is 1 if we outlasted the opponent, and each call flips it: that gives
// each player the right bonus, and leaves the bit as it was.
static void DrawScoreField(uint16_t column, uint8_t *score) {
  uint8_t bonus;

  g_flight_exit_event ^= 1;
  bonus = g_flight_exit_event & 1;
  g_text.cursor_x = column;
  g_text.cursor_y = 56;
  if (bonus == 0 &&
      (g_comms.player_state_flags & kPlayerStateMissionComplete) == 0) {
    DrawScoreDash();
    g_text.cursor_y += 8;
    DrawScoreDash();
    g_text.cursor_y += 12;
    DrawScoreDash();
    return;
  }
  TextVmDrawByteNoLeadingZeros(*score);
  g_text.cursor_x = column;
  g_text.cursor_y += 8;
  g_text.glyph((uint8_t)('0' + bonus));
  *score = *score + bonus;
  g_text.cursor_x = column;
  g_text.cursor_y += 12;
  TextVmDrawByteNoLeadingZeros(*score);
}

// asm: PlayHeadToHead c6c5..cc8c
// Draws the scores of the match and who won.
static inline void DrawEndGamePage(void) {
  uint16_t peer = g_head_to_head.peer_hit_tally;
  uint16_t sum;
  uint8_t him;
  uint8_t you;
  uint8_t result;

  if (MissionObjectiveMet(kMissionHeadToHead)) {
    g_comms.player_state_flags |= kPlayerStateMissionComplete;
  }
  (void)TextVmRunScriptInProportionalFont(kHeadToHeadScoresScript);
  // Hitting the target scores for the player who did it, and hitting anything
  // else scores for the other. The two totals are the bytes of one word, so if
  // the opponent's went past 255 it would add one to ours.
  sum = ((peer << 8) | (peer >> 8)) + g_head_to_head.own_hit_tally;
  him = sum;
  you = sum >> 8;
  DrawScoreField(212, &him);
  g_text.glyph_colors = 0x0e06;
  DrawScoreField(164, &you);
  (void)TextVmRunScriptInCurrentFont(kHeadToHeadResultScript);
  // If the match was cut short, the player who lasted has won. Otherwise the
  // points decide.
  result = g_flight_exit_event & 1;
  if ((g_comms.player_state_flags & kPlayerStateMissionComplete) != 0) {
    result = you == him ? 4 : you < him ? 3 : 2;
  }
  (void)TextVmRunNthChunk(CommsResultMsgPool, result);
}

// asm: PlayHeadToHead c6c5..cc8c
// Draws the page with its menu, or after a match with the scores in place of
// the menu. The pen is left where the line being typed goes.
// (DrawHeadToHeadScreen, c7d8.)
static inline void DrawHeadToHeadScreen(void) {
  ClearDrawPage();
  (void)TextVmRunScriptInProportionalFont(kHeadToHeadTitleScript);
  DrawPilotIdAndPageBorder(':');
  (void)TextVmRunScriptInProportionalFont(kHeadToHeadLinesScript);
  if ((g_flight_exit_event & kFlightExitPeerEcho) != 0) {
    DrawEndGamePage();
  } else if (g_comms.menu_page > kCommsPageComPort) {
    (void)TextVmRunChunk(CommsMainMenuText);
  } else if (g_comms.menu_page == kCommsPageComPort) {
    (void)TextVmRunChunk(CommsPortMenuText);
  } else {
    (void)TextVmRunChunk(CommsBaudMenuText);
  }
  (void)TextVmRunScriptInCurrentFont(kHeadToHeadFooterScript);
}

// asm: EditCommsStringSlot c5b4..c6c5
// F3..F7: puts a greeting or modem command into the line being typed, where it
// can be changed and sent. `index` is its slot in the pilot log, twice the
// number of the key counted from 0: 4, 6, 8, 10 or 12. Each has room for two
// slots.
static inline void EditCommsStringSlot(uint8_t index) {
  const uint8_t *log = g_pilot_log.bytes;
  uint16_t offset = PILOT_LOG_COMMS_OFFSET + index * kCommsSlotStride;
  uint8_t length = 0;

  // The rows of the menu are 8 apart, and 50 is the first.
  CommsMainMenuText[kCommsMenuCursorRow] = (index << 2) + 50;
  CommsMainMenuText[kCommsMenuCursorGlyph] = '`';
  g_comms.edit_target = offset;
  for (;;) {
    uint8_t value = log[offset + length];

    g_comms.entry[length++] = value & 0x7f;
    if ((value & 0x80) != 0 || length == kEntryCapacity) {
      break;
    }
  }
  g_comms.entry[length] = kCursorTerminator;
  g_comms.entry_length = length;
}

// Tells the other computer that there will be no match, and goes back to the
// menu.
static enum PageAction HeadToHeadEndSession(void) {
  SendLinkControlSeq(kLinkHangUp);
  SerialLinkClearFlags(kLinkFlagPeerReady);
  return kPageRedraw;
}

// asm: PlayHeadToHead c6c5..cc8c
// The wait before a match. The page says PRESS FIRE, and the match starts once
// both players have pressed Space or a button. Esc on either side calls it off.
// (HeadToHeadSessionStart, c718.)
static enum PageAction RunHeadToHeadSession(void) {
  uint8_t waiting = 0;

  g_head_to_head.target_index = 0;
  g_head_to_head.peer_hit = 0;
  // deliberate D014 c720..c72b: no serial mouse goes back on the other COM
  //   port; the serial mice are not ported.
  SerialLinkClearFlags(kLinkFlagPeerHungUp | kLinkFlagPeerReady);
  DrawPageFrameAndScript(kPressFireScript);
  FlipPageAndUpdatePalette();
  for (;;) {
    uint16_t input;

    ProcessSerialRxByte();
    if ((g_serial_link.flags & kLinkFlagPeerHungUp) != 0) {
      break;
    }
    if (waiting && (g_serial_link.flags & kLinkFlagPeerReady) != 0) {
      // Both are ready.
      g_head_to_head.own_hit_tally = 0;
      g_head_to_head.peer_hit_tally = 0;
      ShowNextHeadToHeadTarget();
      UpdateHeadToHeadScoreDigits();
      return kPageFly;
    }
    input = WaitKbOrJoystickKeyPressed(2);  // 20 ms
    if (input == kWaitTimedOut) {
      continue;
    }
    if ((input >> 8) == (kInputFromKeyboard >> 8) && (uint8_t)input != ' ') {
      if ((uint8_t)input == kKeyEscape) {
        break;
      }
      continue;
    }
    // The player is ready. The joystick is used in the match only if one of its
    // buttons was pressed here.
    DisableJoystickIfNoCarry((input >> 8) == 0);
    if (waiting) {
      continue;
    }
    SendLinkControlSeq(kLinkCall);
    if ((g_serial_link.flags & kLinkFlagPeerReady) == 0) {
      DrawPageFrameAndScript(kWaitingForOpponentScript);
      FlipPageAndUpdatePalette();
    }
    waiting = 1;
  }
  return HeadToHeadEndSession();
}

// asm: EditCommsStringSlot c5b4..c6c5
// Answers a call from the other computer, which came in while the menu was
// showing. The player who is called flies the F-29 from
// Monument Valley.
//
// The caller's next byte must come within 50 ms and says which of the 15 lists
// of targets to play. PlayHeadToHead shows its form. If it is damaged there is
// no match. (AnswerHeadToHeadCall, c682.)
static inline enum PageAction AnswerHeadToHeadCall(void) {
  uint16_t deadline;
  uint8_t value;

  if (CommsPortIndex() == kCommsNoPort) {
    ShowSelectPortStatus();
    return kPageRedraw;
  }
  deadline = IrqServicesGameTickLow() + 5;
  for (;;) {
    if (ReadSerialRxByte(&value)) {
      uint8_t set = value & 0x0f;

      if (set != (uint8_t)((value >> 4) ^ 0x09) || set >= 15) {
        break;
      }
      g_head_to_head.target_set = set;
      SendLinkControlSeq(kLinkAnswer);
      g_menu_session.selected_plane_type = kPilotAircraftF29;
      g_menu_session.Smc_CurrentBaseIndex = 2;
      return RunHeadToHeadSession();
    }
    if (SubI16(IrqServicesGameTickLow(), deadline) >= 0) {
      break;
    }
  }
  return HeadToHeadEndSession();
}

// asm: PlayHeadToHead c6c5..cc8c
// F1: calls the other computer, and picks one of the 15 lists of targets for
// the match. The caller flies the F-22 from Groom Lake. The call fails if
// there is no answer in about a third of a second, so the other player must
// have this page open.
static inline enum PageAction PlayHeadToHead(void) {
  uint16_t deadline;
  uint16_t set;

  if (CommsPortIndex() == kCommsNoPort) {
    ShowSelectPortStatus();
    return kPageRedraw;
  }
  SendLinkControlSeq(kLinkCall);
  set = HiU8((uint16_t)(uint8_t)Random() * 15);  // 0..14
  g_head_to_head.target_set = set;
  // The low four bits are the list, and the high four the same with two bits
  // flipped, as a check.
  QueueSerialTxByte(set | ((set ^ 0x09) << 4));
  SerialLinkClearFlags(kLinkFlagPeerAnswered);
  deadline = IrqServicesGameTickLow() + 35;
  do {
    ProcessSerialRxByte();
    if ((g_serial_link.flags & kLinkFlagPeerAnswered) != 0) {
      g_menu_session.selected_plane_type = kPilotAircraftF22;
      g_menu_session.Smc_CurrentBaseIndex = 1;
      return RunHeadToHeadSession();
    }
  } while (SubI16(IrqServicesGameTickLow(), deadline) < 0);
  return HeadToHeadEndSession();
}

// Draws the line being typed from `from` on, straight onto the screen. The
// caller has already sent drawing there with SwapDrawPageWithSavedPage, and
// this sends it back to the hidden page.
static void RedrawEntryLine(const uint8_t *from) {
  (void)TextVmRunStyledChunk(0x0e06, from);
  SwapDrawPageWithSavedPage();
}

// asm: RunHeadToHeadMenu c3d6..c58e
// Enter: sends the line and shows it as the status line. If it is one of the
// commands in the pilot log and was changed, the page then asks CHANGE STRING?
// After F7's command to hang up, the player leaves the page.
//
// Nothing happens while there is no room for the line in the ring of bytes to
// send.
static inline enum PageAction ConfirmEntry(void) {
  uint16_t length = g_comms.entry_length;
  const uint8_t *slot;

  if ((uint16_t)((uint8_t)(g_serial_link.tx_limit - g_serial_link.tx_index) +
                 length) > 0xff) {
    return kPagePoll;
  }
  SetCommsStatusLine(g_comms.entry, length);
  SendModemString(g_comms.entry);
  if (length != 0 && CommsMainMenuText[kCommsMenuCursorGlyph] == '`') {
    if (g_comms.edit_target >= kCommsHangUpSlot) {
      SerialLinkSetFlags(kLinkFlagHangUp);
    }
    g_comms.entered_length = length;
    slot = g_pilot_log.bytes + g_comms.edit_target;
    if (memcmp(g_comms.status_line, slot, length) != 0) {
      SerialLinkSetFlags(kLinkFlagChangeString);
      return kPageRedraw;
    }
  }
  ResetCommsEntryLine();
  return kPageRedraw;
}

// asm: RunHeadToHeadMenu c3d6..c58e
// asm: EnterComPortMenu c58e..c598
// Takes one received byte and one key, and does what the key means at the
// moment.
static enum PageAction HandlePageKey(void) {
  uint8_t key;
  uint16_t kind;

  ProcessSerialRxByte();
  kind = ClassifyKeyInput(&key);
  if (kind == kTextKeyNone) {
    return kPagePoll;
  }
  if ((g_serial_link.flags & kLinkFlagChangeString) != 0) {
    // CHANGE STRING? takes only Y, to keep the changed command, or N.
    if (kind != kTextKeyCharacter || (key != 'N' && key != 'Y')) {
      return kPagePoll;
    }
    if (key == 'Y') {
      memcpy(g_pilot_log.bytes + g_comms.edit_target, g_comms.status_line,
             g_comms.entered_length);
    }
    SerialLinkClearFlags(kLinkFlagChangeString);
    ResetCommsEntryLine();
    return kPageRedraw;
  }
  if (kind == kTextKeyCharacter) {
    if (g_comms.entry_length > kEntryLimit) {
      return kPagePoll;
    }
    SwapDrawPageWithSavedPage();
    g_text.cursor_y = 174;
    TextVmEraseCharAndStepBack('`');
    g_comms.entry[g_comms.entry_length] = key;
    g_comms.entry[g_comms.entry_length + 1] = kCursorTerminator;
    RedrawEntryLine(&g_comms.entry[g_comms.entry_length++]);
    return kPagePoll;
  }
  if ((g_flight_exit_event & kFlightExitPeerEcho) != 0) {
    // The scores stay until F10 brings the menu back.
    if (key == kKeyF10) {
      g_flight_exit_event = 0;
      return kPageRedraw;
    }
  } else if ((int8_t)key < (int8_t)g_comms.menu_page) {
    // An option of the menu showing.
    uint8_t index = key & 0x7f;

    // The port menu. The baud rates follow it.
    if (g_comms.menu_page == kCommsPageComPort) {
      if (index >= 4) {  // F5
        return kPagePoll;
      }
      g_comms.selected_port = index;
      g_comms.menu_page = kCommsPageBaud;
      return kPageRedraw;
    }
    if (g_comms.menu_page < kCommsPageComPort) {
      // The baud rates. Now both choices are known, so open the port.
      g_pilot_log.bytes[PILOT_LOG_COMMS_PORT_OFFSET] = g_comms.selected_port;
      g_pilot_log.bytes[PILOT_LOG_COMMS_BAUD_OFFSET] = index;
      OpenCommsPort();
      g_comms.menu_page = kCommsPageMain;
      return kPageRedraw;
    }
    // The main menu.
    if (index == 0) {
      return PlayHeadToHead();
    }
    if (index == 1) {
      CommsMainMenuText[kCommsMenuCursorGlyph] = ' ';
      g_comms.menu_page = kCommsPageComPort;
      return kPageRedraw;
    }
    EditCommsStringSlot(index * 2);
    g_comms.menu_page = kCommsPageMain;
    return kPageRedraw;
  }
  if (key == kKeyEnter) {
    return ConfirmEntry();
  }
  if (key == kKeyEscape) {
    return kPageMainLoop;
  }
  if (key == kKeyBackspace && g_comms.entry_length != 0) {
    SwapDrawPageWithSavedPage();
    TextVmEraseCharAndStepBack('`');
    TextVmEraseCharAndStepBack(g_comms.entry[--g_comms.entry_length]);
    g_comms.entry[g_comms.entry_length] = kCursorTerminator;
    RedrawEntryLine(&g_comms.entry[g_comms.entry_length]);
  }
  return kPagePoll;
}

// asm: RunHeadToHeadMenu c3d6..c58e
// Runs the page until a match is to be flown or the player leaves. The result
// is kPageFly or kPageExit.
static inline enum PageAction RunHeadToHeadPage(void) {
  ResetCommsEntryLine();
  g_comms.menu_page = kCommsPageMain;
  for (;;) {
    enum PageAction action = kPagePoll;

    SerialLinkClearFlags(kLinkFlagChatLine);
    DrawHeadToHeadScreen();
    (void)TextVmRunChunk((g_serial_link.flags & kLinkFlagChangeString) != 0
                             ? CommsChangeStringPrompt
                             : g_comms.entry);
    if (g_comms.first_pass_latch != 0) {
      g_comms.first_pass_latch = 0;
      SetCampaignPaletteAndFlip();
    } else {
      FlipPageAndUpdatePalette();
    }
    // Wait for something to do: a line of chat to show, a call to answer, the
    // way out after hanging up (unless CHANGE STRING? is still open), or a key.
    while (action == kPagePoll) {
      uint16_t flags = g_serial_link.flags;

      if ((flags & kLinkFlagChatLine) != 0) {
        action = kPageRedraw;
      } else if ((flags & kLinkFlagPeerReady) != 0) {
        action = AnswerHeadToHeadCall();
      } else if (((flags ^ kLinkFlagHangUp) &
                  (kLinkFlagHangUp | kLinkFlagChangeString)) == 0) {
        return kPageExit;
      } else {
        action = HandlePageKey();
      }
    }
    if (action == kPageMainLoop) {
      ResetCommsEntryLine();
      g_comms.menu_page = kCommsPageMain;
    } else if (action == kPageFly) {
      return kPageFly;
    }
  }
}

// asm: RunHeadToHeadMenu c3d6..c58e
// Gets the page ready, before the first match and after each one. Bytes still
// to be sent get 80 ticks (0.8 seconds) to go out. Then the chat is cleared
// and the port is opened afresh. (WaitTxDrain, c3f2.)
static inline void WaitTxDrain(void) {
  uint16_t deadline = IrqServicesGameTickLow() + 80;

  while (g_serial_link.tx_index != g_serial_link.tx_limit &&
         SubI16(IrqServicesGameTickLow(), deadline) < 0) {
  }
  g_menu_session.Smc_CurrentMissionId = kMissionHeadToHead;
  g_comms.first_pass_latch = 1;
  SerialResetLink();
  g_comms.chat_cursor = 0;
  g_comms.chat[0] = 5;  // TEXT_VM_ABORT: no text
  OpenCommsPort();
}

// asm: RunHeadToHeadMenu c3d6..c58e
// asm: TerminateSerialLinkAndExit c598..c5b4 -> caller RunMainMenuAndGame
// asm: LoadMissionAndFly f2b0..f34a
// All matches are flown over Arizona.
enum MenuStatus RunHeadToHeadMenu(void) {
  // deliberate D014 c3e9: no RemoveInputDrivers 18h; the serial mice are not
  //   ported.
  Sfx(kSfxResetAllVoices);
  g_flight_exit_event = 0;
  TextVmBindLiveChunks(g_comms.status_line, g_comms.chat);
  SyncTheatre(0);
  FloppyMotorOff();
  g_serial_link.tx_limit = g_serial_link.tx_index;
  for (;;) {
    MissionFlightResult result;
    enum MenuStatus status;

    WaitTxDrain();
    if (RunHeadToHeadPage() == kPageExit) {
      break;
    }
    // A match has no debrief. Its scores are on the page when that is drawn
    // again, and nothing of it is kept in the pilot's record.
    status = RunMissionFlight(0, &result);
    if (status != kMenuOk) {
      return status;
    }
    g_comms.player_state_flags = result.debrief.player_state_flags;
    EnableJoystickPolling();
    LoadCurrentPilotFromLog();
  }
  // Leave. A quarter of a second lets the command to hang up go out first.
  // deliberate D014 c5a9: no InstallInputDrivers 18h; the serial mice are not
  //   ported.
  WaitSerialIdle(25);
  {
    uint16_t port = g_serial_link.port_base;

    // Not a port. When the page is opened again, OpenCommsPort closes this one
    // first, and no UART is touched for it.
    g_serial_link.port_base = 0x00ff;
    CloseCommsPort(port);
  }
  g_menu_session.Smc_CurrentMissionId = 0;
  return kMenuOk;
}
