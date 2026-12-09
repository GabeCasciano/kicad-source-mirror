#!/usr/bin/env bash
# build.sh refuses, before building anything, to install where it must not:
#   - into the kicad-rotgrid install (~/opt/kicad-rotgrid), whatever KICAD_PREFIX says;
#   - from a build folder configured for another install prefix or another config folder
#     (e.g. the main checkout's rotgrid build dir);
#   - over a kicad-custom that is running from the prefix;
#   - from a checkout that isn't on custom/10.0 (an install replaces the daily kicad-custom and
#     points ~/.local/bin/kicad-custom at the checkout), unless --force is given; this also
#     guards --desktop-only.
# Also: `--target` without a target is a usage error.
# Uses `build.sh --check-only` in a scratch HOME, run from copies of build.sh in scratch git
# checkouts (so the branch is known); nothing is built or installed.
set -uo pipefail

HERE="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
BUILD_SH="$HERE/../build.sh"
fails=0
check() {  # check <description> <command...>
  local what="$1"; shift
  if "$@"; then echo "ok   - $what"; else echo "FAIL - $what"; fails=$((fails + 1)); fi
}

h=$(mktemp -d "${TMPDIR:-/tmp}/kc-guards-XXXXXX")
sleeper=""
trap '[[ -n "$sleeper" ]] && kill "$sleeper" 2>/dev/null; rm -rf "$h"' EXIT
prefix="$h/opt/kicad-custom"
mkcache() {  # mkcache <dir> <install-prefix> <config-dir>
  mkdir -p "$1"
  printf 'CMAKE_INSTALL_PREFIX:PATH=%s\nKICAD_CONFIG_DIR:STRING=%s\n' "$2" "$3" > "$1/CMakeCache.txt"
}
mkrepo() {  # mkrepo <dir> <branch>: a scratch checkout on <branch> holding a copy of build.sh
  mkdir -p "$1/kicad-custom/scripts"
  cp "$BUILD_SH" "$1/kicad-custom/scripts/build.sh"
  git -C "$1" init -q -b "$2"
  git -C "$1" -c user.name=test -c user.email=test@example.invalid commit -q --allow-empty -m init
}
guard_in() {  # guard_in <checkout> <prefix> <build-dir> [args...]: build.sh --check-only [args]
  local src="$1" pfx="$2" build="$3"; shift 3
  env -u KICAD_SRC HOME="$h" KICAD_PREFIX="$pfx" KICAD_BUILD="$build" \
    "$src/kicad-custom/scripts/build.sh" --check-only "$@" >"$h/out" 2>&1
  rc=$?
}
guard() {  # guard <prefix> <build-dir> [args...]: in a custom/10.0 checkout; output in $h/out, rc in $rc
  guard_in "$h/src" "$@"
}
mkrepo "$h/src" custom/10.0

guard "$prefix" "$h/fresh-build"
check "a fresh build folder may install to ~/opt/kicad-custom (exit $rc: $(head -1 "$h/out"))" \
      test "$rc" -eq 0

mkcache "$h/good-build" "$prefix" kicad-custom
guard "$prefix" "$h/good-build"
check "a build folder configured for this prefix may install (exit $rc: $(head -1 "$h/out"))" \
      test "$rc" -eq 0

guard "$h/opt/kicad-rotgrid" "$h/fresh-build"
check "KICAD_PREFIX=~/opt/kicad-rotgrid is refused (exit $rc)" test "$rc" -ne 0
check "  ... and the message names kicad-rotgrid" grep -q "kicad-rotgrid" "$h/out"

mkdir -p "$h/opt"; ln -s "$h/opt/kicad-rotgrid" "$h/opt/alias"
guard "$h/opt/alias" "$h/fresh-build"
check "a symlink that resolves to ~/opt/kicad-rotgrid is refused too (exit $rc)" test "$rc" -ne 0

mkcache "$h/rotgrid-build" "$h/opt/kicad-rotgrid" kicad
guard "$prefix" "$h/rotgrid-build"
check "a build folder configured for kicad-rotgrid is refused (exit $rc)" test "$rc" -ne 0
check "  ... and the message names the folder's install prefix" \
      grep -qF "$h/opt/kicad-rotgrid" "$h/out"

mkcache "$h/stock-cfg-build" "$prefix" kicad
guard "$prefix" "$h/stock-cfg-build"
check "a build folder whose settings folder is stock 'kicad' is refused (exit $rc)" test "$rc" -ne 0

mkdir -p "$prefix/bin"
bash -c "exec -a '$prefix/bin/kicad' sleep 30" &
sleeper=$!
sleep 0.3
guard "$prefix" "$h/good-build"
check "installing while kicad-custom runs from the prefix is refused (exit $rc)" test "$rc" -ne 0
check "  ... and the message says to close it" grep -qi "close it" "$h/out"
kill "$sleeper" 2>/dev/null; wait "$sleeper" 2>/dev/null; sleeper=""

# Installs come from custom/10.0 only
mkrepo "$h/feature" feature/x
guard_in "$h/feature" "$prefix" "$h/fresh-build"
check "installing from a feature branch is refused (exit $rc: $(head -1 "$h/out"))" test "$rc" -ne 0
check "  ... and the message names the branch and --force" \
      bash -c 'grep -qF "feature/x" "$1" && grep -qF -- "--force" "$1"' _ "$h/out"
guard_in "$h/feature" "$prefix" "$h/fresh-build" --force
check "  ... unless --force is given (exit $rc)" test "$rc" -eq 0
check "  ... which still says where it installs from" grep -qF "feature/x" "$h/out"
guard_in "$h/feature" "$h/opt/kicad-rotgrid" "$h/fresh-build" --force
check "--force doesn't lift the other checks (kicad-rotgrid prefix, exit $rc)" \
      bash -c '[[ $1 -ne 0 ]] && grep -q "kicad-rotgrid" "$2"' _ "$rc" "$h/out"
guard_in "$h/feature" "$prefix" "$h/fresh-build" --no-install
check "building without installing is fine on any branch (exit $rc)" test "$rc" -eq 0

# --desktop-only from a feature branch would point ~/.local/bin/kicad-custom at that checkout
mkdir -p "$prefix/share/applications"
printf '[Desktop Entry]\nType=Application\nName=KiCad Custom\nExec=kicad %%f\nIcon=org.kicad.kicad-custom\n' \
  > "$prefix/share/applications/org.kicad.kicad-custom.desktop"
d="$h/desktop-home"
env -i PATH="$PATH" HOME="$d" XDG_CONFIG_HOME="$d/.config" XDG_DATA_HOME="$d/.local/share" \
  KICAD_PREFIX="$prefix" "$h/feature/kicad-custom/scripts/build.sh" --desktop-only >"$h/out" 2>&1
rc=$?
check "--desktop-only from a feature branch is refused (exit $rc)" test "$rc" -ne 0
check "  ... before it links ~/.local/bin/kicad-custom" \
      bash -c '[[ ! -e "$1" && ! -L "$1" ]]' _ "$d/.local/bin/kicad-custom"
check "  ... and the message names the branch" grep -qF "feature/x" "$h/out"

git -C "$h/feature" checkout -q --detach
guard_in "$h/feature" "$prefix" "$h/fresh-build"
check "installing from a detached HEAD is refused (exit $rc)" test "$rc" -ne 0

# usage errors
guard "$prefix" "$h/fresh-build" --target
check "--target without a target is a usage error (exit $rc)" test "$rc" -eq 2
check "  ... that names --target, not a shell error" \
      bash -c 'grep -qF -- "--target" "$1" && ! grep -q "unbound variable" "$1"' _ "$h/out"

if [[ $fails -gt 0 ]]; then echo "$fails check(s) failed"; exit 1; fi
echo "all build-guard checks passed"
