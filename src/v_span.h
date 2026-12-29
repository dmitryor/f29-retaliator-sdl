// v_span.h: Draws pixels, level runs and the spans of polygons, for the
// functions of i_video.h that do so.
//
// This is code, not an ordinary header. i_video.c includes it once. It draws
// only through these macros, which the file that includes it defines first:
//
//   RETAL_SPAN_POINTER                   the type of a pointer to video memory
//   RETAL_SPAN_ADDRESS(segment, offset)  such a pointer
//   RETAL_SPAN_INDEX(index, value)       sets a Graphics Controller register
//   RETAL_SPAN_SELECT_MASK()             selects the bit mask
//   RETAL_SPAN_MASK(mask)                sets the bit mask, once selected
//   RETAL_SPAN_AND(at, value)            reads a byte, ANDs it, writes it back
//   RETAL_SPAN_FILL(at, value, count)    writes `count` equal bytes
//   RETAL_SPAN_LATCH(segment, offset)    reads a byte to fill the latches
//
// i_video.h explains the bit mask, the latches and the states of the adapter.
//
// Each run of pixels is drawn in three parts: the pixels in its first byte, the
// whole bytes, and the pixels in its last byte. `reach` is where the run ends,
// counted in pixels from the left of its first byte, so less than 8 means that
// it ends in the byte it starts in.
#ifndef RETAL_V_SPAN_H
#define RETAL_V_SPAN_H

#include <stdint.h>

#if defined(RETAL_SPAN_POINTER)

// The pixels of a byte from pixel n on to the right, 0 being the leftmost. With
// ~, those to the left of pixel n.
static const uint8_t kSpanFirstMask[8] = {0xff, 0x7f, 0x3f, 0x1f,
                                          0x0f, 0x07, 0x03, 0x01};

// Draws in the pixels of the bit mask. The byte is read first, so that the
// other pixels stay as they are. In the masked state `value` is the colour. In
// the fill state it does not matter. (In both the byte read is 0xff, so the
// AND leaves `value` as it is.)
#define LATCH_WRITE(at, value) RETAL_SPAN_AND(at, (uint8_t)(value))

// asm: SetFillColor c3bb..c3d6
// deliberate D018 c3c5: no packed-pixel tail (Smc_PackedPixelFillColor).
void DisplayHwSetFillColor(uint8_t color) {
  RETAL_SPAN_INDEX(0, color);
  RETAL_SPAN_SELECT_MASK();
}

// (ClearRect, display.inc 61ed.)
void DisplayHwClearRows(uint16_t segment, uint16_t offset, uint16_t width,
                        uint16_t rows) {
  RETAL_SPAN_POINTER at = RETAL_SPAN_ADDRESS(segment, offset);

  RETAL_SPAN_INDEX(0, 0);
  RETAL_SPAN_INDEX(8, 0xff);
  for (; rows != 0; --rows) {
    RETAL_SPAN_FILL(at, 0, width);
    at += 40;
  }
}

// (DrawPixel, plot.inc 023a.)
void DisplayHwPlotPixel(uint16_t segment, uint16_t offset, uint8_t mask,
                        uint8_t color) {
  RETAL_SPAN_INDEX(0, color);
  RETAL_SPAN_INDEX(8, mask);
  LATCH_WRITE(RETAL_SPAN_ADDRESS(segment, offset), mask);
}

// (DrawDoublePixel, plot.inc 0294.)
void DisplayHwPlotPixelPair(uint16_t segment, uint16_t offset, uint8_t mask,
                            uint8_t color) {
  RETAL_SPAN_POINTER at = RETAL_SPAN_ADDRESS(segment, offset);

  RETAL_SPAN_INDEX(0, color);
  RETAL_SPAN_INDEX(8, mask);
  LATCH_WRITE(at, mask);
  LATCH_WRITE(at + 40, mask);
}

void DisplayHwSelectBitMask(void) {
  RETAL_SPAN_SELECT_MASK();
}

// (DrawLine, plot.inc 09cc.)
void DisplayHwLineRun(uint16_t segment, uint16_t offset, uint16_t first_bit,
                      uint16_t run) {
  RETAL_SPAN_POINTER at = RETAL_SPAN_ADDRESS(segment, offset);
  uint16_t reach = first_bit + run;
  uint8_t mask;

  if (reach < 8) {
    mask = kSpanFirstMask[first_bit] ^ kSpanFirstMask[reach];
    RETAL_SPAN_MASK(mask);
    LATCH_WRITE(at, mask);
    return;
  }
  mask = kSpanFirstMask[first_bit];
  RETAL_SPAN_MASK(mask);
  LATCH_WRITE(at, mask);
  ++at;
  reach -= 8;
  if (reach >= 8) {
    RETAL_SPAN_MASK(0xff);
    RETAL_SPAN_FILL(at, 0xff, reach >> 3);
    at += reach >> 3;
  }
  // If the run ends with a whole byte, this mask is 0 and draws nothing.
  mask = (uint8_t)~kSpanFirstMask[reach & 7];
  RETAL_SPAN_MASK(mask);
  LATCH_WRITE(at, mask);
}

// asm: DrawHLineSpans 0c3d..0c9d
void DisplayHwSolidSpans(uint16_t segment, const int16_t *endpoints,
                         uint16_t count, uint16_t row_offset,
                         uint16_t odd_below) {
  const int16_t *endpoint = endpoints + count * 2;
  RETAL_SPAN_POINTER row = RETAL_SPAN_ADDRESS(segment, row_offset);

  for (; count != 0; --count) {
    RETAL_SPAN_POINTER at;
    uint16_t left;
    int16_t width;
    uint16_t phase;
    uint16_t reach;
    uint8_t mask;

    endpoint -= 2;
    left = endpoint[0];
    width = endpoint[1] - left;
    if (width <= 0) {
      goto advance_span;
    }
    at = row + (left >> 3);
    phase = left & 7;
    reach = phase + width;
    if (reach < 8) {
      mask = kSpanFirstMask[phase] ^ kSpanFirstMask[reach];
      RETAL_SPAN_MASK(mask);
      LATCH_WRITE(at, mask);
      goto advance_span;
    }
    mask = kSpanFirstMask[phase];
    RETAL_SPAN_MASK(mask);
    LATCH_WRITE(at, mask);
    ++at;
    reach -= 8;
    RETAL_SPAN_MASK(0xff);
    RETAL_SPAN_FILL(at, 0xff, reach >> 3);
    at += reach >> 3;
    mask = (uint8_t)~kSpanFirstMask[reach & 7];
    RETAL_SPAN_MASK(mask);
    LATCH_WRITE(at, mask);
  advance_span:
    row -= 40;
  }
  (void)odd_below;
}

// Draws the pixels of `mask` in one byte of a half step: all of them in the
// first colour, then those in odd columns (0x55) in the second.
#define HALF_STEP_BYTE(at, mask)              \
  do {                                        \
    uint8_t mask_ = (uint8_t)(mask);          \
    RETAL_SPAN_MASK(mask_);                   \
    LATCH_WRITE(at, first);                   \
    RETAL_SPAN_MASK((uint8_t)(mask_ & 0x55)); \
    LATCH_WRITE(at, second);                  \
  } while (0)

// The two colours of the half step. (Smc_HLinePlanarHalfStepColorA and ColorB.)
static uint8_t g_half_step_color_a;
static uint8_t g_half_step_color_b;

void DisplayHwSetHalfStepColors(uint8_t color_a, uint8_t color_b) {
  g_half_step_color_a = color_a;
  g_half_step_color_b = color_b;
}

// asm: DrawHLinePlanarHalfStep 0c9d..0d36
// `first` is the colour of the even columns of a row and `second` that of the
// odd ones. They change places with every row, also where nothing is drawn.
void DisplayHwHalfStepSpans(uint16_t segment, const int16_t *endpoints,
                            uint16_t count, uint16_t row_offset,
                            uint16_t odd_below) {
  const int16_t *endpoint = endpoints + count * 2;
  RETAL_SPAN_POINTER row = RETAL_SPAN_ADDRESS(segment, row_offset);
  uint8_t first = g_half_step_color_b;
  uint8_t second = g_half_step_color_a;

  DisplayHwBeginMasked();
  if (odd_below != 0) {
    first = g_half_step_color_a;
    second = g_half_step_color_b;
  }
  for (; count != 0; --count) {
    int16_t left;
    int16_t width;

    endpoint -= 2;
    left = endpoint[0];
    width = endpoint[1] - left;
    if (width > 0) {
      RETAL_SPAN_POINTER at = row + ((uint16_t)left >> 3);
      uint16_t first_bit = left & 7;
      uint16_t reach = first_bit + width;

      if (reach < 8) {
        HALF_STEP_BYTE(at, kSpanFirstMask[first_bit] ^ kSpanFirstMask[reach]);
      } else {
        HALF_STEP_BYTE(at, kSpanFirstMask[first_bit]);
        ++at;
        reach -= 8;
        // The whole bytes take one write each. The even columns (0xaa) get
        // `first`, and the others get `second`, which the latches hold after
        // a read from the colour ramp (DisplayHwInitializeColorRamp).
        RETAL_SPAN_MASK(0xaa);
        RETAL_SPAN_LATCH(segment, (kColorRampOffset + second));
        RETAL_SPAN_FILL(at, first, reach >> 3);
        at += reach >> 3;
        HALF_STEP_BYTE(at, (uint8_t)~kSpanFirstMask[reach & 7]);
      }
    }
    {
      uint8_t swap = first;

      first = second;
      second = swap;
    }
    row -= 40;
  }
  DisplayHwEndMasked();
}

#undef HALF_STEP_BYTE

// asm: DrawHLineStippleQuarter 0e6c..0e88
// asm: DrawHLineUnrolled40 0e88..0f2f
// Draws a span of either stipple that goes on past its first byte. `pattern`
// has the pixels of a byte that this row draws. (StippleLongSpan.)
static void StippleMultiByte(RETAL_SPAN_POINTER at, uint16_t first_bit,
                             uint16_t reach, uint8_t pattern) {
  uint16_t whole;
  uint8_t mask = (uint8_t)(kSpanFirstMask[first_bit] & pattern);

  RETAL_SPAN_MASK(mask);
  LATCH_WRITE(at, mask);
  ++at;
  reach -= 8;
  RETAL_SPAN_MASK(pattern);
  for (whole = reach >> 3; whole != 0; --whole) {
    LATCH_WRITE(at, pattern);
    ++at;
  }
  mask = (uint8_t)(~kSpanFirstMask[reach & 7] & pattern);
  RETAL_SPAN_MASK(mask);
  LATCH_WRITE(at, mask);
}

// asm: DrawHLineStippleHalf 0dd8..0e1e
void DisplayHwStippleHalfSpans(uint16_t segment, const int16_t *endpoints,
                               uint16_t count, uint16_t row_offset,
                               uint16_t odd_below) {
  const int16_t *endpoint = endpoints + count * 2;
  RETAL_SPAN_POINTER row = RETAL_SPAN_ADDRESS(segment, row_offset);
  // Even columns (0xaa) in even rows, odd columns (0x55) in odd rows.
  uint8_t pattern = odd_below != 0 ? 0xaa : 0x55;

  for (; count != 0; --count) {
    int16_t left;
    int16_t width;

    endpoint -= 2;
    left = endpoint[0];
    width = endpoint[1] - left;
    if (width > 0) {
      RETAL_SPAN_POINTER at = row + ((uint16_t)left >> 3);
      uint16_t first_bit = left & 7;
      uint16_t reach = first_bit + width;

      if (reach < 8) {
        uint8_t mask =
            (uint8_t)((kSpanFirstMask[first_bit] ^ kSpanFirstMask[reach]) &
                      pattern);

        RETAL_SPAN_MASK(mask);
        LATCH_WRITE(at, mask);
      } else {
        StippleMultiByte(at, first_bit, reach, pattern);
      }
    }
    row -= 40;
    pattern ^= 0xff;
  }
}

// asm: DrawHLineStippleQuarter 0e1e..0e6c
// Draws the odd columns (0x55) of the odd rows and skips the even rows.
void DisplayHwStippleQuarterSpans(uint16_t segment, const int16_t *endpoints,
                                  uint16_t count, uint16_t row_offset,
                                  uint16_t odd_below) {
  const int16_t *endpoint = endpoints + count * 2;
  RETAL_SPAN_POINTER row = RETAL_SPAN_ADDRESS(segment, row_offset);
  uint16_t skip = odd_below;

  for (; count != 0; --count) {
    int16_t left;
    int16_t width;

    endpoint -= 2;
    if (skip != 0) {
      goto advance_span;
    }
    left = endpoint[0];
    width = endpoint[1] - left;
    if (width > 0) {
      RETAL_SPAN_POINTER at = row + ((uint16_t)left >> 3);
      uint16_t first_bit = left & 7;
      uint16_t reach = first_bit + width;

      if (reach < 8) {
        uint8_t mask =
            (uint8_t)((kSpanFirstMask[first_bit] ^ kSpanFirstMask[reach]) &
                      0x55);

        RETAL_SPAN_MASK(mask);
        LATCH_WRITE(at, mask);
      } else {
        StippleMultiByte(at, first_bit, reach, 0x55);
      }
    }
  advance_span:
    row -= 40;
    skip ^= 1;
  }
}

#undef LATCH_WRITE

#undef RETAL_SPAN_POINTER
#undef RETAL_SPAN_ADDRESS
#undef RETAL_SPAN_INDEX
#undef RETAL_SPAN_SELECT_MASK
#undef RETAL_SPAN_MASK
#undef RETAL_SPAN_AND
#undef RETAL_SPAN_LATCH
#undef RETAL_SPAN_FILL

#endif  // defined(RETAL_SPAN_POINTER)
#endif  // RETAL_V_SPAN_H
