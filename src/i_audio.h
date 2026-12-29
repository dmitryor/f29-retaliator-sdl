// i_audio.h: The sound devices of the emulated PC: the speaker that every PC
// has, and an AdLib card. Turns what the sound driver tells them into samples
// for the host.
//
// The driver talks to the devices through ports, and each access comes with
// its time on the machine's clock. All sound up to that time is made before
// the access takes effect, so a note starts and stops when it should, however
// late the samples are made.
#ifndef RETAL_I_AUDIO_H
#define RETAL_I_AUDIO_H

#include <stdint.h>

enum {
  kAudioRate = 48000,  // samples a second
  kPitHz = 1193182     // the rate at which a PC's timer chip (the PIT) counts
};

enum AudioCards {
  kAudioCardNone = 0,     // no AdLib, and the speaker cannot be heard
  kAudioCardSpeaker = 1,  // only the speaker
  kAudioCardAdlib = 2     // an AdLib card and the speaker
};

// Turns all sound off and fits the devices in `cards`.
void AudioReset(enum AudioCards cards);

uint8_t AudioHasAdlib(void);

// Makes all sound up to `now_ns`, in nanoseconds of the machine's time.
void AudioAdvanceTo(uint64_t now_ns);

// Write to and read from a port at the time `now_ns`. A port that is not
// listed ignores what is written and reads as 0xff, and so do the two of the
// AdLib if there is none.
//   0x42          the count that sets the pitch of the speaker, low byte first
//   0x43          commands to the timer chip, which makes the tone (writing
//                 only)
//   0x61          bits 0 and 1 turn the speaker on, and bit 5, when read, is
//                 the present state of its tone
//   0x388, 0x389  the AdLib (i_opl2.h; 0x389 is for writing only)
void AudioPortOut(uint16_t port, uint8_t value, uint64_t now_ns);
uint8_t AudioPortIn(uint16_t port, uint64_t now_ns);

#endif  // RETAL_I_AUDIO_H
