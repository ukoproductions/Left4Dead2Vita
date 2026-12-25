#!/usr/bin/env bash
# Copyright (C) 2026 UKO_Productions
# SPDX-License-Identifier: GPL-3.0-or-later

# Builds vitaGL and its dependencies from the git submodules in third_party/
# into a PROJECT-LOCAL prefix (third_party/vita-prefix). Nothing is written to $VITASDK.
#
#   tools/vita-deps/build_vita_deps.sh            # build everything
#   tools/vita-deps/build_vita_deps.sh clean      # remove build/deps and the prefix
#
# vitaGL is always built with NO_SPLASHSCREEN=1: its 3D logo would show during vglInit, before
# the game's own loading screen. Extra vitaGL make flags can be passed via VITAGL_FLAGS, e.g.
#   VITAGL_FLAGS="HAVE_VITA3K_SUPPORT=1" tools/vita-deps/build_vita_deps.sh
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
TP="$ROOT/third_party"
PREFIX="$TP/vita-prefix"
BUILD="$ROOT/build/deps"
export VITASDK="${VITASDK:-$HOME/vitasdk}"
export PATH="$VITASDK/bin:$PATH"
JOBS="$(nproc)"
# GCC 15 defaults to C23, where "f()" means "f(void)"; taihen.h's TAI_CONTINUE and
# older vita code rely on the pre-C23 meaning. Build all C dependency code as gnu17.
CSTD="-std=gnu17"
CC_OVERRIDE="CC=arm-vita-eabi-gcc $CSTD"

if [[ "${1:-}" == "clean" ]]; then
  rm -rf "$BUILD" "$PREFIX"
  for d in math-neon vitaShaRK vitaGL; do make -C "$TP/$d" clean >/dev/null 2>&1 || true; done
  exit 0
fi

command -v arm-vita-eabi-gcc >/dev/null || { echo "arm-vita-eabi-gcc not found (VITASDK=$VITASDK)"; exit 1; }
for d in vitaGL vitaShaRK math-neon SceShaccCgExt taiHEN; do
  [[ -e "$TP/$d/.git" ]] || { echo "missing submodule third_party/$d (run: git submodule update --init)"; exit 1; }
done

mkdir -p "$PREFIX/include" "$PREFIX/lib" "$BUILD"
# Let the plain-Makefile projects find headers installed into our prefix.
export CPATH="$PREFIX/include"

echo "== taiHEN stubs (generated from exports.yml)"
T="$BUILD/taihen"; rm -rf "$T"; mkdir -p "$T"
arm-vita-eabi-gcc -nostdlib -Wl,-q -Wl,-e,module_start -o "$T/taihen.elf" "$ROOT/tools/vita-deps/taihen_stub_dummy.c"
vita-elf-export kernel "$T/taihen.elf" "$TP/taiHEN/exports.yml" "$T/taihen.yml"
vita-libs-gen "$T/taihen.yml" "$T/stubs" >/dev/null
make -s -C "$T/stubs" -j"$JOBS" >/dev/null
cp "$T"/stubs/*.a "$PREFIX/lib/"
cp "$TP/taiHEN/taihen.h" "$PREFIX/include/"

echo "== SceShaccCgExt"
S="$BUILD/SceShaccCgExt"
cmake -S "$TP/SceShaccCgExt" -B "$S" -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_C_FLAGS="$CSTD -I$PREFIX/include" -DCMAKE_CXX_FLAGS="-I$PREFIX/include" >/dev/null
cmake --build "$S" -j"$JOBS" >/dev/null
cmake --install "$S" >/dev/null

echo "== math-neon"
make -s -C "$TP/math-neon" -j"$JOBS" "$CC_OVERRIDE" >/dev/null
cp "$TP/math-neon/libmathneon.a" "$PREFIX/lib/"
cp "$TP/math-neon/source/math_neon.h" "$PREFIX/include/"

echo "== vitaShaRK"
make -s -C "$TP/vitaShaRK" -j"$JOBS" "$CC_OVERRIDE" >/dev/null
cp "$TP/vitaShaRK/libvitashark.a" "$PREFIX/lib/"
cp "$TP/vitaShaRK/source/vitashark.h" "$PREFIX/include/"

VITAGL_FLAGS="NO_SPLASHSCREEN=1 ${VITAGL_FLAGS:-}"
echo "== vitaGL ${VITAGL_FLAGS}"
# shellcheck disable=SC2086
make -s -C "$TP/vitaGL" -j"$JOBS" "$CC_OVERRIDE" ${VITAGL_FLAGS:-} >/dev/null
cp "$TP/vitaGL/libvitaGL.a" "$PREFIX/lib/"
cp "$TP/vitaGL/source/vitaGL.h" "$PREFIX/include/"

# Record exactly what was built.
{
  echo "built: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "compiler: $(arm-vita-eabi-gcc --version | head -1)"
  echo "vitaGL flags: ${VITAGL_FLAGS:-<none>}"
  for d in vitaGL vitaShaRK math-neon SceShaccCgExt taiHEN; do
    echo "$d: $(git -C "$TP/$d" rev-parse --short HEAD)"
  done
} > "$PREFIX/BUILD_INFO.txt"
echo "== done -> $PREFIX"
ls "$PREFIX/lib"
