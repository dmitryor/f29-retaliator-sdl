// m_sfx.c: The sound driver (m_sfx.h). In the original it is a program of its
// own, resource 0x0f, which the game loads into the region Seg8. This is a
// translation of its reconstructed assembly, sfx_driver_overlay.asm.
//
// It is two players that share little more than the way in:
//
//                music                            sound effects
//   plays        scores, on up to nine voices     cues, on two channels
//   heard on     an MT-32, else an AdLib,         the PC speaker
//                else not at all
//   moved on by  SfxTickVoices, 50 times a        SfxServiceCueTones, 500
//                second                           times a second
//
// The MT-32 is a synthesizer beside the PC, the AdLib a sound card. The PC of
// this port has an AdLib (i_audio.c) but no MT-32, so the MT-32 is looked for
// and never found.
//
// The words of the music:
//
//   Voice    One line of the music, which plays one note at a time. Voices 6
//            to 8 can play drums instead.
//   Patch    The sound of an instrument.
//   Pattern  A stretch of music for one voice: notes, their lengths, and
//            commands such as "change the patch".
//   Score    A whole piece: its tempo, and for every voice an order list,
//            which says which patterns to play one after another.
//   Tick     1/50 second. Loudness and the ends of notes go by ticks.
//   Beat     The unit that the lengths of notes are counted in. A tempo of n
//            gives 50 * n / 256 beats a second: about 8 at the usual 0x2a.
//
// The words of the sound effects:
//
//   Cue      One sound: a single tone whose pitch keeps moving.
//   Channel  A cue being played. There is one speaker, so channel 1 is heard
//            over channel 0.
//   Divisor  How the speaker is told a pitch: 1193182 / divisor is the tone
//            in Hz, so a larger divisor is a lower tone.
//   Ripple   A fast change of the pitch, one step every 2 ms.
//   Sweep    A slow one, one step every 10 ms.
//
// How the translation works:
//
// The driver runs on its loaded image. The voices, the channels, the tables
// that it fills and the cues, patches and scores are read and written in
// `g_image`, at the same offsets as in the original. Nothing of the image is
// repeated here.
//
// The original's functions pass values to each other in the registers and
// flags of the 8086: the voice in DI, a note in BL, "not found" in the carry
// flag. So the functions here work on a set of registers too, SfxCpu, which
// is new for every call from the game. BH is 0 at the start, and much of the
// code relies on that.
//
// The original often jumps to an address that it reads from a table in the
// image. Here SfxCall takes such an address to the function that stands for
// it, and SfxRunVoiceStream does so for the commands of a pattern.
//
// Some of the original's variables are numbers inside its own instructions
// (Smc_* in the assembly). They are fields of g_smc if only that instruction
// reads them, and stay in the image if others do too: enum SfxImage has both
// lists.

#include "m_sfx.h"

#include <stdint.h>

#include "i_ports.h"

// Where things are in the image.
enum SfxImage {
  kSfxNoteFreqTable = 0x088a,        // the pitches of 8 * 12 notes, filled
                                     // by SfxDeviceBackends
  kSfxOplFreqTemplate = 0x094a,      // the octave it is made from: for the
                                     // AdLib
  kSfxTandyFreqTemplate = 0x0962,    // for the sound chip of a Tandy
  kSfxOpcodeJumpTableBase = 0x08f8,  // words, one for each command. The
                                     // first is 0x41, so the table begins
                                     // 2 * 0x41 bytes later, at 0x097a.
  kSfxVoiceStateBase = 0x09b0,       // nine VoiceStates, then a 0
  kSfxTempoAcc = 0x0bbb,             // counts up by the tempo; overflow
                                     // starts a beat
  kSfxSlowdownAcc = 0x0bbc,          // the same for ticks to leave out

  // How the music player reaches the device in use. SfxInitDriver copies one
  // of the rows of kSfxHwVectorTemplates over this.
  kSfxHwDefaultPatch = 0x0bbd,     // not a function: the address of the
                                   // patch that a voice starts with
  kSfxHwSelectPatch = 0x0bbf,      // find a patch
  kSfxHwLoadPatch = 0x0bc1,        // give a voice the sound of a patch
  kSfxHwEndTick = 0x0bc3,          // the drums, once a tick
  kSfxHwSetVoiceVolume = 0x0bc5,   // set the volume of a voice
  kSfxHwSetEffectVolume = 0x0bc7,  // set the volume of an effect
  kSfxHwSetPitch = 0x0bc9,         // set the pitch of an effect
  kSfxHwStartNote = 0x0bcb,        // play a note
  kSfxHwStopNote = 0x0bcd,         // let go of a note
  kSfxHwSilenceChannel = 0x0bcf,   // silence a voice
  kSfxHwKeyOnTail = 0x0bd1,        // the last step of starting an effect
  kSfxHwVectorTable = 0x0bbd,      // the same: the start of the row
  kSfxHwVectorTemplates = 0x0bd3,  // a row for each of devices 0 to 5:
                                   // the 11 words above, and a byte for
                                   // how many voices effects may use

  // Words, one for each of the devices 0 to 5: 0 none, 2 Tandy or PCjr,
  // 4 AdLib, 5 MT-32. 1 and 3 are not used.
  kSfxHwShutdownTable = 0x045d,  // what to do when leaving a device
  kSfxHwProbeTable = 0x0469,     // how to look for a device

  kSfxMidiDrumSlots = 0x05f5,           // where MT-32 drums have their keys
  kSfxMt32SysexHeaderBytes = 0x068e,    // the start of the reverb message, up
                                        // to a 0xff
  kSfxMt32ReverbAddressBytes = 0x06ca,  // its next three bytes
  kAhDispatchTable = 0x0c5e,            // words, one for each command of the
                                        // game (AH)
  kSfxCueChanRec0 = 0x0e2a,             // the two channels, 0x19 bytes each;
                                        // the second is at 0x0e43
  kSfxCueChanPtrs = 0x0e5c,             // two words, their addresses
  kSfxCueActiveMask = 0x0e60,           // word; bit 0: channel 0 plays a cue,
                                        // bit 1: channel 1 does
  kSfxSoundEnabled = 0x0e62,            // 0 while the sound effects are muted
  kSfxUnusedByte = 0x0e63,              // not used

  // The sounds themselves.
  kSfxCueTable = 0x0e77,         // cue records, 24 bytes each
  kSfxOplPatchRecords = 0x115f,  // AdLib patches, 9 bytes each
  kSfxMidiPatchTable = 0x1237,   // MT-32 patches, 2 bytes each
  kSfxScoreTable = 0x134d,       // the scores (SfxPlayScore)
  kSfxKeyOnRecords = 0x1e9e,     // effects for a voice, 17 bytes each.
                                 // There are none.

  // Variables inside instructions that stay in the image.
  kSmcScorePlaying = 0x0148,   // 0xff while a score plays, else 0
  kSmcVoiceSlotMask = 0x01a8,  // the voices to skip: not in the score,
                               // or ended. Bits of kVsSlotBit.
  kSmcRhythmKeyBits = 0x01b0,  // word; low byte: drums to let go of,
                               // high byte: drums to strike
  kSmcDeviceBit = 0x01c8,      // 0x10 AdLib, 0x20 MT-32, 1 none
  kSmcMasterVolume = 0x0207,   // the volume of the music
  kSmcMaxVoiceIndex = 0x03fb,  // the last voice that effects may use

  // And those that g_smc has. These are where their first values come from.
  kSmcVoiceLimit = 0x013c,
  kSmcSlowdownStep = 0x014f,
  kSmcTempo = 0x0156,
  kSmcNoteBias = 0x0236,
  kSmcDeviceIndex = 0x0414,
  kSmcMidiDrumVolume = 0x05ca,
  kSmcRhythmReg = 0x0755,
  kSmcPitBase = 0x0884,
  kSmcSpeakerDivisor = 0x0d70
};

// The addresses of functions, as the tables in the image have them. The
// commands of a pattern (kAtOp...) are explained in SfxRunVoiceStream.
enum SfxCode {
  kAtIsScorePlaying = 0x0022,
  kAtReturnFF = 0x0026,
  kAtSetSlowdown = 0x0029,
  kAtSetMasterVolume = 0x002d,
  kAtPlayScore = 0x0049,
  kAtScoreLoaded = 0x00cc,
  kAtTickVoices = 0x00d1,
  kAtRunVoiceStream = 0x01b6,
  kAtOpSkipBytes = 0x01c0,
  kAtOpSkipIfDevice = 0x01c6,
  kAtVmFetch = 0x01d0,
  kAtOpNextPattern = 0x024e,
  kAtOpSetTempo = 0x0269,
  kAtOpSetNoteOffset = 0x026f,
  kAtOpSetNoteBias = 0x0275,
  kAtOpSlur = 0x027b,
  kAtOpTie = 0x0281,
  kAtOpSetReleaseStep = 0x0288,
  kAtOpClearReleaseStep = 0x028e,
  kAtOpSetMidiDrumVolume = 0x0293,
  kAtOpSetBeatDelay = 0x0299,
  kAtOpSetRepeatCount = 0x02b5,
  kAtOpRepeatTwice = 0x02be,
  kAtOpSetVoiceSlotMask = 0x02c7,
  kAtOpSetRhythmMode = 0x02cd,
  kAtSetRhythmMode = 0x02ce,
  kAtOpNop = 0x02ec,
  kAtOpSetKeyForce = 0x02ee,
  kAtOpSetLoudnessAndExtra = 0x02f4,
  kAtOpSetLoudnessStep = 0x02fd,
  kAtOpSetLoudness = 0x0303,
  kAtOpSetPatchAndLoudness = 0x030c,
  kAtOpSelectPatch = 0x0315,
  kAtOpJumpToSi = 0x032e,
  kAtOpRest = 0x0330,
  kAtOpEndVoice = 0x0335,
  kAtSilenceVoice = 0x0347,
  kAtResetAllVoices = 0x0356,
  kAtKeyOnVoice = 0x0384,
  kAtKeyOffVoice = 0x03c4,
  kAtQueryVoiceActive = 0x03d5,
  kAtSetVoicePitch = 0x03e0,
  kAtSetVoiceVolume = 0x03e7,
  kAtInitDriver = 0x040c,
  kAtDeviceBackends = 0x0475,
  kAtProbeNone = 0x049a,
  kAtShutdownNop0 = 0x04a2,
  kAtProbeFail1 = 0x04a3,
  kAtShutdownNop1 = 0x04a4,
  kAtProbeTandy = 0x04a5,
  kAtShutdownTandy = 0x04f6,
  kAtProbeFail3 = 0x04fd,
  kAtShutdownNop3 = 0x04fe,
  kAtProbeOpl2 = 0x04ff,
  kAtShutdownNop4 = 0x0539,
  kAtProbeMpu401 = 0x053a,
  kAtResetMpu = 0x0564,
  kAtHwStub = 0x059a,
  kAtMidiSetEffectVolume = 0x059b,
  kAtMidiSetVoiceVolume = 0x05a0,
  kAtMidiEndTick = 0x05be,
  kAtMidiSilenceChannel = 0x0601,
  kAtMidiStopNote = 0x0610,
  kAtMidiKeyOnTail = 0x0625,
  kAtMidiSelectPatch = 0x0626,
  kAtMidiLoadPatch = 0x0638,
  kAtMidiStartNote = 0x0657,
  kAtMidiSetPitch = 0x06f0,
  kAtOplSetEffectVolume = 0x06f6,
  kAtOplSetVoiceVolume = 0x071a,
  kAtOplEndTick = 0x0753,
  kAtOplSilenceChannel = 0x0768,
  kAtOplStopNote = 0x0771,
  kAtOplKeyOnTail = 0x077f,
  kAtOplSelectPatch = 0x0787,
  kAtOplLoadPatch = 0x0797,
  kAtOplStartNote = 0x081c,
  kAtOplSetPitch = 0x0822,
  kAtServiceCueTones = 0x0c8c,
  kAtSetChannelCue = 0x0c92,
  kAtStopAllCues = 0x0d0a,
  kAtEnableSound = 0x0d22,
  kAtGetChannelCue = 0x0e16,
  kAtSetUnusedByte = 0x0e26,
  kAtSetCueBeepPeriod = 0x0e64,
  kAtSetCueDivisor = 0x0e83
};

// What a voice is doing: the offsets of the fields. An offset whose name ends
// in Lo has a word. DI is the address of a voice in all of the music code.
//
// Starting a score clears everything from kVsLoudnessLo on.
enum VoiceState {
  // Which voice it is, and how it is doing.
  kVsSlotBit = 0x00,      // the voice's bit in kSmcVoiceSlotMask: 0x80 for
                          // voice 1 down to 1 for voice 8. Voice 0 has
                          // none, and the next 0 marks the end of the
                          // voices.
  kVsHwChannel = 0x01,    // the voice's number, 0 to 8, and its channel on
                          // the device
  kVsOpOffset = 0x02,     // AdLib: the channel's first operator, 0 to 0x12
  kVsCtrl = 0x03,         // 0x80: plays notes. Otherwise it plays drums,
                          // and these are their bits in AdLib register
                          // 0xbd.
  kVsFlags = 0x04,        // 0x80  an effect has the voice (SfxKeyOnVoice)
                          // 0x40  never set; some tests take it for 0x80
                          // 0x20  slur: do not let go before the next note
                          // 0x10  tie: hold the last note on
                          // 0x08  silent until the next note
  kVsPitchBaseLo = 0x08,  // an effect's pitch
  kVsPitchBaseHi = 0x09,  // its high byte
  kVsKeyReg = 0x0a,       // bit 7: a note is sounding. The rest is what
                          // lets it go: AdLib, the value of register 0xb0;
                          // MT-32, the number of the key.
  kVsVolume = 0x0b,       // an effect's volume, 0..255

  // What the score plays.
  kVsLoudnessLo = 0x0c,      // the loudness in 1/256
  kVsLoudnessHi = 0x0d,      // its high byte: the loudness, 0..255
  kVsLoudnessExtra = 0x0e,   // added to the loudness for the first operator of
                             // an AdLib channel, and for three MT-32 drums
  kVsKeyForce = 0x0f,        // MT-32: how hard keys are struck, 0..127
  kVsLoudnessStepLo = 0x10,  // added to kVsLoudnessLo at every tick
  kVsContSiLo = 0x12,        // where to read on in the pattern after this note
  kVsOrderListLo = 0x14,     // the order list: the addresses of patterns
  kVsOrderListHi = 0x15,     // its high byte
  kVsRepeatStartLo = 0x16,   // the start of the part that is being repeated
  kVsPatchLo = 0x18,         // the address of the patch, or for drums on the
                             // MT-32 the numbers of two keys
  kVsBeatDelay = 0x1a,       // how late the voice plays: 1 is on the beat, and
                             // each 1 more is a tick later
  kVsDelayLeft = 0x1b,       // ticks until the beat reaches this voice
  kVsNoteBeats = 0x1c,       // the length of the notes, in beats
  kVsReleaseStep = 0x1d,     // how soon a note is let go: after 255 / this
                             // ticks. 0 holds it until the next note.
  kVsBeatsLeft = 0x1e,       // beats left of this note
  kVsReleaseAcc = 0x1f,      // counts up by kVsReleaseStep; overflow lets go
  kVsNoteIndex = 0x20,       // the note as the pattern has it: 0x80 + its
                             // number
  kVsNoteOffset = 0x21,      // semitones to transpose this voice by
  kVsOrderCount = 0x22,      // how many patterns the order list has
  kVsOrderRestart = 0x23,    // the one to go back to after the last
  kVsOrderIndex = 0x24,      // the one being played
  kVsRepeatsLeft = 0x25,     // times the repeated part is still to be played

  // What an effect plays. From kVsSlideIncLo to kVsResetTicksLeft it is copied
  // from the effect's record.
  kVsEffectPatchLo = 0x26,  // its patch
  kVsSlideIncLo = 0x28,     // added to kVsSlideAccLo at every tick
  kVsSlideAccLo = 0x2a,     // what goes on top of the pitch
  kVsSlideResetLo = 0x2c,   // what that is put back to every so often
  kVsSlideRateALo = 0x2e,   // a second change of it: one of these two words
                            // at a time, as kVsRatePattern says
  kVsSlideRateBLo = 0x30,
  kVsRatePattern = 0x32,      // eight steps of the second change, one bit each:
                              // 1 kVsSlideRateALo, 0 kVsSlideRateBLo
  kVsKeyPattern = 0x33,       // the rhythm of the note, one bit a tick: 0 on,
                              // 1 off
  kVsEffectTicksLeft = 0x34,  // ticks left, 0 = until SfxKeyOffVoice
  kVsResetTicks = 0x35,       // ticks between the resets, 0 = none
  kVsRateStepSpeed = 0x36,    // how often the second change steps: 0xff every
                              // tick, else this many ticks in 256
  kVsResetTicksLeft = 0x37,   // ticks to the next reset
  kVsRateStepAcc = 0x39,      // counts up by kVsRateStepSpeed; overflow is a
                              // step
  kVoiceStateSize = 0x3a
};

// One sound effect, at kSfxCueTable + 24 * cue: the offsets of the fields.
// Those marked W have a word. Nothing writes to it.
//
// The sweep moves the tone up or down slowly. The ripple moves it five times
// as often, fast enough to make a buzz, or with growing steps and a mask, a
// noise. Both go back and forth between a phase A and a phase B. Each has an
// 8-bit clock, and changes phase when that overflows.
enum CueRecord {
  kCrLength = 0x00,         // W bits 0-9    length in 10 ms steps, 0 = endless
                            //   bits 10-13  repeats after the first, 15 = for
                            //               ever
                            //   bit 14      each repeat starts from the first
                            //               divisor again
                            //   bit 15      silent in phase B of the sweep
  kCrRipple = 0x02,         // W the ripple's first value
  kCrRippleRate = 0x04,     // added to the ripple's clock every 10 ms, 0 = 256
  kCrRippleStepA = 0x05,    // W added to the ripple every 2 ms in phase A
  kCrRippleStepB = 0x07,    // W and in phase B
  kCrDivisor = 0x09,        // W the first divisor
  kCrSweepRate = 0x0b,      // added to the sweep's clock every 10 ms, 0 = 256,
                            // so a phase lasts 2560 / this ms
  kCrSweepStepA = 0x0c,     // W added to the divisor every 10 ms in phase A
  kCrSweepStepB = 0x0e,     // W and in phase B
  kCrRippleRateInc = 0x10,  // added to the rate of the ripple's clock when its
                            // phase changes
  kCrRippleGrowA = 0x11,    // W added to the ripple's step every 2 ms in phase
                            //   A
  kCrRippleGrowB = 0x13,    // W and in phase B
  kCrSweepRateInc = 0x15,   // added to the rate of the sweep's clock when its
                            // phase changes
  kCrRippleMask = 0x16      // W the bits of the ripple that are kept
};

// A cue that is being played, in one of the two channels at kSfxCueChanRec0.
// SfxSeedCueChannel fills kCcStepsLeft to kCcRippleStepB one after another,
// all but kCcSweepRate.
enum CueChannel {
  kCcMaskBit = 0x00,      // W the channel's bit in kSfxCueActiveMask, 1 or 2
  kCcCueId = 0x02,        // the cue being played, 0 = none
  kCcStepsLeft = 0x04,    // W 10 ms steps left, 0 = endless
  kCcRipple = 0x06,       // W the ripple, which is added to the divisor
  kCcRipplePhase = 0x08,  // kCrRippleGrowA or kCrRippleGrowB
  kCcSweepPhase = 0x09,   // kCrSweepStepA or kCrSweepStepB
  kCcRippleClock = 0x0a,  // overflow changes the phase of the ripple
  kCcSweepClock = 0x0b,   // the same for the sweep
  kCcRippleRate = 0x0c,   // the rate of the ripple's clock, less 1
  kCcSweepRate = 0x0d,    // that of the sweep's
  kCcRippleStepA = 0x0e,  // W the step of the ripple in phase A
  kCcRippleStepB = 0x10,  // W and in phase B
  kCcDivisor = 0x12,      // W the divisor, without the ripple
  kCcStepDivider = 0x14,  // calls to the next 10 ms step, 5 to 1
  kCcRepeats = 0x15,      // 4 * the repeats left, + 0 to 3 without meaning; 60
                          // and up is for ever
  kCcRecordPtr = 0x16,    // W the address of the cue record
  kCcMutePhase = 0x18,    // the kCcSweepPhase that is silent, 0 = none
  kCueChannelSize = 0x19
};

// A cue is silent by means of a tone that is too high to hear: 149 kHz.
enum {
  kSfxSilentDivisor = 8
};

enum SfxPort {
  kPortPitCounter2 = 0x42,  // timer channel 2, which makes the tone of the
                            // speaker
  kPortPitControl = 0x43,   // and the commands for it
  kPortSpeakerGate = 0x61,  // bit 0 lets timer channel 2 run, bit 1 connects
                            // the speaker to it
  kPortMpuData = 0x330,     // MPU-401, the interface for the MT-32
  kPortMpuStatus = 0x331,   // read: 0x40 clear, takes a byte; 0x80 clear, has
                            // one for us. Write: a command.
  kPortOplIndex = 0x388,    // the AdLib: the number of a register, or read,
                            // its status. The value goes to the next port.
  kPortTandyPage = 0x3df    // PCjr: which part of memory is shown
};

// The registers of the 8086, in which the functions here take and return
// their values. cf is the carry flag, set only where a caller looks at it.
typedef struct SfxCpu {
  uint16_t ax, bx, cx, dx, si, di, bp;
  uint8_t cf;
} SfxCpu;

// The halves of the registers. They need a SfxCpu named `c`.
#define AL ((uint8_t)c->ax)
#define AH ((uint8_t)(c->ax >> 8))
#define BL ((uint8_t)c->bx)
#define BH ((uint8_t)(c->bx >> 8))
#define CL ((uint8_t)c->cx)
#define CH ((uint8_t)(c->cx >> 8))
#define DL ((uint8_t)c->dx)
#define DH ((uint8_t)(c->dx >> 8))
#define SetAl(v) SetLow(&c->ax, (uint8_t)(v))
#define SetAh(v) SetHigh(&c->ax, (uint8_t)(v))
#define SetBl(v) SetLow(&c->bx, (uint8_t)(v))
#define SetBh(v) SetHigh(&c->bx, (uint8_t)(v))
#define SetCl(v) SetLow(&c->cx, (uint8_t)(v))
#define SetCh(v) SetHigh(&c->cx, (uint8_t)(v))
#define SetDl(v) SetLow(&c->dx, (uint8_t)(v))
#define SetDh(v) SetHigh(&c->dx, (uint8_t)(v))

static inline void SetLow(uint16_t *reg, uint8_t value) {
  *reg = (uint16_t)((*reg & 0xff00) | value);
}

static inline void SetHigh(uint16_t *reg, uint8_t value) {
  *reg = (uint16_t)((*reg & 0x00ff) | value << 8);
}

// The image that SfxDriverInstall was given. All offsets count from its start.
static uint8_t *g_image;

static inline uint8_t Rb(uint16_t offset) {
  return g_image[offset];
}

static inline void Wb(uint16_t offset, uint8_t value) {
  g_image[offset] = value;
}

static inline uint16_t Rw(uint16_t offset) {
  return (uint16_t)(g_image[offset] | g_image[(uint16_t)(offset + 1)] << 8);
}

static inline void Ww(uint16_t offset, uint16_t value) {
  g_image[offset] = (uint8_t)value;
  g_image[(uint16_t)(offset + 1)] = (uint8_t)(value >> 8);
}

// The 8086 instructions of the same names. Lods reads AL or AX at SI, Stos
// writes it at DI, Movs copies a word from SI to DI. Each moves on to the next
// byte or word. Cbw widens AL to AX with its sign.
static inline void Lodsb(SfxCpu *c) {
  SetAl(Rb(c->si++));
}

static inline void Lodsw(SfxCpu *c) {
  c->ax = Rw(c->si);
  c->si += 2;
}

static inline void Stosb(SfxCpu *c) {
  Wb(c->di++, AL);
}

static inline void Stosw(SfxCpu *c) {
  Ww(c->di, c->ax);
  c->di += 2;
}

static inline void Movsw(SfxCpu *c) {
  Ww(c->di, Rw(c->si));
  c->si += 2;
  c->di += 2;
}

static inline void Cbw(SfxCpu *c) {
  c->ax = (uint16_t)(int16_t)(int8_t)AL;
}

static inline void InAl(SfxCpu *c, uint16_t port) {
  SetAl(PortIn(port));
}

static inline void OutAl(SfxCpu *c, uint16_t port) {
  PortOut(port, AL);
}

// The variables that the original keeps inside instructions and reads nowhere
// else. SfxDriverInstall takes their first values from the image.
static struct {
  uint8_t voice_limit;       // how many voices effects may use (013c)
  uint8_t slowdown_step;     // ticks to leave out of every 256 (014f)
  uint8_t tempo;             // the tempo: ticks of 256 that start a beat (0156)
  uint8_t note_bias;         // semitones to transpose all voices by, but not
                             // the drums (0236)
  uint16_t device_index;     // the device in use, 0 to 5. Only its low byte is
                             // ever written. (0414)
  uint8_t midi_drum_volume;  // the volume of the MT-32 drums (05ca)
  uint8_t rhythm_reg;        // what AdLib register 0xbd has (0755)
  uint16_t pit_base;         // where the stopwatch starts: always 0 (0884)
  uint16_t speaker_divisor;  // the divisor the speaker has (0d70)
} g_smc;

static void SfxCall(SfxCpu *c, uint16_t target);
static void SfxRunVoiceStream(SfxCpu *c, uint16_t pc);
static void SfxResetAllVoices(SfxCpu *c);
static void SfxSilenceVoice(SfxCpu *c);
static void SfxSendMt32Reverb(SfxCpu *c);
static void SfxEnableSpeaker(SfxCpu *c);

// Calls the function of the device in use whose address is at `vector`, one of
// kSfxHw...
static inline void SfxCallVector(SfxCpu *c, uint16_t vector) {
  SfxCall(c, Rw(vector));
}

static uint32_t SfxDriverRetfGuard(uint16_t ax, uint16_t dx);
static uint32_t DriverEntry(uint16_t ax, uint16_t dx);

SfxDriverEntry *g_sfx_driver_far_ptr = SfxDriverRetfGuard;

uint32_t Sfx(uint16_t command) {
  return g_sfx_driver_far_ptr(command, 0);
}

// Does nothing and leaves AX and DX as they are. (SfxDriverRetfGuard, fc28.)
static uint32_t SfxDriverRetfGuard(uint16_t ax, uint16_t dx) {
  return ((uint32_t)dx << 16) | ax;
}

// The variables that are not kept in the image (enum SfxImage) start with the
// values they have there.
void SfxDriverInstall(uint8_t *image) {
  g_image = image;
  g_smc.voice_limit = Rb(kSmcVoiceLimit);
  g_smc.slowdown_step = Rb(kSmcSlowdownStep);
  g_smc.tempo = Rb(kSmcTempo);
  g_smc.note_bias = Rb(kSmcNoteBias);
  g_smc.device_index = Rw(kSmcDeviceIndex);
  g_smc.midi_drum_volume = Rb(kSmcMidiDrumVolume);
  g_smc.rhythm_reg = Rb(kSmcRhythmReg);
  g_smc.pit_base = Rw(kSmcPitBase);
  g_smc.speaker_divisor = Rw(kSmcSpeakerDivisor);
  g_sfx_driver_far_ptr = DriverEntry;
}

// asm: DriverEntry 0000..0022
// The way in for the game: calls the function whose number is in the high
// byte of AX. Nothing checks the number.
//
// port-only: the caller's CX, SI, DI and BP, which the per-voice functions
//   0x07..0x0b read for their voice in CL, cannot pass through this
//   two-word entry and read 0 here. No game call reaches those functions;
//   every one it makes sets the registers it reads.
static uint32_t DriverEntry(uint16_t ax, uint16_t dx) {
  SfxCpu cpu = {0};
  SfxCpu *c = &cpu;

  c->ax = ax;
  c->dx = dx;
  c->bx = (uint8_t)(AH << 1);
  SfxCall(c, Rw(kAhDispatchTable + c->bx));
  return (uint32_t)c->dx << 16 | c->ax;
}

// asm: SfxIsScorePlaying 0022..0026
// Returns 0xff in AL while a score plays, else 0. The game never asks.
static void SfxIsScorePlaying(SfxCpu *c) {
  SetAl(Rb(kSmcScorePlaying));
}

// asm: SfxReturnFF 0026..0029
// Not used: no table lists it.
static void SfxReturnFF(SfxCpu *c) {
  SetAl(0xff);
}

// asm: SfxSetSlowdown 0029..002d
// Slows the music down, by leaving out AL of every 256 ticks. The game never
// asks for it.
static void SfxSetSlowdown(SfxCpu *c) {
  g_smc.slowdown_step = AL;
}

// asm: SfxSetMasterVolume 002d..0049
// Sets how loud the music is, AL = 0..255. Notes that are sounding change at
// once, except the silent ones and those of an effect. Later ones follow.
//
// The original keeps interrupts off meanwhile, so that a tick cannot come
// between the two writes that set a register of the AdLib.
static void SfxSetMasterVolume(SfxCpu *c) {
  Wb(kSmcMasterVolume, AL);
  SetCl(AL);
  c->di = kSfxVoiceStateBase;
  do {
    if ((Rb(c->di + kVsFlags) & 0x88) == 0) {
      SfxCallVector(c, kSfxHwSetVoiceVolume);
    }
    c->di += kVoiceStateSize;
  } while (Rb(c->di + kVsSlotBit) != 0);
}

// asm: SfxPlayScore 0049..00d1
// Starts score AL (enum SfxScore). Any score that is playing stops.
//
// The scores lie one behind the other. Each is a byte for the tempo, then four
// bytes for each voice, and 0xff at the end. The four are how many patterns
// the voice's order list has, which one to go back to after the last, and the
// address of the list.
static void SfxPlayScore(SfxCpu *c) {
  uint16_t score;

  c->bx = kSfxScoreTable;
  SetDh(0xff);
  // Skip the scores before this one.
  for (;;) {
    SetAl(AL - 1);
    if ((AL & 0x80) != 0) {
      break;
    }
    c->bx++;
    do {
      c->bx += 4;
    } while (Rb(c->bx) != DH);
    c->bx++;
  }
  score = c->bx;
  SfxResetAllVoices(c);
  if ((Rb(kSmcDeviceBit) & 0x20) != 0) {
    SfxSendMt32Reverb(c);
  }
  c->bx = score;
  c->di = kSfxVoiceStateBase;
  SetAl(0);
  do {  // clear every voice from kVsLoudnessLo on
    c->cx = kVoiceStateSize - kVsLoudnessLo;
    c->di += kVsLoudnessLo;
    for (; c->cx != 0; --c->cx) {
      Stosb(c);
    }
  } while (Rb(c->di + kVsSlotBit) != AL);
  c->di = kSfxVoiceStateBase;
  g_smc.note_bias = AL;
  Wb(kSfxTempoAcc, 0xff);  // so the first tick starts a beat
  g_smc.midi_drum_volume = 0xff;
  SetAl(Rb(c->bx));
  c->bx++;
  g_smc.tempo = AL;
  // Each voice of the score takes one bit off CL, and what is left are the
  // voices to skip. Voice 0 takes the ninth bit, as it is never skipped.
  c->cx = 0x01ff;
  do {
    c->ax = Rw(c->bx);
    c->bx += 2;
    Ww(c->di + kVsOrderCount, c->ax);  // and kVsOrderRestart
    c->ax = c->bx;
    c->bx = Rw(c->bx);
    Wb(c->di + kVsLoudnessHi, 0xc0);  // loudness 192
    Ww(c->di + kVsOrderListLo, c->bx);
    c->bx = Rw(c->bx);
    Ww(c->di + kVsContSiLo, c->bx);  // the first pattern
    c->ax += 2;
    c->bx = c->ax;
    // Both 1: the first note is read on the first beat.
    Wb(c->di + kVsBeatsLeft, Rb(c->di + kVsBeatsLeft) + 1);
    Wb(c->di + kVsBeatDelay, Rb(c->di + kVsBeatDelay) + 1);
    c->cx >>= 1;
    c->di += kVoiceStateSize;
  } while (Rb(c->bx) != 0xff);
  Wb(kSmcVoiceSlotMask, CL);
  // A score starts with the drums on. That is a command of the patterns, so
  // the score reader does it, and then goes to kAtScoreLoaded.
  SetAl(0x20);
  c->bp = kAtScoreLoaded;
  SfxRunVoiceStream(c, kAtSetRhythmMode);
}

// asm: SfxTickVoices 00d1..01b6
// Moves the music on by one tick.
static void SfxTickVoices(SfxCpu *c) {
  uint8_t value;
  uint16_t sum;

  // First the voices that an effect has borrowed from the score. The game has
  // no such effects, so for it this loop does nothing.
  c->di = kSfxVoiceStateBase;
  do {
    if ((Rb(c->di + kVsFlags) & 0xc0) == 0) {
      goto next;
    }
    value = Rb(c->di + kVsEffectTicksLeft);
    if (value != 0) {
      Wb(c->di + kVsEffectTicksLeft, --value);
      if (value == 0) {
        // The effect is over. The voice gets its patch back, and is silent
        // until the next note of the score.
        Wb(c->di + kVsFlags, Rb(c->di + kVsFlags) & 0x3f);
        c->si = Rw(c->di + kVsPatchLo);
        SfxCallVector(c, kSfxHwLoadPatch);
        SfxSilenceVoice(c);
        goto next;
      }
    }
    // Bend the pitch. DX is what goes on top of kVsPitchBaseLo.
    c->dx = (uint16_t)(Rw(c->di + kVsSlideAccLo) + Rw(c->di + kVsSlideIncLo));
    c->ax = Rw(c->di + kVsResetTicks);  // AH = kVsRateStepSpeed
    // The second change of the pitch. 0xff counts as 256, so it steps at
    // every tick.
    sum = (uint16_t)(Rb(c->di + kVsRateStepAcc) + AH + (AH == 0xff));
    Wb(c->di + kVsRateStepAcc, (uint8_t)sum);
    if (sum > 0xff) {
      value = Rb(c->di + kVsRatePattern);
      Wb(c->di + kVsRatePattern, (uint8_t)(value >> 1 | value << 7));
      c->cx =
          Rw(c->di + ((value & 1) != 0 ? kVsSlideRateALo : kVsSlideRateBLo));
      c->dx += c->cx;
    }
    // Every so often, put the pitch back.
    value = (uint8_t)(Rb(c->di + kVsResetTicksLeft) - 1);
    Wb(c->di + kVsResetTicksLeft, value);
    if (value == 0) {
      Wb(c->di + kVsResetTicksLeft, AL);
      if (AL != 0) {
        c->dx = Rw(c->di + kVsSlideResetLo);
      }
    }

    c->ax = c->dx;
    Ww(c->di + kVsSlideAccLo, c->ax);
    value = Rb(c->di + kVsKeyPattern);
    Wb(c->di + kVsKeyPattern, (uint8_t)(value >> 1 | value << 7));
    SetCl((value & 1) != 0 ? 0x00 : 0xa0);  // key up, key down
    c->ax += Rw(c->di + kVsPitchBaseLo);
    SfxCallVector(c, kSfxHwSetPitch);
  next:
    c->di += kVoiceStateSize;
  } while (Rb(c->di + kVsHwChannel) < g_smc.voice_limit);

  // Then the score.
  c->di = kSfxVoiceStateBase;
  c->ax = 0;
  Ww(kSmcRhythmKeyBits, c->ax);
  if (Rb(kSmcScorePlaying) == AL) {  // none is playing
    return;
  }
  sum = (uint16_t)(Rb(kSfxSlowdownAcc) + g_smc.slowdown_step);
  Wb(kSfxSlowdownAcc, (uint8_t)sum);
  if (sum > 0xff) {  // leave this tick out
    goto tick_tail;
  }
  sum = (uint16_t)(Rb(kSfxTempoAcc) + g_smc.tempo);
  Wb(kSfxTempoAcc, (uint8_t)sum);
  SetBh(AH);
  c->bp = kAtVmFetch;
  if (sum > 0xff) {  // a new beat: set every voice's delay
    c->cx = 9;
    c->si = c->di + kVsBeatDelay;
    do {
      Lodsb(c);
      Wb(c->si, AL);
      c->si += kVoiceStateSize - 1;
    } while (--c->cx != 0);
  }
  do {
    value = (uint8_t)(Rb(c->di + kVsDelayLeft) - 1);
    Wb(c->di + kVsDelayLeft, value);
    if (value == 0) {
      value = (uint8_t)(Rb(c->di + kVsBeatsLeft) - 1);
      Wb(c->di + kVsBeatsLeft, value);
      if (value == 0) {  // the note is over
        c->si = Rw(c->di + kVsContSiLo);
        SfxRunVoiceStream(c, c->bp);
        goto score_next;
      }
    }
    // Let go of the note when its time is up. Drums wait for the end of the
    // tick.
    SetAl(Rb(c->di + kVsReleaseStep));
    sum = (uint16_t)(Rb(c->di + kVsReleaseAcc) + AL);
    Wb(c->di + kVsReleaseAcc, (uint8_t)sum);
    if (sum > 0xff) {
      SetAl(Rb(c->di + kVsCtrl));
      if ((AL & 0x80) == 0) {
        Wb(kSmcRhythmKeyBits, Rb(kSmcRhythmKeyBits) | AL);
      } else if ((Rb(c->di + kVsFlags) & 0xc0) == 0) {
        SfxCallVector(c, kSfxHwStopNote);
      }
    }
    // Louder or softer, from the next note on.
    c->ax = Rw(c->di + kVsLoudnessStepLo);
    Ww(c->di + kVsLoudnessLo, (uint16_t)(Rw(c->di + kVsLoudnessLo) + c->ax));
  score_next:
    do {  // skip the voices that the score does not use, or that have ended
      c->di += kVoiceStateSize;
      SetAl(Rb(c->di + kVsSlotBit));
    } while ((AL & Rb(kSmcVoiceSlotMask)) != 0);
  } while (AL != 0);
tick_tail:
  c->cx = Rw(kSmcRhythmKeyBits);
  SfxCallVector(c, kSfxHwEndTick);
}

// asm: SfxRunVoiceStream @@NextLength 01e7..024e
// Plays the note that the pattern has reached, or with a tie, holds the last
// one on. It lasts as many beats as kVsNoteBeats says.
static void SfxKeyStart(SfxCpu *c) {
  Ww(c->di + kVsContSiLo, c->si);
  c->ax = Rw(c->di + kVsNoteBeats);
  Ww(c->di + kVsBeatsLeft, c->ax);  // and kVsReleaseAcc = kVsReleaseStep
  // Let go of the last note, unless a slur or a tie joins this one to it.
  if ((Rb(c->di + kVsKeyReg) & 0x80) != 0 &&
      (Rb(c->di + kVsFlags) & 0xf0) == 0) {
    SfxCallVector(c, kSfxHwStopNote);
  }
  if ((Rb(c->di + kVsFlags) & 0x80) == 0) {
    SetCl(Rb(kSmcMasterVolume));
    SfxCallVector(c, kSfxHwSetVoiceVolume);
  }
  SetCl(0xa0);  // AdLib: key down, and a note is sounding
  SetBl(Rb(c->di + kVsNoteIndex));
  SetAl(Rb(c->di + kVsCtrl));
  if ((AL & 0x80) == 0) {
    // Drums. Voice 6 has the bass drum alone. Voices 7 and 8 have two each,
    // and the low bits of the note say which to strike: bit 0 the snare drum
    // or the cymbal, bit 1 the hi-hat or the tom-tom. Without these bits, the
    // note is the pitch of the drum on an AdLib.
    uint8_t ones = AL;

    SetCl(BH);  // key up, as register 0xbd strikes the drums
    ones ^= ones >> 4;
    ones ^= ones >> 2;
    ones ^= ones >> 1;
    if ((ones & 1) == 0) {  // an even number of drums: two
      uint8_t carry = BL & 1;

      SetBl(BL >> 1);
      if (!carry) {
        SetAl(AL & 0x05);  // not the snare drum, not the cymbal
      }
      carry = BL & 1;
      SetBl(BL >> 1);
      if (!carry) {
        SetAl(AL & 0x0a);  // not the hi-hat, not the tom-tom
      }
      SetBl(BL << 2);
    }
    SetAh(AL);  // let go of them first (AL), then strike them (AH)
    Ww(kSmcRhythmKeyBits, Rw(kSmcRhythmKeyBits) | c->ax);
  } else {
    SetBl(BL + g_smc.note_bias);
  }
  // Slur, tie and silence have done their work.
  SetAl(Rb(c->di + kVsFlags));
  Wb(c->di + kVsFlags, Rb(c->di + kVsFlags) & 0xc7);
  if ((AL & 0xd0) != 0) {  // a tie, or an effect has the voice
    return;
  }
  Wb(c->di + kVsReleaseAcc, 1);
  SetBl(BL + Rb(c->di + kVsNoteOffset));
  SfxCallVector(c, kSfxHwStartNote);
}

// asm: SfxRunVoiceStream 01b6..0356
// asm: SfxScoreLoaded 00cc..00d1
// Reads a voice's music up to its next note, and plays that.
//
// A pattern is a string of bytes:
//
//   0x00..0x40  how long the notes from here on last, in beats; 0 is 256
//   0x41..0x5b  a command; its parameters follow it (see the cases below)
//   0x80..0xdf  a note: 0x80 + its number. 60 is middle C, and 61 the semitone
//               above it.
//
// For example, 0x47, 4, 0xbc, 0xc0, 0x41, 0x49, 0x42 plays middle C, the E
// above it and a rest, 4 beats each, then all of that again, and goes on to
// the next pattern.
//
// Reading stops at a note, a tie, a rest or the end of the voice, and goes on
// from there when its time is up. After any other command it goes to `c->bp`.
// In a tick that is kAtVmFetch, which reads the next byte. SfxPlayScore
// borrows one command, and has kAtScoreLoaded there.
//
// In: SI = the next byte, DI = the voice, BH = 0, `pc` = where to start.
//
// gap 032e SfxOpJumpToSi (command 0x58) jumps into the score bytes as code,
//   and 029f..02b5 is a fragment nothing reaches; neither is executed by any
//   score or cue on any device. A transfer to an offset that is not one of
//   the translated entry points returns, as a ret would.
static void SfxRunVoiceStream(SfxCpu *c, uint16_t pc) {
  for (;;) {
    switch (pc) {
      case kAtRunVoiceStream: {  // 0x49: the end of what is repeated
        uint8_t count = (uint8_t)(Rb(c->di + kVsRepeatsLeft) - 1);

        Wb(c->di + kVsRepeatsLeft, count);
        if (count == 0) {  // played often enough
          pc = kAtVmFetch;
          break;
        }
        c->si = Rw(c->di + kVsRepeatStartLo);
        pc = c->bp;
        break;
      }
      case kAtOpSkipBytes:  // 0x5a n: skip n bytes, or back if negative
        Lodsb(c);
        Cbw(c);
        c->si += c->ax;
        pc = c->bp;
        break;
      case kAtOpSkipIfDevice:
        // 0x59 d, n: skip n bytes if the device in use is one of d (the bits
        // of kSmcDeviceBit). It lets a score hold two arrangements, so an
        // MT-32 does not always play what an AdLib plays.
        Lodsw(c);
        SetAl(AL & Rb(kSmcDeviceBit));
        if (AL != 0) {
          SetAl(AH);
          Cbw(c);
          c->si += c->ax;
        }
        pc = kAtVmFetch;
        break;
      case kAtVmFetch:
        Lodsb(c);
        if ((int8_t)AL >= 0x41) {  // a command; signed, so not a note
          SetBl(AL << 1);
          pc = Rw(kSfxOpcodeJumpTableBase + c->bx);
        } else if (AL < 0x41) {  // a length
          Wb(c->di + kVsNoteBeats, AL);
          pc = c->bp;
        } else {  // a note
          Wb(c->di + kVsNoteIndex, AL);
          SfxKeyStart(c);
          return;
        }
        break;
      case kAtOpNextPattern:  // 0x42: go on to the next pattern
        SetAl(Rb(c->di + kVsOrderIndex));
        c->ax++;
        c->si = Rw(c->di + kVsOrderListLo);
        if (AL == Rb(c->di + kVsOrderCount)) {
          SetAl(Rb(c->di + kVsOrderRestart));
        }
        Wb(c->di + kVsOrderIndex, AL);
        Cbw(c);
        c->ax <<= 1;
        c->si += c->ax;
        c->si = Rw(c->si);
        pc = c->bp;
        break;
      case kAtOpSetTempo:  // 0x46 n: set the tempo
        Lodsb(c);
        g_smc.tempo = AL;
        pc = c->bp;
        break;
      case kAtOpSetNoteOffset:
        // 0x44 n: transpose this voice by n semitones, down if negative.
        Lodsb(c);
        Wb(c->di + kVsNoteOffset, AL);
        pc = c->bp;
        break;
      case kAtOpSetNoteBias:  // 0x45 n: transpose all voices but the drums
        Lodsb(c);
        g_smc.note_bias = AL;
        pc = c->bp;
        break;
      case kAtOpSlur:  // 0x53: slur into the next note
        Wb(c->di + kVsFlags, Rb(c->di + kVsFlags) | 0x20);
        pc = c->bp;
        break;
      case kAtOpTie:  // 0x54: tie, hold the last note for another length
        Wb(c->di + kVsFlags, Rb(c->di + kVsFlags) | 0x10);
        SfxKeyStart(c);
        return;
      case kAtOpSetReleaseStep:  // 0x4a n: let go of notes after 255 / n ticks
        Lodsb(c);
        Wb(c->di + kVsReleaseStep, AL);
        pc = c->bp;
        break;
      case kAtOpClearReleaseStep:  // 0x4b: hold notes until the next
        Wb(c->di + kVsReleaseStep, BH);
        pc = c->bp;
        break;
      case kAtOpSetMidiDrumVolume:  // 0x5b n: MT-32: the volume of the drums
        Lodsb(c);
        g_smc.midi_drum_volume = AL;
        pc = c->bp;
        break;
      case kAtOpSetBeatDelay:  // 0x55 n: play n - 1 ticks after the beat
        Lodsb(c);
        Wb(c->di + kVsBeatDelay, AL);
        pc = c->bp;
        break;
      case kAtOpSetRepeatCount:  // 0x48 n: play up to 0x49 n times
        Lodsb(c);
        Wb(c->di + kVsRepeatsLeft, AL);
        Ww(c->di + kVsRepeatStartLo, c->si);
        pc = c->bp;
        break;
      case kAtOpRepeatTwice:  // 0x47: play up to 0x49 twice
        Wb(c->di + kVsRepeatsLeft, 2);
        Ww(c->di + kVsRepeatStartLo, c->si);
        pc = c->bp;
        break;
      case kAtOpSetVoiceSlotMask:  // 0x4d n: set which voices to skip
        Lodsb(c);
        Wb(kSmcVoiceSlotMask, AL);
        pc = c->bp;
        break;
      case kAtOpSetRhythmMode:  // 0x51 n: drums on (0x20) or off (0)
        Lodsb(c);
        // fall through
      case kAtSetRhythmMode:
        // Voice 6 gets the bass drum (0x10), voice 7 the snare drum and the
        // hi-hat (0x08 and 0x01), voice 8 the tom-tom and the cymbal (0x04 and
        // 0x02). With the drums off, all three play notes (0x80).
        g_smc.rhythm_reg = AL;
        if ((AL & 0x20) != 0) {
          c->dx = 0x0609;
          SetAl(0x10);
        } else {
          c->dx = 0x8080;
          SetAl(DL);
        }
        Wb(kSfxVoiceStateBase + 6 * kVoiceStateSize + kVsCtrl, AL);
        Wb(kSfxVoiceStateBase + 7 * kVoiceStateSize + kVsCtrl, DL);
        Wb(kSfxVoiceStateBase + 8 * kVoiceStateSize + kVsCtrl, DH);
        pc = c->bp;
        break;
      case kAtOpNop:  // 0x57: nothing
        pc = c->bp;
        break;
      case kAtOpSetKeyForce:  // 0x56 n: MT-32: strike keys with force n
        Lodsb(c);
        Wb(c->di + kVsKeyForce, AL);
        pc = c->bp;
        break;
      case kAtOpSetLoudnessAndExtra:
        // 0x52 v, x: set the loudness and kVsLoudnessExtra.
        Lodsw(c);
        Wb(c->di + kVsLoudnessLo, BH);
        Ww(c->di + kVsLoudnessHi, c->ax);  // and kVsLoudnessExtra
        pc = c->bp;
        break;
      case kAtOpSetLoudnessStep:
        // 0x50 word: add word / 256 to the loudness at every tick.
        Lodsw(c);
        Ww(c->di + kVsLoudnessStepLo, c->ax);
        pc = c->bp;
        break;
      case kAtOpSetLoudness:  // 0x4e v: set the loudness
        Lodsb(c);
        Wb(c->di + kVsLoudnessLo, BH);
        Wb(c->di + kVsLoudnessHi, AL);
        pc = c->bp;
        break;
      case kAtOpSetPatchAndLoudness:
        // 0x4f p, v: change to patch p and set the loudness.
      case kAtOpSelectPatch: {  // 0x4c p: change to patch p
        uint16_t stream;

        if (pc == kAtOpSetPatchAndLoudness) {
          Lodsw(c);
          Wb(c->di + kVsLoudnessLo, BH);
          Wb(c->di + kVsLoudnessHi, AH);
        } else {
          Lodsb(c);
        }
        stream = c->si;
        SfxCallVector(c, kSfxHwSelectPatch);
        Ww(c->di + kVsPatchLo, c->si);
        // If an effect has the voice, it loads this patch when it is over.
        if ((Rb(c->di + kVsFlags) & 0xc0) == 0) {
          SfxCallVector(c, kSfxHwLoadPatch);
          Wb(c->di + kVsKeyForce, BL);
        }
        c->si = stream;
        pc = c->bp;
        break;
      }
      case kAtOpRest:  // 0x41: rest for as long as the last length
        SetAl(Rb(c->di + kVsNoteBeats));
        Wb(c->di + kVsBeatsLeft, AL);
        Ww(c->di + kVsContSiLo, c->si);
        SfxSilenceVoice(c);
        return;
      case kAtOpEndVoice:  // 0x43: the end of this voice
        SetAl(Rb(c->di + kVsSlotBit));
        if (AL == 0) {  // voice 0 ends the score for all
          SfxResetAllVoices(c);
          return;
        }
        // Skip it from now on.
        Wb(kSmcVoiceSlotMask, Rb(kSmcVoiceSlotMask) ^ AL);
        SetAl(1);
        Wb(c->di + kVsBeatsLeft, AL);
        Ww(c->di + kVsContSiLo, c->si);
        SfxSilenceVoice(c);
        return;
      case kAtScoreLoaded:  // the end of SfxPlayScore: 0 becomes 0xff
        Wb(kSmcScorePlaying, Rb(kSmcScorePlaying) - 1);
        return;
      default:  // see the gap above
        return;
    }
  }
}

// asm: SfxSilenceVoice 0347..0356
// Silences a voice until its next note, unless an effect has it.
static void SfxSilenceVoice(SfxCpu *c) {
  Wb(c->di + kVsFlags, Rb(c->di + kVsFlags) | 0x08);
  if ((Rb(c->di + kVsFlags) & 0xc0) != 0) {
    return;
  }
  SfxCallVector(c, kSfxHwSilenceChannel);
}

// asm: SfxResetAllVoices 0356..0384
// Stops the music at once.
//
// Returns the last voice in DI. The loop in SfxTickVoices needs that: if a
// score ends by itself, the loop goes on from there and stops.
static void SfxResetAllVoices(SfxCpu *c) {
  c->ax = 0;
  Wb(kSmcScorePlaying, AL);
  g_smc.rhythm_reg = AL;
  Ww(kSmcRhythmKeyBits, c->ax);
  c->di = kSfxVoiceStateBase;
  do {
    Wb(c->di + kVsFlags, AH);
    Wb(c->di + kVsKeyReg, AH);
    SfxSilenceVoice(c);
    c->si = Rw(kSfxHwDefaultPatch);
    Ww(c->di + kVsPatchLo, c->si);
    SfxCallVector(c, kSfxHwLoadPatch);
    c->ax = kVoiceStateSize;
    c->di += c->ax;
  } while (Rb(c->di + kVsSlotBit) != AH);
  c->di -= c->ax;
}

// asm: SfxSelectVoice 03f9..040c
// Finds the state of voice CL and returns its address in DI. A number that is
// too high gives the last voice that effects may use.
static void SfxSelectVoice(SfxCpu *c) {
  if (CL > Rb(kSmcMaxVoiceIndex)) {
    SetCl(Rb(kSmcMaxVoiceIndex));
  }
  c->ax = (uint16_t)(kVoiceStateSize * CL);
  c->di = (uint16_t)(kSfxVoiceStateBase + c->ax);
}

// asm: SfxKeyOnVoice 0384..03c4
// Plays effect AL on voice CL of the music device. It borrows the voice from
// the score until it is over.
//
// The game has no such effects. It never calls this, nor the four functions
// below, and the image has no records for them.
static void SfxKeyOnVoice(SfxCpu *c) {
  uint16_t voice;
  uint16_t bx;

  // A record is 17 bytes: eight words for the voice, and a patch.
  SetAh(0);
  c->si = (uint16_t)(kSfxKeyOnRecords + c->ax);
  c->ax <<= 4;
  c->si += c->ax;
  SfxSelectVoice(c);
  Wb(c->di + kVsFlags, Rb(c->di + kVsFlags) | 0x80);
  c->bx = CL;
  Wb(c->di + kVsRateStepAcc, 0xff);
  voice = c->di;
  c->di += kVsSlideIncLo;
  for (c->cx = 8; c->cx != 0; --c->cx) {
    Movsw(c);
  }
  c->di = voice;
  Lodsb(c);
  bx = c->bx;
  SfxCallVector(c, kSfxHwSelectPatch);
  Ww(c->di + kVsEffectPatchLo, c->si);
  SfxCallVector(c, kSfxHwLoadPatch);
  c->bx = bx;
  SfxCallVector(c, kSfxHwSetEffectVolume);
  SfxCallVector(c, kSfxHwKeyOnTail);
}

// asm: SfxKeyOffVoice 03c4..03d5
// Ends the effect on voice CL, and gives the voice back to the score.
static void SfxKeyOffVoice(SfxCpu *c) {
  SfxSelectVoice(c);
  Wb(c->di + kVsFlags, Rb(c->di + kVsFlags) & 0x3f);
  c->si = Rw(c->di + kVsPatchLo);
  SfxCallVector(c, kSfxHwLoadPatch);
  SfxSilenceVoice(c);
}

// asm: SfxQueryVoiceActive 03d5..03e0
// Returns 0xffff in AX while an effect is playing on voice CL, else 0.
static void SfxQueryVoiceActive(SfxCpu *c) {
  SfxSelectVoice(c);
  c->ax = (Rb(c->di + kVsFlags) & 0x80) != 0 ? 0xffff : 0x0000;
}

// asm: SfxSetVoicePitch 03e0..03e7
// Sets the pitch of the effect on voice CL to DX, in the units of
// kSfxNoteFreqTable. What its record does to the pitch goes on top.
static void SfxSetVoicePitch(SfxCpu *c) {
  SfxSelectVoice(c);
  Ww(c->di + kVsPitchBaseLo, c->dx);
}

// asm: SfxSetVoiceVolume 03e7..03f9
// Sets the volume of the effect on voice CL, or of the next one there, to
// AL = 0..255.
static void SfxSetVoiceVolume(SfxCpu *c) {
  SetCh(AL);
  SfxSelectVoice(c);
  Wb(c->di + kVsVolume, CH);
  if ((Rb(c->di + kVsFlags) & 0x80) == 0) {
    return;
  }
  SfxCallVector(c, kSfxHwSetEffectVolume);
}

// asm: SfxInitDriver 040c..045d
// Finds out what the music can be played on, and gets it ready. AL has a bit
// for each device to look for: 0x20 the MT-32, which is tried first, and 0x10
// the AdLib. If neither is there, the music plays to device 0, which does
// nothing. Other bits are ignored, so the entries for devices 1 to 3 in the
// tables are never used.
//
// Returns the device in AX: 5 MT-32, 4 AdLib, 0 none.
static void SfxInitDriver(SfxCpu *c) {
  uint16_t mask;
  uint16_t device;

  SetAl(AL & 0x30);
  c->ax++;  // device 0 is always there
  mask = c->ax;
  SfxResetAllVoices(c);
  c->si = g_smc.device_index;
  c->si <<= 1;
  SfxCall(c, Rw(kSfxHwShutdownTable + c->si));  // leave the old device
  c->ax = mask;
  // Bit n of AL is device n. SI is twice the device, from 7 down.
  c->si = 0x10;
  for (;;) {
    uint8_t carry;

    c->si -= 2;
    carry = AL >> 7;
    SetAl(AL << 1);
    if (!carry && AL != 0) {  // not asked for
      continue;
    }
    mask = c->ax;
    device = c->si;
    SfxCall(c, Rw(kSfxHwProbeTable + c->si));
    c->si = device;
    c->ax = mask;
    if (!c->cf) {  // it is there
      break;
    }
  }
  c->ax = c->si >> 1;
  device = c->ax;
  g_smc.device_index = (uint16_t)((g_smc.device_index & 0xff00) | AL);
  SetCl(AL);
  SetDl(CL < 8 ? 1 << CL : 0);
  Wb(kSmcDeviceBit, DL);
  // Copy the device's row: eleven words, and a byte.
  c->cx = 0x17;
  c->ax = (uint16_t)(AL * CL);
  c->cx >>= 1;
  c->si = (uint16_t)(kSfxHwVectorTemplates + c->ax);
  c->di = kSfxHwVectorTable;
  for (; c->cx != 0; --c->cx) {
    Movsw(c);
  }
  Lodsb(c);
  g_smc.voice_limit = AL;
  c->ax--;
  Wb(kSmcMaxVoiceIndex, AL);
  c->ax = device;
}

// asm: SfxDeviceBackends 0475..049a
// Fills kSfxNoteFreqTable, eight octaves of twelve notes, from the one octave
// at SI. Each octave is that one shifted right, and rounded. BL is the shift
// for the lowest octave, where a negative one counts as 0, and BH is what to
// add to it for the next.
//
// Clears the carry flag, which tells SfxInitDriver that the device is there.
static void SfxDeviceBackends(SfxCpu *c) {
  uint16_t row;
  uint8_t carry;
  uint32_t sum;

  c->bp = 0;
  c->di = kSfxNoteFreqTable;
  SetCh(8);
  do {
    row = c->si;
    c->dx = 0x0c;
    SetCl(BL);
    carry = 0;
    if ((CL & 0x80) != 0) {
      SetCl(DH);
    }
    do {
      uint8_t count;

      Lodsw(c);
      // The last bit shifted out rounds the result. Without a shift, the
      // carry is still that of the addition before.
      for (count = CL; count != 0; --count) {
        carry = c->ax & 1;
        c->ax >>= 1;
      }
      sum = (uint32_t)c->ax + c->bp + carry;
      carry = sum > 0xffff;
      c->ax = (uint16_t)sum;
      Stosw(c);
    } while (--c->dx != 0);
    c->si = row;
    SetBl(BL + BH);
    SetCh(CH - 1);
  } while (CH != 0);
  c->cf = 0;
}

// asm: SfxProbeNone 049a..04a2
// Device 0 is always there. It accepts anything and plays nothing. The notes
// that this prepares are for the sound chip of a Tandy, but no code here plays
// on that.
static void SfxProbeNone(SfxCpu *c) {
  c->si = kSfxTandyFreqTemplate;
  c->bx = 0x01fe;
  SfxDeviceBackends(c);
}

// gap 04a9, 04b5..04df: the PCjr/Tandy probe reads the BIOS data area
//   byte at 0000:048a (the PCjr's page-register shadow) and tests video
//   RAM at b800:3fff, outside the driver's segment. The emulated machine
//   maps neither; they read as a VGA machine's would: 0 for the BIOS byte,
//   and b800:3fff as one byte of ordinary RAM. SfxInitDriver cannot reach
//   this probe (its mask never selects device 2).
static uint8_t g_far_video_byte;

static uint8_t FarLoad(uint16_t segment, uint16_t offset) {
  (void)offset;
  return segment == 0xb800 ? g_far_video_byte : 0x00;
}

static void FarStore(uint16_t segment, uint16_t offset, uint8_t value) {
  (void)offset;
  if (segment == 0xb800) {
    g_far_video_byte = value;
  }
}

// asm: SfxProbeTandy 04a5..04f6
// Looks for a Tandy or a PCjr by its video memory: writes a byte through one
// page of it, and accepts the machine if the byte also shows in the other.
// Never called (see the gap above).
static void SfxProbeTandy(SfxCpu *c) {
  uint8_t equal;

  c->ax = 0;
  SetAh(FarLoad(0x0000, 0x048a));
  c->cx = 0xb800;
  c->di = 0x3fff;
  SetBl(FarLoad(0xb800, c->di));  // the byte to put back
  c->cx = 3;
  do {  // is there memory at all?
    FarStore(0xb800, c->di, CL);
    equal = FarLoad(0xb800, c->di) == CL;
  } while (--c->cx != 0 && equal);
  c->cf = 1;
  if (!equal) {
    return;
  }
  SetAl(0x08 ^ AH);
  c->dx = kPortTandyPage;
  OutAl(c, c->dx);  // the other page
  SetCl(FarLoad(0xb800, c->di));
  SetAl(AH);
  OutAl(c, c->dx);
  SetCl(CL + 1);
  FarStore(0xb800, c->di, CL);
  SetAl(AL ^ 0x08);
  OutAl(c, c->dx);
  SetAl(AH);
  equal = CL == FarLoad(0xb800, c->di);
  SetCl(CL - FarLoad(0xb800, c->di));
  OutAl(c, c->dx);
  c->cf = 1;
  FarStore(0xb800, c->di, BL);
  if (!equal) {
    return;
  }
  InAl(c, kPortSpeakerGate);
  SetAl(AL | 0x60);  // sound from the chip, not from the timer
  OutAl(c, kPortSpeakerGate);
  c->si = kSfxTandyFreqTemplate;
  c->bx = 0x01fe;
  SfxDeviceBackends(c);
}

// asm: SfxShutdownTandy 04f6..04fd
// Leaves device 2: the sound of a Tandy comes from the timer again.
static void SfxShutdownTandy(SfxCpu *c) {
  InAl(c, kPortSpeakerGate);
  SetAl(AL & 0x9f);
  OutAl(c, kPortSpeakerGate);
}

// The AdLib. Its chip, the OPL2, has nine channels. Each makes its sound with
// two operators, which are simple tone generators. The second is the one that
// is heard. The first shakes the pitch of the second, too fast to hear as
// such: the louder the first, the sharper the sound. In some patches both are
// simply heard together.
//
//   0x20 + op  which overtone, vibrato, tremolo
//   0x40 + op  how much softer than full, 0.75 dB a step: 0 is loudest, 0x3f
//              nearly silent
//   0x60 + op  how fast the sound swells, and how fast it fades
//   0x80 + op  the level it is then held at, and how fast it dies when let go
//   0xe0 + op  the shape of the wave
//   0xa0 + ch  the low 8 bits of the pitch
//   0xb0 + ch  its high 2 bits, the octave * 4, and 0x20: the key is down.
//              Setting that bit strikes the note, clearing it lets go.
//   0xc0 + ch  feedback, and whether both operators are heard
//   0xbd       0x20: channels 6 to 8 are drums. Then 0x10 strikes the bass
//              drum, 0x08 the snare drum, 0x04 the tom-tom, 0x02 the cymbal,
//              0x01 the hi-hat.
//
// ch is the channel. op is kVsOpOffset, and 3 more for the second operator.

// asm: @@OplReg 07e9..081c
// Sets AdLib register AL to AH. Returns the status of the chip in AL.
//
// The chip needs 3.3 microseconds after the number and 23 after the value.
// Reading its port 6 times, and then 35 times, takes that long.
static void SfxOplReg(SfxCpu *c) {
  int reads;

  c->dx = kPortOplIndex;
  OutAl(c, c->dx);
  for (reads = 0; reads < 6; ++reads) {
    InAl(c, c->dx);
  }
  SetAl(AH);
  c->dx++;
  OutAl(c, c->dx);
  c->dx--;
  for (reads = 0; reads < 35; ++reads) {
    InAl(c, c->dx);
  }
}

// asm: @@OplRegCh 07e7..07e9
// Sets register AL + CH to AH.
static void SfxOplRegCh(SfxCpu *c) {
  SetAl(AL + CH);
  SfxOplReg(c);
}

// asm: @@OplRegBl 07e5..07e7
// Sets register AL + CH to BL.
static void SfxOplRegBl(SfxCpu *c) {
  SetAh(BL);
  SfxOplRegCh(c);
}

// asm: @@OplResetTimers 0847..0852
// Stops both timers of the chip and clears their status. Returns the status
// in AL, which should then be 0.
static void SfxOplResetTimers(SfxCpu *c) {
  c->ax = 0x6004;
  SfxOplReg(c);
  c->ax = 0x8004;
  SfxOplReg(c);
}

// asm: SfxProbeOpl2 04ff..053a
// Device 4: looks for an AdLib by the timer in its chip. The timer should be
// stopped at first, run out in 80 microseconds when started, and be stopped
// again.
static void SfxProbeOpl2(SfxCpu *c) {
  c->ax = 0x2001;  // allow all the shapes of waves
  SfxOplReg(c);
  SfxOplResetTimers(c);
  SetBh(AL);
  c->ax = 0xff02;  // timer 1: one count of 80 microseconds
  SfxOplReg(c);
  c->ax = 0x2104;  // start it
  SfxOplReg(c);
  for (c->cx = 0xc9; c->cx != 0; --c->cx) {
    InAl(c, c->dx);
  }
  SetAl(AL ^ 0xc0);  // it has run out
  SetBh(BH | AL);
  SfxOplResetTimers(c);
  SetAl(AL | BH);
  SetAl(AL & 0xe0);
  c->cf = 1;
  if (AL != 0) {
    return;
  }
  c->ax = 0x0008;  // plain music, no speech
  SfxOplReg(c);
  c->si = kSfxOplFreqTemplate;  // the highest octave
  c->bx = 0xff07;
  SfxDeviceBackends(c);
}

// asm: @@PitStart 0852..086f
// Starts timer channel 2 as a stopwatch, with the speaker off. It counts down
// from 65536.
static void SfxPitStart(SfxCpu *c) {
  InAl(c, kPortSpeakerGate);
  SetAl(AL & 0xfc);
  c->ax++;
  OutAl(c, kPortSpeakerGate);
  SetAl(0xb6);
  OutAl(c, kPortPitControl);
  c->ax = 0;
  g_smc.pit_base = c->ax;
  OutAl(c, kPortPitCounter2);
  OutAl(c, kPortPitCounter2);
}

// asm: @@PitRead 086f..0889
// Returns in CX how far the stopwatch has counted.
static void SfxPitRead(SfxCpu *c) {
  uint8_t low;

  SetAl(0x86);  // hold the count of channel 2 for reading
  OutAl(c, kPortPitControl);
  InAl(c, kPortPitCounter2);
  low = AL;
  InAl(c, kPortPitCounter2);
  c->ax = (uint16_t)(AL << 8 | low);
  c->cx = (uint16_t)(g_smc.pit_base - c->ax);
}

// The MT-32 is reached through an MPU-401, Roland's MIDI interface. There is
// none in this port, and its ports read 0xff, which is "not ready". So the
// probe fails, and the functions that play on an MT-32 never run.

// asm: @@MpuPoll 057a..059a
// Waits until bit BL of the MPU-401's status is clear: 0x40, it can take a
// byte; 0x80, it has a byte for us. Sets the carry flag if 41 ms go by without.
//
// DI times it, and tells the probe when the answer came. It is 0xa000 for
// 14 ms, 0x4000 until 27 ms, 0x8000 until 41 ms, and then 0. The timer counts
// by twos, so it goes round every 27 ms, and each phase is one half of that.
static void SfxMpuPoll(SfxCpu *c) {
  SfxPitStart(c);
  c->dx = kPortMpuStatus;
  c->di = 0xa000;
  for (;;) {
    InAl(c, c->dx);
    SetAl(AL & BL);
    if (AL == 0) {
      SfxPitRead(c);
      c->cf = 0;
      return;
    }
    SfxPitRead(c);
    c->cx ^= c->di;
    if ((c->cx & 0x8000) != 0) {
      continue;
    }
    c->cf = (uint8_t)(c->di >> 15);
    c->di <<= 1;
    if (c->di != 0) {
      continue;
    }
    return;
  }
}

// asm: @@MpuSend 0559..0564
// Sends the MPU-401 command BH, once it can take one. Sets the carry flag if
// it cannot.
static void SfxMpuSend(SfxCpu *c) {
  SetBl(0x40);
  SfxMpuPoll(c);
  if (c->cf) {
    return;
  }
  SetAl(BH);
  OutAl(c, c->dx);
}

// asm: @@MpuWait 056d..057a
// Waits for the answer to a command. Clears the carry flag if it is 0xfe, which
// confirms the command.
static void SfxMpuWait(SfxCpu *c) {
  SfxMpuPoll(c);
  if (c->cf) {
    return;
  }
  c->dx--;
  InAl(c, c->dx);
  c->cf = AL != 0xfe;
}

// asm: @@MpuCmd2 0566..056d
// Sends command BH and waits for the answer.
static void SfxMpuCmd2(SfxCpu *c) {
  SfxMpuSend(c);
  if (c->cf) {
    return;
  }
  SetBl(BL << 1);  // 0x80
  SfxMpuWait(c);
}

// asm: SfxResetMpu 0564..0566
// Leaves device 5: resets the MPU-401.
static void SfxResetMpu(SfxCpu *c) {
  SetBh(0xff);
  SfxMpuCmd2(c);
}

// asm: SfxProbeMpu401 053a..0559
// Device 5: looks for an MT-32 on an MPU-401, and puts that into its plain
// mode, where it passes bytes on as they come.
//
// The answer to the command for this must come between 14 and 27 ms after it
// was sent, but any answer will do. Roland's own MPU-401 probably needs that
// long because it is still busy with the reset. One that answers sooner is
// turned down.
static void SfxProbeMpu401(SfxCpu *c) {
  c->dx = kPortMpuStatus;
  SetAl(0xff);  // reset
  OutAl(c, c->dx);
  SetBl(0x80);
  SfxMpuWait(c);
  if (c->cf) {  // no answer: once more, when it is ready
    SfxResetMpu(c);
    if (c->cf) {
      return;
    }
  }
  SetBh(0x3f);  // plain mode
  SfxMpuCmd2(c);
  c->cf = c->di != 0x4000;
}

// What the MT-32 is told: MIDI messages. A message is a status byte for its
// kind, 0x80 or more, and then one or two bytes below 0x80. If the next
// message is of the same kind, it may leave the status out.
//
//   0x80  key, 0x40       lets go of a key; the note dies away
//   0x90  key, force      strikes a key, louder with more force; 60 is middle C
//   0xb0  7, volume       the volume of all that is played on the channel
//   0xb0  0x7b, 0         lets go of all keys on the channel
//   0xc0  instrument      changes the instrument, 0 to 127
//   0xf0  bytes, 0xf7     a message for one make of synthesizer: its settings
//
// The low four bits of the status, except for 0xf0, are the channel less 1.
// Voices 0 to 7 are channels 2 to 9, where an MT-32 has its eight parts.
// Channel 10 has drums, a different one on each key.

// asm: @@MidiSend 0677..068b
// Sends AH once the interface can take a byte. There is no limit to the wait.
// What the interface has to say meanwhile is thrown away.
static void SfxMidiSend(SfxCpu *c) {
  c->dx = kPortMpuStatus;
  for (;;) {
    uint8_t carry;

    InAl(c, c->dx);
    carry = AL >> 7;
    SetAl(AL << 1);
    if (!carry) {  // it has a byte for us
      c->dx--;
      InAl(c, c->dx);
      c->dx++;
      continue;
    }
    if ((AL & 0x80) != 0) {  // not ready
      continue;
    }
    c->dx--;
    SetAl(AH);
    OutAl(c, c->dx);
    return;
  }
}

// asm: @@MidiSendPair 0672..0677
// Sends AH, then BL.
static void SfxMidiSendPair(SfxCpu *c) {
  SfxMidiSend(c);
  SetAh(BL);
  SfxMidiSend(c);
}

// asm: @@MidiVolume 05ad..05bd
// Sets the volume of a voice's channel to BL / 2.
static void SfxMidiVolume(SfxCpu *c) {
  SetAh(Rb(c->di + kVsHwChannel) + 0xb1);
  SfxMidiSend(c);
  SetAh(7);
  SetBl(BL >> 1);
  SfxMidiSendPair(c);
}

// asm: SfxMidiSetEffectVolume 059b..05a0
// Sets the volume of an effect.
static void SfxMidiSetEffectVolume(SfxCpu *c) {
  SetBl(Rb(c->di + kVsVolume));
  SfxMidiVolume(c);
}

// asm: SfxMidiSetVoiceVolume 05a0..05be
// Sets the volume of a voice: its loudness * CL / 256, where CL is the master
// volume. Drums get theirs in SfxMidiEndTick.
static void SfxMidiSetVoiceVolume(SfxCpu *c) {
  if ((Rb(c->di + kVsCtrl) & 0x80) == 0) {
    return;
  }
  SetAl(Rb(c->di + kVsLoudnessHi));
  c->ax = (uint16_t)(AL * CL);
  SetBl(AH);
  SfxMidiVolume(c);
}

// asm: SfxMidiEndTick 05be..05f5
// The drums, once a tick: sets their volume (the master volume * theirs / 512),
// and then strikes each one that is due, as CH says with the bits of AdLib
// register 0xbd. Drums are not let go of, they stop by themselves.
//
// kSfxMidiDrumSlots has an address in a voice for each bit of CH, from bit 0
// up. It gives both the key and the force. The key is 12 bytes on, in
// kVsPatchLo or the byte after it. The force is kVsLoudnessHi / 2 if the
// address is even, and (kVsLoudnessHi + kVsLoudnessExtra) / 2 if it is odd.
static void SfxMidiEndTick(SfxCpu *c) {
  SetAh(0xb9);  // the volume of channel 10
  SetBl(7);
  SfxMidiSendPair(c);
  SetCl(Rb(kSmcMasterVolume));
  SetAl(g_smc.midi_drum_volume);
  c->ax = (uint16_t)(AL * CL);
  SetAh(AH >> 1);
  SetBl(0x99);  // strike keys on it, for all that follow
  SfxMidiSendPair(c);
  c->si = kSfxMidiDrumSlots;
  for (;;) {
    uint8_t carry;

    Lodsw(c);
    carry = CH & 1;
    SetCh(CH >> 1);
    if (!carry) {
      if (CH != 0) {
        continue;  // not this drum, but there are more
      }
      return;
    }
    c->di = c->ax;
    SetAh(Rb(c->di + kVsPatchLo - kVsLoudnessLo));  // the key
    c->bx = Rw(c->di);
    carry = c->di & 1;
    c->di >>= 1;
    SetAl(carry ? 0xff : 0x00);
    SetBl(BL & AL);
    SetBl(BL + BH);  // wraps above 255
    SetBl(BL >> 1);
    SfxMidiSendPair(c);
  }
}

// asm: SfxMidiSilenceChannel 0601..0610
// Silences a voice: lets go of all keys on its channel.
static void SfxMidiSilenceChannel(SfxCpu *c) {
  SetAh(Rb(c->di + kVsHwChannel) + 0xb1);
  SetBl(0x7b);
  SfxMidiSendPair(c);
  SetAh(0);
  SfxMidiSend(c);
}

// asm: SfxMidiStopNote 0610..0625
// Lets go of a voice's key.
static void SfxMidiStopNote(SfxCpu *c) {
  SetAh(Rb(c->di + kVsHwChannel) + 0x81);
  SfxMidiSend(c);
  SetAh(0x7f & Rb(c->di + kVsKeyReg));
  Wb(c->di + kVsKeyReg, AH);  // not sounding any more
  SetBl(0x40);                // how fast it is let go: medium
  SfxMidiSendPair(c);
}

// asm: SfxMidiSelectPatch 0626..0638
// Finds patch AL and returns its address in SI. A patch is two bytes: the
// force to strike keys with, and the instrument. For drums they are the
// numbers of two keys, and SI is these bytes themselves.
static void SfxMidiSelectPatch(SfxCpu *c) {
  c->si = kSfxMidiPatchTable;
  SetAh(0);
  c->ax <<= 1;
  c->si += c->ax;
  if ((Rb(c->di + kVsCtrl) & 0x80) == 0) {
    c->si = Rw(c->si);
  }
}

// asm: SfxMidiLoadPatch 0638..0650
// Changes the instrument of a voice to that of the patch at SI. Returns in BL
// the force to strike keys with. Does nothing for drums.
static void SfxMidiLoadPatch(SfxCpu *c) {
  if ((Rb(c->di + kVsCtrl) & 0x80) == 0) {
    return;
  }
  SetAh(Rb(c->di + kVsHwChannel) + 0xc1);
  SfxMidiSend(c);
  Lodsw(c);
  SetAh(AH & 0x7f);
  SetBl(AL);
  SfxMidiSend(c);
}

// asm: SfxMidiStartNote 0657..0672 @@StoreDrumKey 0650..0657
// Strikes the key of note BL, whose bit 7 does not matter. For drums it only
// notes the key, as SfxMidiEndTick strikes them.
static void SfxMidiStartNote(SfxCpu *c) {
  if ((Rb(c->di + kVsCtrl) & 0x80) == 0) {
    SetBl(BL & 0x7f);
    Wb(c->di + kVsKeyReg, BL);
    return;
  }
  SetAh(Rb(c->di + kVsHwChannel) + 0x91);
  SfxMidiSend(c);
  SetAh(0x80);
  SetBl(BL | AH);
  Wb(c->di + kVsKeyReg, BL);  // bit 7: a note is sounding
  SetAh(AH ^ BL);             // the key
  SetBl(Rb(c->di + kVsKeyForce));
  SfxMidiSendPair(c);
}

// asm: @@MidiSendInline 0697..06aa
// Sends the bytes at `at`, up to a 0xff. In the original they stand in the
// code, behind the call, so it returns to the address after the 0xff. That
// stays in AX here.
static void SfxMidiSendInline(SfxCpu *c, uint16_t at) {
  uint16_t si = c->si;

  c->si = at;
  Lodsb(c);
  do {
    SetAh(AL);
    SfxMidiSend(c);
    Lodsb(c);
  } while (AL != 0xff);
  c->ax = c->si;
  c->si = si;
}

// asm: @@MidiSendSummed 06bb..06c2
// Sends AL and adds it to the checksum. BL has the checksum, negative.
static void SfxMidiSendSummedAl(SfxCpu *c) {
  SetBl(BL - AL);
  SetAh(AL);
  SfxMidiSend(c);
}

// asm: @@MidiSendInline3 06aa..06bb
// Sends the three bytes at `at`, which also stand behind the call in the
// original, and adds them to the checksum.
static void SfxMidiSendInline3(SfxCpu *c, uint16_t at) {
  uint16_t si = c->si;
  int sent;

  c->si = at;
  for (sent = 0; sent < 3; ++sent) {
    Lodsb(c);
    SfxMidiSendSummedAl(c);
  }
  c->ax = c->si;
  c->si = si;
}

// asm: SfxSendMt32Reverb 06c2..06f0 @@Mt32SysexHeader 068b..0697
// Gives the MT-32 the echo of a room (mode 0), with time and level both 5, of
// 7.
//
// The message says who it is for (0x41 Roland, unit 0x10, model 0x16), what it
// is (0x12, set data), the address 0x10 0x00 0x01, where the MT-32 keeps the
// mode, the time and the level, these three values, and a checksum over the
// address and the values.
static void SfxSendMt32Reverb(SfxCpu *c) {
  SetCl(0xb4);  // 5 * 32 + 5 * 4 + 0: level, time, mode
  SfxMidiSendInline(c, kSfxMt32SysexHeaderBytes);
  SetBl(0);  // no checksum yet
  SfxMidiSendInline3(c, kSfxMt32ReverbAddressBytes);
  SetAl(3 & CL);  // the mode
  SfxMidiSendSummedAl(c);
  SetCl(CL >> 2);
  SetAl(7 & CL);  // the time
  SfxMidiSendSummedAl(c);
  SetAl(CL);
  SetCl(3);
  SetAl(AL >> CL);  // the level
  SfxMidiSendSummedAl(c);
  SetAh(0x7f & BL);
  SetBl(0xf7);  // the end of the message
  SfxMidiSendPair(c);
}

// asm: @@WriteCarrierTl 0745..0753
// Sets the volume of the second operator to AH. Byte 6 of the patch at BX
// turns that into softness: it has 0x3f in its low six bits. Its other two
// have a setting of their own.
static void SfxOplWriteCarrierTl(SfxCpu *c) {
  SetAh(AH >> 2);
  SetAh(AH ^ Rb(c->bx + 6));
  SetAl(0x43);
  SetBh(0);  // the score reader needs it
  SfxOplRegCh(c);
}

// asm: SfxOplSetEffectVolume 06f6..071a
// Sets the volume of an effect.
//
// Byte 2 of a patch is the first operator's softness. If that is 0x3f, both
// operators are heard, and both follow the volume. Otherwise the first is left
// alone, as it would change the sound instead.
static void SfxOplSetEffectVolume(SfxCpu *c) {
  SetAh(Rb(c->di + kVsVolume));
  c->bx = Rw(c->di + kVsEffectPatchLo);
  SetCh(Rb(c->di + kVsOpOffset));
  SetDl(~Rb(c->bx + 2));
  if ((DL & 0x3f) == 0) {
    uint16_t ax = c->ax;

    SetDl(~DL);
    SetAh(AH >> 2);
    SetAh(AH ^ DL);
    SetAl(0x40);
    SfxOplRegCh(c);
    c->ax = ax;
  }
  SfxOplWriteCarrierTl(c);
}

// asm: SfxOplSetVoiceVolume 071a..0753
// Sets the volume of a voice: its loudness * CL / 256, where CL is the master
// volume. CL has to stay, as SfxSetMasterVolume goes on to use it for the
// other voices.
//
// If the patch has both operators heard, as above, the first is set too, to
// the loudness and kVsLoudnessExtra together.
static void SfxOplSetVoiceVolume(SfxCpu *c) {
  SetAl(Rb(c->di + kVsLoudnessHi));
  SetAh(Rb(c->di + kVsLoudnessExtra));
  c->bx = Rw(c->di + kVsPatchLo);
  SetCh(Rb(c->di + kVsOpOffset));
  SetDl(~Rb(c->bx + 2));
  if ((DL & 0x3f) == 0) {
    uint16_t ax = c->ax;

    SetDl(~DL);
    SetAl(AL + AH);
    c->ax = (uint16_t)(AL * CL);
    SetAh(AH >> 2);
    SetAh(AH ^ DL);
    SetAl(0x40);
    SfxOplRegCh(c);
    c->ax = ax;
  }
  c->ax = (uint16_t)(AL * CL);
  SfxOplWriteCarrierTl(c);
}

// asm: SfxOplEndTick 0753..0768
// The drums, once a tick: lets go of those in CL and strikes those in CH. One
// that is in both sounds again, so the register is written twice.
static void SfxOplEndTick(SfxCpu *c) {
  c->ax = (uint16_t)(g_smc.rhythm_reg << 8 | 0xbd);
  SetCl(~CL);
  SetAh(AH & CL);
  SfxOplReg(c);
  SetAl(0xbd);
  SetAh(AH | CH);
  g_smc.rhythm_reg = AH;
  SfxOplReg(c);
}

// asm: SfxOplStopNote 0771..077f
// Lets go of a voice's key. The note dies away at the speed of its patch.
static void SfxOplStopNote(SfxCpu *c) {
  c->ax = 0x5fb0;  // the same pitch, key up, not sounding any more
  SetAh(AH & Rb(c->di + kVsKeyReg));
  Wb(c->di + kVsKeyReg, AH);
  SetAl(AL + Rb(c->di + kVsHwChannel));
  SfxOplReg(c);
}

// asm: SfxOplSilenceChannel 0768..0771
// Silences a voice: its second operator to softest, and the key up.
static void SfxOplSilenceChannel(SfxCpu *c) {
  c->ax = 0xff43;
  SetAl(AL + Rb(c->di + kVsOpOffset));
  SfxOplReg(c);
  SfxOplStopNote(c);
}

// asm: SfxOplKeyOnTail 077f..0787
// Lets go of the key before an effect, so that its first tick strikes it.
static void SfxOplKeyOnTail(SfxCpu *c) {
  c->ax = 0x00b0;
  SetAl(AL + Rb(c->di + kVsHwChannel));
  SfxOplReg(c);
}

// asm: SfxOplSelectPatch 0787..0797
// Finds patch AL and returns its address in SI.
static void SfxOplSelectPatch(SfxCpu *c) {
  c->si = kSfxOplPatchRecords;
  SetAh(0);
  c->si += c->ax;
  c->ax <<= 3;
  c->si += c->ax;
}

// asm: @@OplRegPair 07db..07e5
// Sets two registers of the operator at CH from the bytes at SI: 0x80 from the
// first, and 0x60 from the second.
static void SfxOplRegPair(SfxCpu *c) {
  Lodsw(c);
  SetBl(AL);
  SetAl(0x60);
  SfxOplRegCh(c);
  SetAl(0x80);
  SfxOplRegBl(c);
}

static inline uint8_t Rol8(uint8_t value) {
  return (uint8_t)(value << 1 | value >> 7);
}

// asm: SfxOplLoadPatch 0797..07db
// Gives a voice the sound of the patch at SI, which is nine bytes:
//
//   0           bits 0-3 for register 0xc0; for 0xe0, bits 6-7 the wave of the
//               first operator, and bits 4-5 that of the second
//   1, 2, 3, 4  the first operator: for registers 0x20, 0x40, 0x80, 0x60
//   5, 6, 7, 8  the second operator: the same, but byte 6 is only used when a
//               volume is set
static void SfxOplLoadPatch(SfxCpu *c) {
  c->cx = Rw(c->di + kVsHwChannel);  // CL = channel, CH = first operator
  Lodsb(c);
  SetBl(AL);
  c->ax = 0x0fc0;
  SetAh(AH & BL);
  SetAl(AL + CL);
  SfxOplReg(c);
  SetBl(Rol8(Rol8(BL)));
  c->ax = 0x03e0;
  SetAh(AH & BL);
  SfxOplRegCh(c);
  c->ax = 0xc0e3;
  SetAh(AH & BL);
  SetAh(Rol8(Rol8(AH)));
  SfxOplRegCh(c);
  Lodsw(c);
  SetBl(AL);
  SetAl(0x40);
  SfxOplRegCh(c);
  SetAl(0x20);
  SfxOplRegBl(c);
  SfxOplRegPair(c);
  SetCh(CH + 3);  // the second operator
  Lodsb(c);
  SetAh(AL);
  c->si++;  // not byte 6
  SetAl(0x20);
  SfxOplRegCh(c);
  SfxOplRegPair(c);
}

// asm: SfxOplSetPitch 0822..0847
// Sets the pitch of a voice to AX, in the units of kSfxNoteFreqTable. CL is
// 0xa0 to have the key down, 0 to have it up.
//
// The pitch has 10 bits in the chip, and an octave. This halves it until it is
// below 768, and counts the octaves in bits 2 to 4 of CL.
static void SfxOplSetPitch(SfxCpu *c) {
  while (AH >= 3) {
    SetCl(CL + 4);
    c->ax >>= 1;
  }
  SetCl(CL | AH);
  Wb(c->di + kVsKeyReg, CL);  // bit 7: a note is sounding
  SetAh(AL);
  SetCh(Rb(c->di + kVsHwChannel));
  SetAl(0xa0);
  SfxOplRegCh(c);
  c->ax = 0x7fb0;
  SetAh(AH & CL);
  SfxOplRegCh(c);
}

// asm: SfxOplStartNote 081c..0822
// Plays note BL, whose bit 7 does not matter. CL is 0xa0 to strike it, 0 only
// to set the pitch, for drums.
static void SfxOplStartNote(SfxCpu *c) {
  SetBl(BL << 1);
  c->ax = Rw(c->bx + kSfxNoteFreqTable);
  SfxOplSetPitch(c);
}

// asm: SfxDisableSpeaker 0d1b..0d22
// Switches the speaker off.
static void SfxDisableSpeaker(SfxCpu *c) {
  InAl(c, kPortSpeakerGate);
  SetAl(AL & 0xfc);
  OutAl(c, kPortSpeakerGate);
}

// asm: SfxEnableSpeaker 0d30..0d3b
// Switches the speaker on, and timer channel 2 to a square wave (mode 3). That
// stops the timer until it gets a divisor, which SfxUpdateSpeakerTone sends
// when the divisor next changes.
static void SfxEnableSpeaker(SfxCpu *c) {
  InAl(c, kPortSpeakerGate);
  SetAl(AL | 0x03);
  OutAl(c, kPortSpeakerGate);
  SetAl(0xb6);
  OutAl(c, kPortPitControl);
}

// asm: SfxSeedCueChannel 0cf4..0d0a
// Loads what a cue starts with, and each repeat of it too: the length, the
// ripple, and both clocks at 0 in phase A.
//
// AX is the first word of the cue record, SI the address of the next, and DI
// the channel. SI comes back at kCrDivisor and DI at kCcDivisor. That and the
// rate of the sweep are left to the caller, because a repeat goes on from the
// divisor it has reached unless the cue says otherwise.
static void SfxSeedCueChannel(SfxCpu *c) {
  c->di += kCcStepsLeft;
  SetAh(AH & 3);
  Stosw(c);
  Movsw(c);
  c->ax = kCrSweepStepA << 8 | kCrRippleGrowA;  // both phases A
  Stosw(c);
  c->ax = 0;
  Stosw(c);
  Lodsb(c);
  c->ax--;
  Stosb(c);
  c->di++;
  Movsw(c);
  Movsw(c);
}

// asm: SfxSetChannelCue 0c92..0cf4
// Plays cue AL on channel DL, or stops the channel if AL is 0.
//
// It replaces whatever the channel was playing. Which sound is more important
// is for the caller to decide, with SfxGetChannelCue.
static void SfxSetChannelCue(SfxCpu *c) {
  uint16_t cue;
  uint8_t carry;

  SetBl(DL << 1);
  c->di = Rw(c->bx + kSfxCueChanPtrs);
  c->dx = Rw(c->di + kCcMaskBit);
  // Idle until all of the channel is ready. In the original the timer
  // interrupt may come at any point.
  Wb(c->di + kCcCueId, BH);
  if (AL == 0) {
    c->dx = (uint16_t)~c->dx;
    c->dx &= Rw(kSfxCueActiveMask);
    Ww(kSfxCueActiveMask, c->dx);
    return;
  }
  cue = c->ax;
  SetBl(AL);
  if (Rb(kSfxSoundEnabled) != BH) {  // not muted
    SfxEnableSpeaker(c);
  }
  // SI = kSfxCueTable + 24 * the cue.
  c->bx <<= 3;
  c->si = (uint16_t)(c->bx + kSfxCueTable);
  c->bx <<= 1;
  c->si += c->bx;
  Ww(c->di + kCcRecordPtr, c->si);
  Lodsw(c);
  SetCh(AH);
  carry = CH >> 7;
  SetCh(carry ? kCrSweepStepB : 0x00);  // silent in phase B, or never
  Wb(c->di + kCcMutePhase, CH);
  SetAh(AH & 0x3f);
  Wb(c->di + kCcRepeats, AH);  // the repeats
  SfxSeedCueChannel(c);
  Movsw(c);  // the divisor
  // DI is now at kCcStepDivider, and SI at kCrSweepRate.
  Wb(c->di, 5);
  Lodsb(c);
  c->ax--;
  Wb(c->di + kCcSweepRate - kCcStepDivider, AL);
  c->ax = cue;
  Wb(c->di + kCcCueId - kCcStepDivider, AL);  // from now on it plays
  c->dx |= Rw(kSfxCueActiveMask);
  Ww(kSfxCueActiveMask, c->dx);
}

// asm: SfxStopAllCues 0d0a..0d22
// Stops all sound effects and switches the speaker off.
//
// Only this and the mute switch it off. When a cue ends by itself, the speaker
// stays on with a tone too high to hear.
static void SfxStopAllCues(SfxCpu *c) {
  c->di = kSfxCueChanRec0 + kCcCueId;
  c->cx = 2;
  do {
    Wb(c->di, CH);
    c->di += kCueChannelSize;
  } while (--c->cx != 0);
  Ww(kSfxCueActiveMask, c->cx);
  SfxDisableSpeaker(c);
}

// asm: SfxEnableSound 0d22..0d3b
// Mutes the speaker if AL is 0, else turns it on again. Muted cues go on, but
// are not heard. The music is not affected.
static void SfxEnableSound(SfxCpu *c) {
  Wb(kSfxSoundEnabled, AL);
  if (AL == 0) {
    SfxDisableSpeaker(c);
    return;
  }
  if (Rw(kSfxCueActiveMask) == 0) {  // nothing to hear
    return;
  }
  SfxEnableSpeaker(c);
}

// asm: SfxEnableSound @@Advance 0d88..0e16 @@EndCue 0d3b..0d4a
// Moves the cue of the channel at DI on by one interrupt, 2 ms, and returns
// the divisor for its tone in DX, or kSfxSilentDivisor.
static void SfxAdvanceCue(SfxCpu *c) {
  uint8_t value;
  uint16_t sum;
  uint16_t step;

  c->si = Rw(c->di + kCcRecordPtr);
  value = (uint8_t)(Rb(c->di + kCcStepDivider) - 1);
  Wb(c->di + kCcStepDivider, value);
  if (value != 0) {
    goto add_ripple;
  }
  // Every 10 ms: the length, the sweep, and both clocks.
  Wb(c->di + kCcStepDivider, 5);
  c->ax = (uint16_t)(Rw(c->di + kCcStepsLeft) - 1);
  if ((c->ax & 0x8000) != 0) {  // it was 0: endless
    goto step_sweep;
  }
  Ww(c->di + kCcStepsLeft, c->ax);
  if (c->ax != 0) {
    goto step_sweep;
  }
  SetAl(Rb(c->di + kCcRepeats));
  if (AL < 0x3c) {  // 60 and up is for ever
    if (AL < 4) {   // no repeat left: the cue is over
      c->dx = kSfxSilentDivisor;
      Wb(c->di + kCcCueId, DH);
      c->ax = (uint16_t)~Rw(c->di + kCcMaskBit);
      Ww(kSfxCueActiveMask, Rw(kSfxCueActiveMask) & c->ax);
      return;
    }
    SetAl(AL - 4);
    Wb(c->di + kCcRepeats, AL);
  }
  // Start a repeat.
  Lodsw(c);
  if ((AH & 0x40) != 0) {  // from the first divisor again
    c->dx = Rw(c->si + kCrDivisor - kCrRipple);
    Ww(c->di + kCcDivisor, c->dx);
  }
  SfxSeedCueChannel(c);
  c->si -= kCrDivisor;
  c->di -= kCcDivisor;
  SetAl(Rb(c->si + kCrSweepRate));
  c->ax--;
  Wb(c->di + kCcSweepRate, AL);
step_sweep:  // the sweep, and then both clocks
  SetBl(Rb(c->di + kCcSweepPhase));
  c->ax = Rw(c->bx + c->si);
  Ww(c->di + kCcDivisor, (uint16_t)(Rw(c->di + kCcDivisor) + c->ax));
  c->ax = Rw(c->di + kCcRippleRate);  // AH = kCcSweepRate
  // The rates are kept less 1, so 1 more is added.
  sum = (uint16_t)(Rb(c->di + kCcRippleClock) + AL + 1);
  Wb(c->di + kCcRippleClock, (uint8_t)sum);
  if (sum > 0xff) {
    SetAl(AL + Rb(c->si + kCrRippleRateInc));
    Wb(c->di + kCcRipplePhase,
       Rb(c->di + kCcRipplePhase) ^ (kCrRippleGrowA ^ kCrRippleGrowB));
  }
  sum = (uint16_t)(Rb(c->di + kCcSweepClock) + AH + 1);
  Wb(c->di + kCcSweepClock, (uint8_t)sum);
  if (sum > 0xff) {
    SetAh(AH + Rb(c->si + kCrSweepRateInc));
    Wb(c->di + kCcSweepPhase,
       Rb(c->di + kCcSweepPhase) ^ (kCrSweepStepA ^ kCrSweepStepB));
  }
  Ww(c->di + kCcRippleRate, c->ax);  // and kCcSweepRate
add_ripple:  // every 2 ms: the ripple, whose step grows too
  c->dx = Rw(c->di + kCcRipple);
  SetBl(Rb(c->di + kCcRipplePhase));
  step = (uint16_t)(c->di +
                    (BL == kCrRippleGrowA ? kCcRippleStepA : kCcRippleStepB));
  c->ax = Rw(step);
  c->dx += c->ax;
  c->ax += Rw(c->bx + c->si);
  Ww(step, c->ax);
  c->dx &= Rw(c->si + kCrRippleMask);
  Ww(c->di + kCcRipple, c->dx);
  c->dx += Rw(c->di + kCcDivisor);
  SetAl(Rb(c->di + kCcMutePhase));
  if (Rb(c->di + kCcSweepPhase) == AL) {  // the phase that is silent
    c->dx = kSfxSilentDivisor;
  }
}

// asm: SfxUpdateSpeakerTone 0d4a..0d88
// Moves both channels on and sets the speaker to one tone: that of channel 1,
// or of channel 0 while channel 1 is idle or silent. The engine is therefore
// heard in the gaps of a beeping cue.
//
// The new divisor must not start the wave afresh. A tone below 250 Hz takes
// more than the 2 ms between two interrupts for each half of its wave, so most
// of the engine and the blasts would never be heard. This is why the command
// is 0x86, which only copies the count for reading. The two bytes that follow
// then take effect when the half under way ends. The full command, 0xb6, would
// stop the timer. i_audio.c too has to let the half under way end before it
// takes a new value, or these sounds are lost.
static void SfxUpdateSpeakerTone(SfxCpu *c) {
  c->cx = kSfxSilentDivisor;
  c->di = Rw(kSfxCueChanPtrs);
  if (Rb(c->di + kCcCueId) != BH) {
    SfxAdvanceCue(c);
    c->cx = c->dx;
  }
  c->di = Rw(kSfxCueChanPtrs + 2);
  if (Rb(c->di + kCcCueId) != BH) {
    SfxAdvanceCue(c);
    if (c->dx != kSfxSilentDivisor) {  // else let channel 0 through
      c->cx = c->dx;
    }
  }
  if (c->cx == g_smc.speaker_divisor) {
    return;
  }
  g_smc.speaker_divisor = c->cx;
  SetAl(0x86);  // see above
  OutAl(c, kPortPitControl);
  SetAl(CL);
  OutAl(c, kPortPitCounter2);
  SetAl(CH);
  OutAl(c, kPortPitCounter2);
}

// asm: SfxServiceCueTones 0c8c..0c92
// Moves the sound effects on by one interrupt. Keeps DX, because the timer
// interrupt of the original has not saved it.
static void SfxServiceCueTones(SfxCpu *c) {
  uint16_t dx = c->dx;

  SfxUpdateSpeakerTone(c);
  c->dx = dx;
}

// asm: SfxGetChannelCue 0e16..0e26
// Returns the cue of channel DL in AL, 0 for none, and kSfxCueActiveMask in
// DX.
static void SfxGetChannelCue(SfxCpu *c) {
  SetBl(DL << 1);
  c->di = Rw(c->bx + kSfxCueChanPtrs);
  SetAl(Rb(c->di + kCcCueId));
  c->dx = Rw(kSfxCueActiveMask);
}

// asm: SfxSetUnusedByte 0e26..0e2a
// Stores a byte that nothing reads. The game never calls this.
static void SfxSetUnusedByte(SfxCpu *c) {
  Wb(kSfxUnusedByte, AL);
}

// asm: SfxSetCueBeepPeriod 0e64..0e83
// Sets how fast the cue on channel AL beeps. The attack tone beeps faster the
// more nearly an enemy's nose points at the player, and is steady when it is
// dead on.
//
// The cue is then heard in phase A of the sweep only, and this sets how fast
// the phases change. DL = 1 gives 12.7 beeps a second. Larger is slower, down
// to 2.5 from 53 on, and 0 is a steady tone.
static void SfxSetCueBeepPeriod(SfxCpu *c) {
  SetBl(AL << 1);
  c->di = Rw(c->bx + kSfxCueChanPtrs);
  if (DL != 0) {
    SetAl(0x41 - DL);
    SetDl(kCrSweepStepB);
    if ((int8_t)AL < 0x0c) {  // the slowest
      SetAl(0x0c);
    }
    Wb(c->di + kCcSweepRate, AL);
  }
  Wb(c->di + kCcMutePhase, DL);  // the phase that is silent
}

// asm: SfxSetCueDivisor 0e83..0e8f
// Sets the divisor of the cue on channel AL to DX. The cue goes on from there.
static void SfxSetCueDivisor(SfxCpu *c) {
  SetBl(AL << 1);
  c->di = Rw(c->bx + kSfxCueChanPtrs);
  Ww(c->di + kCcDivisor, c->dx);
}

// Calls the function that the original has at address `target`. The tables in
// the image have such addresses.
//
// gap: AH = 0x0c's slot holds SfxKeyOnRecords, data, and AH above 0x16 reads
//   past AhDispatchTable; neither is a translated entry point, and like
//   any other unknown target the call returns at once with the registers as
//   they stand. For 0x0c the original does the same, as the byte there is a
//   RET, the last of the driver.
static void SfxCall(SfxCpu *c, uint16_t target) {
  // clang-format off
  switch (target) {
    case kAtTickVoices: SfxTickVoices(c); break;
    case kAtPlayScore: SfxPlayScore(c); break;
    case kAtResetAllVoices: SfxResetAllVoices(c); break;
    case kAtSetSlowdown: SfxSetSlowdown(c); break;
    case kAtIsScorePlaying: SfxIsScorePlaying(c); break;
    case kAtReturnFF: SfxReturnFF(c); break;
    case kAtSetMasterVolume: SfxSetMasterVolume(c); break;
    case kAtInitDriver: SfxInitDriver(c); break;
    case kAtKeyOnVoice: SfxKeyOnVoice(c); break;
    case kAtKeyOffVoice: SfxKeyOffVoice(c); break;
    case kAtSetVoicePitch: SfxSetVoicePitch(c); break;
    case kAtQueryVoiceActive: SfxQueryVoiceActive(c); break;
    case kAtSetVoiceVolume: SfxSetVoiceVolume(c); break;
    case kAtServiceCueTones: SfxServiceCueTones(c); break;
    case kAtStopAllCues: SfxStopAllCues(c); break;
    case kAtSetChannelCue: SfxSetChannelCue(c); break;
    case kAtGetChannelCue: SfxGetChannelCue(c); break;
    case kAtSetUnusedByte: SfxSetUnusedByte(c); break;
    case kAtEnableSound: SfxEnableSound(c); break;
    case kAtSetCueDivisor: SfxSetCueDivisor(c); break;
    case kAtSetCueBeepPeriod: SfxSetCueBeepPeriod(c); break;
    case kAtSilenceVoice: SfxSilenceVoice(c); break;
    // Leaving a device, and looking for one.
    case kAtShutdownNop0:
    case kAtShutdownNop1:
    case kAtShutdownNop3:
    case kAtShutdownNop4: break;
    case kAtProbeFail1:
    case kAtProbeFail3: c->cf = 1; break;
    case kAtShutdownTandy: SfxShutdownTandy(c); break;
    case kAtResetMpu: SfxResetMpu(c); break;
    case kAtProbeNone: SfxProbeNone(c); break;
    case kAtProbeTandy: SfxProbeTandy(c); break;
    case kAtProbeOpl2: SfxProbeOpl2(c); break;
    case kAtProbeMpu401: SfxProbeMpu401(c); break;
    case kAtDeviceBackends: SfxDeviceBackends(c); break;
    // Playing on a device (kSfxHw...).
    case kAtHwStub: break;
    case kAtOplSelectPatch: SfxOplSelectPatch(c); break;
    case kAtOplLoadPatch: SfxOplLoadPatch(c); break;
    case kAtOplEndTick: SfxOplEndTick(c); break;
    case kAtOplSetVoiceVolume: SfxOplSetVoiceVolume(c); break;
    case kAtOplSetEffectVolume: SfxOplSetEffectVolume(c); break;
    case kAtOplSetPitch: SfxOplSetPitch(c); break;
    case kAtOplStartNote: SfxOplStartNote(c); break;
    case kAtOplStopNote: SfxOplStopNote(c); break;
    case kAtOplSilenceChannel: SfxOplSilenceChannel(c); break;
    case kAtOplKeyOnTail: SfxOplKeyOnTail(c); break;
    case kAtMidiSelectPatch: SfxMidiSelectPatch(c); break;
    case kAtMidiLoadPatch: SfxMidiLoadPatch(c); break;
    case kAtMidiEndTick: SfxMidiEndTick(c); break;
    case kAtMidiSetVoiceVolume: SfxMidiSetVoiceVolume(c); break;
    case kAtMidiSetEffectVolume: SfxMidiSetEffectVolume(c); break;
    case kAtMidiSetPitch: break;
    case kAtMidiStartNote: SfxMidiStartNote(c); break;
    case kAtMidiStopNote: SfxMidiStopNote(c); break;
    case kAtMidiSilenceChannel: SfxMidiSilenceChannel(c); break;
    case kAtMidiKeyOnTail: break;
    default: break;  // see the gap above
  }
  // clang-format on
}
