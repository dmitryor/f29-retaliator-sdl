// i_video.h: The display adapter: how bytes get into video memory, and the
// palette. All drawing goes through here.
//
// The game is written for a mode with 16 colours in four bit planes. The
// planes share their addresses, so one byte of video memory is eight pixels in
// a row, with bit 0 of their colours in plane 0 and bit 3 in plane 3. The
// emulated card has no planes (i_vga.h), but i_video.c changes its pixels just
// as a real card would. Three things in the adapter decide what a write to
// such a byte does:
//
//   Map Mask      which planes it changes (Sequencer register 2)
//   Bit Mask      which of the eight pixels it changes, the leftmost being
//                 bit 7 (Graphics Controller register 8)
//   the latches   the old contents of the four planes, taken at the last read
//                 of video memory. The pixels outside the Bit Mask are written
//                 back from here.
//
// So to change only some of the pixels of a byte, read it first. Otherwise its
// other pixels turn into those of the byte that was read last.
//
// The adapter is always in one of three states:
//
// Fill state, for lines, shapes and small text. A write puts the fill colour
// in the pixels of the Bit Mask, whatever byte is written. This is the state
// between calls. Every function here expects it and returns to it, unless its
// comment says otherwise. (Write mode 0, read mode 1, Set/Reset enabled,
// Colour Don't Care 0, Data Rotate 0, all planes in the Map Mask. The fill
// colour is Graphics Controller register 0.)
//
// Masked state, for several colours in turn. A write puts the colour given by
// the byte written in the pixels of the Bit Mask. (Write mode 2, between
// DisplayHwBeginMasked and DisplayHwEndMasked.)
//
// Unmasked state, for pictures. A write puts the byte itself in the planes of
// the Map Mask. (Write mode 0 without Set/Reset, between
// DisplayHwBeginUnmasked and DisplayHwEndUnmasked.)
//
// "Bit mask selected" matters only on a real adapter. The Graphics Controller
// must then be pointing at register 8, because the function sends only the
// masks. DisplayHwSetFillColor and DisplayHwSelectBitMask leave it so. Here a
// mask always gets to the right place. The calls and these notes are kept so
// that the drawing code stays the same as retal-c's.
//
// Offsets are bytes from the start of the video segment. A row is 40 bytes.
#ifndef RETAL_I_VIDEO_H
#define RETAL_I_VIDEO_H

#include <stdint.h>

#include "v_palette.h"

// What display hardware the machine has, the better one with the higher number.
// Only a VGA is supported (D018). An EGA gets as far as the menus, but a
// flight refuses it. (VideoModeLo, d5c8.)
enum VideoMode {
  kVideoModeTandy = 4,  // a Tandy 1000 or PCjr; a CGA is 3
  kVideoModeEga = 5,
  kVideoModeVga = 6
};

// Mode setup and single bytes.

// Sets up the adapter once the BIOS has set the video mode, and leaves it in
// the fill state. `attributes` are the 20 registers of the attribute
// controller. Waits for the vertical retrace first.
void DisplayHwConfigureEgaVga(const uint8_t *attributes);

// Makes `plane`, 0..3, the only one that writes change. Unmasked state.
void DisplayHwSelectWritePlane(uint16_t plane);

// Writes one byte of video memory, in whatever state the adapter is.
void DisplayHwWriteByte(uint16_t segment, uint16_t offset, uint16_t value);

// Unmasked state: plane data.

// Enters the unmasked state, with the bit mask selected.
void DisplayHwBeginUnmasked(void);

// Returns to the fill state, but without the bit mask selected. Set the fill
// colour before drawing lines, shapes or text.
void DisplayHwEndUnmasked(void);

// Writes one row of a picture, `count` bytes in each plane. The bytes for
// plane 0 are at `rows`, and those for each next plane `stride` bytes further
// on. Unmasked state. Leaves only plane 3 in the Map Mask.
void DisplayHwWritePlaneRows(uint16_t segment, uint16_t offset,
                             const uint8_t *rows, uint16_t stride,
                             uint16_t count);

// Masked state: a colour per write.

// Enters the masked state with the bit mask selected.
void DisplayHwBeginMasked(void);

// Returns to the fill state, but without the bit mask selected.
void DisplayHwEndMasked(void);

// Draws the pixels of `mask` in one byte in `color`. Masked state, bit mask
// selected.
void DisplayHwColorWrite(uint16_t segment, uint16_t offset, uint8_t mask,
                         uint8_t color);

// The same for `count` consecutive bytes under one mask.
void DisplayHwColorWriteRun(uint16_t segment, uint16_t offset, uint16_t count,
                            uint16_t mask, uint16_t color);

// Draws one row of a stencil, `groups` groups wide. BlitStencil in v_video.h
// explains the data and the colours. Masked state, bit mask selected.
void DisplayHwMaskedRow(uint16_t segment, uint16_t offset, const uint8_t *masks,
                        uint16_t groups, uint16_t color0, uint16_t color1,
                        uint16_t color2);

// Fill state: the fill colour under a mask.

// Sets the colour, 0..15, in which lines, shapes and small text are drawn, and
// selects the bit mask for them.
void DisplayHwSetFillColor(uint8_t color);

// Selects the bit mask and keeps the fill colour.
void DisplayHwSelectBitMask(void);

// Makes `rows` rows of `width` bytes black. The fill colour is 0 afterwards.
void DisplayHwClearRows(uint16_t segment, uint16_t offset, uint16_t width,
                        uint16_t rows);

// Draws the pixels of `mask` in one byte in `color`, which becomes the fill
// colour. The pair form draws the same pixels in the row below as well.
void DisplayHwPlotPixel(uint16_t segment, uint16_t offset, uint8_t mask,
                        uint8_t color);
void DisplayHwPlotPixelPair(uint16_t segment, uint16_t offset, uint8_t mask,
                            uint8_t color);

// Draws `run` pixels side by side in the fill colour, starting at pixel
// `first_bit` (0 is the leftmost) of the byte at `offset`. Bit mask selected.
void DisplayHwLineRun(uint16_t segment, uint16_t offset, uint16_t first_bit,
                      uint16_t run);

// Draws an upright run in the fill colour, one column of a steep line: the
// pixel of `mask` in `count` bytes, each `step` bytes after the one before
// (40 is a row down). Returns the offset after the last. Bit mask selected.
uint16_t DisplayHwIncrementColumn(uint16_t segment, uint16_t offset,
                                  uint16_t mask, uint16_t count, uint16_t step);

// Draws a character of the small font in the fill colour. `rows` are its five
// rows from the top. `nibble` is the half of the screen byte it goes in, 0xf0
// for the left and 0x0f for the right. Bit mask selected.
void DisplayHwGlyphRows(uint16_t segment, uint16_t offset, const uint8_t *rows,
                        uint16_t nibble);

// Span writers. They fill a polygon or a circle, which has been turned into
// one span for each row, in one of four ways:
//
//   solid             the fill colour
//   half step         two colours in a checkerboard
//   stipple half      the fill colour on every other pixel, in a checkerboard
//   stipple quarter   the fill colour on one pixel in four, the odd columns of
//                     the odd rows
//
// The stipples leave the other pixels as they were. The patterns are fixed to
// the screen, so they do not crawl when a shape moves.
//
//   endpoints    a pair of columns for each row, from the top row down: where
//                the span starts, and the column after its last pixel. If
//                they are equal or crossed, nothing is drawn in that row.
//   count        the number of rows
//   row_offset   the byte at which the lowest row starts. The rows are drawn
//                from there upward.
//   odd_below    1 if the row below the lowest one has an odd number, else 0.
//                It sets the patterns in place.
//
// All but the half step need the bit mask selected. The half step uses the
// masked state, so set the fill colour again before the next line or shape.
typedef void (*DisplayHwSpanWriter)(uint16_t segment, const int16_t *endpoints,
                                    uint16_t count, uint16_t row_offset,
                                    uint16_t odd_below);
void DisplayHwSolidSpans(uint16_t segment, const int16_t *endpoints,
                         uint16_t count, uint16_t row_offset,
                         uint16_t odd_below);
void DisplayHwHalfStepSpans(uint16_t segment, const int16_t *endpoints,
                            uint16_t count, uint16_t row_offset,
                            uint16_t odd_below);
void DisplayHwStippleHalfSpans(uint16_t segment, const int16_t *endpoints,
                               uint16_t count, uint16_t row_offset,
                               uint16_t odd_below);
void DisplayHwStippleQuarterSpans(uint16_t segment, const int16_t *endpoints,
                                  uint16_t count, uint16_t row_offset,
                                  uint16_t odd_below);

// Sets the two colours of the half step. `color_a` goes on the pixels whose
// column and row add up to an even number, and `color_b` on the others.
void DisplayHwSetHalfStepColors(uint8_t color_a, uint8_t color_b);

// Where the colour ramp is in a page.
enum {
  kColorRampOffset = 0x1fb0
};

// Writes the colour ramp: sixteen bytes below the visible rows of the page at
// `segment`, with byte n eight pixels of colour n. The half step reads one of
// them to fill the latches with a colour, so every page needs the ramp and
// nothing may overwrite it. Leaves the adapter in the masked state.
void DisplayHwInitializeColorRamp(uint16_t segment);

// Sprites and the moving map: four plane bytes for a group of eight pixels.
// Unmasked state.

// Gets the adapter ready for the sprite writers below. Call it after
// DisplayHwBeginUnmasked, once for each sprite.
void DisplayHwBeginSpriteColumns(void);

// Draws one group of a sprite: the bytes `planes[0..3]` in the pixels of
// `mask`. The other pixels keep what is on the screen.
void DisplayHwSpriteColumn(uint16_t segment, uint16_t offset, uint8_t mask,
                           const uint8_t *planes);

// Draws one row of a sprite that is an even number of groups wide. A group is
// five bytes: the mask, then the four planes, in the order 0, 1, 2, 3 for the
// first group of a pair and 3, 2, 1, 0 for the second.
void DisplayHwEvenSpriteRow(uint16_t segment, uint16_t offset,
                            const uint8_t *cells, uint16_t groups);

// The window blit: draws the part of the moving map that shows in the right
// MFD. The map can start at any pixel, so a byte on the screen usually shows
// the end of one group of the map and the start of the next.
//
// The map is 144 pixels wide, in plain order, so its rows are 72 bytes apart.
// If its left edge is in the window, `source` is the first group of the map
// and `first_column_mask` is set. If the map is cut off on the left, `source`
// is the group across the window's left edge and `first_column_mask` is 0.
// DrawMfdMapWindow in cockpit.c works all this out.
typedef struct PositionAdjustedBlit {
  uint16_t segment;       // the page
  uint16_t offset;        // the first byte to draw in the top row
  const uint8_t *source;  // the group to start from in the top row
  uint8_t columns;        // bytes to draw in a row, without the one that
                          // trailing_mask adds
  uint8_t rows;
  uint8_t rotate;             // how far the adapter turns each byte to the
                              // right as it is written, 0..7 pixels
  uint8_t mask;               // the bits of a byte that come from the group
                              // before, as they are before that turn
  uint8_t first_column_mask;  // the pixels of the map in the first byte, if
                              // its left edge is in the window, or 0
  uint8_t trailing_mask;      // the pixels of the map in one byte more, if
                              // its right edge is in the window, or 0
} PositionAdjustedBlit;

// Unmasked state. Leaves the Bit Mask as the last byte needed it.
void DisplayHwPositionAdjustedSpriteWindow(const PositionAdjustedBlit *blit);

// Display pages and palette.

// Shows another page: `high` is its DrawPageState.crtc_start_high. The adapter
// takes it over at the next vertical retrace.
void DisplayHwSetDisplayStart(uint16_t high);

// Returns at the start of the next vertical retrace.
void DisplayHwWaitForVBlank(void);

// Sends a palette to the adapter, which shows it at once. `video_mode` decides
// which of its two forms is used, the one for a VGA or the one for an EGA.
void DisplayHwUploadPalette(uint8_t video_mode, const PalettePreset *palette);

#endif  // RETAL_I_VIDEO_H
