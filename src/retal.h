// retal.h: The project header: what every module may assume. A compile-time
// assertion, the angle type, and the frame-counter switch.
#ifndef RETAL_H
#define RETAL_H

#include <stdint.h>

// Compile-time assertion; `name` labels the failure.
#define STATIC_ASSERT(condition, name) _Static_assert(condition, #name)

// An angle on the game's circle of 0x800 units: 0x100 is 45 degrees and
// 0x400 half a turn. Mask with kAngleMask after arithmetic to stay on the
// circle. An angle is also a byte offset into the trigonometry tables, whose
// samples are 16-bit words, so lookups normally use even angles (m_math.h).
typedef uint16_t Angle;

enum {
  kAngleQuarterTurn = 0x0200,
  kAngleHalfTurn = 0x0400,
  kAngleMask = 0x07ff,     // brings an angle back onto the circle
  kAngleEvenMask = 0x07fe  // the same, and makes it even
};

// A time in game ticks. The clock counts 100 of them a second. For part of a
// second write the ticks themselves.
#define SECONDS(seconds) ((seconds) * 100)

// RETAL_COUNT(counter) increments a diagnostic frame counter (Entities
// examined, in view, out of view and drawn; ground dots drawn). The profile
// switches print some of them. With RETAL_FRAME_COUNTERS=0 the fields remain,
// so layouts do not change, but nothing counts.
#ifndef RETAL_FRAME_COUNTERS
#define RETAL_FRAME_COUNTERS 1
#endif
#if RETAL_FRAME_COUNTERS
#define RETAL_COUNT(counter) (++(counter))
#else
#define RETAL_COUNT(counter) ((void)0)
#endif

#endif  // RETAL_H
