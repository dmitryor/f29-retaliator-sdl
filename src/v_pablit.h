// v_pablit.h: Draws the moving map in the right MFD, which can start at any
// pixel (DisplayHwPositionAdjustedSpriteWindow in i_video.h).
//
// A byte on the screen usually shows the end of one group of the map and the
// start of the next. For each such byte this takes some bits from the one
// group and the rest from the other. The bits are then all there, but in the
// wrong place. The adapter puts that right: it turns
// every byte to the right as it is written (its Data Rotate register).
//
// This is code, not an ordinary header. i_video.c includes it once, and defines
// these first, and also WriteIndexed(port, index, value), GRAPHICS_PORT and
// SEQUENCER_PORT:
//
//   PaCursor                       a pointer to a byte on the screen; ++ moves
//                                  it 8 pixels to the right
//   PA_ENTER(segment)              tells which page is drawn on
//   PA_CURSOR_AT(segment, offset)  a cursor at that byte
//   PA_STORE(cursor, value)        writes a byte
//   PA_LATCH(cursor)               reads a byte to fill the latches
//   PA_OUT(port, value)            writes a byte to a port
//
// The original has one copy of this code for a map cut off on the left
// (@@LeftClipped) and one for a map whose left edge shows (@@WholeLeftEdge).
// (BlitImageInWindow, display.inc 5f0f.)

#ifndef RETAL_V_PABLIT_H
#define RETAL_V_PABLIT_H

#include "i_video.h"
#include "v_video.h"

// Bytes in a row of the map: 144 pixels are 18 groups of four planes.
#define PA_MAP_ROW_BYTES 72

// Draws `columns` whole bytes of a row, at least one. Each takes the bits of
// `mask` from one group and the rest from the group after it. `source` is the
// first of the two for the first byte.
//
// All the pixels of the bytes change, so what is on the screen is not read.
static void PaFullColumns(PaCursor column, const uint8_t *source,
                          uint8_t columns, uint8_t mask) {
  const uint8_t *previous = source;
  const uint8_t *group = source + DISPLAY_PLANE_COUNT;

  do {
    uint8_t plane;

    // This way of combining takes the bits of `mask` from `previous` and the
    // others from `current`.
    for (plane = 0; plane < DISPLAY_PLANE_COUNT; ++plane) {
      uint8_t current = group[plane];

      PA_OUT(SEQUENCER_PORT + 1, (uint8_t)(1u << plane));
      PA_STORE(column,
               (uint8_t)(current ^ ((current ^ previous[plane]) & mask)));
    }
    previous = group;
    group += DISPLAY_PLANE_COUNT;
    ++column;
  } while (--columns != 0);
}

// Draws the byte at the left or right edge of the map, where only the pixels of
// `bit_mask` change. They all come from one group.
static void PaGatedColumn(PaCursor cursor, const uint8_t *group,
                          uint8_t bit_mask) {
  uint8_t plane;

  PA_OUT(GRAPHICS_PORT + 1, bit_mask);
  PA_LATCH(cursor);
  for (plane = 0; plane < DISPLAY_PLANE_COUNT; ++plane) {
    PA_OUT(SEQUENCER_PORT + 1, (uint8_t)(1u << plane));
    PA_STORE(cursor, group[plane]);
  }
}

void DisplayHwPositionAdjustedSpriteWindow(const PositionAdjustedBlit *blit) {
  const uint8_t *source = blit->source;
  uint16_t segment = blit->segment;
  uint16_t offset = blit->offset;
  uint8_t columns = blit->columns;
  uint8_t rows = blit->rows;
  uint8_t mask = blit->mask;
  uint8_t first_column_mask = blit->first_column_mask;
  uint8_t trailing_mask = blit->trailing_mask;
  // If the map's left edge shows, the first byte is drawn on its own.
  uint8_t start = first_column_mask != 0 ? 1 : 0;
  uint8_t full_columns;

  if (columns == 0 || rows == 0) {
    return;
  }
  full_columns = columns - start;

  PA_ENTER(segment);
  // Set the turn, and select the bit mask and the plane mask for the writes
  // below.
  WriteIndexed(GRAPHICS_PORT, 3, blit->rotate);
  PA_OUT(GRAPHICS_PORT, 8);
  PA_OUT(SEQUENCER_PORT, 2);

  do {
    if (start != 0) {
      // The map's left edge.
      PaGatedColumn(PA_CURSOR_AT(segment, offset), source, first_column_mask);
    }
    PA_OUT(GRAPHICS_PORT + 1, 0xff);
    if (full_columns != 0) {
      PaFullColumns(PA_CURSOR_AT(segment, (uint16_t)(offset + start)), source,
                    full_columns, mask);
    }
    if (trailing_mask != 0) {
      // The map's right edge.
      PaGatedColumn(PA_CURSOR_AT(segment, (uint16_t)(offset + columns)),
                    source + (uint16_t)columns * DISPLAY_PLANE_COUNT,
                    trailing_mask);
    }
    source += PA_MAP_ROW_BYTES;
    offset += DISPLAY_ROW_BYTES;
  } while (--rows != 0);

  // Turn bytes no longer. The bit mask stays as the last byte needed it, as in
  // the original. All other drawing sets it before it writes.
  WriteIndexed(GRAPHICS_PORT, 3, 0);
}

#endif  // RETAL_V_PABLIT_H
