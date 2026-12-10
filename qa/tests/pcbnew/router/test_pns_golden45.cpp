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
#include <pcbnew_utils/board_file_utils.h>
#include <pcbnew_utils/board_test_utils.h>
#include <settings/settings_manager.h>

#include "pns_route_script.h"

#include <wx/utils.h>

#include <algorithm>
#include <fstream>
#include <map>
#include <sstream>

using namespace KI_TEST;

namespace
{

const ROUTE_SCRIPT R1{ "R1", wxS( "rotated_grid/rotated_pads" ), wxS( "U1" ), wxS( "U2" ),
                       { { ROUTE_STEP::MOVE, MmPt( 106, 98.5 ) }, { ROUTE_STEP::FINISH } } };

const ROUTE_SCRIPT R2{ "R2", wxS( "any_angle/hug_obstacles" ), wxS( "TP1" ), wxS( "TP2" ),
                       { { ROUTE_STEP::MOVE, MmPt( 110, 90 ) }, { ROUTE_STEP::FINISH } } };

const ROUTE_SCRIPT R3{ "R3", wxS( "any_angle/hug_obstacles" ), wxS( "TP3" ), wxS( "TP4" ),
                       { { ROUTE_STEP::MOVE, MmPt( 110, 98.5 ) }, { ROUTE_STEP::FINISH } } };

const ROUTE_SCRIPT R4{ "R4", wxS( "any_angle/hug_obstacles" ), wxS( "TP5" ), wxS( "TP6" ),
                       { { ROUTE_STEP::MOVE, MmPt( 121.5, 91.5 ) },
                         { ROUTE_STEP::MOVE, MmPt( 126, 94.5 ) },
                         { ROUTE_STEP::FINISH } } };

const ROUTE_SCRIPT R5{ "R5", wxS( "any_angle/hug_obstacles" ), wxS( "J1" ), wxS( "J2" ),
                       { { ROUTE_STEP::MOVE, MmPt( 106, 110.5 ) },
                         { ROUTE_STEP::VIA, {}, B_Cu },
                         { ROUTE_STEP::FIX, MmPt( 106, 110.5 ) },
                         { ROUTE_STEP::MOVE, MmPt( 115, 112 ) },
                         { ROUTE_STEP::FINISH } } };

using GOLDENS = std::map<std::string, std::vector<std::string>>;


/**
 * Every golden run: R1..R5 x {MITERED_45, ROUNDED_45, MITERED_90, ROUNDED_90} x {WALK, SHOVE,
 * MARK} x frame {0, 21} degrees, keyed "<route>/<CORNER>/<MODE>/<frame>".  Each run's lines
 * start with "fixed=<0|1>", then its sorted commit lines.  aAnyAngle sets the any-angle flag on
 * every run (it only acts in WALK).
 */
GOLDENS RunGoldenMatrix( bool aAnyAngle = false )
{
    SETTINGS_MANAGER                         settingsManager;
    std::map<wxString, std::unique_ptr<BOARD>> boards;

    const std::vector<const ROUTE_SCRIPT*> routes = { &R1, &R2, &R3, &R4, &R5 };

    const std::vector<std::pair<std::string, DIRECTION_45::CORNER_MODE>> corners = {
        { "MITERED_45", DIRECTION_45::CORNER_MODE::MITERED_45 },
        { "ROUNDED_45", DIRECTION_45::CORNER_MODE::ROUNDED_45 },
        { "MITERED_90", DIRECTION_45::CORNER_MODE::MITERED_90 },
        { "ROUNDED_90", DIRECTION_45::CORNER_MODE::ROUNDED_90 }
    };

    const std::vector<std::pair<std::string, PNS::PNS_MODE>> modes = {
        { "WALK", PNS::RM_Walkaround }, { "SHOVE", PNS::RM_Shove }, { "MARK", PNS::RM_MarkObstacles }
    };

    GOLDENS runs;

    for( const ROUTE_SCRIPT* route : routes )
    {
        std::unique_ptr<BOARD>& board = boards[route->board];

        if( !board )
        {
            LoadBoard( settingsManager, route->board, board );
            BOOST_REQUIRE( board );
        }

        for( const auto& [cornerName, corner] : corners )
        {
            for( const auto& [modeName, mode] : modes )
            {
                for( int frameDeg : { 0, 21 } )
                {
                    ROUTE_OPTIONS opts;
                    opts.mode = mode;
                    opts.corner = corner;
                    opts.frameDeg = frameDeg;
                    opts.anyAngle = aAnyAngle;

                    ROUTE_RESULT r = RunRouteScript( *board, *route, opts );

                    std::vector<std::string> lines = { r.fixed ? "fixed=1" : "fixed=0" };
                    lines.insert( lines.end(), r.log.begin(), r.log.end() );

                    runs[route->name + "/" + cornerName + "/" + modeName + "/"
                         + std::to_string( frameDeg )] = std::move( lines );
                }
            }
        }
    }

    return runs;
}


std::string GoldenPath()
{
    return KI_TEST::GetPcbnewTestDataDir() + "any_angle/golden45.txt";
}


GOLDENS ReadGoldens( const std::string& aPath )
{
    GOLDENS            goldens;
    std::ifstream      in( aPath );
    std::string        line;
    std::vector<std::string>* current = nullptr;

    while( std::getline( in, line ) )
    {
        if( line.empty() || line[0] == '#' )
            continue;

        if( line.rfind( "== ", 0 ) == 0 )
        {
            std::istringstream head( line.substr( 3 ) );
            std::string        id, fixed;

            head >> id >> fixed;
            current = &goldens[id];
            current->push_back( fixed );
        }
        else if( current )
        {
            current->push_back( line );
        }
    }

    return goldens;
}


void WriteGoldens( const std::string& aPath, const GOLDENS& aGoldens )
{
    std::ofstream out( aPath );
    wxString      base;

    if( !wxGetEnv( wxS( "KICAD_PNS_GOLDEN_BASE" ), &base ) )
        base = wxS( "unknown" );

    out << "# recorded on " << base.ToStdString() << "\n";

    for( const auto& [id, lines] : aGoldens )
    {
        out << "== " << id << " " << ( lines.empty() ? std::string( "fixed=0" ) : lines.front() )
            << "\n";

        for( size_t i = 1; i < lines.size(); i++ )
            out << lines[i] << "\n";
    }
}


/// The lines only in aWant ("-") and only in aGot ("+").
std::string DiffLines( const std::vector<std::string>& aWant, const std::vector<std::string>& aGot )
{
    std::ostringstream out;

    for( const std::string& l : aWant )
    {
        if( std::find( aGot.begin(), aGot.end(), l ) == aGot.end() )
            out << "-" << l << "\n";
    }

    for( const std::string& l : aGot )
    {
        if( std::find( aWant.begin(), aWant.end(), l ) == aWant.end() )
            out << "+" << l << "\n";
    }

    return out.str();
}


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


BOOST_AUTO_TEST_CASE( MatchesGoldens )
{
    GOLDENS got = RunGoldenMatrix();

    if( wxGetEnv( wxS( "KICAD_PNS_GOLDEN_RECORD" ), nullptr ) )
    {
        WriteGoldens( GoldenPath(), got );
        BOOST_TEST_MESSAGE( "recorded " << got.size() << " runs to " << GoldenPath() );
        return;
    }

    GOLDENS want = ReadGoldens( GoldenPath() );
    BOOST_REQUIRE_EQUAL( want.size(), 120u );

    for( const auto& [id, lines] : got )
        BOOST_CHECK_MESSAGE( lines == want[id], id << " differs:\n" << DiffLines( want[id], lines ) );
}


BOOST_AUTO_TEST_CASE( AnyAngleFlagIsInertOutsideWalkaround )
{
    GOLDENS got = RunGoldenMatrix( true );
    GOLDENS want = ReadGoldens( GoldenPath() );
    int     compared = 0;

    BOOST_REQUIRE_EQUAL( want.size(), 120u );

    for( const auto& [id, lines] : got )
    {
        if( id.find( "/SHOVE/" ) == std::string::npos && id.find( "/MARK/" ) == std::string::npos )
            continue;

        compared++;
        BOOST_CHECK_MESSAGE( lines == want[id], id << " differs:\n" << DiffLines( want[id], lines ) );
    }

    BOOST_CHECK_EQUAL( compared, 80 );
}


BOOST_AUTO_TEST_CASE( MatrixIsDeterministic )
{
    BOOST_CHECK( RunGoldenMatrix() == RunGoldenMatrix() );
}


BOOST_AUTO_TEST_SUITE_END()
