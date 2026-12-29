// a_fly.c: The flight (a_fly.h): loading a mission's scene, putting the player
// at the start, the frame loop, the flight keys, and what happens when a flight
// ends.
//
// LoadMissionScene and InitializePlayerFlight set a flight up,
// RunInteractiveFrames is the loop, and RunFlight calls all three. What a key
// does is found from KeyActionTable. The calls to Profile functions are for the
// profile switches only (a_profile.h).

#include "a_fly.h"

#include <string.h>

#include "a_catalogue.h"
#include "c_campaign.h"
#include "c_pilot.h"
#include "cockpit.h"
#include "f_menu.h"
#include "m_math.h"
#include "retal.h"
#include "m_segments.h"
#include "m_sfx.h"
#include "m_script.h"
#include "m_value.h"
#include "r_frame.h"
#include "v_palette.h"
#include "r_render3d.h"
#include "v_text.h"
#include "v_video.h"
#include "r_view.h"
#include "i_input.h"
#include "i_dos.h"
#include "i_irq.h"
#include "i_video.h"
#include "resource.h"
#include "s_armament.h"
#include "s_combat.h"
#include "s_condition.h"
#include "s_link.h"
#include "s_mission.h"
#include "s_objects.h"
#include "s_panelmsg.h"
#include "s_player.h"
#include "s_sortie.h"

// The other resources that a flight loads and where some of them go.
enum {
  kCockpitPanelArtResource = 8,
  kMfdAssetSheetResource = 9,
  kHeadingArtResource = 11,
  kHeadingArtTailResource = 12,
  kMfdAssetSheetOffset = 0xc380,
  // The sprite bank is two resources, the first at 0 and the second at
  // kSpriteBankSplitOffset. Loading adds a mask to the sprites, which makes
  // them 5/4 as long, and the offset is the one before that.
  kSpriteBankLowResource = 13,
  kSpriteBankHighResource = 14,
  kSpriteBankSplitOffset = 0x3ea8,
  kFuelPodCount = 0
};

enum Status {
  kOk = 0,
  kUnsupportedVideo = 10
};

FlightSessionOptions g_flight_session;
// The flight in progress: what was asked for, where its result goes, its
// palette, and the phase and state of the war as it started.
static const MissionLaunchRequest *g_mission_request;
static MissionFlightResult *g_mission_result;
static const PalettePreset *g_mission_palette;
static uint8_t g_campaign_phase;
static uint8_t g_war_outcome;
// Head to head: the tick of the next explosion on the opponent's aircraft,
// which keeps bursting once it has been hit.
static uint16_t g_peer_smoke_tick;

// The message that opens each life, by the aircraft the player has left after
// this one, 0 to 4. A flight outside head to head always has 4.
static const uint8_t kLivesMessageSlots[5] = {
    kPanelMessageLastLife, kPanelMessageGetBackInTheSky,
    kPanelMessageGetBackInTheSky, kPanelMessageGetBackInTheSky,
    kPanelMessageScramble};

static void InitializePlayerFlight(uint8_t restart);
static void InvalidatePanelPageCaches(void);

// Here and not at the top, because it calls the two functions above.
#include "a_profile.h"

// The flight's palette in each theatre. Only the three colours of the ground
// differ, 3, 8 and 11, with the EGA colours that stand for 8 and 11. The
// original has one palette and patches those entries. Here the four results are
// stored whole, so a change to any other colour has to be made four times.
// (PalettePreset1Rgb, 6aba, and TheatreEnvironmentPaletteRows, 4526.)
static const PalettePreset kMissionPalettes[4] = {
    // Arizona.
    {{{{0x00, 0x00, 0x00}, {0x4f, 0x4f, 0x4f}, {0x60, 0x60, 0x60},
       {0x90, 0x5c, 0x40}, {0x8a, 0x5a, 0x45}, {0x35, 0x95, 0x00},
       {0x60, 0x8a, 0xaa}, {0x80, 0x80, 0x80}, {0xac, 0x74, 0x4c},
       {0xa5, 0x80, 0x60}, {0xcf, 0x00, 0x00}, {0xc0, 0x98, 0x6c},
       {0xa0, 0xa0, 0xa0}, {0xa5, 0xba, 0xdf}, {0xd5, 0xbf, 0xa0},
       {0xfa, 0xfa, 0xfa}}},
     {{0x00, 0x08, 0x08, 0x08, 0x04, 0x0a, 0x03, 0x07, 0x06, 0x06,
       0x0c, 0x07, 0x07, 0x0b, 0x0e, 0x0f}}},
    // Pacific.
    {{{{0x00, 0x00, 0x00}, {0x4f, 0x4f, 0x4f}, {0x60, 0x60, 0x60},
       {0x65, 0x80, 0x40}, {0x8a, 0x5a, 0x45}, {0x35, 0x95, 0x00},
       {0x60, 0x8a, 0xaa}, {0x80, 0x80, 0x80}, {0x70, 0xaa, 0x5a},
       {0xa5, 0x80, 0x60}, {0xcf, 0x00, 0x00}, {0x20, 0x98, 0xca},
       {0xa0, 0xa0, 0xa0}, {0xa5, 0xba, 0xdf}, {0xd5, 0xbf, 0xa0},
       {0xfa, 0xfa, 0xfa}}},
     {{0x00, 0x08, 0x08, 0x08, 0x04, 0x0a, 0x03, 0x07, 0x02, 0x06,
       0x0c, 0x03, 0x07, 0x0b, 0x0e, 0x0f}}},
    // Middle East.
    {{{{0x00, 0x00, 0x00}, {0x4f, 0x4f, 0x4f}, {0x60, 0x60, 0x60},
       {0x84, 0x68, 0x58}, {0x8a, 0x5a, 0x45}, {0x35, 0x95, 0x00},
       {0x60, 0x8a, 0xaa}, {0x80, 0x80, 0x80}, {0xa0, 0x80, 0x64},
       {0xa5, 0x80, 0x60}, {0xcf, 0x00, 0x00}, {0xb4, 0x98, 0x78},
       {0xa0, 0xa0, 0xa0}, {0xa5, 0xba, 0xdf}, {0xd5, 0xbf, 0xa0},
       {0xfa, 0xfa, 0xfa}}},
     {{0x00, 0x08, 0x08, 0x08, 0x04, 0x0a, 0x03, 0x07, 0x06, 0x06,
       0x0c, 0x07, 0x07, 0x0b, 0x0e, 0x0f}}},
    // Europe.
    {{{{0x00, 0x00, 0x00}, {0x4f, 0x4f, 0x4f}, {0x60, 0x60, 0x60},
       {0x64, 0x74, 0x3c}, {0x8a, 0x5a, 0x45}, {0x35, 0x95, 0x00},
       {0x60, 0x8a, 0xaa}, {0x80, 0x80, 0x80}, {0x74, 0x88, 0x34},
       {0xa5, 0x80, 0x60}, {0xcf, 0x00, 0x00}, {0x7c, 0xa0, 0x3c},
       {0xa0, 0xa0, 0xa0}, {0xa5, 0xba, 0xdf}, {0xd5, 0xbf, 0xa0},
       {0xfa, 0xfa, 0xfa}}},
     {{0x00, 0x08, 0x08, 0x08, 0x04, 0x0a, 0x03, 0x07, 0x02, 0x06,
       0x0c, 0x0a, 0x07, 0x0b, 0x0e, 0x0f}}},
};

// Loads a resource to an offset in a segment; *image_end is where it ends.
static inline void LoadResourceAt(uint16_t selector, uint8_t *segment_base,
                                  uint16_t load_offset, uint16_t *image_end) {
  ReadResourceFromRetalFile(selector, segment_base, load_offset, image_end);
}

// Loads a resource to the start of a segment.
static void LoadResource(uint16_t selector, uint8_t *destination,
                         uint16_t *length) {
  LoadResourceAt(selector, destination, 0, length);
}

// asm: LoadMissionAndFly eccc..efb7
// Loads what the mission's flight needs, and builds the scene from it: the
// cockpit's art, the theatre's map, the sprites and the mission's objects. The
// flight's clock starts here.
static void LoadMissionScene(void) {
  SceneLoadInputs inputs = {0};
  CampaignPosition battle_site;
  const TankBattleSite *site;
  uint16_t cockpit_panel_art_length;
  uint16_t mfd_asset_sheet_end;
  uint16_t mfd_map_length;
  uint16_t heading_art_head_end;
  uint16_t heading_art_length;
  uint16_t sprite_low_end;
  uint16_t sprite_high_end;
  uint16_t theatre = g_current_theatre;
  uint8_t mission_id = g_current_mission_id;
  uint16_t pilot_rank = g_current_pilot_rank;

  // A joystick keeps the centre it was given. One whose centre was reset, by
  // the J key for example, takes the stick's present position.
  SetMissingJoystickCentres(g_joystick.AxisMask);
  g_frame_delta = 2 << 8;
  // Where the war has put the tank battle. This must be known before the scene
  // is loaded, because each tank is moved by it as it is created. The origin,
  // where there is no battle, moves nothing.
  site = LookupTankBattleSite(theatre, g_campaign_phase, g_war_outcome);
  battle_site.x = site != 0 ? site->site_x : 0;
  battle_site.z = site != 0 ? site->site_z : 0;
  g_mission_palette = &kMissionPalettes[theatre];
  LoadResource(kCockpitPanelArtResource, Seg4At(0), &cockpit_panel_art_length);
  LoadResourceAt(kMfdAssetSheetResource, Seg4At(0), kMfdAssetSheetOffset,
                 &mfd_asset_sheet_end);
  LoadResource((kTopoMapResourceBase + theatre), Seg7At(0), &mfd_map_length);
  LoadResource(kHeadingArtResource, Seg5At(0), &heading_art_head_end);
  LoadResourceAt(kHeadingArtTailResource, Seg5At(0), heading_art_head_end,
                 &heading_art_length);
  // The mission's objects. Nothing reads where they end, so the variable is
  // used again for the sprites below.
  LoadResource((kInstanceStreamResourceBase + theatre),
               Seg3At(kTheatreInstanceStreamBufferOffset), &sprite_low_end);
  // The sprite bank. Each resource grows to 5/4 of its size as it loads,
  // counted from the start of the segment, so the second one ends up just
  // behind the first. Every sprite's descriptor counts on that place. Load the
  // second one first: before it grows it lies where the first one's sprites are
  // going to be.
  LoadResourceAt(kSpriteBankHighResource, Seg6At(0), kSpriteBankSplitOffset,
                 &sprite_high_end);
  LoadResourceAt(kSpriteBankLowResource, Seg6At(0), 0, &sprite_low_end);
  inputs.dispatch = &kMissionObjectDispatch;
  // Zulu Alert has no objects of its own in the resource. The scene load makes
  // its 23 MiGs and adds them to the theatre's ground and fixed objects.
  inputs.mission_id = mission_id;
  inputs.include_variant = 1;
  inputs.variant_section =
      mission_id == kMissionZuluAlert
          ? 0
          : CampaignMissionVariantSection(theatre, mission_id);
  inputs.pilot_rank = pilot_rank;
  inputs.battle_site_offset_x = battle_site.x;
  inputs.battle_site_offset_z = battle_site.z;
  // The clock starts at 0. Do this before the scene loads, because its objects
  // are timed from it. A time left over from the last flight would lie far in
  // the future, so the next packet of head to head is due at once.
  IrqServicesResetGameTick();
  g_head_to_head.packet_send_deadline = 0;
  // The tick that the length of a frame is measured from.
  g_display.LastFrameTick = 0;
  // No music in flight. A debrief allows it again. Nothing does after head to
  // head, so the menus then stay silent until the program is started again.
  IrqServicesInhibitVoiceTick();
  SceneInitialize();
  SceneLoad(&inputs);
  FloppyMotorOff();
  SceneRenderInitialize();
  // The colour of the HUD, white or black, as the pilot last chose it with the
  // I key.
  g_cockpit.hud_color = g_pilot_log.layout.hud_color_mask;
  // Every MFD starts with its first display. InitializePlayerFlight does the
  // same again for each new life of head to head.
  g_mfd_panels[kMfdLeft].mode = 1;
  g_mfd_panels[kMfdCenter].mode = 1;
  g_mfd_panels[kMfdRight].mode = 1;
}

// asm: ResetControlInputHistory f7f3..f80e
// Forgets what the controls did before now. A movement of the mouse made before
// the flight, or during a pause, is then not taken for one frame's, and the
// averages of the joystick and the keys start from 0.
static void ResetControlInputHistory(void) {
  InputState *input = &g_input_state;

  g_flight_controls.mouse_y_previous = input->MouseY;
  g_flight_controls.mouse_x_previous = input->MouseX;
  g_flight_controls.roll_axis_previous = 0;
  g_flight_controls.pitch_axis_previous = 0;
  g_flight_controls.roll_target_previous = 0;
  g_flight_controls.pitch_target_previous = 0;
}

// asm: CullAndSortScene 343e..357b
// asm: LoadMissionAndFly eccc..efb7
// Puts the player at the start of a flight, undamaged and with the controls and
// the cockpit reset. That is on the ground at the base, or in the air for Zulu
// Alert. What the player gets depends on the kind of flight, which the
// mission's number tells:
//
//             campaign         Zulu Alert (98)     head to head (99)
//   fuel      4 loads + pods   4 loads             4 loads
//   missiles  as chosen *      unlimited           unlimited
//   cannon    1760 rounds *    unlimited           none
//   clouds    drift            drift               stand still
//
//   * unlimited for a pilot of rank 0, or with the cheat on
//
// The first call of a flight also makes the projectile pools and, head to head,
// the opponent, and sets the lives to 4. A nonzero `restart` is head to head's
// next life. It keeps the scene, the pools and the match, and three of the
// player's state flags.
static void InitializePlayerFlight(uint8_t restart) {
  ArmamentLoadout loadout;
  const ArmamentLoadout *selected_loadout = &loadout;
  AirbasePosition airfield = {0, 0};
  uint8_t mission_id = g_current_mission_id;
  uint8_t pilot_rank = g_current_pilot_rank;
  uint16_t aircraft = 0;
  uint8_t finite_ammo = 0;
  uint8_t fuel_pod_count = kFuelPodCount;
  uint16_t cannon_ammo_tens = 176;
  uint8_t selected_weapon = kWeaponSlotCannon;
  uint8_t kept_state_flags = 0;
  uint16_t index;

  memset(&g_view, 0, sizeof(g_view));
  // The flight starts 100 units (400 feet) south of the base's reference point.
  // Zulu Alert starts over the middle of the map.
  aircraft = g_mission_request->aircraft;
  if (mission_id != kMissionZuluAlert) {
    airfield = SortieAirbasePosition(g_mission_request->theatre,
                                     g_mission_request->base_index);
    airfield.z = SubI16(airfield.z, 100);
  }
  if (mission_id < kMissionZuluAlert) {
    fuel_pod_count =
        g_mission_request->loadout->weapon_counts[kArmamentPodOrCannonSlot];
  }
  finite_ammo = IsAmmoLimited(mission_id, pilot_rank);
  if (finite_ammo) {
    selected_loadout = g_mission_request->loadout;
  } else {
    ClearLoadout(&loadout);
    for (index = 0; index < kArmamentPodOrCannonSlot; ++index) {
      loadout.weapon_counts[index] = 99;
    }
  }
  // Head to head has no cannon, so it starts with the first missile selected.
  if (IS_HEAD_TO_HEAD(mission_id)) {
    cannon_ammo_tens = 0;
    selected_weapon = 0;
  }
  if (!restart) {
    // The opponent flies the other type of aircraft, and is the only Entity in
    // the group of the enemy fighters. The packets from the link move it.
    if (IS_HEAD_TO_HEAD(mission_id)) {
      (void)SceneAllocatePeerAircraft(
          g_scene.aircraft_models[(aircraft ^ 4) >> 2].body.offset);
    }
    CombatInitialize(selected_loadout, finite_ammo, cannon_ammo_tens,
                     mission_id, g_mission_request->comms_baud_rate_index);
    // Four more aircraft for each player after the first one.
    PanelMessagePool[kLivesDigitChar] = '4';
    PanelMessagePool[kPeerLivesDigitChar] = '4';
    g_head_to_head.peer_stealth_state = 0;
  } else {
    // What earlier aircraft have achieved still counts.
    kept_state_flags = g_flight.player_state_flags &
                       (kPlayerStateOutOfWarZone | kPlayerStateMissionComplete |
                        kPlayerStateOnRunway);
    CombatRestart(selected_loadout, finite_ammo, cannon_ammo_tens);
    // As LoadMissionScene does for the first life.
    g_mfd_panels[kMfdLeft].mode = 1;
    g_mfd_panels[kMfdCenter].mode = 1;
    g_mfd_panels[kMfdRight].mode = 1;
  }
  g_combat.selected_weapon = selected_weapon;
  // No decoy left to report to the opponent.
  g_head_to_head.pending_decoy_command = 0;
  FlightExitReset();
  g_event_cue_gate_open = kSfxGateOpen;
  g_player_alive_flag = 1;
  FlightModelInitialize(airfield.x, airfield.z, mission_id, fuel_pod_count,
                        aircraft);
  g_flight.player_state_flags |= kept_state_flags;
  FlightControlInitialize();
  ResetControlInputHistory();
  CockpitResetRadarRange();
  CockpitResetMfdPageMasks();
  // The clouds drift at two random speeds, 40 to 295 units of 1/256 a tick, and
  // twice that outside the Pacific (theatre 1). One random number gives both.
  // Head to head the clouds stand still, and no number is drawn.
  g_scene_render.cloud_drift_x_rate = 0;
  g_scene_render.cloud_drift_z_rate = 0;
  if (!IS_HEAD_TO_HEAD(mission_id)) {
    uint16_t random = Random();
    uint16_t doubling = g_current_theatre != 1;

    g_scene_render.cloud_drift_x_rate = (((random & 0x00ff) + 40) << doubling);
    g_scene_render.cloud_drift_z_rate = (((random >> 8) + 40) << doubling);
  }
  // Start in the cockpit view, with the panel drawn on every page. The record
  // of the pages it is on is the display's, and would otherwise be left from
  // the last flight.
  g_view.mode = kViewModeCockpit;
  InvalidatePanelPageCaches();
  g_scene_render.cloud_drift_x = 0;
  g_scene_render.cloud_drift_z = 0;
}

// What a flight key does. To add an action, add its routine at the same place
// in kKeyHandlers.
//
// The order has a meaning: once the pilot has ejected, only the actions from
// kKeyEject on still work, so moving one across that line changes when it
// works.
enum KeyAction {
  kKeyNone,
  kKeySetJoystickState,        // K: joystick off
  kKeyFire,                    // Space
  kKeyChaff,                   // C
  kKeyFlare,                   // V
  kKeyChangeTargetLock,        // T
  kKeyViewBehindMissile,       // 0, as F12
  kKeyViewCockpitRearNoPanel,  // 9, as F11
  kKeyCycleMfdLeft,            // 1
  kKeyCycleMfdCenter,          // 2
  kKeyCycleMfdRight,           // 3
  kKeyThrottleUpSmall,         // =
  kKeyThrottleUpLarge,         // +
  kKeyThrottleDownSmall,       // -
  kKeyThrottleDownLarge,       // _
  kKeyCycleWeapon,             // Enter
  kKeyClearTargetLock,         // Backspace
  kKeyToggleAutopilot,         // A
  kKeyToggleBrakes,            // B
  kKeyToggleFlaps,             // F
  kKeyToggleLandingGear,       // G
  kKeyToggleHud,               // H
  kKeyToggleEcm,               // E
  kKeySetLevelWings,           // L
  kKeyToggleMfds,              // M
  kKeyCycleRadarRange,         // R
  kKeyToggleStealth,           // S
  kKeyEngageSupercruise,       // Z
  kKeyZoomIn,                  // PgUp
  kKeyZoomOut,                 // PgDn
  kKeyEject,                   // Esc; from here on, also under the parachute
  kKeyCycleSoundMode,          // Q
  kKeyCycleDetailLevel,        // D
  kKeyPause,                   // P
  kKeyToggleControlDamping,    // .
  kKeyToggleGroundGrid,        // X
  kKeyToggleHudColor,          // I
  kKeyRecalibrateJoystick      // J: joystick on, centred where it now is
};

// asm: KeyActionTable a0bb..a17c
// The action of each key code from 0 to 0x5f. Letters are turned to upper case
// before the table is read, so 0x41 to 0x5a stand for both.
static const uint8_t KeyActionTable[0x60] = {
    0, 0, 0,
    kKeyZoomOut,                  // 0x03  PgDn, Ctrl+C
    0, 0, 0, 0,
    kKeyClearTargetLock,          // 0x08  Backspace
    0, 0, 0, 0,
    kKeyCycleWeapon,              // 0x0d  Enter
    0, 0, 0,
    kKeyEject,                    // 0x11  Esc, Ctrl+Q
    kKeyZoomIn,                   // 0x12  PgUp, Ctrl+R
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    kKeyFire,                     // 0x20  Space
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    kKeyThrottleUpLarge,          // 0x2b  +
    0,
    kKeyThrottleDownSmall,        // 0x2d  -
    kKeyToggleControlDamping,     // 0x2e  .
    0,
    kKeyViewBehindMissile,        // 0x30  0
    kKeyCycleMfdLeft,             // 0x31  1
    kKeyCycleMfdCenter,           // 0x32  2
    kKeyCycleMfdRight,            // 0x33  3
    0, 0, 0, 0, 0,
    kKeyViewCockpitRearNoPanel,   // 0x39  9
    0, 0, 0,
    kKeyThrottleUpSmall,          // 0x3d  =
    0, 0, 0,
    kKeyToggleAutopilot,          // 0x41  A
    kKeyToggleBrakes,             // 0x42  B
    kKeyChaff,                    // 0x43  C
    kKeyCycleDetailLevel,         // 0x44  D
    kKeyToggleEcm,                // 0x45  E
    kKeyToggleFlaps,              // 0x46  F
    kKeyToggleLandingGear,        // 0x47  G
    kKeyToggleHud,                // 0x48  H
    kKeyToggleHudColor,           // 0x49  I
    kKeyRecalibrateJoystick,      // 0x4a  J
    kKeySetJoystickState,         // 0x4b  K
    kKeySetLevelWings,            // 0x4c  L
    kKeyToggleMfds,               // 0x4d  M
    0, 0,
    kKeyPause,                    // 0x50  P
    kKeyCycleSoundMode,           // 0x51  Q
    kKeyCycleRadarRange,          // 0x52  R
    kKeyToggleStealth,            // 0x53  S
    kKeyChangeTargetLock,         // 0x54  T
    0,
    kKeyFlare,                    // 0x56  V
    0,
    kKeyToggleGroundGrid,         // 0x58  X
    0,
    kKeyEngageSupercruise,        // 0x5a  Z
    0, 0, 0, 0,
    kKeyThrottleDownLarge         // 0x5f  _
};

// The mouse and joystick buttons as they were on the last frame, the mouse in
// bits 0 to 2 and the joystick in bits 4 to 7.
static uint8_t g_prev_input_buttons;
static uint8_t g_input_edge_bind_key_code = kKeyEnter;

// Whether the left Ctrl key is down.
static inline uint8_t CtrlHeld(void) {
  return KEY_IS_DOWN(&g_input_state, kScancodeCtrl);
}

// Whether Alt is down.
static inline uint8_t AltHeld(void) {
  return KEY_IS_DOWN(&g_input_state, kScancodeAlt);
}

// Has the panel and the three MFDs drawn afresh on every page.
// (InvalidatePanelPageCaches, a70e.)
static void InvalidatePanelPageCaches(void) {
  ViewClearPanelArtPageMask();
  CockpitResetMfdPageMasks();
}

// asm: HandleFlightInput 9dcb..9de9
// A view key, kKeyF1 to kKeyF12. It always clicks. A change of view has the
// panel drawn afresh.
static void ApplyViewKey(uint16_t key) {
  uint8_t previous_view_mode = g_view.mode;

  PlayKeyClick();
  if (ViewApplyKey(key) && previous_view_mode != g_view.mode) {
    InvalidatePanelPageCaches();
  }
}

// asm: WaitKbOrJoystickPressedOr2min e45c..e45f
//   -> WaitKbOrJoystickNonSticky
// asm: WaitKbOrJoystickNonSticky e45f..e49f
// Waits, while the game is paused, for a joystick button, a key or a mouse
// button. The result is that of WaitKbOrJoystickNonSticky (f_menu.h). Every key
// and button must first be up, and a mouse click already seen is forgotten.
// Each time round draws a random number, so the length of a pause changes what
// happens after it.
//
// The g-strain needs care. In the original it builds in the timer interrupt, on
// every odd tick. A pause stops the clock on whatever tick it had, so on an odd
// one the strain goes on building, or fading, all the time. Here it is counted
// from the timer interrupts, five to a tick, and made good when the pause ends.
static inline uint16_t WaitPausedInput(void) {
  InputState *input = &g_input_state;
  TimerState timer;
  uint16_t last_interrupt;
  uint16_t interrupts = 0;
  uint16_t pressed;

  do {
    while (KeyboardAnyKeyPressed(input)) {
    }
    input->KbLastScancodeLatch = KEYBOARD_NO_KEY;
    ReadGameportInput();
  } while ((input->JoystickButtonState & 0x0f) != 0);
  input->MouseButtonState = 0;
  IrqServicesSnapshotTimer(&timer);
  last_interrupt = timer.interrupt_count;
  for (;;) {
    (void)Random();
    ReadGameportInput();
    pressed = input->JoystickButtonState & 0x0f;
    if (pressed != 0) {
      break;
    }
    pressed = IrqServicesReadKeyboardInput();
    if (pressed != KEYBOARD_NO_KEY) {
      pressed |= kInputFromKeyboard;
      break;
    }
    pressed = input->MouseButtonState & 7;
    if (pressed != 0) {
      pressed |= kInputFromMouse;
      break;
    }
    IrqServicesSnapshotTimer(&timer);
    interrupts += (timer.interrupt_count - last_interrupt);
    last_interrupt = timer.interrupt_count;
    // Two hundred steps take the strain from full one way to full the other, so
    // more would change nothing.
    if (interrupts > 5 * 200) {
      interrupts = 5 * 200;
    }
  }
  if ((timer.GameTickLow & 1) != 0) {
    for (interrupts /= 5; interrupts != 0; --interrupts) {
      FlightModelIntegrateGStrain();
    }
  }
  return pressed;
}

// asm: KeyPause a06b..a09d
// The pause key, which head to head does not have. The clock and the sound stop
// until something is pressed. A lower-case P instead blanks the screen, on all
// three pages, and the pause goes on.
//
// An original bug: afterwards the sound is on, even for a player who had chosen
// silence with the sound key.
static void KeyPause(void) {
  if (IS_HEAD_TO_HEAD(g_current_mission_id)) {
    return;
  }
  IrqServicesSetGameTickStep(0);
  Sfx(kSfxEnableSound | kSfxSoundOff);
  while (WaitPausedInput() == (kInputFromKeyboard | 'p')) {
    ClearAllVideoPages();
    InvalidatePanelPageCaches();
  }
  ResetControlInputHistory();
  Sfx(kSfxEnableSound | kSfxSoundOn);
  IrqServicesSetGameTickStep(1);
}

// asm: KeyZoomIn 9f85..9fb9
// The zoom keys. They move the camera of the outside views by `step`, which is
// 20 units (80 feet), between 140 and 1000 units (560 to 4000 feet) from the
// aircraft. In the satellite view the step is eight times that, between 600 and
// 6000 units (2400 to 24,000 feet) above it. A step that would leave the range
// is not taken.
static void AdjustCamZoom(int16_t step) {
  uint16_t *zoom = &g_external_cam_distance;
  uint16_t minimum = 140;
  uint16_t maximum = 1000;
  uint16_t value;

  if (g_view.mode == kViewModeSatellite) {
    zoom = &g_satellite_cam_height;
    minimum = 600;
    maximum = 6000;
    step = (uint16_t)step << 3;
  }
  value = *zoom + (uint16_t)step;
  if (value >= minimum && value < maximum) {
    *zoom = value;
  }
}

// asm: KeyCycleSoundMode a039..a040
// The sound key: all sounds, effects only, silent, and round again. The mode is
// the top two bits of the pilot log's flight options, which go 0x40, 0, 0x80.
// Subtracting once more after a borrow skips 0xc0, and leaves the other bits of
// the byte alone.
static void KeyCycleSoundMode(void) {
  uint8_t *options = &g_pilot_log.layout.flight_options;
  uint8_t borrow;

  do {
    borrow = *options < kSoundModeAllSounds;
    *options = *options - kSoundModeAllSounds;
  } while (borrow);
  ApplySoundModeFromOptions();
}

// asm: ApplySoundModeFromOptions a040..a04e
void ApplySoundModeFromOptions(void) {
  Sfx(kSfxEnableSound |
      (g_pilot_log.layout.flight_options < kSoundModeSilent ? kSfxSoundOn
                                                            : kSfxSoundOff));
}

// asm: KeyCycleDetailLevel a04e..a06b
// The detail key, D. This is the one place that sets how much of the world is
// drawn, and it sets two things. To change a detail level, change both here,
// and their values for full detail in r_render3d.c too, where the program
// starts.
//
//   g_scene_cull_range_hi  how far away objects are drawn: 40, 30 or 20, in
//                          units of 256. That is 7.8, 5.8 or 3.9 miles, and
//                          more the higher the aircraft flies (r_frame.c).
//   g_lod_depth_halve      how soon models lose their detail. It is 1 at full
//                          detail only: a model then counts as half as far
//                          away as it is (GeometrySelectLod, r_render3d.c).
static inline void KeyCycleDetailLevel(void) {
  uint8_t range_hi = g_scene_cull_range_hi - 10;

  g_lod_depth_halve = 0;
  if (range_hi <= 10) {
    range_hi = 40;
    g_lod_depth_halve = 1;
  }
  g_scene_cull_range_hi = range_hi;
}

// asm: KeyEject 9ff9..a004
// The eject key. Normally the first press puts a warning on the MFDs, and a
// second one ejects: the view becomes the parachute's. One press ends the
// flight if the aircraft is stopped on a runway, or if the pilot is already
// under the parachute.
// deliberate D022 9fb9: compose the split in original branch order:
//   s_player.c:EjectKeyEndsFlight (9fb9..9fca, a01b..a02b), then
//   cockpit.c:CockpitArmEject (9fca..9fd2, a004..a01b), then
//   s_player.c:EjectKeyConfirm (9fd2..9ff9). Each result gates the next part;
//   only single-player confirmation reaches the view handoff below.
static void KeyEject(void) {
  if (EjectKeyEndsFlight(g_view.mode >= kViewModeEjected)) {
    return;
  }
  if (CockpitArmEject()) {
    return;
  }
  if (EjectKeyConfirm()) {
    InvalidatePanelPageCaches();
    ViewEnterEjected();
  }
}

// The routines of the keys that are not another module's, in the order of the
// actions.
static void KeyNone(void) {
}

// asm: KeyViewBehindMissile 9de9..9ded
static void KeyViewBehindMissile(void) {
  ApplyViewKey(kKeyF12);
}

// asm: KeyViewCockpitRearNoPanel 9ded..9df1
static void KeyViewCockpitRearNoPanel(void) {
  ApplyViewKey(kKeyF11);
}

static void KeyCycleMfdLeft(void) {
  CockpitCycleMfd(kMfdLeft);
}

static void KeyCycleMfdCenter(void) {
  CockpitCycleMfd(kMfdCenter);
}

static void KeyCycleMfdRight(void) {
  CockpitCycleMfd(kMfdRight);
}

// asm: KeyThrottleUpSmall 9e4a..9e54
// The throttle goes from 0 to 500, so these keys move it by 1 or 4 percent.
// Ctrl makes the small steps large.
static void KeyThrottleUpSmall(void) {
  FlightModelApplyManualThrottleDelta(CtrlHeld() ? 20 : 5);
}

// asm: KeyThrottleUpLarge 9e54..9e57
static void KeyThrottleUpLarge(void) {
  FlightModelApplyManualThrottleDelta(20);
}

// asm: KeyThrottleDownSmall 9e7f..9e89
static void KeyThrottleDownSmall(void) {
  FlightModelApplyManualThrottleDelta(CtrlHeld() ? -20 : -5);
}

// asm: KeyThrottleDownLarge 9e89..9e8e
static void KeyThrottleDownLarge(void) {
  FlightModelApplyManualThrottleDelta(-20);
}

// asm: KeyClearTargetLock 9ec2..9ec7
static void KeyClearTargetLock(void) {
  PlayKeyClick();
  CombatClearTargetLock();
}

// asm: KeyToggleHud 9f1f..9f27
static void KeyToggleHud(void) {
  g_flight.player_state_flags ^= kPlayerStateHudOff;
  PlayKeyClick();
}

// asm: KeyToggleEcm 9f27..9f2f
static void KeyToggleEcm(void) {
  g_flight.panel_lamp_flags ^= kPanelLampEcm;
  PlayKeyClick();
}

// asm: KeyToggleMfds 9f37..9f42
static void KeyToggleMfds(void) {
  g_flight.player_state_flags ^= kPlayerStateMfdsOff;
  PlayKeyClick();
  CockpitResetMfdPageMasks();
}

// asm: KeyToggleStealth 9f66..9f6e
static void KeyToggleStealth(void) {
  g_flight.panel_lamp_flags ^= kPanelLampStealth;
  PlayKeyClick();
}

static void KeyZoomIn(void) {
  AdjustCamZoom(-20);
}

static void KeyZoomOut(void) {
  AdjustCamZoom(20);
}

static void KeyCycleDetailLevelWithChime(void) {
  KeyCycleDetailLevel();
  PlayEventCueGated(kSfxCueChime);
}

// asm: KeyToggleControlDamping a09d..a0a4
static void KeyToggleControlDamping(void) {
  g_flight.player_state_flags ^= kPlayerStateControlDamping;
  PlayEventCueGated(kSfxCueChime);
}

// asm: KeyToggleGroundGrid a0a4..a0ae
static void KeyToggleGroundGrid(void) {
  g_pilot_log.layout.flight_options ^= kFlightOptionGroundGrid;
  PlayEventCueGated(kSfxCueChime);
}

// asm: KeyToggleHudColor a0ae..a0b5
static void KeyToggleHudColor(void) {
  g_pilot_log.layout.hud_color_mask ^= 0x0f;
  g_cockpit.hud_color = g_pilot_log.layout.hud_color_mask;
  PlayEventCueGated(kSfxCueChime);
}

// asm: KeyRecalibrateJoystick a0b5..a0bb
// The J key turns the joystick on, and takes the stick's position on the next
// frame as its centre.
static void KeyRecalibrateJoystick(void) {
  ResetJoystickCentres();
  EnableJoystickPolling();
}

// The K key turns the joystick off. SetJoystickState takes the axes to poll
// from the high byte of its argument, and here that is 0. The low byte sets the
// buttons, which the next read of the game port clears.
static void KeySetJoystickState(void) {
  SetJoystickState('K');
}

// The routine of each KeyAction, in the same order. The assertion below checks
// only their number.
static void (*const kKeyHandlers[])(void) = {KeyNone,
                                             KeySetJoystickState,
                                             CombatFireSelectedWeapon,
                                             CombatReleaseChaff,
                                             CombatReleaseFlare,
                                             CombatChangeTargetLock,
                                             KeyViewBehindMissile,
                                             KeyViewCockpitRearNoPanel,
                                             KeyCycleMfdLeft,
                                             KeyCycleMfdCenter,
                                             KeyCycleMfdRight,
                                             KeyThrottleUpSmall,
                                             KeyThrottleUpLarge,
                                             KeyThrottleDownSmall,
                                             KeyThrottleDownLarge,
                                             CombatCycleWeapon,
                                             KeyClearTargetLock,
                                             FlightModelToggleAutopilot,
                                             FlightModelToggleBrakes,
                                             FlightModelToggleFlaps,
                                             FlightModelToggleLandingGear,
                                             KeyToggleHud,
                                             KeyToggleEcm,
                                             FlightModelSetLevelWings,
                                             KeyToggleMfds,
                                             CockpitCycleRadarRange,
                                             KeyToggleStealth,
                                             FlightModelEngageSupercruise,
                                             KeyZoomIn,
                                             KeyZoomOut,
                                             KeyEject,
                                             KeyCycleSoundMode,
                                             KeyCycleDetailLevelWithChime,
                                             KeyPause,
                                             KeyToggleControlDamping,
                                             KeyToggleGroundGrid,
                                             KeyToggleHudColor,
                                             KeyRecalibrateJoystick};
STATIC_ASSERT(sizeof(kKeyHandlers) / sizeof(kKeyHandlers[0]) ==
                  kKeyRecalibrateJoystick + 1,
              KeyHandlersMatchKeyActions);

// asm: HandleFlightInput 9dba..9dcb
// asm: HandleFlightInput 9e1b..9e4a
// Does what one key means in flight. F1 to F12 pick a view and Shift+F1 to
// Shift+F10 a weapon. The other keys go by KeyActionTable.
static void DispatchFlightKey(uint8_t key) {
  uint8_t action;

  if ((key & 0x80) != 0) {
    // The function keys, none of which works once ejected.
    if (g_view.mode >= kViewModeEjected) {
      return;
    }
    if ((uint8_t)(key & 0x7f) < 12) {
      ApplyViewKey(key);
    } else if ((uint8_t)(key - kKeyShiftF1) < 10) {
      CombatSelectWeapon((uint8_t)(key - kKeyShiftF1));
    }
    return;
  }
  if (key >= '`') {  // small letters become capitals
    key -= 'a' - 'A';
  }
  action = KeyActionTable[key];
  if (g_view.mode >= kViewModeEjected && action < kKeyEject) {
    return;
  }
  kKeyHandlers[action]();
}

// asm: HandleFlightInput 9d6f..9dba
// asm: HandleFlightInput 9df1..9df4
// The frame's input. Each mouse or joystick button acts as the key that the
// pilot log has for it, once for each press. After the buttons comes one key
// from the keyboard.
//
// To give a button another key, the player holds Alt and presses first the key
// and then the button.
static inline void HandleFlightInput(void) {
  uint8_t buttons = (uint8_t)(g_input_state.JoystickButtonState << 4) |
                    g_input_state.MouseButtonState;
  uint8_t edges = (g_prev_input_buttons ^ buttons) & buttons;
  uint8_t *key_code = g_pilot_log.layout.input_key_codes;
  uint8_t key;

  g_prev_input_buttons = buttons;
  for (; edges != 0; edges >>= 1) {
    if ((edges & 1) != 0) {
      if (AltHeld()) {
        *key_code = g_input_edge_bind_key_code;
        PlaySelectCue();
      } else {
        DispatchFlightKey(*key_code);
      }
    }
    ++key_code;
  }
  key = IrqServicesReadKeyboardInput();
  if (key >= 0xf0) {
    return;
  }
  if (AltHeld()) {
    g_input_edge_bind_key_code = key;
    PlaySelectCue();
    return;
  }
  DispatchFlightKey(key);
}

// Shows the page just drawn, in the palette tinted for the g-strain.
// (FlipPageWithGStrainTint, 575d.)
//
// Bring the strain up to date first (BringGStrainUpToDate).
static void FlipPageWithGStrainTint(void) {
  DisplayUpdatePaletteEffect(g_mission_palette, g_flight.load_strain);
  FlipPageAndUpdatePalette();
}

// The tick up to which the g-strain has been counted.
static uint16_t g_strain_tick;

// Counts the g-strain up to the tick `now`. It builds on every odd tick, from
// the g-load of the frame just drawn. So call this before that load changes,
// and before the picture gets the strain's tint.
static void BringGStrainUpToDate(uint16_t now) {
  while (g_strain_tick != now) {
    ++g_strain_tick;
    if ((g_strain_tick & 1) != 0) {
      FlightModelIntegrateGStrain();
    }
  }
}

// The length of the frame just flown, in ticks, for everything that moves. It
// is at most 25 (a quarter of a second), so below four frames a second the game
// slows down.
//
// There is no shortest frame, and one should not be added: missiles turn once a
// frame, so it would change how they intercept.
static inline uint8_t SampleFrameTicks(uint16_t *frame_tick) {
  uint16_t now = IrqServicesGameTickLow();
  uint16_t physics_elapsed;

  BringGStrainUpToDate(now);
  *frame_tick = now;
  physics_elapsed = (uint8_t)((uint8_t)now - g_display.LastFrameTick);
  g_display.LastFrameTick = (uint8_t)now;
  physics_elapsed = physics_elapsed >= 26 ? 25 : physics_elapsed;
  return physics_elapsed;
}

// Runs the enemy fighters for the frame, and the attack tone that goes with
// them.
static void UpdateAiFighters(void) {
  uint8_t had_fighters;

  // Head to head has no fighters of its own. The packets say when the opponent
  // has a lock.
  if (IS_HEAD_TO_HEAD(g_current_mission_id)) {
    return;
  }
  // No tone if there was no fighter to begin with.
  had_fighters = g_scene.groups[kSceneGroupAiFighter].entity_list != 0;
  // The 0 stands for a value that the original reads and this port has not
  // worked out. See ApplyAiSpeedEnvelope in s_combat.c.
  CombatUpdateAiFighters(0);
  if (had_fighters) {
    CombatUpdateAttackTone();
  }
}

// Records what the debrief needs from the flight that has just ended.
static inline void CaptureDebriefInputs(void) {
  g_mission_result->mission_kills = g_combat.mission_kills;
  g_mission_result->debrief.player_state_flags = g_flight.player_state_flags;
  // Where the camera is, in units of 256 (1024 feet). After an ejection that is
  // where the parachute came down.
  g_mission_result->debrief.camera_pos_x_hi =
      (uint16_t)g_view.camera.position.x.i >> 8;
  g_mission_result->debrief.camera_pos_z_hi =
      (uint16_t)g_view.camera.position.z.i >> 8;
  // The score of what was destroyed, as the debrief takes it: 24 bits, with a
  // sign.
  g_mission_result->debrief.mission_score_delta =
      (g_combat.score_delta & 0x00ffffffL);
  if ((g_combat.score_delta & 0x00800000L) != 0) {
    g_mission_result->debrief.mission_score_delta -= 0x01000000L;
  }
  // Asked once more, for the score it gives. Whether the flight saw it met is
  // in the state flags above.
  (void)MissionObjectiveEvaluate(&g_mission_result->debrief.objective_score);
}

// asm: LoadMissionAndFly efb7..f273
// The flight's frame loop. It runs one frame after another until an exit event
// ends the flight, or a single one if `one_frame` is set. The steps and why
// their order matters are in a_fly.h. The lamps for the flaps, the gear and the
// like (f14a) are worked out where they are drawn (PackControlReadouts,
// cockpit.c).
static void RunInteractiveFrames(uint16_t one_frame) {
  // The game tick as the frame last read it.
  uint16_t frame_tick;
  // A first life begins with a frame of 2 ticks (LoadMissionScene), and a later
  // one with a frame as long as the last one of the life before.
  uint16_t frame_ticks = g_frame_delta >> 8;

  frame_tick = IrqServicesGameTickLow();
  ProfileBeginFlight(&frame_ticks);
  g_game_tick = frame_tick;
  g_frame_delta = frame_ticks << 8;
  g_strain_tick = frame_tick;
  // The original has not read the clock yet when the first frame begins, and
  // stores a 0 left over in CL. The second frame then counts as long as the
  // clock's low byte says, which is nearly always the most, 25 ticks.
  g_display.LastFrameTick = 0;
  // SCRAMBLE for a first life, and GET BACK IN THE SKY! or LAST LIFE! for a
  // later one, for 3.5 seconds.
  ClearPanelMessages();
  PostPanelMessage(
      kLivesMessageSlots[(uint8_t)(PanelMessagePool[kLivesDigitChar] - '0')],
      350);
  for (;;) {
    uint8_t control_lamps;

    ProfileBeginFrame(&frame_tick);
    // The joystick. After the J key, the stick's present position becomes its
    // centre.
    ReadGameportInput();
    SetMissingJoystickCentres(g_joystick.AxisMask);
    // After ejecting, the mouse, the stick and the arrow keys do nothing. The
    // stall lamp says so to ReadFlightControls, which already ignores them in a
    // stall.
    control_lamps = g_flight.panel_lamp_flags;
    if (g_view.mode >= kViewModeEjected) {
      control_lamps |= kPanelLampStall;
    }
    // 0 is an abandoned aircraft that has come to grief: it stays where it is.
    // The steps further down ask for exactly 1.
    if (g_player_alive_flag != 0) {
      ReadFlightControls(&g_input_state, &g_joystick, control_lamps);
      FlightModelStep();
      // After ejecting there are no warnings, and the war-zone flag stays as it
      // was, because the debrief asks whether the pilot left the aircraft
      // inside the zone.
      if (g_view.mode != kViewModeEjected) {
        FlightModelPlayWarnings();
        FlightModelUpdateWarZoneFlag();
      }
    }
    // The engine is heard from where the camera was on the last frame, since
    // this frame's is not placed yet.
    UpdateEngineSound(g_pilot_log.layout.flight_options);
    // The flight ends when the parachute's altitude readout is down to 80 feet.
    if (g_view.mode == kViewModeEjected &&
        ViewDescendParachuteCam(frame_ticks)) {
      RaiseFlightExitEject();
    }
    ViewSetup(g_view.mode);
    ProfileRenderStart();
    FlightFrameCullCombat(g_pilot_log.layout.flight_options);
    // Traffic, missiles and decoys move here, after the objects in sight were
    // listed. What is in the list is drawn where it stood before this. Keep
    // these after the player's own move, because a missile homing on the player
    // goes by where the aircraft is now, and before the drawing, which adds the
    // explosions that they start.
    TickAnimatedGroups();
    CombatIntegrate();
    TryLaunchSam();
    FlightFrameDrawCombat();
    g_game_tick_periods_elapsed = IrqServicesTakeGameTickPeriodsElapsed();
    ProfileReplaceTickPeriods();
    // The cockpit's lamps flash by this.
    g_cockpit.game_tick_snapshot = frame_tick;
    // Once TRACKING LOST is due, keep its time from getting so old that it
    // looks like the future when the clock comes round.
    if (SubI16(frame_tick, g_combat.missile_cam_tracking_lost_tick) >= 0) {
      g_combat.missile_cam_tracking_lost_tick = frame_tick;
    }
    // Head to head: once hit, the opponent's aircraft explodes over and over,
    // every 20 to 132 ticks (0.2 to 1.3 seconds).
    if (g_head_to_head.peer_hit == 0) {
      g_peer_smoke_tick = frame_tick;
    } else if (SubI16(frame_tick, g_peer_smoke_tick) >= 0) {
      SpawnExplosionAtEntity(g_scene.groups[kSceneGroupAiFighter].entity_list);
      g_peer_smoke_tick = (Random() & 0x0070) + 20 + frame_tick;
    }
    // The message stays up for as long as the aircraft is outside the war zone.
    if ((g_flight.player_state_flags & kPlayerStateOutOfWarZone) != 0) {
      PostPanelMessage(kPanelMessageOutOfWarZone, SECONDS(1));
    }
    // Collisions, hits and damage, unless the aircraft is lost already.
    if (g_player_alive_flag == 1) {
      // Every 4096 ticks (41 seconds) the systems test themselves. That ends
      // the temporary faults, the high byte of the damage flags, except in
      // systems that are broken for good, the low byte. If it ended any, the
      // panel says that the systems are good.
      if ((g_game_tick_periods_elapsed & 0x1000) != 0) {
        uint8_t reported = (uint8_t)g_flight.damaged_systems_flags &
                           HiU8(g_flight.damaged_systems_flags);

        if (reported != HiU8(g_flight.damaged_systems_flags)) {
          g_flight.damaged_systems_flags =
              ((g_flight.damaged_systems_flags & 0x00ff) |
               ((uint16_t)reported << 8));
          PostPanelMessageWithChime(kPanelMessageSelfDiagnosticsOk, 250);
        }
      }
      // Outside the war zone nothing collides and nothing is hit.
      if ((g_flight.player_state_flags & kPlayerStateOutOfWarZone) == 0) {
        CombatCheckPlayerCollision();
        CombatResolveHits();
      }
      // The message has to come first. A total failure in
      // CombatUpdatePlayerDamage rewrites the flags that it is chosen by.
      FlightModelUpdateDamage();
      CombatUpdatePlayerDamage();
    }
    ApplyQueuedAreaDamage();
    CombatAcquireTarget();
    UpdateAiFighters();
    // Has the mission's objective been met? This is asked every 256 ticks (2.6
    // seconds) until it has. Head to head has five in a row.
    if ((g_flight.player_state_flags & kPlayerStateMissionComplete) == 0 &&
        (g_game_tick_periods_elapsed & 0x0100) != 0 &&
        MissionObjectiveMet(g_current_mission_id)) {
      if (IS_HEAD_TO_HEAD(g_current_mission_id) &&
          g_head_to_head.target_index < kHeadToHeadTargetsPerMatch) {
        ShowNextHeadToHeadTarget();
      } else {
        g_flight.player_state_flags |= kPlayerStateMissionComplete;
        // 4 seconds of praise, and an order that stays up for 5 minutes.
        if (!IS_HEAD_TO_HEAD(g_current_mission_id)) {
          PostPanelMessage(kPanelMessageWellDoneCommander, SECONDS(4));
        }
        PostPanelMessageWithChime(kPanelMessageReturnToBase, SECONDS(300));
      }
    }
    // Tells the cockpit which system lamps to light. The lamps for flaps, gear
    // and the like it works out for itself.
    CockpitPackSystemStatusReadouts();
    // A missile has just been fired at the player: say how it is guided, for
    // 1.5 seconds. CombatUpdateThreatLamps clears the alert, so this has to
    // come before it.
    if (g_combat.missile_launch_alert != 0 &&
        !IS_HEAD_TO_HEAD(g_current_mission_id)) {
      PostPanelMessageWithChime(
          g_combat.incoming_missile_message == kIncomingRadarGuided
              ? kPanelMessageRadGuided
              : kPanelMessageIrGuided,
          150);
    }
    CombatUpdateThreatLamps();
    // Head to head shows its target, score, target again and lives in turn, a
    // new one every 256 ticks (2.6 seconds). There is no target to show once
    // all five are done.
    if (IS_HEAD_TO_HEAD(g_current_mission_id) &&
        (g_game_tick_periods_elapsed & 0x0100) != 0) {
      if ((g_game_tick_periods_elapsed & 0x0200) != 0) {
        PostPanelMessageAndForceRepaint(
            (g_game_tick_periods_elapsed & 0x0400) != 0
                ? kPanelMessageHeadToHeadLives
                : kPanelMessageHeadToHeadScore,
            120);
      } else if ((g_flight.player_state_flags & kPlayerStateMissionComplete) ==
                 0) {
        PostPanelMessageAndForceRepaint(kPanelMessageHeadToHeadTarget,
                                        SECONDS(2));
      }
    }
    // The message to show now, and then the instruments.
    CockpitDrawPanelMessage(UpdatePanelMessages());
    CockpitRenderView(g_view.mode);
    // Has the aircraft landed, or crashed? What this finds also tells the eject
    // key, further down, whether the aircraft is stopped on a runway.
    if (CheckGroundContact()) {
      CockpitDrawGroundedBanner();
    }
    ProfileRenderEnd();
    // The keys come last, so that one that ends the flight does so at the test
    // just below.
    CockpitTickEjectArm();
    HandleFlightInput();
    ProfileFrameEnd();
    // Any exit event ends the flight, with one exception. Under the parachute,
    // an event from 5 to 10 is the abandoned aircraft coming to grief. It
    // explodes and stops for good, and the parachute goes on down.
    if (g_flight_exit_event != 0) {
      if (g_view.mode == kViewModeEjected &&
          (uint8_t)(g_flight_exit_event - kFlightExitEndedOnGround) <= 5) {
        SpawnExplosionAtPlayer();
        g_flight_exit_event = 0;
        g_player_alive_flag = 0;
      } else {
        Sfx(kSfxStopAllCues);
        CaptureDebriefInputs();
        return;
      }
    }
    if (one_frame) {
      // port-only: show it, since no other frame will.
      BringGStrainUpToDate(IrqServicesGameTickLow());
      FlipPageWithGStrainTint();
      return;
    }
    if (ProfileIsDone()) {
      return;
    }
    if (ProfileSkipsFlip()) {
      continue;
    }
    // Now the next frame begins, and shows what this one drew. So the last
    // frame of a flight is never seen. The link needs the clock as it is now,
    // and the frame's own time is read after the wait for the retrace.
    g_game_tick = IrqServicesGameTickLow();
    TickHeadToHeadPackets();
    BringGStrainUpToDate(IrqServicesGameTickLow());
    FlipPageWithGStrainTint();
    frame_ticks = SampleFrameTicks(&frame_tick);
    g_game_tick = frame_tick;
    g_frame_delta = frame_ticks << 8;
  }
}

// What head to head shows when the opponent's machine does not answer.
static const uint8_t kCommunicationLostScript[] =
    "\x5a\x30" TEXT_VM_COLORS("\x00", "\x0a") "COMMUNICATION LOST"
    TEXT_VM_AT("\x64", "\x42") "RETRYIN\xc7";

// asm: LoadMissionAndFly f2b0..f34a
// What head to head does when a flight ends: it takes a life, and returns 1 if
// there is another one to fly.
//
// First it tells the opponent, in every packet, until the opponent's machine
// confirms it. Only then is the life taken, so that both machines count alike.
// If no answer comes within 5.4 seconds the match just ends.
//
// The match also ends, with 0, when the last life is gone or the last target is
// done. The exit event is then 0xfe for a match lost and 0xff for one won. If
// the opponent lost the last life first, the event is one of those already, and
// there is nothing to do.
static inline uint8_t HandleHeadToHeadExit(void) {
  uint8_t attempts;
  uint8_t echo_mask = 0;

  if ((g_flight_exit_event & kFlightExitPeerEcho) != 0) {
    return 0;
  }
  // With all five targets done this is the last life, however many are left.
  // The digit is set to '0', or to the character below it if the player stopped
  // on a runway and ended the flight there. Taking a life then gives '/' for
  // lost, and one less for won.
  if (MissionObjectiveMet(g_current_mission_id) &&
      g_head_to_head.target_index >= kHeadToHeadTargetsPerMatch) {
    PanelMessagePool[kLivesDigitChar] =
        g_flight_exit_event == kFlightExitEndedOnGround ? '/' : '0';
  }
  g_game_tick = IrqServicesGameTickLow();
  // A blank screen while waiting, tinted for whatever strain is left.
  TickHeadToHeadPackets();
  BringGStrainUpToDate(IrqServicesGameTickLow());
  g_flight.load_factor = 10;
  ClearAllVideoPages();
  g_display.load_strain_cache = 0x0101;
  g_flight.roll_raw = 0;
  FlipPageWithGStrainTint();
  for (attempts = 20; attempts != 0; --attempts) {
    uint16_t deadline = IrqServicesGameTickLow() + 27;

    do {
      g_game_tick = IrqServicesGameTickLow();
      TickHeadToHeadPackets();
      if ((g_flight_exit_event & echo_mask) != 0) {
        // Confirmed. When this takes the digit below '0', the match is over.
        // One below is a match lost and two below a match won, and swapping the
        // last bit makes that 0xfe and 0xff.
        uint8_t lives = --PanelMessagePool[kLivesDigitChar];

        if (lives >= '0') {
          return 1;
        }
        g_flight_exit_event = (uint8_t)(lives - '0') ^ 1;
        return 0;
      }
    } while (SubI16(IrqServicesGameTickLow(), deadline) < 0);
    // From the second wait on, the confirmation counts. During the first one it
    // is not looked at.
    echo_mask = 0x80;
    if (attempts == 15) {
      (void)TextVmRunScriptInProportionalFont(kCommunicationLostScript);
      FlipPageAndUpdatePalette();
    }
  }
  return 0;
}

// asm: LoadMissionAndFly f2b0..f34a
// Flies a mission: loads the scene, puts the player at the start, and runs the
// frames until the flight ends. Head to head does the last two again for each
// life. `preserve_session` is set when the menu calls, and the machine is then
// left set up as it is.
static int RunFlight(const MissionLaunchRequest *request,
                     MissionFlightResult *result, uint16_t preserve_session) {
  enum Status status = kOk;
  enum PlatformStatus platform_status;
  // Only the command-line flight, which keeps no session, runs the smoke.
  uint16_t combat_smoke =
      (uint8_t)(preserve_session ? 0 : g_flight_session.combat_smoke);
  uint16_t one_frame = g_flight_session.one_frame || combat_smoke;
  uint8_t session_active = IrqServicesAreInstalled();

  g_mission_request = request;
  g_mission_result = result;
  g_current_theatre = request->theatre;
  g_current_mission_id = request->mission_id;
  g_current_pilot_rank = request->pilot_rank;
  g_campaign_phase = request->campaign_phase;
  g_war_outcome = request->war_outcome;
  g_player_aircraft_model = request->aircraft >> 2;
  g_collision_disable_flags = g_flight_session.collision_disable_flags;
  memset(result, 0, sizeof(*result));
  if (!session_active) {
    platform_status = PlatformInitialize();
    if (platform_status != kPlatformOk) {
      PlatformRestore();
      return platform_status;
    }
  }
  if ((uint8_t)g_platform.VideoDetectResult != kVideoModeVga) {
    status = kUnsupportedVideo;
    goto cleanup;
  }
  LoadMissionScene();
  if (!session_active) {
    (void)SetupVideoAndBuildScanlineTable(kVideoModeVga);
  }
  // The menu's last page stays up, in its own colours, until the first frame
  // is shown. The flight's palette takes effect with that frame. Nothing has
  // to be cleared, because the first frame draws every part of the page.
  SelectPalette(g_mission_palette, 0);
  if (ProfileRunSampledFlight()) {
    return 0;
  }
  if (!session_active && !ProfileOwnsTimer()) {
    IrqServicesInitialize();
  }
  if (!ProfileRunWatchedFlight()) {
    InitializePlayerFlight(0);
    ProfileSetAttitude();
    if (combat_smoke) {
      FpVec3 smoke_explosion = g_player.position;

      g_mfd_panels[kMfdCenter].mode = 3;
      g_mfd_panels[kMfdCenter].page_mask = 0;
      CombatFireSelectedWeapon();
      // For the automated test only. The explosion is 500 units ahead of the
      // aircraft, which starts facing south, so that the frame shows it. What
      // is fired is the cannon, which Zulu Alert starts with, so the missile
      // camera has nothing to show.
      smoke_explosion.z.i = SubI16(smoke_explosion.z.i, 500);
      CombatSpawnExplosion(&smoke_explosion, 0);
    }
    RunInteractiveFrames(one_frame);
    // Head to head flies again for every life left. The original goes back to
    // its menu from here when the match is over. Here RunFlight's caller does.
    while (!one_frame && IS_HEAD_TO_HEAD(g_current_mission_id) &&
           HandleHeadToHeadExit()) {
      InitializePlayerFlight(1);
      RunInteractiveFrames(one_frame);
    }
  }
cleanup:
  if (!preserve_session) {
    IrqServicesShutdown();
    PlatformRestore();
  }
  if (status != kOk) {
    ProfileReportFailure(status);
    return status;
  }
  // Only the diagnostic switches report; a played flight is silent.
  if (one_frame || g_flight_session.live_flight_frames != 0) {
    ProfileReportFlight();
  }
  return 0;
}

int RunZuluAlert(void) {
  // Rank 1 and otherwise zeros: theatre 0, the first aircraft, and no loadout,
  // since Zulu Alert reads none. The result is thrown away.
  static const MissionLaunchRequest kCommandLineFlight = {
      0, kMissionZuluAlert, 0, 0, 0, 1, 0, 0, 0};
  static MissionFlightResult discarded;

  return RunFlight(&kCommandLineFlight, &discarded, 0);
}

int RunCampaignMission(const MissionLaunchRequest *request,
                       MissionFlightResult *result) {
  return RunFlight(request, result, 1);
}
