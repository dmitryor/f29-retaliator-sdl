// v_video.h: The display: the three pages, the palette, and what draws in two
// dimensions: pictures, sprites, stencils, pixels, lines, and plot programs,
// which are small drawings written as data.
//
// The screen is 320 x 200 pixels in 16 colours. The game draws on a page that
// is not on the screen, the draw page. When a frame is finished, a flip shows
// that page and makes the next of the three the draw page. A page keeps its
// old picture, which was drawn three flips ago, so code that draws only what
// has changed must remember what is on each page (DrawPageState).
//
// Pictures are drawn in groups. A group is eight pixels of one row, and is one
// byte in each of the four bit planes that hold the colours (i_video.h). So a
// picture's width counts groups, and it can only start at a column that is a
// multiple of 8. Only explosions (BlitSpriteCentered) and the moving map can
// start at any column.
#ifndef RETAL_V_VIDEO_H
#define RETAL_V_VIDEO_H

#include <stdint.h>

#include "v_palette.h"

extern struct DisplayState g_display;

#define DISPLAY_HEIGHT 200
#define DISPLAY_WIDTH 320
#define DISPLAY_ROW_BYTES 40  // one byte for each group of a row
#define DISPLAY_PAGE_COUNT 3
#define DISPLAY_PLANE_COUNT 4  // bit planes, one for each bit of a colour

enum DisplayStatus {
  kDisplayOk = 0,
  kDisplayUnsupportedVideo
};

// One page: where it is, and what the instrument panel looks like on it. A
// lamp or a gauge is drawn on a page only when it differs from what the page
// already shows. When the panel's picture is drawn afresh, these records are
// reset too (SetupPanelArt), so that everything on it is drawn again.
// (data_cseg.inc fc29.)
#pragma pack(push, 1)
typedef struct DrawPageState {
  uint8_t page_mask;               // its bit in a page mask: 1, 2 or 4
  uint8_t draw_segment_high;       // its segment's high byte: 0xa0, 0xa2, 0xa4
  uint8_t crtc_start_high;         // high byte of the address to show it from
  uint8_t panel_lamp_state;        // the warning lamps lit on it, a bit each
  uint8_t message_offset;          // twice the number of the message it shows
  uint8_t throttle_bar_level;      // segments of its thrust gauge, 0..10
  uint8_t fuel_bar_level;          // segments of its fuel gauge, 0..10
  uint16_t control_readout_state;  // its four control lamps, two bits each
  uint16_t system_readout_state;   // its six system lamps, two bits each, then
                                   // ARM in bit 12 and RUN in bit 14
} DrawPageState;
#pragma pack(pop)

typedef struct DisplayState {
  // Where each row starts, counted in pixels from the top left corner: 320
  // for each row above it. (RowOffsetTable[y] + x) >> 3 is the byte of the
  // page that holds pixel (x, y). Always use the table. While a view is
  // drawn in an MFD, the first rows stand for rows of that MFD
  // (FlightFrameDrawMissileMfd, DrawMfdArtificialHorizon).
  uint16_t RowOffsetTable[DISPLAY_HEIGHT];
  DrawPageState DrawPageStateTable[DISPLAY_PAGE_COUNT];
  uint8_t active_draw_page;  // the page drawn on, 0..2
  uint8_t displayed_page;    // the page on the screen, 0..2
  // The page that SwapDrawPageWithSavedPage makes the draw page. After a
  // flip it is the page on the screen. (Smc_SavedDrawPageHigh, 630e.)
  uint8_t saved_draw_page;
  uint8_t video_mode;       // enum VideoMode
  uint8_t palette_pending;  // 1 while selected_palette waits for the next flip
  // The low byte of the game tick at which this frame began. Only the flight
  // keeps it up to date. (Smc_LastFrameTick, 6327.)
  uint8_t LastFrameTick;
  const PalettePreset *selected_palette;
  // Which label the last rung of the HUD's pitch ladder got. The next rung
  // gets the one after it. It belongs to the frame, not to a page.
  // (Smc_LadderbarLabelIndex.)
  uint8_t ladderbar_label_index;
  // Page mask: the pages that already show the empty RWR scope. Outside the
  // war zone it has no contacts, so it is drawn just once on each page. Inside
  // it is drawn every frame, and this is 0. (Smc_RwrEmptyPageMask, a9e1.)
  uint8_t rwr_empty_page_mask;
  // Page mask: the pages that already show the instrument panel of this view.
  // Drawing the panel again would cover the MFDs and gauges on it, so it is
  // drawn only once on each page after a change of view.
  // (Smc_PanelArtPageMask, a729.)
  uint8_t panel_art_page_mask;
  // The g-strain that live_palette is tinted for. The mode set-up and the end
  // of a head to head flight store 0x0101 here, to have
  // DisplayUpdatePaletteEffect tint it afresh. (Smc_PaletteGStrainCache,
  // 5764.)
  uint16_t load_strain_cache;
  PalettePreset live_palette;  // the palette of the flight, tinted
} DisplayState;

// Sets the video mode and gets the pages ready. Call it before anything else
// here. `video_mode` is the adapter that was found (enum VideoMode). One below
// an EGA is refused with kDisplayUnsupportedVideo.
enum DisplayStatus SetupVideoAndBuildScanlineTable(uint8_t video_mode);

// Makes the whole draw page black, colour 0. Black is then the fill colour.
void ClearDrawPage(void);

// The routines that draw a picture or a sprite on the draw page. The picture
// is `rows` rows of `width_groups` groups at `source + source_offset`, and
// its top left corner goes to (screen_x, screen_y). screen_x is a multiple of
// 8; its low three bits are dropped. Nothing is clipped, so all of the
// picture has to lie on the screen.
//
// Which routine to use depends on how the picture is stored, and that depends
// on how its resource was decoded (enum ResourceDecoder in resource.h). The
// wrong one shows it with scrambled colours. All have the same signature, so
// that a caller can choose one through a pointer.
typedef void BlitProc(const uint8_t *source, uint16_t source_offset,
                      uint16_t screen_y, uint16_t screen_x,
                      uint16_t width_groups, uint16_t rows);

// A picture with nothing transparent, in blit order: four bytes a group, for
// planes 0, 1, 2, 3 in the first group of a pair and 3, 2, 1, 0 in the
// second. Such pictures are an even number of groups wide.
// (kResourceDecodePlanesForBlit.)
BlitProc Blit;

// A picture with nothing transparent, in plain order: four bytes a group,
// always for planes 0, 1, 2, 3. (kResourceDecodePlanes.)
BlitProc BlitPerPlane;

// A sprite, five bytes a group: a mask with a bit set for each pixel to draw,
// then the four planes. The other pixels keep what is on the screen.
//
// The offset is that of the sprite as it is stored in the file, where it has
// no mask and a group is four bytes. The routines take 5/4 of it.
//
// The width decides the order the planes must be in. An odd number of groups
// takes plain order (kResourceDecodeSpriteMask). An even number is passed on
// to BlitSpriteEvenWidth, which takes blit order
// (kResourceDecodeSpriteMaskReordered).
BlitProc BlitInlineSpritePlanar;
BlitProc BlitSpriteEvenWidth;

// Draws a picture that fills the screen, in blit order.
void BlitFullScreen(const uint8_t *source);

// Draws a stencil, a picture in up to three colours that the caller chooses,
// such as a big letter or a gun sight. Its arguments are those of the routines
// above. A group is two bytes, layer A and layer B, with a bit for each pixel:
//
//   in neither layer   keeps what is on the screen
//   in A only          color0
//   in B only          color1
//   in both            color2
void BlitStencil(const uint8_t *source, uint16_t source_offset,
                 uint16_t screen_y, uint16_t screen_x, uint16_t width_groups,
                 uint16_t rows, uint8_t color0, uint8_t color1, uint8_t color2);

// Selects entry `index` of a palette table. The screen changes to it at the
// next flip. The table must stay in memory until then.
void SelectPalette(const PalettePreset *palette_table, uint16_t index);

// Darkens the screen as the pilot blacks out, or turns it red in a redout. It
// makes a tinted copy of `untinted` and selects that, so it shows at the next
// flip. Does nothing if the strain is the same as in the last call.
//
// The high byte of `load_strain` is how strong the strain is, 0..100, and
// takes away twice that from green and blue. The low byte is which way it
// goes, from -100 for a blackout to 100 for a redout, and twice that is added
// to red. (FlightModelIntegrateGStrain works it out.)
void DisplayUpdatePaletteEffect(const PalettePreset *untinted,
                                uint16_t load_strain);

// Waits for the start of the next vertical retrace, the moment at which a
// change to the screen does not show halfway down.
void WaitForVBlank(void);

// Shows the page just drawn, together with the selected palette if that is
// new, and makes the next page the draw page.
//
// It waits for the retrace if there is a new palette, or if the frame took
// less than two ticks (20 ms), so that a fast frame does not start drawing on
// a page that is still on the screen.
//
// The canvas below stays on the old page. Call PlanarBegin before the next
// pixel, line, small text or plot program.
void FlipPageAndUpdatePalette(void);

// SelectPalette followed by FlipPageAndUpdatePalette.
void SelectPaletteAndFlipPage(const PalettePreset *palette_table,
                              uint16_t index);

// Makes drawing go to the page on the screen, for something that should show
// at once, such as typed text. A second call, or a flip, makes it go to the
// next page again.
void SwapDrawPageWithSavedPage(void);

// Makes all three pages black, and shows each in turn.
void ClearAllVideoPages(void);

typedef struct PlanarPoint {
  int16_t x;
  int16_t y;
} PlanarPoint;

// The canvas: the page that pixels, lines, polygons, circles, plot programs
// and small text are drawn on, and the edges at which shapes are cut off.
//
// DrawPixel and PlanarFillRow draw in row bottom_y, but lines, polygons,
// circles and centred sprites stop in the row above it. For the flight's view
// it is therefore the first row below the view.
typedef struct PlanarCanvas {
  int16_t right_x;   // the last column
  int16_t bottom_y;  // the last row, or the one below it: see above
  uint16_t segment;  // the page
} PlanarCanvas;

extern PlanarCanvas g_planar;

// Puts the canvas on the draw page, with the given last column and bottom
// row. It has to be done again after each flip.
void PlanarBegin(int16_t right_x, int16_t bottom_y);

// Draws one pixel, unless it is outside the canvas. `color` becomes the fill
// colour (i_video.h).
void DrawPixel(int16_t x, int16_t y, uint16_t color);

// Cuts the line from `*a` to `*b` off at the edges of the rectangle with
// columns 0..right_x and rows 0..bottom_y. Moves the ends in place, and may
// exchange them. Returns 0 if no part of the line is inside, and then the
// ends are as they were.
uint8_t PlanarClipLineWithin(int16_t right_x, int16_t bottom_y, PlanarPoint *a,
                             PlanarPoint *b);

// Draws the line from `a` to `b` in the fill colour. It is not clipped, so
// both ends have to be inside the canvas. A level line has all its pixels. Any
// other stops in the row above its lower end. A level line in the canvas's
// bottom row is not drawn at all.
void PlanarDrawClippedLine(PlanarPoint a, PlanarPoint b);

// Runs a plot program: a small drawing made of lines, such as the frame of
// the HUD, stored as a list of commands. To add a drawing, write its commands
// in an array of bytes that ends with 0x7f, and pass it here. The programs of
// the game are in cockpit.c.
//
// The lines start from a cursor, which is at (0, 0) when the program starts.
// These are the commands. dx and dy are distances from the cursor and may be
// negative.
//
//   0x08  Move dx, dy     moves the cursor
//   0x28  Goto x, y       puts the cursor at column x, row y
//   0x48  Rect dx, dy     a rectangle from the cursor to the corner opposite;
//                         the cursor ends one row below where it was
//   0x58  Corner dx, dy   the first two sides of that rectangle, across and
//                         then down or up; the cursor ends at the corner
//                         opposite
//   0x60  SetColor c      the fill colour for what follows, 0..15
//   0x7f  End
//   0x88  HLine dx        a level line; the cursor moves to its end
//   0xa8  VLine dy        an upright line; the cursor moves to its end
//   0xc8  Spoke dx, dy    a line; the cursor stays, so that several can fan
//                         out from one point
//   0xe8  LineTo dx, dy   a line; the cursor moves to its end
//
// A command is two bytes (End is one), the number above and the low byte of
// its first value. The high byte of that value is not dropped but added to the
// command: a distance below 0 makes the command one less, and a value from 256
// on makes it one more. A second value follows as a word, low byte first.
//
//   0x28, 0x60, 0x07, 0x00   Goto 96, 7
//   0x29, 0x29, 0x1d, 0x00   Goto 297, 29    297 is 0x129
//   0x88, 0x7f               HLine 127       128 pixels
//   0xa8, 0x58               VLine 88        88 pixels
//   0xa7, 0xf8               VLine -8        -8 is 0xfff8
//   0x60, 0x0c               SetColor 12
//
// The macros below write a command. Give them the plain values.
//
// The lines are those of PlanarDrawClippedLine: they are not clipped, and one
// that is not level stops in the row above its lower end, so VLine 1 is a
// single dot. Call PlanarBegin first, and begin the program with a SetColor or
// call DisplayHwSetFillColor, which gets the adapter ready for lines as well.
void PlanarExecPlotVmProgram(const uint8_t *program);

#define PLOT_MOVE(dx, dy) PLOT_TWO_VALUES(0x08, dx, dy)
#define PLOT_GOTO(x, y) PLOT_TWO_VALUES(0x28, x, y)
#define PLOT_RECT(dx, dy) PLOT_TWO_VALUES(0x48, dx, dy)
#define PLOT_CORNER(dx, dy) PLOT_TWO_VALUES(0x58, dx, dy)
#define PLOT_COLOR(color) 0x60, (color)
#define PLOT_END 0x7f
#define PLOT_HLINE(dx) PLOT_ONE_VALUE(0x88, dx)
#define PLOT_VLINE(dy) PLOT_ONE_VALUE(0xa8, dy)
#define PLOT_SPOKE(dx, dy) PLOT_TWO_VALUES(0xc8, dx, dy)
#define PLOT_LINE_TO(dx, dy) PLOT_TWO_VALUES(0xe8, dx, dy)

// How the others put their values into bytes.
#define PLOT_ONE_VALUE(command, value) \
  (uint8_t)((command) + ((value) >> 8)), (uint8_t)(value)
#define PLOT_TWO_VALUES(command, first, second) \
  PLOT_ONE_VALUE(command, first), (uint8_t)(second), (uint8_t)((second) >> 8)

#endif  // RETAL_V_VIDEO_H
