// s_panelmsg.h: The message line at the top of the instrument panel, which
// shows one short message such as RETURN TO BASE, and the two click sounds of
// the cockpit switches.
//
// There are 20 message slots, each with a fixed text and a time at which it
// runs out. Until then the slot is live. Of the live slots, the one with the
// lowest number is shown, so a slot's number is its priority. Messages do not
// wait their turn: one that stays hidden until its time is up is never seen.
//
// This module owns the slots, their texts and the choice of what to show. The
// cockpit draws it (CockpitDrawPanelMessage).
#ifndef RETAL_S_PANELMSG_H
#define RETAL_S_PANELMSG_H

#include <stdint.h>

// The message slots, the most important first. A game tick is 1/100 second.
//
// To add or move one, change the rows of PanelMsgPtr_Base to match. The blank
// slot hides everything after it, so what goes before it stays visible even
// with the radio broken.
enum {
  // How a flight or a life begins, by the lives left: none, 1 to 3, or 4.
  kPanelMessageLastLife = 0,
  kPanelMessageGetBackInTheSky = 1,
  kPanelMessageScramble = 2,
  // An empty text. It is shown when no other slot is live. Damaged
  // communications keep it live, which hides every message below.
  kPanelMessageBlank = 3,
  kPanelMessageEject = 4,  // the aircraft is on fire
  // An enemy missile was launched, heat-seeking or radar-guided.
  kPanelMessageIrGuided = 5,
  kPanelMessageRadGuided = 6,
  kPanelMessageSplashOneLizard = 7,  // an enemy fighter is down
  // The head-to-head score and lives, for when the score has just changed or
  // the opponent has lost a life. Slots 14 and 15 are the same two texts.
  kPanelMessageScoreChanged = 8,
  kPanelMessagePeerLifeLost = 9,
  kPanelMessageEnemyClosing = 10,       // a fighter begins an attack
  kPanelMessageWellDoneCommander = 11,  // the mission is complete
  kPanelMessageSelfDiagnosticsOk = 12,  // temporary faults have been cleared
  // Head to head shows these three in turn.
  kPanelMessageHeadToHeadTarget = 13,
  kPanelMessageHeadToHeadScore = 14,
  kPanelMessageHeadToHeadLives = 15,
  kPanelMessageInSight = 16,  // the locked target is on the HUD
  kPanelMessageReturnToBase = 17,
  kPanelMessageStructureDamage = 18,
  kPanelMessageOutOfWarZone = 19,
  kPanelMessageSlotCount = 20
};

// The game tick at which each slot runs out. (PanelMessageExpiryTable, b312.)
extern uint16_t g_panel_message_expiry[kPanelMessageSlotCount];

// The messages' texts, as text script chunks (m_script.h) one after another.
// The line has room for 20 letters. Each text starts at its left end and is
// green, unless it begins with a move to the right or a colour command. The
// pool is writable because head to head fills in blanks in three of them
// (below). (b1f0.)
extern uint8_t PanelMessagePool[];

// Where each slot's text begins in the pool. (b33a.)
extern const uint16_t PanelMsgPtr_Base[kPanelMessageSlotCount];

// Where in the pool head to head writes. Like PanelMsgPtr_Base these are plain
// offsets, so changing the length of a text moves all of those after it.
enum {
  kTargetMessageGridRef = 0xa9,  // the target's map square, two characters
  kTargetMessageName = 0xad,     // what the target is
  kTargetMessageNameBytes = 14,
  kScoreMessageDigitsYou = 0xc6,  // the scores, two digits each
  kScoreMessageDigitsHim = 0xcd,
  kLivesDigitChar = 0xdb,  // the lives, one digit each
  kPeerLivesDigitChar = 0xe2
};

// Puts a message up for `lifetime` game ticks from now, or gives it that long
// from now if it is up already. It is not seen while a more important one is
// live. The slot number is not checked. A lifetime of 0x8000 or more counts as
// already over.
void PostPanelMessage(uint8_t slot, uint16_t lifetime);

// The same with a chime, or silently once the pilot has ejected.
void PostPanelMessageWithChime(uint8_t slot, uint16_t lifetime);

// The click of a cockpit switch, and the sound of a selection. Like every
// event sound they are silent while the fire alarm sounds (PlayEventCueGated).
void PlayKeyClick(void);
void PlaySelectCue(void);

// Takes down every message.
void ClearPanelMessages(void);

// Chooses the message for this frame and returns its slot, or
// kPanelMessageBlank if there is none. Call it exactly once a frame, even in
// views that show no message, because it keeps the times up to date and may
// draw a random number.
//
// Trouble with communications hides every message after the blank slot, even
// EJECT and the warnings of missiles. Lasting damage hides them all the time.
// A temporary fault hides them for 0.4 to 1 second about every 1.3 seconds,
// and draws one random number each time it does.
uint8_t UpdatePanelMessages(void);

#endif  // RETAL_S_PANELMSG_H
