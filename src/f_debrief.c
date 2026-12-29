// f_debrief.c: The debrief, the page after a flight: how it ended, what it
// costs the pilot, the score and the medals. How the flight ended and what it
// scores are worked out in c_campaign.c.

#include "c_campaign.h"
#include "c_pilot.h"
#include "m_math.h"
#include "m_segments.h"
#include "m_sfx.h"
#include "m_script.h"
#include "f_local.h"
#include "f_pilot.h"
#include "v_palette.h"
#include "v_text.h"
#include "v_video.h"
#include "i_input.h"
#include "i_irq.h"
#include "s_condition.h"
#include "s_sortie.h"

// Where the player goes after the debrief.
enum DebriefNext {
  kDebriefNextMissionControl = 0,
  kDebriefNextSelectPilot,
  kDebriefNextMainMenu
};

// The palette of the debrief: the campaign's, with two colours replaced. It
// exists a second time as g_campaign_palette (f_menu.c), so change both.
// (Preset 8, 6c7a.)
static PalettePreset g_debrief_palette = {
    {{{0x00, 0x00, 0x00}, {0x55, 0x55, 0x55}, {0x3b, 0x0b, 0x4f},
      {0x40, 0x65, 0xa0}, {0x65, 0x65, 0x65}, {0xa0, 0x00, 0x00},
      {0x00, 0x78, 0x00}, {0x4f, 0x13, 0x5f}, {0x7b, 0x7b, 0x7b},
      {0x5b, 0x27, 0x7f}, {0x70, 0xa0, 0xef}, {0x53, 0x53, 0xd3},
      {0xa6, 0xa6, 0xa6}, {0xd0, 0x20, 0x20}, {0x00, 0xd0, 0x00},
      {0xbc, 0xbc, 0xbc}}},
    {{0x00, 0x00, 0x00, 0x03, 0x08, 0x04, 0x02, 0x00,
      0x07, 0x08, 0x0b, 0x09, 0x07, 0x0c, 0x0a, 0x0f}},
};

// Which two colours the debrief replaces, and their values.
static const uint8_t kDebriefPaletteTargetIndices[2] = {3, 10};

static const PalettePatchEntry kDebriefPaletteEntries[2] = {
    {0x33, 0x33, 0x83, 0x01}, {0x67, 0x43, 0x8b, 0x05}};

// The flag at half-mast, shown when a career has ended: where it is in segment
// 4, and where it goes on the page.
enum {
  kHalfMastFlagOffset = 0xbab0,
  kHalfMastFlagY = 77,
  kHalfMastFlagX = 256,
  kHalfMastFlagWidthGroups = 6,
  kHalfMastFlagRows = 94
};

static const uint8_t kScoreScript[] =
    "\x56\x08" TEXT_VM_COLORS("\x05", "\x0d") "SCORE:"
    TEXT_VM_COLORS("\x06", "\x0e") "\x95";

// asm: DrawScoreLine f791..f7af -> DrawNumberNoLeadingZeros
// Draws SCORE: and the pilot's score after it.
static void DrawScoreLine(void) {
  (void)TextVmRunScriptInCurrentFont(kScoreScript);
  TextVmDrawNumberNoLeadingZeros(PilotRecordScore(&g_pilot_selection.active));
}

// asm: DebriefPaletteAndWait f7d0..f7f3 -> WaitKbOrJoystickPressedOr2min
// Shows the page just drawn, waits for the jingle to end, and then for a key.
static void DebriefPaletteAndWait(void) {
  PatchPalettePreset(&g_debrief_palette, kDebriefPaletteTargetIndices,
                     kDebriefPaletteEntries, 2);
  SelectPaletteAndFlipPage(&g_debrief_palette, 0);
  // The high word says which channels still play a sound effect. Keys are
  // ignored until none does.
  while ((uint16_t)(SfxCue(kSfxGetChannelCue, 0) >> 16) != 0) {
    // port-only: on a PC the timer interrupt ends the jingle while this
    // spins; the emulated machine runs it when the loop yields.
    IrqServicesIdle();
  }
  (void)WaitKbOrJoystickPressedOr2min();
}

// asm: SelectDebriefMusic f7af..f7d0 -> EnableJoystickPolling
// Plays the jingle for how the flight ended: 2 seconds for a crash, 11 for a
// nuclear explosion, and just over half a second otherwise. It also turns the
// joystick back on, which the start of the flight may have turned off.
static void SelectDebriefMusic(void) {
  // The crashes are events 7 to 9.
  enum {
    kCrashEventFirst = kFlightExitGroundCrash,
    kCrashEventSpan = 2
  };
  uint8_t since_crash = g_flight_exit_event - kCrashEventFirst;
  uint8_t cue = kSfxCueDebriefOther;

  if (since_crash <= kCrashEventSpan) {
    cue = kSfxCueDebriefCrashed;
  } else if (g_flight_exit_event == kFlightExitNuked) {
    cue = kSfxCueDebriefNuked;
  }
  SfxCue(kSfxSetChannelCue | cue, kSfxChannelEngine);
  EnableJoystickPolling();
}

// The lines for how a flight ended. Some start by saying that the mission was
// completed. The same ending without that uses the same line, from a little
// further in.
static const uint8_t OutcomePool[] =
    TEXT_VM_COMPLETED "BUT" TEXT_VM_NEWLINE "YOU EJECTED AND WRECKED "
    TEXT_VM_THE "PLAN\xc5" TEXT_VM_COMPLETED "BUT" TEXT_VM_NEWLINE
    TEXT_VM_YOU_WERE "FORCED TO EJEC\xd4" TEXT_VM_MISSION " NOT COMPLETE\xc4"
    TEXT_VM_COMPLETED "SUCCESSFULL\xd9" TEXT_VM_COMPLETED " BEFORE"
    TEXT_VM_NEWLINE "YOU CRASHED INTO " TEXT_VM_THE "GROUN\xc4"
    TEXT_VM_COMPLETED " BEFORE YOU CRASHE\xc4" "YOU EJECTED ONTO "
    TEXT_VM_ENEMY "GROUN\xc4" TEXT_VM_YOU_WERE "NUKE\xc4" TEXT_VM_COMPLETED
    "BUT" TEXT_VM_NEWLINE "EVIDENTLY, YOU DEFECTE\xc4" "YOU DAMAGED "
    TEXT_VM_THE "PLAN\xc5" "YOU FAILED TO TAKE OF\xc6";

// Where the line of each outcome starts in the text above. A change to the text
// moves all that follow it. The outcomes are kOutcomeEjected and those
// after it (c_campaign.h).
static const uint8_t kOutcomeChunkOffsets[16] = {
    0x05, 0x00,  //  0,  1: ejected from an undamaged aircraft
    0x28, 0x23,  //  2,  3: ejected from a damaged one
    0x38, 0x47,  //  4,  5: ended on the ground
    0x5d, 0x54,  //  6,  7: crashed into the ground
    0x7e, 0x75,  //  8,  9: flew into something
    0x89,        // 10: ejected over enemy ground
    0xa1,        // 11: nuked
    0xac, 0xa7,  // 12, 13: landed at an enemy base
    0xc3,        // 14: damaged the aircraft on landing
    0xd5};       // 15: crashed on a runway

// Its line height serves all the lines of the page.
static const uint8_t kMissionOutcomeScript[] =
    "\x18\x08" TEXT_VM_COLORS("\x05", "\x0d") TEXT_VM_LINE_HEIGHT("\x09")
    TEXT_VM_MISSION " OUTCOME:" TEXT_VM_NEWLINE
    TEXT_VM_END_COLORS("\x06", "\x0e");

// asm: ScoreAndShowMissionOutcome f588..f791
// Works out how the flight ended, adds its score, and draws the line that says
// so. The arguments and the result are those of DebriefMapOutcome.
static uint8_t DebriefScoreAndShowOutcome(const DebriefInputs *inputs,
                                          uint16_t run_score_step,
                                          uint16_t rank_index,
                                          uint8_t *out_lucky_odds) {
  uint16_t outcome = DebriefMapOutcome(
      &g_pilot_selection.active, inputs, run_score_step, rank_index,
      &g_menu_session.Smc_CurrentMissionId, out_lucky_odds);

  (void)TextVmRunScriptInProportionalFont(kMissionOutcomeScript);
  (void)TextVmRunChunk(OutcomePool + kOutcomeChunkOffsets[outcome & 0x0f]);
  TextVmDoNewline();
  return outcome;
}

static const uint8_t kKillsScript[] =
    "\x60\x0b" TEXT_VM_COLORS("\x05", "\x0d") "KILLS:\x95";

// asm: DebriefZuluAlert f34a..f397 -> none: returns kDebriefNextMainMenu up
//   through ShowZuluAlertAndStartMission, which plays the main menu score
//   (d676) and returns to the RunMainMenuAndGame loop
// The page after a Zulu Alert: the outcome, the score and the kills. Nothing
// of it is kept.
static inline enum DebriefNext DebriefZuluAlert(const DebriefInputs *inputs) {
  PilotRecord *record = &g_pilot_selection.active;
  uint16_t kills;
  uint16_t kills_x;
  uint16_t kills_y;
  uint8_t lucky_odds;

  SelectDebriefMusic();
  // The page shows the pilot's own rank, but scores by that of a captain.
  record->rank = inputs->selected_rank;
  DrawPageFrameWithPilotId();
  (void)DebriefScoreAndShowOutcome(inputs, 1, 1, &lucky_odds);
  (void)TextVmRunScriptInCurrentFont(kKillsScript);
  kills_x = g_text.cursor_x;
  kills_y = g_text.cursor_y;
  kills = record->aircraft_kills;
  DebriefAddKillScore(record, kills);
  DrawScoreLine();
  // The number of kills goes after its label, now that the score has it in.
  g_text.cursor_x = kills_x;
  g_text.cursor_y = kills_y;
  TextVmDrawNumberNoLeadingZeros(kills);
  DebriefPaletteAndWait();
  // The pilot's own record, with the score and the kills from before.
  LoadCurrentPilotFromLog();
  IrqServicesReleaseVoiceTick();  // music again, which the flight had stopped
  return kDebriefNextMainMenu;
}

static const uint8_t kNotCapturedChunk[] =
    "FORTUNATELY " TEXT_VM_YOU_WERE "NOT CAPTURED" TEXT_VM_END_NEWLINE;

static const uint8_t kMissingInActionChunk[] =
    "MISSING IN ACTION" TEXT_VM_END_NEWLINE;

static const uint8_t kKilledInActionChunk[] =
    "KILLED IN ACTION" TEXT_VM_END_NEWLINE;

static const uint8_t kNotKilledChunk[] =
    "FORTUNATELY " TEXT_VM_YOU_WERE "NOT KILLED" TEXT_VM_END_NEWLINE;

static const uint8_t kCivilianCentresChunk[] =
    "YOU MUST NOT DESTROY CIVILIAN CENTRES OR" TEXT_VM_NEWLINE
    "OUR OWN DEFENCES!\x95";

static const uint8_t kCourtMartialChunk[] =
    "COURT MARTIAL!" TEXT_VM_END_NEWLINE;

static const uint8_t kServiceFileTerminatedChunk[] =
    "SERVICE FILE IS NOW TERMINATED\xa1";

static const uint8_t kAwardsScript[] =
    "\x68\x08" TEXT_VM_COLORS("\x05", "\x0d") "AWARDS\xba";

// Takes `cost` off a pilot's service or survival points. Returns 0 if there
// were not that many, which ends the career.
static uint8_t SpendPoints(uint8_t *points, uint8_t cost) {
  uint8_t enough = *points >= cost;

  *points -= cost;
  return enough;
}

// asm: DebriefCampaignMission f397..f588 -> none: returns kDebriefNext*; the
//   flight wrapper hands it up to the MissionControlPage loop, which also
//   takes the pilot selection fork (f578..f57b)
// The page after a campaign mission. This is where a flight has its
// consequences for the pilot. A completed mission that ended with a landing
// earns a service point and a survival point. Mishaps cost:
//
//                                             service   survival
//   ejected from an undamaged aircraft           5          -
//     the same, with the mission completed       7          -
//   ejected over enemy ground, with luck         2          3
//                              without           8         10
//   crashed                                      -          7
//   caught in a nuclear explosion                -        100
//   landing fault, or crash on a runway          4          -
//
// Doing more damage to civilians and friends than to the enemy costs another
// 5 + rank / 2 service points.
//
// Survival points below 0 mean death. Service points below 0 mean a court
// martial, and so does landing at an enemy base. Over enemy ground, either
// below 0 means missing in action. Exactly 0 is still safe. A new pilot
// starts with 8 and 6, so a crash on the first mission kills.
static enum DebriefNext DebriefCampaignMission(const DebriefInputs *inputs) {
  PilotRecord *record = &g_pilot_selection.active;
  uint8_t outcome;
  uint8_t penalty = 0;            // in service points
  uint8_t status = kPilotActive;  // or why the career is over
  uint8_t lucky_odds = 0;
  uint8_t lucky;

  SelectDebriefMusic();
  if ((inputs->player_state_flags & kPlayerStateMissionComplete) != 0) {
    g_menu_session.mission_state[inputs->mission_id - 1] |=
        kMissionStateCompleted;
    if (g_flight_exit_event == kFlightExitEndedOnGround) {
      DebriefApplyMissionCompleteCounters(record);
    }
  }
  // If that was the campaign's last mission, its closing page comes first.
  (void)TryShowTheatreMilestonePage(g_menu_session.mission_state);
  DrawPageFrameWithPilotId();
  // Without a completed mission a flight scores nothing, whatever it hit.
  outcome = DebriefScoreAndShowOutcome(
      inputs,
      (uint8_t)((inputs->player_state_flags & kPlayerStateMissionComplete) !=
                0),
      record->rank, &lucky_odds);

  switch (outcome) {
    case kOutcomeEjected:
      penalty = 5;
      break;
    case kOutcomeEjected + 1:  // mission completed
      penalty = 7;
      break;
    case kOutcomeEjectedOverEnemy:
      // The pilot is lucky that many times in 256.
      lucky = (uint8_t)Random() + (uint16_t)lucky_odds > 0xff;
      // The survival points are not touched if the service points ran out.
      if (SpendPoints(&record->service_points, lucky ? 2 : 8) &&
          SpendPoints(&record->survival_points, lucky ? 3 : 10)) {
        (void)TextVmRunChunk(kNotCapturedChunk);
      } else {
        (void)TextVmRunChunk(kMissingInActionChunk);
        status = kPilotMissing;
      }
      break;
    case kOutcomeCrashed:
    case kOutcomeCrashed + 1:
    case kOutcomeCollided:
    case kOutcomeCollided + 1:
    case kOutcomeNuked:
      // 100 is more than anyone has.
      if (SpendPoints(&record->survival_points,
                      outcome == kOutcomeNuked ? 100 : 7)) {
        (void)TextVmRunChunk(kNotKilledChunk);
      } else {
        record->awards |= 1;  // the Purple Heart
        (void)TextVmRunChunk(kKilledInActionChunk);
        status = kPilotKilled;
      }
      break;
    case kOutcomeLandedAtEnemyBase:
    case kOutcomeLandedAtEnemyBase + 1:
      status = kPilotCourtMartial;
      break;
    case kOutcomeLandingFault:
    case kOutcomeCrashedOnRunway:
      penalty = 4;
      break;
  }
  if (status == kPilotActive) {
    if (inputs->mission_score_delta < 0) {
      penalty += (record->rank >> 1) + 5;
      (void)TextVmRunChunk(kCivilianCentresChunk);
    }
    if (!SpendPoints(&record->service_points, penalty)) {
      (void)TextVmRunChunk(kCourtMartialChunk);
      status = kPilotCourtMartial;
    }
  }
  if (status != kPilotActive) {
    record->status = status;
    (void)TextVmRunChunk(kServiceFileTerminatedChunk);
    MenuBindBlit(Seg4At(0));
    MenuBlitVia(Blit, kHalfMastFlagOffset, kHalfMastFlagY, kHalfMastFlagX,
                kHalfMastFlagWidthGroups, kHalfMastFlagRows);
  }

  DrawScoreLine();
  DrawAwardNames(0xff, 16, 113);
  (void)TextVmRunScriptInCurrentFont(kAwardsScript);
  // The Top Guns row takes over the pilot's status, so that must be set by now.
  // These calls write to the log in memory. The file is written only when the
  // player quits.
  PilotLogInsertTopGun(record, record->rank);
  SaveActivePilotRecord();
  PilotLogSaveMissionBits(g_menu_session.mission_state);
  DebriefPaletteAndWait();
  IrqServicesReleaseVoiceTick();  // music again, which the flight had stopped
  if (record->status == kPilotActive) {
    Sfx(kSfxPlayScore | kSfxScoreMissionControl);
    return kDebriefNextMissionControl;
  }
  Sfx(kSfxPlayScore | kSfxScoreTitleTheme);
  return kDebriefNextSelectPilot;
}

// asm: LoadMissionAndFly f273..f2b0
// Shows the debrief that goes with the mission.
static inline enum DebriefNext DebriefRun(const DebriefInputs *inputs) {
  if (inputs->mission_id == kMissionZuluAlert) {
    return DebriefZuluAlert(inputs);
  }
  if (inputs->mission_id >= kMissionHeadToHead) {
    // Never the case: head to head has no debrief (HandleHeadToHeadExit,
    // a_fly.c).
    return kDebriefNextMainMenu;
  }
  return DebriefCampaignMission(inputs);
}

void RunDebrief(MissionFlightResult *result) {
  DebriefInputs *inputs = &result->debrief;
  enum DebriefNext next;

  LoadCurrentMissionState(g_menu_session.mission_state);
  inputs->mission_id = g_menu_session.Smc_CurrentMissionId;
  inputs->theatre = g_menu_session.CurrentTheatreIndex;
  inputs->selected_rank = g_pilot_selection.selected_rank;
  next = DebriefRun(inputs);
  // MissionControlPage, which started the flight, acts on this.
  g_menu_session.debrief_requires_pilot_selection =
      next == kDebriefNextSelectPilot;
}
