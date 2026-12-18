// Copyright 2026 Nam Nguyen
// SPDX-License-Identifier: Apache-2.0

#include "tests/adversarial.h"

#include <cmath>
#include <limits>
#include <random>

#include "s2/s2cell.h"
#include "s2/s2cell_id.h"
#include "s2/s2latlng.h"
#include "s2/s2point.h"

namespace s2x_test {
namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

// x moved by `steps` ulps (negative = towards -inf).
double Ulps(double x, int steps) {
  for (; steps > 0; --steps) x = std::nextafter(x, kInf);
  for (; steps < 0; ++steps) x = std::nextafter(x, -kInf);
  return x;
}

void AddPerturbed(Points& p, double lat, double lng, int ulps) {
  for (int a = -ulps; a <= ulps; ++a) {
    for (int b = -ulps; b <= ulps; ++b) p.Add(Ulps(lat, a), Ulps(lng, b));
  }
}

void AddPoint(Points& p, const S2Point& pt, int ulps) {
  const S2LatLng ll(pt);
  AddPerturbed(p, ll.lat().degrees(), ll.lng().degrees(), ulps);
}

S2Point RandomPoint(std::mt19937_64& rng) {
  std::uniform_real_distribution<double> u(0, 1);
  const double lat = std::asin(2 * u(rng) - 1) * 180 / M_PI;
  const double lng = 360 * u(rng) - 180;
  return S2LatLng::FromDegrees(lat, lng).ToPoint();
}

}  // namespace

Points UniformSphere(size_t n, uint64_t seed) {
  std::mt19937_64 rng(seed);
  std::uniform_real_distribution<double> u(0, 1);
  Points p;
  p.lat.reserve(n);
  p.lng.reserve(n);
  for (size_t k = 0; k < n; ++k) {
    p.Add(std::asin(2 * u(rng) - 1) * 180 / M_PI, 360 * u(rng) - 180);
  }
  return p;
}

Points Clustered(size_t n, uint64_t seed) {
  // Rough city-like centres, including one near the antimeridian and one at
  // high latitude.
  static const double kCentres[][2] = {
      {40.7128, -74.0060}, {51.5074, -0.1278}, {35.6762, 139.6503},
      {-33.8688, 151.2093}, {-17.7134, 178.0650}, {64.1466, -21.9426},
      {1.3521, 103.8198},  {-23.5505, -46.6333}};
  std::mt19937_64 rng(seed);
  std::uniform_int_distribution<int> pick(0, 7);
  std::normal_distribution<double> g(0, 0.05);  // ~5 km
  Points p;
  p.lat.reserve(n);
  p.lng.reserve(n);
  for (size_t k = 0; k < n; ++k) {
    const auto& c = kCentres[pick(rng)];
    p.Add(c[0] + g(rng), c[1] + g(rng));
  }
  return p;
}

Points CellBoundaries(int cells_per_level, int ulps, uint64_t seed) {
  std::mt19937_64 rng(seed);
  Points p;
  for (int level = 0; level <= S2CellId::kMaxLevel; ++level) {
    for (int c = 0; c < cells_per_level; ++c) {
      const S2Cell cell(S2CellId(RandomPoint(rng)).parent(level));
      for (int k = 0; k < 4; ++k) {
        const S2Point a = cell.GetVertex(k), b = cell.GetVertex(k + 1);
        AddPoint(p, a, ulps);
        AddPoint(p, (a + b).Normalize(), ulps);
      }
    }
  }
  return p;
}

Points FaceEdges(int samples, int ulps, uint64_t seed) {
  std::mt19937_64 rng(seed);
  std::uniform_real_distribution<double> t(-1, 1);
  Points p;
  // Cube corners.
  for (int sx : {-1, 1})
    for (int sy : {-1, 1})
      for (int sz : {-1, 1}) AddPoint(p, S2Point(sx, sy, sz).Normalize(), ulps);
  // Points with two equal-magnitude components (a face edge).
  for (int s = 0; s < samples; ++s) {
    const double w = t(rng);
    for (int sa : {-1, 1}) {
      for (int sb : {-1, 1}) {
        AddPoint(p, S2Point(sa, sb, w).Normalize(), ulps);  // |x| == |y|
        AddPoint(p, S2Point(sa, w, sb).Normalize(), ulps);  // |x| == |z|
        AddPoint(p, S2Point(w, sa, sb).Normalize(), ulps);  // |y| == |z|
      }
    }
  }
  // lng = +/-45, +/-135 exactly (x == y up to trig rounding).
  for (int s = 0; s < samples; ++s) {
    const double lat = 90 * t(rng);
    for (double lng : {45.0, -45.0, 135.0, -135.0})
      AddPerturbed(p, lat, lng, ulps);
  }
  return p;
}

Points SpecialLines(int samples, int ulps, uint64_t seed) {
  std::mt19937_64 rng(seed);
  std::uniform_real_distribution<double> t(-1, 1);
  Points p;
  const double tiny[] = {0.0, -0.0, 5e-324, -5e-324, 2.2250738585072014e-308,
                         -2.2250738585072014e-308, 1e-300, -1e-300};
  for (double a : tiny)
    for (double b : tiny) p.Add(a, b);
  for (int s = 0; s < samples; ++s) {
    const double lat = 90 * t(rng), lng = 180 * t(rng);
    for (double pole : {90.0, -90.0}) AddPerturbed(p, pole, lng, ulps);
    for (double am : {180.0, -180.0}) AddPerturbed(p, lat, am, ulps);
    AddPerturbed(p, 0.0, lng, ulps);  // equator
    AddPerturbed(p, lat, 0.0, ulps);  // prime meridian
    AddPerturbed(p, lat, 90.0, ulps);
    AddPerturbed(p, lat, -90.0, ulps);
  }
  for (double lat : {90.0, -90.0, 0.0, -0.0})
    for (double lng : {180.0, -180.0, 0.0, -0.0, 90.0, -90.0, 45.0})
      AddPerturbed(p, lat, lng, ulps);
  return p;
}

Points QuantizedGrid(uint64_t seed) {
  Points p;
  for (int lat = -90; lat <= 90; ++lat)
    for (int lng = -180; lng <= 180; ++lng) p.Add(lat, lng);
  std::mt19937_64 rng(seed);
  std::uniform_int_distribution<int64_t> la(-900000000, 900000000);
  std::uniform_int_distribution<int64_t> lo(-1800000000, 1800000000);
  for (int k = 0; k < 200000; ++k) p.Add(la(rng) * 1e-7, lo(rng) * 1e-7);
  return p;
}

Points OutOfRange() {
  Points p;
  const double big[] = {90.5,  -90.5, 91,   -91,  180.5, -180.5, 270,
                        -270,  360,   -360, 540,  -720,  1e5,    -1e5,
                        1e10,  1e15,  1e300, -1e300, 1.7976931348623157e308};
  const double normal[] = {0, 12.5, -45, 89.9, -179.9};
  for (double b : big) {
    for (double n : normal) {
      p.Add(b, n);
      p.Add(n, b);
    }
    for (double b2 : big) p.Add(b, b2);
  }
  return p;
}

Points NonFinite() {
  Points p;
  const double odd[] = {kNaN, -kNaN, kInf, -kInf};
  const double normal[] = {0, -0.0, 12.5, -45, 90, -90, 180, -180, 1e300};
  for (double o : odd) {
    for (double n : normal) {
      p.Add(o, n);
      p.Add(n, o);
    }
    for (double o2 : odd) p.Add(o, o2);
  }
  return p;
}

}  // namespace s2x_test
