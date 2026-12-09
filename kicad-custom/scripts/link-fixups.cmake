# Included by build.sh via CMAKE_PROJECT_kicad_INCLUDE (no change to KiCad's sources).
#
# mold resolves static-archive members regardless of link order, so a few small
# executables pull in archive objects that GNU ld would skip (e.g. eda_base_frame.o
# from libcommon.a) and then fail on symbols those objects need (Kiface(), the
# PCB_IO_* importers). Link just those targets with GNU ld; everything else keeps
# mold's fast links.

include_guard( GLOBAL )

function( _kicad_custom_link_fixups )
    foreach( tgt idf2vrml qa_sexpr qa_kinng qa_gerbview )
        if( TARGET ${tgt} )
            set_property( TARGET ${tgt} APPEND PROPERTY LINK_OPTIONS -fuse-ld=bfd )
        endif()
    endforeach()
endfunction()

cmake_language( DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL _kicad_custom_link_fixups )
