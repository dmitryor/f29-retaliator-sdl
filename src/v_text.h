// v_text.h: Draws text and numbers, in one of three fonts, and runs text
// scripts (m_script.h).
//
// Text goes where the pen is, on the draw page, and moves the pen along. The
// pen, the font and the colours are in g_text and stay as they are until
// something changes them. Only the pixels of the characters are drawn. To
// replace a text, clear its place first, because a space draws nothing.
//
//   small         For the HUD and the instruments: 3 x 5 pixels, one character
//                 every 4 pixels, drawn in the fill colour (i_video.h). It
//                 goes on the canvas, so call PlanarBegin after a flip. The
//                 column is rounded down to a multiple of 4.
//   big           8 x 10 pixels in two colours with a black outline. The column
//                 is rounded down to a multiple of 8.
//   proportional  For pages of text: 5 pixels high and up to 8 wide, in two
//                 colours, at any column.
//
// The fonts have capitals, digits and punctuation, 0x21..0x5f. The small one
// has only ! % ' + , - . : = for punctuation. In it '@' is a solid block, and
// '>' and '?' come out as garbage (kBlitGlyphFont).
#ifndef RETAL_V_TEXT_H
#define RETAL_V_TEXT_H

#include <stdint.h>

// The big and the proportional font come from two resources, loaded one after
// the other into a buffer of this many bytes.
#define TEXT_FONT_RESOURCE_SELECTOR 11
#define TEXT_FONT_EXTENSION_RESOURCE_SELECTOR 12
#define TEXT_FONT_SEGMENT_CAPACITY 0x2ee0

// Draws `character` at the pen and moves the pen past it. There is one of these
// for each font. A caller can also put its own in g_text.glyph, to get the
// characters of a script (0x20..0x67) instead of drawing them.
typedef void (*TextGlyphProc)(uint8_t character);

typedef struct TextVmState {
  const uint8_t *font_resource;   // the two resource fonts, once loaded
  uint16_t font_resource_length;  // their size in bytes
  uint16_t cursor_x;  // the pen: the left column of the next character
  uint16_t cursor_y;  // and its top row
  // The column where a new line starts. A script sets it whenever it places the
  // pen with TEXT_VM_AT. Code that moves the pen itself has to set it too, if
  // the text has more than one line. (Smc_TextMarginColumn, texteng.inc 5bb5.)
  uint16_t margin_x;
  // The two colours of the big and proportional fonts. The proportional font
  // draws its strokes in the high byte's colour and softens their corners
  // with the low byte's. (Smc_GlyphColors, 6803.)
  uint16_t glyph_colors;
  // Rows from one line to the next, 7 unless a script changes it. A byte with a
  // sign, so a script can also go up. (Smc_TextLineAdvance, 5bb3.)
  uint8_t line_advance;
  TextGlyphProc glyph;  // the font in use
  // What the script command TEXT_VM_CALL_BX runs next. Each use moves it on to
  // the chunk after. (BX in the original.)
  const uint8_t *call_bx;
} TextVmState;

extern TextVmState g_text;

// The three fonts. Each draws one character at the pen and moves the pen past
// it. A space only moves the pen. In the proportional font '`' is the
// cursor that shows where typed text goes.
void TextVmBlitGlyphBig(uint8_t character);
void TextVmBlitGlyphProportional(uint8_t character);
void TextVmBlitGlyph(uint8_t character);  // the small font

// Runs one byte of a script. It may be a character, a move of the pen, a new
// line or a stock phrase, but not a command with values after it.
void TextVmRunByte(uint16_t character);

// Moves the pen to the start of the next line.
void TextVmDoNewline(void);

// Runs one chunk of a script, in the current font and from where the pen is.
// Returns the address after it, where the next chunk of a pool starts.
const uint8_t *TextVmRunChunk(const uint8_t *chunk);

// Runs one chunk in the proportional font, in the colours `colors`, which are
// as in g_text.glyph_colors.
const uint8_t *TextVmRunStyledChunk(uint16_t colors, const uint8_t *chunk);

// Runs a script: a row and half a column, one byte each, where the text starts,
// and then one chunk. Returns the address after it. The name says the font.
const uint8_t *TextVmRunScriptInCurrentFont(const uint8_t *script);
const uint8_t *TextVmRunScriptInSmallFont(const uint8_t *script);
const uint8_t *TextVmRunScriptInBigFont(const uint8_t *script);
const uint8_t *TextVmRunScriptInProportionalFont(const uint8_t *script);

// Runs chunk `count` of a pool, 0 being the first. Returns the address after
// it.
const uint8_t *TextVmRunNthChunk(const uint8_t *pool, uint16_t count);

// Sets the text of the two stock phrases that change, TEXT_VM_COMMS_STATUS and
// TEXT_VM_H2H_CHAT. The text is not copied, so it has to stay in memory. Until
// this is called the two are empty.
void TextVmBindLiveChunks(const uint8_t *comms_status, const uint8_t *chat);

// Takes back the last character of typed text, `character`, by drawing it again
// in black and leaving the pen there. So it only works on a black background,
// and in the proportional font, which it makes the current one, except after
// a character that draws nothing.
void TextVmEraseCharAndStepBack(uint8_t character);

// Decimal numbers, in the current font unless the comment says otherwise.

// Two digits, for 0..99. From 100 on, the first digit becomes one of the
// characters after '9': 100 comes out as ":0".
void TextVmDrawTwoDigits(uint16_t value);

// Four digits, for 0..9999.
void TextVmDrawFourDigits(uint16_t value);

// Five digits, in the small font, which becomes the current one.
void TextVmDrawFiveDigits(uint16_t value);

// Six digits, for 0..999999.
void TextVmDrawSixDigits(uint32_t value);

// Up to six digits, for 0..999999, without zeros in front.
void TextVmDrawNumberNoLeadingZeros(uint32_t value);
void TextVmDrawByteNoLeadingZeros(uint16_t value);

// Two hexadecimal digits, always in the small font. The current font stays.
void TextVmDrawHexByte(uint8_t value);

// Loads the big and the proportional font into `destination`, which has room
// for TEXT_FONT_SEGMENT_CAPACITY bytes, and stores their length. The caller
// puts both in g_text.
void LoadMenuFontResource(uint8_t *destination, uint16_t *decoded_length);

// Writes `value` into `text` in decimal, without zeros in front and with a NUL
// at the end. Only for the lines that the profile switches print.
void FormatUnsignedDecimal(uint16_t value, char text[6]);

#endif  // RETAL_V_TEXT_H
