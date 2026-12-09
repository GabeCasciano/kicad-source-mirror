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
# the flatpak kept the stock library tables outside template/; a copy has none of them, so
# pretend they were fetched already (the fetch itself is checked with --dry-run below)
for t in sym-lib-table fp-lib-table; do
  echo "($t)" > "$runtimes/org.kicad.KiCad.Library.Templates/x86_64/stable/active/files/template/$t"
done
# ...and the repo's table names source-format symbol folders (Device.kicad_symdir)
printf '(sym_lib_table\n  (lib (name "Device")(type "KiCad")(uri "${KICAD10_SYMBOL_DIR}/Device.kicad_symdir")(options "")(descr ""))\n)\n' \
  > "$runtimes/org.kicad.KiCad.Library.Templates/x86_64/stable/active/files/template/sym-lib-table"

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

check "installed-format symbols (Device.kicad_sym): the stock table points at .kicad_sym files" \
      grep -qF '${KICAD10_SYMBOL_DIR}/Device.kicad_sym"' "$dest/template/sym-lib-table"
check "an empty design-block-lib-table is written (the stock design-block library is empty)" \
      grep -q "design_block_lib_table" "$dest/template/design-block-lib-table"
rm "$dest/template/sym-lib-table"
libs --dry-run
check "a missing stock sym-lib-table would be fetched from kicad-symbols at the tag" \
      grep -q "curl .*gitlab.com/kicad/libraries/kicad-symbols/-/raw/10.0.8/sym-lib-table" "$h/out"
check "  ... an existing fp-lib-table is left alone" bash -c '! grep -q "fp-lib-table" "$1"' _ "$h/out"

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
