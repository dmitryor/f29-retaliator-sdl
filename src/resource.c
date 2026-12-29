// resource.c: Loads the game's packed files (resource.h). In order: finding
// a resource, unpacking it, the decoders, keeping packed bytes in memory
// (the cache), the load itself, and the list of all resources.

#include "resource.h"

#include <string.h>

#include "m_math.h"
#include "retal.h"
#include "m_segments.h"
#include "i_dos.h"

// The byte that starts a run in packed data, '&'.
#define RESOURCE_RUN_MARKER 0x26

// The part of a selector that is the place in the file. The bits above it
// are the file.
#define RESOURCE_SELECTOR_INDEX_MASK 0x01ff

// The four pictures in the map of a theatre, in order, with their size in
// bytes. The maps have 16 colours, so two pixels to a byte. The front lines
// have two planes, so four pixels to a byte.
enum {
  kTheatreStrategicMapBytes = 128 * 128 / 2,  // map for choosing a base
  kTheatreSectorMapBytes = 144 * 144 / 2,     // map for the cockpit display
  kTheatreInsetBytes = 64 * 64 / 2,           // small map for the war update
  kTheatreOverlayBytes = 15 * (64 * 64 / 4)   // 15 stages of the front line,
                                              // to lay over the small map
};

// All four together. This is also the size of the region Seg7, which they
// are loaded into, so it must not grow without that (kSeg7Bytes).
#define RESOURCE_THEATRE_MAP_LENGTH 0x8c80

// asm: GetResourceDescriptor d2f0..d311
// asm: SetupResourceBuffers d311..d32a
void GetResourceDescriptor(uint16_t selector, ResourceDescriptor *descriptor) {
  const uint8_t *entry;

  descriptor->file_id = selector >> 9;
  entry = &ResourceLocators[descriptor->file_id]
                           [(selector & RESOURCE_SELECTOR_INDEX_MASK) *
                            RESOURCE_LOCATOR_ENTRY_SIZE];
  descriptor->file_offset =
      (uint32_t)LoadLe16(entry) | ((uint32_t)entry[2] << 16);
  // The low 16 bits are enough for the length, even across a multiple of 64
  // KiB, because no resource is that long.
  descriptor->stored_length =
      (LoadLe16(entry + RESOURCE_LOCATOR_ENTRY_SIZE) - LoadLe16(entry));
  descriptor->decode_method = entry[3] & 0x0f;
}

// asm: DecodeStream d409..d448
void DecodeResourceRuns(const uint8_t *source, uint16_t source_length,
                        uint8_t *destination, uint16_t *decoded_length) {
  const uint8_t *start = source;
  uint8_t *out = destination;
  uint8_t fill = 0;
  uint16_t consumed;

  // Each time round, everything up to the next run is copied in one move,
  // which is faster than a byte at a time. The loop counts bytes instead of
  // comparing with an end pointer, because that could wrap in a buffer of 64
  // KiB.
  while ((consumed = (uint16_t)(source - start)) < source_length) {
    uint16_t remaining = source_length - consumed;
    const uint8_t *marker = memchr(source, RESOURCE_RUN_MARKER, remaining);
    uint8_t count;
    uint16_t run_length;

    if (marker == 0) {
      memcpy(out, source, remaining);
      out += remaining;
      break;
    }
    run_length = (uint16_t)(marker - source);
    memcpy(out, source, run_length);
    out += run_length;
    source = marker + 1;
    count = *source++;
    if (count == 0) {
      *out++ = RESOURCE_RUN_MARKER;
      continue;
    }
    if ((count & 0x80) == 0) {
      fill = *source++;
    }
    run_length = (count & 0x7f) + 2;
    memset(out, fill, run_length);
    out += run_length;
  }
  *decoded_length = (uint16_t)(out - destination);
}

// Turns the order of four bytes round.
static void ReverseFourBytes(uint8_t *bytes) {
  uint8_t first = bytes[0];
  uint8_t second = bytes[1];

  bytes[0] = bytes[3];
  bytes[1] = bytes[2];
  bytes[2] = second;
  bytes[3] = first;
}

// Turns every second group of four bytes round, from planes 0, 1, 2, 3 to 3,
// 2, 1, 0. (ReorderPlaneBytesForBlit, d4d9.)
static void ReorderPlaneBytesForBlit(uint8_t *buffer, uint16_t length) {
  uint16_t block;

  for (block = 0; block < length / 8; ++block) {
    ReverseFourBytes(buffer + block * 8 + 4);
  }
}

// Puts a mask byte in front of every four bytes of `length` bytes of sprites
// at `segment_base + load_offset`. A bit of the mask is set if its pixel is
// drawn, which every colour is but 3 (planes 0 and 1 set, 2 and 3 clear).
//
// The sprites end up at `load_offset * 5 / 4`, as if everything in front of
// them had grown too. That way 5/4 turns any offset into sprites without
// masks into one into the finished sprites, wherever they were loaded. The
// loop runs from the last group to the first, because the sprites grow over
// what is still to be read.
//
// Returns the offset of the result and stores that of its end in
// `*image_end`.
static uint16_t DecodeSpriteMask(uint8_t *segment_base, uint16_t load_offset,
                                 uint16_t length, uint16_t *image_end) {
  uint16_t source_index;
  uint16_t destination_index;
  uint16_t group;

  source_index = load_offset + length;
  destination_index = source_index + (source_index >> 2);
  *image_end = destination_index;
  for (group = length / 4; group != 0; --group) {
    uint8_t first;
    uint8_t second;
    uint8_t third;
    uint8_t fourth;

    source_index -= 4;
    destination_index -= 5;
    first = segment_base[source_index];
    second = segment_base[source_index + 1];
    third = segment_base[source_index + 2];
    fourth = segment_base[source_index + 3];
    segment_base[destination_index] = ~(first & second) | third | fourth;
    segment_base[destination_index + 1] = first;
    segment_base[destination_index + 2] = second;
    segment_base[destination_index + 3] = third;
    segment_base[destination_index + 4] = fourth;
  }
  return destination_index;
}

// asm: DecodePlanesForBlit d448..d456
// asm: DecodePlanes d456..d496
// asm: DecodeStencilLayers d496..d4c7
// asm: DecodeSpriteMaskReordered d4c7..d4f2
// asm: DecodeSpriteMask d4f2..d524 -> DecodeLiteral
// asm: DecodeLiteral d524..d525
// asm: DecodeTheatreMap d525..d53d -> DecodeStencilLayers
// deliberate D018 d43a: the CGA and Tandy transformations are not ported, so
//   every decoder takes its planar branch.
void ResourceDecodeDispatch(uint8_t decode_method, uint8_t *segment_base,
                            uint16_t load_offset, uint16_t decoded_length,
                            uint16_t *image_end) {
  uint8_t *buffer = segment_base + load_offset;
  uint16_t block;
  uint16_t start;

  // The decoders that are not in the switch have nothing to do.
  *image_end = load_offset + decoded_length;
  switch (decode_method) {
    case kResourceDecodePlanesForBlit:
      ReorderPlaneBytesForBlit(buffer, decoded_length);
      break;
    case kResourceDecodeSpriteMaskReordered:
      // After the masks are in, turn the planes of every second group round.
      // Two groups are 10 bytes now, and the planes of the second start at 6.
      start = DecodeSpriteMask(segment_base, load_offset, decoded_length,
                               image_end);
      for (block = 0; block < decoded_length / 8; ++block) {
        ReverseFourBytes(segment_base + start + block * 10 + 6);
      }
      break;
    case kResourceDecodeSpriteMask:
      (void)DecodeSpriteMask(segment_base, load_offset, decoded_length,
                             image_end);
      break;
    case kResourceDecodeTheatreMap:
      // Only the first and the third picture are drawn in blocks. The sizes
      // do not depend on how much there is. Arizona has only the first two
      // pictures, and the Pacific has only some of the front lines.
      ReorderPlaneBytesForBlit(buffer, kTheatreStrategicMapBytes);
      ReorderPlaneBytesForBlit(
          buffer + kTheatreStrategicMapBytes + kTheatreSectorMapBytes,
          kTheatreInsetBytes);
      *image_end = load_offset + RESOURCE_THEATRE_MAP_LENGTH;
      break;
  }
}

// The cache: packed bytes kept in memory, one entry after another. An entry
// starts at a paragraph, with the number of the next entry's paragraph in the
// first word and the selector in the second. The packed bytes follow. The last
// entry is empty and has 0 in its first word.
//
// deliberate: the original uses the memory left above the program. Here it is
//   an array as large as a PC with 640 KiB leaves, so every resource fits. Its
//   paragraphs are numbered from 1, because 0 ends the chain.
enum {
  kCacheParagraphs = 0x6000,
  // Not the selector of any resource. A search for it finds the last entry.
  kCacheNoSelector = 0xffff,
  // The two words in front of the packed bytes.
  kCacheHeaderBytes = 4
};

static uint8_t g_cache[(uint32_t)kCacheParagraphs * 16];
uint8_t g_resource_should_cache;

// The entry at paragraph position `paragraph`, counted from 1.
static uint8_t *CacheEntry(uint16_t paragraph) {
  return g_cache + (uint32_t)(uint16_t)(paragraph - 1) * 16;
}

// asm: SearchResourceCache d3f5..d409
// Returns the paragraph of the entry for `selector`, or of the empty last one
// if there is none. The first word of the entry tells which: it is 0 only in
// the last.
static uint16_t SearchResourceCache(uint16_t selector) {
  uint16_t entry = 1;

  for (;;) {
    const uint8_t *header = CacheEntry(entry);

    if (LoadLe16(header) == 0 || LoadLe16(header + 2) == selector) {
      return entry;
    }
    entry = LoadLe16(header);
  }
}

// asm: InitResCacheAndSetShouldCache d3e4..d3f5
// asm: InitHardware d563..d56f
void ResourceCacheReset(void) {
  StoreLe16(CacheEntry(1), 0);
  g_resource_should_cache = 1;
}

// asm: LoadResourceFromFile d27f..d2c8
// Adds the `length` packed bytes of `selector` to the cache, if that is on
// and there is room. If not, the resource is read from its file again next
// time.
static inline void CacheStoredBytes(uint16_t selector, const uint8_t *stored,
                                    uint16_t length) {
  uint16_t entry;
  uint16_t next;
  uint8_t *header;

  if ((g_resource_should_cache & 1) == 0) {
    return;
  }
  entry = SearchResourceCache(kCacheNoSelector);
  // The words of the entry and its header, rounded up to paragraphs.
  next = (uint16_t)(entry + (((length >> 1) + (length & 1) + 9) >> 3));
  if ((uint16_t)(next - 1) >= kCacheParagraphs) {
    return;
  }
  header = CacheEntry(entry);
  StoreLe16(header, next);
  StoreLe16(header + 2, selector);
  memcpy(header + kCacheHeaderBytes, stored, length);
  StoreLe16(CacheEntry(next), 0);
}

void (*g_resource_error_handler)(uint16_t selector);

// asm: ReadResourceToReadBuffer d209..d20b -> ReadResourceToSegment
// asm: ReadResourceToSegment d20b..d20f -> ReadResourceFromRetalFile
// asm: ReadResourceFromRetalFile d20f..d22e
// asm: DecodeAndDispatch d2c8..d2e3
// asm: LoadResourceFromFile d2e8..d2f0
void ReadResourceFromRetalFile(uint16_t selector, uint8_t *segment_base,
                               uint16_t load_offset, uint16_t *image_end) {
  uint8_t *stored = ScratchAt(0);
  ResourceDescriptor descriptor;
  uint16_t stream_length;
  uint16_t entry;

  GetResourceDescriptor(selector, &descriptor);
  entry = SearchResourceCache(selector);
  if (LoadLe16(CacheEntry(entry)) != 0) {
    stored = CacheEntry(entry) + kCacheHeaderBytes;
  } else {
    // Not in the cache, so read the file, as often as it takes.
    while (ResourceIoRead(descriptor.file_id, descriptor.file_offset, stored,
                          descriptor.stored_length)) {
      FloppyMotorOff();
      g_resource_error_handler(selector);
    }
    CacheStoredBytes(selector, stored, descriptor.stored_length);
  }
  DecodeResourceRuns(stored, descriptor.stored_length,
                     segment_base + load_offset, &stream_length);
  ResourceDecodeDispatch(descriptor.decode_method, segment_base, load_offset,
                         stream_length, image_end);
}

// All resources of the two files, with their selectors. (ResourceCatalog0
// fc4a, ResourceCatalog1 fc8e.)
const uint8_t ResourceLocators
    [RESOURCE_LOCATOR_BANK_COUNT][RESOURCE_LOCATOR_MAX_ENTRY_COUNT *
                                  RESOURCE_LOCATOR_ENTRY_SIZE] = {
        {
            // RETAL.00. The selector is the number on the right.
            0x00, 0x00, 0x00, 0x01,  // 0x00  Ocean's logo
            0xe2, 0x1b, 0x00, 0x01,  // 0x01  title screen
            0xf6, 0x6e, 0x00, 0x01,  // 0x02  cockpit at sunset
            0x9c, 0xb7, 0x00, 0x03,  // 0x03  title and credits to go over it
            0x2a, 0xc4, 0x00, 0x01,  // 0x04  Cheyenne Mountain page
            0x9f, 0x27, 0x01, 0x01,  // 0x05  Tactical Air Command page
            0x7e, 0x73, 0x01, 0x01,  // 0x06  enrolment databank page
            0x43, 0xbb, 0x01, 0x01,  // 0x07  clouds behind the main menu
            0x85, 0x32, 0x02, 0x01,  // 0x08  instrument panels
            0x8d, 0xac, 0x02, 0x01,  // 0x09  pictures for the cockpit displays
            0xab, 0xcc, 0x02, 0x01,  // 0x0a  aircraft for the menus
            0x6c, 0xf4, 0x02, 0x02,  // 0x0b  menu and panel art, first half
            0x79, 0x14, 0x03, 0x03,  // 0x0c  the same, second half, and fonts
            0x35, 0x1f, 0x03, 0x04,  // 0x0d  cockpit sprites, first half
            0xc8, 0x57, 0x03, 0x05,  // 0x0e  the same, second half
            0xb7, 0x8a, 0x03, 0x00,  // 0x0f  sound driver
            0x60, 0xa6, 0x03, 0x00,  // 0x10  end of the file
        },
        {
            // RETAL.01. The selector is 0x200 more than the number on the
            // right.
            0x00, 0x00, 0x00, 0x06,  // 0x00  map of Arizona
            0x2c, 0x44, 0x00, 0x06,  // 0x01  map of the Pacific
            0x39, 0x9c, 0x00, 0x06,  // 0x02  map of the Middle East
            0x7f, 0xf8, 0x00, 0x06,  // 0x03  map of Europe
            0x03, 0x54, 0x01, 0x01,  // 0x04  page before a flight, Arizona
            0x91, 0xcc, 0x01, 0x01,  // 0x05  page before a flight, Pacific
            0xfc, 0x36, 0x02, 0x01,  // 0x06  page before a flight, Middle East
            0x8f, 0x8d, 0x02, 0x01,  // 0x07  page before a flight, Europe
            0x71, 0xf7, 0x02, 0x00,  // 0x08  models: own aircraft and missiles
            0x08, 0x2b, 0x03, 0x00,  // 0x09  models: ground objects
            0xa4, 0xc7, 0x03, 0x00,  // 0x0a  models: the campaign's objects
            0xdd, 0x18, 0x04, 0x00,  // 0x0b  models: wrecks
            0xd8, 0x4b, 0x04, 0x00,  // 0x0c  what stands where, Arizona
            0x57, 0x5a, 0x04, 0x00,  // 0x0d  what stands where, Pacific
            0xa5, 0x63, 0x04, 0x00,  // 0x0e  what stands where, Middle East
            0x38, 0x75, 0x04, 0x00,  // 0x0f  what stands where, Europe
            0xef, 0x8a, 0x04, 0x01,  // 0x10  end of the war in Europe, 0
            0x58, 0xde, 0x04, 0x01,  // 0x11  end of the war in Europe, 1
            0x26, 0x28, 0x05, 0x01,  // 0x12  end of the war in Europe, 2
            0x04, 0x7b, 0x05, 0x01,  // 0x13  end of the file
        },
};
