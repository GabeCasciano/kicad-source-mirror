#!/usr/bin/env bash
# Build (and install) kicad-custom from the checkout this script lives in.
# See ../README.md and ../AGENTS.md.
#
#   build.sh                  configure (first time), build, install to ~/opt/kicad-custom
#   build.sh --no-install     build only (run with kicad-custom --build-tree)
#   build.sh --target T       build one target, no install (e.g. pcbnew_kiface, qa_common)
#   build.sh --tests          also build and run the router/DRC/rotated-grid/identity tests
#   build.sh --reconfigure    re-run cmake
#   build.sh --desktop-only   only (re)register desktop entries, MIME pins and the PATH link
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

INSTALL=1 TESTS=0 RECONF=0 TARGET="" DESKTOP_ONLY=0
while [[ $# -gt 0 ]]; do
  case "$1" in
    --no-install) INSTALL=0 ;;
    --tests) TESTS=1 ;;
    --reconfigure) RECONF=1 ;;
    --target) TARGET="$2"; INSTALL=0; shift ;;
    --desktop-only) DESKTOP_ONLY=1 ;;
    -h|--help) sed -n '2,13p' "$0"; exit 0 ;;
    *) echo "unknown option: $1" >&2; exit 2 ;;
  esac
  shift
done

# Register the installed desktop entries for this user: they start the kicad-custom launcher
# (on PATH via ~/.local/bin) with absolute icon paths. kicad-custom is offered for KiCad files
# but never becomes their default: each type's current default is pinned before ours appear.
desktop_install() {
  local data="${XDG_DATA_HOME:-$HOME/.local/share}" bindir="$HOME/.local/bin"
  local apps="$data/applications" src="$PREFIX/share/applications"
  local icons="$PREFIX/share/icons/hicolor" launcher="$bindir/kicad-custom"
  local f id t name icon cur flat dirs d
  declare -A before=() owner=()

  shopt -s nullglob
  local entries=( "$src"/org.kicad.kicad-custom*.desktop )
  if [[ ${#entries[@]} -eq 0 ]]; then
    echo "no kicad-custom desktop entries under $src (install first)" >&2; return 1
  fi
  mkdir -p "$apps" "$bindir"
  ln -sfn "$HERE/kicad-custom" "$launcher"

  for f in "${entries[@]}"; do
    id="$(basename "$f")"
    for t in $(sed -n 's/^MimeType=//p' "$f" | tr ';' ' '); do
      if [[ -z "${owner[$t]+x}" ]]; then
        owner[$t]="$id"
        before[$t]="$(xdg-mime query default "$t" 2>/dev/null || true)"
      fi
    done
  done

  for f in "${entries[@]}"; do
    id="$(basename "$f")"
    name="$(sed -n 's/^Icon=//p' "$f" | head -n1)"
    icon="$icons/scalable/apps/$name.svg"
    if [[ ! -f "$icon" ]]; then
      icon="$(ls -1 "$icons"/*/apps/"$name".png 2>/dev/null | sort -t/ -k1,1V | tail -n1)"
    fi
    sed -e "s|^Exec=|Exec=$launcher |" -e "s|^TryExec=.*$||" \
        ${icon:+-e "s|^Icon=.*$|Icon=$icon|"} "$f" > "$apps/$id"
  done
  update-desktop-database "$apps" 2>/dev/null || true

  IFS=: read -r -a dirs <<< "$data:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}"
  # xdg-mime drops the first default it writes if mimeapps.list doesn't exist yet
  mkdir -p "${XDG_CONFIG_HOME:-$HOME/.config}"
  touch "${XDG_CONFIG_HOME:-$HOME/.config}/mimeapps.list"
  for t in "${!owner[@]}"; do
    cur="${before[$t]}"
    if [[ -n "$cur" && "$cur" != org.kicad.kicad-custom* ]]; then
      xdg-mime default "$cur" "$t"
      continue
    fi
    flat="${owner[$t]/org.kicad.kicad-custom/org.kicad.KiCad}"
    for d in "${dirs[@]}"; do
      if [[ -f "$d/applications/$flat" ]]; then xdg-mime default "$flat" "$t"; break; fi
    done
  done
  shopt -u nullglob
  echo "Desktop entries registered in $apps; launcher on PATH: $launcher"
}

if [[ $DESKTOP_ONLY == 1 ]]; then
  desktop_install
  exit $?
fi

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
  KICAD_RUN_FROM_BUILD_DIR=1 "$BUILD/qa/tests/common/qa_common" -t 'GridHelperTest:ProjectFile:CustomBuildIdentity' || {
    echo "grid/project-file tests FAILED" >&2; exit 1; }
fi

if [[ $INSTALL == 1 ]]; then
  if pgrep -f "^$PREFIX/bin/" >/dev/null; then
    echo "kicad-custom is running from $PREFIX; close it before installing over it." >&2
    exit 1
  fi
  echo "== installing to $PREFIX"
  ninja -C "$BUILD" install >/dev/null
  desktop_install
  echo "Installed to $PREFIX. Start it with: kicad-custom"
fi
