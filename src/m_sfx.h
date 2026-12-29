// m_sfx.h: Talking to the sound driver, which plays the music and the sound
// effects. In the original the driver is a program of its own in the game's
// files. The game loads it into the region Seg8 and calls it through one
// pointer, with a command and sometimes a second word. Here m_sfx.c does its
// work, on the same loaded image.
//
// Music ("scores") goes to a Roland MT-32, or else to an AdLib. Without
// either there is none. Sound effects ("cues") always go to the PC speaker.
#ifndef RETAL_M_SFX_H
#define RETAL_M_SFX_H

#include <stdint.h>

// The entry to the driver. The high byte of `command` (AX) says what to do,
// and the low byte is a value for it. Only some commands look at `word` (DX).
// The result has the original's DX in its high word and AX in its low one.
typedef uint32_t SfxDriverEntry(uint16_t command, uint16_t word);

// The driver. Until SfxDriverInstall this points to a routine that does
// nothing, so commands may be sent from the start, and the timer interrupt does
// so. (SfxDriverFarPtr, fc14.)
extern SfxDriverEntry *g_sfx_driver_far_ptr;

// Starts using the driver image that was just loaded into Seg8. The driver
// keeps its own data in the image, so it must stay there. (main.inc
// 0090..0096.)
void SfxDriverInstall(uint8_t *image);

// The commands the game uses. OR a command with its value for the low byte,
// as in kSfxPlayScore | kSfxScoreTitleTheme. Those that use the second word
// go through SfxCue(), the others through Sfx(). Take care with the channel:
// for two of the commands it is the second word, for the other two the low
// byte.
enum SfxCommand {
  kSfxTickVoices = 0x0000,        // move the music on, 50 times a second
  kSfxPlayScore = 0x0100,         // start music; low byte: enum SfxScore
  kSfxResetAllVoices = 0x0200,    // stop the music
  kSfxSetMasterVolume = 0x0500,   // of the music; low byte: 0..255
  kSfxInitDriver = 0x0600,        // low byte: enum SfxDeviceMask
  kSfxServiceCueTones = 0x0d00,   // move the sound effects on, 500 times a
                                  // second
  kSfxStopAllCues = 0x0e00,       // stop the sound effects
  kSfxSetChannelCue = 0x1000,     // play a sound effect; low byte: enum
                                  // SfxCue, word: the channel
  kSfxGetChannelCue = 0x1200,     // word: the channel. Returns its sound
                                  // effect in AL, and in DX a bit for each
                                  // channel that is playing one
  kSfxEnableSound = 0x1400,       // low byte: enum SfxSoundEnable
  kSfxSetCueDivisor = 0x1500,     // the pitch of the sound effect; low byte:
                                  // the channel, word: 1193182 / Hz, so a
                                  // larger value is a lower tone
  kSfxSetCueBeepPeriod = 0x1600,  // how fast it beeps; low byte: the channel,
                                  // word: 0 steady, 1 fastest (13 beeps a
                                  // second), 53 and up slowest (2.5)
  kSfxFunctionMask = 0xff00       // takes the command out of such a word
};

// What the driver may play music on. It looks for an MT-32 and then for an
// AdLib, and plays none if it finds neither. The PC speaker plays the sound
// effects in any case.
enum SfxDeviceMask {
  kSfxDeviceNone = 0x00,  // no music
  kSfxDeviceAny = 0xff    // whatever there is
};

// For kSfxEnableSound. This is only about the sound effects, not the music.
// While they are off they go on unheard.
enum SfxSoundEnable {
  kSfxSoundOff = 0x00,
  kSfxSoundOn = 0xff
};

// The music. Scores 1 to 3 play over and over, the others end by themselves.
enum SfxScore {
  kSfxScoreOceanSting = 0,      // Ocean's logo
  kSfxScoreTitleTheme = 1,      // title and pilot list; list after a flight
  kSfxScoreMainMenu = 2,        // main menu
  kSfxScoreMissionControl = 3,  // campaign pages
  kSfxScorePromotion = 4,       // promotion
  kSfxScoreWarEnding = 5        // end of the war in Europe
};

// The volumes of the music. The title theme starts quietly and gets louder
// with each page on the way to the menus.
enum SfxMasterVolume {
  kSfxVolumeTitle = 160,
  kSfxVolumeCheyenneMountain = 180,
  kSfxVolumeTacticalAirCommand = 200,
  kSfxVolumePilotLog = 220,
  kSfxVolumeFull = 240
};

// The two channels for sound effects. The PC speaker plays one tone at a
// time, so channel 1 drowns channel 0 while both have something to play.
enum SfxCueChannel {
  kSfxChannelEngine = 0,  // engine, explosions, the end of a flight
  kSfxChannelEvent = 1    // warnings, weapons and keys
};

// The sound effects. The code counts with some of them, so keep the order of
// the engine, the blasts and the four hits.
enum SfxCue {
  kSfxCueNone = 0x00,             // silence
  kSfxCueEngineInaudible = 0x01,  // no engine to hear, from outside and more
                                  // than 80 units (320 ft) up
  kSfxCueEngineOutside = 0x02,    // engine from outside
  kSfxCueEngineCockpit = 0x03,    // engine from the cockpit
  kSfxCueAttackTone = 0x04,       // an enemy fighter attacks; beeps faster
                                  // the straighter it points at the player
  kSfxCueAutopilot = 0x05,        // autopilot on, or levelling the wings
  kSfxCueBlastFar = 0x06,         // explosion, farthest; 0x07..0x0c are
                                  // the steps in between
  kSfxCueBlastNear = 0x0d,        // explosion, nearest
  kSfxCueStallWarning = 0x0e,     // stall
  kSfxCueChime = 0x0f,            // new message on the panel; option key;
                                  // missile coming, head-to-head
  kSfxCueKeyClick = 0x10,         // a key was taken
  kSfxCueSelect = 0x11,           // weapon selected
  kSfxCueTargetLock = 0x12,       // new target locked
  kSfxCueCannon = 0x13,           // a round from the cannon
  kSfxCueDecoy = 0x14,            // chaff or a flare
  kSfxCueLaunch = 0x15,           // missile launched
  kSfxCuePeerHitTarget = 0x16,    // head-to-head: the opponent has hit the
                                  // target
  kSfxCuePeerHitOther = 0x17,     // or something else that scores
  kSfxCueHitTarget = 0x18,        // head-to-head: the player has hit the
                                  // target
  kSfxCueHitOther = 0x19,         // or something else that scores
  kSfxCueTouchdown = 0x1a,        // wheels on the ground
  kSfxCueFireAlarm = 0x1b,        // fire; nothing is heard over it until
                                  // the pilot ejects
  kSfxCueDebriefCrashed = 0x1c,   // after the flight: crashed
  kSfxCueDebriefNuked = 0x1d,     // after the flight: a nuclear strike
  kSfxCueDebriefOther = 0x1e      // after the flight: any other end
};

// What the player wants to hear, in bits 6 and 7 of the flight options in
// the pilot log. With neither set the engine is silent and the other sound
// effects are heard. The music of the menus plays in every mode.
enum SoundMode {
  kSoundModeAllSounds = 0x40,
  kSoundModeSilent = 0x80
};

// Sends a command that needs no second word.
uint32_t Sfx(uint16_t command);

// Sends a command for one of the channels, with its second word.
#define SfxCue(command, word) g_sfx_driver_far_ptr((command), (word))

#endif  // RETAL_M_SFX_H
