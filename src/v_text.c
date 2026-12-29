// v_text.c: Draws text and numbers, in one of three fonts, and runs text
// scripts. v_text.h explains how to use it, and m_script.h how a script is
// written.

#include "v_text.h"

#include "m_math.h"
#include "m_script.h"
#include "resource.h"
#include "i_video.h"
#include "v_video.h"

// Where the two fonts from the resources are in the loaded data.
//
// A character is two bytes for each row, with a bit for each of 8 pixels, in
// two layers. In the big font the first byte is layer A and the second is
// layer B, as in a stencil (BlitStencil). In the proportional font it is the
// other way round. The big font starts where the proportional font's '^' would
// be, so do not use '^' and '_' in that.
#define BIG_FONT_OFFSET 0x299a
#define BIG_GLYPH_BYTES 20  // 10 rows
#define PROPORTIONAL_FONT_OFFSET 0x272e
#define PROPORTIONAL_GLYPH_BYTES 10  // 5 rows

// How far each character of the proportional font moves the pen, with the gap
// after it. From '!' on they are in the order of their codes. The first is not
// the space, which is always 4 wide, but '`', the cursor of typed text.
//
// '1' is only 2 wide. Lists that number their lines move the pen on after it to
// keep the text in line, so they need a change if this does.
static const uint8_t FontGlyphWidths[64] = {
    6, 2, 5, 8, 8, 8, 8, 4,  // ` ! " # $ % & '
    3, 3, 8, 8, 4, 8, 4, 8,  // ( ) * + , - . /
    8, 2, 8, 8, 8, 8, 8, 8,  // 0 1 2 3 4 5 6 7
    8, 8, 4, 4, 8, 8, 8, 8,  // 8 9 : ; < = > ?
    8, 8, 8, 8, 8, 8, 8, 8,  // @ A B C D E F G
    8, 2, 8, 8, 8, 8, 8, 8,  // H I J K L M N O
    8, 8, 8, 8, 8, 8, 8, 8,  // P Q R S T U V W
    8, 8, 8, 4, 8, 4, 8, 8   // X Y Z [ \ ] ^ _
};

// The small font: the five rows of each character from the top, from '@' on and
// then from the space on. A row is 4 pixels, the last of them the gap, and is
// stored twice, in both halves of the byte, so that it can go in either half of
// a byte on the screen. Change both halves together. A character without any
// pixels just leaves a gap.
//
// It stops at '='. The two characters after it, '>' and '?', would draw
// whatever comes next in memory. (BlitGlyphFont, display.inc 68ba.)
static const uint8_t kBlitGlyphFont[310] = {
    0xff, 0xff, 0xff, 0xff, 0xff,  // @, a solid block without a gap
    0xee, 0xaa, 0xee, 0xaa, 0xaa,  // A
    0xcc, 0xaa, 0xcc, 0xaa, 0xcc,  // B
    0xee, 0x88, 0x88, 0x88, 0xee,  // C
    0xcc, 0xaa, 0xaa, 0xaa, 0xcc,  // D
    0xee, 0x88, 0xcc, 0x88, 0xee,  // E
    0xee, 0x88, 0xcc, 0x88, 0x88,  // F
    0xee, 0x88, 0xaa, 0xaa, 0xee,  // G
    0xaa, 0xaa, 0xee, 0xaa, 0xaa,  // H
    0xee, 0x44, 0x44, 0x44, 0xee,  // I
    0xee, 0x44, 0x44, 0x44, 0xcc,  // J
    0xaa, 0xcc, 0xaa, 0xaa, 0xaa,  // K
    0x88, 0x88, 0x88, 0x88, 0xee,  // L
    0xaa, 0xee, 0xee, 0xaa, 0xaa,  // M
    0xaa, 0xee, 0xee, 0xee, 0xaa,  // N
    0xee, 0xaa, 0xaa, 0xaa, 0xee,  // O
    0xee, 0xaa, 0xee, 0x88, 0x88,  // P
    0x44, 0xaa, 0xaa, 0xaa, 0x66,  // Q
    0xee, 0xaa, 0xee, 0xcc, 0xaa,  // R
    0xee, 0x88, 0x44, 0x22, 0xee,  // S
    0xee, 0x44, 0x44, 0x44, 0x44,  // T
    0xaa, 0xaa, 0xaa, 0xaa, 0x66,  // U
    0xaa, 0xaa, 0xaa, 0xaa, 0x44,  // V
    0xaa, 0xaa, 0xee, 0xee, 0x44,  // W
    0xaa, 0xaa, 0x44, 0xaa, 0xaa,  // X
    0xaa, 0xaa, 0x44, 0x44, 0x44,  // Y
    0xee, 0x22, 0x44, 0x88, 0xee,  // Z
    0x00, 0x00, 0x00, 0x00, 0x00,  // [
    0x00, 0x00, 0x00, 0x00, 0x00,  // backslash
    0x00, 0x00, 0x00, 0x00, 0x00,  // ]
    0x00, 0x00, 0x00, 0x00, 0x00,  // ^
    0x00, 0x00, 0x00, 0x00, 0x00,  // _
    0x00, 0x00, 0x00, 0x00, 0x00,  // space
    0x44, 0x44, 0x44, 0x00, 0x44,  // !
    0x00, 0x00, 0x00, 0x00, 0x00,  // "
    0x00, 0x00, 0x00, 0x00, 0x00,  // #
    0x00, 0x00, 0x00, 0x00, 0x00,  // $
    0x88, 0x22, 0x44, 0x88, 0x22,  // %
    0x00, 0x00, 0x00, 0x00, 0x00,  // &
    0x66, 0x44, 0x00, 0x00, 0x00,  // '
    0x00, 0x00, 0x00, 0x00, 0x00,  // (
    0x00, 0x00, 0x00, 0x00, 0x00,  // )
    0x00, 0x00, 0x00, 0x00, 0x00,  // *
    0x00, 0x44, 0xee, 0x44, 0x00,  // +
    0x00, 0x00, 0x00, 0x00, 0x66,  // ,
    0x00, 0x00, 0xee, 0x00, 0x00,  // -
    0x00, 0x00, 0x00, 0x00, 0x44,  // .
    0x00, 0x00, 0x00, 0x00, 0x00,  // /
    0xee, 0xaa, 0xaa, 0xaa, 0xee,  // 0
    0xcc, 0x44, 0x44, 0x44, 0xee,  // 1
    0xee, 0x22, 0xee, 0x88, 0xee,  // 2
    0xee, 0x22, 0x66, 0x22, 0xee,  // 3
    0xaa, 0xaa, 0xee, 0x22, 0x22,  // 4
    0xee, 0x88, 0xcc, 0x22, 0xcc,  // 5
    0xee, 0x88, 0xee, 0xaa, 0xee,  // 6
    0xee, 0x22, 0x22, 0x22, 0x22,  // 7
    0xee, 0xaa, 0xee, 0xaa, 0xee,  // 8
    0xee, 0xaa, 0xee, 0x22, 0xee,  // 9
    0x00, 0x44, 0x00, 0x44, 0x00,  // :
    0x00, 0x00, 0x00, 0x00, 0x00,  // ;
    0x00, 0x00, 0x00, 0x00, 0x00,  // <
    0x00, 0x00, 0xee, 0x00, 0x00   // =
};

// A line is 7 rows and the font is the small one, until something changes that.
TextVmState g_text = {0, 0, 0, 0, 0, 0, 7, TextVmBlitGlyph};

// The stock phrases, words that a script can use as a single byte. Each is a
// chunk, so its last character has bit 7 set: \xcf is the O of SCENARIO, and
// \xa0 is a space. Mind the spaces at the ends, which the scripts rely on. A
// phrase may use another one. (texteng.inc 5bee.)
static const uint8_t kNestedScenario[] = " SCENARI\xcf";
static const uint8_t kNestedColonSelect[] = ": SELECT\xa0";
static const uint8_t kNestedMission[] = "MISSIO\xce";
static const uint8_t kNestedFireAndForget[] = "FIRE AND FORGE\xd4";
static const uint8_t kNestedMissile[] = "MISSIL\xc5";
static const uint8_t kNestedTestRange[] = "TEST RANGE\xa0";
static const uint8_t kNestedUnselectable[] =
    "." TEXT_VM_NEWLINE "UNSELECTABLE\xae";
static const uint8_t kNestedThe[] = "THE\xa0";
static const uint8_t kNestedForces[] = "FORCES\xa0";
static const uint8_t kNestedEnemy[] = "ENEMY\xa0";
static const uint8_t kNestedHave[] = "HAVE\xa0";
static const uint8_t kNestedRedArmy[] = "RED ARMY\xa0";
static const uint8_t kNestedBer2002[] = "BER 200\xb2";
static const uint8_t kNestedThursday[] = "THURSDAY\xa0";
static const uint8_t kNestedThJuly2002[] = "TH JULY 200\xb2";
static const uint8_t kNestedHitEscTo[] = "HIT ESC TO\xa0";
static const uint8_t kNestedCompleted[] = TEXT_VM_MISSION " COMPLETED\xa0";
static const uint8_t kNestedYouWere[] = "YOU WERE\xa0";
static const uint8_t kNestedPressFire[] = "PRESS FIRE TO BEGI\xce";
static const uint8_t kNestedDiskToStore[] =
    " DISK TO STORE " TEXT_VM_THE "LO\xc7";
static const uint8_t kNestedGround[] = " GROUN\xc4";
// An empty phrase.
static const uint8_t kNoLiveChunk[] = TEXT_VM_ABORT;

// asm: TextVmDoSetColumn 5be6..5cee
// The phrase for each byte from 0x68 to 0x7e. m_script.h has their names in the
// same order, so change both together. TextVmBindLiveChunks sets the last two,
// whose text changes. (NestedChunkPtrLut, 5cc0.)
static const uint8_t *g_nested_chunks[23] = {
    kNestedScenario, kNestedColonSelect, kNestedMission,
    kNestedFireAndForget, kNestedMissile, kNestedTestRange,
    kNestedUnselectable, kNestedThe, kNestedForces, kNestedEnemy,
    kNestedHave, kNestedRedArmy, kNestedBer2002, kNestedThursday,
    kNestedThJuly2002, kNestedHitEscTo, kNestedCompleted, kNestedYouWere,
    kNestedPressFire, kNestedDiskToStore, kNestedGround, kNoLiveChunk,
    kNoLiveChunk};

void TextVmBindLiveChunks(const uint8_t *comms_status, const uint8_t *chat) {
  g_nested_chunks[21] = comms_status;
  g_nested_chunks[22] = chat;
}

// asm: BlitGlyph 58fb..5959
// The character goes in the left or the right half of one byte on the screen.
void TextVmBlitGlyph(uint8_t character) {
  if (character != ' ') {
    uint16_t segment = g_planar.segment;
    uint16_t offset = (uint16_t)(g_display.RowOffsetTable[g_text.cursor_y] +
                                 g_text.cursor_x) >>
                      3;
    uint8_t nibble_mask = (g_text.cursor_x & 4) != 0 ? 0x0f : 0xf0;
    const uint8_t *font = &kBlitGlyphFont[(character & 0x3f) * 5];

    DisplayHwGlyphRows(segment, offset, font, nibble_mask);
  }
  g_text.cursor_x += 4;
}

// asm: BlitGlyphBig 5852..5883
// The character is a stencil, 8 pixels wide and 10 high. Layer A alone is black
// and makes the outline. Layer B alone is in the low byte's colour of
// g_text.glyph_colors, and both together are in the high byte's.
void TextVmBlitGlyphBig(uint8_t character) {
  uint16_t index;
  uint16_t source_offset;

  if (character != ' ') {
    index = (character - ' ') & 0x3f;
    source_offset = BIG_FONT_OFFSET + index * BIG_GLYPH_BYTES;
    BlitStencil(g_text.font_resource, source_offset, g_text.cursor_y,
                g_text.cursor_x, 1, 10, 0, g_text.glyph_colors,
                g_text.glyph_colors >> 8);
  }
  g_text.cursor_x += 8;
}

// asm: BlitGlyphProportional 599a..5b12
// The character can start at any column, so its 8 pixels may be in two bytes on
// the screen. The two layers of a row are one word, with layer A in the upper
// half. Turning the word by the pen's place in its byte moves both layers at
// once, and `boundary` then says which bits are layer A's.
void TextVmBlitGlyphProportional(uint8_t character) {
  uint16_t index;
  uint16_t row;
  uint16_t shift;
  uint16_t source_offset;
  uint16_t segment;
  uint16_t boundary;
  uint16_t destination;

  if (character == ' ') {
    g_text.cursor_x += 4;
    return;
  }
  index = (character - ' ') & 0x3f;
  source_offset = PROPORTIONAL_FONT_OFFSET + index * PROPORTIONAL_GLYPH_BYTES;

  segment = (uint16_t)g_display.DrawPageStateTable[g_display.active_draw_page]
                .draw_segment_high
            << 8;
  shift = g_text.cursor_x & 7;
  boundary = RorU16(0xff00, shift);
  destination = ((uint16_t)(g_display.RowOffsetTable[g_text.cursor_y] +
                            g_text.cursor_x) >>
                 3);
  DisplayHwBeginMasked();
  for (row = 0; row < 5; ++row) {
    uint16_t glyph = LoadLe16(g_text.font_resource + source_offset + row * 2);
    uint16_t rotated = RorU16(glyph, shift);
    uint16_t clear_bits = rotated & boundary;
    uint16_t set_bits = rotated & ~boundary;
    uint16_t row_destination = destination + row * DISPLAY_ROW_BYTES;

    // Layer A softens the corners. Layer B is the strokes, and goes on top.
    DisplayHwColorWrite(segment, row_destination + 1, clear_bits,
                        g_text.glyph_colors);
    DisplayHwColorWrite(segment, row_destination, clear_bits >> 8,
                        g_text.glyph_colors);
    DisplayHwColorWrite(segment, row_destination + 1, set_bits >> 8,
                        g_text.glyph_colors >> 8);
    DisplayHwColorWrite(segment, row_destination, set_bits,
                        g_text.glyph_colors >> 8);
  }
  // The lines and small text that follow expect the bit mask selected.
  DisplayHwEndMasked();
  DisplayHwSelectBitMask();
  g_text.cursor_x += FontGlyphWidths[index];
}

// asm: RunTextByte 5b79..5ba4
// asm: TextVmDoCallBx 5ba4..5bac
// asm: TextVmDoSetLineHeight 5bac..5bb1
// asm: TextVmDoAbort 5bb8..5bbc
// asm: TextVmDoSetGlyphColors 5bbc..5bc1
// asm: TextVmDoSetColor 5bc1..5bca
// asm: TextVmDoSetCursor 5bca..5be6
// asm: TextVmDoSetColumn 5be6..5cee
// Carries out one byte of a script, `encoded`. The values it takes, if any, are
// at `next`. Returns the address after those, or 0 if the byte ends the chunk
// (TEXT_VM_ABORT). Nothing checks for 0, 1 and 0x7f, which are not part of a
// script: 0 and 1 do nothing here, and 0x7f runs whatever is after the table of
// phrases.
static const uint8_t *RunTextByte(uint8_t encoded, const uint8_t *next) {
  uint8_t opcode = encoded & 0x7f;

  if (opcode >= 0x68) {
    // A stock phrase. If it has an abort, that ends only the phrase.
    (void)TextVmRunChunk(g_nested_chunks[opcode - 0x68]);
  } else if (opcode >= 0x20) {
    g_text.glyph(opcode);
  } else if (opcode > 9) {  // a move of 1..22 pixels to the right
    g_text.cursor_x += (opcode - 9);
  } else if (opcode == 2) {  // TEXT_VM_CALL_BX
    // The next use runs the chunk after this one.
    g_text.call_bx = TextVmRunChunk(g_text.call_bx);
  } else if (opcode == 3) {  // TEXT_VM_LINE_HEIGHT
    g_text.line_advance = *next++;
  } else if (opcode == 4) {  // TEXT_VM_NEWLINE
    TextVmDoNewline();
  } else if (opcode == 5) {  // TEXT_VM_ABORT
    return 0;
  } else if (opcode == 6) {  // TEXT_VM_COLORS
    g_text.glyph_colors = LoadLe16(next);
    next += 2;
  } else if (opcode == 7) {  // TEXT_VM_COLOR
    DisplayHwSetFillColor(*next++);
  } else if (opcode == 8) {  // TEXT_VM_AT
    g_text.cursor_y = next[0];
    g_text.cursor_x = (uint16_t)next[1] * 2;
    g_text.margin_x = g_text.cursor_x;
    next += 2;
  } else if (opcode == 9) {  // TEXT_VM_COLUMN
    g_text.cursor_x = (uint16_t)*next++ * 2;
  }
  return next;
}

// asm: TextVmDoNewline 5bb1..5bb8
void TextVmDoNewline(void) {
  g_text.cursor_y += (int8_t)g_text.line_advance;
  g_text.cursor_x = g_text.margin_x;
}

// asm: RunTextByte 5b79..5ba4
void TextVmRunByte(uint16_t character) {
  (void)RunTextByte(character, 0);
}

// asm: RunInlineTextChunk 5b62..5b68
// asm: RunTextChunk 5b6e..5b79
// asm: TextVmDoAbort 5bb8..5bbc
const uint8_t *TextVmRunChunk(const uint8_t *chunk) {
  for (;;) {
    uint16_t encoded = *chunk++;
    const uint8_t *next = RunTextByte(encoded, chunk);

    if (next == 0) {
      return chunk;
    }
    chunk = next;
    if ((encoded & 0x80) != 0) {
      return chunk;
    }
  }
}

// asm: RunStyledTextChunk 5b68..5b6e -> RunTextChunk
const uint8_t *TextVmRunStyledChunk(uint16_t colors, const uint8_t *chunk) {
  g_text.glyph_colors = colors;
  g_text.glyph = TextVmBlitGlyphProportional;
  return TextVmRunChunk(chunk);
}

// asm: RunScriptInCurrentFont 5b59..5b62
// asm: TextVmDoSetCursor 5bca..5be6
// The two bytes at the start are the values of TEXT_VM_AT, command 8.
const uint8_t *TextVmRunScriptInCurrentFont(const uint8_t *script) {
  return TextVmRunChunk(RunTextByte(8, script));
}

// asm: RunScriptInSmallFont 5b4c..5b51 -> RunScriptInCurrentFont
const uint8_t *TextVmRunScriptInSmallFont(const uint8_t *script) {
  g_text.glyph = TextVmBlitGlyph;
  return TextVmRunScriptInCurrentFont(script);
}

// asm: RunScriptInBigFont 5b51..5b56 -> RunScriptInCurrentFont
const uint8_t *TextVmRunScriptInBigFont(const uint8_t *script) {
  g_text.glyph = TextVmBlitGlyphBig;
  return TextVmRunScriptInCurrentFont(script);
}

// asm: RunScriptInProportionalFont 5b56..5b59 -> RunScriptInCurrentFont
const uint8_t *TextVmRunScriptInProportionalFont(const uint8_t *script) {
  g_text.glyph = TextVmBlitGlyphProportional;
  return TextVmRunScriptInCurrentFont(script);
}

// asm: RunNthTextChunk 5cfe..5d04 -> RunTextChunk
const uint8_t *TextVmRunNthChunk(const uint8_t *pool, uint16_t count) {
  return TextVmRunChunk(TextVmSkipChunks(pool, count));
}

// asm: EraseCharAndStepBack 5b12..5b4c
// A space is 4 wide, and a move of the pen is as wide as its byte says. Neither
// has to be drawn again.
void TextVmEraseCharAndStepBack(uint8_t character) {
  uint16_t colors;
  uint16_t x;
  uint16_t width;

  character &= 0x7f;
  width = FontGlyphWidths[(character & 0x3f) ^ 0x20];
  if (character <= ' ') {
    width = character == ' ' ? 4 : (uint8_t)(character - 9);
    g_text.cursor_x -= width;
    return;
  }
  x = g_text.cursor_x - width;
  g_text.cursor_x = x;
  colors = g_text.glyph_colors;
  g_text.glyph_colors = 0;
  g_text.glyph = TextVmBlitGlyphProportional;
  TextVmRunByte(character);
  g_text.glyph_colors = colors;
  g_text.cursor_x = x;
}

// asm: DrawFiveDigits 58b6..58e6
void TextVmDrawTwoDigits(uint16_t value) {
  g_text.glyph((uint8_t)('0' + value / 10));
  g_text.glyph((uint8_t)('0' + value % 10));
}

// asm: DrawFiveDigits 58b6..58e6
void TextVmDrawFourDigits(uint16_t value) {
  TextVmDrawTwoDigits((value / 100));
  TextVmDrawTwoDigits((value % 100));
}

// asm: DrawFiveDigits 58b6..58e6
void TextVmDrawFiveDigits(uint16_t value) {
  g_text.glyph = TextVmBlitGlyph;
  g_text.glyph((uint8_t)('0' + value / 10000));
  TextVmDrawFourDigits((value % 10000));
}

// asm: DrawSixDigits 58a7..58b6
void TextVmDrawSixDigits(uint32_t value) {
  // Above 999999 the digits come out wrong, in the same way as in the original,
  // which keeps 24 bits of the value and one byte of the quotient.
  value &= 0x00ffffffUL;
  TextVmDrawTwoDigits((uint8_t)(value / 10000));
  TextVmDrawFourDigits(value % 10000);
}

// asm: DrawByteNoLeadingZeros 5883..5888 -> DrawNumberNoLeadingZeros
void TextVmDrawByteNoLeadingZeros(uint16_t value) {
  TextVmDrawNumberNoLeadingZeros(value);
}

// The font to go back to after the zeros in front of a number.
// (Smc_SavedGlyphHandler, 589c.)
static TextGlyphProc g_saved_glyph_handler;

// asm: DrawNumberNoLeadingZeros 5896..58a0
// Stands in for the font at the start of a number, to leave out the zeros in
// front. The first other digit puts the font back and is drawn in it. This
// happens in the middle of a number, so whatever draws numbers has to use
// g_text.glyph anew for each digit.
static void DigitHandlerSkipZero(uint8_t character) {
  if (character == '0') {
    return;
  }
  g_text.glyph = g_saved_glyph_handler;
  g_text.glyph(character);
}

// asm: DrawNumberNoLeadingZeros 5888..58a7 -> DrawSixDigits
void TextVmDrawNumberNoLeadingZeros(uint32_t value) {
  value &= 0x00ffffffUL;
  if (value == 0) {
    g_text.glyph('0');
    return;
  }
  g_saved_glyph_handler = g_text.glyph;
  g_text.glyph = DigitHandlerSkipZero;
  TextVmDrawSixDigits(value);
}

// asm: DrawHexByte 58e6..58fb -> BlitGlyph
void TextVmDrawHexByte(uint8_t value) {
  static const char kHexDigits[] = "0123456789ABCDEF";

  TextVmBlitGlyph(kHexDigits[value >> 4]);
  TextVmBlitGlyph(kHexDigits[value & 0x0f]);
}

void LoadMenuFontResource(uint8_t *destination, uint16_t *decoded_length) {
  uint16_t base_length;
  uint16_t combined_end;

  // The second goes right after the first. The offsets of the fonts above count
  // from the start of the first.
  ReadResourceFromRetalFile(TEXT_FONT_RESOURCE_SELECTOR, destination, 0,
                            &base_length);
  ReadResourceFromRetalFile(TEXT_FONT_EXTENSION_RESOURCE_SELECTOR, destination,
                            base_length, &combined_end);
  *decoded_length = combined_end;
}

void FormatUnsignedDecimal(uint16_t value, char text[6]) {
  char reverse[5];
  uint8_t length = 0;
  uint16_t index;

  do {
    uint16_t quotient = value / 10;

    reverse[length++] = '0' + (value - quotient * 10);
    value = quotient;
  } while (value != 0);
  for (index = 0; index < length; ++index) {
    text[index] = reverse[length - index - 1];
  }
  text[length] = '\0';
}
