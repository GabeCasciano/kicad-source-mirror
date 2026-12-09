#!/usr/bin/env bash
# Tests build.sh --desktop-only in a scratch HOME: kicad-custom's desktop entries start the
# launcher with absolute icons, it's on PATH, it is the default app for every KiCad file type
# (it replaces the flatpak, Gabriel 2026-12-09), and KiCad's file types are known to the user's
# MIME database without the flatpak. Run once with the (fake, per-user) flatpak still
# installed and once without it.
set -uo pipefail

HERE="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
BUILD_SH="$HERE/../build.sh"
LAUNCHER="$(readlink -f "$HERE/../kicad-custom")"
fails=0
check() {  # check <description> <command...>
  local what="$1"; shift
  if "$@"; then echo "ok   - $what"; else echo "FAIL - $what"; fails=$((fails + 1)); fi
}
homes=()
trap 'rm -rf "${homes[@]}"' EXIT

# scenario <label> <flatpak installed: yes|no>
scenario() {
  local label="$1" with_flatpak="$2" h prefix apps flatapps f id icon session rc
  h=$(mktemp -d "${TMPDIR:-/tmp}/kc-desktop-XXXXXX"); homes+=("$h")
  prefix="$h/opt/kicad-custom"
  export HOME="$h" XDG_CONFIG_HOME="$h/.config" XDG_DATA_HOME="$h/.local/share"
  unset XDG_CURRENT_DESKTOP
  apps="$XDG_DATA_HOME/applications"
  flatapps="$XDG_DATA_HOME/flatpak/exports/share/applications"
  # what the desktop session sees: per-user flatpak exports listed, as flatpak sets it up
  session="$XDG_DATA_HOME/flatpak/exports/share:/usr/local/share:/usr/share"
  echo "# $label"

  # A fake install, shaped like the real one (Task 4): entries + icons under $prefix/share,
  # plus the stock flatpak's matching entries.
  mkdir -p "$prefix/share/applications" "$prefix/share/icons/hicolor/scalable/apps" "$apps" \
           "$prefix/share/mime/packages" "$prefix/share/icons/hicolor/scalable/mimetypes"
  [[ "$with_flatpak" == yes ]] && mkdir -p "$flatapps"
  mk_entry() {  # mk_entry <id-suffix> <exec> <mime>
    local id="org.kicad.kicad-custom${1:+.$1}"
    printf '[Desktop Entry]\nType=Application\nName=KiCad Custom %s\nExec=%s %%f\nIcon=%s\nMimeType=%s;\n' \
      "$1" "$2" "$id" "$3" > "$prefix/share/applications/$id.desktop"
    echo '<svg/>' > "$prefix/share/icons/hicolor/scalable/apps/$id.svg"
    [[ "$with_flatpak" == yes ]] &&
      printf '[Desktop Entry]\nType=Application\nName=KiCad %s\nExec=true %%f\nMimeType=%s;\n' \
        "$1" "$3" > "$flatapps/org.kicad.KiCad${1:+.$1}.desktop"
  }
  mk_entry "" kicad application/x-kicad-project
  mk_entry pcbnew pcbnew application/x-kicad-pcb
  mk_entry eeschema eeschema application/x-kicad-schematic
  mk_entry gerbview gerbview "application/x-gerber;application/x-excellon"
  [[ "$with_flatpak" == yes ]] && update-desktop-database "$flatapps" 2>/dev/null
  # kicad-custom's file-type definitions and a file-type icon, as the real install has them
  cat > "$prefix/share/mime/packages/org.kicad.kicad-custom-kicad.xml" <<'XML'
<?xml version="1.0" encoding="UTF-8"?>
<mime-info xmlns="http://www.freedesktop.org/standards/shared-mime-info">
    <mime-type type="application/x-kicad-pcb">
        <comment>KiCad Printed Circuit Board</comment>
        <generic-icon name="org.kicad.kicad-custom.application-x-kicad-pcb"/>
        <glob pattern="*.kicad_pcb" weight="50"/>
    </mime-type>
</mime-info>
XML
  echo '<svg/>' > "$prefix/share/icons/hicolor/scalable/mimetypes/org.kicad.kicad-custom.application-x-kicad-pcb.svg"
  # An entry with PNG icons only, in several sizes (as text "64x64" sorts after "256x256": the
  # biggest must win), and one with no icon file at all (its Icon= is left as it is).
  local png_id=org.kicad.kicad-custom.pcbcalculator no_icon_id=org.kicad.kicad-custom.bitmap2component s
  printf '[Desktop Entry]\nType=Application\nName=KiCad Custom Calculator\nExec=pcb_calculator\nIcon=%s\n' \
    "$png_id" > "$prefix/share/applications/$png_id.desktop"
  for s in 48x48 256x256 64x64; do
    mkdir -p "$prefix/share/icons/hicolor/$s/apps"
    echo png > "$prefix/share/icons/hicolor/$s/apps/$png_id.png"
  done
  printf '[Desktop Entry]\nType=Application\nName=KiCad Custom Image Converter\nExec=bitmap2component\nIcon=%s\n' \
    "$no_icon_id" > "$prefix/share/applications/$no_icon_id.desktop"

  # Today's state: .kicad_pro opens in kicad-rotgrid through a user-level entry (implicit default).
  printf '[Desktop Entry]\nType=Application\nName=KiCad (rotated grid)\nExec=true %%f\nMimeType=application/x-kicad-project;\n' \
    > "$apps/kicad-rotgrid.desktop"
  update-desktop-database "$apps" 2>/dev/null

  # (run from a folder with a file in it: an icon lookup must not pick up the working folder's
  # files; --force: this test runs on feature branches too)
  mkdir -p "$h/cwd" && touch "$h/cwd/decoy.png"
  (cd "$h/cwd" && XDG_DATA_DIRS="$session" KICAD_PREFIX="$prefix" "$BUILD_SH" --desktop-only --force) \
    >"$h/out.log" 2>&1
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
  check "PNG-only icons: the largest size is used ($(sed -n 's/^Icon=//p' "$apps/$png_id.desktop" 2>/dev/null))" \
        grep -qxF "Icon=$prefix/share/icons/hicolor/256x256/apps/$png_id.png" "$apps/$png_id.desktop"
  check "no icon file: Icon= is left as it was ($(sed -n 's/^Icon=//p' "$apps/$no_icon_id.desktop" 2>/dev/null))" \
        grep -qxF "Icon=$no_icon_id" "$apps/$no_icon_id.desktop"
  check "main entry runs 'kicad-custom kicad %f'" \
        grep -qxF "Exec=$HOME/.local/bin/kicad-custom kicad %f" "$apps/org.kicad.kicad-custom.desktop"
  check "kicad-custom is on PATH via ~/.local/bin" \
        test "$(readlink -f "$HOME/.local/bin/kicad-custom")" = "$LAUNCHER"
  check "plain 'kicad' on PATH starts kicad-custom too" \
        test "$(readlink -f "$HOME/.local/bin/kicad")" = "$LAUNCHER"

  q() { XDG_DATA_DIRS="$session" xdg-mime query default "$1" 2>/dev/null; }
  check ".kicad_pro opens in kicad-custom, not kicad-rotgrid (got: $(q application/x-kicad-project))" \
        test "$(q application/x-kicad-project)" = "org.kicad.kicad-custom.desktop"
  check ".kicad_pcb opens in kicad-custom (got: $(q application/x-kicad-pcb))" \
        test "$(q application/x-kicad-pcb)" = "org.kicad.kicad-custom.pcbnew.desktop"
  check ".kicad_sch opens in kicad-custom (got: $(q application/x-kicad-schematic))" \
        test "$(q application/x-kicad-schematic)" = "org.kicad.kicad-custom.eeschema.desktop"
  check "gerbers open in kicad-custom (got: $(q application/x-gerber))" \
        test "$(q application/x-gerber)" = "org.kicad.kicad-custom.gerbview.desktop"
  check "the defaults are explicit (mimeapps.list), not left to search order" \
        grep -qxF "application/x-kicad-pcb=org.kicad.kicad-custom.pcbnew.desktop" "$XDG_CONFIG_HOME/mimeapps.list"
  check "*.kicad_pcb is a KiCad board in the user's MIME database" \
        grep -q ":application/x-kicad-pcb:\*\.kicad_pcb" "$XDG_DATA_HOME/mime/globs2"
  check "the KiCad board file icon is in the user's icon theme" \
        test -f "$XDG_DATA_HOME/icons/hicolor/scalable/mimetypes/org.kicad.kicad-custom.application-x-kicad-pcb.svg"
}

scenario "flatpak KiCad still installed" yes
scenario "flatpak KiCad removed" no

if [[ $fails -gt 0 ]]; then echo "$fails check(s) failed"; exit 1; fi
echo "all desktop-install checks passed"
