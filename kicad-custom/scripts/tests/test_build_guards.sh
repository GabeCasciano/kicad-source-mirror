#!/usr/bin/env bash
# build.sh refuses, before building anything, to install where it must not:
#   - into the kicad-rotgrid install (~/opt/kicad-rotgrid), whatever KICAD_PREFIX says;
#   - from a build folder configured for another install prefix or another config folder
#     (e.g. the main checkout's rotgrid build dir);
#   - over a kicad-custom that is running from the prefix.
# Also: `--target` without a target is a usage error.
# Uses `build.sh --check-only` in a scratch HOME; nothing is built or installed.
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
guard() {  # guard <prefix> <build-dir> [args...]: build.sh --check-only [args]; output in $h/out, rc in $rc
  local pfx="$1" build="$2"; shift 2
  env HOME="$h" KICAD_PREFIX="$pfx" KICAD_BUILD="$build" "$BUILD_SH" --check-only "$@" >"$h/out" 2>&1
  rc=$?
}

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

# usage errors
guard "$prefix" "$h/fresh-build" --target
check "--target without a target is a usage error (exit $rc)" test "$rc" -eq 2
check "  ... that names --target, not a shell error" \
      bash -c 'grep -qF -- "--target" "$1" && ! grep -q "unbound variable" "$1"' _ "$h/out"

if [[ $fails -gt 0 ]]; then echo "$fails check(s) failed"; exit 1; fi
echo "all build-guard checks passed"
