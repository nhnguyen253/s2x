// Copyright 2026 Nam Nguyen
// SPDX-License-Identifier: Apache-2.0

#include <s2/s2cell_id.h>
#include <s2/s2latlng.h>
#include <s2/s2coords.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>
using clk = std::chrono::steady_clock;
static double secs(clk::time_point a, clk::time_point b){return std::chrono::duration<double>(b-a).count();}

int main(int argc, char** argv){
  size_t n = argc>1 ? atol(argv[1]) : 20000000;
  int reps = 3;
  std::mt19937_64 rng(42);
  std::uniform_real_distribution<double> U(0,1);
  std::vector<double> lat(n), lng(n);
  for(size_t k=0;k<n;k++){ lat[k]=asin(2*U(rng)-1)*180/M_PI; lng[k]=360*U(rng)-180; }
  std::vector<S2Point> pts(n); std::vector<int> face(n), ii(n), jj(n);
  std::vector<uint64_t> full(n), staged(n);
  double t_full=1e9,t_trig=1e9,t_proj=1e9,t_hil=1e9,t_sort=1e9;
  for(int r=0;r<reps;r++){
    auto a=clk::now();
    for(size_t k=0;k<n;k++) full[k]=S2CellId(S2LatLng::FromDegrees(lat[k],lng[k])).id();
    auto b=clk::now(); t_full=std::min(t_full,secs(a,b));
    a=clk::now();
    for(size_t k=0;k<n;k++) pts[k]=S2LatLng::FromDegrees(lat[k],lng[k]).ToPoint();
    b=clk::now(); t_trig=std::min(t_trig,secs(a,b));
    a=clk::now();
    for(size_t k=0;k<n;k++){ double u,v; int f=S2::XYZtoFaceUV(pts[k],&u,&v);
      face[k]=f; ii[k]=S2::STtoIJ(S2::UVtoST(u)); jj[k]=S2::STtoIJ(S2::UVtoST(v)); }
    b=clk::now(); t_proj=std::min(t_proj,secs(a,b));
    a=clk::now();
    for(size_t k=0;k<n;k++) staged[k]=S2CellId::FromFaceIJ(face[k],ii[k],jj[k]).id();
    b=clk::now(); t_hil=std::min(t_hil,secs(a,b));
    std::vector<uint64_t> s=full;
    a=clk::now(); std::sort(s.begin(),s.end()); b=clk::now(); t_sort=std::min(t_sort,secs(a,b));
  }
  size_t mism=0; for(size_t k=0;k<n;k++) mism+= full[k]!=staged[k];
  double stages=t_trig+t_proj+t_hil;
  printf("n=%zu  (single thread, best of %d)\n",n,reps);
  printf("full encode   : %7.3f s  %6.1f ns/pt  %6.1f Mpts/s\n",t_full,t_full/n*1e9,n/t_full/1e6);
  printf("  trig (->xyz): %7.3f s  %6.1f ns/pt  %5.1f%% of stages\n",t_trig,t_trig/n*1e9,100*t_trig/stages);
  printf("  face/uv/st/ij:%7.3f s  %6.1f ns/pt  %5.1f%%\n",t_proj,t_proj/n*1e9,100*t_proj/stages);
  printf("  hilbert(FromFaceIJ):%7.3f s %6.1f ns/pt %5.1f%%\n",t_hil,t_hil/n*1e9,100*t_hil/stages);
  printf("  sum of stages: %6.3f s (vs full %.3f; staged adds memory traffic)\n",stages,t_full);
  printf("std::sort ids : %7.3f s  %6.1f ns/pt\n",t_sort,t_sort/n*1e9);
  printf("staged==full mismatches: %zu\n",mism);
}
