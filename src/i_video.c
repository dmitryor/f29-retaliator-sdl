// i_video.c: The display adapter (i_video.h, which explains it), imitated on
// the pixels of i_vga.h.
//
// The drawing routines read and write video memory in the same order as those
// of the original. But a write changes whole pixels here, not bits in planes,
// and what the adapter's registers would hold is in g_pen.
//
// Two parts are in files of their own, v_span.h for spans and v_pablit.h for
// the moving map. They have retal-c's code, and the macros defined before
// each #include make it draw here.

#include "i_video.h"

#include <string.h>

#include "v_palette.h"
#include "i_machine.h"
#include "i_vga.h"

// What decides which pixels a write changes, and to what.
typedef struct Pen {
  uint8_t fill_color;  // the colour of the fill state
  uint8_t plane_data;  // 1 in the unmasked state
  uint8_t masked;      // 1 in the masked state
  uint8_t bit_mask;    // the pixels that a write changes, the leftmost in
                       // bit 7
  uint8_t planes;      // the bits of a colour that it changes, one for each
                       // plane
  uint8_t rotate;      // how far a byte is turned to the right before it is
                       // written; only the window blit uses this
  uint8_t latch[8];    // the latches: the eight pixels read last
} Pen;

static Pen g_pen;

// The address of a byte of video memory. The page at segment 0xa200 starts at
// address 0x2000, so a segment and an offset make one number of 16 bits.
typedef uint16_t VideoCursor;

static inline VideoCursor VideoAt(uint16_t segment, uint16_t offset) {
  return (VideoCursor)((uint16_t)((segment - kVgaSegment) << 4) + offset);
}

// Reads a byte, which puts its eight pixels in the latches. What a program
// gets is always 0xff, because the game has set the adapter so (read mode 1).
static inline uint8_t VideoLoad(VideoCursor at) {
  memcpy(g_pen.latch, VgaPixels(at), sizeof(g_pen.latch));
  return 0xff;
}

static inline uint8_t RotateRight(uint8_t value, uint8_t count) {
  count &= 7;
  return (uint8_t)((value >> count) | (value << ((8 - count) & 7)));
}

// Writes `value` to the byte at `at`. A pixel in the bit mask gets the new
// colour, and any other pixel gets that of the latches.
static void VideoStore(VideoCursor at, uint8_t value) {
  uint8_t *pixels = VgaPixels(at);
  uint8_t data = RotateRight(value, g_pen.rotate);
  uint8_t color = g_pen.masked ? (uint8_t)(value & 0x0f) : g_pen.fill_color;
  uint8_t bit;

  for (bit = 0; bit < 8; ++bit) {
    uint8_t select = (uint8_t)(0x80 >> bit);
    uint8_t next;

    if ((g_pen.bit_mask & select) == 0) {
      next = g_pen.latch[bit];
    } else if (g_pen.plane_data && !g_pen.masked) {
      // The pixel's bit of the byte goes to every plane that may change.
      next = (data & select) != 0 ? 0x0f : 0x00;
    } else {
      next = color;
    }
    pixels[bit] =
        (uint8_t)((pixels[bit] & ~g_pen.planes) | (next & g_pen.planes));
  }
}

// ANDs `value` to a byte. This is how the game draws in one instruction: the
// read fills the latches, and because it gives 0xff, `value` is written as it
// is.
static inline void VideoAnd(VideoCursor at, uint8_t value) {
  VideoStore(at, (uint8_t)(VideoLoad(at) & value));
}

// Writes `value` to `count` bytes, without reading them.
static inline void VideoFill(VideoCursor at, uint8_t value, uint16_t count) {
  while (count-- != 0) {
    VideoStore(at++, value);
  }
}

// The fill state (i_video.h).
static void EnterFillState(void) {
  g_pen.plane_data = 0;
  g_pen.masked = 0;
  g_pen.planes = 0x0f;
}

void DisplayHwConfigureEgaVga(const uint8_t *attributes) {
  uint8_t index;

  DisplayHwWaitForVBlank();
  for (index = 0; index < 20; ++index) {
    VgaSetAttribute(index, attributes[index]);
  }
  // Fill state, colour 0, all pixels in the bit mask, bytes not turned.
  memset(&g_pen, 0, sizeof(g_pen));
  EnterFillState();
  g_pen.bit_mask = 0xff;
}

void DisplayHwSelectWritePlane(uint16_t plane) {
  g_pen.planes = (uint8_t)(1 << plane);
}

void DisplayHwWriteByte(uint16_t segment, uint16_t offset, uint16_t value) {
  VideoStore(VideoAt(segment, offset), (uint8_t)value);
}

void DisplayHwWritePlaneRows(uint16_t segment, uint16_t offset,
                             const uint8_t *rows, uint16_t stride,
                             uint16_t count) {
  VideoCursor target = VideoAt(segment, offset);
  uint8_t plane;

  for (plane = 0; plane < 4; ++plane) {
    const uint8_t *source = rows + plane * stride;
    uint16_t index;

    g_pen.planes = (uint8_t)(1 << plane);
    for (index = 0; index < count; ++index) {
      VideoStore((VideoCursor)(target + index), source[index]);
    }
  }
}

void DisplayHwBeginUnmasked(void) {
  g_pen.masked = 0;
  g_pen.plane_data = 1;
  g_pen.bit_mask = 0xff;
}

void DisplayHwEndUnmasked(void) {
  g_pen.planes = 0x0f;
  g_pen.plane_data = 0;
}

void DisplayHwBeginMasked(void) {
  g_pen.masked = 1;
}

void DisplayHwEndMasked(void) {
  g_pen.masked = 0;
}

// (DrawLine, 0a51.)
uint16_t DisplayHwIncrementColumn(uint16_t segment, uint16_t offset,
                                  uint16_t mask, uint16_t count,
                                  uint16_t step) {
  VideoCursor pixel;

  if (count == 0) {
    return offset;
  }
  g_pen.bit_mask = (uint8_t)mask;
  pixel = VideoAt(segment, offset);
  // Adding 1 to a byte is one instruction that reads it, which fills the
  // latches, and writes it back, which draws. In the fill state the value
  // written does not matter.
  do {
    VideoStore(pixel, (uint8_t)(VideoLoad(pixel) + 1));
    pixel = (VideoCursor)(pixel + step);
    offset = (uint16_t)(offset + step);
  } while (--count != 0);
  return offset;
}

void DisplayHwMaskedRow(uint16_t segment, uint16_t offset, const uint8_t *masks,
                        uint16_t groups, uint16_t color0, uint16_t color1,
                        uint16_t color2) {
  VideoCursor destination = VideoAt(segment, offset);

  for (; groups != 0; --groups) {
    uint8_t mask0 = masks[0];
    uint8_t mask1 = masks[1];

    g_pen.bit_mask = mask0;
    VideoAnd(destination, (uint8_t)color0);
    g_pen.bit_mask = mask1;
    VideoAnd(destination, (uint8_t)color1);
    g_pen.bit_mask = (uint8_t)(mask0 & mask1);
    VideoAnd(destination, (uint8_t)color2);
    ++destination;
    masks += 2;
  }
}

// (BlitGlyph, 592a.)
void DisplayHwGlyphRows(uint16_t segment, uint16_t offset, const uint8_t *rows,
                        uint16_t nibble) {
  VideoCursor destination = VideoAt(segment, offset);
  uint8_t row;

  for (row = 0; row < 5; ++row) {
    uint8_t mask = (uint8_t)(rows[row] & (uint8_t)nibble);

    g_pen.bit_mask = mask;
    VideoAnd((VideoCursor)(destination + row * 40), mask);
  }
}

void DisplayHwColorWrite(uint16_t segment, uint16_t offset, uint8_t mask,
                         uint8_t color) {
  g_pen.bit_mask = mask;
  VideoAnd(VideoAt(segment, offset), color);
}

// A real adapter needs its registers selected here, so that the sprite writers
// can send only the values. (66ca, 672c.)
void DisplayHwBeginSpriteColumns(void) {
}

// (BlitInlineSpritePlanar, 66d5.)
void DisplayHwSpriteColumn(uint16_t segment, uint16_t offset, uint8_t mask,
                           const uint8_t *planes) {
  VideoCursor target = VideoAt(segment, offset);
  uint8_t plane;

  g_pen.bit_mask = mask;
  (void)VideoLoad(target);
  for (plane = 0; plane < 4; ++plane) {
    g_pen.planes = (uint8_t)(1u << plane);
    VideoStore(target, planes[plane]);
  }
}

// The AND of the first plane also fills the latches for the other three.
// (BlitSpriteEvenWidth, 673f.)
void DisplayHwEvenSpriteRow(uint16_t segment, uint16_t offset,
                            const uint8_t *cells, uint16_t groups) {
  static const uint8_t kForward[4] = {1, 2, 4, 8};
  static const uint8_t kBackward[4] = {8, 4, 2, 1};
  VideoCursor target = VideoAt(segment, offset);

  while (groups != 0) {
    const uint8_t *order = (groups & 1) == 0 ? kForward : kBackward;

    g_pen.bit_mask = cells[0];
    g_pen.planes = order[0];
    VideoAnd(target, cells[1]);
    g_pen.planes = order[1];
    VideoStore(target, cells[2]);
    g_pen.planes = order[2];
    VideoStore(target, cells[3]);
    g_pen.planes = order[3];
    VideoStore(target, cells[4]);
    ++target;
    cells += 5;
    --groups;
  }
}

// What v_pablit.h needs to draw here. It sends bytes to the ports of a real
// adapter, where the first of two ports takes the number of a register and
// the next one its value. Of what it sends, only three things count here: the
// planes that may change, the bit mask, and how far a byte is turned.
#define GRAPHICS_PORT 0x03ce
#define SEQUENCER_PORT 0x03c4

static void PenOut(uint16_t port, uint8_t value) {
  if (port == SEQUENCER_PORT + 1) {
    g_pen.planes = value;
  } else if (port == GRAPHICS_PORT + 1) {
    g_pen.bit_mask = value;
  }
}

static void WriteIndexed(uint16_t port, uint8_t index, uint8_t value) {
  if (port == GRAPHICS_PORT && index == 3) {
    g_pen.rotate = value;
  }
}

typedef VideoCursor PaCursor;

#define PA_ENTER(segment) ((void)0)
#define PA_CURSOR_AT(segment, offset) VideoAt((segment), (offset))
#define PA_STORE(cursor, value) VideoStore((cursor), (uint8_t)(value))
#define PA_LATCH(cursor) ((void)VideoLoad(cursor))
#define PA_OUT(port, value) PenOut((port), (uint8_t)(value))

#include "v_pablit.h"

// asm: InitDitherScratch 64e9..6518
// The half step of v_span.h reads the ramp.
void DisplayHwInitializeColorRamp(uint16_t segment) {
  uint8_t color;

  g_pen.masked = 1;
  g_pen.bit_mask = 0xff;
  for (color = 0; color < 16; ++color) {
    VideoStore(VideoAt(segment, (uint16_t)(kColorRampOffset + color)), color);
  }
}

// If the mask has all pixels, nothing needs to be read first, and the run is
// one fast fill.
void DisplayHwColorWriteRun(uint16_t segment, uint16_t offset, uint16_t count,
                            uint16_t mask, uint16_t color) {
  VideoCursor destination = VideoAt(segment, offset);

  if (count == 0) {
    return;
  }
  g_pen.bit_mask = (uint8_t)mask;
  if (mask == 0xff) {
    VideoFill(destination, (uint8_t)color, count);
    return;
  }
  do {
    VideoAnd(destination, (uint8_t)color);
    ++destination;
  } while (--count != 0);
}

// What v_span.h needs to draw here. It sets two registers of the Graphics
// Controller: 0, the fill colour, and 8, the bit mask.
static void PenIndex(uint8_t index, uint8_t value) {
  if (index == 0) {
    g_pen.fill_color = (uint8_t)(value & 0x0f);
  } else if (index == 8) {
    g_pen.bit_mask = value;
  }
}

#define RETAL_SPAN_POINTER VideoCursor
#define RETAL_SPAN_ADDRESS(segment, offset) VideoAt(segment, offset)
#define RETAL_SPAN_INDEX(index, value) PenIndex((index), (uint8_t)(value))
#define RETAL_SPAN_SELECT_MASK() ((void)0)
#define RETAL_SPAN_MASK(mask) (g_pen.bit_mask = (uint8_t)(mask))
#define RETAL_SPAN_AND(at, color) VideoAnd((at), (uint8_t)(color))
#define RETAL_SPAN_FILL(at, color, count) \
  VideoFill((at), (uint8_t)(color), (uint16_t)(count))
#define RETAL_SPAN_LATCH(segment, offset) \
  ((void)VideoLoad(VideoAt((segment), (offset))))
#include "v_span.h"

void DisplayHwSetDisplayStart(uint16_t high) {
  VgaSetDisplayStart((uint16_t)(high << 8));
}

void DisplayHwUploadPalette(uint8_t video_mode, const PalettePreset *palette) {
  uint16_t index;

  if (video_mode == kVideoModeVga) {
    // The palette has 8 bits for each part of a colour and the card takes 6.
    const uint8_t *stream = (const uint8_t *)&palette->rgb;

    for (index = 0; index < kPaletteColorCount; ++index) {
      VgaSetDacColor((uint8_t)index, (uint8_t)(stream[index * 3] >> 2),
                     (uint8_t)(stream[index * 3 + 1] >> 2),
                     (uint8_t)(stream[index * 3 + 2] >> 2));
    }
    return;
  }

  // With 200 rows, an EGA has its brighter colours 8..15 at 0x10..0x17.
  for (index = 0; index < kPaletteColorCount; ++index) {
    uint8_t value = palette->attr.regs[index];

    if (value >= 8) {
      value += 8;
    }
    VgaSetAttribute((uint8_t)index, value);
  }
}

// If a retrace is going on, this waits for it to end first. (WaitForVBlank,
// 636f.)
void DisplayHwWaitForVBlank(void) {
  while (VgaInVerticalRetrace()) {
    MachineService();
  }
  while (!VgaInVerticalRetrace()) {
    MachineService();
  }
}
