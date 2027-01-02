#!/usr/bin/env bash
# Build (and install) kicad-custom from the checkout this script lives in.
# See ../README.md and ../AGENTS.md.
#
#   build.sh                  configure (first time), build, install to /opt/kicad-custom for the
#                             whole system (install-system.sh, asks for sudo)
#   build.sh --no-install     build only (run with kicad-custom --build-tree)
#   build.sh --target T       build one target, no install (e.g. pcbnew_kiface, qa_common)
#   build.sh --tests          also build and run the router/DRC/rotated-grid/identity tests
#   build.sh --reconfigure    re-run cmake
#   build.sh --desktop-only   only (re)register desktop entries, file types and the PATH link
#   build.sh --check-only     only run the install safety checks (branch, prefix, build folder,
#                             running)
#   build.sh --force          install (or --desktop-only) from a checkout not on custom/10.0
#
# Installs come from custom/10.0 only: an install replaces the daily kicad-custom in the prefix.
# With a KICAD_PREFIX other than /opt/kicad-custom it is installed as this user, and
# ~/.local/bin/kicad-custom then points at this checkout's launcher.
# Overrides: KICAD_SRC (default: this checkout), KICAD_BUILD (default $KICAD_SRC/build),
# KICAD_PREFIX (default /opt/kicad-custom), JOBS, KICAD_SPICE_QA (ON builds qa_spice; applies when
# configuring, so pass --reconfigure).
set -euo pipefail

HERE="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
SRC="${KICAD_SRC:-$(git -C "$HERE" rev-parse --show-toplevel)}"
BUILD="${KICAD_BUILD:-$SRC/build}"
SYSTEM=/opt/kicad-custom
PREFIX="${KICAD_PREFIX:-$SYSTEM}"
JOBS="${JOBS:-$(nproc)}"

# One compile cache shared by every worktree under KiCAD-Mods (paths made relative).
if [[ -z "${CCACHE_BASEDIR:-}" ]]; then
  if [[ "$SRC" == */worktrees/* ]]; then CCACHE_BASEDIR="$(cd "$SRC/../.." && pwd)"
  else CCACHE_BASEDIR="$(cd "$SRC/.." && pwd)"; fi
fi
export CCACHE_BASEDIR
export CCACHE_NOHASHDIR=1
export CCACHE_MAXSIZE="${CCACHE_MAXSIZE:-80G}"

INSTALL_BRANCH=custom/10.0
INSTALL=1 TESTS=0 RECONF=0 TARGET="" DESKTOP_ONLY=0 CHECK_ONLY=0 FORCE=0
while [[ $# -gt 0 ]]; do
  case "$1" in
    --no-install) INSTALL=0 ;;
    --tests) TESTS=1 ;;
    --reconfigure) RECONF=1 ;;
    --target)
      if [[ $# -lt 2 || -z "$2" || "$2" == -* ]]; then
        echo "--target needs a ninja target, e.g. --target pcbnew_kiface (see --help)" >&2; exit 2
      fi
      TARGET="$2"; INSTALL=0; shift ;;
    --desktop-only) DESKTOP_ONLY=1 ;;
    --check-only) CHECK_ONLY=1 ;;
    --force) FORCE=1 ;;
    -h|--help) sed -n '2,21p' "$0"; exit 0 ;;
    *) echo "unknown option: $1" >&2; exit 2 ;;
  esac
  shift
done

# Refuse, before anything is built, to install where kicad-custom must not go.
on_install_branch() {  # the checkout being installed and the one this script (and launcher) is in
  local dirs=("$SRC") here_top dir branch
  here_top="$(git -C "$HERE" rev-parse --show-toplevel 2>/dev/null || echo "$HERE")"
  [[ "$(readlink -m "$here_top")" != "$(readlink -m "$SRC")" ]] && dirs+=("$here_top")
  for dir in "${dirs[@]}"; do
    branch="$(git -C "$dir" symbolic-ref --short -q HEAD 2>/dev/null || echo "no branch (detached HEAD?)")"
    [[ "$branch" == "$INSTALL_BRANCH" ]] && continue
    if [[ $FORCE == 1 ]]; then
      echo "warning: installing from $dir on $branch, not $INSTALL_BRANCH (--force)" >&2
    else
      echo "refusing: $dir is on $branch, not $INSTALL_BRANCH. An install replaces the daily" \
           "kicad-custom in $PREFIX and points ~/.local/bin/kicad-custom at this checkout." \
           "Install from the $INSTALL_BRANCH checkout, or pass --force to install from this one." >&2
      return 1
    fi
  done
}
not_running() {
  if pgrep -f "^$PREFIX/bin/" >/dev/null; then
    echo "kicad-custom is running from $PREFIX; close it before installing over it." >&2
    return 1
  fi
}
preflight() {
  local real_prefix cache cprefix ccfg
  real_prefix="$(readlink -m "$PREFIX")"
  if [[ "$real_prefix" == "$(readlink -m "$HOME/opt/kicad-rotgrid")" ]]; then
    echo "refusing: $PREFIX is the kicad-rotgrid install; kicad-custom never installs there." >&2
    return 1
  fi
  cache="$BUILD/CMakeCache.txt"
  if [[ -f "$cache" ]]; then
    ccfg="$(sed -n 's/^KICAD_CONFIG_DIR:[A-Z]*=//p' "$cache")"
    cprefix="$(sed -n 's/^CMAKE_INSTALL_PREFIX:[A-Z]*=//p' "$cache")"
    if [[ "$ccfg" != kicad-custom ]]; then
      echo "refusing: $BUILD belongs to another build (settings folder '${ccfg:-?}', installs to" \
           "${cprefix:-?}). Point KICAD_BUILD at kicad-custom's own build folder." >&2
      return 1
    fi
    if [[ $INSTALL == 1 && $RECONF == 0 && "$(readlink -m "$cprefix")" != "$real_prefix" ]]; then
      echo "refusing: $BUILD installs to $cprefix, not $PREFIX (use --reconfigure to change it)." >&2
      return 1
    fi
  fi
  if [[ $INSTALL == 1 ]]; then on_install_branch || return 1; not_running; fi
}

# Register kicad-custom as this user's KiCad (it replaces the flatpak): desktop entries that
# start the launcher (on PATH via ~/.local/bin) with absolute icon paths; KiCad's file types in
# the user's MIME database, with their icons, so *.kicad_pcb etc. are known without the
# flatpak; and kicad-custom as the default app for every type its entries list.
desktop_install() {
  local data="${XDG_DATA_HOME:-$HOME/.local/share}" cfgdir="${XDG_CONFIG_HOME:-$HOME/.config}"
  local share="$PREFIX/share" bindir="$HOME/.local/bin"
  local apps="$data/applications" icons="$PREFIX/share/icons/hicolor" launcher="$bindir/kicad-custom"
  local f id t name icon d

  shopt -s nullglob
  local entries=( "$share/applications"/org.kicad.kicad-custom*.desktop )
  if [[ ${#entries[@]} -eq 0 ]]; then
    echo "no kicad-custom desktop entries under $share/applications (install first)" >&2; return 1
  fi
  mkdir -p "$apps" "$bindir" "$data/mime/packages" "$cfgdir"
  ln -sfn "$HERE/kicad-custom" "$launcher"
  # plain `kicad` too: no other KiCad is installed (a real file of that name is left alone)
  if [[ ! -e "$bindir/kicad" || -L "$bindir/kicad" ]]; then
    ln -sfn "$HERE/kicad-custom" "$bindir/kicad"
  else
    echo "note: $bindir/kicad exists and isn't a link; left it alone" >&2
  fi

  # file types (the flatpak was the only thing defining *.kicad_pcb, *.kicad_sch, ...)
  local mimes=( "$share/mime/packages"/org.kicad.kicad-custom-*.xml )
  if [[ ${#mimes[@]} -gt 0 ]]; then
    cp "${mimes[@]}" "$data/mime/packages/"
    update-mime-database "$data/mime" >/dev/null 2>&1 || true
  fi
  for f in "$icons"/*/mimetypes/org.kicad.kicad-custom.*; do
    d="$data/icons/hicolor/$(basename "$(dirname "$(dirname "$f")")")/mimetypes"
    mkdir -p "$d" && cp "$f" "$d/"
  done

  local pngs png size best
  for f in "${entries[@]}"; do
    id="$(basename "$f")"
    name="$(sed -n 's/^Icon=//p' "$f" | head -n1)"
    icon="$icons/scalable/apps/$name.svg"
    if [[ ! -f "$icon" ]]; then
      # the largest PNG (folders are named <size>x<size>); none: the Icon= line stays as it is
      icon="" best=0
      pngs=( "$icons"/*/apps/"$name".png )
      for png in "${pngs[@]}"; do
        size="${png#"$icons"/}"; size="${size%%x*}"
        if [[ "$size" =~ ^[0-9]+$ ]] && (( size > best )); then best=$size icon="$png"; fi
      done
    fi
    sed -e "s|^Exec=|Exec=$launcher |" -e "s|^TryExec=.*$||" \
        ${icon:+-e "s|^Icon=.*$|Icon=$icon|"} "$f" > "$apps/$id"
  done
  update-desktop-database "$apps" 2>/dev/null || true

  # explicit defaults (mimeapps.list), so no search order can hand a type to another KiCad;
  # xdg-mime drops the first default it writes if mimeapps.list doesn't exist yet
  touch "$cfgdir/mimeapps.list"
  for f in "${entries[@]}"; do
    id="$(basename "$f")"
    for t in $(sed -n 's/^MimeType=//p' "$f" | tr ';' ' '); do
      xdg-mime default "$id" "$t"
    done
  done
  shopt -u nullglob
  echo "kicad-custom registered for KiCad files in $apps; launcher on PATH: $launcher"
}

if [[ $CHECK_ONLY == 1 ]]; then
  preflight
  echo "ok: safe to install $BUILD to $PREFIX"
  exit 0
fi

if [[ $DESKTOP_ONLY == 1 && "$PREFIX" == "$SYSTEM" ]]; then
  echo "the menu entries of $SYSTEM come with its install (install-system.sh)" >&2; exit 2
fi
if [[ $DESKTOP_ONLY == 1 ]]; then
  on_install_branch || exit 1
  desktop_install
  exit $?
fi
preflight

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
    -DKICAD_SPICE_QA="${KICAD_SPICE_QA:-OFF}" \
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
  echo "== router, return-path DRC, rotated-grid, impedance and identity tests"
  ninja -C "$BUILD" -j "$JOBS" qa_pcbnew qa_common
  KICAD_RUN_FROM_BUILD_DIR=1 "$BUILD/qa/tests/pcbnew/qa_pcbnew" \
    -t 'PNS*:Pns*:DRCReturnPath*:BoardImpedance:Impedance*' || {
    echo "router / return-path / impedance tests FAILED" >&2; exit 1; }
  KICAD_RUN_FROM_BUILD_DIR=1 "$BUILD/qa/tests/common/qa_common" -t 'GridHelperTest:ProjectFile:CustomBuildIdentity:StackupImpedance:TranslineFieldSolver' || {
    echo "grid/project-file/identity/impedance tests FAILED" >&2; exit 1; }
fi

if [[ $INSTALL == 1 ]]; then
  not_running  # again: it may have been started during the build
  echo "== installing to $PREFIX"
  if [[ "$PREFIX" == "$SYSTEM" ]]; then
    KICAD_SRC="$SRC" KICAD_BUILD="$BUILD" "$HERE/install-system.sh"
    exit
  fi
  ninja -C "$BUILD" install >/dev/null
  "$HERE/install-libraries.sh"
  desktop_install
  echo "Installed to $PREFIX. Start it with: kicad-custom"
fi
