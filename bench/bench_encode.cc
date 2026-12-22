// Copyright 2026 Nam Nguyen
// SPDX-License-Identifier: Apache-2.0

// Encode throughput: the s2geometry reference vs the s2x kernels, end to end
// and per stage. Args: {n, distribution} with distribution 0 = uniform on the
// sphere, 1 = clustered. Use bench/run_bench.sh to record results.

#include <algorithm>
#include <cstdint>
#include <map>
#include <type_traits>
#include <utility>
#include <vector>

#include "benchmark/benchmark.h"
#include "s2/s2cell_id.h"
#include "s2/s2latlng.h"
#include "s2x/encode.h"
#include "src/internal/stages.h"
#include "tests/adversarial.h"

namespace {

using s2x_test::Points;

const Points& Data(int64_t n, int64_t dist) {
  static std::map<std::pair<int64_t, int64_t>, Points> cache;
  auto key = std::make_pair(n, dist);
  auto it = cache.find(key);
  if (it == cache.end()) {
    it = cache
             .emplace(key, dist == 0 ? s2x_test::UniformSphere(n, 42)
                                     : s2x_test::Clustered(n, 42))
             .first;
  }
  return it->second;
}

void SetCounters(benchmark::State& state, int64_t n) {
  state.SetItemsProcessed(state.iterations() * n);
  // Seconds per point; shown with an SI prefix, e.g. "31.1n" = 31.1 ns/pt.
  state.counters["per_pt"] = benchmark::Counter(
      static_cast<double>(n),
      benchmark::Counter::kIsIterationInvariantRate |
          benchmark::Counter::kInvert);
}

template <typename F>
void RunEncode(benchmark::State& state, F encode) {
  const int64_t n = state.range(0);
  const Points& p = Data(n, state.range(1));
  std::vector<uint64_t> out(n);
  for (auto _ : state) {
    encode(p.lat.data(), p.lng.data(), out.data(), static_cast<size_t>(n));
    benchmark::DoNotOptimize(out.data());
    benchmark::ClobberMemory();
  }
  SetCounters(state, n);
}

void ReferenceEncode(const double* lat, const double* lng, uint64_t* out,
                     size_t n) {
  for (size_t k = 0; k < n; ++k) {
    out[k] = S2CellId(S2LatLng::FromDegrees(lat[k], lng[k])).id();
  }
}

void BM_Reference(benchmark::State& s) { RunEncode(s, ReferenceEncode); }
void BM_Scalar(benchmark::State& s) { RunEncode(s, s2x::encode_scalar); }
void BM_Hwy(benchmark::State& s) { RunEncode(s, s2x::encode_hwy); }
void BM_Encode(benchmark::State& s) { RunEncode(s, s2x::encode); }

// Per-stage benchmarks over whole arrays (they add memory traffic between
// stages that the blocked encode_hwy avoids; use them for shares, not sums).
struct Staged {
  std::vector<double> x, y, z;
  std::vector<int32_t> face, i, j;
  std::vector<uint64_t> out;
  explicit Staged(const Points& p)
      : x(p.size()), y(p.size()), z(p.size()), face(p.size()), i(p.size()),
        j(p.size()), out(p.size()) {
    namespace in = s2x::internal;
    in::StageTrig(p.lat.data(), p.lng.data(), x.data(), y.data(), z.data(),
                  p.size());
    in::StageProjectScalar(x.data(), y.data(), z.data(), face.data(), i.data(),
                           j.data(), p.size());
  }
};

void BM_StageTrig(benchmark::State& state) {
  const int64_t n = state.range(0);
  const Points& p = Data(n, state.range(1));
  Staged st(p);
  for (auto _ : state) {
    s2x::internal::StageTrig(p.lat.data(), p.lng.data(), st.x.data(),
                             st.y.data(), st.z.data(), n);
    benchmark::ClobberMemory();
  }
  SetCounters(state, n);
}

template <bool kHwy>
void BM_StageProject(benchmark::State& state) {
  const int64_t n = state.range(0);
  Staged st(Data(n, state.range(1)));
  for (auto _ : state) {
    (kHwy ? s2x::internal::StageProjectHwy
          : s2x::internal::StageProjectScalar)(
        st.x.data(), st.y.data(), st.z.data(), st.face.data(), st.i.data(),
        st.j.data(), n);
    benchmark::ClobberMemory();
  }
  SetCounters(state, n);
}

void BM_StageHilbert(benchmark::State& state) {
  const int64_t n = state.range(0);
  Staged st(Data(n, state.range(1)));
  for (auto _ : state) {
    s2x::internal::StageHilbert(st.face.data(), st.i.data(), st.j.data(),
                                st.out.data(), n);
    benchmark::ClobberMemory();
  }
  SetCounters(state, n);
}

// Sorting the ids, for end-to-end context (comparable cost to encoding).
void BM_SortIds(benchmark::State& state) {
  const int64_t n = state.range(0);
  const Points& p = Data(n, state.range(1));
  std::vector<uint64_t> ids(n), work(n);
  s2x::encode_scalar(p.lat.data(), p.lng.data(), ids.data(), n);
  for (auto _ : state) {
    state.PauseTiming();
    work = ids;
    state.ResumeTiming();
    std::sort(work.begin(), work.end());
    benchmark::ClobberMemory();
  }
  SetCounters(state, n);
}

// Google Benchmark moved its Benchmark class from benchmark::internal to
// benchmark in 1.9; take the type from RegisterBenchmark so both work.
using BenchmarkT = std::remove_pointer_t<decltype(benchmark::RegisterBenchmark(
    "", static_cast<void (*)(benchmark::State&)>(nullptr)))>;

void Sizes(BenchmarkT* b) {
  for (int64_t dist : {0, 1})
    for (int64_t n : {int64_t{1} << 20, int64_t{20000000}}) b->Args({n, dist});
  b->ArgNames({"n", "dist"})->Unit(benchmark::kMillisecond)->UseRealTime();
}

BENCHMARK(BM_Reference)->Apply(Sizes);
BENCHMARK(BM_Scalar)->Apply(Sizes);
BENCHMARK(BM_Hwy)->Apply(Sizes);
BENCHMARK(BM_Encode)->Apply(Sizes);
BENCHMARK(BM_StageTrig)->Apply(Sizes);
BENCHMARK(BM_StageProject<false>)->Name("BM_StageProjectScalar")->Apply(Sizes);
BENCHMARK(BM_StageProject<true>)->Name("BM_StageProjectHwy")->Apply(Sizes);
BENCHMARK(BM_StageHilbert)->Apply(Sizes);
BENCHMARK(BM_SortIds)->Apply(Sizes);

}  // namespace

int main(int argc, char** argv) {
  benchmark::AddCustomContext("hwy_target", s2x::encode_hwy_target());
  benchmark::Initialize(&argc, argv);
  if (benchmark::ReportUnrecognizedArguments(argc, argv)) return 1;
  benchmark::RunSpecifiedBenchmarks();
  benchmark::Shutdown();
  return 0;
}
