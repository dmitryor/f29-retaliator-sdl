// m_value.h: The fixed-point scalars, vectors and matrix that several domains
// share. Values and layouts only; the arithmetic on them is in m_math.h.
//
// Positions are in world units of four feet, 1320 to the mile. x grows east
// and z north. y is height and grows downward, so an altitude above the
// ground is a negative y.
#ifndef RETAL_M_VALUE_H
#define RETAL_M_VALUE_H

#include <stdint.h>

#include "retal.h"

#pragma pack(push, 1)

// Signed 16.16 fixed point, stored little-endian as the original stores it:
// `f` is the fraction word and `i` the integer word, while `bits` is the
// whole 32-bit value for arithmetic that carries between the two.
typedef union Fp16_16 {
  struct {
    uint16_t f;
    int16_t i;
  };
  uint32_t bits;
} Fp16_16;

// A coordinate in whole world units: the integer word of an Fp16_16
// position component.
typedef int16_t WorldCoordinate;

// Signed 1.15 fixed-point coefficient in [-1, 1): -32768 is -1 and 32767 is
// just under +1. Sines, cosines and matrix elements have this type. The high
// word of a product with one is half the true result. Imul16Q15 (m_math.h)
// puts that right, but positions relative to the camera (Entity.view) are
// left at half scale.
typedef int16_t Fp1_15;

// A vector of whole units.
typedef struct Vec3 {
  int16_t x;
  int16_t y;
  int16_t z;
} Vec3;

// A vector of 1.15 coefficients: a direction, or one row of a Mat3.
typedef struct Fp1_15Vec3 {
  Fp1_15 x;
  Fp1_15 y;
  Fp1_15 z;
} Fp1_15Vec3;

// A position with a 16.16 component per axis.
typedef struct FpVec3 {
  Fp16_16 x;
  Fp16_16 y;
  Fp16_16 z;
} FpVec3;

// An orientation: a body's three axes, each a direction in world space.
// Models have y growing downward as the world does, so `up`, their y axis,
// points down in a level body.
typedef struct Mat3 {
  Fp1_15Vec3 right;
  Fp1_15Vec3 up;
  Fp1_15Vec3 forward;
} Mat3;

#pragma pack(pop)

// Where the player's aircraft is and which way it points.
typedef struct PlayerPose {
  FpVec3 position;
  Angle pitch;    // grows as the nose goes up
  Angle heading;  // grows anticlockwise from north
  Angle roll;     // grows as the right wing goes up
} PlayerPose;

#endif  // RETAL_M_VALUE_H
