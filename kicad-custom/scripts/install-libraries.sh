#!/usr/bin/env bash
# Put KiCad 10's official libraries where kicad-custom (and the legacy kicad-rotgrid) look for
# them, so neither needs the flatpak:
#
#   ~/opt/kicad-libraries/10.0/{symbols,footprints,3dmodels,template}
#
# Each one is copied from the flatpak's library package while that is installed (same files,
# no download), otherwise cloned from KiCad's GitLab at the matching tag. A folder that is
# already there is left alone; delete it to fetch it again.
#
#   install-libraries.sh [--dry-run]
#
# Overrides: KICAD_LIBRARIES (destination), KICAD_LIBRARY_TAG (default 10.0.8),
# KICAD_FLATPAK_RUNTIMES (colon-separated flatpak runtime folders).
set -euo pipefail

DEST="${KICAD_LIBRARIES:-$HOME/opt/kicad-libraries/10.0}"
TAG="${KICAD_LIBRARY_TAG:-10.0.8}"
FLATPAK_RUNTIMES="${KICAD_FLATPAK_RUNTIMES:-/var/lib/flatpak/runtime:$HOME/.local/share/flatpak/runtime}"
DRY=0
case "${1:-}" in
  --dry-run) DRY=1 ;;
  "") ;;
  -h|--help) sed -n '2,16p' "$0"; exit 0 ;;
  *) echo "unknown option: $1" >&2; exit 2 ;;
esac
run() { if [[ $DRY == 1 ]]; then echo "would run: $*"; else "$@"; fi; }

IFS=: read -r -a roots <<< "$FLATPAK_RUNTIMES"
#        flatpak package  folder      GitLab repo (gitlab.com/kicad/libraries/...)
for spec in "Symbols         symbols     kicad-symbols" \
            "Footprints      footprints  kicad-footprints" \
            "Packages3D      3dmodels    kicad-packages3D" \
            "Templates       template    kicad-templates"; do
  read -r pkg sub repo <<< "$spec"
  if [[ -e "$DEST/$sub" ]]; then echo "$sub: already in $DEST"; continue; fi
  src=""
  for r in "${roots[@]}"; do
    d="$r/org.kicad.KiCad.Library.$pkg/x86_64/stable/active/files/$sub"
    if [[ -d "$d" ]]; then src="$d"; break; fi
  done
  run mkdir -p "$DEST"
  run rm -rf "$DEST/$sub.partial"
  if [[ -n "$src" ]]; then
    echo "$sub: copying from the flatpak's library package ($src)"
    run cp -a "$src" "$DEST/$sub.partial"
  else
    echo "$sub: cloning $repo $TAG from KiCad's GitLab"
    run git clone --quiet --depth 1 --branch "$TAG" \
        "https://gitlab.com/kicad/libraries/$repo.git" "$DEST/$sub.partial"
  fi
  run mv "$DEST/$sub.partial" "$DEST/$sub"
done
# The stock library tables, which the global tables' "KiCad" entry includes. A copy from the
# flatpak has none (they lived outside template/ there): fetch them from the library repos.
for spec in "sym-lib-table kicad-symbols" "fp-lib-table kicad-footprints"; do
  read -r t repo <<< "$spec"
  [[ -e "$DEST/template/$t" ]] && continue
  echo "$t: fetching from $repo $TAG"
  run mkdir -p "$DEST/template"
  run curl -fsSL -o "$DEST/template/$t" "https://gitlab.com/kicad/libraries/$repo/-/raw/$TAG/$t"
done
# kicad-symbols' table names source-format folders (X.kicad_symdir); its install step turns
# them into X.kicad_sym files, which is what the flatpak copy holds. Match the table to that.
if [[ $DRY == 0 && -f "$DEST/template/sym-lib-table" ]] && \
   ! compgen -G "$DEST/symbols/*.kicad_symdir" >/dev/null && compgen -G "$DEST/symbols/*.kicad_sym" >/dev/null; then
  sed -i 's|\.kicad_symdir"|.kicad_sym"|g' "$DEST/template/sym-lib-table"
fi
if [[ ! -e "$DEST/template/design-block-lib-table" ]]; then
  echo "design-block-lib-table: writing an empty one (KiCad's design-block library is empty)"
  if [[ $DRY == 0 ]]; then
    mkdir -p "$DEST/template"
    printf '(design_block_lib_table\n  (version 7)\n)\n' > "$DEST/template/design-block-lib-table"
  fi
fi
echo "KiCad libraries in $DEST"
