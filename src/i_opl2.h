// i_opl2.h: The sound chip of an AdLib card, the Yamaha YM3812 or OPL2.
//
// A program plays it by setting its registers: the number of a register goes
// to port 0x388 and its value to port 0x389. The sound is worked out here with
// the same whole numbers and tables as in the chip.
//
// The chip also has two timers. They make no sound, but a program can tell by
// them whether there is an AdLib, which is what the sound driver does.
#ifndef RETAL_I_OPL2_H
#define RETAL_I_OPL2_H

#include <stdint.h>

// How many samples the chip makes a second: its clock of 3.579545 MHz divided
// by 72.
#define OPL2_SAMPLE_RATE 49716

// Turns the chip on afresh: all registers 0 and no sound.
void Opl2Reset(void);

// Chooses the register that the next Opl2WriteData sets (port 0x388).
void Opl2WriteAddress(uint8_t address);

// Sets that register (port 0x389). `now_ns` is the time of the write. A timer
// that is started by it counts from then.
void Opl2WriteData(uint8_t value, uint64_t now_ns);

// Returns the state of the timers at `now_ns` (reading port 0x388): bit 6 if
// the first has run out, bit 5 if the second has, and bit 7 if either has.
uint8_t Opl2ReadStatus(uint64_t now_ns);

// Returns the next sample of the chip's sound.
int16_t Opl2Sample(void);

#endif  // RETAL_I_OPL2_H
