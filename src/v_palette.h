// v_palette.h: The palettes: sixteen colours for a screen, and the tables that
// change a few of them for a theatre of war.
//
// Every colour is given twice, once for a VGA, which can mix it freely, and
// once for an EGA. To change a colour, change both. Colour 0 has to stay
// black, because the pages are cleared with it. The layouts are the
// original's, and v_video.c checks them.
#ifndef RETAL_V_PALETTE_H
#define RETAL_V_PALETTE_H

#include <stdint.h>

enum {
  kPaletteColorCount = 16
};

#pragma pack(push, 1)

// One colour for a VGA, 0..255 for each component. The adapter uses only the
// upper six bits.
typedef struct VgaColor {
  uint8_t r;
  uint8_t g;
  uint8_t b;
} VgaColor;

// The sixteen colours for a VGA.
typedef struct PaletteRgbBlock {
  VgaColor colors[kPaletteColorCount];
} PaletteRgbBlock;

// The sixteen colours for an EGA, which has 16 fixed ones to choose from: 0..7
// are black, blue, green, cyan, red, magenta, brown and grey, and 8..15 the
// brighter forms of the same.
typedef struct PaletteAttrBlock {
  uint8_t regs[kPaletteColorCount];
} PaletteAttrBlock;

// asm: PaletteTableBase 6a7a..6f0b
// A complete palette, the same sixteen colours in both forms.
typedef struct PalettePreset {
  PaletteRgbBlock rgb;
  PaletteAttrBlock attr;
} PalettePreset;

// asm: PaletteTableBase 6a7a..6f0b
// A new colour for one entry of a palette, in both forms. Which entry it is
// comes from a separate list of colour numbers.
typedef struct PalettePatchEntry {
  uint8_t r;
  uint8_t g;
  uint8_t b;
  uint8_t ega_reg;
} PalettePatchEntry;

// The four colours in which the campaign pages differ from theatre to theatre.
// (CampaignPaletteEntries, 6ec1.)
typedef struct CampaignPalettePatchSet {
  PalettePatchEntry entries[4];
} CampaignPalettePatchSet;

#pragma pack(pop)

#endif  // RETAL_V_PALETTE_H
