// Copyright 2026 Nam Nguyen
// SPDX-License-Identifier: Apache-2.0

// Hilbert-curve lookup table for FromFaceIJ, built at compile time with the
// same recursion as s2geometry's InitLookupCell (s2cell_id.cc, Apache-2.0).

#ifndef S2X_SRC_INTERNAL_HILBERT_TABLE_H_
#define S2X_SRC_INTERNAL_HILBERT_TABLE_H_

#include <array>
#include <cstdint>

namespace s2x {
namespace internal {

inline constexpr int kLookupBits = 4;
inline constexpr int kSwapMask = 0x01;
inline constexpr int kInvertMask = 0x02;

namespace hilbert_detail {

// kPosToIJ[orientation][pos] -> ij, kPosToOrientation[pos] -> modifier.
inline constexpr int kPosToIJ[4][4] = {
    {0, 1, 3, 2},  // canonical order:    (0,0), (0,1), (1,1), (1,0)
    {0, 2, 3, 1},  // axes swapped:       (0,0), (1,0), (1,1), (0,1)
    {3, 2, 0, 1},  // bits inverted:      (1,1), (1,0), (0,0), (0,1)
    {3, 1, 0, 2},  // swapped & inverted: (1,1), (0,1), (0,0), (1,0)
};
inline constexpr int kPosToOrientation[4] = {kSwapMask, 0, 0,
                                             kInvertMask + kSwapMask};

using Table = std::array<uint16_t, 1 << (2 * kLookupBits + 2)>;

constexpr void InitCell(int level, int i, int j, int orig_orientation, int pos,
                        int orientation, Table& t) {
  if (level == kLookupBits) {
    const int ij = (i << kLookupBits) + j;
    t[(ij << 2) + orig_orientation] =
        static_cast<uint16_t>((pos << 2) + orientation);
    return;
  }
  ++level;
  i <<= 1;
  j <<= 1;
  pos <<= 2;
  const int* r = kPosToIJ[orientation];
  for (int k = 0; k < 4; ++k) {
    InitCell(level, i + (r[k] >> 1), j + (r[k] & 1), orig_orientation, pos + k,
             orientation ^ kPosToOrientation[k], t);
  }
}

constexpr Table MakeTable() {
  Table t{};
  for (int o = 0; o < 4; ++o) InitCell(0, 0, 0, o, 0, o, t);
  return t;
}

}  // namespace hilbert_detail

// Maps "iiiijjjjoo" (4 bits of i, 4 bits of j, 2 orientation bits) to
// "ppppppppoo" (8 Hilbert position bits, new orientation).
inline constexpr hilbert_detail::Table kLookupPos = hilbert_detail::MakeTable();

}  // namespace internal
}  // namespace s2x

#endif  // S2X_SRC_INTERNAL_HILBERT_TABLE_H_
