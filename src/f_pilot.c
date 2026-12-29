// f_pilot.c: What the enrol page does (f_pilot.h). Which pilot is selected is
// kept in the log itself, in its active slot.

#include "f_pilot.h"

#include <string.h>

#include "c_pilot.h"
#include "i_input.h"

PilotSelection g_pilot_selection;

// The name shown when no pilot is enrolled.
static const uint8_t kNewPilotNameTemplate[] = "F.YOUNG";

// The record of a slot, in the log itself. The slot is not checked.
static inline PilotRecord *PilotRecordAt(uint16_t slot) {
  return (PilotRecord *)(g_pilot_log.bytes + PILOT_LOG_RECORD_OFFSET +
                         slot * PILOT_RECORD_SIZE);
}

// asm: FindActivePilotByName d84c..d855 -> FindPilotByName
// asm: FindPilotByName d855..d872
// The slot of the active pilot with this name, or kNoPilotSlot.
static uint8_t FindActiveByName(const uint8_t name[PILOT_NAME_CAPACITY]) {
  uint16_t slot;

  for (slot = 0; slot < PILOT_LOG_RECORD_COUNT; ++slot) {
    const PilotRecord *record = PilotRecordAt((uint8_t)slot);

    if (record->status == kPilotActive &&
        EncodedPilotNamesEqual(name, record->pilot_name)) {
      return slot;
    }
  }
  return kNoPilotSlot;
}

// The slot of the active pilot whose name has been typed, or
// kNoPilotSlot.
static inline uint8_t FindExisting(void) {
  uint8_t encoded[PILOT_NAME_CAPACITY];

  PilotLogEncodePilotName(encoded, g_pilot_selection.input,
                          g_pilot_selection.input_length);
  return FindActiveByName(encoded);
}

// The first slot whose pilot is no longer active, or kNoPilotSlot if all six
// are.
static inline uint8_t FindFree(void) {
  uint16_t slot;

  for (slot = 0; slot < PILOT_LOG_RECORD_COUNT; ++slot) {
    if (PilotRecordAt((uint8_t)slot)->status != kPilotActive) {
      return slot;
    }
  }
  return kNoPilotSlot;
}

// asm: ClassifyKeyInput e414..e43d
// The characters a name can have are the ones the fonts have, ' ' to '_'.
// Only the part for keys that type something. The whole routine, which head to
// head uses, is in f_menu.c.
uint8_t PilotNormalizeTextKey(uint8_t *key) {
  if (*key == 0x9c) {  // the pound sign, on Shift-3
    *key = '#';
    return 1;
  }
  if (*key >= ' ' && *key < '`') {
    return 1;
  }
  if (*key >= 'a' && *key <= 'z') {
    *key &= 0xdf;
    return 1;
  }
  return 0;
}

// The slot after or before `slot`, going round the log's six.
// port-only: byte saver; the original repeats this at each use.
static uint8_t StepSlot(uint8_t slot, int8_t step) {
  if (step < 0) {
    return slot == 0 ? PILOT_LOG_RECORD_COUNT - 1 : slot - 1;
  }
  return slot == PILOT_LOG_RECORD_COUNT - 1 ? 0 : slot + 1;
}

// asm: SelectPilotSlot e828..e87c
// Makes the first slot with an active pilot the log's active one, from `slot`
// on in the direction of `step`. If no pilot is active a new one is put in slot
// 0, F.YOUNG, but not enrolled yet.
static void SelectPilotSlot(uint8_t slot, int8_t step) {
  uint8_t attempts;
  PilotRecord *record;

  for (attempts = 0; attempts < PILOT_LOG_RECORD_COUNT; ++attempts) {
    if (PilotRecordAt(slot)->status == kPilotActive) {
      g_pilot_log.layout.active_slot = slot;
      return;
    }
    slot = StepSlot(slot, step);
  }
  record = PilotRecordAt(0);
  PilotRecordInitialize(record, kNewPilotNameTemplate,
                        sizeof(kNewPilotNameTemplate) - 1, 0);
  record->status = kPilotMissing;
  g_pilot_log.layout.active_slot = 0;
}

// asm: CopyHiBitTermStringToBuffer e87c..e890
// The name must be properly ended, because nothing checks its length here.
void PilotSelectionLoadCurrentSlot(void) {
  const PilotRecord *record = PilotRecordAt(g_pilot_log.layout.active_slot);
  uint8_t index = 0;

  g_pilot_selection.input_length = 0;
  g_pilot_selection.selected_rank = record->rank;
  for (;;) {
    uint8_t encoded = record->pilot_name[index];

    g_pilot_selection.input[index] = encoded & 0x7f;
    ++index;
    if ((encoded & 0x80) != 0) {
      g_pilot_selection.input_length = index;
      break;
    }
  }
  g_pilot_selection.next_key_starts_new_name = 1;
}

// (SelectPilotSlotByStep, e82a.)
void PilotSelectionSelectSlotByStep(int8_t step) {
  SelectPilotSlot(StepSlot(g_pilot_log.layout.active_slot, step), step);
}

void PilotSelectionInitializeForRedraw(void) {
  SelectPilotSlot(g_pilot_log.layout.active_slot, 1);
  g_pilot_selection.pending_slot = kNoPilotSlot;
  g_pilot_selection.phase = kPilotSelectionEditing;
}

void SaveActivePilotRecord(void) {
  PilotLogWriteRecord(g_pilot_log.layout.active_slot,
                      &g_pilot_selection.active);
}

void PilotSelectionInitialize(void) {
  memset(&g_pilot_selection, 0, sizeof(g_pilot_selection));
  g_pilot_selection.prior_slot = g_pilot_log.layout.active_slot;
  PilotSelectionInitializeForRedraw();
  PilotSelectionLoadCurrentSlot();
}

// Makes the pilot in `slot` the one being played. If the rank cursor is on a
// higher rank than the pilot has, the page asks about a promotion next, and
// otherwise it is done.
static void CompleteSelection(uint8_t slot, uint8_t existing_record) {
  g_pilot_log.layout.active_slot = slot;
  PilotLogReadRecord(slot, &g_pilot_selection.active);
  // kNoRank: just enrolled, and no promotion yet.
  if (g_pilot_selection.selected_rank != kNoRank &&
      g_pilot_selection.selected_rank > g_pilot_selection.active.rank) {
    g_pilot_selection.pending_slot = slot;
    g_pilot_selection.phase = kPilotSelectionConfirmPromotion;
  } else if (existing_record) {
    g_pilot_selection.phase = kPilotSelectionServiceFile;
  } else {
    g_pilot_selection.phase = kPilotSelectionDone;
  }
}

// After a No to enrolling, and after either answer to retiring, the page goes
// back to taking a name. After a promotion, granted or not, it is done.
uint8_t PilotSelectionAnswer(uint8_t yes) {
  PilotRecord *record = PilotRecordAt(g_pilot_selection.pending_slot);

  if (g_pilot_selection.phase == kPilotSelectionConfirmEnroll) {
    g_pilot_selection.phase = kPilotSelectionEditing;
    if (yes) {
      g_pilot_selection.selected_rank = kNoRank;
      PilotRecordInitialize(record, g_pilot_selection.input,
                            g_pilot_selection.input_length,
                            g_pilot_selection.pending_slot);
      CompleteSelection(g_pilot_selection.pending_slot, 0);
    }
  } else if (g_pilot_selection.phase == kPilotSelectionConfirmRetire) {
    g_pilot_selection.phase = kPilotSelectionEditing;
    if (yes) {
      // The rank in the Top Guns is the active pilot's, even when another
      // pilot is retired. An oddity of the original.
      record->status = kPilotRetired;
      PilotLogInsertTopGun(record, g_pilot_selection.active.rank);
      SelectPilotSlot(g_pilot_log.layout.active_slot, 1);
      PilotSelectionLoadCurrentSlot();
    }
  } else {
    if (yes) {
      g_pilot_selection.active.rank = g_pilot_selection.selected_rank;
      PilotLogWriteRecord(g_pilot_selection.pending_slot,
                          &g_pilot_selection.active);
    }
    g_pilot_selection.phase = kPilotSelectionDone;
  }
  return g_pilot_selection.phase;
}

// The page must be taking a name. RunSelectPilot (f_menu.c) deals with every
// question before it reads another key, and with the keys that edit the name.
uint8_t PilotSelectionHandleKey(uint8_t key) {
  uint16_t slot;

  if (key == kKeyEscape) {
    // The page can be left only if the pilot being played is still active.
    if (FindActiveByName(g_pilot_selection.active.pilot_name) != kNoPilotSlot) {
      g_pilot_log.layout.active_slot = g_pilot_selection.prior_slot;
      g_pilot_selection.phase = kPilotSelectionCancelled;
    }
  } else if (key == kKeyEnter || key == kKeyF10) {
    if (g_pilot_selection.input_length == 0) {
      return g_pilot_selection.phase;
    }
    slot = FindExisting();
    if (key == kKeyF10) {
      if (slot != kNoPilotSlot) {
        g_pilot_log.layout.active_slot = slot;
        g_pilot_selection.pending_slot = slot;
        g_pilot_selection.phase = kPilotSelectionConfirmRetire;
      }
    } else if (slot != kNoPilotSlot) {
      CompleteSelection(slot, 1);
    } else {
      slot = FindFree();
      if (slot == kNoPilotSlot) {
        g_pilot_selection.phase = kPilotSelectionFull;
      } else {
        g_pilot_selection.pending_slot = slot;
        g_pilot_selection.phase = kPilotSelectionConfirmEnroll;
      }
    }
  }
  return g_pilot_selection.phase;
}

void PilotSelectionAppendKey(uint8_t key) {
  if (g_pilot_selection.next_key_starts_new_name != 0) {
    g_pilot_selection.next_key_starts_new_name = 0;
    g_pilot_selection.selected_rank = 0;
    g_pilot_selection.input_length = 0;
  }
  if (g_pilot_selection.input_length < PILOT_NAME_CAPACITY) {
    g_pilot_selection.input[g_pilot_selection.input_length++] = key;
  }
}
