# Copyright 2026 Nam Nguyen
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20)
project(s2x LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Write build/compile_commands.json so clangd (editor/LSP) sees the real flags.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
set(CMAKE_CXX_FLAGS_RELEASE "-O3 -DNDEBUG")

option(S2X_BUILD_TESTS "Build parity tests (needs s2geometry and GoogleTest)" ON)
option(S2X_BUILD_BENCH "Build benchmarks (needs s2geometry and Google Benchmark)" ON)
option(S2X_NATIVE "Tune for the build machine (-mcpu=native / -march=native)" ON)

# Bit-exactness: never let the compiler fuse a*b+c, because the reference
# doesn't. Applied to every target in this project.
add_compile_options(-ffp-contract=off)
if(S2X_NATIVE)
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
    add_compile_options(-mcpu=native)
  else()
    add_compile_options(-march=native)
  endif()
endif()

find_package(hwy REQUIRED)

add_library(s2x
  src/encode_scalar.cc
  src/encode_hwy.cc
)
target_include_directories(s2x
  PUBLIC ${PROJECT_SOURCE_DIR}/include
  PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(s2x PRIVATE hwy::hwy)

# The s2geometry reference (oracle for tests, baseline for benchmarks).
if(S2X_BUILD_TESTS OR S2X_BUILD_BENCH)
  find_package(absl REQUIRED)
  find_path(S2_INCLUDE_DIR s2/s2cell_id.h REQUIRED)
  find_library(S2_LIBRARY s2 REQUIRED)
  add_library(s2_reference INTERFACE)
  target_include_directories(s2_reference INTERFACE ${S2_INCLUDE_DIR})
  target_link_libraries(s2_reference INTERFACE ${S2_LIBRARY}
    absl::log_internal_message absl::log_internal_check_op
    absl::log_internal_nullguard)
endif()

if(S2X_BUILD_TESTS)
  enable_testing()
  find_package(GTest REQUIRED)
  add_executable(parity_test tests/parity_test.cc tests/adversarial.cc)
  target_include_directories(parity_test PRIVATE ${PROJECT_SOURCE_DIR})
  target_link_libraries(parity_test PRIVATE s2x s2_reference hwy::hwy
    GTest::gtest_main)
  include(GoogleTest)
  gtest_discover_tests(parity_test DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 1800)
endif()

if(S2X_BUILD_BENCH)
  find_package(benchmark REQUIRED)
  add_executable(bench_encode bench/bench_encode.cc tests/adversarial.cc)
  target_include_directories(bench_encode PRIVATE ${PROJECT_SOURCE_DIR})
  target_link_libraries(bench_encode PRIVATE s2x s2_reference
    benchmark::benchmark)
  add_executable(profile_stages bench/profile_stages.cc)
  target_link_libraries(profile_stages PRIVATE s2_reference)
endif()
