// i_ports.h: The I/O ports of the emulated PC. On a PC a program talks to the
// devices around the processor by writing a byte to a numbered port or
// reading one from it. Only the sound driver (m_sfx.c) still does so here,
// and AudioPortOut (i_audio.h) has the ports that something listens to.
#ifndef RETAL_I_PORTS_H
#define RETAL_I_PORTS_H

#include <stdint.h>

// Writes `value` to `port`. A port without a device ignores it.
void PortOut(uint16_t port, uint8_t value);

// Reads a byte from `port`, or 0xff if there is no device.
uint8_t PortIn(uint16_t port);

#endif  // RETAL_I_PORTS_H
