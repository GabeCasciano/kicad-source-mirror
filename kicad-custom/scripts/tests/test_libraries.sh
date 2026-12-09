#!/usr/bin/env bash
# install-libraries.sh puts KiCad's official libraries in ~/opt/kicad-libraries/10.0, copied
# from the flatpak's library packages while they are installed, else cloned from KiCad's
# GitLab; folders already there are never replaced. Scratch HOME, fake flatpak; the GitLab
# path is checked with --dry-run (no network).
set -uo pipefail

HERE="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
SCRIPT="$HERE/../install-libraries.sh"
fails=0
check() {  # check <description> <command...>
  local what="$1"; shift
  if "$@"; then echo "ok   - $what"; else echo "FAIL - $what"; fails=$((fails + 1)); fi
}
h=$(mktemp -d "${TMPDIR:-/tmp}/kc-libs-XXXXXX")
trap 'rm -rf "$h"' EXIT
runtimes="$h/flatpak-runtime"
dest="$h/opt/kicad-libraries/10.0"
libs() { env HOME="$h" KICAD_FLATPAK_RUNTIMES="$runtimes" "$SCRIPT" "$@" >"$h/out" 2>&1; rc=$?; }

for spec in Symbols:symbols:Device.kicad_sym Footprints:footprints:Resistor_SMD.pretty \
            Packages3D:3dmodels:Resistor_SMD.3dshapes Templates:template:default; do
  IFS=: read -r pkg sub item <<<"$spec"
  mkdir -p "$runtimes/org.kicad.KiCad.Library.$pkg/x86_64/stable/active/files/$sub/$item"
done

libs
check "copies from the flatpak's library packages (exit $rc)" test "$rc" -eq 0
for spec in symbols/Device.kicad_sym footprints/Resistor_SMD.pretty \
            3dmodels/Resistor_SMD.3dshapes template/default; do
  check "  ... $spec is in ~/opt/kicad-libraries/10.0" test -e "$dest/$spec"
done
check "  ... no half-copied folders left behind" \
      test -z "$(find "$dest" -maxdepth 1 -name '*.partial' -print -quit)"

touch "$dest/symbols/mine.kicad_sym"
mkdir -p "$runtimes/org.kicad.KiCad.Library.Symbols/x86_64/stable/active/files/symbols/New.kicad_sym"
libs
check "a second run succeeds (exit $rc)" test "$rc" -eq 0
check "  ... and leaves existing library folders alone" \
      bash -c 'test -e "$1/symbols/mine.kicad_sym" && test ! -e "$1/symbols/New.kicad_sym"' _ "$dest"

rm -rf "$runtimes" "$dest"
libs --dry-run
check "without the flatpak, --dry-run succeeds (exit $rc)" test "$rc" -eq 0
for repo in kicad-symbols kicad-footprints kicad-packages3D kicad-templates; do
  check "  ... and would clone $repo from KiCad's GitLab" \
        grep -q "git clone .*https://gitlab.com/kicad/libraries/$repo.git" "$h/out"
done
check "  ... --dry-run changed nothing" test ! -e "$dest"

if [[ $fails -gt 0 ]]; then echo "$fails check(s) failed"; exit 1; fi
echo "all library checks passed"
