#!/usr/bin/env bash
# Checks a staged install (DESTDIR, prefix /usr) of the "resources" component:
# kicad-custom installs its own desktop entries and icons, never upstream's ids.
#
#   test_install_layout.sh <staged-root>
set -uo pipefail

root="${1:?usage: test_install_layout.sh <staged-root>}"
apps="$root/usr/share/applications"
icons="$root/usr/share/icons/hicolor"
fails=0

check() {  # check <description> <command...>
  local what="$1"; shift
  if "$@"; then echo "ok   - $what"; else echo "FAIL - $what"; fails=$((fails + 1)); fi
}
has_line() { [[ -f "$1" ]] && grep -qxF -- "$2" "$1"; }

check "main desktop entry is org.kicad.kicad-custom.desktop" \
      test -f "$apps/org.kicad.kicad-custom.desktop"
check "main entry is named 'KiCad Custom'" \
      has_line "$apps/org.kicad.kicad-custom.desktop" "Name=KiCad Custom"
check "main entry uses the kicad-custom icon" \
      has_line "$apps/org.kicad.kicad-custom.desktop" "Icon=org.kicad.kicad-custom"
check "PCB editor entry is named 'KiCad Custom PCB Editor (Standalone)'" \
      has_line "$apps/org.kicad.kicad-custom.pcbnew.desktop" "Name=KiCad Custom PCB Editor (Standalone)"
check "PCB editor entry uses a kicad-custom icon" \
      has_line "$apps/org.kicad.kicad-custom.pcbnew.desktop" "Icon=org.kicad.kicad-custom.pcbnew"
check "scalable app icon org.kicad.kicad-custom.svg installed" \
      test -f "$icons/scalable/apps/org.kicad.kicad-custom.svg"
check "no upstream desktop entry org.kicad.kicad.desktop installed" \
      test ! -e "$apps/org.kicad.kicad.desktop"
check "no upstream-named icon kicad.svg installed" \
      test -z "$(find "$icons" -name 'kicad.svg' -print -quit 2>/dev/null)"
for app in eeschema gerbview bitmap2component pcbcalculator; do
  check "scalable icon org.kicad.kicad-custom.$app.svg installed" \
        test -f "$icons/scalable/apps/org.kicad.kicad-custom.$app.svg"
done
check "no icon carries the kicad-custom prefix twice (re-configured build folder)" \
      test -z "$(find "$icons" -name '*kicad-custom*kicad-custom*' -print -quit 2>/dev/null)"
check "every installed desktop entry is a kicad-custom one" \
      test -z "$(find "$apps" -name '*.desktop' ! -name 'org.kicad.kicad-custom*' -print -quit 2>/dev/null)"

if [[ $fails -gt 0 ]]; then echo "$fails check(s) failed"; exit 1; fi
echo "all install-layout checks passed"
