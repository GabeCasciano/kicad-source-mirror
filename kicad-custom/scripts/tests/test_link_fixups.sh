#!/usr/bin/env bash
# link-fixups.cmake, which build.sh hands to KiCad's configure (CMAKE_PROJECT_kicad_INCLUDE),
# links a few side targets with GNU ld instead of mold and carries kicad-custom's names only.
# Configures a tiny scratch project named "kicad" that includes it the same way; nothing of
# KiCad is configured or built.
set -uo pipefail

HERE="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
FIXUPS="$HERE/../link-fixups.cmake"
fails=0
check() {  # check <description> <command...>
  local what="$1"; shift
  if "$@"; then echo "ok   - $what"; else echo "FAIL - $what"; fails=$((fails + 1)); fi
}

h=$(mktemp -d "${TMPDIR:-/tmp}/kc-fixups-XXXXXX")
trap 'rm -rf "$h"' EXIT

check "link-fixups.cmake names nothing after the old rotgrid build" \
      bash -c '! grep -qi "rotgrid" "$1"' _ "$FIXUPS"

mkdir -p "$h/src"
cat > "$h/src/CMakeLists.txt" <<'CMAKE'
cmake_minimum_required( VERSION 3.22 )
project( kicad NONE )
add_custom_target( idf2vrml )
add_custom_target( qa_gerbview )
add_custom_target( pcbnew )
# runs after link-fixups.cmake's deferred call (deferred calls run in the order they were made)
function( report_link_options )
    foreach( tgt idf2vrml qa_gerbview pcbnew )
        get_property( opts TARGET ${tgt} PROPERTY LINK_OPTIONS )
        message( STATUS "LINK_OPTIONS ${tgt}=[${opts}]" )
    endforeach()
endfunction()
cmake_language( DEFER CALL report_link_options )
CMAKE
cmake -S "$h/src" -B "$h/build" -DCMAKE_PROJECT_kicad_INCLUDE="$FIXUPS" >"$h/out" 2>&1
rc=$?
check "a project including link-fixups.cmake configures (exit $rc)" test "$rc" -eq 0
check "idf2vrml links with GNU ld" grep -qF "LINK_OPTIONS idf2vrml=[-fuse-ld=bfd]" "$h/out"
check "qa_gerbview links with GNU ld" grep -qF "LINK_OPTIONS qa_gerbview=[-fuse-ld=bfd]" "$h/out"
check "other targets keep the default linker" grep -qF "LINK_OPTIONS pcbnew=[]" "$h/out"
[[ $fails -gt 0 ]] && sed 's/^/    | /' "$h/out" | tail -15

if [[ $fails -gt 0 ]]; then echo "$fails check(s) failed"; exit 1; fi
echo "all link-fixups checks passed"
