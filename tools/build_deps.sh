#!/usr/bin/env bash
# Copyright 2026 Nam Nguyen
# SPDX-License-Identifier: Apache-2.0
#
# Build the pinned third-party libraries from source into .deps/ (inside the
# repo, git-ignored). Used where Homebrew isn't available (e.g. Linux), and
# matches the versions Homebrew provides on macOS:
#   abseil 20260817.0, Highway 1.4.0, s2geometry v0.14.0
#
# Two modes:
#   tools/build_deps.sh           "stock" build into .deps/install: abseil,
#                                 Highway, and s2geometry as Release (-O3
#                                 -DNDEBUG), shared, no -march=native. This
#                                 mirrors a packaged build. CMake picks it up
#                                 automatically.
#   tools/build_deps.sh --strong  only s2geometry, into .deps/install-strong:
#                                 static, -O3 + -march/-mcpu=native, LTO. The
#                                 strongest reference anyone could build from
#                                 the public source; the headline baseline.
#                                 Uses abseil from .deps/install or Homebrew.
#                                 Configure s2x with:
#     cmake -S . -B build-strong -G Ninja -DS2X_REFERENCE_DIR=$PWD/.deps/install-strong
#
# Needs: cmake, ninja, a C++17 compiler, curl, OpenSSL headers (libssl-dev,
# or Homebrew openssl@3 on macOS).
set -euo pipefail

strong=0
if [ "${1:-}" = "--strong" ]; then strong=1; fi

root="$(cd "$(dirname "$0")/.." && pwd)"
deps="$root/.deps"
src="$deps/src"
prefix="$deps/install"
jobs="${JOBS:-$(getconf _NPROCESSORS_ONLN)}"
mkdir -p "$src"

ABSL_VERSION=20260817.0
HWY_VERSION=1.4.0
S2_VERSION=0.14.0

fetch() {  # fetch <name> <url>: download and unpack into $src/<name>
  local name="$1" url="$2"
  if [ ! -d "$src/$name" ]; then
    mkdir -p "$src/$name"
    curl -fsSL "$url" | tar -xz -C "$src/$name" --strip-components=1
  fi
}

build() {  # build <name> <cmake args...>
  local name="$1"; shift
  cmake -S "$src/$name" -B "$src/$name/build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$prefix" \
    -DCMAKE_PREFIX_PATH="$prefix" \
    -DCMAKE_INSTALL_RPATH="$prefix/lib" \
    -DCMAKE_CXX_STANDARD=17 \
    "$@"
  cmake --build "$src/$name/build" -j "$jobs"
  cmake --install "$src/$name/build"
}

fetch_s2() {
  fetch s2geometry "https://github.com/google/s2geometry/archive/refs/tags/v$S2_VERSION.tar.gz"
  # abseil 20260817 moved throw_delegate.h out of internal/ (and the functions
  # out of base_internal). Same one-file fix Homebrew's s2geometry 0.14
  # carries; it doesn't touch the encode path. Idempotent.
  sed -i.orig \
    -e 's|absl/base/internal/throw_delegate.h|absl/base/throw_delegate.h|' \
    -e 's|absl::base_internal::Throw|absl::Throw|' \
    "$src/s2geometry/src/s2/util/gtl/compact_array.h"
}

if [ "$strong" = 1 ]; then
  case "$(uname -m)" in
    arm64|aarch64) native=-mcpu=native ;;
    *) native=-march=native ;;
  esac
  extra_prefix=""
  openssl=""
  if [ "$(uname)" = "Darwin" ]; then
    extra_prefix="/opt/homebrew"
    openssl="-DOPENSSL_ROOT_DIR=/opt/homebrew/opt/openssl@3"
  fi
  fetch_s2
  # Separate build dir; install into its own prefix so the stock build stays.
  cmake -S "$src/s2geometry" -B "$src/s2geometry/build-strong" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$deps/install-strong" \
    -DCMAKE_PREFIX_PATH="$prefix;$extra_prefix" \
    -DCMAKE_CXX_STANDARD=17 \
    -DCMAKE_CXX_FLAGS="$native" \
    -DCMAKE_INTERPROCEDURAL_OPTIMIZATION=ON \
    -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTS=OFF -DBUILD_EXAMPLES=OFF $openssl
  cmake --build "$src/s2geometry/build-strong" -j "$jobs"
  cmake --install "$src/s2geometry/build-strong"
  echo "Installed strong reference into $deps/install-strong"
  exit 0
fi

mkdir -p "$prefix"
fetch abseil "https://github.com/abseil/abseil-cpp/archive/refs/tags/$ABSL_VERSION.tar.gz"
build abseil -DBUILD_SHARED_LIBS=ON -DABSL_PROPAGATE_CXX_STD=ON \
  -DABSL_BUILD_TESTING=OFF -DBUILD_TESTING=OFF

fetch highway "https://github.com/google/highway/archive/refs/tags/$HWY_VERSION.tar.gz"
build highway -DBUILD_SHARED_LIBS=OFF -DHWY_ENABLE_TESTS=OFF \
  -DHWY_ENABLE_EXAMPLES=OFF -DHWY_ENABLE_CONTRIB=ON -DBUILD_TESTING=OFF

fetch_s2
build s2geometry -DBUILD_SHARED_LIBS=ON -DBUILD_TESTS=OFF -DBUILD_EXAMPLES=OFF

echo "Installed into $prefix"
