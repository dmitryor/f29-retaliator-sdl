// m_script.c: Finding a chunk in a text script (m_script.h).

#include "m_script.h"

// asm: SkipTextChunks 5cee..5cfe
const uint8_t *TextVmSkipChunks(const uint8_t *pool, uint8_t count) {
  while (count-- != 0) {
    while ((*pool++ & 0x80) == 0) {
    }
  }
  return pool;
}
