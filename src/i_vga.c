// i_vga.c: The display card of the emulated PC (i_vga.h): its video memory,
// its colours and its timing.

#include "i_vga.h"

#include <string.h>

enum {
  // 65536 addresses with eight pixels each.
  kVgaPixelCount = 0x10000 * 8
};

typedef struct Vga {
  enum VgaCard card;
  uint8_t pixels[kVgaPixelCount];
  uint16_t display_start;
  uint8_t attribute[kVgaAttributeCount];
  uint8_t dac[256][3];
  uint64_t now_ns;
} Vga;

static Vga g_vga;

// A frame takes 14.3 ms on a VGA (70 a second) and 16.7 ms on an EGA (60 a
// second).
static uint64_t FramePeriodNs(void) {
  return g_vga.card == kVgaCardEga ? 16688154u : 14268214u;
}

// The part of a frame that the vertical retrace takes. A VGA's frame has 449
// lines and shows 400, each of the 200 rows twice, which leaves 1.6 ms. An
// EGA's has 262 and shows 200, which leaves 3.9 ms.
static uint64_t BlankNs(void) {
  return g_vga.card == kVgaCardEga ? FramePeriodNs() * 62 / 262
                                   : FramePeriodNs() * 49 / 449;
}

// Fills the first 64 colours of the DAC with those of an EGA with 350 rows.
// The number of such a colour is made of two bits each for red, green and blue:
// bits 2, 1 and 0 add two thirds of the full strength, and bits 5, 4 and 3 add
// one third. The other 192 are black.
//
// The BIOS of a VGA loads other colours for mode 0x0d. The difference is never
// seen, because the game sets its own before it shows a picture.
static void LoadDefaultDac(void) {
  uint16_t index;

  memset(g_vga.dac, 0, sizeof(g_vga.dac));
  for (index = 0; index < 64; ++index) {
    uint8_t red = (uint8_t)(((index >> 2) & 1) * 2 + ((index >> 5) & 1));
    uint8_t green = (uint8_t)(((index >> 1) & 1) * 2 + ((index >> 4) & 1));
    uint8_t blue = (uint8_t)((index & 1) * 2 + ((index >> 3) & 1));

    g_vga.dac[index][0] = (uint8_t)(red * 21);
    g_vga.dac[index][1] = (uint8_t)(green * 21);
    g_vga.dac[index][2] = (uint8_t)(blue * 21);
  }
}

void VgaReset(enum VgaCard card) {
  uint8_t index;

  memset(&g_vga, 0, sizeof(g_vga));
  g_vga.card = card;
  // The colours 8..15, the brighter ones, are numbers 0x10..0x17 of the card.
  for (index = 0; index < 16; ++index) {
    g_vga.attribute[index] = index < 8 ? index : (uint8_t)(index + 8);
  }
  g_vga.attribute[0x10] = 0x01;
  g_vga.attribute[0x12] = 0x0f;
  LoadDefaultDac();
}

uint8_t *VgaPixels(uint16_t address) {
  return g_vga.pixels + ((uint32_t)address << 3);
}

void VgaSetDisplayStart(uint16_t address) {
  g_vga.display_start = address;
}

void VgaSetAttribute(uint8_t index, uint8_t value) {
  if (index < kVgaAttributeCount) {
    g_vga.attribute[index] = value;
  }
}

void VgaSetDacColor(uint8_t index, uint8_t red, uint8_t green, uint8_t blue) {
  g_vga.dac[index][0] = (uint8_t)(red & 0x3f);
  g_vga.dac[index][1] = (uint8_t)(green & 0x3f);
  g_vga.dac[index][2] = (uint8_t)(blue & 0x3f);
}

void VgaSetTime(uint64_t nanoseconds) {
  g_vga.now_ns = nanoseconds;
}

uint8_t VgaInVerticalRetrace(void) {
  return g_vga.now_ns % FramePeriodNs() >= FramePeriodNs() - BlankNs();
}

uint64_t VgaFramePeriodNs(void) {
  return FramePeriodNs();
}

// The colour that the monitor of an EGA shows. With 200 rows it takes bits 2,
// 1 and 0 for red, green and blue and bit 4 for "brighter". It shows dark
// yellow (6) as brown.
static uint32_t EgaColor(uint8_t attribute) {
  uint8_t intensity = (attribute & 0x10) ? 0x55 : 0x00;
  uint8_t red = (attribute & 4) ? 0xaa : 0x00;
  uint8_t green = (attribute & 2) ? 0xaa : 0x00;
  uint8_t blue = (attribute & 1) ? 0xaa : 0x00;

  if ((attribute & 0x17) == 0x06) {
    green = 0x55;
  }
  return ((uint32_t)(red + intensity) << 16) |
         ((uint32_t)(green + intensity) << 8) | (uint32_t)(blue + intensity);
}

// Stretches 0..63 to 0..255.
static uint8_t Expand6(uint8_t value) {
  return (uint8_t)((value << 2) | (value >> 4));
}

void VgaScanOut(uint32_t *pixels) {
  uint32_t colors[16];
  uint8_t plane_enable = g_vga.attribute[0x12] & 0x0f;
  uint8_t dac_page = (uint8_t)((g_vga.attribute[0x14] & 0x0c) << 4);
  uint16_t index;
  uint16_t row;

  for (index = 0; index < 16; ++index) {
    uint8_t attribute = g_vga.attribute[index & plane_enable] & 0x3f;

    if (g_vga.card == kVgaCardEga) {
      colors[index] = EgaColor(attribute);
    } else {
      const uint8_t *dac = g_vga.dac[attribute | dac_page];

      colors[index] = ((uint32_t)Expand6(dac[0]) << 16) |
                      ((uint32_t)Expand6(dac[1]) << 8) | Expand6(dac[2]);
    }
  }
  for (row = 0; row < kVgaHeight; ++row) {
    uint16_t address = (uint16_t)(g_vga.display_start + row * kVgaRowBytes);
    uint16_t column;

    // Group by group, so that a row that reaches the end of video memory goes
    // on at its start.
    for (column = 0; column < kVgaRowBytes; ++column) {
      const uint8_t *source = VgaPixels(address++);
      uint8_t bit;

      for (bit = 0; bit < 8; ++bit) {
        *pixels++ = colors[source[bit] & 0x0f];
      }
    }
  }
}
