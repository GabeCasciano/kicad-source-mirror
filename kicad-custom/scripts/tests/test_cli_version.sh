#!/usr/bin/env bash
# kicad-cli identifies the build: `kicad-cli version`, `--version` and `--format plain` print
# the upstream number with the -custom suffix (10.0.8-…-custom). Runs the built kicad-cli from
# a build folder, in a scratch HOME.
#
#   test_cli_version.sh [build-dir]     (default: this checkout's build/)
set -uo pipefail

HERE="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
build="${1:-$(git -C "$HERE" rev-parse --show-toplevel)/build}"
cli="$build/kicad/kicad-cli"
fails=0
check() {  # check <description> <command...>
  local what="$1"; shift
  if "$@"; then echo "ok   - $what"; else echo "FAIL - $what"; fails=$((fails + 1)); fi
}
[[ -x "$cli" ]] || { echo "no kicad-cli at $cli (build it first)"; exit 1; }

h=$(mktemp -d "${TMPDIR:-/tmp}/kc-cliver-XXXXXX")
trap 'rm -rf "$h"' EXIT
cli_out() { env -i HOME="$h" PATH=/usr/bin:/bin KICAD_RUN_FROM_BUILD_DIR=1 "$cli" "$@" 2>/dev/null; }
custom='^[0-9]+\.[0-9]+\.[0-9]+-.*custom$'

for args in "version" "--version" "version --format plain"; do
  # shellcheck disable=SC2086
  out=$(cli_out $args)
  check "'kicad-cli $args' prints x.y.z-…-custom (got: $out)" grep -Eq "$custom" <<<"$out"
done
out=$(cli_out version --format commit)
check "'--format commit' still prints the bare commit hash (got: $out)" \
      grep -Eqx '[0-9a-f]{40}' <<<"$out"

if [[ $fails -gt 0 ]]; then echo "$fails check(s) failed"; exit 1; fi
echo "all cli-version checks passed"
