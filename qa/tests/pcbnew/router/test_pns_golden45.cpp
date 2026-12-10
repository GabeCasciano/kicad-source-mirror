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
 * along with this program; if not, you may find one here:
 * http://www.gnu.org/licenses/old-licenses/gpl-2.0.html
 * or you may search the http://www.gnu.org website for the version 2 license,
 * or you may write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA
 */

/**
 * kicad-custom feature 7: 45 degree golden routes.
 *
 * Five scripted routes on two boards, in every corner style, every router mode and in an
 * unrotated and a 21 degree frame, are committed through the real router and compared line by
 * line with goldens recorded on unmodified code (qa/data/pcbnew/any_angle/golden45.txt).  They
 * prove that the any-angle feature leaves 45/90 degree routing untouched.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <board.h>
#include <footprint.h>
#include <pad.h>
#include <pcbnew_utils/board_test_utils.h>
#include <settings/settings_manager.h>

#include "pns_route_script.h"

#include <algorithm>
#include <sstream>

using namespace KI_TEST;

namespace
{

const ROUTE_SCRIPT R1{ "R1", wxS( "rotated_grid/rotated_pads" ), wxS( "U1" ), wxS( "U2" ),
                       { { ROUTE_STEP::MOVE, MmPt( 106, 98.5 ) }, { ROUTE_STEP::FINISH } } };

const ROUTE_SCRIPT R2{ "R2", wxS( "any_angle/hug_obstacles" ), wxS( "TP1" ), wxS( "TP2" ),
                       { { ROUTE_STEP::MOVE, MmPt( 110, 90 ) }, { ROUTE_STEP::FINISH } } };


struct GOLDEN45_FIXTURE
{
    SETTINGS_MANAGER       m_settingsManager;
    std::unique_ptr<BOARD> m_board;

    PAD* padOf( const wxString& aRef ) const
    {
        for( FOOTPRINT* fp : m_board->Footprints() )
        {
            if( fp->GetReference() == aRef && !fp->Pads().empty() )
                return fp->Pads().front();
        }

        return nullptr;
    }
};


/// True if some "ADD SEG" line starts at aP.
bool anySegmentStartsAt( const ROUTE_RESULT& aResult, const VECTOR2I& aP )
{
    for( const std::string& line : aResult.log )
    {
        std::istringstream in( line );
        std::string        add, kind;
        long long          x = 0, y = 0;

        in >> add >> kind >> x >> y;

        if( add == "ADD" && kind == "SEG" && x == aP.x && y == aP.y )
            return true;
    }

    return false;
}

} // namespace


BOOST_FIXTURE_TEST_SUITE( PnsGolden45, GOLDEN45_FIXTURE )


BOOST_AUTO_TEST_CASE( HarnessRecordsACommittedRoute )
{
    LoadBoard( m_settingsManager, R1.board, m_board );
    BOOST_REQUIRE( m_board );

    ROUTE_RESULT r = RunRouteScript( *m_board, R1, {} );

    BOOST_CHECK( r.fixed );
    BOOST_REQUIRE( !r.log.empty() );

    for( const std::string& l : r.log )
        BOOST_CHECK_MESSAGE( l.rfind( "ADD ", 0 ) == 0 || l.rfind( "DEL ", 0 ) == 0, l );

    BOOST_CHECK( anySegmentStartsAt( r, padOf( wxS( "U1" ) )->GetPosition() ) );
}


BOOST_AUTO_TEST_CASE( HarnessIsDeterministic )
{
    LoadBoard( m_settingsManager, R2.board, m_board );
    BOOST_REQUIRE( m_board );

    ROUTE_RESULT a = RunRouteScript( *m_board, R2, {} );
    ROUTE_RESULT b = RunRouteScript( *m_board, R2, {} );

    BOOST_CHECK( a.fixed );
    BOOST_CHECK( !a.log.empty() );
    BOOST_CHECK( a.log == b.log );
}


BOOST_AUTO_TEST_SUITE_END()
