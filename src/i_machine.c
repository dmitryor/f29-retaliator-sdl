// i_machine.c: The emulated PC (i_machine.h): turns the host's clock into
// timer interrupts and display frames, and passes the sound driver's port
// accesses on.

#include "i_machine.h"

#include <stdlib.h>
#include <string.h>

#include "i_audio.h"
#include "i_host.h"
#include "i_ports.h"
#include "i_vga.h"

enum {
  // How often the host is asked for input: every 1 ms at most.
  kEventPollNs = 1000000,
  // The most time that one service makes up for: 100 ms. If more has passed,
  // the game was not running (the process was suspended, or a debugger held
  // it), and the rest is dropped (ServiceOnce).
  kMaxCatchUpNs = 100000000,
  // How long one port access takes: 1 us, about as on a PC. The sound driver
  // waits for its devices by reading a port so many times, so the time has to
  // pass here too.
  kPortAccessNs = 1000
};

// Times are in nanoseconds of the machine's own time, except start_ns.
typedef struct Machine {
  uint64_t start_ns;  // the host's time at which the machine's was 0
  uint64_t now_ns;
  uint64_t next_timer_ns;
  uint64_t timer_period_ns;
  uint64_t next_retrace_ns;  // when the next picture goes to the host
  uint64_t next_poll_ns;     // when the host is next asked for input
  // The time for the sound devices. It runs ahead of now_ns by kPortAccessNs
  // for each port access since now_ns last moved.
  uint64_t bus_ns;
  MachineIrqHandler timer_handler;
  uint8_t started;
  uint8_t in_service;    // a service is running, so do not start another
  uint16_t idle_streak;  // services in a row in which nothing happened
  uint32_t pixels[kVgaWidth * kVgaHeight];
} Machine;

static Machine g_machine;

// Starts the clock the first time the game touches the machine, with the
// timer at the BIOS's rate.
static void StartIfNeeded(void) {
  if (g_machine.started) {
    return;
  }
  g_machine.started = 1;
  g_machine.start_ns = HostNowNs();
  MachineSetTimerDivisor(0);
  g_machine.next_retrace_ns = VgaFramePeriodNs() - 1;
}

void MachineSetTimerDivisor(uint16_t divisor) {
  uint32_t count = divisor == 0 ? 0x10000u : divisor;

  g_machine.timer_period_ns = (uint64_t)count * 1000000000u / kPitHz;
  g_machine.next_timer_ns = g_machine.now_ns + g_machine.timer_period_ns;
}

void MachineSetTimerHandler(MachineIrqHandler handler) {
  StartIfNeeded();
  g_machine.timer_handler = handler;
}

uint64_t MachineNowNs(void) {
  return g_machine.now_ns;
}

// Counts a port access and returns the time at which it happens.
static uint64_t BusTime(void) {
  g_machine.bus_ns += kPortAccessNs;
  if (g_machine.bus_ns < g_machine.now_ns) {
    g_machine.bus_ns = g_machine.now_ns;
  }
  return g_machine.bus_ns;
}

// All port accesses go to the sound devices, because only the sound driver
// makes any. The rate of the timer interrupt, which a PC sets through a port
// too, is set by MachineSetTimerDivisor.
void PortOut(uint16_t port, uint8_t value) {
  AudioPortOut(port, value, BusTime());
}

uint8_t PortIn(uint16_t port) {
  return AudioPortIn(port, BusTime());
}

void MachineInitialize(HostOptions *options) {
  enum AudioCards cards = kAudioCardAdlib;
  const char *value;

  while ((value = HostTakeOption(options, "--sound")) != 0) {
    cards = strcmp(value, "none") == 0      ? kAudioCardNone
            : strcmp(value, "speaker") == 0 ? kAudioCardSpeaker
                                            : kAudioCardAdlib;
  }
  AudioReset(cards);
}

void MachineQuit(void) {
  HostExit(0);
}

// Runs the timer interrupts and display frames due by `until`, in the order
// of their times. While each one runs, the clock stands at its own time.
// Returns 1 if there were any.
static uint8_t RunEventsUntil(uint64_t until) {
  uint8_t ran = 0;

  for (;;) {
    uint64_t timer = g_machine.next_timer_ns;
    uint64_t retrace = g_machine.next_retrace_ns;

    if (timer <= retrace && timer <= until) {
      ran = 1;
      g_machine.now_ns = timer;
      VgaSetTime(timer);
      g_machine.next_timer_ns += g_machine.timer_period_ns;
      if (g_machine.timer_handler != 0) {
        g_machine.timer_handler();
      }
    } else if (retrace <= until) {
      ran = 1;
      // The picture for the host is taken once a frame, in the last
      // nanosecond of the pause between two frames (the vertical retrace).
      // A page or a palette that the game has set during that pause is
      // therefore in it.
      g_machine.now_ns = retrace;
      VgaSetTime(retrace);
      g_machine.next_retrace_ns += VgaFramePeriodNs();
      VgaScanOut(g_machine.pixels);
      HostPresent(g_machine.pixels);
    } else {
      break;
    }
  }
  g_machine.now_ns = until;
  VgaSetTime(until);
  return ran;
}

// Brings the machine up to the host's time: takes the host's input if it is
// time to, then runs what is due. Returns 1 if anything happened: a key, an
// interrupt or a frame.
static uint8_t ServiceOnce(void) {
  uint64_t now = HostNowNs() - g_machine.start_ns;
  uint8_t keyed = 0;
  uint8_t ran;

  // After a long absence, making up for all of it would make the game jump
  // ahead and pile up sound that is long out of date. So all but the last
  // 100 ms are taken off the clock, as if they had not passed.
  if (now > g_machine.now_ns + kMaxCatchUpNs) {
    g_machine.start_ns += now - (g_machine.now_ns + kMaxCatchUpNs);
    now = g_machine.now_ns + kMaxCatchUpNs;
  }

  if (now < g_machine.now_ns) {
    now = g_machine.now_ns;
  }
  if (now >= g_machine.next_poll_ns) {
    g_machine.next_poll_ns = now + kEventPollNs;
    keyed = HostPollEvents();
  }
  ran = RunEventsUntil(now);
  AudioAdvanceTo(now);
  return (uint8_t)(keyed | ran);
}

// Sleeps until the next interrupt or frame, or for 1 ms (kEventPollNs) if
// that is sooner, so that input is not kept waiting. Then runs what is due.
static void Wait(void) {
  uint64_t now = g_machine.now_ns;
  uint64_t next = g_machine.next_timer_ns < g_machine.next_retrace_ns
                      ? g_machine.next_timer_ns
                      : g_machine.next_retrace_ns;

  if (next > now + kEventPollNs) {
    next = now + kEventPollNs;
  }
  HostSleepNs(next > now ? next - now : 0);
  (void)ServiceOnce();
}

void MachineService(void) {
  StartIfNeeded();
  if (g_machine.in_service) {
    return;  // called from the interrupt handler
  }
  g_machine.in_service = 1;
  if (ServiceOnce()) {
    g_machine.idle_streak = 0;
  } else if (++g_machine.idle_streak >= 16) {
    // The game is in a loop, waiting for something that only time can bring.
    g_machine.idle_streak = 0;
    Wait();
  }
  g_machine.in_service = 0;
}

void MachineIdle(void) {
  StartIfNeeded();
  if (g_machine.in_service) {
    return;
  }
  g_machine.in_service = 1;
  (void)ServiceOnce();
  Wait();
  g_machine.idle_streak = 0;
  g_machine.in_service = 0;
}
