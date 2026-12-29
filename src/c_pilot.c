// c_pilot.c: The pilot log (c_pilot.h): what a new log contains, its
// checksum, the pilots' records and names, the completed missions, and the
// Top Guns table.

#include "c_pilot.h"

#include <stddef.h>
#include <string.h>

#include "m_math.h"
#include "retal.h"

STATIC_ASSERT(sizeof(PilotRecord) == PILOT_RECORD_SIZE, PilotRecordSizeCheck);
STATIC_ASSERT(sizeof(PilotTopGunEntry) == PILOT_TOP_GUN_SIZE,
              PilotTopGunSizeCheck);
STATIC_ASSERT(offsetof(PilotRecord, pilot_name) == 1,
              PilotRecordPilotNameOffsetCheck);
STATIC_ASSERT(offsetof(PilotRecord, score_lo) == 0x0d,
              PilotRecordScoreOffsetCheck);
STATIC_ASSERT(offsetof(PilotRecord, status) == 0x10,
              PilotRecordStatusOffsetCheck);
STATIC_ASSERT(offsetof(PilotRecord, selected_theatre) == 0x16,
              PilotRecordTheatreOffsetCheck);
STATIC_ASSERT(offsetof(PilotRecord, war_outcome_seen) == 0x27,
              PilotRecordTailOffsetCheck);
STATIC_ASSERT(PILOT_LOG_RECORD_OFFSET +
                      PILOT_LOG_RECORD_COUNT * PILOT_RECORD_SIZE ==
                  PILOT_LOG_CRC_OFFSET,
              PilotLogRecordEndCheck);
STATIC_ASSERT(PILOT_LOG_TOP_GUN_OFFSET +
                      PILOT_LOG_TOP_GUN_COUNT * PILOT_TOP_GUN_SIZE ==
                  PILOT_LOG_RECORD_OFFSET,
              PilotTopGunEndCheck);

STATIC_ASSERT(sizeof(PilotLogLayout) == PILOT_LOG_LENGTH,
              PilotLogLayoutSizeCheck);

// One row of the Top Guns table. The last letter of the name must have bit 7
// set.
#define TOP_GUN_ROW(rank, name, score, status) \
  {(rank), name, (uint16_t)(score), (uint8_t)((score) >> 16), (status)}
#define MIA_RECORD {0, {0}, 0, 0, kPilotMissing}

// What the log holds until a file is read: no missions completed, no pilots
// enrolled, and ten invented Top Guns. (PilotLogData, e996.)
PilotLogImage g_pilot_log = {{
    {0},         // an empty loadout
    "0000000",   // no stores on any pylon
    0x0f,        // a white HUD
    0x41,        // all sounds, and the ground grid
    0,           // the active pilot
    "T    T T",  // buttons: T changes the target, space fires
    {0},         // no missions completed
    0xff,        // no serial port chosen
    2,           // 2400 baud
    // The strings of the head-to-head page: its greeting and its four modem
    // commands. Each must start exactly 30 bytes after the one before, and
    // its last character has bit 7 set. The text in the gaps is a message
    // from the original's programmer, which the game never shows.
    "HI THERE\xa1"
    "  By Jas.C.Brooke of AT\xda"
    "  DAY 1. Good programmers  ATD\xa0"
    "  write their own code.   ATS0=\xb1"
    " They don't pinch other "
    "^>+++^> ATH\xb0"
    " peoples!         ",
    // The Top Guns. PilotLogInsertTopGun needs the best score first.
    {TOP_GUN_ROW(4, "CHARLES GAR\xce", 100000L, kPilotRetired),
     TOP_GUN_ROW(4, "MIKE GUNSTO\xce", 75000L, kPilotMissing),
     TOP_GUN_ROW(3, "BERNARD JOE\xcc", 50000L, kPilotRetired),
     TOP_GUN_ROW(3, "MAX LAWRENC\xc5", 40000L, kPilotKilled),
     TOP_GUN_ROW(2, "D.FITZSIMON\xd3", 30000L, kPilotCourtMartial),
     TOP_GUN_ROW(2, "JAKE HEATLE\xd9", 20000L, kPilotRetired),
     TOP_GUN_ROW(1, "DAN SWEETMA\xce", 10000L, kPilotKilled),
     TOP_GUN_ROW(1, "JACK MCSHAN\xc5", 5000L, kPilotMissing),
     TOP_GUN_ROW(0, "GEORGE BOYN\xc5", 2000L, kPilotRetired),
     TOP_GUN_ROW(0, "BILL HOFFMA\xce", 1000L, kPilotCourtMartial)},
    // The pilots.
    {MIA_RECORD, MIA_RECORD, MIA_RECORD, MIA_RECORD, MIA_RECORD, MIA_RECORD},
    0}};  // the checksum, worked out when the log is written

// The checksum of a log as the file stores it. The rotation and the XOR are
// probably there to make the CRC harder to recognize. A change here makes every
// existing log unreadable.
static uint16_t PilotLogStoredCrc(const PilotLogImage *log) {
  uint16_t crc = CalculateCRC16(log->bytes, PILOT_LOG_CRC_OFFSET);

  crc = (crc >> 1) | (crc << 15);
  return crc ^ 0x484b;
}

void PilotLogUpdateCrc(void) {
  StoreLe16(g_pilot_log.bytes + PILOT_LOG_CRC_OFFSET,
            PilotLogStoredCrc(&g_pilot_log));
}

static inline uint8_t PilotLogValidate(const PilotLogImage *log) {
  return LoadLe16(log->bytes + PILOT_LOG_CRC_OFFSET) == PilotLogStoredCrc(log);
}

void PilotLogAdopt(const uint8_t *transient_image) {
  if (PilotLogValidate((const PilotLogImage *)transient_image)) {
    memcpy(g_pilot_log.bytes, transient_image, PILOT_LOG_LENGTH);
  }
}

void PilotLogEncodePilotName(uint8_t encoded[PILOT_NAME_CAPACITY],
                             const uint8_t *plain, uint16_t length) {
  memset(encoded, 0, PILOT_NAME_CAPACITY);
  memcpy(encoded, plain, length);
  encoded[length - 1] |= 0x80;
}

uint8_t PilotLogDecodePilotName(const uint8_t encoded[PILOT_NAME_CAPACITY],
                                uint8_t plain[PILOT_NAME_CAPACITY],
                                uint8_t *length) {
  uint16_t index;

  for (index = 0; index < PILOT_NAME_CAPACITY; ++index) {
    uint16_t character = encoded[index] & 0x7f;

    if (character < ' ' || character > '~') {
      return 0;
    }
    plain[index] = character;
    if ((encoded[index] & 0x80) != 0) {
      *length = index + 1;
      return 1;
    }
  }
  return 0;
}

void PilotLogReadRecord(uint16_t slot, PilotRecord *record) {
  memcpy(record,
         g_pilot_log.bytes + PILOT_LOG_RECORD_OFFSET + slot * PILOT_RECORD_SIZE,
         sizeof(*record));
}

void PilotLogWriteRecord(uint8_t slot, const PilotRecord *record) {
  memcpy(g_pilot_log.bytes + PILOT_LOG_RECORD_OFFSET +
             (uint16_t)slot * PILOT_RECORD_SIZE,
         record, sizeof(*record));
}

// asm: InitPilotRecord e890..e8c2
void PilotRecordInitialize(PilotRecord *record, const uint8_t *pilot_name,
                           uint16_t pilot_name_length, uint16_t slot) {
  uint16_t index;
  uint8_t clear_mask;

  memset(record, 0, sizeof(*record));
  PilotLogEncodePilotName(record->pilot_name, pilot_name, pilot_name_length);
  record->status = kPilotActive;
  record->service_points = 8;
  record->survival_points = 6;
  memset(record->war_outcome, 7, sizeof(record->war_outcome));
  memset(record->war_outcome_seen, 7, sizeof(record->war_outcome_seen));
  clear_mask = ~(1 << slot);
  for (index = 0; index < PILOT_LOG_MISSION_COUNT; ++index) {
    g_pilot_log.bytes[PILOT_LOG_MISSION_BITS_OFFSET + index] &= clear_mask;
  }
}

uint32_t PilotRecordScore(const PilotRecord *record) {
  return ((uint32_t)record->score_hi << 16) | record->score_lo;
}

void PilotRecordAddScore(PilotRecord *record, uint32_t amount) {
  uint32_t score = PilotRecordScore(record);

  score = (score + amount) & 0x00ffffffUL;
  record->score_lo = score;
  record->score_hi = score >> 16;
}

// asm: LoadCurrentPilotFromLog e8f1..e922
void PilotLogLoadMissionBits(uint8_t shadow[PILOT_LOG_MISSION_COUNT]) {
  uint16_t index;
  uint8_t mask;

  mask = 1 << g_pilot_log.layout.active_slot;
  for (index = 0; index < PILOT_LOG_MISSION_COUNT; ++index) {
    shadow[index] &= 0x7f;
    if ((g_pilot_log.bytes[PILOT_LOG_MISSION_BITS_OFFSET + index] & mask) !=
        0) {
      shadow[index] |= kMissionStateCompleted;
    }
  }
}

// asm: SavePilotToLogSlot e8c2..e8f1
void PilotLogSaveMissionBits(const uint8_t shadow[PILOT_LOG_MISSION_COUNT]) {
  uint16_t index;
  uint8_t mask;
  uint8_t clear_mask;

  mask = 1 << g_pilot_log.layout.active_slot;
  clear_mask = ~mask;
  for (index = 0; index < PILOT_LOG_MISSION_COUNT; ++index) {
    uint8_t value =
        g_pilot_log.bytes[PILOT_LOG_MISSION_BITS_OFFSET + index] & clear_mask;

    if ((shadow[index] & kMissionStateCompleted) != 0) {
      value |= mask;
    }
    g_pilot_log.bytes[PILOT_LOG_MISSION_BITS_OFFSET + index] = value;
  }
}

uint8_t EncodedPilotNamesEqual(const uint8_t left[PILOT_NAME_CAPACITY],
                               const uint8_t right[PILOT_NAME_CAPACITY]) {
  uint8_t index = 0;

  for (;;) {
    if (left[index] != right[index]) {
      return 0;
    }
    if ((left[index] & 0x80) != 0) {
      return 1;
    }
    ++index;
  }
}

// asm: InsertPilotIntoTopGunList d803..d84c
// asm: FindPilotByName d855..d872
void PilotLogInsertTopGun(const PilotRecord *record, uint16_t active_rank) {
  PilotTopGunEntry *rows = g_pilot_log.layout.top_gun;
  PilotTopGunEntry *row;
  PilotTopGunEntry *squeezed;
  PilotTopGunEntry *moved;
  uint32_t score = PilotRecordScore(record);

  for (row = rows;; ++row) {
    if (row == rows + PILOT_LOG_TOP_GUN_COUNT) {
      return;
    }
    // An equal score goes in above the old one.
    if (score >= (((uint32_t)row->score_hi << 16) | row->score_lo)) {
      break;
    }
  }
  // The row that disappears: the pilot's own, or else the last.
  for (squeezed = row; squeezed < rows + PILOT_LOG_TOP_GUN_COUNT - 1;
       ++squeezed) {
    if (squeezed->status == kPilotActive &&
        EncodedPilotNamesEqual(squeezed->pilot_name, record->pilot_name)) {
      break;
    }
  }
  // Move the rows between down one, from the bottom up so that none is
  // overwritten before it is copied.
  for (moved = squeezed; moved != row; --moved) {
    *moved = moved[-1];
  }
  row->rank = active_rank;
  memcpy(row->pilot_name, record->pilot_name, sizeof(row->pilot_name));
  row->score_lo = record->score_lo;
  row->score_hi = record->score_hi;
  row->status = record->status;
}
