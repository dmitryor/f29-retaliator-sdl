// c_campaign.c: The campaign's rules (c_campaign.h): the missions of each
// phase and the rank each needs, how a war moves on and how it ends, where
// the tank battle is, and what a flight scores.

#include "c_campaign.h"

#include <string.h>

#include "c_pilot.h"
#include "m_math.h"
#include "s_condition.h"
#include "s_sortie.h"

// The phases of every theatre: the first mission, and how many must be
// completed before the next phase. A phase ends where the next row starts,
// so the rows must stay in the order of their missions.
static const MissionRange kMissionRanges[] = {
    {1, 4},      // Europe: phase 0
    {11, 3},     // 1
    {17, 3},     // 2
    {23, 3},     // 3
    {29, 3},     // 4
    {35, 3},     // 5
    {41, 0x80},  // 6, the last
    {44, 0x80},  // Arizona: the only one
    {54, 2},     // the Pacific: phase 0
    {58, 2},     // 1
    {62, 3},     // 2
    {66, 2},     // 3
    {68, 0x80},  // 4, the last
    {69, 3},     // the Middle East: phase 0
    {75, 3},     // 1
    {80, 2},     // 2
    {84, 3},     // 3
    {88, 3},     // 4
    {92, 3},     // 5
    {95, 0x80},  // 6, the last
    {98, 0},     // the end of the last phase
};

// The row above that each theatre starts at: Arizona, the Pacific, the Middle
// East, Europe.
static const uint8_t kMissionRangeDirectory[kCampaignTheatreCount] = {7, 8, 13,
                                                                      0};

// The rank each mission needs, 0..4, one row per phase. (MissionStateTable,
// 8ea0.)
static const uint8_t MissionRankRequirement[kCampaignMissionCount] = {
    0, 0, 0, 0, 0, 0, 1, 2, 2, 3,  // 1..10, Europe
    0, 0, 0, 0, 1, 3,              // 11..16
    0, 1, 1, 1, 3, 4,              // 17..22
    1, 1, 2, 3, 3, 4,              // 23..28
    2, 2, 2, 3, 3, 4,              // 29..34
    3, 3, 3, 4, 4, 4,              // 35..40
    4, 4, 4,                       // 41..43
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0,  // 44..53, Arizona
    0, 0, 0, 0,                    // 54..57, the Pacific
    0, 1, 1, 2,                    // 58..61
    2, 2, 2, 3,                    // 62..65
    3, 4,                          // 66..67
    4,                             // 68
    0, 0, 0, 0, 1, 1,              // 69..74, the Middle East
    0, 0, 1, 1, 2,                 // 75..79
    1, 1, 1, 2,                    // 80..83
    2, 2, 2, 3,                    // 84..87
    2, 2, 3, 4,                    // 88..91
    3, 3, 4,                       // 92..94
    4, 4, 4,                       // 95..97
};

// The airbases closed to the pilot, where bit n is base n.
static const uint8_t BaseUnselectableMaskTable[] = {
    1,   // Arizona: 0
    2,   // the Pacific: 1
    10,  // the Middle East: 1 and 3
    28   // Europe: 2, 3 and 4
};
static const uint8_t PerTheatreBaseCountTable[kCampaignTheatreCount] = {
    3, 2, 4, 5};

// What ends a theatre's campaign: some missions of the last phase.
typedef struct MilestoneGate {
  uint8_t final_phase;         // counted from 0
  uint8_t first_mission;       // of that phase
  uint8_t window_length;       // how many missions it has
  uint8_t completed_required;  // how many of them must be completed
} MilestoneGate;

static const uint8_t TheatreFirstMissionId[kCampaignTheatreCount] = {
    44,  // Arizona
    54,  // the Pacific
    69,  // the Middle East
    1    // Europe
};

// Where the tank battle is, one row for each state of the war from 0, lost,
// to 14, won. The first and the last are never used, because a war starts at 7
// and takes six steps at most.
//
// The sector is what the player reads, and the game does not work it out from
// the position. So to move a site, change its sector too: the digit is
// z / 8192 counted from 1, and the letter is x / 8192 counted from A.
static const TankBattleSite TankBattleSites[2][15] = {
    // The Middle East.
    {{(int16_t)0x9858, (int16_t)0xe75e, "8\xc5"},
     {0x7148, (int16_t)0xd2f0, "7\xc4"},
     {(int16_t)0x91a0, (int16_t)0xb360, "6\xc5"},
     {0x5014, (int16_t)0xabe0, "6\xc3"},
     {(int16_t)0xb360, (int16_t)0x8ca0, "5\xc6"},
     {0x7530, (int16_t)0x8868, "5\xc4"},
     {(int16_t)0x9088, 0x733c, "4\xc5"},
     {0x3562, 0x6d60, "4\xc2"},
     {(int16_t)0x8d60, 0x5208, "3\xc5"},
     {(int16_t)0xcd00, 0x5208, "3\xc7"},
     {(int16_t)0xc738, 0x30d4, "2\xc7"},
     {0x4c60, 0x4650, "3\xc3"},
     {(int16_t)0x88b8, 0x32c8, "2\xc5"},
     {0x6bd0, 0x2328, "2\xc4"},
     {0x15b3, 0x2904, "2\xc1"}},
    // Europe.
    {{0x27f2, (int16_t)0xd738, "7\xc2"},
     {0x25f2, (int16_t)0x8c33, "5\xc2"},
     {0x2710, 0x61a8, "4\xc2"},
     {0x36b0, 0x4a38, "3\xc2"},
     {0x3e80, (int16_t)0xafc8, "6\xc2"},
     {0x55f0, 0x4a38, "3\xc3"},
     {0x6590, (int16_t)0xcf08, "7\xc4"},
     {0x6d60, 0x6d60, "4\xc4"},
     {(int16_t)0x8ca0, (int16_t)0xdac0, "7\xc5"},
     {(int16_t)0x8ca0, 0x4ee0, "3\xc5"},
     {(int16_t)0xa410, 0x4ee0, "3\xc6"},
     {(int16_t)0xa410, (int16_t)0xa410, "6\xc6"},
     {(int16_t)0xcf08, 0x6978, "4\xc7"},
     {(int16_t)0xd2f0, (int16_t)0xa419, "6\xc7"},
     {(int16_t)0xd2f0, (int16_t)0xa419, "6\xc7"}},
};

// This repeats the last phase of each theatre in kMissionRanges, so the two
// must be changed together.
static const MilestoneGate MilestoneGates[kCampaignTheatreCount] = {
    {0, 44, 10, 10},  // Arizona: the training is over
    {4, 68, 1, 1},    // the Pacific
    {6, 95, 3, 1},    // the Middle East
    {6, 41, 3, 1},    // Europe
};

// Where the pictures of the front line are in the theatre map resource.
enum {
  kWarUpdateMapOverlayOffset = 0x5080,
  kWarUpdateMapOverlayStride = 0x0400,
  kWarUpdatePacificOverlayOffset = 0x4c80
};

// asm: BuildSelectableMissionList 93f0..9460
void BuildSelectableMissionList(
    const PilotRecord *pilot,
    const uint8_t mission_state[kCampaignMissionCount],
    SelectableMissionList *result) {
  const MissionRange *range =
      &kMissionRanges[kMissionRangeDirectory[pilot->selected_theatre] +
                      pilot->campaign_phase[pilot->selected_theatre]];
  uint8_t upper_bound = range[1].first_mission;
  uint8_t mission_id;

  memset(result, 0, sizeof(*result));
  result->missions_until_advance = range->missions_until_advance;
  result->phase_mission_count = upper_bound - range->first_mission;
  for (mission_id = range->first_mission; mission_id < upper_bound;
       ++mission_id) {
    uint16_t state = mission_state[mission_id - 1];

    if ((state & kMissionStateCompleted) != 0) {
      ++result->flown_count;
    }
    if ((state & kMissionStateCompleted) != 0 ||
        pilot->rank >= MissionRankRequirement[mission_id - 1]) {
      result->mission_ids[result->count++] = mission_id;
    }
  }
}

// asm: GetBaseMetaPtr 7129..747b
uint8_t CampaignBaseCount(uint16_t theatre) {
  return PerTheatreBaseCountTable[theatre];
}

// (FinalCampaignPhaseByTheatre, e98f.)
uint8_t CampaignFinalPhase(uint8_t theatre) {
  return MilestoneGates[theatre].final_phase;
}

// asm: IsBaseUnselectableAtIndex 711b..7129
uint8_t IsBaseUnselectableAtIndex(uint16_t theatre, uint16_t base_index) {
  return (BaseUnselectableMaskTable[theatre] & (1 << base_index)) != 0;
}

// The three missions run backwards: 97, 96 and 95 in the Middle East and 43,
// 42 and 41 in Europe, from losing to winning. (888c.)
uint8_t TopSecretMissionId(uint8_t theatre, uint8_t war_outcome) {
  uint8_t ending_index;
  uint8_t theatre_bias;

  // -1, 0 or 1: how the war goes, a fifth of the outcome less 1.
  ending_index = ((uint16_t)war_outcome * 52) >> 8;
  --ending_index;
  // Europe's missions come 54 before.
  theatre_bias = (theatre & 1) != 0 ? (uint8_t)-54 : 0;
  return 96 + theatre_bias - ending_index;
}

enum TopSecretBriefingKind TopSecretBriefingForWarOutcome(
    uint16_t war_outcome) {
  uint8_t ending_index = (uint16_t)(war_outcome * 52) >> 8;

  --ending_index;
  if ((int8_t)ending_index < 0) {
    return kTopSecretPreEmptiveStrike;
  }
  if (ending_index == 0) {
    return kTopSecretAttrition;
  }
  return kTopSecretCruiseMissile;
}

// asm: TryShowTheatreMilestonePage 8f01..8f44
enum CampaignMilestone CampaignMilestoneFor(
    const PilotRecord *pilot,
    const uint8_t mission_state[kCampaignMissionCount]) {
  const MilestoneGate *gate;
  uint8_t theatre;
  uint16_t index;
  uint16_t remaining;
  uint8_t carry = 0;
  uint8_t zero = 0;

  theatre = pilot->selected_theatre;
  gate = &MilestoneGates[theatre];
  if (pilot->campaign_phase[theatre] < gate->final_phase) {
    return kCampaignMilestoneNone;
  }
  // Count down the missions still to complete. Only the last subtraction
  // decides, as in the original, so completing more than are required could
  // hide the page. That does not happen: Arizona requires all it has, and a
  // war offers only one mission in its last phase.
  remaining = gate->completed_required;
  for (index = 0; index < gate->window_length; ++index) {
    uint8_t decrement = mission_state[gate->first_mission - 1 + index] >> 7;
    uint8_t before = remaining;

    remaining = (uint8_t)(remaining - decrement);
    carry = before < decrement;
    zero = remaining == 0;
  }
  if (!carry && !zero) {
    return kCampaignMilestoneNone;
  }
  return (enum CampaignMilestone)(theatre + 1);
}

void CampaignWarUpdateMapLayerFor(uint8_t theatre, uint8_t war_outcome,
                                  CampaignWarUpdateMapLayer *layer) {
  uint8_t overlay_index;

  // The Pacific has only five pictures, for outcomes 3 to 11, which is as far
  // as its four steps can take the war. The others have one per outcome.
  if (theatre == 1) {
    overlay_index = war_outcome;
    if (overlay_index >= 7) {
      --overlay_index;
    }
    layer->source_offset =
        (kWarUpdatePacificOverlayOffset +
         ((uint16_t)(overlay_index >> 1) * kWarUpdateMapOverlayStride));
    layer->color0 = 0;
    layer->color1 = 1;
    layer->color2 = 13;
    return;
  }
  layer->source_offset = (kWarUpdateMapOverlayOffset +
                          ((uint16_t)war_outcome * kWarUpdateMapOverlayStride));
  layer->color0 = 0;
  layer->color1 = 13;
  layer->color2 = 15;
}

// value / 4, rounded down, also when it is negative.
static int16_t ArithmeticShiftRight2(int8_t value) {
  if (value < 0) {
    return -((-value + 3) / 4);
  }
  return value / 4;
}

uint8_t CampaignPhaseCompletionFraction(const SelectableMissionList *missions) {
  if (missions->flown_count == missions->count) {
    return 240;
  }
  return ((uint16_t)missions->flown_count << 8) / missions->count;
}

// asm: AdvanceTheatrePhase 747b..74ca -> caller DisplayWarUpdate
void CampaignAdvanceTheatrePhase(PilotRecord *pilot, uint16_t theatre,
                                 uint16_t phase_completion_fraction) {
  uint8_t old_phase;
  uint16_t outcome;
  uint8_t award_mask;
  int16_t swing;

  old_phase = pilot->campaign_phase[theatre];
  pilot->campaign_phase_seen[theatre] = old_phase;
  ++pilot->campaign_phase[theatre];
  // The first five phases have a medal each, from the Airman's Medal up to
  // the Medal of Honour, in bits 1..5. The four theatres share them.
  award_mask = old_phase < 8 ? (uint8_t)(2u << old_phase) : 0;
  pilot->awards |= award_mask & 0x3f;
  // The share completed, in 256ths, plus -32..31 of luck, less 159. Below 0
  // the war takes a step toward defeat, from 32 up a step toward victory, and
  // between them it holds. So a pilot who completed less than half of the list
  // always loses ground, and one who completed all of it always gains.
  swing = ArithmeticShiftRight2(Random());
  swing = swing + phase_completion_fraction - 159;
  outcome = pilot->war_outcome[theatre];
  pilot->war_outcome_seen[theatre] = outcome;
  if ((uint16_t)swing < 32) {
    pilot->war_outcome[theatre] = outcome;
  } else if (swing < 0) {
    pilot->war_outcome[theatre] = outcome - 1;
  } else {
    pilot->war_outcome[theatre] = outcome + 1;
  }
}

// The Pacific has one text per phase, and every war starts with text 0. After
// that, texts 1..8 tell of a retreat, 9..16 of a front that holds and 17..24
// of an advance, and one of the eight is picked at random.
void CampaignUpdateWarUpdateVariant(PilotRecord *pilot, uint8_t theatre) {
  uint8_t phase;
  uint8_t outcome;
  uint8_t base = 9;  // the front holds

  phase = pilot->campaign_phase[theatre];
  if (theatre == 1 || phase == 0) {
    pilot->war_update_variant[theatre] = phase;
    return;
  }
  if (pilot->campaign_phase_seen[theatre] == phase) {
    return;
  }
  pilot->campaign_phase_seen[theatre] = phase;
  outcome = pilot->war_outcome[theatre];
  if (pilot->war_outcome_seen[theatre] != outcome) {
    base = (int8_t)pilot->war_outcome_seen[theatre] < (int8_t)outcome ? 17 : 1;
    pilot->war_outcome_seen[theatre] = outcome;
  }
  pilot->war_update_variant[theatre] = (Random() & 7) + base;
}

uint8_t CampaignMissionVariantSection(uint16_t theatre, uint8_t mission_id) {
  // (LoadSceneVariant, 439b.)
  if (IS_HEAD_TO_HEAD(mission_id)) {
    mission_id = 54;
  }
  return mission_id - TheatreFirstMissionId[theatre];
}

// asm: LookupTankBattleSite 75fc..86c5
const TankBattleSite *LookupTankBattleSite(uint8_t theatre,
                                           uint8_t campaign_phase,
                                           uint8_t war_outcome) {
  if (campaign_phase == 0 || theatre < 2) {
    return 0;
  }
  return &TankBattleSites[theatre - 2][war_outcome];
}

// What a point of a completed mission is worth to each rank, from first
// lieutenant to colonel. It is counted twice. (RankScoreMultiplier, f691.)
static const uint8_t RankScoreMultiplier[5] = {25, 50, 75, 125, 175};

// The points are added in 24 bits. (DebriefZuluAlert, f36e.)
void DebriefAddKillScore(PilotRecord *record, uint16_t kills) {
  uint32_t product = (uint32_t)kills * 85u;
  uint16_t sum = record->score_lo + (uint16_t)product;

  record->score_hi = record->score_hi + (uint8_t)(product >> 16) +
                     (uint8_t)(sum < record->score_lo);
  record->score_lo = sum;
}

// (DebriefCampaignMission, f3b0.)
void DebriefApplyMissionCompleteCounters(PilotRecord *record) {
  uint8_t next = record->service_points + 1;

  if ((int8_t)next < 16) {
    record->service_points = next;
  }
  next = record->survival_points + 1;
  if ((int8_t)next < 22) {
    record->survival_points = next;
  }
}

// Adds what a flight earned to the pilot's score, which stops at 999,999, the
// most that six digits can show.
static void ScoreFlight(PilotRecord *record, const DebriefInputs *inputs,
                        uint16_t rank_index, uint8_t completed) {
  uint32_t score = PilotRecordScore(record);

  if (completed) {
    score += (uint16_t)(inputs->objective_score *
                        RankScoreMultiplier[rank_index] * 2);
  }
  // The damage done adds a twentieth of itself, but 2500 points at most. If it
  // is negative it adds nothing.
  if (inputs->mission_score_delta >= 50000L) {
    score += 2500;
  } else if (inputs->mission_score_delta > 0) {
    score += (uint16_t)inputs->mission_score_delta / 20u;
  }
  if (score > 999999UL) {
    score = 999999UL;
  }
  record->score_lo = score;
  record->score_hi = score >> 16;
}

// How deep in enemy ground the pilot landed after ejecting, as a negative
// number of steps of 256 units (1024 feet), or 0 if on friendly ground. Only
// the wars in the Middle East and Europe have enemy ground: the south of the
// map in the one and the east in the other.
//
// What decides is where the pilot left the aircraft. Drifting across the middle
// of the map does not change the side. Over enemy ground it counts as 128 deep.
static int8_t EnemyGroundDepth(const DebriefInputs *inputs) {
  uint8_t ejected_over_enemy;
  int8_t depth;

  if (inputs->theatre < 2) {
    return 0;
  }
  if (inputs->theatre == 2) {
    ejected_over_enemy = g_debrief_ejection_map_bits & 0x40;
    depth = inputs->camera_pos_z_hi;
  } else {
    ejected_over_enemy = ~g_debrief_ejection_map_bits & 0x80;
    depth = ~inputs->camera_pos_x_hi;
  }
  if (!ejected_over_enemy) {
    return 0;
  }
  return depth < 0 ? depth : -128;
}

// asm: ScoreAndShowMissionOutcome f588..f791
uint8_t DebriefMapOutcome(PilotRecord *record, const DebriefInputs *inputs,
                          uint16_t run_score_step, uint16_t rank_index,
                          uint8_t *current_mission_id,
                          uint8_t *out_lucky_odds) {
  uint8_t completed =
      (inputs->player_state_flags & kPlayerStateMissionComplete) != 0;
  uint8_t base_index;
  int8_t depth;

  if (run_score_step) {
    ScoreFlight(record, inputs, rank_index, completed);
    if (completed) {
      *current_mission_id = 0;
    }
  }
  switch (g_flight_exit_event) {
    case kFlightExitEjected:
      // The mission number of the menus and not the one in `inputs`, because
      // the score step may just have cleared it.
      if (*current_mission_id < kMissionZuluAlert) {
        depth = EnemyGroundDepth(inputs);
        if (depth != 0) {
          // The best place to land is close to the middle of the map.
          *out_lucky_odds =
              2 * (64 - ((depth * depth) >> 8) + 2 * record->rank +
                   record->survival_points + record->service_points);
          return kOutcomeEjectedOverEnemy;
        }
      }
      return (g_debrief_eject_damage_flags != 0 ? kOutcomeEjectedDamaged
                                                : kOutcomeEjected) +
             completed;
    case kFlightExitEndedOnGround:
      base_index = 5 - g_landing_airbase_loop_count;
      // An enemy base, except for base 0 in Arizona, the disused range.
      if (IsBaseUnselectableAtIndex(inputs->theatre, base_index) &&
          (base_index | inputs->theatre) != 0) {
        return kOutcomeLandedAtEnemyBase + completed;
      }
      return kOutcomeEndedOnGround + completed;
    case kFlightExitGroundCrash:
      if (!completed &&
          (inputs->player_state_flags & kPlayerStateOnRunway) != 0) {
        return kOutcomeCrashedOnRunway;
      }
      return kOutcomeCrashed + completed;
    case kFlightExitCollision:
      return kOutcomeCollided + completed;
    case kFlightExitNuked:
      return kOutcomeNuked;
    default:  // kFlightExitLandingFault
      return kOutcomeLandingFault;
  }
}
