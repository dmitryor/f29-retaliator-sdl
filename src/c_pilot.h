// c_pilot.h: Pilots and the pilot log.
//
// The pilot log is the game's saved state, 779 bytes kept in memory and
// written to the file RETAL.LOG. It holds six pilots' service records, the
// Top Guns table of the ten best scores, which missions have been completed,
// the last loadout, the flight options, and the settings of the head-to-head
// page. The original and this program can read each other's logs, so nothing
// in the layout may move.
//
// This module looks after what the log contains. Reading and writing the
// file is in i_pilot.h.
#ifndef RETAL_C_PILOT_H
#define RETAL_C_PILOT_H

#include <stdint.h>

// Where each part of the log starts, and how big it is. PilotLogLayout
// below says the same as a struct: change both or neither.
#define PILOT_LOG_LENGTH 0x030b
#define PILOT_LOG_CRC_OFFSET 0x0309
#define PILOT_LOG_LOADOUT_OFFSET 0x0000
#define PILOT_LOG_LOADOUT_SIZE 0x0059
#define PILOT_LOG_HUD_COLOR_MASK_OFFSET 0x0059
#define PILOT_LOG_FLIGHT_OPTIONS_OFFSET 0x005a
#define PILOT_LOG_INPUT_KEY_CODES_OFFSET 0x005c
#define PILOT_LOG_INPUT_KEY_CODE_COUNT 8
#define PILOT_LOG_MISSION_BITS_OFFSET 0x0064
#define PILOT_LOG_MISSION_COUNT 97

// The strings of the head-to-head page: twelve slots of 15 bytes, and the
// hang-up command behind them. The first four slots lie over the bytes of
// missions 40 to 97, and over the port and baud rate. That does no harm
// because the page never uses those four slots.
#define PILOT_LOG_COMMS_OFFSET 0x008b
#define PILOT_LOG_COMMS_PORT_OFFSET 0x00c5
#define PILOT_LOG_COMMS_BAUD_OFFSET 0x00c6
#define PILOT_LOG_COMMS_DEFAULT_OFFSET 0x00c7

#define PILOT_LOG_TOP_GUN_OFFSET 0x015d
#define PILOT_LOG_TOP_GUN_COUNT 10
#define PILOT_LOG_RECORD_OFFSET 0x0207
#define PILOT_LOG_RECORD_COUNT 6
#define PILOT_NAME_CAPACITY 12
#define PILOT_RECORD_SIZE 43
#define PILOT_TOP_GUN_SIZE 17

// What has become of a pilot. Only an active one can be played. The slots of
// all the others are free for the next pilot to enrol, and a new log starts
// with six pilots missing in action.
enum PilotStatus {
  kPilotActive = 0,
  kPilotMissing = 1,
  kPilotCourtMartial = 2,
  kPilotRetired = 3,
  kPilotKilled = 4
};

enum PilotAircraft {
  kPilotAircraftF22 = 0,
  kPilotAircraftF29 = 4
};

#pragma pack(push, 1)

// One pilot's service record. An array of four has an entry for each theatre
// of war: Arizona, the Pacific, the Middle East, Europe.
//
// Service points measure how the pilot has served, and survival points the
// pilot's luck. A completed mission that ends with a landing adds one to
// each, and mishaps cost several (DebriefCampaignMission, f_debrief.c). The
// career is over when one of them would go below 0.
typedef struct PilotRecord {
  uint8_t rank;  // 0..4, 1st lieutenant to colonel
  // Bit 7 is set on the last letter.
  uint8_t pilot_name[PILOT_NAME_CAPACITY];
  uint16_t score_lo;               // career score, the low 16 of 24 bits
  uint8_t score_hi;                // and its high 8 bits
  uint8_t status;                  // enum PilotStatus
  uint8_t service_points;          // starts at 8, at most 15
  uint8_t survival_points;         // starts at 6, at most 21
  uint8_t awards;                  // a bit per medal: 0 is the Purple Heart
  uint16_t aircraft_kills;         // enemy aircraft shot down, career total
  uint8_t selected_theatre;        // the theatre last chosen, 0..3
  uint8_t campaign_phase[4];       // the phase the war has reached, from 0
  uint8_t campaign_phase_seen[4];  // the last phase a war update told of
  uint8_t war_update_variant[4];   // which war update text is shown
  uint8_t war_outcome[4];          // 0 lost .. 14 won, starts even at 7
  uint8_t war_outcome_seen[4];     // the last outcome a war update told of
} PilotRecord;

// One row of the Top Guns table. The fields are those a pilot's record
// starts with, and have the same meaning.
typedef struct PilotTopGunEntry {
  uint8_t rank;
  uint8_t pilot_name[PILOT_NAME_CAPACITY];
  uint16_t score_lo;
  uint8_t score_hi;
  uint8_t status;
} PilotTopGunEntry;
#pragma pack(pop)

#pragma pack(push, 1)
// The whole log, in the order it has in the file.
typedef struct PilotLogLayout {
  // The last loadout, an ArmamentLoadout (s_armament.h). It ends with seven
  // digits, the number of stores on each pylon.
  uint8_t loadout[PILOT_LOG_LOADOUT_SIZE - 7];
  uint8_t loadout_digits[7];
  uint8_t hud_color_mask;  // the colour of the HUD: 15 white or 0 black
  uint8_t flight_options;  // sound mode, ground grid
  uint8_t active_slot;     // the pilot being played, 0..5
  // The key that each mouse and joystick button stands for.
  uint8_t input_key_codes[PILOT_LOG_INPUT_KEY_CODE_COUNT];
  // One byte per mission from mission 1, where bit n is set when the pilot
  // in slot n has completed it.
  uint8_t
      mission_bits[PILOT_LOG_COMMS_PORT_OFFSET - PILOT_LOG_MISSION_BITS_OFFSET];
  uint8_t comms_port;  // head to head: which serial port
  uint8_t comms_baud;  // head to head: which baud rate
  // The strings of the head-to-head page, from slot 4 on.
  uint8_t
      comms_defaults[PILOT_LOG_TOP_GUN_OFFSET - PILOT_LOG_COMMS_DEFAULT_OFFSET];
  PilotTopGunEntry top_gun[PILOT_LOG_TOP_GUN_COUNT];  // best score first
  PilotRecord records[PILOT_LOG_RECORD_COUNT];
  uint16_t crc;  // over all the bytes before it
} PilotLogLayout;
#pragma pack(pop)

// The log as named parts and as plain bytes. The named parts must come
// first, because C initializes only the first member of a union.
typedef union PilotLogImage {
  PilotLogLayout layout;
  uint8_t bytes[PILOT_LOG_LENGTH];
} PilotLogImage;

// The pilot log. Until a log file is read it holds six missing pilots and
// ten invented Top Guns.
extern PilotLogImage g_pilot_log;

// Recomputes the log's checksum. Call it before writing the file: a log with
// a wrong checksum is ignored when it is read back.
void PilotLogUpdateCrc(void);

// Replaces the log with PILOT_LOG_LENGTH bytes read from a file, if their
// checksum is right. Otherwise the log is left as it is.
void PilotLogAdopt(const uint8_t *transient_image);

// Copy the record of pilot `slot` out of the log and into it. The slot must
// be 0..5 and is not checked.
void PilotLogReadRecord(uint16_t slot, PilotRecord *record);
void PilotLogWriteRecord(uint8_t slot, const PilotRecord *record);

// Puts a pilot's name into the form the log keeps, where bit 7 of the last
// character marks the end. `length` must be 1..12 and is not checked.
void PilotLogEncodePilotName(uint8_t encoded[PILOT_NAME_CAPACITY],
                             const uint8_t *plain, uint16_t length);

// The reverse. Not used here, only by retal-c's tests. Returns 0 if the stored
// name has no end mark or holds a character that cannot be printed.
uint8_t PilotLogDecodePilotName(const uint8_t encoded[PILOT_NAME_CAPACITY],
                                uint8_t plain[PILOT_NAME_CAPACITY],
                                uint8_t *length);

// Makes `record` a newly enrolled pilot with the given name, a first
// lieutenant with no score. In the log itself it forgets the missions that
// the previous owner of `slot` completed, but it does not write the record
// there.
void PilotRecordInitialize(PilotRecord *record, const uint8_t *pilot_name,
                           uint16_t pilot_name_length, uint16_t slot);

// The career score as one number.
uint32_t PilotRecordScore(const PilotRecord *record);

// Adds to the career score, which wraps at 24 bits, about 16.7 million. Not
// used here, only by retal-c's tests: the debrief (c_campaign.c) does its own
// sums on the two fields.
void PilotRecordAddScore(PilotRecord *record, uint32_t amount);

// In a mission's byte: it is completed.
enum {
  kMissionStateCompleted = 0x80
};

// Copy which missions the active pilot has completed out of the log and into
// it. `shadow` has a byte for each mission, with kMissionStateCompleted set in
// those completed. Loading leaves the other bits alone, and saving ignores
// them.
void PilotLogLoadMissionBits(uint8_t shadow[PILOT_LOG_MISSION_COUNT]);
void PilotLogSaveMissionBits(const uint8_t shadow[PILOT_LOG_MISSION_COUNT]);

// Enters a pilot in the Top Guns table, if the score earns a place. The rows
// below move down one. The pilot's own old row disappears if it is among
// them, and otherwise the last row of the table does.
//
// Only a row whose status is still active counts as the pilot's own, so the
// row of a dead or retired namesake stays. The rank shown is `active_rank`
// and not the record's: when a pilot is retired from the enrolment page it
// is the rank of the pilot being played, as in the original.
void PilotLogInsertTopGun(const PilotRecord *record, uint16_t active_rank);

// Whether two stored names are the same.
uint8_t EncodedPilotNamesEqual(const uint8_t left[PILOT_NAME_CAPACITY],
                               const uint8_t right[PILOT_NAME_CAPACITY]);

#endif  // RETAL_C_PILOT_H
