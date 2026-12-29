// a_profile.h: What the profile switches do in a flight: fly a fixed scenario,
// time it, and print the result. a_fly.c is the one file that includes this,
// because the code calls functions that are private to it.
//
// The flight loop calls the Profile functions at fixed places. If CMake's
// RETAL_PROFILE is off, RETAL_PROFILE_OUTPUT is 0 and each of them is an empty
// macro. If it is on, there are four switches. Each flies a number of frames
// and then ends the program:
//
//   /P  a banked arc, moved and drawn, never shown
//   /A  the same arc on the screen, with the view keys working
//   /G  the complete flight loop, with ticks of a fixed length, never shown
//   /L  the complete flight as it is played, timed by the timer interrupt
#ifndef RETAL_A_PROFILE_H
#define RETAL_A_PROFILE_H

#if RETAL_PROFILE_OUTPUT

#include <stdint.h>

#include "a_fly.h"
#include "c_pilot.h"
#include "cockpit.h"
#include "i_dos.h"
#include "i_input.h"
#include "i_irq.h"
#include "r_frame.h"
#include "r_view.h"
#include "retal.h"
#include "s_player.h"
#include "s_sortie.h"
#include "v_text.h"
#include "v_video.h"

enum {
  // The scenario counts every frame as five ticks, whatever time it really
  // took. The two constants say the same: 0x500 is 5 << 8.
  kProfileFrameTicks = 5,
  kProfileFrameDelta = 0x0500,
  // A bank of 45 degrees to the right, 0x10000 being the full circle. Banks to
  // the left are positive.
  kProfileRollRawRight45 = 0xe000,
  // Nose 5.6 degrees down, so that the banked aircraft flies an arc and not a
  // level circle. Zulu Alert's own 22.5 degrees would bring it to the ground
  // within 600 frames.
  kProfilePitchRawArc = 0xfc00,
  kProfileLineCapacity = 128
};

// The frames flown, and the timer interrupts that drawing the last one took.
static uint16_t g_profile_frame_count;
static uint16_t g_profile_render_interrupts;
static TimerState g_profile_render_start;
// port-only: with /G the flight runs without the timer, and the ticks are
//   counted here. These are the periods that have passed since the flight last
//   took them.
static uint16_t g_profile_pending_periods;
// port-only: with /L, the timer interrupts of the whole flight, as two 16-bit
//   words, and the count at the end of the last frame.
static uint16_t g_live_interrupts_low;
static uint16_t g_live_interrupts_high;
static uint16_t g_live_previous_interrupt;

// A raw 16-bit angle as its trig-table offset.
static uint16_t AngleIndexFromRaw(uint16_t raw) {
  return (uint16_t)((raw >> 5) & kAngleEvenMask);
}

// The scenario's attitude: banked 45 degrees to the right, with the nose a
// little down.
static void ApplyProfileArcAttitude(void) {
  g_flight.roll_raw = kProfileRollRawRight45;
  g_player.roll = AngleIndexFromRaw(g_flight.roll_raw);
  g_flight.pitch_raw = kProfilePitchRawArc;
  g_player.pitch = AngleIndexFromRaw(g_flight.pitch_raw);
}

// One frame of the flight model for the scenario, always five ticks long. The
// g-strain counts on odd ticks only.
static void StepProfilePhysics(uint16_t *game_tick) {
  uint16_t tick;

  for (tick = 1; tick <= kProfileFrameTicks; ++tick) {
    if (((uint16_t)(*game_tick + tick) & 1) != 0) {
      FlightModelIntegrateGStrain();
    }
  }
  *game_tick = (uint16_t)(*game_tick + kProfileFrameTicks);
  g_frame_delta = kProfileFrameDelta;
  g_game_tick_periods_elapsed = 0;
  FlightModelStep();
  FlightModelUpdateWarZoneFlag();
}

// Draws one frame of the scenario: the scene, and the cockpit over it.
static void DrawProfileFrame(void) {
  ViewSetup(kViewModeCockpit);
  // The flight options are zero unless /X set the ground grid.
  FlightFrameDrawFixed(g_pilot_log.layout.flight_options);
  CockpitRenderView(kViewModeCockpit);
}

// The same in the view that is selected.
static void DrawWatchFrame(void) {
  uint16_t mode = g_view.mode;

  ViewSetup(mode);
  FlightFrameDrawFixed(g_pilot_log.layout.flight_options);
  CockpitRenderView(mode);
}

// The closing lines have the form of retal-c's, so that the two can be
// compared.
//
// Each of these appends to a line at `out` and returns where it ends.
static char *ProfileText(char *out, const char *text) {
  while (*text != '\0') {
    *out++ = *text++;
  }
  return out;
}

static char *ProfileUnsigned(char *out, uint16_t value) {
  char digits[6];

  FormatUnsignedDecimal(value, digits);
  return ProfileText(out, digits);
}

static char *ProfileSigned(char *out, int16_t value) {
  uint16_t magnitude = (uint16_t)value;

  if (value < 0) {
    *out++ = '-';
    // Negate as unsigned: -INT16_MIN does not fit in an int16_t.
    magnitude = (uint16_t)(0u - magnitude);
  }
  return ProfileUnsigned(out, magnitude);
}

static char *ProfileHex16(char *out, uint16_t value) {
  static const char kDigits[] = "0123456789abcdef";
  uint16_t shift = 12;

  for (;;) {
    *out++ = kDigits[(value >> shift) & 0x0f];
    if (shift == 0) {
      return out;
    }
    shift = (uint8_t)(shift - 4);
  }
}

// The scenes drawn, if they are counted (retal.h).
static char *ProfileRenderedCount(char *out) {
#if RETAL_FRAME_COUNTERS
  out = ProfileUnsigned(out, g_flight_frame_result.rendered_count);
  out = ProfileText(out, " rendered, ");
#endif  // RETAL_FRAME_COUNTERS
  return out;
}

// /P: flies the arc without the timer, shows nothing, and prints where the
// aircraft ends up. Returns 1 if that is what was asked for. The place agrees
// with retal-c's only if the arithmetic, the order of the calls and the random
// numbers do.
static uint16_t ProfileRunSampledFlight(void) {
  uint16_t frames = g_flight_session.profile_frames;
  uint16_t iteration;
  uint16_t game_tick = 0;
  char line[kProfileLineCapacity];
  char *out = line;

  if (frames == 0) {
    return 0;
  }
  InitializePlayerFlight(0);
  ApplyProfileArcAttitude();
  // One frame first, to build the scene's trees, as in retal-c.
  DrawProfileFrame();
  for (iteration = 0; iteration < frames; ++iteration) {
    StepProfilePhysics(&game_tick);
    DrawProfileFrame();
  }
  PlatformRestore();
  out = ProfileText(out, "retal-c flight profile: ");
  out = ProfileUnsigned(out, frames);
  out = ProfileText(out, " frames, ");
  out = ProfileRenderedCount(out);
  out = ProfileText(out, "hdg ");
  out = ProfileHex16(out, g_player.heading);
  out = ProfileText(out, " roll ");
  out = ProfileHex16(out, g_player.roll);
  out = ProfileText(out, " pitch ");
  out = ProfileHex16(out, g_player.pitch);
  out = ProfileText(out, " pos ");
  out = ProfileSigned(out, g_player.position.x.i);
  *out++ = ',';
  out = ProfileSigned(out, g_player.position.y.i);
  *out++ = ',';
  out = ProfileSigned(out, g_player.position.z.i);
  *out = '\0';
  DosPuts(line);
  return 1;
}

// /A: flies the arc on the screen, and returns 1 if that is what was asked for.
// Esc ends it.
static uint16_t ProfileRunWatchedFlight(void) {
  uint16_t frames = g_flight_session.arc_watch_frames;
  uint16_t iteration;
  uint16_t game_tick = 0;

  if (frames == 0) {
    return 0;
  }
  InitializePlayerFlight(0);
  ApplyProfileArcAttitude();
  g_view.mode = kViewModeCockpit;
  DrawWatchFrame();
  FlipPageAndUpdatePalette();
  for (iteration = 0; iteration < frames; ++iteration) {
    uint16_t key = IrqServicesReadKeyboardInput();
    uint16_t previous_mode = g_view.mode;

    if (key == kKeyEscape) {
      break;
    }
    if (key != KEYBOARD_NO_KEY && ViewApplyKey(key)) {
      if (previous_mode != g_view.mode) {
        InvalidatePanelPageCaches();
      }
    }
    StepProfilePhysics(&game_tick);
    DrawWatchFrame();
    FlipPageAndUpdatePalette();
  }
  g_profile_frame_count = frames;
  return 1;
}

// /G runs without the timer.
static uint16_t ProfileOwnsTimer(void) {
  return g_flight_session.game_profile_frames != 0;
}

// /G and /L fly the arc too, but through the flight loop.
static void ProfileSetAttitude(void) {
  if (g_flight_session.game_profile_frames != 0 ||
      g_flight_session.live_flight_frames != 0) {
    ApplyProfileArcAttitude();
  }
}

// Before the first frame.
static void ProfileBeginFlight(uint16_t *frame_ticks) {
  TimerState now;

  g_profile_frame_count = 0;
  g_profile_pending_periods = 0;
  g_live_interrupts_low = 0;
  g_live_interrupts_high = 0;
  if (g_flight_session.game_profile_frames != 0) {
    *frame_ticks = kProfileFrameTicks;
  }
  if (g_flight_session.live_flight_frames != 0) {
    IrqServicesSnapshotTimer(&now);
    g_live_previous_interrupt = now.interrupt_count;
  }
}

// /G: moves the clock on by five ticks, as the timer interrupt would.
static void ProfileBeginFrame(uint16_t *frame_tick) {
  uint16_t tick;

  if (g_flight_session.game_profile_frames == 0) {
    return;
  }
  for (tick = 0; tick < kProfileFrameTicks; ++tick) {
    uint16_t old_tick = *frame_tick;

    ++*frame_tick;
    g_profile_pending_periods |= old_tick ^ *frame_tick;
    if ((*frame_tick & 1) != 0) {
      FlightModelIntegrateGStrain();
    }
  }
  g_game_tick = *frame_tick;
}

// /G: the periods of the clock above, in place of the timer interrupt's.
static void ProfileReplaceTickPeriods(void) {
  if (g_flight_session.game_profile_frames != 0) {
    g_game_tick_periods_elapsed = g_profile_pending_periods;
    g_profile_pending_periods = 0;
  }
}

// These two stand round everything that is drawn.
static void ProfileRenderStart(void) {
  IrqServicesSnapshotTimer(&g_profile_render_start);
}

static void ProfileRenderEnd(void) {
  TimerState now;

  IrqServicesSnapshotTimer(&now);
  g_profile_render_interrupts =
      now.interrupt_count - g_profile_render_start.interrupt_count;
  ++g_profile_frame_count;
}

// /L: adds the frame's timer interrupts to the total.
static void ProfileFrameEnd(void) {
  if (g_flight_session.live_flight_frames != 0) {
    TimerState now;
    uint16_t previous_total = g_live_interrupts_low;

    IrqServicesSnapshotTimer(&now);
    g_live_interrupts_low += now.interrupt_count - g_live_previous_interrupt;
    if (g_live_interrupts_low < previous_total) {
      ++g_live_interrupts_high;
    }
    g_live_previous_interrupt = now.interrupt_count;
  }
}

// Whether /G or /L has flown its last frame.
static uint16_t ProfileIsDone(void) {
  return (g_flight_session.live_flight_frames != 0 &&
          g_profile_frame_count >= g_flight_session.live_flight_frames) ||
         (g_flight_session.game_profile_frames != 0 &&
          g_profile_frame_count >= g_flight_session.game_profile_frames);
}

// /G: goes on to the next frame without showing this one, which would wait for
// the screen's retrace.
static uint16_t ProfileSkipsFlip(void) {
  if (g_flight_session.game_profile_frames == 0) {
    return 0;
  }
  DisplayUpdatePaletteEffect(g_mission_palette, g_flight.load_strain);
  return 1;
}

static void ProfileReportFailure(uint16_t status) {
  char line[kProfileLineCapacity];
  char *out = ProfileText(line, "retal-c flight failed: ");

  out = ProfileUnsigned(out, status);
  *out = '\0';
  DosPuts(line);
}

// The closing line, and with /L a second one with the time.
static void ProfileReportFlight(void) {
  char line[kProfileLineCapacity];
  char *out = ProfileText(line, "retal-c flight complete: ");

  out = ProfileUnsigned(out, g_profile_frame_count);
  out = ProfileText(out, " frame(s), ");
  out = ProfileRenderedCount(out);
  out = ProfileUnsigned(out, g_profile_render_interrupts);
  out = ProfileText(out, " render IRQs");
  *out = '\0';
  DosPuts(line);
  if (g_flight_session.live_flight_frames != 0) {
    out = ProfileText(line, "retal-c live timer: ");
    out = ProfileUnsigned(out, g_live_interrupts_high);
    *out++ = ':';
    out = ProfileUnsigned(out, g_live_interrupts_low);
    out = ProfileText(out, " IRQs, divisor ");
    out = ProfileUnsigned(out, RETAL_PIT_DIVISOR);
    *out = '\0';
    DosPuts(line);
  }
}

#else

#define ProfileRunSampledFlight() 0
#define ProfileRunWatchedFlight() 0
#define ProfileOwnsTimer() 0
#define ProfileSetAttitude()
#define ProfileBeginFlight(frame_ticks)
#define ProfileBeginFrame(frame_tick)
#define ProfileReplaceTickPeriods()
#define ProfileRenderStart()
#define ProfileRenderEnd()
#define ProfileFrameEnd()
#define ProfileIsDone() 0
#define ProfileSkipsFlip() 0
#define ProfileReportFailure(status)
#define ProfileReportFlight()

#endif  // RETAL_PROFILE_OUTPUT

#endif  // RETAL_A_PROFILE_H
