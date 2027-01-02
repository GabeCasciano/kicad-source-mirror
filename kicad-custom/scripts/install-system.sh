#!/usr/bin/env bash
# Install a finished build system-wide: the programs in /opt/kicad-custom, owned by root, the
# commands in /usr/local/bin and the menu entries, file types and icons in /usr/local/share.
# Called by build.sh when it installs to /opt/kicad-custom. Nothing in the home folder changes.
#
#   install-system.sh --stage DIR   only put the build in DIR/opt/kicad-custom, to look at it
#   install-system.sh [--from DIR]  install (from a stage made before); asks for sudo
#   install-system.sh --drop-before remove the build that the last install replaced
#
# The replaced build stays as /opt/kicad-custom.before until --drop-before or the next install.
set -euo pipefail

HERE="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
SRC="${KICAD_SRC:-$(git -C "$HERE" rev-parse --show-toplevel)}"
BUILD="${KICAD_BUILD:-$SRC/build}"
OPT=/opt/kicad-custom LIBS=/opt/kicad-libraries
APPS=(kicad-cli pcbnew eeschema gerbview pcb_calculator bitmap2component pl_editor)

make_stage() {  # make_stage <dir>
  local cprefix
  cprefix="$(sed -n 's/^CMAKE_INSTALL_PREFIX:[A-Z]*=//p' "$BUILD/CMakeCache.txt")"
  if [[ "$cprefix" != "$OPT" ]]; then
    echo "refusing: $BUILD is made for $cprefix, not $OPT (KICAD_PREFIX=$OPT build.sh --reconfigure)" >&2; return 1
  fi
  DESTDIR="$1" ninja -C "$BUILD" install >/dev/null
  mkdir -p "$1$OPT/libexec"
  sed -e "s#\\\$HOME/opt/kicad-custom#$OPT#g; s#\\\$HOME/opt/kicad-libraries#$LIBS#g; s#~/opt/kicad-libraries#$LIBS#g" \
      "$HERE/kicad-custom" > "$1$OPT/libexec/kicad-custom"
  chmod 755 "$1$OPT/libexec/kicad-custom"
}

ours() { [[ -L "$1" && "$(readlink "$1")" == *kicad-custom* ]] || grep -q kicad-custom "$1" 2>/dev/null; }

as_root() {  # as_root <stage>
  local stage="$1" n f share=/usr/local/share
  [[ -x "$stage$OPT/bin/kicad" && -x "$stage$OPT/libexec/kicad-custom" ]] || { echo "no build in $stage" >&2; return 1; }
  if pgrep -f "^$OPT/bin/" >/dev/null; then echo "KiCad is running from $OPT; close it first." >&2; return 1; fi
  for n in kicad kicad-custom "${APPS[@]}"; do  # only commands of ours are written over
    f="/usr/local/bin/$n"
    if [[ -e "$f" || -L "$f" ]] && ! ours "$f"; then
      echo "$f is there already and is not kicad-custom's" >&2; return 1
    fi
  done
  rm -rf "$OPT.new"; cp -r --preserve=mode,timestamps,links "$stage$OPT" "$OPT.new"
  chown -R root:root "$OPT.new"; chmod -R go-w,a+rX "$OPT.new"
  if [[ -e "$OPT" ]]; then rm -rf "$OPT.before"; mv "$OPT" "$OPT.before"; fi
  mv "$OPT.new" "$OPT"
  python3 -m compileall -q "$OPT/lib/python3" "$OPT/share/kicad/scripting" || true
  if [[ -d "$stage/libraries" && ! -e "$LIBS/10.0" ]]; then
    mkdir -p "$LIBS"; cp -r "$stage/libraries" "$LIBS/10.0"; chown -R root:root "$LIBS"; chmod -R go-w,a+rX "$LIBS"
  fi
  ln -sfn "$OPT/libexec/kicad-custom" /usr/local/bin/kicad-custom; ln -sfn kicad-custom /usr/local/bin/kicad
  for n in "${APPS[@]}"; do
    printf '#!/bin/sh\nexec /usr/local/bin/kicad-custom %s "$@"\n' "$n" > "/usr/local/bin/$n"; chmod 755 "/usr/local/bin/$n"
  done
  mkdir -p "$share/applications" "$share/mime/packages" "$share/icons/hicolor"
  for f in "$OPT"/share/applications/*.desktop; do
    sed -E 's#^Exec=#Exec=/usr/local/bin/kicad-custom #' "$f" > "$share/applications/$(basename "$f")"
    chmod 644 "$share/applications/$(basename "$f")"
  done
  cp "$OPT"/share/mime/packages/*.xml "$share/mime/packages/"
  cp -r "$OPT/share/icons/hicolor/." "$share/icons/hicolor/"
  update-mime-database "$share/mime" >/dev/null 2>&1 || true
  update-desktop-database "$share/applications" 2>/dev/null || true
}

case "${1:-}" in
  --stage) mkdir -p "$2"; make_stage "$(readlink -f "$2")"; exit ;;
  --as-root) as_root "$2"; exit ;;
  --drop-before) sudo rm -rf "$OPT.before"; exit ;;
  --from) stage="$(readlink -f "$2")" ;;
  "") stage="$(mktemp -d "${TMPDIR:-/var/tmp}/kicad-stage.XXXXXX")"; trap 'rm -rf "$stage"' EXIT; make_stage "$stage" ;;
  *) sed -n '2,11p' "$0"; exit 2 ;;
esac
if [[ ! -e "$LIBS/10.0" ]]; then KICAD_LIBRARIES="$stage/libraries" "$HERE/install-libraries.sh"; fi
sudo "$HERE/install-system.sh" --as-root "$stage"
echo "Installed in $OPT. Start it with: kicad"
if [[ -e "$OPT.before" ]]; then echo "The build before it is in $OPT.before; remove it with: $HERE/install-system.sh --drop-before"; fi
