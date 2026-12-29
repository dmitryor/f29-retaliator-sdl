// c_campaign.h: The campaign: the wars a pilot fights, which missions are
// on offer, how a war progresses, and what a flight's outcome does to the
// pilot's record.
//
// There are four theatres: 0 Arizona, 1 the Pacific, 2 the Middle East and
// 3 Europe. Arizona is a test range for training, and the others are wars.
//
// A war moves through phases, and each has its own missions, some of which
// need a high rank. Once enough of them are completed the player may go on
// to the next phase. The larger the share completed, the better the chance
// that the war moves toward victory. A war update tells the player how it
// went.
//
// Nothing is drawn here. The pages are in f_campaign.c and f_debrief.c.
#ifndef RETAL_C_CAMPAIGN_H
#define RETAL_C_CAMPAIGN_H

#include <stdint.h>

#include "s_armament.h"
#include "c_pilot.h"

enum {
  kCampaignTheatreCount = 4,
  kCampaignMissionCount = PILOT_LOG_MISSION_COUNT,
  // In place of the number of missions to complete, in a last phase.
  kCampaignNoNextPhase = 0x80
};

// The last mission of a war is top secret, and there are three kinds of it.
// Which one the pilot gets depends on how the war is going.
enum TopSecretBriefingKind {
  kTopSecretPreEmptiveStrike = 0,  // losing
  kTopSecretAttrition,             // about even
  kTopSecretCruiseMissile          // winning
};

// The page that closes a theatre's campaign, if it is over. Each is the
// theatre's number plus 1.
enum CampaignMilestone {
  kCampaignMilestoneNone = 0,
  kCampaignMilestoneArizonaComplete,
  kCampaignMilestonePacificWarOver,
  kCampaignMilestoneMiddleEastWarOver,
  kCampaignMilestoneEuropeWarEnding
};

// The missions of one phase. It ends where the next one starts.
typedef struct MissionRange {
  uint8_t first_mission;
  uint8_t missions_until_advance;  // to complete, or kCampaignNoNextPhase
} MissionRange;

// The missions a pilot may choose from now.
typedef struct SelectableMissionList {
  uint8_t mission_ids[kCampaignMissionCount];
  uint8_t count;                   // how many are in the list
  uint8_t flown_count;             // of those, how many are completed
  uint8_t phase_mission_count;     // missions in the phase, at any rank
  uint8_t missions_until_advance;  // to complete, or kCampaignNoNextPhase
} SelectableMissionList;

// The front line that a war update draws over the theatre's map.
typedef struct CampaignWarUpdateMapLayer {
  uint16_t source_offset;  // of the picture, in the theatre map resource
  uint8_t color0;
  uint8_t color1;
  uint8_t color2;
} CampaignWarUpdateMapLayer;

typedef struct CampaignPosition {
  int16_t x;
  int16_t z;
} CampaignPosition;

// Lists the missions that the pilot may choose now, in the selected theatre
// and its current phase. A mission is on the list if the pilot's rank is high
// enough or if the pilot has already completed it. `mission_state` has a byte
// for each mission, with kMissionStateCompleted set on the completed ones.
void BuildSelectableMissionList(
    const PilotRecord *pilot,
    const uint8_t mission_state[kCampaignMissionCount],
    SelectableMissionList *result);

// The number of airbases in a theatre.
uint8_t CampaignBaseCount(uint16_t theatre);

// The last phase of a theatre's campaign, counted from 0.
uint8_t CampaignFinalPhase(uint8_t theatre);

// Whether airbase `base_index` of a theatre is closed to the pilot. The enemy
// holds it, except for base 0 in Arizona, which is a disused range.
uint8_t IsBaseUnselectableAtIndex(uint16_t theatre, uint16_t base_index);

// The number of the top secret mission to fly, given how the war is going.
// Only the Middle East and Europe have one, in their last phase.
uint8_t TopSecretMissionId(uint8_t theatre, uint8_t war_outcome);

// What kind of mission that is.
enum TopSecretBriefingKind TopSecretBriefingForWarOutcome(uint16_t war_outcome);

// Which closing page to show for the selected theatre, or none if its
// campaign is not over. Arizona is over when all ten of its missions are
// completed, and a war when one mission of its last phase is. The answer
// stays the same on every later visit.
enum CampaignMilestone CampaignMilestoneFor(
    const PilotRecord *pilot,
    const uint8_t mission_state[kCampaignMissionCount]);

// Picks the front line to draw for a theatre and the state of its war, 0..14.
void CampaignWarUpdateMapLayerFor(uint8_t theatre, uint8_t war_outcome,
                                  CampaignWarUpdateMapLayer *layer);

// The share of the listed missions that the pilot has completed, in 256ths.
// All of them count as 240, because 256 does not fit the byte. The list
// must not be empty.
uint8_t CampaignPhaseCompletionFraction(const SelectableMissionList *missions);

// Moves a theatre to its next phase and awards the medal for the one just
// ended. Then the share completed and a little luck decide whether the war
// takes a step toward defeat, holds, or takes a step toward victory.
void CampaignAdvanceTheatrePhase(PilotRecord *pilot, uint16_t theatre,
                                 uint16_t phase_completion_fraction);

// Chooses the text of the theatre's next war update. It stays the same until
// the phase changes.
void CampaignUpdateWarUpdateVariant(PilotRecord *pilot, uint8_t theatre);

// Which part of a theatre's scene data describes mission `mission_id`,
// counted from 0. Every head-to-head match, whatever its number, uses the part
// after Arizona's ten missions. Not to be called for Zulu Alert, whose scene
// is not in the data.
uint8_t CampaignMissionVariantSection(uint16_t theatre, uint8_t mission_id);

// Where a theatre's tank battle is being fought. Every tank of the battle is
// moved by this much when it is created.
typedef struct TankBattleSite {
  int16_t site_x;     // in world units, east from the map's south-west corner
  int16_t site_z;     // and north
  uint8_t sector[2];  // the place as briefings name it, such as "5B"
} TankBattleSite;

// The site of the tank battle, which moves with the war. Null where there is
// none: in the first phase, and in Arizona and the Pacific.
const TankBattleSite *LookupTankBattleSite(uint8_t theatre,
                                           uint8_t campaign_phase,
                                           uint8_t war_outcome);

// What running a mission returns when the flight took place. Any other value
// says why it could not start.
enum {
  kMissionRunOk = 0
};

// What a flight is started with.
typedef struct MissionLaunchRequest {
  const ArmamentLoadout *loadout;
  uint8_t mission_id;
  uint8_t theatre;
  uint8_t base_index;  // the airbase to take off from
  uint8_t aircraft;    // enum PilotAircraft
  uint8_t pilot_rank;  // 0..4
  uint8_t campaign_phase;
  uint8_t war_outcome;            // 0 lost .. 14 won
  uint8_t comms_baud_rate_index;  // head to head: which baud rate
} MissionLaunchRequest;

// What the debrief needs to know about the flight just ended. The original
// reads these from the flight's own variables. Here they are collected as the
// flight ends and handed over.
typedef struct DebriefInputs {
  uint8_t mission_id;
  uint8_t theatre;
  uint8_t selected_rank;       // after a Zulu Alert, the rank to go back to
  uint8_t player_state_flags;  // kPlayerState bits (s_condition.h)
  uint8_t objective_score;     // points of the mission, if completed
  uint8_t camera_pos_x_hi;     // the high byte of the camera's x
  uint8_t camera_pos_z_hi;     // and of its z
  // The damage scores of everything destroyed, added up. It is negative when
  // the pilot did more harm than good, and only its low 24 bits count.
  int32_t mission_score_delta;
} DebriefInputs;

// What a flight returns.
typedef struct MissionFlightResult {
  DebriefInputs debrief;   // all but the exit event, which is in s_sortie.h
  uint16_t mission_kills;  // enemy fighters shot down
} MissionFlightResult;

// How a flight ended for the pilot. The outcomes marked "or" are one more when
// the mission was completed, so 1 is an ejection after a completed mission. The
// debrief finds its line of text by this number (kOutcomeChunkOffsets,
// f_debrief.c).
enum {
  kOutcomeEjected = 0,         // or 1: from an undamaged aircraft
  kOutcomeEjectedDamaged = 2,  // or 3: from a damaged one
  kOutcomeEndedOnGround = 4,   // or 5
  kOutcomeCrashed = 6,         // or 7: into the ground
  kOutcomeCollided = 8,        // or 9: flew into something
  kOutcomeEjectedOverEnemy = 10,
  kOutcomeNuked = 11,
  kOutcomeLandedAtEnemyBase = 12,  // or 13
  kOutcomeLandingFault = 14,       // landed too fast, or braked under power
  kOutcomeCrashedOnRunway = 15     // with the mission completed it is 7
};

// Decides how a flight ended for the pilot, from the flight exit event, and
// returns the outcome.
//
// If `run_score_step` is nonzero, the flight's score is first added to the
// record. A flight earns points only for a completed mission and for damage
// done, and `rank_index` sets what the mission is worth. The step also clears
// `*current_mission_id` when the mission was completed.
//
// `*out_lucky_odds` is of use only with kOutcomeEjectedOverEnemy. It is then
// the pilot's chance of getting away lightly, in 256ths.
uint8_t DebriefMapOutcome(PilotRecord *record, const DebriefInputs *inputs,
                          uint16_t run_score_step, uint16_t rank_index,
                          uint8_t *current_mission_id, uint8_t *out_lucky_odds);

// Adds 85 points to the score for each of `kills` aircraft. Only Zulu Alert
// scores kills.
void DebriefAddKillScore(PilotRecord *record, uint16_t kills);

// The reward for a completed mission that ended with a landing: one service
// point, up to 15, and one survival point, up to 21.
void DebriefApplyMissionCompleteCounters(PilotRecord *record);

#endif  // RETAL_C_CAMPAIGN_H
