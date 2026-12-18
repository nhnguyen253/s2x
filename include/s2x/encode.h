// Copyright 2026 Nam Nguyen
// SPDX-License-Identifier: Apache-2.0

// Batched lat/lng -> leaf S2CellId encoding.
//
// Every function here returns, for each point k, exactly
//   S2CellId(S2LatLng::FromDegrees(lat_deg[k], lng_deg[k])).id()
// as computed by the s2geometry reference library on the same platform.
// Inputs and output are structure-of-arrays; the arrays may be unaligned.

#ifndef S2X_ENCODE_H_
#define S2X_ENCODE_H_

#include <cstddef>
#include <cstdint>

namespace s2x {

// Best available implementation for this CPU.
void encode(const double* lat_deg, const double* lng_deg, uint64_t* out,
            size_t n);

// Batched scalar port of the reference: the parity-safe baseline.
void encode_scalar(const double* lat_deg, const double* lng_deg, uint64_t* out,
                   size_t n);

// Highway SIMD path with runtime dispatch (projection vectorized; trig and
// Hilbert are still scalar per point).
void encode_hwy(const double* lat_deg, const double* lng_deg, uint64_t* out,
                size_t n);

// Name of the Highway target encode_hwy dispatches to, e.g. "NEON" or "AVX2".
const char* encode_hwy_target();

}  // namespace s2x

#endif  // S2X_ENCODE_H_
