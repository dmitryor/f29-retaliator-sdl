// v_video.c: Draws in two dimensions: the pages and the palette, pictures and
// sprites, and pixels, lines, circles, polygons and plot programs.
//
// v_video.h explains how to use it, and r_local.h does so for what only the
// 3-D view needs. Nothing here touches the adapter itself. All of that goes
// through i_video.h.

#include "v_video.h"

#include <stddef.h>
#include <string.h>

#include "m_math.h"
#include "retal.h"
#include "r_local.h"
#include "v_palette.h"
#include "i_dos.h"
#include "i_irq.h"
#include "i_video.h"

// BIOS mode 0x0d: 320 x 200, 16 colours, planar.
#define EGA_MODE_0D 0x0d

DisplayState g_display;

// The records are laid out as in the original. If one no longer is, the
// compiler stops here.
STATIC_ASSERT(sizeof(DrawPageState) == 11, DrawPageStateSizeCheck);
STATIC_ASSERT(offsetof(DrawPageState, control_readout_state) == 7,
              DrawPageStateControlReadoutOffsetCheck);
STATIC_ASSERT(offsetof(DrawPageState, system_readout_state) == 9,
              DrawPageStateSystemReadoutOffsetCheck);

STATIC_ASSERT(sizeof(VgaColor) == 3, VgaColorSizeCheck);
STATIC_ASSERT(offsetof(VgaColor, g) == 1, VgaColorGOffsetCheck);
STATIC_ASSERT(offsetof(VgaColor, b) == 2, VgaColorBOffsetCheck);
STATIC_ASSERT(sizeof(PaletteRgbBlock) == 48, PaletteRgbBlockSizeCheck);
STATIC_ASSERT(sizeof(PaletteAttrBlock) == 16, PaletteAttrBlockSizeCheck);
STATIC_ASSERT(sizeof(PalettePreset) == 64, PalettePresetSizeCheck);
STATIC_ASSERT(offsetof(PalettePreset, attr) == 48,
              PalettePresetAttrOffsetCheck);
STATIC_ASSERT(sizeof(PalettePatchEntry) == 4, PalettePatchEntrySizeCheck);
STATIC_ASSERT(offsetof(PalettePatchEntry, g) == 1,
              PalettePatchEntryGOffsetCheck);
STATIC_ASSERT(offsetof(PalettePatchEntry, b) == 2,
              PalettePatchEntryBOffsetCheck);
STATIC_ASSERT(offsetof(PalettePatchEntry, ega_reg) == 3,
              PalettePatchEntryEgaOffsetCheck);
STATIC_ASSERT(sizeof(CampaignPalettePatchSet) == 16,
              CampaignPalettePatchSetSizeCheck);

// What the 20 registers of the attribute controller are set to.
static const uint8_t kVgaPaletteAndAttributes[20] = {
    // Each of the 16 colours stands for itself.
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
    0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
    0x01,   // graphics, not text
    0x00,   // a black border
    0x0f,   // all four planes show
    0x00};  // the picture is not shifted sideways

static inline void BuildRowOffsetTable(uint16_t table[DISPLAY_HEIGHT]) {
  uint16_t row;
  uint16_t value;

  value = 0;
  for (row = 0; row < DISPLAY_HEIGHT; ++row) {
    table[row] = value;
    value += DISPLAY_WIDTH;
  }
}

// Fills in where the three pages are, 0x2000 bytes apart, with nothing on
// them. kSegments and kStarts are the same places, the one for writing and the
// other for the adapter, so they change together. The colour ramps below also
// go to these segments.
static void InitializeDrawPages(void) {
  static const uint8_t kMasks[DISPLAY_PAGE_COUNT] = {1, 2, 4};
  static const uint8_t kSegments[DISPLAY_PAGE_COUNT] = {0xa0, 0xa2, 0xa4};
  static const uint8_t kStarts[DISPLAY_PAGE_COUNT] = {0x00, 0x20, 0x40};
  uint8_t page;

  for (page = 0; page < DISPLAY_PAGE_COUNT; ++page) {
    DrawPageState *record = &g_display.DrawPageStateTable[page];
    record->page_mask = kMasks[page];
    record->draw_segment_high = kSegments[page];
    record->crtc_start_high = kStarts[page];
    record->panel_lamp_state = 0;
    record->message_offset = 0;
    record->throttle_bar_level = 0;
    record->fuel_bar_level = 0;
    record->control_readout_state = 0;
    record->system_readout_state = 0;
  }
}

// asm: WriteIndexedRegisters 625e..626d
// asm: SetupVideoAndBuildScanlineTable 6388..64e9
enum DisplayStatus SetupVideoAndBuildScanlineTable(uint8_t video_mode) {
  if (video_mode < kVideoModeEga) {
    return kDisplayUnsupportedVideo;
  }

  BuildRowOffsetTable(g_display.RowOffsetTable);
  InitializeDrawPages();
  g_display.active_draw_page = 0;
  g_display.displayed_page = 0;
  g_display.saved_draw_page = 0;
  g_display.video_mode = video_mode;
  g_display.palette_pending = 0;
  g_display.selected_palette = 0;
  g_display.load_strain_cache = 0x0101;

  PlatformSetVideoMode(EGA_MODE_0D);
  DisplayHwConfigureEgaVga(kVgaPaletteAndAttributes);
  DisplayHwInitializeColorRamp(0xa000);
  DisplayHwInitializeColorRamp(0xa200);
  DisplayHwInitializeColorRamp(0xa400);
  // The ramps leave the adapter in the masked state. All drawing starts from
  // the fill state.
  DisplayHwEndMasked();
  return kDisplayOk;
}

// The video segment of the draw page.
static uint16_t DrawSegment(void) {
  return (uint16_t)g_display.DrawPageStateTable[g_display.active_draw_page]
             .draw_segment_high
         << 8;
}

// The byte of a page that holds the pixel at (screen_x, screen_y).
static uint16_t FirstRowByte(uint16_t screen_y, uint16_t screen_x) {
  return (uint16_t)(g_display.RowOffsetTable[screen_y] + screen_x) >> 3;
}

// asm: ClearDrawPage 61d2..61db -> ClearRect
// asm: ClearRect 61db..6217
void ClearDrawPage(void) {
  DisplayHwClearRows(DrawSegment(), 0, DISPLAY_ROW_BYTES, DISPLAY_HEIGHT);
}

// asm: BlitInlineSpritePlanar 6680..6703
void BlitInlineSpritePlanar(const uint8_t *source, uint16_t source_offset,
                            uint16_t screen_y, uint16_t screen_x,
                            uint16_t width_groups, uint16_t rows) {
  uint16_t scaled;
  uint16_t row;
  uint16_t segment;
  uint16_t destination;

  if ((width_groups & 1) == 0) {
    BlitSpriteEvenWidth(source, source_offset, screen_y, screen_x, width_groups,
                        rows);
    return;
  }
  // 5/4 of the offset, because the mask makes five bytes of a group's four.
  scaled = source_offset + (source_offset >> 2);

  segment = DrawSegment();
  destination = FirstRowByte(screen_y, screen_x);
  source += scaled;
  DisplayHwBeginUnmasked();
  DisplayHwBeginSpriteColumns();
  for (row = 0; row < rows; ++row) {
    uint16_t column;

    // A group is five bytes: the mask, then one for each plane.
    for (column = 0; column < width_groups; ++column) {
      uint8_t planes[DISPLAY_PLANE_COUNT];
      uint8_t plane;

      for (plane = 0; plane < DISPLAY_PLANE_COUNT; ++plane) {
        planes[plane] = source[1 + plane];
      }
      DisplayHwSpriteColumn(segment, (destination + column), source[0], planes);
      source += DISPLAY_PLANE_COUNT + 1;
    }
    destination += DISPLAY_ROW_BYTES;
  }
  DisplayHwEndUnmasked();
}

// port-only: one row of the sprite that BlitSpriteEvenWidth is drawing.
static uint8_t g_sprite_row[DISPLAY_ROW_BYTES * (DISPLAY_PLANE_COUNT + 1)];

// asm: BlitSpriteEvenWidth 6703..677f
void BlitSpriteEvenWidth(const uint8_t *source, uint16_t source_offset,
                         uint16_t screen_y, uint16_t screen_x,
                         uint16_t width_groups, uint16_t rows) {
  uint16_t scaled;
  uint16_t row;
  uint16_t segment;
  uint16_t source_row;
  uint16_t source_stride;
  uint16_t destination;

  scaled = source_offset + (source_offset >> 2);

  segment = DrawSegment();
  destination = FirstRowByte(screen_y, screen_x);
  source_row = scaled;
  source_stride = width_groups * (DISPLAY_PLANE_COUNT + 1);
  DisplayHwBeginUnmasked();
  DisplayHwBeginSpriteColumns();
  for (row = 0; row < rows; ++row) {
    memcpy(g_sprite_row, source + source_row, source_stride);
    DisplayHwEvenSpriteRow(segment, destination, g_sprite_row, width_groups);
    source_row += source_stride;
    destination += DISPLAY_ROW_BYTES;
  }
  DisplayHwEndUnmasked();
}

// asm: BlitSpriteCentered 5d04..5ee5
// asm: ClipBlitToViewport 6065..60c9
// The sprite can start at any column, so a group on the screen is made up of
// parts of two groups of the sprite. It is put together pixel by pixel. The
// planes of the sprite are in plain order, whatever its width.
void BlitSpriteCentered(const uint8_t *source, uint16_t source_offset,
                        int16_t center_y, int16_t center_x, uint8_t half_width,
                        uint8_t half_height, int16_t viewport_right_x,
                        int16_t viewport_bottom_y) {
  uint8_t width_groups;
  uint16_t rows;
  uint16_t scaled;
  int32_t left;
  int32_t top;
  int16_t visible_left;
  int16_t visible_right;
  int16_t visible_top;
  int16_t visible_bottom;
  uint16_t segment;
  int16_t screen_y;

  width_groups = half_width >> 2;  // half the width in pixels, over 4
  rows = (uint8_t)(half_height << 1);
  scaled = source_offset + (source_offset >> 2);

  // The part of it that is inside the viewport. The column visible_right is
  // drawn, but the row visible_bottom is not.
  left = (int32_t)center_x - half_width;
  top = (int32_t)center_y - half_height;
  visible_left = left < 0 ? 0 : (int16_t)left;
  visible_right = left + (uint16_t)(half_width << 1) - 1;
  if (visible_right > viewport_right_x) {
    visible_right = viewport_right_x;
  }
  visible_top = top < 0 ? 0 : (int16_t)top;
  visible_bottom = top + rows;
  if (visible_bottom > viewport_bottom_y) {
    visible_bottom = viewport_bottom_y;
  }
  if (visible_left > visible_right || visible_top >= visible_bottom) {
    return;
  }
  // The original counts the groups still in view, but not the one across the
  // left edge, and draws nothing if the count is 0. So a sprite that moves out
  // on the left disappears up to 7 pixels too soon.
  if (left < 0 && (int16_t)(width_groups + (int16_t)(left >> 3) -
                            ((int16_t)((int16_t)left + half_width * 2 - 1 -
                                       visible_right) >>
                             3)) <= 0) {
    return;
  }

  segment = DrawSegment();
  DisplayHwBeginUnmasked();
  DisplayHwBeginSpriteColumns();
  for (screen_y = visible_top; screen_y < visible_bottom; ++screen_y) {
    int16_t destination_group = visible_left >> 3;
    int16_t last_group = visible_right >> 3;

    for (; destination_group <= last_group; ++destination_group) {
      uint8_t mask = 0;
      uint8_t planes[DISPLAY_PLANE_COUNT] = {0, 0, 0, 0};
      uint8_t pixel;

      for (pixel = 0; pixel < 8; ++pixel) {
        int16_t screen_x = destination_group * 8 + pixel;
        uint16_t source_x;
        uint16_t source_y;
        const uint8_t *cell;
        uint8_t source_bit;
        uint8_t destination_bit;
        uint8_t plane;

        if (screen_x < visible_left || screen_x > visible_right) {
          continue;
        }
        source_x = (int32_t)screen_x - left;
        source_y = (int32_t)screen_y - top;
        cell = source + scaled +
               (uint16_t)((source_y * width_groups + (source_x >> 3)) *
                          (DISPLAY_PLANE_COUNT + 1));
        source_bit = 0x80u >> (source_x & 7);
        if ((cell[0] & source_bit) == 0) {
          continue;
        }
        destination_bit = 0x80u >> pixel;
        mask |= destination_bit;
        for (plane = 0; plane < DISPLAY_PLANE_COUNT; ++plane) {
          if ((cell[1 + plane] & source_bit) != 0) {
            planes[plane] |= destination_bit;
          }
        }
      }
      if (mask != 0) {
        uint16_t destination = ((uint16_t)(g_display.RowOffsetTable[screen_y] +
                                           destination_group * 8) >>
                                3);

        DisplayHwSpriteColumn(segment, destination, mask, planes);
      }
    }
  }
  DisplayHwEndUnmasked();
}

// port-only: one row of the picture that Blit is drawing, sorted by plane.
// This way each plane of a row is written in one go. The original changes to
// another plane after each byte, with the same result.
static uint8_t g_blit_rows[DISPLAY_PLANE_COUNT][DISPLAY_ROW_BYTES];

// asm: Blit 65a0..6627
void Blit(const uint8_t *source, uint16_t source_offset, uint16_t screen_y,
          uint16_t screen_x, uint16_t width_groups, uint16_t rows) {
  uint16_t row;
  uint16_t segment = DrawSegment();
  uint16_t source_stride = width_groups * DISPLAY_PLANE_COUNT;
  uint16_t destination = FirstRowByte(screen_y, screen_x);

  DisplayHwBeginUnmasked();
  for (row = 0; row < rows; ++row) {
    // Groups come in pairs, with planes 0, 1, 2, 3 in the first and 3, 2, 1,
    // 0 in the second. If the width is odd, the last group is a first one.
    const uint8_t *cells = source + source_offset;
    uint16_t group;

    for (group = 0; (uint16_t)(group + 1) < width_groups; group += 2) {
      g_blit_rows[0][group] = cells[0];
      g_blit_rows[1][group] = cells[1];
      g_blit_rows[2][group] = cells[2];
      g_blit_rows[3][group] = cells[3];
      g_blit_rows[3][group + 1] = cells[4];
      g_blit_rows[2][group + 1] = cells[5];
      g_blit_rows[1][group + 1] = cells[6];
      g_blit_rows[0][group + 1] = cells[7];
      cells += 8;
    }
    if (group < width_groups) {
      g_blit_rows[0][group] = cells[0];
      g_blit_rows[1][group] = cells[1];
      g_blit_rows[2][group] = cells[2];
      g_blit_rows[3][group] = cells[3];
    }
    DisplayHwWritePlaneRows(segment, destination, g_blit_rows[0],
                            DISPLAY_ROW_BYTES, width_groups);
    source_offset += source_stride;
    destination += DISPLAY_ROW_BYTES;
  }
  DisplayHwEndUnmasked();
}

// asm: BlitPerPlane 6627..6680
void BlitPerPlane(const uint8_t *source, uint16_t source_offset,
                  uint16_t screen_y, uint16_t screen_x, uint16_t width_groups,
                  uint16_t rows) {
  uint16_t row;
  uint16_t segment = DrawSegment();
  uint16_t destination = FirstRowByte(screen_y, screen_x);

  source += source_offset;
  DisplayHwBeginUnmasked();
  for (row = 0; row < rows; ++row) {
    uint16_t column;

    for (column = 0; column < width_groups; ++column) {
      uint8_t plane;

      for (plane = 0; plane < DISPLAY_PLANE_COUNT; ++plane) {
        DisplayHwSelectWritePlane(plane);
        DisplayHwWriteByte(segment, (destination + column), *source++);
      }
    }
    destination += DISPLAY_ROW_BYTES;
  }
  DisplayHwEndUnmasked();
}

// asm: BlitFullScreen 6597..65a0 -> Blit
void BlitFullScreen(const uint8_t *source) {
  Blit(source, 0, 0, 0, DISPLAY_ROW_BYTES, DISPLAY_HEIGHT);
}

// asm: BlitStencil 67d1..689b
void BlitStencil(const uint8_t *source, uint16_t source_offset,
                 uint16_t screen_y, uint16_t screen_x, uint16_t width_groups,
                 uint16_t rows, uint8_t color0, uint8_t color1,
                 uint8_t color2) {
  uint16_t row;
  uint16_t segment;
  uint16_t destination = FirstRowByte(screen_y, screen_x);

  segment = DrawSegment();
  source += source_offset;
  DisplayHwBeginMasked();
  for (row = 0; row < rows; ++row) {
    DisplayHwMaskedRow(segment, destination, source, width_groups, color0,
                       color1, color2);
    source += 2 * width_groups;
    destination += DISPLAY_ROW_BYTES;
  }
  DisplayHwEndMasked();
}

// Makes a tinted copy of the sixteen colours. Adds `doubled_direction` to red
// and takes `doubled_magnitude` from green and blue, all kept within 0..255.
// `use_and_mask` is nonzero if the direction is negative.
static inline void BlendVgaPalette(PaletteRgbBlock *dest,
                                   const PaletteRgbBlock *src,
                                   uint8_t doubled_direction,
                                   uint8_t doubled_magnitude,
                                   uint8_t use_and_mask) {
  const VgaColor *in = src->colors;
  VgaColor *out = dest->colors;
  uint16_t index;

  for (index = 0; index < kPaletteColorCount; ++index) {
    // This adds bytes without a sign. If the direction is positive, a carry
    // means that red went over 255. If it is negative, there is a carry unless
    // red went below 0.
    uint8_t r = in->r + doubled_direction;
    uint8_t carry = r < doubled_direction;

    if (carry ? !use_and_mask : use_and_mask) {
      r = use_and_mask ? 0 : 0xff;
    }
    out->r = r;
    out->g = in->g < doubled_magnitude ? 0 : in->g - doubled_magnitude;
    out->b = in->b < doubled_magnitude ? 0 : in->b - doubled_magnitude;
    ++in;
    ++out;
  }
}

// asm: FlipPageWithGStrainTint 575d..5852 -> caller FlipPageAndUpdatePalette
void DisplayUpdatePaletteEffect(const PalettePreset *untinted,
                                uint16_t load_strain) {
  // This tints the VGA colours only. The original has four fixed palettes for
  // the strain on an EGA, which are left out (D018).
  uint16_t previous = g_display.load_strain_cache;
  uint8_t direction = load_strain;
  uint8_t magnitude = load_strain >> 8;

  g_display.load_strain_cache = load_strain;
  if (load_strain == previous) {
    return;
  }
  BlendVgaPalette(&g_display.live_palette.rgb, &untinted->rgb, direction << 1,
                  magnitude << 1, (direction & 0x80) != 0);
  g_display.selected_palette = &g_display.live_palette;
  g_display.palette_pending = 1;
}

// asm: SelectPalette 6a47..6a5b
void SelectPalette(const PalettePreset *palette_table, uint16_t index) {
  g_display.selected_palette = &palette_table[index];
  g_display.palette_pending = 1;
}

// asm: LoadAttributeController 626d..62d8
static inline void UploadPalettePreset(void) {
  DisplayHwUploadPalette(g_display.video_mode, g_display.selected_palette);
  g_display.palette_pending = 0;
}

// asm: WaitForVBlank 636f..6388
void WaitForVBlank(void) {
  DisplayHwWaitForVBlank();
}

// asm: FlipPageAndUpdatePalette 631b..636f
void FlipPageAndUpdatePalette(void) {
  DrawPageState *presented =
      &g_display.DrawPageStateTable[g_display.active_draw_page];
  // Did the frame take less than two ticks (20 ms)?
  uint8_t short_frame = (uint8_t)((uint8_t)IrqServicesGameTickLow() -
                                  g_display.LastFrameTick) < 2;

  g_display.saved_draw_page = g_display.active_draw_page;
  g_display.displayed_page = g_display.active_draw_page;
  DisplayHwSetDisplayStart(presented->crtc_start_high);
  g_display.active_draw_page =
      (g_display.active_draw_page + 1) % DISPLAY_PAGE_COUNT;
  // The palette changes at once, so it has to be sent during the retrace, or
  // the change shows partway down the screen.
  if (short_frame || g_display.palette_pending) {
    WaitForVBlank();
    if (g_display.palette_pending) {
      UploadPalettePreset();
    }
  }
}

// asm: SelectPaletteAndFlipPage 6318..631b -> FlipPageAndUpdatePalette
void SelectPaletteAndFlipPage(const PalettePreset *palette_table,
                              uint16_t index) {
  SelectPalette(palette_table, index);
  FlipPageAndUpdatePalette();
}

// asm: SwapDrawPageWithSavedPage 62ff..6318 -> none: only the packed (Tandy)
//   branch at 6314 jumps to XorTandyPageRegister, and D018 leaves it out
void SwapDrawPageWithSavedPage(void) {
  uint8_t displaced_draw_page = g_display.active_draw_page;

  g_display.active_draw_page = g_display.saved_draw_page;
  g_display.saved_draw_page = displaced_draw_page;
}

// asm: ClearAllVideoPages 62d8..62e9
void ClearAllVideoPages(void) {
  uint8_t page;

  for (page = 0; page < DISPLAY_PAGE_COUNT; ++page) {
    ClearDrawPage();
    FlipPageAndUpdatePalette();
  }
}

// Sides of the canvas, one bit each.
enum {
  kClipLeft = 1,
  kClipRight = 2,
  kClipTop = 4,
  kClipBottom = 8
};

// The bits of two pixels side by side, the left one at column x mod 8. A pair
// that starts in the last column of a byte would run into the next byte, so it
// is drawn one pixel further left. (data_cseg.inc faf6.)
static const uint8_t PixelPairMaskTable[8] = {
    0xc0, 0x60, 0x30, 0x18, 0x0c, 0x06, 0x03, 0x03};

// The bit of the pixel at column x mod 8. (data_cseg.inc fafe.)
static const uint8_t PixelMaskTable[8] = {
    0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01};

// The sides of the canvas that a point lies beyond, 0 if it is inside.
static uint8_t ClipCode(int16_t x, int16_t y) {
  uint8_t code = 0;

  if (x < 0) {
    code |= kClipLeft;
  } else if (x > g_planar.right_x) {
    code |= kClipRight;
  }
  if (y < 0) {
    code |= kClipTop;
  } else if (y > g_planar.bottom_y) {
    code |= kClipBottom;
  }
  return code;
}

PlanarCanvas g_planar;

void PlanarBegin(int16_t right_x, int16_t bottom_y) {
  g_planar.right_x = right_x;
  g_planar.bottom_y = bottom_y;
  g_planar.segment =
      (uint16_t)g_display.DrawPageStateTable[g_display.active_draw_page]
          .draw_segment_high
      << 8;
}

// asm: DrawPixel 022e..0288
// port-only: a pixel outside the planar canvas is dropped. The original leaves
//   that to its callers.
// deliberate D018 0254: no packed-pixel body.
void DrawPixel(int16_t x, int16_t y, uint16_t color) {
  if (ClipCode(x, y) != 0) {
    return;
  }
  DisplayHwPlotPixel(g_planar.segment,
                     (uint16_t)(g_display.RowOffsetTable[y] + (uint16_t)x) >> 3,
                     PixelMaskTable[x & 7], (uint8_t)color);
}

// asm: DrawDoublePixel 0288..02b2
void DrawDoublePixel(int16_t x, int16_t y, uint16_t color) {
  DisplayHwPlotPixelPair(
      g_planar.segment,
      (uint16_t)(g_display.RowOffsetTable[y] + (uint16_t)x) >> 3,
      PixelPairMaskTable[x & 7], (uint8_t)color);
}

void PlanarFillBegin(void) {
  DisplayHwBeginMasked();
}

void PlanarFillEnd(void) {
  DisplayHwEndMasked();
  // The lines and shapes that follow expect the bit mask selected.
  DisplayHwSelectBitMask();
}

// A split outside the canvas counts as one at its edge, and a row outside it is
// not drawn. The canvas has to be a multiple of 8 pixels wide.
void PlanarFillRow(int16_t y, int16_t split_x, uint16_t left_color,
                   uint16_t right_color) {
  uint16_t row_offset;
  uint16_t row_bytes;
  uint16_t left_bytes;
  uint8_t straddle_bits;
  uint16_t right_start;

  if (y < 0 || y > g_planar.bottom_y) {
    return;
  }
  if (split_x < 0) {
    split_x = 0;
  } else if (split_x > (int16_t)(g_planar.right_x + 1)) {
    split_x = g_planar.right_x + 1;
  }
  row_bytes = (uint8_t)((int16_t)(g_planar.right_x + 1) >> 3);
  row_offset = g_display.RowOffsetTable[y] >> 3;
  // The byte that the split falls in is drawn twice, first all of it in the
  // right colour and then its left pixels in the left colour.
  left_bytes = (uint8_t)((uint16_t)split_x >> 3);
  straddle_bits = (uint16_t)split_x & 7;
  right_start = straddle_bits != 0 ? (uint8_t)(left_bytes + 1) : left_bytes;
  if (left_bytes != 0) {
    DisplayHwColorWriteRun(g_planar.segment, row_offset, left_bytes, 0xff,
                           left_color);
  }
  if (straddle_bits != 0) {
    uint16_t offset = row_offset + left_bytes;
    uint8_t left_mask = 0xffu << (8 - straddle_bits);

    DisplayHwColorWrite(g_planar.segment, offset, 0xff, right_color);
    DisplayHwColorWrite(g_planar.segment, offset, left_mask, left_color);
  }
  if (right_start < row_bytes) {
    DisplayHwColorWriteRun(g_planar.segment, (row_offset + right_start),
                           (row_bytes - right_start), 0xff, right_color);
  }
}

// The same as PlanarFillRow for each row with both colours equal, but faster.
void PlanarFillSolidRows(uint16_t first, uint16_t last, int16_t split_x,
                         uint16_t color) {
  if (last > (uint16_t)((uint16_t)g_planar.bottom_y + 1)) {
    last = g_planar.bottom_y + 1;
  }
  if (first >= last) {
    return;
  }
  // Rows as wide as the screen that follow each other in memory are one run of
  // bytes. The views in the MFDs are narrower, so they go row by row.
  if (split_x == DISPLAY_WIDTH &&
      (int16_t)(g_planar.right_x + 1) == DISPLAY_WIDTH &&
      (uint16_t)(g_display.RowOffsetTable[last - 1] -
                 g_display.RowOffsetTable[first]) ==
          (uint16_t)((last - 1 - first) * DISPLAY_WIDTH)) {
    DisplayHwColorWriteRun(g_planar.segment,
                           g_display.RowOffsetTable[first] >> 3,
                           (last - first) * DISPLAY_ROW_BYTES, 0xff, color);
    return;
  }
  for (; first < last; ++first) {
    PlanarFillRow(first, split_x, color, color);
  }
}

// asm: ClipLineToViewport a60f..a6a5
// The line runs from (si, di) to (bx, cx), named after the registers of the
// original. An end that is outside moves along the line to the edge.
//
// The divisions are by the length plus one, so an end can be slightly off the
// true line. Keep that, since it decides which pixels are drawn.
uint8_t PlanarClipLineWithin(int16_t right_x, int16_t bottom_y, PlanarPoint *a,
                             PlanarPoint *b) {
  int16_t si = a->x;
  int16_t bx = b->x;
  int16_t di = a->y;
  int16_t cx = b->y;
  int16_t bp = bottom_y;

  for (;;) {
    int16_t temporary;
    int32_t numerator;

    // Left end first: is all of the line left or right of the rectangle?
    if (si > bx) {
      temporary = si;
      si = bx;
      bx = temporary;
      temporary = di;
      di = cx;
      cx = temporary;
    }
    if (bx < 0 || si > right_x) {
      return 0;
    }
    // Upper end first: is all of it above or below?
    if (di > cx) {
      temporary = si;
      si = bx;
      bx = temporary;
      temporary = di;
      di = cx;
      cx = temporary;
    }
    if (cx < 0 || di > bp) {
      return 0;
    }
    // Cut at the top and the bottom. After either, start again, because the
    // moved end may now be off to one side.
    if (di < 0) {
      di = 0u - (uint16_t)di;
      numerator = Imul16((bx - si), di);
      di = di + cx + 1;
      si += Div32x16(numerator, di);
      di = 0;
      continue;
    }
    if (cx > bp) {
      cx -= bp;
      numerator = Imul16((bx - si), cx);
      cx = cx + bp - di + 1;
      bx -= Div32x16(numerator, cx);
      cx = bp;
      continue;
    }
    // Left end first again, to cut at the sides.
    if (si >= bx) {
      temporary = si;
      si = bx;
      bx = temporary;
      temporary = di;
      di = cx;
      cx = temporary;
    }
    if (si < 0) {
      si = 0u - (uint16_t)si;
      numerator = Imul16((cx - di), si);
      si = si + bx + 1;
      di += Div32x16(numerator, si);
      si = 0;
    }
    if (bx > right_x) {
      bp = bx - right_x;
      bx = right_x;
      numerator = Imul16((cx - di), bp);
      bp = bp + bx - si + 1;
      cx -= Div32x16(numerator, bp);
    }
    a->x = si;
    a->y = di;
    b->x = bx;
    b->y = cx;
    return 1;
  }
}

// Clips a line to the canvas.
static inline uint8_t PlanarClipLine(PlanarPoint *a, PlanarPoint *b) {
  return PlanarClipLineWithin(g_planar.right_x, g_planar.bottom_y, a, b);
}

// asm: DrawLine 096e..0a72
// asm: ClipLineToViewport a60f..a70b
// The line is drawn in runs, not pixel by pixel: one level run for each row if
// the line is wider than it is high, otherwise one upright run for each column.
//
// All runs are equally long, but for the pixels left over from the division,
// which go to some of the runs, one each and evenly spread. `accumulator`
// decides which. It starts at half the number of runs, and that sets where the
// steps of the line fall, so do not replace this with another line algorithm.
void PlanarDrawClippedLine(PlanarPoint a, PlanarPoint b) {
  int16_t dx;
  int16_t dy;
  int16_t y_step;
  int16_t row_step;
  uint16_t columns;
  uint16_t groups;
  uint16_t quotient;
  uint16_t remainder;
  int16_t accumulator;
  uint16_t group;

  // From left to right.
  if (a.x > b.x) {
    PlanarPoint temporary = a;

    a = b;
    b = temporary;
  }
  dx = b.x - a.x;
  dy = b.y - a.y;
  if (dy == 0 && a.y == g_planar.bottom_y) {
    return;
  }
  // Leave out the row of the lower end. A line that goes up starts there, so
  // it starts one row higher.
  y_step = 1;
  if (dy < 0) {
    a.y -= 1;
    dy = 0u - (uint16_t)dy;
    y_step = -1;
  }
  row_step = y_step * DISPLAY_ROW_BYTES;
  columns = (uint16_t)dx + 1;

  {
    // `groups` is the number of runs, and `total` the pixels to share out.
    uint16_t total = columns;

    groups = dy;
    if ((uint16_t)dy >= columns) {
      groups = columns;
      total = dy;
    }
    if (groups <= 1) {
      groups = 1;
      quotient = total;
      remainder = 0;
    } else {
      quotient = total / groups;
      remainder = total % groups;
    }
    accumulator = groups >> 1;
  }
  if ((uint16_t)dy < columns) {
    // Level runs, each starting one row on from where the last one ended. A
    // level line of 256 pixels or more is drawn in two parts, as in the
    // original, which counts a run in a byte: what is over 256, then 256.
    uint16_t offset =
        (uint16_t)(g_display.RowOffsetTable[a.y] + (uint16_t)a.x) >> 3;
    uint16_t bit = a.x & 7;

    if (quotient > 0xff) {
      DisplayHwLineRun(g_planar.segment, offset, bit, quotient & 0xff);
      bit += quotient & 0xff;
      offset += bit >> 3;
      bit &= 7;
      quotient = 0x100;
    }
    for (group = 0; group < groups; ++group) {
      uint16_t run = quotient;

      accumulator -= remainder;
      if (accumulator < 0) {
        accumulator += groups;
        ++run;
      }
      DisplayHwLineRun(g_planar.segment, offset, bit, run);
      bit += run;
      offset += (bit >> 3) + row_step;
      bit &= 7;
    }
    return;
  }

  // Upright runs. After each one the mask moves on to the next pixel, and from
  // the last pixel of a byte to the first of the next byte.
  {
    uint16_t offset =
        (uint16_t)(g_display.RowOffsetTable[a.y] + (uint16_t)a.x) >> 3;
    uint16_t mask = PixelMaskTable[a.x & 7];

    for (group = 0; group < groups; ++group) {
      uint16_t run = quotient;

      accumulator -= remainder;
      if (accumulator < 0) {
        accumulator += groups;
        ++run;
      }
      offset = DisplayHwIncrementColumn(g_planar.segment, offset, mask, run,
                                        row_step);
      {
        uint16_t carry = (uint8_t)(mask & 1);

        mask = (uint8_t)((mask >> 1) | (mask << 7));
        offset += carry;
      }
    }
  }
}

// asm: DrawClippedLine 0966..096e -> DrawLine
void PlanarLine(PlanarPoint a, PlanarPoint b, uint8_t color) {
  DisplayHwSetFillColor(color);
  if (!PlanarClipLine(&a, &b)) {
    return;
  }
  PlanarDrawClippedLine(a, b);
}

enum {
  kMaximumPolygonRows = 200,
  kClipPolygonRoom = 6,  // corners of room below the polygon to clip
  // The room, up to 15 corners' space before the topmost, and up to 17 corners
  // with the copy of the first.
  kMaximumClippedPolygonPoints = kClipPolygonRoom + 15 + 17
};

// One side of a polygon, on the way down from its topmost corner.
typedef struct EdgeState {
  const PlanarPoint *at;  // the corner that the current edge starts at
  uint32_t position;      // where the edge is on this row: the column in the
                          // high word, and the fraction in bits 8..15
  uint32_t step;          // added to `position` for each row down
  uint8_t slope_valid;    // whether `step` is that of the current edge
} EdgeState;

// The part of one row to fill.
typedef struct ScanlineEndpoints {
  int16_t left;   // the first column
  int16_t right;  // the column after the last
} ScanlineEndpoints;

// Where the edge between `from` and `to` meets a side of the canvas. The side
// is where the coordinate `across` is `limit`, and the result is the other
// coordinate, `along`. It is rounded toward `from`.
#define ClipCross(from, to, along, across, limit)                          \
  ((from)->along +                                                         \
   Div32x16(Imul16((to)->along - (from)->along, (limit) - (from)->across), \
            (to)->across - (from)->across))

// The next four each cut a polygon off at one side of the canvas. They read the
// `count` corners at `in`, which a copy of the first one follows, and write
// those of what is left to `out`, in the same form.
//
// They go round the polygon edge by edge. A corner that is inside stays, and
// an edge that crosses the side gets a new corner there. Which end the
// crossing is worked out from decides how it is rounded, and the bottom does
// this differently from the other three, as in the original.
//
// `out` lies just below `in` in the same array. A polygon with a dent can grow
// by more corners than there is room, and then writes over some that are still
// to be read. The original does so too, and a few models have such faces, so
// read and write in this order.

// asm: ClipPolyBottom 053e..05bb
// A crossing is always worked out from the edge's second corner. Returns the
// number of corners.
static uint16_t ClipPolyBottom(const PlanarPoint *in, uint16_t count,
                               PlanarPoint *out) {
  const PlanarPoint *start = out;
  int16_t bottom = g_planar.bottom_y;

  for (; count != 0; --count) {
    PlanarPoint a = *in++;
    const PlanarPoint *b = in;

    if (a.y <= bottom) {
      *out++ = a;
      if (b->y <= bottom) {
        continue;
      }
    } else if (b->y > bottom) {
      continue;
    }
    a.x = ClipCross(b, &a, x, y, bottom);
    a.y = bottom;
    *out++ = a;
  }
  *out = *start;
  return out - start;
}

// asm: ClipPolyTop 06ce..0724
// A crossing is worked out from the corner that is inside. The first corner is
// the topmost, so it is one to cut off. What is left begins where the outline
// comes in and ends where it first goes out again, whatever comes after that.
// Returns the number of corners.
static inline uint16_t ClipPolyTop(const PlanarPoint *in, uint16_t count,
                                   PlanarPoint *out) {
  const PlanarPoint *start = out;
  PlanarPoint a;

  do {
    if (--count == 0) {
      return 0;
    }
    a = *in++;
  } while (in->y < 0);
  a.x = ClipCross(in, &a, x, y, 0);
  a.y = 0;
  *out++ = a;
  do {
    a = *in++;
    *out++ = a;
  } while (in->y >= 0);
  a.x = ClipCross(&a, in, x, y, 0);
  a.y = 0;
  *out++ = a;
  *out = *start;
  return out - start;
}

// The topmost corner may be cut off on the right or the left, and the new
// topmost one is then the last. Puts that in front of the list from `first` to
// before `end`, where BuildPolySpans begins, or else a copy of the first corner
// at the end. Returns where the list now begins. If no corner is left, there is
// nothing to do.
static PlanarPoint *StartAtTopmost(PlanarPoint *first, PlanarPoint *end) {
  if (first == end) {
    return first;
  }
  if (first->y > end[-1].y) {
    *--first = end[-1];
  } else {
    *end = *first;
  }
  return first;
}

// asm: ClipPolyRight 05bb..0645
// A crossing is worked out from the corner that is inside. Returns where the
// list begins, and changes `count` to the number of corners.
static PlanarPoint *ClipPolyRight(const PlanarPoint *in, uint16_t *count,
                                  PlanarPoint *out) {
  PlanarPoint *start = out;
  uint16_t remaining;
  int16_t right = g_planar.right_x;

  for (remaining = *count; remaining != 0; --remaining) {
    PlanarPoint a = *in++;
    const PlanarPoint *b = in;

    if (a.x <= right) {
      *out++ = a;
      if (b->x <= right) {
        continue;
      }
      a.y = ClipCross(&a, b, y, x, right);
    } else if (b->x > right) {
      continue;
    } else {
      a.y = ClipCross(b, &a, y, x, right);
    }
    a.x = right;
    *out++ = a;
  }
  *count = out - start;
  return StartAtTopmost(start, out);
}

// asm: ClipPolyLeft 0645..06ce
// As ClipPolyRight.
static PlanarPoint *ClipPolyLeft(const PlanarPoint *in, uint16_t *count,
                                 PlanarPoint *out) {
  PlanarPoint *start = out;
  uint16_t remaining;

  for (remaining = *count; remaining != 0; --remaining) {
    PlanarPoint a = *in++;
    const PlanarPoint *b = in;

    if (a.x >= 0) {
      *out++ = a;
      if (b->x >= 0) {
        continue;
      }
      a.y = ClipCross(&a, b, y, x, 0);
    } else if (b->x < 0) {
      continue;
    } else {
      a.y = ClipCross(b, &a, y, x, 0);
    }
    a.x = 0;
    *out++ = a;
  }
  *count = out - start;
  return StartAtTopmost(start, out);
}

#undef ClipCross

// asm: SetupPolyEdgeSlope 0496..04f0
// How far an edge moves sideways from one row to the next, delta_x / delta_y,
// in the form of EdgeState.position.
//
// Do not replace this with a plain division. It rounds in its own way, and that
// decides which pixels a slanted edge covers. The quotient of delta_x * 128 is
// doubled, and a negative delta_x has its bits inverted (~) before and after
// instead of being negated.
static inline uint32_t CalculateEdgeStep(int16_t delta_x, uint16_t delta_y) {
  uint16_t value = delta_x;
  uint16_t quotient;

  if (delta_x < 0) {
    value = ~value;
    quotient = ~((uint16_t)((value >> 9) | (value << 7)) / delta_y);
    return JoinU32(0xfe00 | (quotient >> 7), quotient << 9);
  }
  quotient = (uint16_t)((value >> 9) | (value << 7)) / delta_y;
  return JoinU32(quotient >> 7, quotient << 9);
}

// The corner after `point` on the way round the polygon: forward through the
// list for the right side, `direction` 1, and back for the left side, -1.
#define NextEdgePoint(point, first, last, direction)             \
  ((direction) > 0 ? ((point) == (last) ? (first) : (point) + 1) \
                   : ((point) == (first) ? (last) : (point) - 1))

// Finds the edge that one side of the polygon follows from row `y` on, and
// starts it if it is new. Returns the corner at its lower end, or 0 if the next
// corner is higher and the side is done. `x_bias` is 1 for the right side,
// which counts the column after the span, and 0 for the left.
static inline const PlanarPoint *StepEdge(EdgeState *edge,
                                          const PlanarPoint *first,
                                          const PlanarPoint *last, int16_t y,
                                          int8_t direction, int16_t x_bias) {
  const PlanarPoint *next = NextEdgePoint(edge->at, first, last, direction);

  while (next->y <= y) {
    if (next->y < y) {
      return 0;
    }
    edge->at = next;
    edge->position = JoinU32(next->x + x_bias, 0x8000);
    edge->slope_valid = 0;
    next = NextEdgePoint(next, first, last, direction);
  }
  if (!edge->slope_valid) {
    edge->step =
        CalculateEdgeStep(next->x - edge->at->x, next->y - edge->at->y);
    edge->slope_valid = 1;
  }
  return next;
}

PolyBBox g_poly_bbox;

// deliberate D018 0d36: no DrawHLinePlanarQuarterStep; only the EGA and Tandy
//   face-colour tables have the pairs that select it, and a face that did
//   would draw nothing.
void QuarterStepSpans(uint16_t segment, const int16_t *endpoints,
                      uint16_t count, uint16_t row_offset, uint16_t odd_below) {
  (void)segment;
  (void)endpoints;
  (void)count;
  (void)row_offset;
  (void)odd_below;
}

// (Smc_HLineFillModeJmpDisp.)
DisplayHwSpanWriter g_span_writer = DisplayHwSolidSpans;

// asm: DrawHLineSpans 0c33..0c3d
// Fills the spans of `count` rows, from the top row down, in the fill that is
// set. `below` is the row under the last one.
static void DrawHLineSpans(const ScanlineEndpoints *endpoints, uint16_t count,
                           uint16_t below) {
  g_span_writer(g_planar.segment, (const int16_t *)endpoints, count,
                g_display.RowOffsetTable[below - 1] >> 3, below & 1);
}

// asm: DrawFilledCircle 0724..0846
// It is 2 * radius rows high and as wide. A radius of 0 or above 255 draws
// nothing.
void PlanarCircle(PlanarPoint center, uint16_t radius) {
  uint8_t half_widths[255];
  ScanlineEndpoints endpoints[kMaximumPolygonRows];
  uint16_t accumulator;
  uint16_t extent;
  uint16_t distance;
  uint16_t low;
  uint16_t high;
  uint16_t index;
  uint16_t first;
  uint16_t last;
  uint16_t count;
  uint16_t lopsided_row;
  int16_t left;
  int16_t top;
  int16_t right;
  int16_t bottom;

  if (radius == 0 || radius > 255) {
    return;
  }

  right = AddI16(center.x, radius);
  top = SubI16(center.y, radius);
  left = SubI16(right, radius * 2u);
  bottom = AddI16(top, radius * 2u);
  if (right < 0 || top >= g_planar.bottom_y || left > g_planar.right_x ||
      bottom < 0) {
    return;
  }

  // Half the width of each row of one half, the middle row first. The table is
  // filled from both ends. `low` steps out from the middle while the width
  // shrinks slowly, and `high` steps in from the edge while it grows slowly,
  // until they meet.
  low = 0;
  high = radius;
  distance = 0;
  extent = radius;
  accumulator = radius >> 1;
  do {
    for (;;) {
      ++distance;
      half_widths[low++] = extent;
      if (accumulator < distance) {
        break;
      }
      accumulator -= distance;
    }
    accumulator += extent - distance;
    --extent;
    half_widths[--high] = distance;
  } while (low < high);
  // With a radius of 4, 28 or 168 the two overlap by a row, and only the upper
  // half has the second value there. So those circles are lopsided, as in the
  // original.
  lopsided_row = low > high ? radius + high : 0xffff;
  // The original stops before it writes the second value if the span with the
  // first one is wholly to the right of the canvas.
  if (low > high &&
      (int16_t)(center.x - (int16_t)(extent + 1)) > g_planar.right_x) {
    half_widths[high] = extent + 1;
  }

  // The spans from the top row down, cut off at the edges of the canvas. The
  // upper half goes through the table backwards.
  first = top < 0 ? (uint16_t)-top : 0;
  last = radius * 2u;
  if ((int16_t)(top + (int16_t)last) > g_planar.bottom_y) {
    last = g_planar.bottom_y - top;
  }
  count = 0;
  for (index = first; index < last; ++index) {
    uint16_t half_width =
        half_widths[index < radius ? radius - 1 - index : index - radius];

    if (index == lopsided_row) {
      half_width = extent + 1;
    }
    left = center.x - half_width;
    right = center.x + half_width;
    if (left < 0) {
      left = 0;
    }
    if (right > (int16_t)(g_planar.right_x + 1)) {
      right = g_planar.right_x + 1;
    }
    endpoints[count].left = left;
    endpoints[count].right = right;
    ++count;
  }
  if (count != 0) {
    DrawHLineSpans(endpoints, count, top + last);
  }
}

// asm: BuildPolySpans 03ae..0496
// asm: CullPolyAndPushClip 04f0..053e
// The corners have to go clockwise on the screen. If they go the other way, it
// is a face seen from behind, and it is left out. The row of the lowest corner
// is not filled. The polygon should be convex. A few faces have a dent, and are
// drawn as far as this goes: the first side that turns upwards ends it,
// whatever is left below.
void BuildPolySpans(PlanarPoint *points, uint16_t count) {
  // Where the clipping works, laid out as in the original: a copy of the
  // corners from the topmost one on, and below it the room for the results.
  PlanarPoint clip[kMaximumClippedPolygonPoints];
  // The corners to draw, and the topmost of them.
  const PlanarPoint *active = points;
  const PlanarPoint *start = g_poly_bbox.top;
  int16_t y;
  int16_t first_row;
  int16_t bottom;  // the row of the lowest corner
  const PlanarPoint *end = points + count;
  const PlanarPoint *top = g_poly_bbox.top;
  const PlanarPoint *previous;
  const PlanarPoint *next;
  uint32_t first_product;
  uint32_t second_product;
  ScanlineEndpoints endpoints[kMaximumPolygonRows];
  uint16_t endpoint_count = 0;

  EdgeState right_edge;
  EdgeState left_edge;

  if (g_poly_bbox.min_y >= g_planar.bottom_y ||
      g_poly_bbox.min_x > g_planar.right_x) {
    return;
  }
  // Clockwise or not? The turn at the topmost corner tells.
  previous = (top == points ? end : top) - 1;
  next = top + 1 == end ? points : top + 1;
  first_product = Imul16((next->y - top->y), (previous->x - top->x));
  second_product = Imul16((top->y - previous->y), (top->x - next->x));
  if ((int32_t)(second_product - first_product) < 0) {
    return;
  }

  // Cut it off at each side of the canvas that it crosses. The order counts,
  // because each cut rounds.
  bottom = g_poly_bbox.max_y;
  if (g_poly_bbox.max_y > g_planar.bottom_y || g_poly_bbox.min_y < 0 ||
      g_poly_bbox.max_x > g_planar.right_x || g_poly_bbox.min_x < 0) {
    PlanarPoint *in = clip + kClipPolygonRoom + (top - points);
    PlanarPoint *out = in;
    uint16_t index;

    for (index = 0; index <= count; ++index) {
      *out++ = *top;
      top = top + 1 == end ? points : top + 1;
    }
    if (g_poly_bbox.max_y > g_planar.bottom_y) {
      count = ClipPolyBottom(in, count, clip + kClipPolygonRoom - 1);
      in = clip + kClipPolygonRoom - 1;
    }
    if (count != 0 && g_poly_bbox.min_y < 0) {
      count = ClipPolyTop(in, count, clip + kClipPolygonRoom - 2);
      in = clip + kClipPolygonRoom - 2;
    }
    if (count != 0 && g_poly_bbox.max_x > g_planar.right_x) {
      in = ClipPolyRight(in, &count, clip + kClipPolygonRoom - 3);
    }
    if (count != 0 && g_poly_bbox.min_x < 0) {
      in = ClipPolyLeft(in, &count, clip + kClipPolygonRoom - 5);
    }
    if (count < 3) {
      return;
    }
    // The lowest corner of what is left.
    active = start = in;
    bottom = in->y;
    for (index = 1; index < count; ++index) {
      if (in[index].y > bottom) {
        bottom = in[index].y;
      }
    }
  } else if (count < 3) {
    return;
  }
  // Go down both sides from the topmost corner. Each pass of the loop goes as
  // far as the next corner on either side. The 0x8000 is half a pixel, to round
  // the columns.
  right_edge.at = start;
  right_edge.position = JoinU32(start->x + 1, 0x8000);
  right_edge.slope_valid = 0;
  left_edge.at = start;
  left_edge.position = JoinU32(start->x, 0x8000);
  left_edge.slope_valid = 0;
  first_row = start->y;
  y = first_row;
  while (y < bottom) {
    const PlanarPoint *right_next;
    const PlanarPoint *left_next;
    int16_t run_end;
    uint32_t right;
    uint32_t left;
    uint32_t right_step;
    uint32_t left_step;
    ScanlineEndpoints *out;

    right_next = StepEdge(&right_edge, active, active + count - 1, y, 1, 1);
    if (right_next == 0) {
      break;
    }
    left_next = StepEdge(&left_edge, active, active + count - 1, y, -1, 0);
    if (left_next == 0) {
      break;
    }

    run_end = right_next->y;
    if (left_next->y < run_end) {
      run_end = left_next->y;
    }
    if (run_end > bottom) {
      run_end = bottom;
    }
    right = right_edge.position;
    left = left_edge.position;
    right_step = right_edge.step;
    left_step = left_edge.step;
    out = endpoints + endpoint_count;
    if (y < run_end) {
      uint16_t rows = run_end - y;

      do {
        right += right_step;
        out->right = HiU16(right);
        left += left_step;
        out->left = HiU16(left);
        ++out;
      } while (--rows != 0);
    }
    right_edge.position = right;
    left_edge.position = left;
    endpoint_count = out - endpoints;
    y = first_row + endpoint_count;
  }

  if (endpoint_count == 0) {
    return;
  }
  DrawHLineSpans(endpoints, endpoint_count, first_row + endpoint_count);
}

// port-only: a polygon from a list of points in a face colour pair: the
//   pair's fill, the points' box, then their spans.
void PlanarPolygon(PlanarPoint *points, uint8_t point_count, uint8_t color_a,
                   uint8_t color_b) {
  SelectSpanFill(color_a, color_b);
  if (PolyBBoxOfPoints(points, point_count)) {
    BuildPolySpans(points, point_count);
  }
}

// asm: DrawRightAngleLines 0b0d..0c33
// Draws the Corner command: `dx` across from the cursor (*x, *y), then `dy`
// down or up. The second line starts one row below the first. Leaves the
// cursor at the far end.
static inline void DrawRightAngleLines(int16_t *x, int16_t *y, int16_t dx,
                                       int16_t dy) {
  PlanarPoint a;
  PlanarPoint b;
  int16_t corner_x = *x + dx;
  int16_t corner_y = *y + dy;

  a.x = *x;
  a.y = *y;
  b.x = corner_x;
  b.y = *y;
  PlanarDrawClippedLine(a, b);
  a.x = corner_x;
  a.y = *y + 1;
  b.x = corner_x;
  b.y = corner_y;
  PlanarDrawClippedLine(a, b);
  *x = corner_x;
  *y = corner_y;
}

// The first value of a command: its high byte is what was added to the
// command's number `base`, and may be negative, and `param` is its low byte.
static inline int16_t PlotVmOperand(uint16_t opcode, uint16_t base,
                                    int16_t param) {
  return (int16_t)(((int16_t)(int8_t)(uint8_t)(opcode - base) * 256) | param);
}

// asm: ExecPlotVmProgramAtSi 0a72..0b0d
// v_video.h lists the commands. Since the high byte of the first value is added
// to a command's number, each command has a range of opcodes: from 8 below its
// number, 32 of them, or 16 for Rect and Corner. SetColor has 0x60..0x7e.
// Nothing is checked, so a program without its End runs on into whatever
// follows it in memory.
void PlanarExecPlotVmProgram(const uint8_t *program) {
  int16_t cursor_x = 0;
  int16_t cursor_y = 0;
  uint16_t pc = 0;

  for (;;) {
    uint8_t opcode = program[pc];
    uint16_t param;
    int16_t word;
    int16_t delta;
    PlanarPoint a;
    PlanarPoint b;

    if (opcode == PLOT_END) {  // End
      return;
    }
    param = program[pc + 1];
    pc += 2;
    if (opcode >= 0x60 && opcode < PLOT_END) {  // SetColor
      DisplayHwSetFillColor(param);
      continue;
    }
    // Take the command apart. All but HLine and VLine have a second value.
    delta = PlotVmOperand(
        opcode, (opcode & ((opcode & 0xc0) == 0x40 ? 0xf0 : 0xe0)) + 8, param);
    if ((opcode & 0xc0) != 0x80) {
      word = LoadLe16(program + pc);
      pc += 2;
    }
    if (opcode < 0x40) {     // Move or Goto
      if (opcode >= 0x20) {  // Goto
        cursor_x = 0;
        cursor_y = 0;
      }
      cursor_x += delta;
      cursor_y += word;
      continue;
    }
    if (opcode < 0x60) {  // Corner or Rect
      DrawRightAngleLines(&cursor_x, &cursor_y, delta, word);
      if (opcode < 0x50) {  // Rect
        // The other two sides. They end a row below the start, so that the
        // first pixel is not drawn again.
        DrawRightAngleLines(&cursor_x, &cursor_y, (-delta), (1 - word));
      }
      continue;
    }
    a.x = cursor_x;
    a.y = cursor_y;
    if (opcode < 0xa0) {  // HLine
      cursor_x += delta;
    } else if (opcode < 0xc0) {  // VLine
      cursor_y += delta;
    } else if (opcode < 0xe0) {  // Spoke
      a.x = cursor_x + delta;
      a.y = cursor_y + word;
    } else {  // LineTo
      cursor_x += delta;
      cursor_y += word;
    }
    b.x = cursor_x;
    b.y = cursor_y;
    PlanarDrawClippedLine(a, b);
  }
}
