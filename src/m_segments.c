// m_segments.c: The memory regions (m_segments.h). Each has the full 65536
// bytes that a 16-bit offset can reach, so no offset can point outside.

#include "m_segments.h"

uint8_t g_seg2[0x10000];
uint8_t g_seg3[0x10000];
uint8_t g_seg4[0x10000];
uint8_t g_seg5[0x10000];
uint8_t g_seg6[0x10000];
uint8_t g_seg7[0x10000];
uint8_t g_seg8[0x10000];
uint8_t g_scratch[0x10000];
