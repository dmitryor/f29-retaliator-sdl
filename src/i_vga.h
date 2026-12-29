// i_vga.h: The display card of the emulated PC, a VGA or an EGA: its video
// memory, its palette, and the pictures it sends to the monitor.
//
// The video memory here is simpler than on a real card, which keeps the four
// bits of a pixel in four separate planes. Each pixel is one byte with its
// colour, 0..15, and i_video.c works out what the drawing routines would have
// left on a real card.
//
// Pixels still have the addresses that the game uses. One address stands for
// a group of eight pixels, the leftmost first, so the 40 bytes of a row are
// 320 pixels. The pixels follow each other here in the same order, which
// makes a page of the game an ordinary picture, 320 pixels wide.
#ifndef RETAL_I_VGA_H
#define RETAL_I_VGA_H

#include <stdint.h>

enum {
  kVgaWidth = 320,
  kVgaHeight = 200,
  kVgaRowBytes = 40,
  kVgaSegment = 0xa000,      // where a PC has its video memory
  kVgaAttributeCount = 0x15  // the registers of VgaSetAttribute
};

// The two cards differ in their colours and in their speed. An EGA has 16
// fixed colours at 200 rows, and shows 60 pictures a second. A VGA looks each
// colour up in a table that the game can fill, the DAC, and shows 70.
enum VgaCard {
  kVgaCardVga = 0,
  kVgaCardEga = 1
};

// Puts the card in the state in which the BIOS leaves it after setting mode
// 0x0d (320x200, 16 colours): a black screen that starts at address 0, and
// colours that the game replaces before it shows a picture.
void VgaReset(enum VgaCard card);

// Returns the eight pixels at `address`, the leftmost first. Those of the
// next addresses follow, but only up to address 0xffff. A real card goes on
// at address 0 there, so whoever draws past the end has to call this again.
uint8_t *VgaPixels(uint16_t address);

// Sets the address of the pixels in the top left corner of the picture. This
// is how the game flips from one page to another.
void VgaSetDisplayStart(uint16_t address);

// Sets one of the registers that turn the colours 0..15 into those on the
// monitor (the attribute controller). Of these only the following change the
// picture here:
//   0x00..0x0f  what each of the 16 colours looks like: a colour number of
//               the card, 0..63
//   0x12        which of the four bits of a pixel count, one bit each
//   0x14        which quarter of the DAC a VGA uses, in bits 2 and 3
// An index above 0x14 is ignored.
void VgaSetAttribute(uint8_t index, uint8_t value);

// Sets one colour of a VGA's DAC. The parts of red, green and blue are 0..63.
void VgaSetDacColor(uint8_t index, uint8_t red, uint8_t green, uint8_t blue);

// Tells the card what time it is on the machine (MachineNowNs).
void VgaSetTime(uint64_t nanoseconds);

// Returns 1 during the vertical retrace, the pause between two pictures at
// the end of each frame. The game waits for it before it changes something
// that would otherwise be seen changing (DisplayHwWaitForVBlank).
uint8_t VgaInVerticalRetrace(void);

// How long the card takes for one frame.
uint64_t VgaFramePeriodNs(void);

// Draws what the monitor shows now into `pixels`: 320x200 pixels, each
// 0x00RRGGBB.
void VgaScanOut(uint32_t *pixels);

#endif  // RETAL_I_VGA_H
