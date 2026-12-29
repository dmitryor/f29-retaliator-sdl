// m_math.h: Integer and fixed-point arithmetic, trigonometry, the random
// stream and the CRC. Pure functions of their arguments, except Random, which
// advances the one shared generator.
//
// The game computes in 16-bit two's-complement words that wrap, widening to
// 32 bits only across a multiply or divide. The helpers here name those
// operations so that C code states each width, wrap and rounding explicitly
// instead of relying on integer promotion.
//
// A helper named for an instruction (SarI16, Imul16, RorU16) gives that
// instruction's 286 result in portable C; the original's instruction is
// quoted beside it where the C differs in shape. A helper named ...Inline is
// the expanded form of a function of the same name, for a hot loop.
#ifndef RETAL_M_MATH_H
#define RETAL_M_MATH_H

#include <stdint.h>

#include "retal.h"
#include "m_value.h"

// Wrapping and saturating 16-bit arithmetic.

// Sum modulo 2^16, as a signed word.
#define AddI16(left, right) ((int16_t)((uint16_t)(left) + (uint16_t)(right)))

// Difference modulo 2^16, as a signed word.
#define SubI16(left, right) ((int16_t)((uint16_t)(left) - (uint16_t)(right)))

// Two's-complement negation. NegI16(INT16_MIN) is INT16_MIN.
#define NegI16(value) ((int16_t)(0u - (uint16_t)(value)))

// Magnitude as an unsigned word. AbsI16(INT16_MIN) is 0x8000.
static inline uint16_t AbsI16(int16_t value) {
  return value < 0 ? (uint16_t)NegI16(value) : (uint16_t)value;
}

// Moves `current` toward `target` by `step` without passing it. The step is
// applied with a wrapping add or subtract before the comparison, so a step
// that carries `current` across the signed range is not caught by the clamp.
static inline int16_t MoveTowardI16(int16_t current, int16_t target,
                                    uint16_t step) {
  int16_t candidate;

  if (current <= target) {
    candidate = AddI16(current, (int16_t)step);
    if (candidate > target) {
      candidate = target;
    }
  } else {
    candidate = SubI16(current, (int16_t)step);
    if (candidate < target) {
      candidate = target;
    }
  }
  return candidate;
}

// center - extent (`sub ax, bx` / `jno`), or INT16_MIN when the signed
// subtraction overflows, either way.
static inline int16_t SatSubI16(int16_t center, uint16_t extent) {
  int32_t result = (int32_t)center - (int16_t)extent;

  return result < INT16_MIN || result > INT16_MAX ? INT16_MIN : (int16_t)result;
}

// center + extent (`add ax, bx` / `jno`), or INT16_MAX when the signed
// addition overflows, either way.
static inline int16_t SatAddI16(int16_t center, uint16_t extent) {
  int32_t result = (int32_t)center + (int16_t)extent;

  return result < INT16_MIN || result > INT16_MAX ? INT16_MAX : (int16_t)result;
}

// Bytes and words of a wider value.

// High byte of a 16-bit value.
#define HiU8(value) ((uint8_t)((uint16_t)(value) >> 8))

// Adds `delta` to the high byte, wrapping within it; the low byte is
// unchanged.
static inline uint16_t AddHiU8(uint16_t value, uint8_t delta) {
  return (value & 0x00ff) | ((uint16_t)(HiU8(value) + delta) << 8);
}

// HiU16 is the high word of a 32-bit pattern; JoinU32 builds the pattern
// from its high and low words.
#define HiU16(bits) ((uint16_t)((uint32_t)(bits) >> 16))
#define JoinU32(hi, lo) (((uint32_t)(uint16_t)(hi) << 16) | (uint16_t)(lo))

// High word of a signed 32-bit value.
static inline int16_t HiI16(int32_t value) {
  return (uint32_t)value >> 16;
}

// High word of a 32-bit value after a left shift by `count`.
#define HiI16Shl(value, count) \
  ((int16_t)(((uint32_t)(int32_t)(value) << (uint8_t)(count)) >> 16))

// Shifts and rotates.

// Arithmetic (sign-preserving) right shift by `count`, `sar ax, cl`: the 286
// masks the count to five bits, and fifteen or more leave only sign bits.
static inline int16_t SarI16(int16_t value, uint8_t count) {
  count &= 31;
  return (int16_t)(value >> (count > 15 ? 15 : count));
}

// Arithmetic right shift by 1 and by 2, and of a 32-bit value by 1.
static inline int16_t SarI16_1(int16_t value) {
  return (int16_t)(value >> 1);
}
static inline int16_t SarI16_2(int16_t value) {
  return (int16_t)(value >> 2);
}
static inline int32_t SarI32_1(int32_t value) {
  return value >> 1;
}

// Arithmetic right shift of a 32-bit pattern by 8: each byte moves down one
// place and the sign extends, as the original does at render3d.inc
// c0e9..c0f1.
static inline int32_t SarI32_8(uint32_t bits) {
  return (int32_t)bits >> 8;
}

// The SarHi8_n family takes the high byte of a word as a signed byte, shifts
// it right arithmetically by n, and sign-extends the result to a word: a
// coarse signed value, in -128 >> n .. 127 >> n, from a 16-bit coordinate
// (`mov al, ah` / `sar al, n` / `cbw`).
static inline int16_t SarHi8_1(uint16_t value) {
  return (int16_t)((int8_t)(value >> 8) >> 1);
}

static inline int16_t SarHi8_2(int16_t value) {
  return (int16_t)((int8_t)((uint16_t)value >> 8) >> 2);
}

static inline int16_t SarHi8_3(int16_t value) {
  return (int16_t)((int8_t)((uint16_t)value >> 8) >> 3);
}

// Arithmetic right shift of the whole word by 3, then the high byte of that
// result sign-extended to a word: value >> 11, the same value as SarHi8_3 by
// a different instruction sequence.
static inline int16_t SarI16_3Hi(int16_t value) {
  return (int16_t)(int8_t)((uint16_t)(value >> 3) >> 8);
}

// A triangle wave from a counter: logical shift of the word right by 1,
// arithmetic shift of the resulting low byte right by 2, then its absolute
// value. As `value` counts through 512 steps the result rises from 0 to 31
// over the first 256 and falls from 32 to 1 over the rest.
static inline uint8_t AbsSarLo8_2(uint16_t value) {
  int8_t low = (int8_t)(uint8_t)(value >> 1);

  low = (int8_t)(low >> 2);
  return (uint8_t)(low < 0 ? -low : low);
}

// Rotates a word right, `ror` by CL: the count is masked to five bits, then
// taken modulo the width.
static inline uint16_t RorU16(uint16_t value, uint8_t count) {
  count = (uint8_t)((count & 31) % 16);
  return (uint16_t)((value >> count) | (value << ((16 - count) & 15)));
}

// Multiplication and division.

// Signed 16 x 16 -> 32, `imul bx`.
static inline int32_t Imul16(int16_t left, int16_t right) {
  return (int32_t)left * right;
}

// High word of the signed 16 x 16 product (DX after `imul bx`).
static inline int16_t Imul16Hi(int16_t left, int16_t right) {
  return (int16_t)((uint32_t)Imul16(left, right) >> 16);
}

// Unsigned 16 x 16 -> 32, `mul bx`.
static inline uint32_t Mul16(uint16_t left, uint16_t right) {
  return (uint32_t)left * right;
}

// Signed 16 x 16 product shifted left by 1. If one factor is an Fp1_15, the
// high word of this is the other factor times it (m_value.h).
static inline uint32_t Imul16Shl1(int16_t left, int16_t right) {
  return (uint32_t)Imul16(left, right) << 1;
}

// The product of a value and an Fp1_15 coefficient (or of two coefficients):
// the high word of the signed product shifted left by 1. It rounds toward
// negative infinity, and -1 times -1 wraps to -1. Imul16Q15Inline is the
// same expression expanded in place.
int16_t Imul16Q15(int16_t left, int16_t right);
#define Imul16Q15Inline(left, right) \
  ((int16_t)HiU16((uint32_t)Imul16((left), (right)) << 1))

// Square of the low byte taken as a signed byte, as a 16-bit result
// (`imul al`). The high byte of `value` is ignored.
static inline int16_t Imul8Sq(int16_t value) {
  int16_t low = (int8_t)(uint8_t)value;

  return (int16_t)(low * low);
}

// The dot product of `vector` with a row of coefficients: a three-term sum
// of signed products, modulo 2^32.
uint32_t ScalarProduct(const Vec3 *vector, const Fp1_15Vec3 *coefficients);

// ScalarProduct expanded in place. The terms are added in another order,
// which the modulo-2^32 sum does not observe.
static inline uint32_t ScalarProductInline(const Vec3 *vector,
                                           const Fp1_15Vec3 *coefficients) {
  return (uint32_t)Imul16(vector->x, coefficients->x) +
         (uint32_t)Imul16(vector->y, coefficients->y) +
         (uint32_t)Imul16(vector->z, coefficients->z);
}

// Signed 32 / 16 -> 16, the processor's IDIV. The caller guarantees that the
// quotient fits: a zero divisor or a quotient outside int16_t raises the
// divide fault. The renderer lets that happen on purpose. The original's
// handler for the fault then gives up the mesh being drawn and goes back to
// whoever asked for it (DivideOverflowHandler, f85a), and MeshDivideFault in
// r_render3d.c does the same with longjmp. Outside a mesh it returns, and the
// result here is the low 16 bits of the quotient.
void MeshDivideFault(void);
static inline int16_t Idiv32x16(int32_t numerator, int16_t denominator) {
  int32_t quotient;

  if (denominator == 0) {
    MeshDivideFault();
    return 0;
  }
  if (numerator == INT32_MIN && denominator == -1) {
    MeshDivideFault();
    return 0;
  }
  quotient = numerator / denominator;
  if (quotient < INT16_MIN || quotient > INT16_MAX) {
    MeshDivideFault();
  }
  return (int16_t)quotient;
}

// Signed 32 / 16 rounded toward zero, computed on unsigned magnitudes so it
// never faults on overflow: the quotient is truncated to its low 16 bits.
// The denominator must not be zero.
int16_t Div32x16(int32_t numerator, int16_t denominator);

// Whether Idiv32x16(numerator, denominator) is safe: false for a zero
// denominator, and for a denominator below 0x100 in magnitude or negative,
// true exactly when the quotient fits in int16_t. A denominator of 0x100 or
// more is assumed to fit without examining the numerator. Nothing here calls
// it.
uint8_t IdivFits(int32_t numerator, int16_t denominator);

// Processor-flag predicates.

// These reproduce a branch the original takes on a flag whose meaning has no
// direct C spelling.

// The parity flag after `test value, mask` with a two-bit mask: true when
// the two selected bits are equal, both clear or both set.
static inline uint8_t ParityEvenBits2(uint8_t value, uint8_t mask) {
  value &= mask;
  return value == 0 || value == mask;
}

// Unaligned little-endian words.

// A 16-bit word at a byte address, aligned or not, assembled byte by byte
// so the host's alignment and byte order do not matter.
static inline uint16_t LoadLe16(const void *bytes) {
  const uint8_t *at = (const uint8_t *)bytes;

  return (uint16_t)(at[0] | (at[1] << 8));
}

static inline void StoreLe16(void *bytes, uint16_t value) {
  uint8_t *at = (uint8_t *)bytes;

  at[0] = (uint8_t)value;
  at[1] = (uint8_t)(value >> 8);
}

static inline int16_t LoadLeI16(const void *bytes) {
  return (int16_t)LoadLe16(bytes);
}

// Trigonometry.

// The sine table followed by the tangent table (m_math.c). An angle is the
// byte offset of its entry.
extern const uint16_t kTrigTable[];

// Sine and cosine of `angle` as Fp1_15 values. The angle may be more than a
// full turn. Pass an even one: an odd angle reads one byte from each of two
// entries and gives nonsense, as in the original.
int16_t TrigSin(Angle angle);
int16_t TrigCos(Angle angle);

// TrigSin and TrigCos expanded in place.
#define TrigSinInline(angle) \
  ((int16_t)LoadLe16((const uint8_t *)kTrigTable + ((angle) & kAngleMask)))
#define TrigCosInline(angle)                                           \
  ((int16_t)LoadLe16((const uint8_t *)kTrigTable + kAngleQuarterTurn + \
                     ((angle) & kAngleMask)))

// Tangent of `angle` as an Fp1_15 value, for angles from 0 up to but
// excluding 0x100 (45 degrees), where it is below 1. Returns 0 for any other
// angle.
int16_t TrigTan(Angle angle);

// The angle of the vector (x, y), measured from the +x axis toward +y, in
// 0..0x7fe. The result is even: the search rounds down to a table entry, so
// the resolution is 1/1024 of a turn. (0, 0) gives 0x100, 45 degrees.
Angle Atan2(int16_t y, int16_t x);

// Random numbers.

// The last number drawn. The whole game draws from this one sequence, which
// starts at 0. An extra call anywhere changes every random event after it, and
// two calls in another order get each other's numbers.
extern uint16_t g_last_random;

// Returns the next random word: 75 * (last + 1) mod 65537, where 65536 is
// kept as 0.
uint16_t Random(void);

// Checksums and encodings.

// The XMODEM CRC (CRC-16/CCITT, polynomial 0x1021, initial value 0, no
// reflection) of `length` bytes.
uint16_t CalculateCRC16(const uint8_t *bytes, uint16_t length);

// The two-character name of a cell in an 8 x 8 grid. `packed` holds one
// coordinate in each byte, and the top three bits of each select the cell.
// The result is two ASCII characters: a digit '1'..'8' in its low byte, from
// the coordinate in `packed`'s high byte, and a letter 'A'..'H' in its high
// byte, from the coordinate in `packed`'s low byte.
uint16_t EncodeSectorCode(uint16_t packed);

#endif  // RETAL_M_MATH_H
