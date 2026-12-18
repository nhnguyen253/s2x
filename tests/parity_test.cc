// Copyright 2026 Nam Nguyen
// SPDX-License-Identifier: Apache-2.0

// Parity tests: every s2x kernel, on every Highway target this binary was
// built for and this CPU supports, must reproduce
//   S2CellId(S2LatLng::FromDegrees(lat, lng)).id()
// bit for bit. Set S2X_PARITY_N to change the number of uniform points.

#include <cinttypes>
#include <cstdio>
#include <algorithm>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

#include "gtest/gtest.h"
#include "hwy/targets.h"
#include "s2/s2cell_id.h"
#include "s2/s2latlng.h"
#include "s2x/encode.h"
#include "tests/adversarial.h"

namespace s2x_test {
namespace {

std::string HexFloat(double x) {
  char buf[64];
  std::snprintf(buf, sizeof buf, "%a (%.17g)", x, x);
  return buf;
}

std::string Hex(uint64_t x) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "0x%016" PRIx64, x);
  return buf;
}

using Kernel = std::function<void(const double*, const double*, uint64_t*,
                                  size_t)>;

struct NamedKernel {
  std::string name;
  int64_t hwy_target;  // 0 = not a Highway kernel
  Kernel fn;
};

std::vector<NamedKernel> AllKernels() {
  std::vector<NamedKernel> ks;
  ks.push_back({"scalar", 0, s2x::encode_scalar});
  for (int64_t t : hwy::SupportedAndGeneratedTargets()) {
    const std::string tn = hwy::TargetName(t);
    ks.push_back({"hwy/" + tn, t, s2x::encode_hwy});
    ks.push_back({"encode/" + tn, t, s2x::encode});
  }
  return ks;
}

uint64_t Reference(double lat, double lng) {
  return S2CellId(S2LatLng::FromDegrees(lat, lng)).id();
}

// Runs every kernel on the points and expects zero mismatches.
void ExpectParity(const Points& p, const char* what) {
  const size_t n = p.size();
  std::vector<uint64_t> ref(n), got(n);
  for (size_t k = 0; k < n; ++k) ref[k] = Reference(p.lat[k], p.lng[k]);
  for (const auto& k : AllKernels()) {
    if (k.hwy_target) hwy::SetSupportedTargetsForTest(k.hwy_target);
    std::fill(got.begin(), got.end(), ~uint64_t{0});
    k.fn(p.lat.data(), p.lng.data(), got.data(), n);
    size_t bad = 0;
    for (size_t i = 0; i < n; ++i) {
      if (got[i] == ref[i]) continue;
      if (++bad <= 10) {
        ADD_FAILURE() << what << " [" << k.name << "] mismatch at " << i
                      << ": lat=" << HexFloat(p.lat[i])
                      << " lng=" << HexFloat(p.lng[i]) << " ref=" << Hex(ref[i])
                      << " got=" << Hex(got[i]);
      }
    }
    EXPECT_EQ(bad, 0u) << what << " [" << k.name << "] " << bad << " of " << n
                       << " points differ";
    hwy::SetSupportedTargetsForTest(0);
  }
}

size_t ParityN() {
  const char* s = std::getenv("S2X_PARITY_N");
  return s ? std::strtoull(s, nullptr, 10) : 10000000;
}

TEST(Parity, ListsKernels) {
  std::string names;
  for (const auto& k : AllKernels()) names += k.name + " ";
  std::printf("kernels: %s\n", names.c_str());
  std::printf("encode_hwy_target(): %s\n", s2x::encode_hwy_target());
  EXPECT_GE(AllKernels().size(), 3u);
}

TEST(Parity, UniformSphere) {
  ExpectParity(UniformSphere(ParityN(), 1), "uniform");
}
TEST(Parity, Clustered) { ExpectParity(Clustered(2000000, 2), "clustered"); }
TEST(Parity, CellBoundaries) {
  ExpectParity(CellBoundaries(200, 4, 3), "cell-boundaries");
}
TEST(Parity, FaceEdges) { ExpectParity(FaceEdges(2000, 4, 4), "face-edges"); }
TEST(Parity, SpecialLines) {
  ExpectParity(SpecialLines(2000, 4, 5), "special-lines");
}
TEST(Parity, QuantizedGrid) { ExpectParity(QuantizedGrid(6), "quantized"); }
TEST(Parity, OutOfRange) { ExpectParity(OutOfRange(), "out-of-range"); }

// NaN/inf: s2 produces NaN in some of x, y, z. Every comparison with NaN is
// false, so the face argmax falls through to z (face 2 or 5), NaN u/v reach
// STtoIJ, and !(s > 0) clamps them to 0. We match that rather than reject the
// input.
TEST(Parity, NonFinite) { ExpectParity(NonFinite(), "non-finite"); }

// Small and odd sizes, unaligned starts and block boundaries exercise the
// SIMD remainder handling and the 256-point blocking.
TEST(Parity, SizesAndAlignment) {
  const Points base = UniformSphere(4096, 7);
  std::vector<size_t> sizes;
  for (size_t n = 0; n <= 67; ++n) sizes.push_back(n);
  for (size_t n : {255, 256, 257, 511, 512, 513, 1000, 4093}) sizes.push_back(n);
  for (size_t offset = 0; offset < 3; ++offset) {
    for (size_t n : sizes) {
      Points p;
      p.lat.assign(base.lat.begin() + offset, base.lat.begin() + offset + n);
      p.lng.assign(base.lng.begin() + offset, base.lng.begin() + offset + n);
      // Copy into a buffer shifted by one double to break alignment.
      Points q;
      q.lat.resize(n + 1);
      q.lng.resize(n + 1);
      std::copy(p.lat.begin(), p.lat.end(), q.lat.begin() + 1);
      std::copy(p.lng.begin(), p.lng.end(), q.lng.begin() + 1);
      for (const auto& k : AllKernels()) {
        if (k.hwy_target) hwy::SetSupportedTargetsForTest(k.hwy_target);
        std::vector<uint64_t> got(n + 2, 0xdeadbeef);
        k.fn(q.lat.data() + 1, q.lng.data() + 1, got.data() + 1, n);
        EXPECT_EQ(got[0], 0xdeadbeefu) << k.name << " wrote before out";
        EXPECT_EQ(got[n + 1], 0xdeadbeefu) << k.name << " wrote past n=" << n;
        for (size_t i = 0; i < n; ++i) {
          ASSERT_EQ(got[i + 1], Reference(p.lat[i], p.lng[i]))
              << k.name << " n=" << n << " offset=" << offset << " i=" << i;
        }
        hwy::SetSupportedTargetsForTest(0);
      }
    }
  }
}

}  // namespace
}  // namespace s2x_test
