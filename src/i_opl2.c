// i_opl2.c: The sound chip of an AdLib card (i_opl2.h).
//
// The chip has nine channels, and each makes its sound with two operators. An
// operator is a simple tone generator: it reads a wave from a table, at a
// speed that gives the pitch, and makes it louder and softer in the course of
// a note (its envelope). The second operator of a channel, the carrier, is
// the one that is heard. The first, the modulator, shakes the place where the
// second reads its wave, too fast to hear as such. The louder the first, the
// sharper the sound. A channel can also have both operators heard together.
//
// Loudness is kept as attenuation, which is how much softer than full a sound
// is: 0 is the loudest, and 0x1ff (511), 96 dB, is silent. Reasons to be
// softer are then simply added up (Attenuation).
//
// Each sample is worked out in this order: where each operator is in its wave
// (Phase), what it reads there (Operator), and the next step of its envelope
// (Envelope).
//
// Derived from Nuked OPL3 (https://github.com/nukeykt/Nuked-OPL3),
// Copyright (C) 2013-2020 Nuke.YKT, and changed in 2026: reduced from the
// YMF262 to the YM3812, with the tables computed, the timers added, and new
// names and comments.
//
// This file is free software: you can redistribute it and/or modify it under
// the terms of the GNU Lesser General Public License as published by the Free
// Software Foundation, either version 2.1 of the License, or (at your option)
// any later version. It is distributed WITHOUT ANY WARRANTY; without even the
// implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. The
// license is in LICENSES/LGPL-2.1.txt.

#include "i_opl2.h"

#include <math.h>
#include <string.h>

enum {
  kSlotCount = 18,  // the operators, two for each channel
  kChannelCount = 9
};

// The parts of a note.
enum EnvelopeState {
  kEnvelopeAttack = 0,  // it swells to its loudest
  kEnvelopeDecay,       // it falls to the level at which it is held
  kEnvelopeSustain,     // it is held there
  kEnvelopeRelease      // the key has been let go, and it dies away
};

// What can hold the key of an operator down: its channel's own key, or that
// of a drum (WriteRhythm). The operator sounds while either does.
enum {
  kKeyNormal = 1,
  kKeyRhythm = 2
};

// One operator. The registers are named by those of operator 0.
typedef struct Opl2Slot {
  // What the program has set. Rates are 0..15: 15 is the fastest, and 0 does
  // not move at all.
  uint8_t tremolo;      // 0x20 bit 7: the loudness trembles
  uint8_t vibrato;      // 0x20 bit 6: the pitch trembles
  uint8_t sustaining;   // 0x20 bit 5: the note is held while the key is
                        //   down, otherwise it goes on to die away
  uint8_t ksr;          // 0x20 bit 4: high notes have faster envelopes
  uint8_t multiple;     // 0x20 bits 0..3: which overtone (kMultiple)
  uint8_t ksl;          // 0x40 bits 6 and 7: how much softer high notes
                        //   are (kKeyScaleShift)
  uint8_t total_level;  // 0x40 bits 0..5: softness, 0.75 dB a step
  uint8_t attack;       // 0x60 bits 4..7: a rate
  uint8_t decay;        // 0x60 bits 0..3: a rate
  uint8_t sustain;      // 0x80 bits 4..7: the level at which the note is
                        //   held, 3 dB a step
  uint8_t release;      // 0x80 bits 0..3: a rate
  uint8_t waveform;     // 0xe0 bits 0 and 1: which wave (Waveform)
  // What the operator is doing.
  uint8_t key;               // kKeyNormal and kKeyRhythm, 0 if let go
  uint8_t state;             // enum EnvelopeState
  uint16_t envelope;         // its share of the attenuation, 0..0x1ff
  uint16_t ksl_attenuation;  // that for the height of the note, before `ksl`
  uint32_t phase;            // the place in the wave, in 512ths of an entry
  uint16_t phase_out;        // the same in whole entries, 0..0x3ff
  int16_t out;               // the last two samples
  int16_t previous_out;
} Opl2Slot;

// One channel. The registers are named by those of channel 0.
typedef struct Opl2Channel {
  uint16_t fnum;      // 0xa0, and 0xb0 bits 0 and 1: the pitch, 0..0x3ff
  uint8_t block;      // 0xb0 bits 2..4: the octave of the pitch, 0..7
  uint8_t feedback;   // 0xc0 bits 1..3: how much the first operator shakes
                      //   itself, 0 for not at all
  uint8_t additive;   // 0xc0 bit 0: both operators are heard, and the first
                      //   does not shake the second
  uint8_t key_scale;  // the octave * 2, and one more for its upper half: how
                      //   high the note is, 0..15
} Opl2Channel;

typedef struct Opl2Chip {
  Opl2Slot slots[kSlotCount];
  Opl2Channel channels[kChannelCount];
  uint8_t address;          // the register that Opl2WriteData sets
  uint8_t waveform_select;  // 0x01 bit 5: waves other than the sine can be had
  uint8_t note_select;      // 0x08 bit 6: which bit of fnum tells the upper
                            //   half of an octave, 9 or (if set) 8
  uint8_t rhythm;           // 0xbd
  uint8_t deep_tremolo;     // 0xbd bit 7: 4.8 dB, otherwise 1 dB
  uint8_t deep_vibrato;     // 0xbd bit 6: a seventh of a semitone at most,
                            //   otherwise half of that
  // Counters that all operators share (see the end of Opl2Sample).
  uint32_t timer;            // samples since the start
  uint64_t eg_timer;         // counts every other sample, for the envelopes
  uint8_t eg_add;            // which slow envelopes move at this sample
  uint8_t eg_state;          // 1 at every other sample
  uint8_t tremolo_position;  // 0..209
  uint8_t tremolo_value;     // the attenuation that the tremolo adds now
  uint8_t vibrato_position;  // 0..7
  uint32_t noise;            // 23 bits that shift, a source of noise
  // The two timers. Each counts from its value up to 256 and has then run out.
  uint8_t timer_value[2];
  uint8_t timer_running[2];
  uint8_t timer_masked[2];  // 1 if running out is not to show in `status`
  uint64_t timer_start_ns[2];
  uint8_t status;  // what Opl2ReadStatus returns
} Opl2Chip;

static Opl2Chip g_opl;

// The two tables of the chip, by which it multiplies without multiplying: the
// logarithm of a quarter of a sine wave, and the way back from logarithms.
static uint16_t g_log_sine[256];
static uint16_t g_exponent[256];
static uint8_t g_tables_ready;

// How many times faster than its channel an operator runs, by `multiple`, in
// halves: 1 is half as fast.
static const uint8_t kMultiple[16] = {1,  2,  4,  6,  8,  10, 12, 14,
                                      16, 18, 20, 20, 24, 24, 30, 30};

// How much softer a note is made for its height within the octave, by the top
// four bits of fnum. UpdateKeyScale adds the octave.
static const uint8_t kKeyScaleLevel[16] = {0,  32, 40, 45, 48, 51, 53, 55,
                                           56, 58, 59, 60, 61, 62, 63, 64};

// How far that is shifted down, by `ksl`: not used at all, 3 dB an octave,
// 1.5 dB and 6 dB.
static const uint8_t kKeyScaleShift[4] = {8, 1, 2, 0};

// In which of four samples a fast envelope takes a bigger step, by the low
// two bits of its rate.
static const uint8_t kEnvelopeIncrementStep[4][4] = {
    {0, 0, 0, 0}, {1, 0, 0, 0}, {1, 0, 1, 0}, {1, 1, 1, 0}};

// Which operator a register belongs to, by the low 5 bits of its number, or
// -1 if to none.
static const int8_t kOffsetSlot[32] = {
    0,  1,  2,  3,  4,  5,  -1, -1, 6,  7,  8,  9,  10, 11, -1, -1,
    12, 13, 14, 15, 16, 17, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};

// Works out the two tables, rounded as they are in the chip.
static void BuildTables(void) {
  int index;

  for (index = 0; index < 256; ++index) {
    double sine = sin((index + 0.5) * 3.14159265358979323846 / 512.0);

    g_log_sine[index] = (uint16_t)(-log2(sine) * 256.0 + 0.5);
    g_exponent[index] =
        (uint16_t)(pow(2.0, (255 - index) / 256.0) * 1024.0 + 0.5);
  }
  g_tables_ready = 1;
}

void Opl2Reset(void) {
  int index;

  if (!g_tables_ready) {
    BuildTables();
  }
  memset(&g_opl, 0, sizeof(g_opl));
  for (index = 0; index < kSlotCount; ++index) {
    g_opl.slots[index].envelope = 0x1ff;
    g_opl.slots[index].state = kEnvelopeRelease;
  }
  g_opl.noise = 1;
}

// Turns an attenuation into a sample. 256 steps of `level` make it half as
// large (6 dB).
static int16_t Exponent(uint32_t level) {
  if (level > 0x1fff) {
    level = 0x1fff;
  }
  return (int16_t)((g_exponent[level & 0xff] << 1) >> (level >> 8));
}

// Returns the sample at the place `phase` of a wave (0..0x3ff, of which 0x200
// is the middle), made softer by `envelope`. The table has only a quarter of
// the wave. The second quarter reads it backwards, and the second half is the
// first one upside down.
static int16_t Waveform(uint8_t waveform, uint16_t phase, uint16_t envelope) {
  uint16_t level;
  uint16_t negative = 0;

  phase &= 0x3ff;
  switch (waveform) {
    case 1:  // the first half of a sine, then silence
      if (phase & 0x200) {
        return 0;
      }
      break;
    case 2:  // the first half twice
      break;
    case 3:  // the first quarter, silence, and the same again
      if (phase & 0x100) {
        return 0;
      }
      break;
    default:  // the whole sine
      if (phase & 0x200) {
        negative = 0xffff;
      }
      break;
  }
  if ((phase & 0x100) && waveform != 3) {
    level = g_log_sine[(phase & 0xff) ^ 0xff];
  } else {
    level = g_log_sine[phase & 0xff];
  }
  return (int16_t)(Exponent(level + ((uint32_t)envelope << 3)) ^ negative);
}

// Returns the first (`op` 0) or second (1) operator of a channel. The chip
// has them in groups of six: the first of three channels, then the second.
static Opl2Slot *ChannelSlot(int channel, int op) {
  return &g_opl.slots[(channel / 3) * 6 + (channel % 3) + op * 3];
}

// Works out again what depends on how high the note is: the speed of the
// envelopes (key_scale) and how much softer it is (ksl_attenuation).
static void UpdateKeyScale(Opl2Channel *channel, int channel_index) {
  int op;

  channel->key_scale =
      (uint8_t)((channel->block << 1) |
                ((channel->fnum >> (9 - g_opl.note_select)) & 1));
  for (op = 0; op < 2; ++op) {
    Opl2Slot *slot = ChannelSlot(channel_index, op);
    int16_t ksl = (int16_t)((kKeyScaleLevel[channel->fnum >> 6] << 2) -
                            ((8 - channel->block) << 5));

    slot->ksl_attenuation = (uint16_t)(ksl < 0 ? 0 : ksl);
  }
}

static void KeyOn(Opl2Slot *slot, uint8_t source) {
  slot->key |= source;
}

static void KeyOff(Opl2Slot *slot, uint8_t source) {
  slot->key &= (uint8_t)~source;
}

// Sets register 0xbd. Bit 5 turns channels 6, 7 and 8 into five drums, each
// with a key of its own in bits 0..4.
static void WriteRhythm(uint8_t value) {
  g_opl.rhythm = value;
  g_opl.deep_tremolo = (value >> 7) & 1;
  g_opl.deep_vibrato = (value >> 6) & 1;
  if (value & 0x20) {
    // The bass drum has both operators of channel 6. Then the snare drum, the
    // tom-tom, the cymbal and the hi-hat, with one operator each.
    if (value & 0x10) {
      KeyOn(&g_opl.slots[12], kKeyRhythm);
      KeyOn(&g_opl.slots[15], kKeyRhythm);
    } else {
      KeyOff(&g_opl.slots[12], kKeyRhythm);
      KeyOff(&g_opl.slots[15], kKeyRhythm);
    }
    (value & 0x08 ? KeyOn : KeyOff)(&g_opl.slots[16], kKeyRhythm);
    (value & 0x04 ? KeyOn : KeyOff)(&g_opl.slots[14], kKeyRhythm);
    (value & 0x02 ? KeyOn : KeyOff)(&g_opl.slots[17], kKeyRhythm);
    (value & 0x01 ? KeyOn : KeyOff)(&g_opl.slots[13], kKeyRhythm);
  } else {
    int index;

    for (index = 12; index < 18; ++index) {
      KeyOff(&g_opl.slots[index], kKeyRhythm);
    }
  }
}

// Sets the bits of `status` if timer `index` has run out by `now_ns`. The
// first timer counts every 80 us and the second every 320 us.
static void RunTimer(int index, uint64_t now_ns) {
  uint64_t unit = index == 0 ? 80000u : 320000u;
  uint64_t period = (uint64_t)(256 - g_opl.timer_value[index]) * unit;

  if (!g_opl.timer_running[index] || g_opl.timer_masked[index]) {
    return;
  }
  if (now_ns >= g_opl.timer_start_ns[index] + period) {
    g_opl.status |= (uint8_t)(index == 0 ? 0x40 : 0x20);
    g_opl.status |= 0x80;
  }
}

void Opl2WriteAddress(uint8_t address) {
  g_opl.address = address;
}

void Opl2WriteData(uint8_t value, uint64_t now_ns) {
  uint8_t address = g_opl.address;
  int slot_index = kOffsetSlot[address & 0x1f];
  Opl2Slot *slot = slot_index >= 0 ? &g_opl.slots[slot_index] : 0;

  switch (address & 0xf0) {
    case 0x00:
      if (address == 0x01) {
        g_opl.waveform_select = (value >> 5) & 1;
      } else if (address == 0x02 || address == 0x03) {
        g_opl.timer_value[address - 2] = value;
      } else if (address == 0x04) {
        int index;

        RunTimer(0, now_ns);
        RunTimer(1, now_ns);
        if (value & 0x80) {
          g_opl.status = 0;
          return;
        }
        g_opl.timer_masked[0] = (value >> 6) & 1;
        g_opl.timer_masked[1] = (value >> 5) & 1;
        for (index = 0; index < 2; ++index) {
          uint8_t start = (value >> index) & 1;

          if (start && !g_opl.timer_running[index]) {
            g_opl.timer_start_ns[index] = now_ns;
          }
          g_opl.timer_running[index] = start;
        }
      } else if (address == 0x08) {
        g_opl.note_select = (value >> 6) & 1;
      }
      return;
    case 0x20:
    case 0x30:
      if (slot) {
        slot->tremolo = (value >> 7) & 1;
        slot->vibrato = (value >> 6) & 1;
        slot->sustaining = (value >> 5) & 1;
        slot->ksr = (value >> 4) & 1;
        slot->multiple = value & 0x0f;
      }
      return;
    case 0x40:
    case 0x50:
      if (slot) {
        slot->ksl = (value >> 6) & 3;
        slot->total_level = value & 0x3f;
      }
      return;
    case 0x60:
    case 0x70:
      if (slot) {
        slot->attack = value >> 4;
        slot->decay = value & 0x0f;
      }
      return;
    case 0x80:
    case 0x90:
      if (slot) {
        slot->sustain = value >> 4;
        if (slot->sustain == 0x0f) {
          slot->sustain = 0x1f;  // the last step is 93 dB, not 45
        }
        slot->release = value & 0x0f;
      }
      return;
    case 0xe0:
    case 0xf0:
      if (slot) {
        slot->waveform = value & 3;
      }
      return;
    default:
      break;
  }
  if (address == 0xbd) {
    WriteRhythm(value);
    return;
  }
  if ((address & 0x0f) < kChannelCount) {
    int index = address & 0x0f;
    Opl2Channel *channel = &g_opl.channels[index];

    switch (address & 0xf0) {
      case 0xa0:
        channel->fnum = (uint16_t)((channel->fnum & 0x300) | value);
        UpdateKeyScale(channel, index);
        break;
      case 0xb0:
        channel->fnum = (uint16_t)((channel->fnum & 0xff) | ((value & 3) << 8));
        channel->block = (value >> 2) & 7;
        UpdateKeyScale(channel, index);
        if (value & 0x20) {
          KeyOn(ChannelSlot(index, 0), kKeyNormal);
          KeyOn(ChannelSlot(index, 1), kKeyNormal);
        } else {
          KeyOff(ChannelSlot(index, 0), kKeyNormal);
          KeyOff(ChannelSlot(index, 1), kKeyNormal);
        }
        break;
      case 0xc0:
        channel->feedback = (value >> 1) & 7;
        channel->additive = value & 1;
        break;
      default:
        break;
    }
  }
}

uint8_t Opl2ReadStatus(uint64_t now_ns) {
  RunTimer(0, now_ns);
  RunTimer(1, now_ns);
  return g_opl.status;
}

// Moves the envelope of an operator on by one sample.
//
// The rate of the part of the note that it is in, and the height of the note,
// decide how often it moves. The higher `rate_hi`, the more often: below 12 it
// moves only when the shared counter says so, at 12 at every other sample or
// more often, and above 12 at every sample, in larger steps.
static void Envelope(Opl2Slot *slot, const Opl2Channel *channel) {
  uint8_t reg_rate = 0;
  uint8_t reset = 0;
  uint8_t rate;
  uint8_t rate_hi;
  uint8_t rate_lo;
  uint8_t shift = 0;
  uint8_t envelope_off;
  uint16_t envelope = slot->envelope;
  int16_t increment = 0;

  // The key has just been struck, so the note starts.
  if (slot->key && slot->state == kEnvelopeRelease) {
    reset = 1;
    reg_rate = slot->attack;
  } else {
    switch (slot->state) {
      case kEnvelopeAttack:
        reg_rate = slot->attack;
        break;
      case kEnvelopeDecay:
        reg_rate = slot->decay;
        break;
      case kEnvelopeSustain:
        if (!slot->sustaining) {
          reg_rate = slot->release;
        }
        break;
      default:
        reg_rate = slot->release;
        break;
    }
  }
  rate = (uint8_t)((channel->key_scale >> ((slot->ksr ^ 1) << 1)) +
                   (reg_rate << 2));
  rate_hi = rate >> 2;
  rate_lo = rate & 3;
  if (rate_hi & 0x10) {
    rate_hi = 0x0f;
  }
  // `shift` is the size of the step, 0 for none.
  if (reg_rate != 0) {
    if (rate_hi < 12) {
      if (g_opl.eg_state) {
        switch (rate_hi + g_opl.eg_add) {
          case 12:
            shift = 1;
            break;
          case 13:
            shift = (rate_lo >> 1) & 1;
            break;
          case 14:
            shift = rate_lo & 1;
            break;
          default:
            break;
        }
      }
    } else {
      shift = (uint8_t)((rate_hi & 3) +
                        kEnvelopeIncrementStep[rate_lo][g_opl.timer & 3]);
      if (shift & 4) {
        shift = 3;
      }
      if (!shift) {
        shift = g_opl.eg_state;
      }
    }
  }
  if (reset && rate_hi == 0x0f) {
    envelope = 0;  // the fastest attack is loudest at once
  }
  envelope_off = (slot->envelope & 0x1f8) == 0x1f8;
  if (slot->state != kEnvelopeAttack && !reset && envelope_off) {
    envelope = 0x1ff;
  }
  switch (slot->state) {
    case kEnvelopeAttack:
      if (slot->envelope == 0) {
        slot->state = kEnvelopeDecay;
      } else if (slot->key && shift > 0 && rate_hi != 0x0f) {
        // Towards 0 in steps that get smaller as it comes nearer.
        increment = (int16_t)(~(int)slot->envelope >> (4 - shift));
      }
      break;
    case kEnvelopeDecay:
      if ((slot->envelope >> 4) == slot->sustain) {
        slot->state = kEnvelopeSustain;
      } else if (!envelope_off && !reset && shift > 0) {
        increment = (int16_t)(1 << (shift - 1));
      }
      break;
    default:
      if (!envelope_off && !reset && shift > 0) {
        increment = (int16_t)(1 << (shift - 1));
      }
      break;
  }
  slot->envelope = (uint16_t)((envelope + increment) & 0x1ff);
  if (reset) {
    slot->state = kEnvelopeAttack;
    slot->phase = 0;
  }
  if (!slot->key) {
    slot->state = kEnvelopeRelease;
  }
}

// Returns how much softer than full the operator is now, 0..0x1ff.
static uint16_t Attenuation(const Opl2Slot *slot) {
  uint32_t total = slot->envelope + ((uint32_t)slot->total_level << 2) +
                   (slot->ksl_attenuation >> kKeyScaleShift[slot->ksl]);

  if (slot->tremolo) {
    total += g_opl.tremolo_value;
  }
  return (uint16_t)(total > 0x1ff ? 0x1ff : total);
}

// Moves an operator on in its wave by one sample. The step is the pitch of its
// channel, trembling if it has vibrato, times its overtone.
static void Phase(Opl2Slot *slot, const Opl2Channel *channel) {
  uint16_t fnum = channel->fnum;
  uint32_t base;

  if (slot->vibrato) {
    int16_t range = (int16_t)((fnum >> 7) & 7);
    uint8_t position = g_opl.vibrato_position;

    if (!(position & 3)) {
      range = 0;
    } else if (position & 1) {
      range >>= 1;
    }
    range >>= g_opl.deep_vibrato ^ 1;
    if (position & 4) {
      range = (int16_t)-range;
    }
    fnum = (uint16_t)(fnum + range);
  }
  base = ((uint32_t)fnum << channel->block) >> 1;
  slot->phase_out = (uint16_t)(slot->phase >> 9);
  slot->phase =
      (slot->phase + ((base * kMultiple[slot->multiple]) >> 1)) & 0x7ffff;
}

// Returns the sample of an operator, read `modulation` entries away from its
// place in the wave.
static int16_t Operator(Opl2Slot *slot, int16_t modulation) {
  uint8_t waveform = g_opl.waveform_select ? slot->waveform : 0;

  slot->previous_out = slot->out;
  slot->out = Waveform(waveform, (uint16_t)(slot->phase_out + modulation),
                       Attenuation(slot));
  return slot->out;
}

// Returns how far the first operator of a channel is shaken by its own last
// two samples.
static int16_t FeedbackModulation(const Opl2Slot *slot, uint8_t feedback) {
  if (feedback == 0) {
    return 0;
  }
  return (int16_t)((slot->previous_out + slot->out) >> (9 - feedback));
}

// Gives the hi-hat (operator 13), the snare drum (16) and the cymbal (17)
// their rough sound. They do not read their waves in order but jump between a
// few places, chosen by single bits of where the hi-hat and the cymbal should
// be, and for the first two also by the noise.
static void RhythmPhases(void) {
  uint16_t hh = g_opl.slots[13].phase_out;
  uint16_t tc = g_opl.slots[17].phase_out;
  uint8_t hh2 = (hh >> 2) & 1;
  uint8_t hh3 = (hh >> 3) & 1;
  uint8_t hh7 = (hh >> 7) & 1;
  uint8_t hh8 = (hh >> 8) & 1;
  uint8_t tc3 = (tc >> 3) & 1;
  uint8_t tc5 = (tc >> 5) & 1;
  uint8_t mixed = (uint8_t)((hh2 ^ hh7) | (hh3 ^ tc5) | (tc3 ^ tc5));
  uint8_t noise = g_opl.noise & 1;

  g_opl.slots[13].phase_out =
      (uint16_t)((mixed << 9) | ((mixed ^ noise) ? 0xd0 : 0x34));
  g_opl.slots[16].phase_out = (uint16_t)((hh8 << 9) | ((hh8 ^ noise) << 8));
  g_opl.slots[17].phase_out = (uint16_t)((mixed << 9) | 0x80);
}

int16_t Opl2Sample(void) {
  int32_t mix = 0;
  int channel_index;

  for (channel_index = 0; channel_index < kChannelCount; ++channel_index) {
    Opl2Channel *channel = &g_opl.channels[channel_index];

    Phase(ChannelSlot(channel_index, 0), channel);
    Phase(ChannelSlot(channel_index, 1), channel);
  }
  if (g_opl.rhythm & 0x20) {
    RhythmPhases();
  }
  for (channel_index = 0; channel_index < kChannelCount; ++channel_index) {
    Opl2Channel *channel = &g_opl.channels[channel_index];
    Opl2Slot *modulator = ChannelSlot(channel_index, 0);
    Opl2Slot *carrier = ChannelSlot(channel_index, 1);
    int16_t first;
    int16_t second;

    if ((g_opl.rhythm & 0x20) && channel_index >= 6) {
      if (channel_index == 6) {
        // The bass drum is an ordinary channel at twice the loudness, except
        // that its first operator is never heard itself.
        first = Operator(modulator,
                         FeedbackModulation(modulator, channel->feedback));
        second = Operator(carrier, channel->additive ? 0 : first);
        mix += 2 * second;
      } else {
        // Hi-hat and snare drum, or tom-tom and cymbal: each is one operator
        // that nothing shakes, at twice the loudness.
        first = Operator(modulator, 0);
        second = Operator(carrier, 0);
        mix += 2 * (first + second);
      }
      continue;
    }
    first =
        Operator(modulator, FeedbackModulation(modulator, channel->feedback));
    second = Operator(carrier, channel->additive ? 0 : first);
    mix += channel->additive ? first + second : second;
  }
  for (channel_index = 0; channel_index < kChannelCount; ++channel_index) {
    Envelope(ChannelSlot(channel_index, 0), &g_opl.channels[channel_index]);
    Envelope(ChannelSlot(channel_index, 1), &g_opl.channels[channel_index]);
  }

  // Now the counters that all operators share.
  //
  // Tremolo: up and down in 210 steps of 64 samples, 3.7 times a second.
  if ((g_opl.timer & 0x3f) == 0x3f) {
    g_opl.tremolo_position = (uint8_t)((g_opl.tremolo_position + 1) % 210);
  }
  g_opl.tremolo_value =
      (uint8_t)((g_opl.tremolo_position < 105 ? g_opl.tremolo_position
                                              : 210 - g_opl.tremolo_position) >>
                (g_opl.deep_tremolo ? 2 : 4));
  // Vibrato: 8 steps of 1024 samples, 6.1 times a second.
  if ((g_opl.timer & 0x3ff) == 0x3ff) {
    g_opl.vibrato_position = (uint8_t)((g_opl.vibrato_position + 1) & 7);
  }
  ++g_opl.timer;
  // Envelopes: eg_add is the place of the lowest bit set in eg_timer, counted
  // from 1. So it is 1 half of the time, 2 a quarter of it, and so on, and
  // each envelope waits for the number that goes with its rate.
  g_opl.eg_add = 0;
  if (g_opl.eg_timer) {
    uint8_t shift = 0;

    while (shift < 36 && ((g_opl.eg_timer >> shift) & 1) == 0) {
      ++shift;
    }
    g_opl.eg_add = shift > 12 ? 0 : (uint8_t)(shift + 1);
  }
  if (g_opl.eg_state) {
    g_opl.eg_timer = (g_opl.eg_timer + 1) & 0xfffffffffull;
  }
  g_opl.eg_state ^= 1;
  {
    // The next bit of the noise.
    uint32_t bit = ((g_opl.noise >> 14) ^ g_opl.noise) & 1;

    g_opl.noise = (g_opl.noise >> 1) | (bit << 22);
  }
  if (mix > 32767) {
    mix = 32767;
  } else if (mix < -32768) {
    mix = -32768;
  }
  return (int16_t)mix;
}
