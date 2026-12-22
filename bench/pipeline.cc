// Copyright 2026 Nam Nguyen
// SPDX-License-Identifier: Apache-2.0

// End-to-end pipeline benchmark on a real dataset (Overture places):
//
//   Parquet read -> encode (s2geometry reference | s2x) -> sort by cell ID
//   -> group-by count per level-13 cell -> radius join (K circles)
//
// Only the encode stage differs between the two pipelines; the other stages
// run once per repetition on the (verified identical) IDs and are shared.
// Single thread throughout. Prints a markdown section; bench/run_pipeline.sh
// adds the machine setup and writes it to results/.
//
// Usage: pipeline <lat_lng.parquet> [--reps R] [--circles K] [--radius-mi M]
//                 [--ids-out ids.bin]
//   The Parquet file needs DOUBLE columns "lat" and "lng"
//   (tools/fetch_overture.py writes one).

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "arrow/api.h"
#include "arrow/io/file.h"
#include "parquet/arrow/reader.h"
#include "s2/s1chord_angle.h"
#include "s2/s2cap.h"
#include "s2/s2cell_id.h"
#include "s2/s2earth.h"
#include "s2/s2latlng.h"
#include "s2/s2region_coverer.h"
#include "s2x/encode.h"

namespace {

using Clock = std::chrono::steady_clock;

double Seconds(Clock::time_point a, Clock::time_point b) {
  return std::chrono::duration<double>(b - a).count();
}

[[noreturn]] void Die(const std::string& msg) {
  std::fprintf(stderr, "pipeline: %s\n", msg.c_str());
  std::exit(1);
}

// Stage 1: read the two columns into contiguous arrays (what an encode API
// that takes double* needs).
void ReadParquet(const std::string& path, std::vector<double>& lat,
                 std::vector<double>& lng) {
  auto file = arrow::io::ReadableFile::Open(path);
  if (!file.ok()) Die(file.status().ToString());
  auto reader = parquet::arrow::OpenFile(*file, arrow::default_memory_pool());
  if (!reader.ok()) Die(reader.status().ToString());
  (*reader)->set_use_threads(false);
  std::shared_ptr<arrow::Schema> schema;
  if (!(*reader)->GetSchema(&schema).ok()) Die("can't read schema");
  const int ilat = schema->GetFieldIndex("lat");
  const int ilng = schema->GetFieldIndex("lng");
  if (ilat < 0 || ilng < 0) Die("need DOUBLE columns lat and lng");
  auto read = (*reader)->ReadTable({ilat, ilng});
  if (!read.ok()) Die(read.status().ToString());
  const std::shared_ptr<arrow::Table> table = *read;
  const int64_t n = table->num_rows();
  lat.resize(n);
  lng.resize(n);
  auto copy = [](const arrow::ChunkedArray& col, double* dst) {
    for (const auto& chunk : col.chunks()) {
      if (chunk->null_count() != 0) Die("null coordinates");
      const auto& a = static_cast<const arrow::DoubleArray&>(*chunk);
      std::memcpy(dst, a.raw_values(), a.length() * sizeof(double));
      dst += a.length();
    }
  };
  copy(*table->column(0), lat.data());
  copy(*table->column(1), lng.data());
}

void ReferenceEncode(const double* lat, const double* lng, uint64_t* out,
                     size_t n) {
  for (size_t k = 0; k < n; ++k) {
    out[k] = S2CellId(S2LatLng::FromDegrees(lat[k], lng[k])).id();
  }
}

// A spatial index row: the cell ID plus the row it came from.
struct Entry {
  uint64_t id;
  uint32_t row;
};

// Stage 3: sort (id, row) pairs by cell ID.
void SortEntries(const std::vector<uint64_t>& ids, std::vector<Entry>& idx) {
  idx.resize(ids.size());
  for (size_t k = 0; k < ids.size(); ++k) {
    idx[k] = {ids[k], static_cast<uint32_t>(k)};
  }
  std::sort(idx.begin(), idx.end(),
            [](const Entry& a, const Entry& b) { return a.id < b.id; });
}

// Stage 4: places per level-13 cell (~1 km), from the sorted IDs.
// Returns the number of non-empty cells.
size_t GroupByCell(const std::vector<Entry>& idx, int level,
                   std::vector<std::pair<uint64_t, uint32_t>>& groups) {
  const uint64_t lsb = uint64_t{1} << (2 * (S2CellId::kMaxLevel - level));
  const uint64_t mask = ~(2 * lsb - 1);  // parent(level) = (id & mask) | lsb
  groups.clear();
  for (const Entry& e : idx) {
    const uint64_t parent = (e.id & mask) | lsb;
    if (groups.empty() || groups.back().first != parent) {
      groups.push_back({parent, 0});
    }
    ++groups.back().second;
  }
  return groups.size();
}

// Stage 5: batch "places within R of each centre". Cover each circle with
// S2RegionCoverer, range-scan the sorted IDs, then check exact distance.
struct JoinStats {
  uint64_t candidates = 0, matches = 0;
};
JoinStats RadiusJoin(const std::vector<Entry>& idx,
                     const std::vector<double>& lat,
                     const std::vector<double>& lng,
                     const std::vector<S2LatLng>& centres, S1Angle radius) {
  S2RegionCoverer::Options opts;
  opts.set_max_cells(8);
  S2RegionCoverer coverer(opts);
  JoinStats js;
  std::vector<S2CellId> covering;
  for (const S2LatLng& c : centres) {
    const S2Cap cap(c.ToPoint(), S1ChordAngle(radius));
    coverer.GetCovering(cap, &covering);
    for (S2CellId cell : covering) {
      const uint64_t lo = cell.range_min().id(), hi = cell.range_max().id();
      auto it = std::lower_bound(
          idx.begin(), idx.end(), lo,
          [](const Entry& e, uint64_t v) { return e.id < v; });
      for (; it != idx.end() && it->id <= hi; ++it) {
        ++js.candidates;
        const S2Point p =
            S2LatLng::FromDegrees(lat[it->row], lng[it->row]).ToPoint();
        js.matches += cap.Contains(p);
      }
    }
  }
  return js;
}

struct Samples {
  std::vector<double> v;
  double Median() const {
    std::vector<double> s = v;
    std::sort(s.begin(), s.end());
    const size_t m = s.size() / 2;
    return s.size() % 2 ? s[m] : 0.5 * (s[m - 1] + s[m]);
  }
  double Min() const { return *std::min_element(v.begin(), v.end()); }
  double Cv() const {
    if (v.size() < 2) return 0;
    double mean = 0, var = 0;
    for (double x : v) mean += x;
    mean /= v.size();
    for (double x : v) var += (x - mean) * (x - mean);
    return 100 * std::sqrt(var / (v.size() - 1)) / mean;
  }
};

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr,
                 "usage: %s <lat_lng.parquet> [--reps R] [--circles K] "
                 "[--radius-mi M] [--ids-out ids.bin]\n",
                 argv[0]);
    return 2;
  }
  const std::string path = argv[1];
  int reps = 5, circles = 10000;
  double radius_mi = 10;
  std::string ids_out;
  for (int a = 2; a + 1 < argc; a += 2) {
    const std::string k = argv[a], v = argv[a + 1];
    if (k == "--reps") reps = std::atoi(v.c_str());
    else if (k == "--circles") circles = std::atoi(v.c_str());
    else if (k == "--radius-mi") radius_mi = std::atof(v.c_str());
    else if (k == "--ids-out") ids_out = v;
    else Die("unknown flag " + k);
  }
  const S1Angle radius = S2Earth::MetersToAngle(radius_mi * 1609.344);

  std::vector<double> lat, lng;
  std::vector<uint64_t> ids_ref, ids_s2x;
  std::vector<Entry> idx;
  std::vector<std::pair<uint64_t, uint32_t>> groups;
  Samples t_read, t_ref, t_s2x, t_sort, t_group, t_join;
  size_t n = 0, ngroups = 0;
  JoinStats js;

  // Repetition -1 is a warm-up (cold page cache, first-touch page faults);
  // it is checked for parity but not timed.
  for (int r = -1; r < reps; ++r) {
    auto t0 = Clock::now();
    ReadParquet(path, lat, lng);
    auto t1 = Clock::now();
    n = lat.size();
    ids_ref.assign(n, 0);
    ids_s2x.assign(n, 0);
    auto t2 = Clock::now();
    ReferenceEncode(lat.data(), lng.data(), ids_ref.data(), n);
    auto t3 = Clock::now();
    s2x::encode(lat.data(), lng.data(), ids_s2x.data(), n);
    auto t4 = Clock::now();
    if (r == -1) {
      size_t bad = 0;
      for (size_t k = 0; k < n; ++k) bad += ids_ref[k] != ids_s2x[k];
      if (bad) {
        std::fprintf(stderr, "PARITY FAILURE: %zu of %zu IDs differ\n", bad, n);
        return 1;
      }
    }
    SortEntries(ids_s2x, idx);
    auto t5 = Clock::now();
    ngroups = GroupByCell(idx, 13, groups);
    auto t6 = Clock::now();
    // Circle centres: every (n/K)-th place, so they follow the real density.
    std::vector<S2LatLng> centres;
    const size_t step = std::max<size_t>(1, n / std::max(1, circles));
    for (size_t k = 0; k < n && centres.size() < size_t(circles); k += step) {
      centres.push_back(S2LatLng::FromDegrees(lat[k], lng[k]));
    }
    auto t7 = Clock::now();
    js = RadiusJoin(idx, lat, lng, centres, radius);
    auto t8 = Clock::now();
    if (r < 0) continue;
    t_read.v.push_back(Seconds(t0, t1));
    t_ref.v.push_back(Seconds(t2, t3));
    t_s2x.v.push_back(Seconds(t3, t4));
    t_sort.v.push_back(Seconds(t4, t5));
    t_group.v.push_back(Seconds(t5, t6));
    t_join.v.push_back(Seconds(t7, t8));
    std::fprintf(stderr, "rep %d/%d: read %.2fs ref %.2fs s2x %.2fs sort %.2fs "
                 "group %.2fs join %.2fs\n", r + 1, reps, t_read.v.back(),
                 t_ref.v.back(), t_s2x.v.back(), t_sort.v.back(),
                 t_group.v.back(), t_join.v.back());
  }

  if (!ids_out.empty()) {
    FILE* f = std::fopen(ids_out.c_str(), "wb");
    if (!f || std::fwrite(ids_ref.data(), 8, n, f) != n) Die("can't write ids");
    std::fclose(f);
  }

  // Totals per pipeline, per repetition (shared stages + that encoder).
  Samples tot_ref, tot_s2x;
  for (int r = 0; r < reps; ++r) {
    const double shared = t_read.v[r] + t_sort.v[r] + t_group.v[r] + t_join.v[r];
    tot_ref.v.push_back(shared + t_ref.v[r]);
    tot_s2x.v.push_back(shared + t_s2x.v[r]);
  }
  const double nd = static_cast<double>(n);
  auto row = [&](const char* name, const Samples& s, const char* note) {
    std::printf("| %s | %.3f | %.3f | %.1f | %.1f%% | %.1f%% | %s |\n", name,
                s.Median(), s.Min(), 1e9 * s.Median() / nd, s.Cv(),
                100 * s.Median() / tot_ref.Median(), note);
  };
  std::printf("- Points: %zu; parity: s2x == reference on all %zu IDs\n", n, n);
  std::printf("- Repetitions: %d after 1 untimed warm-up (median and min; CV = run-to-run variation)\n", reps);
  std::printf("- Group-by: %zu non-empty level-13 cells\n", ngroups);
  std::printf("- Radius join: %d circles of %.1f mi centred on places "
              "(every n/K-th row), max 8 covering cells each; %llu candidates, "
              "%llu matches\n", circles, radius_mi,
              static_cast<unsigned long long>(js.candidates),
              static_cast<unsigned long long>(js.matches));
  std::printf("- Encoder: s2x::encode dispatches to %s\n\n", s2x::encode_hwy_target());
  std::printf("| Stage | median s | min s | ns/pt (median) | CV | share of reference pipeline | note |\n");
  std::printf("|---|---|---|---|---|---|---|\n");
  row("Parquet read (Arrow, 1 thread, warm page cache)", t_read, "shared");
  row("Encode: s2geometry reference", t_ref, "reference pipeline");
  row("Encode: s2x", t_s2x, "s2x pipeline");
  row("Sort (id, row) by cell ID", t_sort, "shared");
  row("Group-by count per level-13 cell", t_group, "shared");
  row("Radius join (cover + range scan + exact check)", t_join, "shared");
  row("**Total, reference pipeline**", tot_ref, "");
  row("**Total, s2x pipeline**", tot_s2x, "");
  std::printf("\n- Encode speedup: %.2fx (median), %.2fx (min)\n",
              t_ref.Median() / t_s2x.Median(), t_ref.Min() / t_s2x.Min());
  std::printf("- End-to-end speedup: %.2fx (median), %.2fx (min)\n",
              tot_ref.Median() / tot_s2x.Median(), tot_ref.Min() / tot_s2x.Min());
  std::printf("- Encode share of the reference pipeline: %.1f%% (median)\n",
              100 * t_ref.Median() / tot_ref.Median());
  return 0;
}
