// f_menu.c: The main menu and its pages, among them the enrol page and the
// armament page. Then Mission Control and the way into a flight, loading and
// saving the pilot log, and what all the menus' files need to draw a page and
// to wait for a key.

#include "f_menu.h"

#include <string.h>

#include "a_fly.h"
#include "c_campaign.h"
#include "c_pilot.h"
#include "m_math.h"
#include "m_segments.h"
#include "m_sfx.h"
#include "m_script.h"
#include "f_comms.h"
#include "f_local.h"
#include "f_pilot.h"
#include "v_palette.h"
#include "v_text.h"
#include "v_video.h"
#include "i_input.h"
#include "i_dos.h"
#include "i_pilot.h"
#include "i_irq.h"
#include "resource.h"
#include "retal.h"
#include "s_armament.h"
#include "s_sortie.h"

// The full-screen pictures, and where the main menu's stays in segment 2.
enum {
  kMenuBackgroundResource = 7,
  kPilotSelectBackgroundResource = 6,
  kSeg2PrimaryResourceBuffer = 0x0a20
};

// The art of the framed pages and of the F-22, and its places in segment 4.
enum {
  kPageFrameResource = 8,
  kMenuAuxiliaryResource = 10,
  kMenuSegment4Capacity = 0xf780,
  kMenuAuxiliaryResourceOffset = 0xc380,
  kPageBorderTopOffset = 0xac80,
  kPageBorderBottomOffset = 0xb180,
  kPageBorderSideRightOffset = 0x02e0,
  kPageBorderStripWidthGroups = 40,
  kPageBorderStripRows = 8,
  kPageBorderSideRows = 184
};

// The pictures of the ten stores on the armament page, and their places in
// segment 6. The rest of the two resources is for the flight.
enum {
  kMenuSegment6Capacity = 0x9240,
  kArmamentSpriteResource = 13,
  kArmamentSpriteExtensionResource = 14,
  kArmamentSpriteExtensionOffset = 0x3ea8,
  kArmamentSpriteFirstOffset = 0x2ca0,
  kArmamentSpriteStride = 0x00e8,
  kArmamentSpriteWidthGroups = 2,
  kArmamentSpriteRows = 29
};

// How many numbered options each menu has.
enum {
  kMenuMainOptionCount = 8,
  kMenuTheatreOptionCount = 4,
  kMenuPlaneOptionCount = 2
};

enum MainMenuOption {
  kMenuOptionEnrolToAirForce = 0,
  kMenuOptionChooseYourScenario,
  kMenuOptionSelectPlane,
  kMenuOptionSelectArmament,
  kMenuOptionViewTopGunPilots,
  kMenuOptionZuluAlert,
  kMenuOptionMissionControl,
  kMenuOptionHeadToHead
};

MenuSession g_menu_session;

// The copy of the loadout that the armament page works on.
static ArmamentLoadout g_armament_loadout;

// The log in the directory of an installed game, which the original tries when
// the current directory has none. Here it is never found (i_pilot.c). The end
// of the same text is the log's name in the game directory (ResourceIoSetRoot,
// i_dos.h). (LogPathFull, LogPathRel, daba.)
static const char kPilotLogFullPath[] = "\\RETAL\\RETAL.LOG";
#define PILOT_LOG_RELATIVE_PATH (kPilotLogFullPath + 7)

// Where the end offset of a loaded resource goes. Nobody here reads it.
static uint16_t g_menu_resource_end;

// The palettes of the enrol page and of the main menu. In each, the sixteen
// colours for a VGA come first and the register values for an EGA after them.
// (Presets 5 and 6, 6bba.)
static const PalettePreset kMenuPalettes[] = {
    {  // 0, the enrol page
        {{{0x00, 0x00, 0x00}, {0x57, 0x3b, 0x00}, {0x4b, 0x4b, 0x4b},
          {0x6b, 0x57, 0x2f}, {0x6b, 0x6b, 0x6b}, {0x00, 0x6f, 0x4f},
          {0xeb, 0x00, 0x00}, {0x97, 0x83, 0x53}, {0x33, 0xa3, 0x8f},
          {0x00, 0xcb, 0x00}, {0x9f, 0x9f, 0x9f}, {0xc7, 0xa7, 0x67},
          {0x4f, 0xcb, 0xdb}, {0xcf, 0xcf, 0xab}, {0xe3, 0xd3, 0x9b},
          {0xff, 0xff, 0xef}}},
        {{0x00, 0x08, 0x08, 0x04, 0x08, 0x02, 0x0c, 0x0c,
          0x0b, 0x0a, 0x07, 0x0e, 0x0b, 0x0f, 0x0f, 0x0f}},
    },
    {  // 1, the main menu
        {{{0x00, 0x00, 0x00}, {0x40, 0x40, 0x40}, {0x3a, 0x50, 0x7a},
          {0x35, 0x5a, 0x80}, {0x50, 0x50, 0x50}, {0x45, 0x65, 0x8f},
          {0x55, 0x75, 0x95}, {0xcc, 0x40, 0x40}, {0x70, 0x70, 0x70},
          {0x7a, 0x80, 0xaa}, {0x7a, 0x95, 0xb0}, {0xa0, 0xa0, 0xa0},
          {0x95, 0xaa, 0xc5}, {0xb0, 0xbf, 0xd5}, {0xc0, 0xca, 0xe5},
          {0xea, 0xea, 0xd5}}},
        {{0x00, 0x00, 0x01, 0x01, 0x08, 0x09, 0x07, 0x0c,
          0x07, 0x0b, 0x07, 0x07, 0x0b, 0x0f, 0x0f, 0x0f}},
    },
};

// The palette of the campaign's pages. SetCampaignPaletteAndFlip gives four of
// the colours the theatre's own values before each use. It exists a second
// time as g_debrief_palette (f_debrief.c), so change both.
//
// (Preset 8, 6c7a.)
static PalettePreset g_campaign_palette = {
    {{{0x00, 0x00, 0x00}, {0x55, 0x55, 0x55}, {0x3b, 0x0b, 0x4f},
      {0x40, 0x65, 0xa0}, {0x65, 0x65, 0x65}, {0xa0, 0x00, 0x00},
      {0x00, 0x78, 0x00}, {0x4f, 0x13, 0x5f}, {0x7b, 0x7b, 0x7b},
      {0x5b, 0x27, 0x7f}, {0x70, 0xa0, 0xef}, {0x53, 0x53, 0xd3},
      {0xa6, 0xa6, 0xa6}, {0xd0, 0x20, 0x20}, {0x00, 0xd0, 0x00},
      {0xbc, 0xbc, 0xbc}}},
    {{0x00, 0x00, 0x00, 0x03, 0x08, 0x04, 0x02, 0x00,
      0x07, 0x08, 0x0b, 0x09, 0x07, 0x0c, 0x0a, 0x0f}},
};

// The four colours of the campaign palette that differ by theatre, and their
// values in each. The fourth number of an entry is the EGA register value.
static const uint8_t kCampaignPaletteTargetIndices[] = {2, 7, 9, 11};

// asm: PaletteTableBase 6a7a..6f0b
static const CampaignPalettePatchSet kCampaignPalettePatches[] = {
    // Arizona.
    {{{0x8f, 0x4f, 0x10, 0x08}, {0xaa, 0x60, 0x20, 0x04},
      {0xc5, 0x8a, 0x3a, 0x06}, {0xe0, 0xaa, 0x65, 0x07}}},
    // The Pacific.
    {{{0x35, 0x5a, 0x8f, 0x08}, {0x40, 0x80, 0xca, 0x07},
      {0x50, 0x90, 0x30, 0x02}, {0x70, 0xc0, 0x30, 0x0a}}},
    // The Middle East.
    {{{0x80, 0x55, 0x30, 0x08}, {0x9a, 0x6a, 0x2a, 0x04},
      {0xba, 0x7f, 0x3f, 0x06}, {0xd0, 0x9a, 0x50, 0x07}}},
    // Europe.
    {{{0x6a, 0x60, 0x1a, 0x02}, {0x6f, 0x7a, 0x2a, 0x02},
      {0x7a, 0x95, 0x20, 0x07}, {0x90, 0xb0, 0x25, 0x0a}}},
};

// The four colours for the pages shown before there is a theatre, such as the
// Pilot Authorisation page. The original has none for them. It reads past the
// end of the table above, into the description of an airbase in the Pacific,
// and these are the sixteen bytes it finds there.
static const CampaignPalettePatchSet kInitialAuthorizationPalettePatches = {
    {{0x20, 0x41, 0x49, 0x52}, {0x42, 0x41, 0x53, 0x45},
     {0x20, 0x49, 0x4e, 0x20}, {0x6f, 0x04, 0x53, 0x4f}},
};

// asm: PaletteTableBase 6a7a..6f0b
// The palettes of the pictures shown before a mission. (Presets 9 to 12.)
static const PalettePreset kMissionStartPalettes[] = {
    {  // Arizona.
        {{{0x00, 0x00, 0x00}, {0x37, 0x0f, 0x2f}, {0x4f, 0x1b, 0x33},
          {0x5f, 0x1b, 0x2b}, {0x77, 0x23, 0x2b}, {0x7f, 0x43, 0x0b},
          {0x8f, 0x53, 0x00}, {0xa3, 0x5b, 0x00}, {0xb3, 0x67, 0x00},
          {0xbf, 0x77, 0x13}, {0xcf, 0x8f, 0x2b}, {0xdb, 0xa7, 0x3f},
          {0xe3, 0xbf, 0x5b}, {0xef, 0xdf, 0x7b}, {0xef, 0xef, 0xcf},
          {0xff, 0xff, 0xff}}},
        {{0x00, 0x00, 0x00, 0x08, 0x04, 0x04, 0x06, 0x06,
          0x0c, 0x0c, 0x0e, 0x0e, 0x0f, 0x0f, 0x0f, 0x0f}},
    },
    {  // the Pacific
        {{{0x00, 0x00, 0x00}, {0x4a, 0x45, 0x00}, {0x55, 0x55, 0x40},
          {0x5f, 0x55, 0x15}, {0x2f, 0x70, 0x7a}, {0x70, 0x70, 0x00},
          {0x8a, 0x85, 0x5a}, {0x20, 0x8a, 0x90}, {0x8a, 0x9a, 0x20},
          {0x35, 0xa0, 0x9f}, {0xba, 0xba, 0x6a}, {0x9a, 0xba, 0x30},
          {0x70, 0xbf, 0xa5}, {0x90, 0xba, 0xdf}, {0xa5, 0xca, 0xd5},
          {0xd0, 0xe0, 0xe0}}},
        {{0x00, 0x00, 0x08, 0x08, 0x03, 0x02, 0x07, 0x03,
          0x0a, 0x03, 0x0e, 0x0a, 0x0b, 0x0b, 0x07, 0x0f}},
    },
    {  // the Middle East
        {{{0x00, 0x00, 0x00}, {0x50, 0x35, 0x00}, {0x5c, 0x34, 0x04},
          {0x60, 0x45, 0x0a}, {0x70, 0x44, 0x0c}, {0x75, 0x55, 0x1a},
          {0x84, 0x58, 0x14}, {0x90, 0x60, 0x1c}, {0x9c, 0x6c, 0x24},
          {0xac, 0x78, 0x2c}, {0xba, 0x9a, 0x5a}, {0xcf, 0xaf, 0x6a},
          {0xda, 0xc0, 0x70}, {0xe5, 0xd0, 0x7f}, {0xef, 0xda, 0x90},
          {0xf0, 0xdf, 0xaf}}},
        {{0x00, 0x08, 0x08, 0x04, 0x04, 0x06, 0x06, 0x06,
          0x06, 0x07, 0x07, 0x07, 0x0e, 0x0e, 0x0f, 0x0f}},
    },
    {  // Europe
        {{{0x00, 0x00, 0x00}, {0x3b, 0x3b, 0x00}, {0x4b, 0x4f, 0x00},
          {0x43, 0x67, 0x7b}, {0x5b, 0x5f, 0x00}, {0x57, 0x77, 0x8f},
          {0x63, 0x73, 0x00}, {0x83, 0x8f, 0xa7}, {0x5f, 0x8b, 0x73},
          {0x83, 0x87, 0x0b}, {0x77, 0x9b, 0x77}, {0x97, 0xab, 0xb7},
          {0x93, 0xa3, 0x23}, {0xa7, 0xc7, 0xcb}, {0xa7, 0xcb, 0x33},
          {0xb7, 0xeb, 0xd3}}},
        {{0x00, 0x00, 0x08, 0x03, 0x06, 0x03, 0x02, 0x07,
          0x07, 0x0a, 0x07, 0x0b, 0x0a, 0x0f, 0x0e, 0x0f}},
    },
};

// ReadResourceFromRetalFile for a caller that does not need the end offset.
static void ReadMenuResource(uint16_t selector, uint8_t *segment_base,
                             uint16_t load_offset) {
  ReadResourceFromRetalFile(selector, segment_base, load_offset,
                            &g_menu_resource_end);
}

// Where the blits take their art from, as MenuBindBlit left it.
static const uint8_t *g_blit_source;

void MenuBindBlit(const uint8_t *source) {
  g_blit_source = source;
}

void MenuBlitVia(MenuBlitProc proc, uint16_t offset, uint16_t y, uint16_t x,
                 uint16_t groups, uint16_t rows) {
  proc(g_blit_source, offset, y, x, groups, rows);
}

// One piece of page art: where it is in its source, and where it goes.
typedef struct MenuBlitRect {
  uint16_t offset;
  uint16_t y;  // the top left corner on the page
  uint16_t x;
  uint16_t groups;  // width, in groups of eight pixels
  uint16_t rows;
} MenuBlitRect;

// Draws two pieces of art from `source` with the same blit.
// port-only: byte saver; the original repeats this at each use.
static void MenuBlitPair(const uint8_t *source, MenuBlitProc proc,
                         const MenuBlitRect rects[2]) {
  uint16_t index;

  MenuBindBlit(source);
  for (index = 0; index < 2; ++index) {
    const MenuBlitRect *rect = &rects[index];

    MenuBlitVia(proc, rect->offset, rect->y, rect->x, rect->groups, rect->rows);
  }
}

void MenuBlitStencil(uint16_t offset, uint16_t y, uint16_t x, uint16_t groups,
                     uint16_t rows, uint16_t color0, uint16_t color1,
                     uint16_t color2) {
  BlitStencil(g_blit_source, offset, y, x, groups, rows, color0, color1,
              color2);
}

// asm: Main 0105..0147
// The page frame goes to segment 4, the fonts to segment 5 and the stores to
// segment 6. The original also loads the credits of the title page here
// (0141), and in this program the title does that itself (a_main.c).
void LoadResidentArt(void) {
  uint8_t *font = Seg5At(0);

  // port-only: the regions start zeroed, so the gaps between the images
  //   read back the same on every run.
  memset(Seg4At(0), 0, kMenuSegment4Capacity);
  memset(Seg6At(0), 0, kMenuSegment6Capacity);
  ReadMenuResource(kPageFrameResource, Seg4At(0), 0);
  LoadMenuFontResource(font, &g_text.font_resource_length);
  g_text.font_resource = font;
  ReadMenuResource(kArmamentSpriteExtensionResource, Seg6At(0),
                   kArmamentSpriteExtensionOffset);
  ReadMenuResource(kArmamentSpriteResource, Seg6At(0), 0);
}

// asm: BlitFullScreenImageResource e43d..e44f -> FloppyMotorOff
// Loads a full-screen picture into segment 3 and draws it on the page. Segment
// 3 is free for that once the title is over. The callers select its palette.
static void BlitFullScreenImageResource(uint16_t selector) {
  ReadMenuResource(selector, Seg3At(0), 0);
  BlitFullScreen(Seg3At(0));
  FloppyMotorOff();
}

// asm: BlitSeg2FullScreen e54b..e554 -> BlitFullScreen
// Draws the main menu's picture, the background of most of its pages.
static void BlitMenuBackground(void) {
  BlitFullScreen(Seg2At(0) + kSeg2PrimaryResourceBuffer);
}

// asm: PatchPalettePreset 6a5e..6a7a
void PatchPalettePreset(PalettePreset *preset, const uint8_t *slots,
                        const PalettePatchEntry *entries, uint8_t count) {
  do {
    uint8_t slot = *slots++;

    preset->rgb.colors[slot].r = entries->r;
    preset->rgb.colors[slot].g = entries->g;
    preset->rgb.colors[slot].b = entries->b;
    preset->attr.regs[slot] = entries->ega_reg;
    ++entries;
  } while (--count != 0);
}

// asm: CopyPresetToLivePalette 6a30..6a47
// asm: PatchLivePalette 6a5b..6a5e -> PatchPalettePreset
// asm: SetCampaignPaletteAndFlip e68e..e6ab -> SelectPaletteAndFlipPage
void SetCampaignPaletteAndFlip(void) {
  const CampaignPalettePatchSet *patches;
  uint8_t theatre = g_menu_session.CurrentTheatreIndex;

  if (theatre == kNoTheatre) {
    patches = &kInitialAuthorizationPalettePatches;
  } else {
    patches = &kCampaignPalettePatches[theatre];
  }
  // The palette is changed where it stands, without a fresh copy, because every
  // theatre replaces the same four colours.
  PatchPalettePreset(&g_campaign_palette, kCampaignPaletteTargetIndices,
                     patches->entries, 4);
  SelectPaletteAndFlipPage(&g_campaign_palette, 0);
}

// asm: DrawPageBorder e509..e54b -> BlitPerPlane
// The top and the bottom are in segment 4, and the two sides behind the fonts
// in segment 5.
void DrawPageBorder(void) {
  static const MenuBlitRect kStrips[2] = {
      {kPageBorderTopOffset, 0, 0, kPageBorderStripWidthGroups,
       kPageBorderStripRows},
      {kPageBorderBottomOffset, 192, 0, kPageBorderStripWidthGroups,
       kPageBorderStripRows}};
  static const MenuBlitRect kSides[2] = {
      {0, 8, 0, 1, kPageBorderSideRows},
      {kPageBorderSideRightOffset, 8, 312, 1, kPageBorderSideRows}};

  MenuBlitPair(Seg4At(0), Blit, kStrips);
  MenuBlitPair(g_text.font_resource, BlitPerPlane, kSides);
}

// asm: DrawRankIndexedInlineChunk e590..e597 -> RunNthTextChunk
// Draws, at the pen, the text for the active pilot's rank out of a list of
// five.
static void DrawRankIndexedInlineChunk(const uint8_t *chunks) {
  (void)TextVmRunNthChunk(chunks, g_pilot_selection.active.rank);
}

// From first lieutenant to colonel.
static const uint8_t kAbbreviatedRankChunks[] =
    "1ST L\xd4" "CAP\xd4" "MA\xca" "LT CO\xcc" "CO\xcc";

// asm: DrawAbbreviatedPilotRank e597..e5b0
// Draws the active pilot's rank at the pen, as in "LT COL".
static inline void DrawAbbreviatedPilotRank(void) {
  DrawRankIndexedInlineChunk(kAbbreviatedRankChunks);
}

static const uint8_t kFullRankChunks[] =
    "1ST LIEUT\xae" "CAPTAI\xce" "MAJO\xd2" "LIEUT. CO\xcc" "COLONE\xcc";

// asm: DrawFullPilotRank e5b0..e5da
void DrawFullPilotRank(void) {
  DrawRankIndexedInlineChunk(kFullRankChunks);
}

// asm: DrawPilotIdAndPageBorder e4f8..e509
void DrawPilotIdAndPageBorder(uint8_t glyph) {
  DrawAbbreviatedPilotRank();
  g_text.cursor_x += 8;
  (void)TextVmRunChunk(g_pilot_selection.active.pilot_name);
  TextVmRunByte(glyph);
  DrawPageBorder();
}

// The file reference on every page, and the start of the line for the pilot's
// rank and name.
static const uint8_t kPageFrameScript[] =
    "\xb3\x29" TEXT_VM_COLORS("\x06", "\x0e") "` GROUP 3:REF YPPSMC4-7C"
    TEXT_VM_AT("\xac", "\x29") "`\xa0";

// asm: DrawPageFrameWithPilotId e4ce..e4f8
void DrawPageFrameWithPilotId(void) {
  ClearDrawPage();
  (void)TextVmRunScriptInProportionalFont(kPageFrameScript);
  DrawPilotIdAndPageBorder(' ');
}

// port-only: byte saver; the original repeats this at each use.
void DrawPageFrameAndScript(const uint8_t *script) {
  DrawPageFrameWithPilotId();
  (void)TextVmRunScriptInProportionalFont(script);
}

// The names of the theatres. Each starts with the two bytes that move the pen
// to the column where the name is centred on the page.
static const uint8_t CampaignNamesPool[] =
    TEXT_VM_COLUMN("\x45") "ARIZON\xc1" TEXT_VM_COLUMN("\x45") "PACIFI\xc3"
    TEXT_VM_COLUMN("\x3c") "MIDDLE EAS\xd4" TEXT_VM_COLUMN("\x44") "EUROP\xc5";

// Where each name starts in the text above. A change to a name moves the ones
// after it.
static const uint8_t kCampaignNameOffsets[kCampaignTheatreCount] = {
    0, 9, 18, 31};

// asm: DrawTheatreName e557..e590 -> RunTextChunk
// A `skip` of 2 leaves out the bytes that set the column.
void DrawTheatreName(uint8_t theatre, uint8_t skip) {
  (void)TextVmRunChunk(CampaignNamesPool + kCampaignNameOffsets[theatre] +
                       skip);
}

// asm: DrawCurrentTheatreName e554..e557 -> DrawTheatreName
void DrawCurrentTheatreName(uint8_t skip) {
  DrawTheatreName(g_menu_session.CurrentTheatreIndex, skip);
}

// asm: DrawSelectedPlaneArt e14e..e155 -> DrawF29Art
// asm: DrawF29Art e155..e177 -> BlitPerPlane
// asm: DrawF22Art e177..e199 -> Blit
// Draws the F-22 at the left and the F-29 at the right, or only the one the
// player has chosen. Each is made of two pictures.
static void DrawPlaneSelectionArt(uint16_t draw_both_aircraft) {
  uint8_t draw_f22_sprites =
      draw_both_aircraft ||
      g_menu_session.selected_plane_type == kPilotAircraftF22;
  uint8_t draw_f29_bitmaps =
      draw_both_aircraft ||
      g_menu_session.selected_plane_type != kPilotAircraftF22;

  static const MenuBlitRect kF22Sprites[2] = {
      {kMenuAuxiliaryResourceOffset, 2, 8, 10, 193}, {0xe1a8, 38, 88, 8, 95}};
  static const MenuBlitRect kF29Bitmaps[2] = {{0x05c0, 45, 192, 13, 100},
                                              {0x1a10, 145, 256, 7, 50}};

  if (draw_f22_sprites) {
    MenuBlitPair(Seg4At(0), Blit, kF22Sprites);
  }
  if (draw_f29_bitmaps) {
    MenuBlitPair(g_text.font_resource, BlitPerPlane, kF29Bitmaps);
  }
}

uint8_t ReadMenuKey(void) {
  uint8_t key;

  do {
    key = IrqServicesReadKeyboardInput();
  } while (key == KEYBOARD_NO_KEY);
  return key;
}

// The joystick buttons that are down now, 0 for none.
static uint16_t PollGameport(void) {
  ReadGameportInput();
  return g_input_state.JoystickButtonState & 0x0f;
}

// asm: WaitKbOrJoystickNonSticky e45f..e49f
// (WaitKbOrJoystickKeyPressed, e46b.)
uint16_t WaitKbOrJoystickKeyPressed(uint16_t ticks) {
  InputState *input = &g_input_state;
  uint16_t deadline = IrqServicesGameTickLow() + ticks;

  for (;;) {
    uint16_t key;

    // The number is not used, but it must be drawn: the time the player takes
    // is all that makes one game differ from another.
    (void)Random();
    key = PollGameport();
    if (key != 0) {
      return key;
    }
    key = IrqServicesReadKeyboardInput();
    if (key != KEYBOARD_NO_KEY) {
      return kInputFromKeyboard | key;
    }
    if ((input->MouseButtonState & 7) != 0) {
      return kInputFromMouse | (input->MouseButtonState & 7);
    }
    if (SubI16(IrqServicesGameTickLow(), deadline) >= 0) {
      return kWaitTimedOut;
    }
  }
}

// asm: WaitKbOrJoystickNonSticky e45f..e49f
uint16_t WaitKbOrJoystickNonSticky(uint16_t ticks) {
  InputState *input = &g_input_state;

  do {
    while (KeyboardAnyKeyPressed(input)) {
    }
    input->KbLastScancodeLatch = KEYBOARD_NO_KEY;
  } while (PollGameport() != 0);
  input->MouseButtonState = 0;
  return WaitKbOrJoystickKeyPressed(ticks);
}

// asm: WaitKbOrJoystickPressedOr2min e45c..e45f ->
//   WaitKbOrJoystickNonSticky
uint16_t WaitKbOrJoystickPressedOr2min(void) {
  return WaitKbOrJoystickNonSticky(SECONDS(120));
}

// asm: ClassifyKeyInput e414..e43d
// Which keys type a character is decided in f_pilot.c, for the enrol page too.
uint8_t ClassifyKeyInput(uint8_t *key) {
  *key = IrqServicesReadKeyboardInput();
  if (*key >= kKeyF1 && *key <= kKeyF12) {
    return kTextKeyControl;
  }
  if (PilotNormalizeTextKey(key)) {
    return kTextKeyCharacter;
  }
  return *key < ' ' ? kTextKeyControl : kTextKeyNone;
}

// asm: SelectMenuOption e49f..e4c5
enum MenuInputStatus SelectMenuOption(uint8_t key, uint8_t option_limit,
                                      uint8_t *option) {
  uint8_t normalized;

  if (key == KEYBOARD_NO_KEY) {
    return kMenuInputNone;
  }
  if (key == kKeyEscape) {
    return kMenuInputEscape;
  }
  if ((key & 0x80) != 0) {
    if (key >= 0xa0) {  // with Ctrl
      key -= 0x20;
    }
    normalized = key & 0x7f;
  } else {
    normalized = key - '0';
    if (normalized == 0) {  // the 0 key is the tenth option
      normalized = 10;
    }
    --normalized;
  }
  if (normalized >= option_limit) {
    return kMenuInputNone;
  }
  *option = normalized;
  return kMenuInputOption;
}

// The main menu. The options must stay in the order of enum MainMenuOption.
// Its colours and line height also serve the menu's other pages, which do not
// set their own.
static const uint8_t kMainMenuScript[] =
    "\x18\x3c" TEXT_VM_COLORS("\x0b", "\x0f") TEXT_VM_LINE_HEIGHT("\x0e")
    "RETALIATOR" TEXT_VM_AT("\x38", "\x20") "1: ENROL TO AIR FORCE"
    TEXT_VM_NEWLINE "2: CHOOSE YOUR" TEXT_VM_SCENARIO TEXT_VM_NEWLINE "3"
    TEXT_VM_COLON_SELECT "PLANE" TEXT_VM_NEWLINE "4" TEXT_VM_COLON_SELECT
    "ARMAMENT" TEXT_VM_NEWLINE "5: VIEW TOP GUN PILOTS" TEXT_VM_NEWLINE
    "6: ZULU ALERT" TEXT_VM_NEWLINE "7: " TEXT_VM_MISSION " CONTROL"
    TEXT_VM_NEWLINE "8: HEAD TO HEAD" TEXT_VM_NEWLINE
    "ESC: SAVE LOG AND EXI\xd4";

static inline void DrawAndFlipMainMenuPage(void) {
  BlitMenuBackground();
  (void)TextVmRunScriptInBigFont(kMainMenuScript);
  SelectPaletteAndFlipPage(kMenuPalettes, 1);
}

// Shows the empty enrol page. Until the next SwapDrawPageWithSavedPage, all
// drawing goes straight to the page on the screen.
static void EnterPilotSelectionPage(void) {
  BlitFullScreenImageResource(kPilotSelectBackgroundResource);
  SelectPaletteAndFlipPage(kMenuPalettes, 0);
  SwapDrawPageWithSavedPage();
}

// Draws the rank cursor beside a rank on the enrol page, in the current
// colours. The pen stays where it was. kNoRank counts as -1, the row above
// the lowest rank. (DrawPilotRankCursorForRank, e3c2.)
static void DrawPilotRankCursorForRank(uint8_t rank) {
  uint16_t saved_x = g_text.cursor_x;
  uint16_t saved_y = g_text.cursor_y;

  g_text.cursor_x = 84;
  g_text.cursor_y = (uint16_t)(141 + ((uint16_t)(int16_t)(int8_t)rank << 3));
  TextVmBlitGlyphProportional('`');
  g_text.cursor_x = saved_x;
  g_text.cursor_y = saved_y;
}

// asm: DrawPilotRankCursor e3bd..e3db
// asm: SelectPilotRankAfterErase e3ee..e3fe
// Draws the cursor at the selected rank. Colours of 0 erase it.
static void DrawPilotRankCursor(uint16_t colors) {
  g_text.glyph_colors = colors;
  DrawPilotRankCursorForRank(g_pilot_selection.selected_rank);
}

// asm: ErasePilotNameField e3fe..e414
// Draws the name being typed and its cursor, and leaves the pen behind them.
// Colours of 0 erase them.
static void DrawPilotInput(uint16_t colors) {
  g_pilot_selection.input[g_pilot_selection.input_length] = kCursorTerminator;
  g_text.cursor_x = 176;
  g_text.cursor_y = 128;
  (void)TextVmRunStyledChunk(colors, g_pilot_selection.input);
}

static inline void DrawPilotEditingState(void) {
  DrawPilotRankCursor(0x0601);
  DrawPilotInput(0x0902);
}

// The messages of the enrol page. They have the colours of the name.
static const uint8_t kMaxPilotsScript[] =
    "\x8d\x58" "MAX OF 6 PILOTS" TEXT_VM_AT("\x95", "\x58") "EXCEEDE\xc4";

static const uint8_t kEnrolPilotScript[] =
    "\x8d\x58" "ENROL PILOT?" TEXT_VM_AT("\x95", "\x58") "(Y/N\xa9";

static const uint8_t kRetirePilotScript[] =
    "\x8d\x58" "RETIRE? (Y/N\xa9";

static const uint8_t kServiceFileOkScript[] =
    "\x8d\x58" "SERVICE FILE OK" TEXT_VM_AT("\x95", "\x58") "PRESS A KE\xd9";

// This one ends with the colours of the rank cursor. A second cursor, at the
// rank that the pilot has now, is drawn right after it.
static const uint8_t kPromotePilotScript[] =
    "\x8d\x58" "PROMOTE? (Y/N)" TEXT_VM_END_COLORS("\x01", "\x06");

// Puts the active slot's pilot on the enrol page. `prior_slot` is the active
// slot from when the page was opened, to go back to on Esc.
static inline void PreparePilotSelectionRedraw(uint8_t prior_slot) {
  PilotSelectionInitializeForRedraw();
  g_pilot_selection.prior_slot = prior_slot;
  DrawPilotRankCursor(0);
  PilotSelectionLoadCurrentSlot();
}

// asm: CheatPilotName e97e..e987
// A pilot with this name turns the cheat on.
static const uint8_t CheatPilotName[] = "LET DAY=1";

// asm: CheckForCheatName e3a6..e3bd -> SwapDrawPageWithSavedPage
// Turns the cheat on if the player has confirmed the name for it, with Enter or
// F10. It does not matter what happens to the pilot afterwards. Every way out
// of the enrol page must come through here, because this also sends drawing
// back to the hidden page.
static void CheckForCheatName(uint8_t confirmed) {
  if (confirmed &&
      g_pilot_selection.input_length == sizeof(CheatPilotName) - 1 &&
      memcmp(g_pilot_selection.input, CheatPilotName,
             sizeof(CheatPilotName) - 1) == 0) {
    g_cheat_mode_flag = 0xff;
  }
  SwapDrawPageWithSavedPage();
}

// Shows the enrol page afresh.
static inline void RestartPilotSelection(uint16_t prior_slot,
                                         uint8_t confirmed) {
  CheckForCheatName(confirmed);
  EnterPilotSelectionPage();
  PreparePilotSelectionRedraw(prior_slot);
}

static uint8_t PromptYesNo(void);

// asm: SelectPilot e19f..e3a6 -> CheckForCheatName
// asm: BackspaceInputField e3db..e3e5
// asm: AppendCharToInputField e3e5..e3ee
// The enrol page. Up and Down step through the pilots in the log, and F1..F5
// put the cursor on a rank. Enter plays the pilot whose name is shown, or
// enrols one whose name was typed, and F10 retires a pilot. Esc leaves things
// as they are.
//
// This function draws, asks and waits. What a key does to the pilots is in
// f_pilot.c.
static void RunSelectPilot(void) {
  uint16_t prior_slot = g_pilot_log.layout.active_slot;

  EnterPilotSelectionPage();
  PreparePilotSelectionRedraw(prior_slot);
  DrawPilotEditingState();
  for (;;) {
    uint8_t key = ReadMenuKey();
    uint8_t phase;
    uint8_t confirmed = 0;

    // Each of these keys must erase the old name or cursor before it changes
    // them, or they stay on the screen.
    if (key == kKeyDown || key == kKeyUp || (key >= kKeyF1 && key <= kKeyF5)) {
      WaitForVBlank();
      if (key < kKeyF1) {
        DrawPilotInput(0);
      }
      DrawPilotRankCursor(0);
      if (key < kKeyF1) {  // Up or Down
        PilotSelectionSelectSlotByStep(key == kKeyDown ? -1 : 1);
        PilotSelectionLoadCurrentSlot();
      } else {
        g_pilot_selection.selected_rank = key & 0x7f;
      }
      DrawPilotEditingState();
      continue;
    }
    if (key == kKeyBackspace) {
      // From now on typing adds to the name instead of replacing it.
      g_pilot_selection.next_key_starts_new_name = 0;
      if (g_pilot_selection.input_length != 0) {
        TextVmEraseCharAndStepBack('`');
        TextVmEraseCharAndStepBack(
            g_pilot_selection.input[--g_pilot_selection.input_length]);
        DrawPilotEditingState();
      }
      continue;
    }
    {
      uint8_t normalized_key = key;

      if (PilotNormalizeTextKey(&normalized_key)) {
        if (g_pilot_selection.next_key_starts_new_name) {
          // The first character of a new name.
          WaitForVBlank();
          DrawPilotInput(0);
          DrawPilotRankCursor(0);
        } else if (g_pilot_selection.input_length >= PILOT_NAME_CAPACITY) {
          continue;
        } else {
          TextVmEraseCharAndStepBack('`');
        }
        PilotSelectionAppendKey(normalized_key);
        DrawPilotEditingState();
        continue;
      }
    }
    // Enter and F10 confirm the name.
    if ((key == kKeyEnter || key == kKeyF10) &&
        g_pilot_selection.input_length != 0) {
      WaitForVBlank();
      TextVmEraseCharAndStepBack('`');
      confirmed = 1;
    }
    phase = PilotSelectionHandleKey(key);
    if (phase == kPilotSelectionFull) {
      (void)TextVmRunScriptInProportionalFont(kMaxPilotsScript);
      (void)WaitKbOrJoystickNonSticky(SECONDS(2));
      goto restart;
    }
    if (phase == kPilotSelectionServiceFile) {
      // A pilot of the log. The cursor goes back to the pilot's own rank.
      (void)TextVmRunScriptInProportionalFont(kServiceFileOkScript);
      DrawPilotRankCursor(0);
      g_pilot_selection.selected_rank = g_pilot_selection.active.rank;
      DrawPilotRankCursor(0x0601);
      (void)WaitKbOrJoystickNonSticky(SECONDS(5));
      goto done;
    }
    if (phase == kPilotSelectionEditing) {
      // The page starts over after Esc with no active pilot to go back to, and
      // after F10 on a name that no active pilot has. Any other key is ignored.
      if (key == kKeyEscape ||
          (key == kKeyF10 && g_pilot_selection.input_length != 0)) {
        goto restart;
      }
      continue;
    }
    if (phase == kPilotSelectionConfirmEnroll) {
      (void)TextVmRunScriptInProportionalFont(kEnrolPilotScript);
    } else if (phase == kPilotSelectionConfirmRetire) {
      (void)TextVmRunScriptInProportionalFont(kRetirePilotScript);
    } else if (phase == kPilotSelectionConfirmPromotion) {
      (void)TextVmRunScriptInProportionalFont(kPromotePilotScript);
      DrawPilotRankCursorForRank(g_pilot_selection.active.rank);
    }
    if (phase < kPilotSelectionServiceFile) {
      // One of the three questions.
      if (PilotSelectionAnswer(PromptYesNo()) == kPilotSelectionEditing) {
        goto restart;
      }
      if (phase == kPilotSelectionConfirmEnroll) {
        g_menu_session.WarUpdatePendingFlag = 1;
      }
    }
  done:
    // Whoever plays now has not chosen a mission yet (LoadPilotFromLogSlot,
    // e8f6).
    if (g_pilot_selection.phase != kPilotSelectionCancelled) {
      g_menu_session.Smc_CurrentMissionId = 0;
    }
    CheckForCheatName(confirmed);
    return;
  restart:
    RestartPilotSelection(prior_slot, confirmed);
    DrawPilotEditingState();
  }
}

static const uint8_t kChooseWarTheatreScript[] =
    "\x18\x20" "CHOOSE YOUR WAR THEATRE" TEXT_VM_AT("\x38", "\x20")
    "1: AMERICAN DESERT" TEXT_VM_NEWLINE "2: PACIFIC" TEXT_VM_SCENARIO
    TEXT_VM_NEWLINE "3: MIDDLE EAST CONFLICT" TEXT_VM_NEWLINE
    "4: EUROPEAN BATTLEGROUN\xc4";

// asm: ChooseYourScenario dc02..dc05 -> ChooseYourWarTheatre
// asm: ChooseYourWarTheatre dc05..dc89
// The page to choose a war theatre. The choice is saved with the pilot, and
// takes effect when the player goes to Mission Control or a Zulu Alert.
static inline void ChooseYourWarTheatre(void) {
  BlitMenuBackground();
  (void)TextVmRunScriptInBigFont(kChooseWarTheatreScript);
  FlipPageAndUpdatePalette();
  for (;;) {
    uint8_t option;
    enum MenuInputStatus input =
        SelectMenuOption(ReadMenuKey(), kMenuTheatreOptionCount, &option);

    if (input == kMenuInputEscape) {
      return;
    }
    if (input == kMenuInputOption) {
      g_pilot_selection.active.selected_theatre = option;
      SaveActivePilotRecord();
      return;
    }
  }
}

static const uint8_t kChooseYourPlaneScript[] =
    "\x10\x30" "CHOOSE YOUR PLANE" TEXT_VM_AT("\xb0", "\x28") "1:F22"
    TEXT_VM_COLUMN("\x64") "2:F2\xb9";

// asm: SelectPlane e106..e10f -> ChooseYourPlane
// asm: ChooseYourPlane e10f..e14e
// The page to choose the F-22 or the F-29.
static inline void ChooseYourPlane(void) {
  BlitMenuBackground();
  DrawPlaneSelectionArt(1);
  (void)TextVmRunScriptInBigFont(kChooseYourPlaneScript);
  FlipPageAndUpdatePalette();
  for (;;) {
    uint8_t option;
    enum MenuInputStatus input =
        SelectMenuOption(ReadMenuKey(), kMenuPlaneOptionCount, &option);

    if (input == kMenuInputEscape) {
      return;
    }
    if (input == kMenuInputOption) {
      // 0 or 4, as in enum PilotAircraft.
      g_menu_session.selected_plane_type = option << 2;
      return;
    }
  }
}

// Where the description of a store goes on the armament page.
static const uint8_t kArmamentPanelScript[] =
    "\xa0\x28" TEXT_VM_END_LINE_HEIGHT("\x0c");

// The descriptions of the ten stores, and after them, as number 10, what the
// keys do. The last character of each has bit 7 set.
static const uint8_t WeaponLongNamePanelScriptList[] =
    "AIAAM FIREBOLT" TEXT_VM_NEWLINE "LONG RANGE" TEXT_VM_NEWLINE
    "\xeb" /* FIRE_AND_FORGET */ "AMRAAM 130A" TEXT_VM_NEWLINE "MEDIUM RANGE"
    TEXT_VM_NEWLINE "\xeb" /* FIRE_AND_FORGET */ "AIM 9M R" TEXT_VM_NEWLINE
    "SHORT RANGE" TEXT_VM_NEWLINE "SIDEWINDE\xd2" "ASRAAM N" TEXT_VM_NEWLINE
    "ADVANCED SHORT RANGE" TEXT_VM_NEWLINE "\xec" /* MISSILE */ "BACKWINDER 9X"
    TEXT_VM_NEWLINE "SHORT RANGE" TEXT_VM_NEWLINE "REAR FIRING "
    "\xec" /* MISSILE */ "MAVERICK AGM 1" TEXT_VM_NEWLINE "AIR TO SURFACE"
    TEXT_VM_NEWLINE "\xec" /* MISSILE */ "CSW" TEXT_VM_NEWLINE "CONVENTIONAL"
    TEXT_VM_NEWLINE "STAND OFF WEAPO\xce" "MRASM AGM 109H" TEXT_VM_NEWLINE
    "CRUISE " "\xec" /* MISSILE */ "ASALM BDM" TEXT_VM_NEWLINE "POWERFUL"
    TEXT_VM_NEWLINE "CRUISE " "\xec" /* MISSILE */ "2090LB FUEL POD"
    TEXT_VM_NEWLINE "EXTRA FUEL" TEXT_VM_NEWLINE "FOR LONG " TEXT_VM_MISSION
    "\xd3" "1-0" TEXT_VM_COLON_SELECT "WEAPONS" TEXT_VM_NEWLINE
    "CTRL 1-0: DESELECT" TEXT_VM_NEWLINE "ENTER: WHEN DON\xc5";

// Pounds.
static const uint8_t LoadoutWeightUnitLabel[] =
    "L\xc2";

// A glyph routine that leaves out the first character and draws the rest in
// the big font. The weight never needs the first of its six digits.
// (SkipLeadingDigit, de0a.)
static void SkipLeadingDigit(uint8_t character) {
  (void)character;
  g_text.glyph = TextVmBlitGlyphBig;
}

// Draws the armament page and shows it. `panel` says which store to describe,
// 0..9, or 10 for what the keys do.
static void RedrawAndFlipArmamentPage(uint16_t panel) {
  const ArmamentLoadout *loadout = &g_armament_loadout;
  const uint8_t *abbreviation = WeaponMenuAbbrevScriptList;
  uint16_t x;
  uint8_t option;
  uint16_t lower_x;
  uint16_t pylon;

  BlitMenuBackground();
  DrawPlaneSelectionArt(0);
  MenuBindBlit(Seg6At(0));
  // The ten stores, in two columns of five on the side of the page that the
  // aircraft leaves free: x = 8 and 96 beside the F-29, 144 and 232 beside the
  // F-22. Each has its key, a picture, a short name and how many are loaded.
  x = g_menu_session.selected_plane_type != 0 ? (uint16_t)-80 : 56;
  option = 0;
  for (;;) {
    uint16_t y = 15;

    x += 88;
    do {
      uint16_t count;

      g_text.cursor_x = x;
      g_text.cursor_y = y;
      TextVmBlitGlyphBig(option == 9 ? '0' : '1' + option);
      TextVmBlitGlyphBig(':');
      MenuBlitVia(BlitSpriteEvenWidth,
                  (kArmamentSpriteFirstOffset +
                   (uint16_t)option * kArmamentSpriteStride),
                  (y - 9), (x + 16), kArmamentSpriteWidthGroups,
                  kArmamentSpriteRows);
      g_text.glyph = TextVmBlitGlyphBig;
      g_text.cursor_x = x + 32;
      g_text.cursor_y = y - 6;
      abbreviation = TextVmRunChunk(abbreviation);
      count = loadout->weapon_counts[option];
      g_text.cursor_x = x + 32;
      g_text.cursor_y = y + 5;
      TextVmDrawTwoDigits(count);
      y += 30;
      ++option;
    } while (y < 164);
    if (option > 9) {
      break;
    }
  }
  (void)TextVmRunScriptInBigFont(kArmamentPanelScript);
  (void)TextVmRunNthChunk(WeaponLongNamePanelScriptList, (uint8_t)panel);
  // In the free corner at the bottom: the weight as five digits and LB, and
  // below it how many stores hang on each pylon.
  lower_x = g_menu_session.selected_plane_type != 0 ? 8 : 256;
  g_text.cursor_x = lower_x;
  g_text.cursor_y = 184;
  for (pylon = 0; pylon < kArmamentPylonCount; ++pylon) {
    TextVmRunByte(loadout->PylonLoadoutCountsAscii[pylon]);
  }
  g_text.cursor_x = lower_x;
  g_text.cursor_y = 160;
  g_text.glyph = SkipLeadingDigit;
  TextVmDrawSixDigits(loadout->LoadoutWeightTotal);
  (void)TextVmRunChunk(LoadoutWeightUnitLabel);
  // The picture between the two.
  MenuBindBlit(g_text.font_resource);
  MenuBlitStencil(0x2694, 172, lower_x, 7, 11, 0, 4, 8);
  FlipPageAndUpdatePalette();
}

// asm: SelectArmament dcb5..de1e
// asm: CopyLoadoutAndGetFuelPodCount e0ac..e0bd
// The armament page. A store's key puts one more on the aircraft, and with
// Ctrl takes one off. Backspace takes everything off. Enter keeps the changes
// and Esc drops them. The weight is only shown: nothing limits it.
static inline void SelectArmament(void) {
  memcpy(&g_armament_loadout, g_pilot_log.bytes + PILOT_LOG_LOADOUT_OFFSET,
         PILOT_LOG_LOADOUT_SIZE);
  RedrawAndFlipArmamentPage(10);
  for (;;) {
    uint8_t key;
    uint8_t option;
    enum MenuInputStatus input;
    enum ArmamentSelectStatus select_status;

    key = ReadMenuKey();
    if (key == kKeyEnter) {
      memcpy(g_pilot_log.bytes + PILOT_LOG_LOADOUT_OFFSET, &g_armament_loadout,
             PILOT_LOG_LOADOUT_SIZE);
      return;
    }
    if (key == kKeyBackspace) {
      ClearLoadout(&g_armament_loadout);
      RedrawAndFlipArmamentPage(10);
      continue;
    }
    input = SelectMenuOption(key, kArmamentWeaponOptionCount, &option);
    if (input == kMenuInputEscape) {
      return;
    }
    if (input != kMenuInputOption) {
      continue;
    }
    if ((g_input_state.KbKeysDown[3] & 4) != 0) {  // Ctrl
      select_status = RemoveWeaponFromLoadout(&g_armament_loadout, option);
    } else {
      select_status = SelectArmamentOption(&g_armament_loadout, option);
    }
    // If no pylon had room, or none carried the store, nothing changes.
    if (select_status == kArmamentSelectAdded ||
        select_status == kArmamentSelectRemoved) {
      RedrawAndFlipArmamentPage(option);
    }
  }
}

void LoadCurrentMissionState(uint8_t state[kCampaignMissionCount]) {
  memset(state, 0, kCampaignMissionCount);
  PilotLogLoadMissionBits(state);
}

// (SyncTheatre, dc8c.)
void SyncTheatre(uint8_t theatre) {
  if (theatre == g_menu_session.CurrentTheatreIndex) {
    return;
  }
  g_menu_session.CurrentTheatreIndex = theatre;
  g_menu_session.WarUpdatePendingFlag = 1;
  g_menu_session.Smc_CurrentMissionId = 0;
  // Base 0 of Arizona is closed.
  g_menu_session.Smc_CurrentBaseIndex = theatre == 0 ? 1 : 0;
  ReadMenuResource(kTopoMapResourceBase | theatre, Seg7At(0), 0);
}

// asm: SyncPilotTheatre dc89..dcb5
void SyncPilotTheatre(void) {
  SyncTheatre(g_pilot_selection.active.selected_theatre);
}

// Mission Control's options. The sixth is there only once a mission is chosen,
// and the mission's code name follows it.
static const uint8_t kMissionControlScript[] =
    "\x24\x38" TEXT_VM_COLORS("\x05", "\x0d") TEXT_VM_MISSION " CONTROL"
    TEXT_VM_COLORS("\x06", "\x0e") TEXT_VM_LINE_HEIGHT("\x0c")
    TEXT_VM_AT("\x42", "\x2c") "1:\x15" "CHOOSE " TEXT_VM_MISSION
    TEXT_VM_NEWLINE "2:\x0f" "DISPLAY WAR UPDATE" TEXT_VM_NEWLINE
    "3:\x0fSELECT BASE" TEXT_VM_NEWLINE "4:\x0fVIEW PILOT'S LOG"
    TEXT_VM_NEWLINE "5:\x0f" "EXIT " TEXT_VM_MISSION " CONTRO\xcc";

static const uint8_t kAcceptMissionScript[] =
    "\x7e\x2c" "6:\x0f" "ACCEPT-\xa0";

static inline void DrawAndFlipMissionControlPage(void) {
  DrawPageFrameAndScript(kMissionControlScript);
  if (g_menu_session.Smc_CurrentMissionId != 0) {
    (void)TextVmRunScriptInCurrentFont(kAcceptMissionScript);
    (void)TextVmRunNthChunk(MissionCodenamePool,
                            (uint8_t)(g_menu_session.Smc_CurrentMissionId - 1));
  }
  SetCampaignPaletteAndFlip();
}

// (LoadCurrentPilotFromLog, e8f1.)
void LoadCurrentPilotFromLog(void) {
  PilotLogReadRecord(g_pilot_log.layout.active_slot, &g_pilot_selection.active);
  LoadCurrentMissionState(g_menu_session.mission_state);
  g_menu_session.Smc_CurrentMissionId = 0;
}

// (LoadMissionAndFly, eccc.)
enum MenuStatus RunMissionFlight(uint8_t theatre, MissionFlightResult *result) {
  PilotRecord *record = &g_pilot_selection.active;
  MissionLaunchRequest request;
  int run_status;

  request.loadout =
      (const ArmamentLoadout *)(g_pilot_log.bytes + PILOT_LOG_LOADOUT_OFFSET);
  request.mission_id = g_menu_session.Smc_CurrentMissionId;
  request.theatre = theatre;
  request.base_index = g_menu_session.Smc_CurrentBaseIndex;
  request.aircraft = g_menu_session.selected_plane_type;
  request.pilot_rank = record->rank;
  request.campaign_phase = record->campaign_phase[theatre];
  request.war_outcome = record->war_outcome[theatre];
  request.comms_baud_rate_index =
      g_pilot_log.bytes[PILOT_LOG_COMMS_BAUD_OFFSET];
  // The flight's art takes the place of the main menu's picture and of the
  // F-22's. EnterMainMenu loads them again, but nothing before it does.
  run_status = RunCampaignMission(&request, result);
  g_menu_session.CurrentTheatreIndex = theatre;
  return run_status != kMissionRunOk ? kMenuMissionFailed : kMenuOk;
}

// Flies the chosen mission and shows the debrief.
static enum MenuStatus LoadMissionAndFly(uint8_t theatre) {
  PilotRecord *record = &g_pilot_selection.active;
  MissionFlightResult result;

  if (RunMissionFlight(theatre, &result) != kMenuOk) {
    return kMenuMissionFailed;
  }
  record->aircraft_kills = record->aircraft_kills + result.mission_kills;
  RunDebrief(&result);
  return kMenuOk;
}

// Where the caption goes under the picture, and its colours.
static const uint8_t kBaseCaptionScript[] =
    "\xc1\x01" TEXT_VM_END_COLORS("\x08", "\x0f");

// asm: SkipGlyphsThroughColon e820..e828
// A glyph routine that leaves out everything up to a ':' and draws the rest in
// the proportional font. In the list of bases each name starts with its key,
// as in "1:", which the caption does not want.
static void SkipGlyphsThroughColon(uint8_t character) {
  if (character == ':') {
    g_text.glyph = TextVmBlitGlyphProportional;
  }
}

// asm: ShowBaseAndStartMission e6ab..e6f3 -> LoadMissionAndFly
// Shows a picture of the theatre with the names of the base and the theatre
// under it. Esc goes back to Mission Control. Any other key, or two minutes
// without one, starts the mission.
static inline enum MenuStatus ShowBaseAndStartMission(void) {
  uint8_t theatre = g_menu_session.CurrentTheatreIndex;
  uint16_t input;

  BlitFullScreenImageResource(kTheatreBackdropResourceBase + theatre);
  SelectPalette(kMissionStartPalettes, theatre);
  (void)TextVmRunScriptInProportionalFont(kBaseCaptionScript);
  g_text.glyph = SkipGlyphsThroughColon;
  (void)TextVmRunNthChunk(TheatreBaseNamesPool[theatre],
                          g_menu_session.Smc_CurrentBaseIndex);
  g_text.glyph(',');
  g_text.cursor_x += 4;
  DrawCurrentTheatreName(2);
  input = FlipPageAndWaitForInput();
  if ((uint8_t)input == kKeyEscape) {
    return kMenuOk;
  }
  // The way the player starts the mission decides what flies the aircraft: the
  // joystick is used only if one of its buttons was pressed here.
  DisableJoystickIfNoCarry((input >> 8) == 0);
  Sfx(kSfxResetAllVoices);  // no music during the flight
  return LoadMissionAndFly(theatre);
}

static const uint8_t kZuluAlertScript[] =
    "\x24\x3d" TEXT_VM_COLORS("\x05", "\x0d") "ZULU ALERT"
    TEXT_VM_COLORS("\x06", "\x0e") TEXT_VM_LINE_HEIGHT("\x0c")
    TEXT_VM_AT("\x42", "\x08") "MULTIPLE BANDITS " TEXT_VM_HAVE
    "LAUNCHED A MASSIVE" TEXT_VM_NEWLINE
    "AERIAL ONSLAUGHT AGAINST ALL FRIENDLY" TEXT_VM_NEWLINE
    "FORCES. HEAVY DAMAGE HAS BEEN SUSTAINED." TEXT_VM_NEWLINE "WE "
    TEXT_VM_HAVE "LOST CONTROL OF " TEXT_VM_THE "SKIES. ENGAGE" TEXT_VM_NEWLINE
    "AND DESTROY ANY BOGIES." TEXT_VM_NEWLINE "CRASH AND BURN COMMANDER!"
    TEXT_VM_NEWLINE TEXT_VM_NEWLINE "MESSAGE ENDS. . . \xae";

// Comes to the main menu from outside: starts its music, and loads the art that
// a flight may have replaced, the menu's background and the pictures of the
// aircraft. The menu's own pages go back to it without this.
static void EnterMainMenu(void) {
  Sfx(kSfxPlayScore | kSfxScoreMainMenu);
  ReadMenuResource(kMenuBackgroundResource, Seg2At(0),
                   kSeg2PrimaryResourceBuffer);
  ReadMenuResource(kMenuAuxiliaryResource, Seg4At(0),
                   kMenuAuxiliaryResourceOffset);
  FloppyMotorOff();
}

// asm: ShowZuluAlertAndStartMission e6f3..e820 -> LoadMissionAndFly
// Zulu Alert: a dogfight against many enemies, for a score that is shown and
// then forgotten. The briefing comes first. Esc goes back to the main menu, and
// any other key, or two minutes without one, starts the flight.
//
// Everyone flies it as a captain with no kills and no score. The debrief puts
// the pilot's own record back from the log.
static inline enum MenuStatus ShowZuluAlertAndStartMission(void) {
  PilotRecord *record = &g_pilot_selection.active;
  enum MenuStatus status;
  uint16_t input;

  DrawPageFrameAndScript(kZuluAlertScript);
  SetCampaignPaletteAndFlip();
  input = WaitKbOrJoystickPressedOr2min();
  if ((uint8_t)input == kKeyEscape) {
    return kMenuOk;
  }
  // As before a mission: a joystick button here means flying by joystick.
  DisableJoystickIfNoCarry((input >> 8) == 0);
  Sfx(kSfxResetAllVoices);  // no music during the flight
  // The debrief shows the pilot's own rank again, so keep it.
  g_pilot_selection.selected_rank = record->rank;
  record->rank = 1;  // captain
  record->aircraft_kills = 0;
  SyncPilotTheatre();
  g_menu_session.Smc_CurrentMissionId = kMissionZuluAlert;
  record->score_lo = 0;
  record->score_hi = 0;
  status = LoadMissionAndFly(g_menu_session.CurrentTheatreIndex);
  if (status == kMenuOk) {
    EnterMainMenu();
  }
  return status;
}

// asm: MissionControlPage e5da..e68e
// The pilot's record is written to the log each time the page is shown.
enum MenuStatus MissionControlPage(void) {
  for (;;) {
    uint8_t option;
    uint8_t option_count = g_menu_session.Smc_CurrentMissionId == 0 ? 5 : 6;
    enum MenuStatus status;

    SaveActivePilotRecord();
    DrawAndFlipMissionControlPage();
    for (;;) {
      enum MenuInputStatus input =
          SelectMenuOption(ReadMenuKey(), option_count, &option);

      if (input == kMenuInputNone) {
        continue;
      }
      if (input == kMenuInputEscape) {
        return kMenuOk;
      }
      switch (option) {
        case 0:
          ShowMissionSelectPage();
          break;
        case 1:
          DisplayWarUpdate();
          break;
        case 2:
          SelectBase();
          break;
        case 3:
          ViewPilotsLog();
          break;
        case 4:
          return kMenuOk;
        default:
          // ACCEPT, which is there only once a mission is chosen.
          status = ShowBaseAndStartMission();
          if (status != kMenuOk) {
            return status;
          }
          if (g_menu_session.debrief_requires_pilot_selection) {
            // The pilot's career is over. The player needs another one, and
            // then goes to the main menu.
            g_menu_session.debrief_requires_pilot_selection = 0;
            RunSelectPilot();
            return kMenuOk;
          }
          break;
      }
      break;
    }
  }
}

static const uint8_t kTopGunTitleScript[] =
    "\x12\x28" TEXT_VM_COLORS("\x0b", "\x0f") "RETALIATOR TOP GUN\xd3";

// The ranks in the Top Guns table. The bytes 0x15 and 0x19 move the pen on, so
// that the short ones stand in the middle of the column.
static const uint8_t TopGunRankChunkTable[] =
    "1ST L\xd4" "\x19" "CAP\xd4" "\x15\x15MA\xca" "LT CO\xcc" "\x15\x15"
    "CO\xcc";

// In the order of enum PilotStatus.
static const uint8_t TopGunStatusChunkTable[] =
    "ACTIV\xc5" "MI\xc1" "BUSTE\xc4" "RETIRE\xc4" "KILLE\xc4";

// asm: ViewTopGunPilots d766..d769 -> DrawTopGunTable
// asm: DrawTopGunTable d769..d803
// Shows the ten best pilots until a key is pressed, or for two minutes.
static inline void ShowTopGunPage(void) {
  uint16_t row;

  BlitMenuBackground();
  (void)TextVmRunScriptInBigFont(kTopGunTitleScript);
  for (row = 0; row < PILOT_LOG_TOP_GUN_COUNT; ++row) {
    const PilotTopGunEntry *entry =
        (const PilotTopGunEntry *)(g_pilot_log.bytes +
                                   PILOT_LOG_TOP_GUN_OFFSET +
                                   row * PILOT_TOP_GUN_SIZE);

    g_text.cursor_y = 44 + row * 15;
    g_text.cursor_x = 16;
    g_text.glyph = TextVmBlitGlyphBig;
    (void)TextVmRunNthChunk(TopGunRankChunkTable, entry->rank);
    g_text.cursor_x = 72;
    (void)TextVmRunChunk(entry->pilot_name);
    g_text.cursor_x = 184;
    TextVmDrawSixDigits(((uint32_t)entry->score_hi << 16) | entry->score_lo);
    g_text.cursor_x = 248;
    (void)TextVmRunNthChunk(TopGunStatusChunkTable, entry->status);
  }
  FlipPageAndUpdatePalette();
  (void)WaitKbOrJoystickPressedOr2min();
}

static const uint8_t kThenPressAKeyScript[] =
    "\x6c\x32" "THEN PRESS A KE\xd9";

// asm: ShowTextPageAndWaitForKey d9cd..da09
// Shows a page with one message and THEN PRESS A KEY under it, and returns the
// key. It waits as long as it takes. A mouse or joystick button will do too,
// and counts as a key other than Esc.
//
// A script that ends by setting both colours to 0 asks for no key. Then the
// page is only drawn, not shown, and the result is KEYBOARD_NO_KEY.
static uint8_t ShowTextPageAndWaitForKey(const uint8_t *script) {
  uint16_t input;

  ClearDrawPage();
  g_text.glyph_colors = 0x0e06;
  DrawPageBorder();
  (void)TextVmRunScriptInProportionalFont(script);
  if (g_text.glyph_colors == 0) {
    return KEYBOARD_NO_KEY;
  }
  (void)TextVmRunScriptInCurrentFont(kThenPressAKeyScript);
  SetCampaignPaletteAndFlip();
  do {
    input = WaitKbOrJoystickPressedOr2min();
  } while (input == kWaitTimedOut);
  return input;
}

// asm: PromptYesNo d9ba..d9cd
// Waits for Y, N or Esc. Returns 1 for Y.
static uint8_t PromptYesNo(void) {
  for (;;) {
    uint8_t key = ReadMenuKey();

    if (key == kKeyEscape) {
      return 0;
    }
    key &= 0xdf;
    if (key == 'N') {
      return 0;
    }
    if (key == 'Y') {
      return 1;
    }
  }
}

static const uint8_t kLoadingDataScript[] =
    "\x60\x3a" "LOADING DATA" TEXT_VM_END_COLORS("\x00", "\x00");

// asm: ShowLoadingData db02..db19 -> SetCampaignPaletteAndFlip
static void ShowLoadingData(void) {
  (void)ShowTextPageAndWaitForKey(kLoadingDataScript);
  SetCampaignPaletteAndFlip();
}

// The game came on two 5.25" disks, with a resource file on each, or on one
// 3.5" disk. The number of the 5.25" disk is written into this text, over the
// second blank after its DISK.
static uint8_t g_insert_disk_script[] =
    "\x60\x1e" "INSERT 5.25\" DISK " "  OR 3.5\" DISK \xb1";
enum {
  kInsertDiskDigitIndex = 20
};  // counted with the two position bytes

// asm: PrintInsertDiskAndResumeLoading dacb..db02 -> none: the handler
//   returns to ReadResourceFromRetalFile, whose loop retries the load (D019)
void PrintInsertDiskAndResumeLoading(uint16_t selector) {
  g_insert_disk_script[kInsertDiskDigitIndex] = (HiU8(selector) >> 1) + '1';
  (void)ShowTextPageAndWaitForKey(g_insert_disk_script);
  ShowLoadingData();
}

// The pages for an error while the log is being saved.
static const uint8_t kErrorWhileSavingScript[] =
    "\x48\x30" TEXT_VM_COLORS("\x05", "\x0d") "ERROR WHILE SAVING"
    TEXT_VM_COLORS("\x06", "\x0e") TEXT_VM_AT("\x60", "\x0c")
    "INSERT A DIFFERENT" "\xfb" /* DISK_TO_STORE */;

static const uint8_t kDiskWriteProtectedScript[] =
    "\x48\x2d" TEXT_VM_COLORS("\x05", "\x0d") "DISK WRITE PROTECTED"
    TEXT_VM_COLORS("\x06", "\x0e") TEXT_VM_AT("\x60", "\x12")
    "WRITE ENABLE, OR INSERT ANOTHER DIS\xcb";

static const uint8_t kDiskMissingScript[] =
    "\x48\x3d" TEXT_VM_COLORS("\x05", "\x0d") "DISK MISSING"
    TEXT_VM_COLORS("\x06", "\x0e") TEXT_VM_AT("\x60", "\x10") "INSERT CORRECT"
    "\xfb" /* DISK_TO_STORE */;

// asm: DiskErrorDispatch da09..dacb
// Shows the page for the error and returns the key that answered it.
static inline uint8_t DiskErrorDispatch(enum PilotLogIoStatus io_status) {
  FloppyMotorOff();
  if (io_status == kPilotLogIoWriteProtected) {
    return ShowTextPageAndWaitForKey(kDiskWriteProtectedScript);
  }
  if (io_status == kPilotLogIoDiskMissing) {
    return ShowTextPageAndWaitForKey(kDiskMissingScript);
  }
  return ShowTextPageAndWaitForKey(kErrorWhileSavingScript);
}

static const uint8_t kStoringLogScript[] =
    "\x54\x3c" "STORING LOG" TEXT_VM_END_COLORS("\x00", "\x00");

static const uint8_t kEnsureCorrectDiskScript[] =
    "\x54\x31" "ENSURE THIS IS " TEXT_VM_THE TEXT_VM_AT("\x60", "\x1c")
    "CORRECT" "\xfb" /* DISK_TO_STORE */;

static const uint8_t kDiskFullScript[] =
    "\x48\x40" TEXT_VM_COLORS("\x05", "\x0d") "DISK FULL!"
    TEXT_VM_COLORS("\x06", "\x0e") TEXT_VM_AT("\x60", "\x0c")
    "INSERT A DIFFERENT" "\xfb" /* DISK_TO_STORE */;

static const uint8_t kQuitToDosScript[] =
    "\x60\x3d" "QUIT TO DOS?" TEXT_VM_AT("\x6c", "\x40") "YES OR NO"
    TEXT_VM_END_COLORS("\x00", "\x00");

static const uint8_t kLogNotStoredScript[] =
    "\x48\x36" TEXT_VM_COLORS("\x05", "\x0d") "LOG NOT STORE\xc4";

// asm: SaveLogAndExit d872..d9ba
// Saves the pilot log and asks QUIT TO DOS? Returns 1 for yes. After an error
// the player can change the disk and try again, or give up with Esc and see LOG
// NOT STORED with the question.
//
// The log is looked for in the game directory. The original's second place,
// \RETAL, never has one here (i_pilot.c). If there is no log the player is
// asked for the right disk, and only the second try makes a new file.
static uint8_t SaveLogAndExit(void) {
  uint16_t log_not_stored = 0;
  uint16_t create_missing = 0;

  for (;;) {
    enum PilotLogIoStatus io_status;
    uint8_t key;

    (void)ShowTextPageAndWaitForKey(kStoringLogScript);
    SetCampaignPaletteAndFlip();
    PilotLogUpdateCrc();
    io_status = PilotLogWriteDos(PILOT_LOG_RELATIVE_PATH, g_pilot_log.bytes,
                                 PILOT_LOG_LENGTH, 0);
    if (io_status == kPilotLogIoOpenFailed) {
      io_status = PilotLogWriteDos(kPilotLogFullPath, g_pilot_log.bytes,
                                   PILOT_LOG_LENGTH, create_missing);
      if (io_status == kPilotLogIoOpenFailed && create_missing) {
        io_status = PilotLogWriteDos(PILOT_LOG_RELATIVE_PATH, g_pilot_log.bytes,
                                     PILOT_LOG_LENGTH, 1);
      }
    }
    if (io_status == kPilotLogIoOk || io_status == kPilotLogIoDiskFull) {
      FloppyMotorOff();
    }
    if (io_status == kPilotLogIoOk) {
      break;
    }
    if (io_status == kPilotLogIoOpenFailed && !create_missing) {
      create_missing = 1;
      FloppyMotorOff();
      key = ShowTextPageAndWaitForKey(kEnsureCorrectDiskScript);
    } else if (io_status == kPilotLogIoDiskFull) {
      key = ShowTextPageAndWaitForKey(kDiskFullScript);
    } else {
      key = DiskErrorDispatch(io_status);
    }
    if (key == kKeyEscape) {
      log_not_stored = 1;
      break;
    }
  }
  (void)ShowTextPageAndWaitForKey(kQuitToDosScript);
  if (log_not_stored) {
    (void)TextVmRunScriptInProportionalFont(kLogNotStoredScript);
  }
  SetCampaignPaletteAndFlip();
  return PromptYesNo();
}

static const uint8_t kInsertLogDiskScript[] =
    "\x60\x1e" "INSERT DISK CONTAINING " TEXT_VM_THE "LOG"
    TEXT_VM_AT("\x84", "\x19") "FIRST TIME PLAYERS PRESS ESCAPE"
    TEXT_VM_AT("\x90", "\x0f") "SEE \"READ.ME\" FILE FOR EXTRA FEATURE\xd3";

// asm: OpenAndReadPilotLog db19..dbfc
// Reads the pilot log from the game directory. \RETAL is tried next, as in the
// original, but never has one here (i_pilot.c). If there is none the player can
// press Esc to start with an empty log, or any other key to look again. A log
// that is damaged or too short is ignored without a word.
static inline void LoadPilotLog(void) {
  for (;;) {
    enum PilotLogIoStatus io_status = PilotLogReadDos(
        PILOT_LOG_RELATIVE_PATH, ScratchAt(0), PILOT_LOG_LENGTH);
    uint8_t key;

    if (io_status == kPilotLogIoOpenFailed) {
      io_status =
          PilotLogReadDos(kPilotLogFullPath, ScratchAt(0), PILOT_LOG_LENGTH);
    }
    if (io_status == kPilotLogIoOk || io_status == kPilotLogIoTrailingIgnored) {
      PilotLogAdopt(ScratchAt(0));
      return;
    }
    if (io_status == kPilotLogIoShortFile) {
      return;
    }
    // Found in neither place.
    FloppyMotorOff();
    key = ShowTextPageAndWaitForKey(kInsertLogDiskScript);
    if (key == kKeyEscape) {
      return;
    }
    ShowLoadingData();
  }
}

// asm: RunMainMenuAndGame d676..d766
// asm: EnrollToAirForce e199..e19f
// asm: DispatchToNthAddressAfterCall e4c5..e4ce
// First come the Pilot Authorisation page, the pilot log and the enrol page, in
// that order, and then the main menu. Esc in the main menu saves the log and
// offers to quit.
enum MenuStatus RunMainMenuAndGame(void) {
  enum MenuStatus status;

  memset(&g_menu_session, 0, sizeof(g_menu_session));
  g_menu_session.Smc_CurrentBaseIndex = 1;
  g_menu_session.CurrentTheatreIndex = kNoTheatre;
  RunPilotAuthorizationPrompt();
  LoadPilotLog();
  // The sound mode is in the log. The music gets a step louder.
  ApplySoundModeFromOptions();
  Sfx(kSfxSetMasterVolume | kSfxVolumePilotLog);
  // From here on, loaded resources are kept in memory.
  ResourceCacheReset();
  RunSelectPilot();
  Sfx(kSfxSetMasterVolume | kSfxVolumeFull);
  EnterMainMenu();
  status = kMenuOk;
  while (status == kMenuOk) {
    uint8_t option;
    enum MenuInputStatus input;

    DrawAndFlipMainMenuPage();
    do {
      input = SelectMenuOption(ReadMenuKey(), kMenuMainOptionCount, &option);
    } while (input == kMenuInputNone);
    if (input == kMenuInputEscape) {
      if (SaveLogAndExit()) {
        break;
      }
      continue;
    }
    switch (option) {
      case kMenuOptionEnrolToAirForce:
        RunSelectPilot();
        break;
      case kMenuOptionChooseYourScenario:
        ChooseYourWarTheatre();
        break;
      case kMenuOptionSelectPlane:
        ChooseYourPlane();
        break;
      case kMenuOptionSelectArmament:
        SelectArmament();
        break;
      case kMenuOptionViewTopGunPilots:
        ShowTopGunPage();
        break;
      case kMenuOptionZuluAlert:
        status = ShowZuluAlertAndStartMission();
        break;
      case kMenuOptionMissionControl:
        status = MissionControl();
        if (status == kMenuOk) {
          EnterMainMenu();
        }
        break;
      default:
        // kMenuOptionHeadToHead.
        status = RunHeadToHeadMenu();
        if (status == kMenuOk) {
          EnterMainMenu();
        }
        break;
    }
  }
  return status;
}
