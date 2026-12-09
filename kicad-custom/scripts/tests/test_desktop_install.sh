#!/usr/bin/env bash
# Tests build.sh --desktop-only in a scratch HOME: kicad-custom's desktop entries start the
# launcher with absolute icons, it's on PATH, and no KiCad file type changes the app it
# opens with (kicad-custom is only offered, never made the default).
set -uo pipefail

HERE="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
BUILD_SH="$HERE/../build.sh"
LAUNCHER="$(readlink -f "$HERE/../kicad-custom")"
fails=0
check() {  # check <description> <command...>
  local what="$1"; shift
  if "$@"; then echo "ok   - $what"; else echo "FAIL - $what"; fails=$((fails + 1)); fi
}

h=$(mktemp -d "${TMPDIR:-/tmp}/kc-desktop-XXXXXX")
trap 'rm -rf "$h"' EXIT
prefix="$h/opt/kicad-custom"
export HOME="$h" XDG_CONFIG_HOME="$h/.config" XDG_DATA_HOME="$h/.local/share"
export XDG_DATA_DIRS="/var/lib/flatpak/exports/share:/usr/local/share:/usr/share"
unset XDG_CURRENT_DESKTOP
apps="$XDG_DATA_HOME/applications"

# A fake install, shaped like the real one (Task 4): entries + icons under $prefix/share.
mkdir -p "$prefix/share/applications" "$prefix/share/icons/hicolor/scalable/apps" "$apps"
mk_entry() {  # mk_entry <id-suffix> <exec> <mime>
  local id="org.kicad.kicad-custom${1:+.$1}"
  printf '[Desktop Entry]\nType=Application\nName=KiCad Custom %s\nExec=%s %%f\nIcon=%s\nMimeType=%s;\n' \
    "$1" "$2" "$id" "$3" > "$prefix/share/applications/$id.desktop"
  echo '<svg/>' > "$prefix/share/icons/hicolor/scalable/apps/$id.svg"
}
mk_entry "" kicad application/x-kicad-project
mk_entry pcbnew pcbnew application/x-kicad-pcb
mk_entry eeschema eeschema application/x-kicad-schematic
mk_entry gerbview gerbview "application/x-gerber;application/x-excellon"

# Today's state: .kicad_pro opens in kicad-rotgrid through a user-level entry (implicit default).
printf '[Desktop Entry]\nType=Application\nName=KiCad (rotated grid)\nExec=true %%f\nMimeType=application/x-kicad-project;\n' \
  > "$apps/kicad-rotgrid.desktop"
update-desktop-database "$apps" 2>/dev/null

KICAD_PREFIX="$prefix" "$BUILD_SH" --desktop-only >"$h/out.log" 2>&1
rc=$?
check "build.sh --desktop-only succeeds (exit $rc)" test "$rc" -eq 0
grep -q . "$h/out.log" && sed 's/^/    | /' "$h/out.log" | tail -5

for id in org.kicad.kicad-custom org.kicad.kicad-custom.pcbnew; do
  f="$apps/$id.desktop"
  check "$id.desktop installed for the user" test -f "$f"
  check "$id starts the kicad-custom launcher" grep -q "^Exec=$HOME/.local/bin/kicad-custom " "$f"
  icon=$(sed -n 's/^Icon=//p' "$f" 2>/dev/null)
  check "$id has an absolute, existing icon ($icon)" test -f "$icon"
done
check "main entry runs 'kicad-custom kicad %f'" \
      grep -qxF "Exec=$HOME/.local/bin/kicad-custom kicad %f" "$apps/org.kicad.kicad-custom.desktop"
check "kicad-custom is on PATH via ~/.local/bin" \
      test "$(readlink -f "$HOME/.local/bin/kicad-custom")" = "$LAUNCHER"

q() { xdg-mime query default "$1" 2>/dev/null; }
check ".kicad_pro still opens in kicad-rotgrid (got: $(q application/x-kicad-project))" \
      test "$(q application/x-kicad-project)" = "kicad-rotgrid.desktop"
check ".kicad_pcb opens in the flatpak (got: $(q application/x-kicad-pcb))" \
      test "$(q application/x-kicad-pcb)" = "org.kicad.KiCad.pcbnew.desktop"
check ".kicad_sch opens in the flatpak (got: $(q application/x-kicad-schematic))" \
      test "$(q application/x-kicad-schematic)" = "org.kicad.KiCad.eeschema.desktop"
check "gerbers open in the flatpak (got: $(q application/x-gerber))" \
      test "$(q application/x-gerber)" = "org.kicad.KiCad.gerbview.desktop"
check "kicad-custom is offered for .kicad_pcb (in the user MIME cache)" \
      grep -q "^application/x-kicad-pcb=.*org.kicad.kicad-custom.pcbnew.desktop" "$apps/mimeinfo.cache"

if [[ $fails -gt 0 ]]; then echo "$fails check(s) failed"; exit 1; fi
echo "all desktop-install checks passed"
