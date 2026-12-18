// Copyright 2026 Nam Nguyen
// SPDX-License-Identifier: Apache-2.0

// Scalar stage helpers shared by every encode path, plus the stage-level
// entry points used by the benchmarks.
//
// The arithmetic mirrors s2geometry v0.14 (Apache-2.0) operation for
// operation: S1Angle::Degrees, S2LatLng::ToPoint, S2::XYZtoFaceUV,
// S2::UVtoST (quadratic projection), S2::STtoIJ and S2CellId::FromFaceIJ.
// This file must be compiled with -ffp-contract=off: the reference library
// does not fuse any multiply-add in this pipeline (checked by disassembling
// Homebrew's libs2 on arm64), so neither may we.

#ifndef S2X_SRC_INTERNAL_STAGES_H_
#define S2X_SRC_INTERNAL_STAGES_H_

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "src/internal/hilbert_table.h"

namespace s2x {
namespace internal {

inline constexpr int kMaxLevel = 30;
inline constexpr int kLimitIJ = 1 << kMaxLevel;
inline constexpr int kPosBits = 2 * kMaxLevel + 1;
// sin and cos of x exactly as the reference computes them. With Apple clang,
// the reference's sin(x); cos(x) pair is compiled into __sincos_stret (seen in
// Homebrew's libs2), which is not bit-identical to separate sin() and cos()
// calls (~0.2% of random arguments differ). Clang would usually merge the pair
// here too, but call __sincos explicitly so parity doesn't depend on it.
// Other platforms: separate calls, as in s2's S1Angle::SinCos (verify on each
// new platform with the parity tests).
inline void SinCos(double x, double* s, double* c) {
#if defined(__APPLE__)
  __sincos(x, s, c);
#else
  *s = std::sin(x);
  *c = std::cos(x);
#endif
}

// S2LatLng::FromDegrees(lat, lng).ToPoint()
inline void LatLngToXYZ(double lat_deg, double lng_deg, double* x, double* y,
                        double* z) {
  const double phi = (M_PI / 180) * lat_deg;
  const double theta = (M_PI / 180) * lng_deg;
  double sin_phi, cos_phi, sin_theta, cos_theta;
  SinCos(phi, &sin_phi, &cos_phi);
  SinCos(theta, &sin_theta, &cos_theta);
  *x = cos_theta * cos_phi;
  *y = sin_theta * cos_phi;
  *z = sin_phi;
}

// S2::XYZtoFaceUV: face = LargestAbsComponent (+3 if negative), then the
// per-face divisions of S2::ValidFaceXYZtoUV.
inline int XYZtoFaceUV(double x, double y, double z, double* u, double* v) {
  const double ax = std::fabs(x), ay = std::fabs(y), az = std::fabs(z);
  int face = ax > ay ? (ax > az ? 0 : 2) : (ay > az ? 1 : 2);
  const double p[3] = {x, y, z};
  if (p[face] < 0) face += 3;
  switch (face) {
    case 0: *u =  y / x; *v =  z / x; break;
    case 1: *u = -x / y; *v =  z / y; break;
    case 2: *u = -x / z; *v = -y / z; break;
    case 3: *u =  z / x; *v =  y / x; break;
    case 4: *u =  z / y; *v = -x / y; break;
    default: *u = -y / z; *v = -x / z; break;
  }
  return face;
}

// S2::UVtoST, quadratic projection.
inline double UVtoST(double u) {
  if (u >= 0) return 0.5 * std::sqrt(1 + 3 * u);
  return 1 - 0.5 * std::sqrt(1 - 3 * u);
}

// S2::STtoIJ. !(s > 0) also catches NaN.
inline int STtoIJ(double s) {
  if (!(s > 0)) return 0;
  return std::min(static_cast<int>(kLimitIJ * s), kLimitIJ - 1);
}

// S2CellId::FromFaceIJ(face, i, j).id()
inline uint64_t FromFaceIJ(int face, int i, int j) {
  uint64_t n = static_cast<uint64_t>(face) << (kPosBits - 1);
  uint64_t bits = static_cast<uint64_t>(face & kSwapMask);
  constexpr int kMask = (1 << kLookupBits) - 1;
  for (int k = 7; k >= 0; --k) {
    bits += static_cast<uint64_t>((i >> (k * kLookupBits)) & kMask)
            << (kLookupBits + 2);
    bits += static_cast<uint64_t>((j >> (k * kLookupBits)) & kMask) << 2;
    bits = kLookupPos[bits];
    n |= (bits >> 2) << (k * 2 * kLookupBits);
    bits &= (kSwapMask | kInvertMask);
  }
  return n * 2 + 1;
}

inline uint64_t EncodeOne(double lat_deg, double lng_deg) {
  double x, y, z, u, v;
  LatLngToXYZ(lat_deg, lng_deg, &x, &y, &z);
  const int face = XYZtoFaceUV(x, y, z, &u, &v);
  return FromFaceIJ(face, STtoIJ(UVtoST(u)), STtoIJ(UVtoST(v)));
}

// Stage-level entry points (array in, array out), for per-stage benchmarks.
// Stage 1: lat/lng degrees -> unit xyz (scalar libm trig).
void StageTrig(const double* lat_deg, const double* lng_deg, double* x,
               double* y, double* z, size_t n);
// Stage 2: xyz -> face, i, j (Highway-vectorized).
void StageProjectHwy(const double* x, const double* y, const double* z,
                     int32_t* face, int32_t* i, int32_t* j, size_t n);
// Stage 2, scalar version.
void StageProjectScalar(const double* x, const double* y, const double* z,
                        int32_t* face, int32_t* i, int32_t* j, size_t n);
// Stage 3: face, i, j -> cell id (scalar lookup table).
void StageHilbert(const int32_t* face, const int32_t* i, const int32_t* j,
                  uint64_t* out, size_t n);

}  // namespace internal
}  // namespace s2x

#endif  // S2X_SRC_INTERNAL_STAGES_H_
