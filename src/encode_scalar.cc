// Copyright 2026 Nam Nguyen
// SPDX-License-Identifier: Apache-2.0

// Batched scalar port of the reference (parity-safe baseline) and the scalar
// stage functions.

#include "s2x/encode.h"
#include "src/internal/stages.h"

namespace s2x {

void encode_scalar(const double* lat_deg, const double* lng_deg, uint64_t* out,
                   size_t n) {
  for (size_t k = 0; k < n; ++k) {
    out[k] = internal::EncodeOne(lat_deg[k], lng_deg[k]);
  }
}

void encode(const double* lat_deg, const double* lng_deg, uint64_t* out,
            size_t n) {
  encode_hwy(lat_deg, lng_deg, out, n);
}

namespace internal {

void StageTrig(const double* lat_deg, const double* lng_deg, double* x,
               double* y, double* z, size_t n) {
  for (size_t k = 0; k < n; ++k) {
    LatLngToXYZ(lat_deg[k], lng_deg[k], &x[k], &y[k], &z[k]);
  }
}

void StageProjectScalar(const double* x, const double* y, const double* z,
                        int32_t* face, int32_t* i, int32_t* j, size_t n) {
  for (size_t k = 0; k < n; ++k) {
    double u, v;
    face[k] = XYZtoFaceUV(x[k], y[k], z[k], &u, &v);
    i[k] = STtoIJ(UVtoST(u));
    j[k] = STtoIJ(UVtoST(v));
  }
}

void StageHilbert(const int32_t* face, const int32_t* i, const int32_t* j,
                  uint64_t* out, size_t n) {
  for (size_t k = 0; k < n; ++k) out[k] = FromFaceIJ(face[k], i[k], j[k]);
}

}  // namespace internal
}  // namespace s2x
