// i_machine.h: The emulated PC that the game runs on: its clock, its timer
// interrupt and its display frames.
//
// On a PC the timer interrupts the game 500 times a second, wherever it is,
// to move the game clock and the sound on (TimerInterruptHandler, i_irq.c).
// Here nothing interrupts the game. Whenever it touches the machine (reads
// the clock, looks for input, waits for the display, or idles in a loop), the
// timer interrupts and the display frames that have come due since the last
// time are run then, in the order of their times. The keys, the mouse and the
// joystick of the host are taken at the same points. So the game needs only
// one thread, and nothing it reads can change between two such calls.
#ifndef RETAL_I_MACHINE_H
#define RETAL_I_MACHINE_H

#include <stdint.h>

#include "i_host.h"

// Fits the sound card that --sound=adlib, speaker or none asks for, and takes
// the option out of `options`. Without it, or with any other word, the
// machine has an AdLib.
void MachineInitialize(HostOptions *options);

// Sets the function to call at each timer interrupt, or 0 for none.
typedef void (*MachineIrqHandler)(void);
void MachineSetTimerHandler(MachineIrqHandler handler);

// Sets how often the timer interrupt comes: 1193182 / `divisor` times a
// second. A divisor of 0 counts as 65536, the 18.2 times of the BIOS.
void MachineSetTimerDivisor(uint16_t divisor);

// Runs the interrupts and frames that are due by now and takes the host's
// input. Everything that reads the clock, the input or the state of the
// display calls this. If it is called over and over with nothing happening,
// it waits now and then, so that a loop does not keep the host's processor
// busy.
void MachineService(void);

// The same for a wait loop: also waits for the next interrupt or frame, but
// 1 ms at most.
void MachineIdle(void);

// The time of the machine: nanoseconds since the game first touched it,
// without any time that was dropped (kMaxCatchUpNs, i_machine.c).
uint64_t MachineNowNs(void);

#endif  // RETAL_I_MACHINE_H
