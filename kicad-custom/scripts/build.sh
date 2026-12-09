#!/usr/bin/env bash
# Build (and install) kicad-custom from the checkout this script lives in.
# See ../README.md and ../AGENTS.md.
#
#   build.sh                  configure (first time), build, install to ~/opt/kicad-custom
#   build.sh --no-install     build only (run with kicad-custom --build-tree)
#   build.sh --target T       build one target, no install (e.g. pcbnew_kiface, qa_common)
#   build.sh --tests          also build and run the router/DRC/rotated-grid/identity tests
#   build.sh --reconfigure    re-run cmake
#
# Overrides: KICAD_SRC (default: this checkout), KICAD_BUILD (default $KICAD_SRC/build),
# KICAD_PREFIX (default ~/opt/kicad-custom), JOBS.
set -euo pipefail

HERE="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
SRC="${KICAD_SRC:-$(git -C "$HERE" rev-parse --show-toplevel)}"
BUILD="${KICAD_BUILD:-$SRC/build}"
PREFIX="${KICAD_PREFIX:-$HOME/opt/kicad-custom}"
JOBS="${JOBS:-$(nproc)}"

# One compile cache shared by every worktree under KiCAD-Mods (paths made relative).
if [[ -z "${CCACHE_BASEDIR:-}" ]]; then
  if [[ "$SRC" == */worktrees/* ]]; then CCACHE_BASEDIR="$(cd "$SRC/../.." && pwd)"
  else CCACHE_BASEDIR="$(cd "$SRC/.." && pwd)"; fi
fi
export CCACHE_BASEDIR
export CCACHE_NOHASHDIR=1
export CCACHE_MAXSIZE="${CCACHE_MAXSIZE:-80G}"

INSTALL=1 TESTS=0 RECONF=0 TARGET=""
while [[ $# -gt 0 ]]; do
  case "$1" in
    --no-install) INSTALL=0 ;;
    --tests) TESTS=1 ;;
    --reconfigure) RECONF=1 ;;
    --target) TARGET="$2"; INSTALL=0; shift ;;
    -h|--help) sed -n '2,12p' "$0"; exit 0 ;;
    *) echo "unknown option: $1" >&2; exit 2 ;;
  esac
  shift
done

APT_LINE="sudo apt install build-essential cmake ninja-build pkgconf git swig libwxgtk3.2-dev \
libwxgtk-webview3.2-dev python3-wxgtk4.0 libgtk-3-dev libocct-data-exchange-dev libngspice0-dev \
libboost-dev libboost-locale-dev libboost-test-dev libglm-dev libcairo2-dev libpixman-1-dev \
libcurl4-openssl-dev libprotobuf-dev libprotoc-dev protobuf-compiler libnng-dev libgit2-dev \
libsecret-1-dev libzstd-dev unixodbc-dev libpoppler-glib-dev libspnav-dev libwayland-dev \
libharfbuzz-dev libfontconfig-dev libfreetype-dev zlib1g-dev python3-dev python3-venv mold ccache"

missing=()
for pc in gtk+-3.0 cairo pixman-1 libcurl libgit2 libsecret-1 libzstd poppler-glib protobuf harfbuzz fontconfig freetype2 zlib; do
  pkg-config --exists "$pc" 2>/dev/null || missing+=("$pc")
done
# nng ships only a CMake package config (no .pc file) on Debian
compgen -G "/usr/lib/*/cmake/nng/nng-config.cmake" >/dev/null || compgen -G "/usr/lib/cmake/nng/nng-config.cmake" >/dev/null || missing+=(nng)
for bin in cmake ninja g++ swig wx-config protoc mold; do
  command -v "$bin" >/dev/null || missing+=("$bin")
done
if [[ ${#missing[@]} -gt 0 ]]; then
  echo "Missing build dependencies: ${missing[*]}" >&2
  echo "Install them with:" >&2
  echo "  $APT_LINE" >&2
  exit 1
fi

if [[ $RECONF == 1 || ! -f "$BUILD/build.ninja" ]]; then
  echo "== configuring $SRC in $BUILD (install prefix $PREFIX)"
  cmake -S "$SRC" -B "$BUILD" -G Ninja \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_INSTALL_PREFIX="$PREFIX" \
    -DCMAKE_INSTALL_RPATH="$PREFIX/lib" \
    -DUSE_CCACHE=ON \
    -DKICAD_USE_CMAKE_FINDPROTOBUF=ON \
    -DKICAD_SPICE_QA=OFF \
    -DKICAD_UPDATE_CHECK=OFF \
    -DKICAD_INSTALL_DEMOS=OFF \
    -DCMAKE_CXX_FLAGS=-fuse-ld=mold \
    -DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=mold \
    -DCMAKE_SHARED_LINKER_FLAGS=-fuse-ld=mold \
    -DCMAKE_MODULE_LINKER_FLAGS=-fuse-ld=mold \
    -DCMAKE_PROJECT_kicad_INCLUDE="$HERE/link-fixups.cmake"
fi

echo "== building ${TARGET:-everything} with $JOBS jobs"
ninja -C "$BUILD" -j "$JOBS" ${TARGET:+"$TARGET"}

if [[ $TESTS == 1 ]]; then
  echo "== router, DRC, rotated-grid and identity tests"
  ninja -C "$BUILD" -j "$JOBS" qa_pcbnew qa_common
  KICAD_RUN_FROM_BUILD_DIR=1 "$BUILD/qa/tests/pcbnew/qa_pcbnew" \
    -t 'PNS*:PnsWalkaroundArcs:PnsRotatedFrame:PnsRotatedRouting' || {
    echo "router tests FAILED" >&2; exit 1; }
  KICAD_RUN_FROM_BUILD_DIR=1 "$BUILD/qa/tests/common/qa_common" -t 'GridHelperTest:ProjectFile' || {
    echo "grid/project-file tests FAILED" >&2; exit 1; }
fi

if [[ $INSTALL == 1 ]]; then
  echo "== installing to $PREFIX"
  ninja -C "$BUILD" install >/dev/null
  echo "Installed to $PREFIX."
fi
