// Copyright 2026 Nam Nguyen
// SPDX-License-Identifier: Apache-2.0

// Point generators for the parity tests. Each returns lat/lng in degrees.

#ifndef S2X_TESTS_ADVERSARIAL_H_
#define S2X_TESTS_ADVERSARIAL_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace s2x_test {

struct Points {
  std::vector<double> lat, lng;
  void Add(double a, double b) {
    lat.push_back(a);
    lng.push_back(b);
  }
  size_t size() const { return lat.size(); }
};

// Uniform on the sphere (lat = asin(2U-1), lng uniform in [-180, 180)).
Points UniformSphere(size_t n, uint64_t seed);
// Gaussian blobs around a few fixed centres (stand-in for real, clustered data).
Points Clustered(size_t n, uint64_t seed);

// Vertices and edge midpoints of random cells at every level 0..30, each
// perturbed by -ulps..+ulps in lat and lng.
Points CellBoundaries(int cells_per_level, int ulps, uint64_t seed);
// Points where two |xyz| components tie (face edges) and cube corners,
// perturbed by a few ulps.
Points FaceEdges(int samples, int ulps, uint64_t seed);
// Poles, antimeridian, the equator / prime meridian, and signed zeros and
// tiny values, each perturbed by a few ulps.
Points SpecialLines(int samples, int ulps, uint64_t seed);
// Integer-degree grid and E7-quantized coordinates (common in real data).
Points QuantizedGrid(uint64_t seed);
// Out-of-range but finite lat/lng values (s2 does not normalize them).
Points OutOfRange();
// NaN and +/-inf combined with ordinary values.
Points NonFinite();

}  // namespace s2x_test

#endif  // S2X_TESTS_ADVERSARIAL_H_
