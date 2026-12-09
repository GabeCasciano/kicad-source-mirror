#!/usr/bin/env bash
# Tests for the kicad-custom launcher (first-run settings copy, app selection), each in a
# scratch HOME so nothing real is touched.
set -uo pipefail

HERE="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
LAUNCHER="$HERE/../kicad-custom"
fails=0
check() {  # check <description> <command...>
  local what="$1"; shift
  if "$@"; then echo "ok   - $what"; else echo "FAIL - $what"; fails=$((fails + 1)); fi
}
run() {  # run <home> <args...>: launcher in a clean environment rooted at <home>
  local home="$1"; shift
  env -i HOME="$home" PATH=/usr/bin:/bin KICAD_PREFIX=/opt/fake-kicad-custom "$LAUNCHER" "$@"
}
scratch() { mktemp -d "${TMPDIR:-/tmp}/kc-launcher-XXXXXX"; }

# (a) first start copies the current native settings
h=$(scratch)
mkdir -p "$h/.config/kicad/10.0"
echo '{"a":1}' > "$h/.config/kicad/10.0/pcbnew.json"
echo '(fp_lib_table)' > "$h/.config/kicad/10.0/fp-lib-table"
run "$h" --dry-run >/dev/null 2>&1
check "first start copies pcbnew.json into ~/.config/kicad-custom/10.0" \
      cmp -s "$h/.config/kicad/10.0/pcbnew.json" "$h/.config/kicad-custom/10.0/pcbnew.json"
check "first start copies fp-lib-table into ~/.config/kicad-custom/10.0" \
      cmp -s "$h/.config/kicad/10.0/fp-lib-table" "$h/.config/kicad-custom/10.0/fp-lib-table"

# (b) later starts never overwrite kicad-custom's own settings
echo '{"a":2}' > "$h/.config/kicad/10.0/pcbnew.json"
run "$h" --dry-run >/dev/null 2>&1
check "second start leaves ~/.config/kicad-custom/10.0/pcbnew.json alone" \
      grep -qF '{"a":1}' "$h/.config/kicad-custom/10.0/pcbnew.json"
rm -rf "$h"

# (c) without native settings, only the flatpak's library tables are copied
h=$(scratch)
mkdir -p "$h/.var/app/org.kicad.KiCad/config/kicad/10.0"
echo '(sym_lib_table)' > "$h/.var/app/org.kicad.KiCad/config/kicad/10.0/sym-lib-table"
echo '{"flatpak":true}' > "$h/.var/app/org.kicad.KiCad/config/kicad/10.0/pcbnew.json"
run "$h" --dry-run >/dev/null 2>&1
check "without native settings the flatpak sym-lib-table is copied" \
      test -f "$h/.config/kicad-custom/10.0/sym-lib-table"
check "without native settings the flatpak's other settings are not copied" \
      test ! -e "$h/.config/kicad-custom/10.0/pcbnew.json"
rm -rf "$h"

# (d) app selection and arguments
h=$(scratch)
out=$(run "$h" --dry-run pcbnew x.kicad_pcb 2>/dev/null)
check "'pcbnew x.kicad_pcb' runs the installed pcbnew with the file" \
      grep -qF "/opt/fake-kicad-custom/bin/pcbnew x.kicad_pcb" <<<"$out"
out=$(run "$h" --dry-run 2>/dev/null)
check "no app given runs the project manager (kicad)" \
      grep -qF "/opt/fake-kicad-custom/bin/kicad" <<<"$out"
out=$(run "$h" --dry-run some.kicad_pro 2>/dev/null)
check "a file without an app goes to the project manager" \
      grep -qF "/opt/fake-kicad-custom/bin/kicad some.kicad_pro" <<<"$out"
out=$(run "$h" --dry-run 2>/dev/null)
check "the stock symbol libraries are passed in KICAD10_SYMBOL_DIR" \
      grep -q "^KICAD10_SYMBOL_DIR=" <<<"$out"
rm -rf "$h"

if [[ $fails -gt 0 ]]; then echo "$fails check(s) failed"; exit 1; fi
echo "all launcher checks passed"
