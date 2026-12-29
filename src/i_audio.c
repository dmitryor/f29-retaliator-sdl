// i_audio.c: The sound devices of the emulated PC (i_audio.h): the speaker,
// which is modelled here, the AdLib, which is in i_opl2.c, and the mixing of
// the two.
//
// The speaker of a PC can only be on or off. Its tone comes from channel 2 of
// the timer chip (the PIT), which switches its output on and off at a rate
// that the program sets. Port 0x61 decides whether the channel runs (bit 0,
// its "gate") and whether its output reaches the speaker (bit 1).

#include "i_audio.h"

#include "i_host.h"
#include "i_opl2.h"

enum {
  // Times of the speaker are in counts of the timer chip, with this many bits
  // for the fraction of a count.
  kPitTimeShift = 8,
  // The host gets the samples in batches of this size (11 ms).
  kFlushSamples = 512,
  // Three filters in a row take the sharpness out of the speaker's sound, as
  // its small cone does. At each sample, the output of a filter moves
  // 145/256 of the way to its input.
  kLowpassStages = 3,
  kLowpassStep = 145,
  // How loud the speaker is beside the AdLib. DOSBox-X mixes them in the same
  // proportion: 10000 for the speaker, to 1.5 times the level of the chip.
  kSpeakerLevel = 6667
};

// Channel 2 of the timer chip. Only what the driver uses of it is here: the
// square wave (mode 3), with the count written and read low byte first.
//
// The count is the length of one wave, and the output flips every half of it.
// A new count takes effect at the next flip and does not start the wave
// again. The driver relies on that. It can change the pitch 500 times a
// second, and half a wave of the engine's hum and of an explosion lasts
// longer than that.
typedef struct PitChannel {
  uint16_t reload;     // the count written last (0 counts as 65536)
  uint8_t reload_low;  // its low byte, until the high byte has come too
  uint8_t write_high;  // 1 if the next byte written is the high byte
  uint8_t read_high;   // 1 if the next byte read is the high byte
  uint8_t latched;     // 1 if `latch` is what will be read
  uint16_t latch;      // the present count, kept for reading (PitControl)
  uint8_t loaded;      // 1 once there is a count, so that the wave can run
  uint8_t output;      // 1 while the output is on
  uint64_t flip;       // when the output flips next
} PitChannel;

typedef struct Audio {
  enum AudioCards cards;
  PitChannel pit2;
  uint8_t port61;         // the byte written to port 0x61 last
  uint64_t rendered_ns;   // samples have been made up to here
  uint64_t speaker_time;  // the speaker has run up to here, in counts
  uint64_t speaker_on;    // how long it was on since the last sample
  uint64_t opl_ns;        // the time of the chip's newest sample
  int16_t opl_previous;   // the one before it
  int16_t opl_current;    // the newest one
  int32_t highpass_in;    // see AudioAdvanceTo
  int32_t highpass_out;
  int32_t lowpass[kLowpassStages];  // what each filter gave last
  int16_t buffer[kFlushSamples];    // samples that the host has yet to get
  int buffered;                     // how many
} Audio;

static Audio g_audio;

static uint64_t SampleNs(void) {
  return 1000000000u / kAudioRate;
}

void AudioReset(enum AudioCards cards) {
  g_audio = (Audio){0};
  g_audio.cards = cards;
  g_audio.pit2.output = 1;
  Opl2Reset();
}

uint8_t AudioHasAdlib(void) {
  return g_audio.cards == kAudioCardAdlib;
}

// Turns nanoseconds into counts of the timer chip (kPitTimeShift).
static uint64_t PitTime(uint64_t ns) {
  return ns / 1000000000u * ((uint64_t)kPitHz << kPitTimeShift) +
         ns % 1000000000u * ((uint64_t)kPitHz << kPitTimeShift) / 1000000000u;
}

// Returns how long the output stays as it is now: half of the count. If the
// count is odd, the half with the output on is one longer.
static uint64_t HalfPeriod(const PitChannel *pit) {
  uint32_t count = pit->reload == 0 ? 0x10000u : pit->reload;

  return (uint64_t)((count + pit->output) / 2) << kPitTimeShift;
}

// Returns whether the wave runs: it needs a count, and its gate open.
static uint8_t PitRunning(const PitChannel *pit) {
  return pit->loaded && (g_audio.port61 & 1);
}

// Starts a wave from the beginning, with the output on.
static void PitStart(PitChannel *pit) {
  pit->output = 1;
  pit->flip = g_audio.speaker_time + HalfPeriod(pit);
}

// Runs the speaker up to `now_ns` and adds up in speaker_on how long it was
// on: while the channel's output is on and bit 1 of port 0x61 lets it through.
static void SpeakerAdvanceTo(uint64_t now_ns) {
  PitChannel *pit = &g_audio.pit2;
  uint64_t end = PitTime(now_ns);

  while (g_audio.speaker_time < end) {
    uint64_t next = end;

    if (PitRunning(pit) && pit->flip < end) {
      next = pit->flip;
    }
    if (pit->output && (g_audio.port61 & 2)) {
      g_audio.speaker_on += next - g_audio.speaker_time;
    }
    g_audio.speaker_time = next;
    if (PitRunning(pit) && pit->flip == next) {
      pit->output ^= 1;
      pit->flip = next + HalfPeriod(pit);
    }
  }
}

// Returns the count as a program would read it now. For a square wave it runs
// down by twos, once in each half of the wave.
static uint16_t PitCount(const PitChannel *pit) {
  uint64_t clocks;

  if (!PitRunning(pit)) {
    return pit->reload;
  }
  clocks = (pit->flip - g_audio.speaker_time + (1u << kPitTimeShift) - 1) >>
           kPitTimeShift;
  return (uint16_t)(2 * clocks);
}

// Returns the sample of the speaker that starts at `t`: how much of that time
// the speaker was on. Between two effects the driver does not turn the
// speaker off but gives it a tone of 149 kHz. That comes out as a steady
// level here, which AudioAdvanceTo then takes away.
static int32_t SpeakerSample(uint64_t t) {
  uint64_t length = ((uint64_t)kPitHz << kPitTimeShift) / kAudioRate;
  uint64_t on;

  SpeakerAdvanceTo(t + SampleNs());
  on = g_audio.speaker_on;
  g_audio.speaker_on = 0;
  if (g_audio.cards == kAudioCardNone) {
    return 0;
  }
  return (int32_t)(on * kSpeakerLevel / length);
}

// Returns the output of the AdLib at `t`. The chip has a sample rate of its
// own, so this is a value on the line between its two newest samples.
static int32_t OplSampleAt(uint64_t t) {
  uint64_t step = 1000000000u / OPL2_SAMPLE_RATE;

  if (g_audio.cards != kAudioCardAdlib) {
    return 0;
  }
  while (g_audio.opl_ns + step <= t) {
    g_audio.opl_previous = g_audio.opl_current;
    g_audio.opl_current = Opl2Sample();
    g_audio.opl_ns += step;
  }
  return g_audio.opl_previous +
         (int32_t)((g_audio.opl_current - g_audio.opl_previous) *
                   (int64_t)(t - g_audio.opl_ns) / (int64_t)step);
}

// Gives the finished samples to the host.
static void Flush(void) {
  if (g_audio.buffered != 0) {
    HostQueueAudio(g_audio.buffer, g_audio.buffered);
    g_audio.buffered = 0;
  }
}

void AudioAdvanceTo(uint64_t now_ns) {
  while (g_audio.rendered_ns + SampleNs() <= now_ns) {
    uint64_t t = g_audio.rendered_ns;
    // The speaker's samples are all on one side of 0. This filter draws them
    // back towards 0 and leaves everything above about 30 Hz as it is, so a
    // steady level fades to silence.
    int32_t speaker = SpeakerSample(t);
    int32_t filtered =
        speaker - g_audio.highpass_in + g_audio.highpass_out * 255 / 256;
    int32_t mixed;
    int stage;

    g_audio.highpass_in = speaker;
    g_audio.highpass_out = filtered;
    // The small cone (kLowpassStages).
    for (stage = 0; stage < kLowpassStages; ++stage) {
      int32_t *output = &g_audio.lowpass[stage];

      *output += (filtered - *output) * kLowpassStep / 256;
      filtered = *output;
    }
    mixed = filtered + OplSampleAt(t);
    if (mixed > 32767) {
      mixed = 32767;
    } else if (mixed < -32768) {
      mixed = -32768;
    }
    g_audio.buffer[g_audio.buffered++] = (int16_t)mixed;
    if (g_audio.buffered == kFlushSamples) {
      Flush();
    }
    g_audio.rendered_ns += SampleNs();
  }
}

// A command to the timer chip. Bits 6 and 7 have the channel. If bits 4 and 5
// are 0, it asks for the present count, otherwise it sets the channel up
// again.
static void PitControl(uint8_t value) {
  PitChannel *pit = &g_audio.pit2;

  if ((value >> 6) != 2) {
    return;  // only channel 2 drives the speaker
  }
  if ((value & 0x30) == 0) {
    // Keeps the count as it is now, for the program to read. The wave runs
    // on. The driver sends this command before each change of pitch.
    pit->latch = PitCount(pit);
    pit->latched = 1;
    pit->read_high = 0;
    return;
  }
  // The wave stops, with the output on, until a new count comes.
  pit->loaded = 0;
  pit->output = 1;
  pit->write_high = 0;
  pit->read_high = 0;
  pit->latched = 0;
}

// Takes one byte of a new count, the low byte first.
static void PitWrite(uint8_t value) {
  PitChannel *pit = &g_audio.pit2;

  if (!pit->write_high) {
    pit->reload_low = value;
    pit->write_high = 1;
    return;
  }
  pit->reload = (uint16_t)(value << 8 | pit->reload_low);
  pit->write_high = 0;
  if (!pit->loaded) {
    pit->loaded = 1;
    PitStart(pit);
  }
}

// Returns one byte of the count, the low byte first.
static uint8_t PitRead(void) {
  PitChannel *pit = &g_audio.pit2;
  uint16_t count = pit->latched ? pit->latch : PitCount(pit);

  if (!pit->read_high) {
    pit->read_high = 1;
    return (uint8_t)count;
  }
  pit->read_high = 0;
  pit->latched = 0;
  return (uint8_t)(count >> 8);
}

// Takes a new byte for port 0x61. Opening the gate starts the wave from the
// beginning. With the gate closed the output stays on.
static void SpeakerControl(uint8_t value) {
  uint8_t rising = (value & 1) && !(g_audio.port61 & 1);

  g_audio.port61 = value;
  if (!(value & 1)) {
    g_audio.pit2.output = 1;
  } else if (rising) {
    PitStart(&g_audio.pit2);
  }
}

void AudioPortOut(uint16_t port, uint8_t value, uint64_t now_ns) {
  AudioAdvanceTo(now_ns);
  SpeakerAdvanceTo(now_ns);
  switch (port) {
    case 0x42:
      PitWrite(value);
      break;
    case 0x43:
      PitControl(value);
      break;
    case 0x61:
      SpeakerControl(value);
      break;
    case 0x388:
      if (AudioHasAdlib()) {
        Opl2WriteAddress(value);
      }
      break;
    case 0x389:
      if (AudioHasAdlib()) {
        Opl2WriteData(value, now_ns);
      }
      break;
    default:
      break;
  }
}

uint8_t AudioPortIn(uint16_t port, uint64_t now_ns) {
  AudioAdvanceTo(now_ns);
  SpeakerAdvanceTo(now_ns);
  switch (port) {
    case 0x42:
      return PitRead();
    case 0x61:
      // Bits 0..3 as they were written, and the timer's output in bit 5.
      return (uint8_t)((g_audio.port61 & 0x0f) |
                       (g_audio.pit2.output ? 0x20 : 0));
    case 0x388:
      return AudioHasAdlib() ? Opl2ReadStatus(now_ns) : 0xff;
    default:
      return 0xff;
  }
}
