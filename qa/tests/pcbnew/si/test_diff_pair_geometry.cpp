/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/**
 * The diff-pair parallel projection shared by the DRC's coupling test and kicad-custom's SI
 * topology (pcbnew/drc/diff_pair_coupling_geometry).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <drc/diff_pair_coupling_geometry.h>
#include <geometry/seg.h>


BOOST_AUTO_TEST_SUITE( DiffPairGeometry )


BOOST_AUTO_TEST_CASE( ClipsToOverlap )
{
    const int MM = 1000000;
    SEG       p( VECTOR2I( 0, 0 ), VECTOR2I( 10 * MM, 0 ) );
    SEG       n( VECTOR2I( 2 * MM, 300000 ), VECTOR2I( 15 * MM, 300000 ) );
    SEG       pClip, nClip;

    BOOST_REQUIRE( DiffPairCommonParallelProjection( p, n, pClip, nClip ) );
    BOOST_CHECK_LE( std::abs( pClip.Length() - 8 * MM ), 1 );
    BOOST_CHECK_LE( std::abs( nClip.Length() - 8 * MM ), 1 );
    BOOST_CHECK_EQUAL( pClip.A, VECTOR2I( 2 * MM, 0 ) );
    BOOST_CHECK_EQUAL( nClip.A, VECTOR2I( 2 * MM, 300000 ) );
}


BOOST_AUTO_TEST_CASE( DisjointSegmentsDontCouple )
{
    const int MM = 1000000;
    SEG       p( VECTOR2I( 0, 0 ), VECTOR2I( 10 * MM, 0 ) );
    SEG       n( VECTOR2I( 11 * MM, 300000 ), VECTOR2I( 15 * MM, 300000 ) );
    SEG       pClip, nClip;

    BOOST_CHECK( !DiffPairCommonParallelProjection( p, n, pClip, nClip ) );
}


BOOST_AUTO_TEST_SUITE_END()
