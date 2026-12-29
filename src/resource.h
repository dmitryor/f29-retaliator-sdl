// resource.h: Loads the game's pictures, maps, models and sound driver. They
// are packed in two files, RETAL.00 and RETAL.01, and one packed item is
// called a resource.
//
// A resource has a number, its selector: the resource's place in its file,
// from 0, plus 0x200 for RETAL.01. resource.c lists them all. Call
// ReadResourceFromRetalFile to load one. It reads the packed bytes, unpacks
// them to where the caller wants them, and brings them into the form that
// the drawing code needs. The packed bytes are kept in memory while there is
// room, so that the file is not read again. (doc/game/resources.md.)
#ifndef RETAL_RESOURCE_H
#define RETAL_RESOURCE_H

#include <stdint.h>

#include "retal.h"

// The selectors of RETAL.01. (equates.inc Res_*.)
enum {
  kTopoMapResourceBase = 0x0200,          // + the theatre
  kTheatreBackdropResourceBase = 0x0204,  // + the theatre
  kEuropeWarEndingResourceBase = 0x0210,  // + the ending, 0..2
  kBaseGeometryResource = 0x0208,         // the player's aircraft, missiles
  kGroundGeometryResource = 0x0209,       // what stands on the ground
  kVariantGeometryResource = 0x020a,      // the missions' own objects
  kWreckGeometryResource = 0x020b,
  kInstanceStreamResourceBase = 0x020c  // + the theatre; what stands where
};

// Where each resource is, one list for each file. An entry has four bytes:
// the place in the file, low byte first, in three, and the decoder in the
// fourth. A resource ends where the next one starts, so each list has one
// more entry, for the end of the file.
#define RESOURCE_LOCATOR_BANK_COUNT 2
#define RESOURCE_LOCATOR_MAX_ENTRY_COUNT 20
#define RESOURCE_LOCATOR_ENTRY_SIZE 4

extern const uint8_t ResourceLocators[RESOURCE_LOCATOR_BANK_COUNT]
                                     [RESOURCE_LOCATOR_MAX_ENTRY_COUNT *
                                      RESOURCE_LOCATOR_ENTRY_SIZE];

// The decoders: what is done to a resource once it is unpacked. The pictures
// are for a display with four bit planes, so 4 bytes, one for each plane,
// are 8 pixels.
enum ResourceDecoder {
  // Nothing: models, lists and the sound driver.
  kResourceDecodeLiteral = 0,
  // A picture, drawn in blocks. Every second group of 4 bytes is turned
  // round, because the drawing code takes the planes in the order 0, 1, 2, 3
  // and then 3, 2, 1, 0.
  kResourceDecodePlanesForBlit = 1,
  // A picture that stays as it is.
  kResourceDecodePlanes = 2,
  // A stencil of two planes, with fonts and the like. It stays as it is.
  kResourceDecodeStencilLayers = 3,
  // Sprites as below, with every second group turned round as well.
  kResourceDecodeSpriteMaskReordered = 4,
  // Sprites. Each group gets a fifth byte in front, with a bit for each
  // pixel that is drawn. Pixels of colour 3 are not. The sprites grow by a
  // quarter with this.
  kResourceDecodeSpriteMask = 5,
  // The map of a theatre: four pictures in one, some of them turned round.
  kResourceDecodeTheatreMap = 6
};

// What the list says about one resource.
typedef struct ResourceDescriptor {
  uint8_t file_id;         // 0 or 1: RETAL.00 or RETAL.01
  uint32_t file_offset;    // where its packed bytes begin
  uint16_t stored_length;  // how many packed bytes there are
  uint8_t decode_method;   // enum ResourceDecoder
} ResourceDescriptor;

// Looks a resource up. A selector that does not exist is not noticed.
void GetResourceDescriptor(uint16_t selector, ResourceDescriptor *descriptor);

// Unpacks `source_length` bytes from `source` to `destination` and stores the
// length of the result in `*decoded_length`. A byte that comes several times
// in a row is packed as a run, which starts with the byte 0x26 ('&'). All
// other bytes are copied:
//
//   0x26, 0                a single 0x26
//   0x26, n (1..0x7f), b   the byte b, n + 2 times
//   0x26, n (0x80..0xff)   the b of the last such run, (n & 0x7f) + 2 times
//
// Nothing checks that the result fits.
void DecodeResourceRuns(const uint8_t *source, uint16_t source_length,
                        uint8_t *destination, uint16_t *decoded_length);

// Runs a decoder on the `decoded_length` unpacked bytes at
// `segment_base + load_offset`, in place. Stores the offset from
// `segment_base` at which the result ends in `*image_end`.
//
// Sprites do not stay where they were loaded. They grow by a quarter, and
// so does the distance from `segment_base`: sprites loaded at `load_offset`
// end up at `load_offset * 5 / 4`. Nothing checks that the result fits.
void ResourceDecodeDispatch(uint8_t decode_method, uint8_t *segment_base,
                            uint16_t load_offset, uint16_t decoded_length,
                            uint16_t *image_end);

// Called when a resource cannot be read from its file. The handler may end
// the program, or put things right, for instance by asking for the right
// disk, and return. Then the read is tried again. So a load never fails as
// far as its caller can see. Set this before the first load.
extern void (*g_resource_error_handler)(uint16_t selector);

// Loads resource `selector` to `segment_base + load_offset`, ready for use,
// and stores the offset at which it ends in `*image_end`.
//
// Sprites land at `load_offset * 5 / 4` (see ResourceDecodeDispatch). So if a
// bank of sprites goes into two halves of one region, load the upper half
// first. It moves up and leaves the room that the lower half grows into.
//
// The packed bytes are read into the start of the region CSCRATCH and
// unpacked from there, so never load a resource into CSCRATCH itself.
void ReadResourceFromRetalFile(uint16_t selector, uint8_t *segment_base,
                               uint16_t load_offset, uint16_t *image_end);

// Whether a load keeps its packed bytes in memory: 1 yes, 0 no. Step it down
// before a load that is needed only once and up again after it. It has no
// effect on what is kept already, which is always used.
extern uint8_t g_resource_should_cache;

// Forgets all packed bytes kept in memory and turns the keeping on. They go
// into an array of their own (resource.c), which has room for every resource.
void ResourceCacheReset(void);

#endif  // RETAL_RESOURCE_H
