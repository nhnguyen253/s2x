// Copyright 2026 Nam Nguyen
// SPDX-License-Identifier: Apache-2.0

// Highway SIMD encode path with runtime dispatch.
//
// Points are processed in blocks of kBlock:
//   1. trig  (scalar libm, per point)  lat/lng -> x, y, z
//   2. projection (SIMD)               x, y, z -> face, i, j
//   3. Hilbert (scalar table, per point) face, i, j -> cell id
// Stage 2 uses only lane-wise IEEE operations (abs, compare, select, div,
// sqrt, mul, add, truncating convert), each bit-identical to its scalar
// counterpart, and no MulAdd: the reference does not fuse multiply-adds.

#undef HWY_TARGET_INCLUDE
#define HWY_TARGET_INCLUDE "src/encode_hwy.cc"
#include "hwy/foreach_target.h"  // IWYU pragma: keep
#include "hwy/highway.h"
#include "src/internal/stages.h"

HWY_BEFORE_NAMESPACE();
namespace s2x {
namespace HWY_NAMESPACE {
namespace hn = hwy::HWY_NAMESPACE;

// xyz -> face, i, j for points [0, n). n need not be a multiple of the lane
// count: the remainder goes through the scalar code.
void ProjectImpl(const double* HWY_RESTRICT px, const double* HWY_RESTRICT py,
                 const double* HWY_RESTRICT pz, int32_t* HWY_RESTRICT pface,
                 int32_t* HWY_RESTRICT pi, int32_t* HWY_RESTRICT pj,
                 size_t n) {
  const hn::ScalableTag<double> d;
  const hn::RebindToSigned<decltype(d)> di;   // int64 lanes
  const hn::Rebind<int32_t, decltype(d)> d32;  // same lane count, int32
  const size_t N = hn::Lanes(d);

  const auto zero = hn::Zero(d);
  const auto one = hn::Set(d, 1.0);
  const auto half = hn::Set(d, 0.5);
  const auto three = hn::Set(d, 3.0);
  const auto limit = hn::Set(d, static_cast<double>(internal::kLimitIJ));
  const auto max_ij = hn::Set(di, internal::kLimitIJ - 1);

  // UVtoST then STtoIJ, both branches computed and selected per lane.
  auto to_ij = [&](decltype(zero) u) {
    const auto s_pos = hn::Mul(half, hn::Sqrt(hn::Add(one, hn::Mul(three, u))));
    const auto s_neg =
        hn::Sub(one, hn::Mul(half, hn::Sqrt(hn::Sub(one, hn::Mul(three, u)))));
    const auto s = hn::IfThenElse(hn::Ge(u, zero), s_pos, s_neg);
    const auto positive = hn::Gt(s, zero);  // false for NaN, like !(s > 0)
    // s is finite and positive wherever positive is set, so the product is
    // in range; other lanes are zeroed below.
    const auto t = hn::IfThenElseZero(positive, hn::Mul(limit, s));
    auto ij = hn::Min(hn::ConvertTo(di, t), max_ij);
    return hn::DemoteTo(d32, ij);
  };

  size_t k = 0;
  for (; k + N <= n; k += N) {
    const auto x = hn::LoadU(d, px + k);
    const auto y = hn::LoadU(d, py + k);
    const auto z = hn::LoadU(d, pz + k);
    const auto ax = hn::Abs(x), ay = hn::Abs(y), az = hn::Abs(z);

    // LargestAbsComponent: ax > ay ? (ax > az ? 0 : 2) : (ay > az ? 1 : 2)
    const auto x_gt_y = hn::Gt(ax, ay);
    const auto is_x = hn::And(x_gt_y, hn::Gt(ax, az));
    const auto is_y = hn::AndNot(x_gt_y, hn::Gt(ay, az));
    const auto c = hn::IfThenElse(is_x, x, hn::IfThenElse(is_y, y, z));
    const auto neg = hn::Lt(c, zero);  // face += 3

    // Numerators per face (see internal::XYZtoFaceUV):
    //   0: u= y, v= z   1: u=-x, v= z   2: u=-x, v=-y
    //   3: u= z, v= y   4: u= z, v=-x   5: u=-y, v=-x
    // Negating before dividing is exact, so (-a)/b == -(a/b) bit for bit.
    const auto nx = hn::Neg(x), ny = hn::Neg(y);
    const auto u_num = hn::IfThenElse(
        is_x, hn::IfThenElse(neg, z, y),
        hn::IfThenElse(is_y, hn::IfThenElse(neg, z, nx),
                       hn::IfThenElse(neg, ny, nx)));
    const auto v_num = hn::IfThenElse(
        is_x, hn::IfThenElse(neg, y, z),
        hn::IfThenElse(is_y, hn::IfThenElse(neg, nx, z),
                       hn::IfThenElse(neg, nx, ny)));
    const auto u = hn::Div(u_num, c);
    const auto v = hn::Div(v_num, c);

    // face = axis + 3 * neg, computed in double and converted exactly.
    const auto axis = hn::IfThenElse(
        is_x, zero, hn::IfThenElse(is_y, one, hn::Set(d, 2.0)));
    const auto face = hn::Add(axis, hn::IfThenElseZero(neg, three));

    hn::StoreU(hn::DemoteTo(d32, hn::ConvertTo(di, face)), d32, pface + k);
    hn::StoreU(to_ij(u), d32, pi + k);
    hn::StoreU(to_ij(v), d32, pj + k);
  }
  for (; k < n; ++k) {
    double u, v;
    pface[k] = internal::XYZtoFaceUV(px[k], py[k], pz[k], &u, &v);
    pi[k] = internal::STtoIJ(internal::UVtoST(u));
    pj[k] = internal::STtoIJ(internal::UVtoST(v));
  }
}

const char* TargetNameImpl() { return hwy::TargetName(HWY_TARGET); }

}  // namespace HWY_NAMESPACE
}  // namespace s2x
HWY_AFTER_NAMESPACE();

#if HWY_ONCE
namespace s2x {

HWY_EXPORT(ProjectImpl);
HWY_EXPORT(TargetNameImpl);

namespace {
constexpr size_t kBlock = 256;
}  // namespace

void encode_hwy(const double* lat_deg, const double* lng_deg, uint64_t* out,
                size_t n) {
  HWY_ALIGN double x[kBlock], y[kBlock], z[kBlock];
  HWY_ALIGN int32_t face[kBlock], i[kBlock], j[kBlock];
  const auto project = HWY_DYNAMIC_POINTER(ProjectImpl);
  for (size_t base = 0; base < n; base += kBlock) {
    const size_t m = n - base < kBlock ? n - base : kBlock;
    internal::StageTrig(lat_deg + base, lng_deg + base, x, y, z, m);
    project(x, y, z, face, i, j, m);
    internal::StageHilbert(face, i, j, out + base, m);
  }
}

const char* encode_hwy_target() {
  return HWY_DYNAMIC_DISPATCH(TargetNameImpl)();
}

namespace internal {
void StageProjectHwy(const double* x, const double* y, const double* z,
                     int32_t* face, int32_t* i, int32_t* j, size_t n) {
  HWY_DYNAMIC_DISPATCH(ProjectImpl)(x, y, z, face, i, j, n);
}
}  // namespace internal

}  // namespace s2x
#endif  // HWY_ONCE
