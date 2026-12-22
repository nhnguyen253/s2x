// Copyright 2026 Nam Nguyen
// SPDX-License-Identifier: Apache-2.0

// Cross-platform reference check: does s2geometry give the same cell IDs for
// the same inputs on different platforms (compiler + math library)?
//
//   ref_ids gen <points.bin>               write the test point families
//   ref_ids encode <points.bin> <ids.bin>  reference (and s2x) IDs per point
//
// Generate the points once, on one machine, and copy the file: the random
// generators use std:: distributions whose output differs between standard
// libraries, so regenerating elsewhere would give different inputs. Compare
// two ids files with tools/compare_ids.py.
//
// File formats (little-endian):
//   points.bin: "S2XPTS1\0", u32 families, then per family:
//               u32 name_len, name, u64 n, n lat doubles, n lng doubles
//   ids.bin:    "S2XIDS1\0", u32 families, then per family:
//               u32 name_len, name, u64 n, n reference ids
//               (s2x is checked against the reference in-process; mismatches
//               are printed but not stored)

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "s2/s2cell_id.h"
#include "s2/s2latlng.h"
#include "s2x/encode.h"
#include "tests/adversarial.h"

namespace {

using s2x_test::Points;

struct Family {
  std::string name;
  Points pts;
};

[[noreturn]] void Die(const char* msg) {
  std::fprintf(stderr, "ref_ids: %s\n", msg);
  std::exit(1);
}

void Write(FILE* f, const void* p, size_t n) {
  if (std::fwrite(p, 1, n, f) != n) Die("write failed");
}
void Read(FILE* f, void* p, size_t n) {
  if (std::fread(p, 1, n, f) != n) Die("read failed (truncated file?)");
}

void WriteName(FILE* f, const std::string& s) {
  const uint32_t len = static_cast<uint32_t>(s.size());
  Write(f, &len, 4);
  Write(f, s.data(), len);
}
std::string ReadName(FILE* f) {
  uint32_t len;
  Read(f, &len, 4);
  std::string s(len, '\0');
  Read(f, s.data(), len);
  return s;
}

int Gen(const char* path) {
  using namespace s2x_test;
  // Same families and seeds as tests/parity_test.cc (uniform reduced to 4M).
  std::vector<Family> fams = {
      {"uniform", UniformSphere(4000000, 1)},
      {"clustered", Clustered(2000000, 2)},
      {"cell-boundaries", CellBoundaries(200, 4, 3)},
      {"face-edges", FaceEdges(2000, 4, 4)},
      {"special-lines", SpecialLines(2000, 4, 5)},
      {"quantized", QuantizedGrid(6)},
      {"out-of-range", OutOfRange()},
      {"non-finite", NonFinite()},
  };
  FILE* f = std::fopen(path, "wb");
  if (!f) Die("cannot open output");
  Write(f, "S2XPTS1", 8);
  const uint32_t nf = static_cast<uint32_t>(fams.size());
  Write(f, &nf, 4);
  for (const Family& fam : fams) {
    WriteName(f, fam.name);
    const uint64_t n = fam.pts.size();
    Write(f, &n, 8);
    Write(f, fam.pts.lat.data(), n * 8);
    Write(f, fam.pts.lng.data(), n * 8);
    std::printf("%-16s %10llu points\n", fam.name.c_str(),
                static_cast<unsigned long long>(n));
  }
  std::fclose(f);
  return 0;
}

int Encode(const char* in_path, const char* out_path) {
  FILE* in = std::fopen(in_path, "rb");
  if (!in) Die("cannot open points file");
  char magic[8];
  Read(in, magic, 8);
  if (std::memcmp(magic, "S2XPTS1", 8) != 0) Die("not a points file");
  uint32_t nf;
  Read(in, &nf, 4);

  FILE* out = std::fopen(out_path, "wb");
  if (!out) Die("cannot open ids file");
  Write(out, "S2XIDS1", 8);
  Write(out, &nf, 4);

  uint64_t s2x_mismatches = 0;
  for (uint32_t k = 0; k < nf; ++k) {
    const std::string name = ReadName(in);
    uint64_t n;
    Read(in, &n, 8);
    std::vector<double> lat(n), lng(n);
    Read(in, lat.data(), n * 8);
    Read(in, lng.data(), n * 8);

    std::vector<uint64_t> ref(n), ours(n);
    for (uint64_t i = 0; i < n; ++i)
      ref[i] = S2CellId(S2LatLng::FromDegrees(lat[i], lng[i])).id();
    s2x::encode(lat.data(), lng.data(), ours.data(), n);
    uint64_t bad = 0;
    for (uint64_t i = 0; i < n; ++i) bad += ref[i] != ours[i];
    s2x_mismatches += bad;

    WriteName(out, name);
    Write(out, &n, 8);
    Write(out, ref.data(), n * 8);
    std::printf("%-16s %10llu points, s2x mismatches: %llu\n", name.c_str(),
                static_cast<unsigned long long>(n),
                static_cast<unsigned long long>(bad));
  }
  std::fclose(in);
  std::fclose(out);
  std::printf("s2x target %s, total s2x mismatches vs this platform's "
              "reference: %llu\n",
              s2x::encode_hwy_target(),
              static_cast<unsigned long long>(s2x_mismatches));
  return s2x_mismatches == 0 ? 0 : 2;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 3 && std::strcmp(argv[1], "gen") == 0) return Gen(argv[2]);
  if (argc == 4 && std::strcmp(argv[1], "encode") == 0)
    return Encode(argv[2], argv[3]);
  std::fprintf(stderr,
               "usage: ref_ids gen <points.bin>\n"
               "       ref_ids encode <points.bin> <ids.bin>\n");
  return 1;
}
