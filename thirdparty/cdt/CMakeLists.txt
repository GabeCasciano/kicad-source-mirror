# CDT (constrained Delaunay triangulation with Ruppert refinement), header-only and unmodified.
# See README.kicad.md.  Used by the kicad-custom PDN IR-drop mesher (pcbnew/pdn/pdn_mesher.cpp).
add_library( cdt INTERFACE )

target_include_directories( cdt SYSTEM INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include )
