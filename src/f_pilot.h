// f_pilot.h: What the enrol page does: choose one of the log's pilots, or
// enrol, promote or retire one. Drawing the page is in f_menu.c. Only the
// menus' files may use this.
#ifndef RETAL_F_PILOT_H
#define RETAL_F_PILOT_H

#include <stdint.h>

#include "c_pilot.h"

// What the page is doing. The order matters to f_menu.c, which takes every
// phase between the first and kPilotSelectionServiceFile for a question.
enum PilotSelectionPhase {
  kPilotSelectionEditing = 0,       // taking a name
  kPilotSelectionConfirmEnroll,     // asks ENROL PILOT?
  kPilotSelectionConfirmRetire,     // asks RETIRE?
  kPilotSelectionConfirmPromotion,  // asks PROMOTE?
  kPilotSelectionServiceFile,       // done, and says SERVICE FILE OK
  kPilotSelectionDone,              // done
  kPilotSelectionCancelled,         // left with Esc
  kPilotSelectionFull               // no room: MAX OF 6 PILOTS EXCEEDED
};

typedef struct PilotSelection {
  // The pilot being played, all through the game. While the enrol page shows
  // another pilot, only that pilot's name and rank are in the fields below.
  PilotRecord active;
  uint8_t prior_slot;    // the active slot when the page was opened
  uint8_t pending_slot;  // the slot that the question is about
  // The rank the cursor is on, which F1..F5 choose. kNoRank after a pilot was
  // enrolled. During a Zulu Alert the pilot's own rank is kept here, because
  // everyone flies it as a captain.
  uint8_t selected_rank;
  // The next character typed starts a new name, of the lowest rank.
  uint8_t next_key_starts_new_name;
  // The name being typed, with room for the cursor drawn after it.
  uint8_t input[PILOT_NAME_CAPACITY + 2];
  uint8_t input_length;
  uint8_t phase;  // enum PilotSelectionPhase
} PilotSelection;

extern PilotSelection g_pilot_selection;

enum {
  kNoPilotSlot = 0xff,
  kNoRank = 0xff
};

// Turns a key into the character it types, in place. A small letter becomes a
// capital, and the pound sign a '#'. Returns 0 for a key that types nothing.
uint8_t PilotNormalizeTextKey(uint8_t *key);

// Forgets everything and starts the page on the log's active pilot. The game
// itself does not use this: f_menu.c takes the same steps with the drawing in
// between.
void PilotSelectionInitialize(void);

// Writes the pilot being played back to the log's active slot. The file is not
// written.
void SaveActivePilotRecord(void);

// Goes back to taking a name, on the log's active slot, or on the next one
// that has an active pilot. If none has, slot 0 becomes a pilot named F.YOUNG
// who is missing in action, so that the page has a name to show.
void PilotSelectionInitializeForRedraw(void);

// Moves the log's active slot to the next pilot (1) or the previous one (-1)
// who is active, or puts a new pilot in slot 0 if none is. The name and the
// rank on the page stay until PilotSelectionLoadCurrentSlot, so that the old
// ones can be erased first.
void PilotSelectionSelectSlotByStep(int8_t step);

// Puts the name and rank of the pilot in the log's active slot on the page.
void PilotSelectionLoadCurrentSlot(void);

// Acts on Esc, Enter and F10, and returns the new phase. Any other key does
// nothing.
uint8_t PilotSelectionHandleKey(uint8_t key);

// Adds a character to the name being typed. A name of twelve is full, and the
// character is dropped.
void PilotSelectionAppendKey(uint8_t key);

// Acts on the answer to the question on the page, and returns the new phase.
uint8_t PilotSelectionAnswer(uint8_t yes);

#endif  // RETAL_F_PILOT_H
