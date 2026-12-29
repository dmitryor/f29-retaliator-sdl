// m_segments.h: The regions. The original's ordinary variables share one
// segment of 64 KiB, which is far too small for the game's pictures and models.
// They are in eight more areas of memory, the regions:
//
//   Seg2      models; before a flight, pictures of the title and the menus
//   Seg3      the objects of a flight and working space of the renderer;
//             before a flight, full-screen pictures
//   Seg4      art of the instrument panels and the cockpit displays; the
//             page frame of the menus
//   Seg5      fonts and lettering
//   Seg6      cockpit and weapon sprites
//   Seg7      maps of the theatre
//   Seg8      the sound driver
//   CSCRATCH  the packed bytes of a file while it is loaded, and the pilot
//             log while it is read
//
// The game's data names a place in a region by its 16-bit offset: the resources
// and the lists of models hold such offsets, and the code calculates with them.
// So each region is one array here, and SegNAt(offset) gives the address.
#ifndef RETAL_M_SEGMENTS_H
#define RETAL_M_SEGMENTS_H

#include <stdint.h>

enum {
  // How much of each region the original has, in bytes.
  kSeg2Bytes = 0x10000UL,
  kSeg3Bytes = 0x10000UL,
  kSeg4Bytes = 0xf780,
  kSeg5Bytes = 0x2ee0,
  kSeg6Bytes = 0x9240,
  kSeg7Bytes = 0x8c80,
  kSeg8Bytes = 0x1ea0,
  kScratchBytes = 0x10000UL,

  // Where the list of what stands where in the theatre is loaded in Seg3. It
  // is needed only until the flight has started.
  kTheatreInstanceStreamBufferOffset = 0xea20
};

// Every region has the full 64 KiB, so any 16-bit offset is inside it. The
// original reads past the end of some of its data.
extern uint8_t g_seg2[0x10000];
extern uint8_t g_seg3[0x10000];
extern uint8_t g_seg4[0x10000];
extern uint8_t g_seg5[0x10000];
extern uint8_t g_seg6[0x10000];
extern uint8_t g_seg7[0x10000];
extern uint8_t g_seg8[0x10000];
extern uint8_t g_scratch[0x10000];

static inline uint8_t *Seg2At(uint16_t offset) {
  return g_seg2 + offset;
}
static inline uint8_t *Seg3At(uint16_t offset) {
  return g_seg3 + offset;
}
static inline uint8_t *Seg4At(uint16_t offset) {
  return g_seg4 + offset;
}
static inline uint8_t *Seg5At(uint16_t offset) {
  return g_seg5 + offset;
}
static inline uint8_t *Seg6At(uint16_t offset) {
  return g_seg6 + offset;
}
static inline uint8_t *Seg7At(uint16_t offset) {
  return g_seg7 + offset;
}
static inline uint8_t *Seg8At(uint16_t offset) {
  return g_seg8 + offset;
}
static inline uint8_t *ScratchAt(uint16_t offset) {
  return g_scratch + offset;
}

// The offset of something in Seg3, where the Entities are.
static inline uint16_t Seg3Offset(const void *address) {
  return (uint16_t)((const uint8_t *)address - g_seg3);
}

#endif  // RETAL_M_SEGMENTS_H
