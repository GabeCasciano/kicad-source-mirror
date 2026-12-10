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
 * kicad-custom feature 7: the "Any angle" corner style -- its setting, and routing with it
 * through the real ROUTER / LINE_PLACER.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include "pns_route_script.h"

#include <board.h>
#include <connectivity/connectivity_data.h>
#include <drc/drc_item.h>
#include <footprint.h>
#include <pad.h>
#include <pcb_track.h>
#include <pcbnew_utils/board_test_utils.h>
#include <settings/settings_manager.h>
#include <geometry/shape_arc.h>
#include <router/pns_kicad_iface.h>
#include <router/pns_line.h>
#include <router/pns_node.h>
#include <router/pns_router.h>
#include <router/pns_routing_settings.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <set>
#include <sstream>


BOOST_AUTO_TEST_SUITE( PnsAnyAngleSettings )


BOOST_AUTO_TEST_CASE( DefaultsOff )
{
    PNS::ROUTING_SETTINGS settings( nullptr, "" );

    BOOST_CHECK( !settings.GetAnyAngle() );
    BOOST_CHECK( !settings.AnyAngleActive() );
}


BOOST_AUTO_TEST_CASE( JsonRoundTrip )
{
    PNS::ROUTING_SETTINGS settings( nullptr, "" );

    settings.SetAnyAngle( true );
    settings.Store();

    std::optional<bool> stored = settings.Get<bool>( "any_angle" );
    BOOST_REQUIRE( stored );
    BOOST_CHECK( *stored );

    settings.Set<bool>( "any_angle", false );
    settings.Load();
    BOOST_CHECK( !settings.GetAnyAngle() );
}


BOOST_AUTO_TEST_CASE( ActiveOnlyInWalkaround )
{
    for( bool anyAngle : { false, true } )
    {
        for( PNS::PNS_MODE mode : { PNS::RM_MarkObstacles, PNS::RM_Shove, PNS::RM_Walkaround } )
        {
            PNS::ROUTING_SETTINGS settings( nullptr, "" );
            settings.SetMode( mode );
            settings.SetAnyAngle( anyAngle );

            BOOST_CHECK_EQUAL( settings.GetAnyAngle(), anyAngle );
            BOOST_CHECK_MESSAGE( settings.AnyAngleActive() == ( anyAngle && mode == PNS::RM_Walkaround ),
                                 "any angle " << anyAngle << ", mode " << (int) mode );
        }
    }
}


BOOST_AUTO_TEST_SUITE_END()


using namespace KI_TEST;

namespace
{

const wxString BOARD_NAME = wxS( "any_angle/hug_obstacles" );

ROUTE_SCRIPT script( const std::string& aName, const wxString& aFrom, const wxString& aTo,
                     std::vector<ROUTE_STEP> aSteps )
{
    return ROUTE_SCRIPT{ aName, BOARD_NAME, aFrom, aTo, std::move( aSteps ) };
}


// the plan's areas (section "Board")
const ROUTE_SCRIPT A = script( "A", wxS( "TP1" ), wxS( "TP2" ),
                               { { ROUTE_STEP::MOVE, MmPt( 110, 90 ) }, { ROUTE_STEP::FINISH } } );
const ROUTE_SCRIPT B = script( "B", wxS( "TP3" ), wxS( "TP4" ),
                               { { ROUTE_STEP::MOVE, MmPt( 110, 98.5 ) }, { ROUTE_STEP::FINISH } } );
const ROUTE_SCRIPT C = script( "C", wxS( "TP5" ), wxS( "TP6" ),
                               { { ROUTE_STEP::MOVE, MmPt( 121.5, 91.5 ) },
                                 { ROUTE_STEP::MOVE, MmPt( 126, 94.5 ) },
                                 { ROUTE_STEP::FINISH } } );
const ROUTE_SCRIPT D = script( "D", wxS( "TP7" ), wxS( "TP8" ),
                               { { ROUTE_STEP::MOVE, MmPt( 120.65, 103 ) }, { ROUTE_STEP::FINISH } } );
const ROUTE_SCRIPT E = script( "E", wxS( "TP9" ), wxS( "TP10" ),
                               { { ROUTE_STEP::MOVE, MmPt( 140, 90 ) }, { ROUTE_STEP::FINISH } } );
const ROUTE_SCRIPT F1 = script( "F1", wxS( "TP11" ), wxS( "TP12" ),
                                { { ROUTE_STEP::MOVE, MmPt( 140, 99 ) }, { ROUTE_STEP::FINISH } } );
const ROUTE_SCRIPT F2 = script( "F2", wxS( "TP17" ), wxS( "TP18" ),
                                { { ROUTE_STEP::MOVE, MmPt( 149, 112.5 ) }, { ROUTE_STEP::FINISH } } );
const ROUTE_SCRIPT G = script( "G", wxS( "J1" ), wxS( "J2" ),
                               { { ROUTE_STEP::MOVE, MmPt( 106, 110.5 ) },
                                 { ROUTE_STEP::VIA, {}, B_Cu },
                                 { ROUTE_STEP::FIX, MmPt( 106, 110.5 ) },
                                 { ROUTE_STEP::MOVE, MmPt( 115, 112 ) },
                                 { ROUTE_STEP::FINISH } } );
const ROUTE_SCRIPT H = script( "H", wxS( "TP13" ), wxS( "TP14" ),
                               { { ROUTE_STEP::MOVE, MmPt( 134.563, 107.076 ) },
                                 { ROUTE_STEP::FINISH } } );


ROUTE_OPTIONS anyAngle( int aTrackWidth = 200000 )
{
    ROUTE_OPTIONS opts;
    opts.mode = PNS::RM_Walkaround;
    opts.anyAngle = true;
    opts.trackWidth = aTrackWidth;
    return opts;
}


struct AA_ROUTING_FIXTURE
{
    SETTINGS_MANAGER       m_settingsManager;
    std::unique_ptr<BOARD> m_board;

    AA_ROUTING_FIXTURE()
    {
        LoadBoard( m_settingsManager, BOARD_NAME, m_board );
        BOOST_REQUIRE( m_board );
    }

    PAD* padOf( const wxString& aRef ) const
    {
        for( FOOTPRINT* fp : m_board->Footprints() )
        {
            if( fp->GetReference() == aRef && !fp->Pads().empty() )
                return fp->Pads().front();
        }

        return nullptr;
    }

    VECTOR2I posOf( const wxString& aRef ) const
    {
        PAD* pad = padOf( aRef );
        BOOST_REQUIRE( pad );
        return pad->GetPosition();
    }

    /// Copper DRC after applying aResult; every violation is reported.
    void checkCleanAfterApply( ROUTE_RESULT& aResult, const std::string& aWhat )
    {
        ApplyToBoard( *m_board, aResult );

        for( const std::shared_ptr<DRC_ITEM>& v : CopperDrc( *m_board ) )
            BOOST_ERROR( aWhat << ": " << v->GetErrorMessage( false ).ToStdString() );
    }

    /// Are aA's and aB's first pads in one copper cluster of the board?
    bool padsConnected( const wxString& aA, const wxString& aB )
    {
        m_board->BuildConnectivity();
        const std::vector<BOARD_CONNECTED_ITEM*> cluster =
                m_board->GetConnectivity()->GetConnectedItems( padOf( aA ) );
        return std::find( cluster.begin(), cluster.end(), padOf( aB ) ) != cluster.end();
    }

    /// The board's track or arc of net aNet that has an end at aEnd (or of kind aType anywhere).
    PCB_TRACK* trackOf( const wxString& aNet, KICAD_T aType, std::optional<VECTOR2I> aEnd )
    {
        for( PCB_TRACK* t : m_board->Tracks() )
        {
            if( t->Type() != aType || t->GetNetname() != aNet )
                continue;

            if( !aEnd || t->GetStart() == *aEnd || t->GetEnd() == *aEnd )
                return t;
        }

        return nullptr;
    }

    /// Does aChain (board coordinates, on F.Cu, aRef's net, aWidth wide) collide in a fresh
    /// PNS world of the board?
    bool collides( const SHAPE_LINE_CHAIN& aChain, const wxString& aRef, int aWidth )
    {
        PNS::ROUTING_SETTINGS settings( nullptr, "" );
        PNS_KICAD_IFACE_BASE  iface;
        PNS::ROUTER           router;

        iface.SetBoard( m_board.get() );
        router.SetInterface( &iface );
        router.ClearWorld();
        router.SyncWorld();
        router.LoadSettings( &settings );

        PNS::ITEM* item = router.GetWorld()->FindItemByParent( padOf( aRef ) );
        BOOST_REQUIRE( item );

        PNS::LINE line;
        line.SetShape( aChain );
        line.SetNet( item->Net() );
        line.SetWidth( aWidth );
        line.SetLayer( iface.GetPNSLayerFromBoardLayer( F_Cu ) );

        return router.GetWorld()->CheckColliding( &line ).has_value();
    }
};


struct COMMITTED
{
    std::string kind;    // SEG, ARC
    VECTOR2I    a, b;
    const PCB_TRACK* item = nullptr;
};


/// The committed tracks and arcs, in path order from aStart.
std::vector<COMMITTED> pathOf( const ROUTE_RESULT& aResult, const VECTOR2I& aStart )
{
    std::vector<COMMITTED> pieces, path;

    for( const std::unique_ptr<BOARD_ITEM>& item : aResult.added )
    {
        if( item->Type() == PCB_TRACE_T || item->Type() == PCB_ARC_T )
        {
            const PCB_TRACK* t = static_cast<const PCB_TRACK*>( item.get() );
            pieces.push_back( { item->Type() == PCB_ARC_T ? "ARC" : "SEG", t->GetStart(),
                                t->GetEnd(), t } );
        }
    }

    VECTOR2I cur = aStart;

    while( !pieces.empty() )
    {
        auto it = std::find_if( pieces.begin(), pieces.end(),
                                [&]( const COMMITTED& c ) { return c.a == cur || c.b == cur; } );

        if( it == pieces.end() )
            break;

        COMMITTED c = *it;
        pieces.erase( it );

        if( c.b == cur )
            std::swap( c.a, c.b );

        path.push_back( c );
        cur = c.b;
    }

    return path;
}


std::vector<std::string> kindsOf( const std::vector<COMMITTED>& aPath )
{
    std::vector<std::string> kinds;

    for( const COMMITTED& c : aPath )
        kinds.push_back( c.kind );

    return kinds;
}


double lengthOf( const ROUTE_RESULT& aResult )
{
    double len = 0.0;

    for( const std::unique_ptr<BOARD_ITEM>& item : aResult.added )
    {
        if( item->Type() == PCB_TRACE_T || item->Type() == PCB_ARC_T )
            len += static_cast<const PCB_TRACK*>( item.get() )->GetLength();
    }

    return len;
}


std::vector<const PCB_ARC*> arcsOf( const ROUTE_RESULT& aResult )
{
    std::vector<const PCB_ARC*> arcs;

    for( const std::unique_ptr<BOARD_ITEM>& item : aResult.added )
    {
        if( item->Type() == PCB_ARC_T )
            arcs.push_back( static_cast<const PCB_ARC*>( item.get() ) );
    }

    return arcs;
}


int countOf( const ROUTE_RESULT& aResult, KICAD_T aType )
{
    return (int) std::count_if( aResult.added.begin(), aResult.added.end(),
                                [&]( const auto& i ) { return i->Type() == aType; } );
}


/// The worst distance error of 16 points sampled along aArc (as drawn) from the circle (aC, aR).
double worstOffCircle( const PCB_ARC* aArc, const VECTOR2D& aC, double aR )
{
    const SHAPE_ARC arc( aArc->GetStart(), aArc->GetMid(), aArc->GetEnd(), 0 );
    double          worst = 0.0;

    for( int k = 0; k < 16; k++ )
    {
        const EDA_ANGLE a = arc.GetStartAngle() + arc.GetCentralAngle() * ( k / 15.0 );
        const VECTOR2D  p = VECTOR2D( arc.GetCenter() )
                           + VECTOR2D( arc.GetRadius() * a.Cos(), arc.GetRadius() * a.Sin() );

        worst = std::max( worst, std::abs( ( p - aC ).EuclideanNorm() - aR ) );
    }

    return worst;
}


/// Unordered "KIND x1 y1 x2 y2" lines, end points sorted within each line.
std::vector<std::string> pieceLines( const std::vector<std::tuple<std::string, VECTOR2I, VECTOR2I>>& aPieces )
{
    std::vector<std::string> lines;

    for( auto [kind, a, b] : aPieces )
    {
        if( b.x < a.x || ( b.x == a.x && b.y < a.y ) )
            std::swap( a, b );

        std::ostringstream out;
        out << kind << " " << a.x << " " << a.y << " " << b.x << " " << b.y;
        lines.push_back( out.str() );
    }

    std::sort( lines.begin(), lines.end() );
    return lines;
}


std::vector<std::string> plannedLines( const SHAPE_LINE_CHAIN& aChain )
{
    std::vector<std::tuple<std::string, VECTOR2I, VECTOR2I>> pieces;

    for( int i = 0; i >= 0 && i < aChain.PointCount() - 1; i = aChain.NextShape( i ) )
    {
        if( aChain.IsArcSegment( i ) )
        {
            const SHAPE_ARC& arc = aChain.Arc( aChain.ArcIndex( i ) );
            pieces.emplace_back( "ARC", arc.GetP0(), arc.GetP1() );
        }
        else
        {
            pieces.emplace_back( "SEG", aChain.CPoint( i ), aChain.CPoint( i + 1 ) );
        }
    }

    return pieceLines( pieces );
}


std::vector<std::string> committedLines( const ROUTE_RESULT& aResult )
{
    std::vector<std::tuple<std::string, VECTOR2I, VECTOR2I>> pieces;

    for( const std::unique_ptr<BOARD_ITEM>& item : aResult.added )
    {
        if( item->Type() == PCB_TRACE_T || item->Type() == PCB_ARC_T )
        {
            const PCB_TRACK* t = static_cast<const PCB_TRACK*>( item.get() );
            pieces.emplace_back( item->Type() == PCB_ARC_T ? "ARC" : "SEG", t->GetStart(),
                                 t->GetEnd() );
        }
    }

    return pieceLines( pieces );
}


/// Task 6's closed form for a string round one disk (aC, aR) from aS to aT, on the near side.
double oneDiskLength( const VECTOR2D& aS, const VECTOR2D& aT, const VECTOR2D& aC, double aR,
                      double aOffsetOverHalfSpan )
{
    const double ds = ( aS - aC ).EuclideanNorm(), dt = ( aT - aC ).EuclideanNorm();

    return std::sqrt( ds * ds - aR * aR ) + std::sqrt( dt * dt - aR * aR )
           + aR * ( M_PI - 2 * std::atan( aOffsetOverHalfSpan ) - std::acos( aR / ds )
                    - std::acos( aR / dt ) );
}

} // namespace


BOOST_FIXTURE_TEST_SUITE( PnsAnyAngleRouting, AA_ROUTING_FIXTURE )


BOOST_AUTO_TEST_CASE( StraightWhenNothingInTheWay )
{
    ROUTE_RESULT r = RunRouteScript( *m_board, H, anyAngle() );

    BOOST_CHECK( r.fixed );
    BOOST_REQUIRE_EQUAL( r.added.size(), 1u );
    BOOST_REQUIRE_EQUAL( r.added[0]->Type(), PCB_TRACE_T );

    const PCB_TRACK* t = static_cast<const PCB_TRACK*>( r.added[0].get() );
    const VECTOR2I   s = posOf( wxS( "TP13" ) ), e = posOf( wxS( "TP14" ) );

    BOOST_CHECK( ( t->GetStart() == s && t->GetEnd() == e ) || ( t->GetStart() == e && t->GetEnd() == s ) );

    const double deg = std::atan2( -double( e.y - s.y ), double( e.x - s.x ) ) * 180.0 / M_PI;
    BOOST_CHECK_LE( std::abs( deg - 17.0 ), 0.01 );
}


BOOST_AUTO_TEST_CASE( HugsRoundPadWithOneArc )
{
    ROUTE_RESULT r = RunRouteScript( *m_board, A, anyAngle() );
    BOOST_REQUIRE( r.fixed );

    const std::vector<COMMITTED> path = pathOf( r, posOf( wxS( "TP1" ) ) );
    BOOST_CHECK( kindsOf( path ) == std::vector<std::string>( { "SEG", "ARC", "SEG" } ) );
    BOOST_CHECK_EQUAL( path.empty() ? VECTOR2I() : path.back().b, posOf( wxS( "TP2" ) ) );

    const std::vector<const PCB_ARC*> arcs = arcsOf( r );
    BOOST_REQUIRE_EQUAL( arcs.size(), 1u );

    const VECTOR2D c( MmPt( 105, 90.1 ) );
    BOOST_TEST_MESSAGE( "arc radius " << arcs[0]->GetRadius() << ", off circle "
                                      << worstOffCircle( arcs[0], c, 803000.0 ) );
    BOOST_CHECK_LE( worstOffCircle( arcs[0], c, 803000.0 ), 5.0 );
    BOOST_CHECK_LT( arcs[0]->GetMid().y, MmPt( 105, 90.1 ).y );

    const double expected = oneDiskLength( VECTOR2D( posOf( wxS( "TP1" ) ) ),
                                           VECTOR2D( posOf( wxS( "TP2" ) ) ), c, 803000.0, 0.1 / 5 );
    BOOST_TEST_MESSAGE( "length " << lengthOf( r ) << ", expected " << expected );
    BOOST_CHECK_LE( std::abs( lengthOf( r ) - expected ), 10.0 );
}


BOOST_AUTO_TEST_CASE( ClearanceRuleSetsHugRadius )
{
    ROUTE_RESULT r = RunRouteScript( *m_board, E, anyAngle() );
    BOOST_REQUIRE( r.fixed );

    const std::vector<const PCB_ARC*> arcs = arcsOf( r );
    BOOST_REQUIRE_EQUAL( arcs.size(), 1u );

    // 0.5 pad radius + 0.5 OBS2 rule clearance + 0.1 half width + 3 um guard
    const double R = 1103000.0;
    BOOST_TEST_MESSAGE( "arc radius " << arcs[0]->GetRadius() << ", off circle "
                                      << worstOffCircle( arcs[0], VECTOR2D( MmPt( 135, 90.1 ) ), R ) );
    BOOST_CHECK_LE( worstOffCircle( arcs[0], VECTOR2D( MmPt( 135, 90.1 ) ), R ), 5.0 );
}


BOOST_AUTO_TEST_CASE( GoesAroundOverlappingClearances )
{
    ROUTE_RESULT r = RunRouteScript( *m_board, D, anyAngle() );
    BOOST_CHECK( r.fixed );
    checkCleanAfterApply( r, "D" );
}


BOOST_AUTO_TEST_CASE( RoutesAroundArcTrackAndKeepout )
{
    ROUTE_RESULT f1 = RunRouteScript( *m_board, F1, anyAngle() );
    ROUTE_RESULT f2 = RunRouteScript( *m_board, F2, anyAngle() );

    BOOST_CHECK( f1.fixed );
    BOOST_CHECK( f2.fixed );

    checkCleanAfterApply( f1, "F1" );
    checkCleanAfterApply( f2, "F2" );
}


BOOST_AUTO_TEST_CASE( NoLongerThanWalkaround45 )
{
    for( const ROUTE_SCRIPT* s : { &B, &C } )
    {
        ROUTE_RESULT walk45 = RunRouteScript( *m_board, *s, ROUTE_OPTIONS() );
        ROUTE_RESULT aa = RunRouteScript( *m_board, *s, anyAngle() );

        BOOST_CHECK_MESSAGE( walk45.fixed && aa.fixed, s->name << ": both must finish" );
        BOOST_TEST_MESSAGE( s->name << ": 45 " << lengthOf( walk45 ) << " nm, any angle "
                                    << lengthOf( aa ) << " nm" );
        BOOST_CHECK_MESSAGE( lengthOf( aa ) <= lengthOf( walk45 ),
                             s->name << ": " << lengthOf( aa ) << " > " << lengthOf( walk45 ) );
    }
}


BOOST_AUTO_TEST_CASE( CommittedEqualsPlanned )
{
    for( const ROUTE_SCRIPT* s : { &A, &B } )
    {
        ROUTE_RESULT r = RunRouteScript( *m_board, *s, anyAngle() );

        BOOST_CHECK( r.fixed );
        BOOST_REQUIRE_EQUAL( r.planned.size(), 1u );
        const std::vector<std::string> planned = plannedLines( r.planned[0] );
        const std::vector<std::string> committed = committedLines( r );
        std::ostringstream             diff;

        for( const std::string& l : planned )
            diff << "\n  planned   " << l;

        for( const std::string& l : committed )
            diff << "\n  committed " << l;

        BOOST_CHECK_MESSAGE( planned == committed,
                             s->name << ": committed differs from planned:" << diff.str() );
    }
}


BOOST_AUTO_TEST_CASE( StopsBeforeForeignPad )
{
    const ROUTE_SCRIPT intoP1 = script( "A-P1", wxS( "TP1" ), wxS( "TP2" ),
                                        { { ROUTE_STEP::MOVE, MmPt( 105, 90.1 ) } } );

    ROUTE_RESULT r = RunRouteScript( *m_board, intoP1, anyAngle() );

    BOOST_REQUIRE_EQUAL( r.planned.size(), 1u );
    BOOST_REQUIRE_GT( r.planned[0].PointCount(), 0 );
    BOOST_CHECK_NE( r.planned[0].CLastPoint(), MmPt( 105, 90.1 ) );
    BOOST_CHECK( !collides( r.planned[0], wxS( "TP1" ), 200000 ) );
}


BOOST_AUTO_TEST_CASE( ViaHopIsClean )
{
    ROUTE_RESULT r = RunRouteScript( *m_board, G, anyAngle() );

    BOOST_CHECK( r.fixed );
    BOOST_CHECK_EQUAL( countOf( r, PCB_VIA_T ), 1 );
    checkCleanAfterApply( r, "G" );
}


BOOST_AUTO_TEST_CASE( FlipPostureTakesTheOtherSide )
{
    const ROUTE_SCRIPT flipped = script( "A-flip", wxS( "TP1" ), wxS( "TP2" ),
                                         { { ROUTE_STEP::MOVE, MmPt( 110, 90 ) },
                                           { ROUTE_STEP::FLIP },
                                           { ROUTE_STEP::FINISH } } );

    ROUTE_RESULT r = RunRouteScript( *m_board, flipped, anyAngle() );
    BOOST_REQUIRE( r.fixed );

    const std::vector<const PCB_ARC*> arcs = arcsOf( r );
    BOOST_REQUIRE_EQUAL( arcs.size(), 1u );
    BOOST_CHECK_GT( arcs[0]->GetMid().y, MmPt( 105, 90.1 ).y );
}


BOOST_AUTO_TEST_CASE( ShoveIntoAnyAngleTrackStaysClean )
{
    ROUTE_RESULT a = RunRouteScript( *m_board, A, anyAngle() );
    BOOST_REQUIRE( a.fixed );
    ApplyToBoard( *m_board, a );

    std::set<BOARD_ITEM*> itemsOfA;

    for( PCB_TRACK* t : m_board->Tracks() )
    {
        if( t->GetNetname() == wxS( "SIG" ) )
            itemsOfA.insert( t );
    }

    BOOST_REQUIRE_EQUAL( itemsOfA.size(), 3u );

    const ROUTE_SCRIPT shove = script( "S", wxS( "TP15" ), wxS( "TP16" ),
                                       { { ROUTE_STEP::MOVE, MmPt( 105, 89.2 ) },
                                         { ROUTE_STEP::MOVE, MmPt( 108, 88.3 ) },
                                         { ROUTE_STEP::FINISH } } );
    ROUTE_OPTIONS opts;
    opts.mode = PNS::RM_Shove;
    opts.corner = DIRECTION_45::CORNER_MODE::MITERED_45;

    ROUTE_RESULT s = RunRouteScript( *m_board, shove, opts );
    BOOST_TEST_MESSAGE( "shove fixed=" << s.fixed << ", " << s.added.size() << " added, "
                                       << s.removed.size() << " removed, " << s.updated.size()
                                       << " updated" );

    // the any-angle track A (its segment, arc or segment) must really have been shoved
    bool touchedA = false;

    for( BOARD_ITEM* item : s.removed )
        touchedA |= itemsOfA.count( item ) > 0;

    for( const auto& [old, replacement] : s.updated )
        touchedA |= itemsOfA.count( old ) > 0;

    for( const std::string& line : s.log )
        BOOST_TEST_MESSAGE( "  " << line );

    BOOST_CHECK( s.fixed );
    BOOST_CHECK_MESSAGE( touchedA, "the shove left A alone" );
    checkCleanAfterApply( s, "shove into A" );
    BOOST_CHECK( padsConnected( wxS( "TP1" ), wxS( "TP2" ) ) );
}


BOOST_AUTO_TEST_CASE( DragAnyAngleTrackStaysClean )
{
    struct DRAG
    {
        std::string   what;
        PNS::PNS_MODE mode;
        bool          arc;
        VECTOR2I      to;   // where the grab point goes
    };

    const DRAG drags[] = { { "segment, walk", PNS::RM_Walkaround, false, MmPt( 102.4, 89.3 ) },
                           { "segment, shove", PNS::RM_Shove, false, MmPt( 102.4, 89.3 ) },
                           { "arc, walk", PNS::RM_Walkaround, true, MmPt( 105, 89.0 ) },
                           { "arc, shove", PNS::RM_Shove, true, MmPt( 105, 89.0 ) } };

    for( const DRAG& d : drags )
    {
        BOOST_TEST_CONTEXT( d.what )
        {
            AA_ROUTING_FIXTURE fresh;
            ROUTE_RESULT       a = RunRouteScript( *fresh.m_board, A, anyAngle() );
            BOOST_REQUIRE( a.fixed );
            ApplyToBoard( *fresh.m_board, a );

            PCB_TRACK* item = d.arc ? fresh.trackOf( wxS( "SIG" ), PCB_ARC_T, std::nullopt )
                                    : fresh.trackOf( wxS( "SIG" ), PCB_TRACE_T, MmPt( 100, 90 ) );
            BOOST_REQUIRE( item );

            const VECTOR2I grab = d.arc ? static_cast<PCB_ARC*>( item )->GetMid()
                                        : ( item->GetStart() + item->GetEnd() ) / 2;
            std::vector<VECTOR2I> moves;

            for( int k = 1; k <= 5; k++ )
                moves.push_back( grab + ( d.to - grab ) * k / 5 );

            ROUTE_OPTIONS opts;
            opts.mode = d.mode;

            ROUTE_RESULT r = RunDragScript( *fresh.m_board, item, grab, moves, opts );
            BOOST_TEST_MESSAGE( d.what << ": fixed=" << r.fixed << ", " << r.added.size()
                                       << " added, " << r.removed.size() << " removed, "
                                       << r.updated.size() << " updated" );

            BOOST_CHECK( r.fixed );
            BOOST_CHECK( !r.removed.empty() || !r.updated.empty() );
            fresh.checkCleanAfterApply( r, d.what );
            BOOST_CHECK( fresh.padsConnected( wxS( "TP1" ), wxS( "TP2" ) ) );
        }
    }
}


// A point at exactly the rule clearance from P1 (0.8 mm from its centre: pad 0.5 + 0.2 + half
// width 0.1) is inside P1's hug disk (+3 um guard) but legal: the string must reach it round P1
// and leave it round P1 again.
BOOST_AUTO_TEST_CASE( EndsAtExactClearanceNextToAWrappedPad )
{
    const VECTOR2I     edge = MmPt( 105, 89.3 );
    const ROUTE_SCRIPT viaEdge = script( "A-edge", wxS( "TP1" ), wxS( "TP2" ),
                                         { { ROUTE_STEP::MOVE, edge },
                                           { ROUTE_STEP::FIX, edge },
                                           { ROUTE_STEP::MOVE, MmPt( 110, 90 ) },
                                           { ROUTE_STEP::FINISH } } );

    ROUTE_RESULT r = RunRouteScript( *m_board, viaEdge, anyAngle() );

    BOOST_CHECK( r.fixed );

    const bool reachesEdge = std::any_of( r.added.begin(), r.added.end(),
            [&]( const std::unique_ptr<BOARD_ITEM>& i )
            {
                const PCB_TRACK* t = dynamic_cast<const PCB_TRACK*>( i.get() );
                return t && ( t->GetStart() == edge || t->GetEnd() == edge );
            } );

    BOOST_CHECK_MESSAGE( reachesEdge, "no committed piece ends at (105, 89.3)" );
    checkCleanAfterApply( r, "A via the clearance edge" );
    BOOST_CHECK( padsConnected( wxS( "TP1" ), wxS( "TP2" ) ) );
}


// The router mode changes after an any-angle head was planned and the route is committed
// before any re-route: the commit must still be the planned head, every piece of it.
BOOST_AUTO_TEST_CASE( ModeChangeBeforeCommitKeepsTheTrackWhole )
{
    const ROUTE_SCRIPT bShove = script( "B-mode", wxS( "TP3" ), wxS( "TP4" ),
                                        { { ROUTE_STEP::MOVE, MmPt( 110, 98.5 ) },
                                          { ROUTE_STEP::MODE, {}, UNDEFINED_LAYER, PNS::RM_Shove },
                                          { ROUTE_STEP::FINISH } } );

    ROUTE_RESULT r = RunRouteScript( *m_board, bShove, anyAngle() );

    BOOST_CHECK( r.fixed );
    BOOST_REQUIRE_EQUAL( r.planned.size(), 1u );
    BOOST_CHECK( committedLines( r ) == plannedLines( r.planned[0] ) );
    checkCleanAfterApply( r, "B, mode changed" );
    BOOST_CHECK( padsConnected( wxS( "TP3" ), wxS( "TP4" ) ) );
}


BOOST_AUTO_TEST_CASE( UnfixResumesFromPreviousPoint )
{
    const ROUTE_SCRIPT unfix = script( "A-unfix", wxS( "TP1" ), wxS( "TP2" ),
                                       { { ROUTE_STEP::MOVE, MmPt( 103, 88 ) },
                                         { ROUTE_STEP::FIX, MmPt( 103, 88 ) },
                                         { ROUTE_STEP::UNFIX },
                                         { ROUTE_STEP::MOVE, MmPt( 110, 90 ) },
                                         { ROUTE_STEP::FINISH } } );

    ROUTE_RESULT plain = RunRouteScript( *m_board, A, anyAngle() );
    ROUTE_RESULT r = RunRouteScript( *m_board, unfix, anyAngle() );

    BOOST_CHECK( r.fixed );
    BOOST_CHECK( r.log == plain.log );
}


BOOST_AUTO_TEST_CASE( TooWideForTheGapNeverViolates )
{
    ROUTE_RESULT r = RunRouteScript( *m_board, B, anyAngle( 1000000 ) );
    BOOST_TEST_MESSAGE( "fixed=" << r.fixed << ", " << r.added.size() << " added" );
    checkCleanAfterApply( r, "B at 1 mm" );
}


BOOST_AUTO_TEST_SUITE_END()


namespace
{

/// One committed board item as kind + its defining points (end points in a fixed order).
struct ITEM_POINTS
{
    std::string           kind;
    std::vector<VECTOR2I> pts;
    std::vector<int>      sizes;   // width, or via diameter and drill

    bool operator<( const ITEM_POINTS& aOther ) const
    {
        if( kind != aOther.kind )
            return kind < aOther.kind;

        for( size_t i = 0; i < pts.size() && i < aOther.pts.size(); i++ )
        {
            // 0.01 mm buckets, so a few nm of rounding never reorders
            const long long ax = pts[i].x / 10000, bx = aOther.pts[i].x / 10000;
            const long long ay = pts[i].y / 10000, by = aOther.pts[i].y / 10000;

            if( ax != bx )
                return ax < bx;

            if( ay != by )
                return ay < by;
        }

        return false;
    }
};


std::vector<ITEM_POINTS> itemPoints( const ROUTE_RESULT& aResult )
{
    std::vector<ITEM_POINTS> items;

    for( const std::unique_ptr<BOARD_ITEM>& item : aResult.added )
    {
        ITEM_POINTS ip;

        switch( item->Type() )
        {
        case PCB_TRACE_T:
        case PCB_ARC_T:
        {
            const PCB_TRACK* t = static_cast<const PCB_TRACK*>( item.get() );
            VECTOR2I         a = t->GetStart(), b = t->GetEnd();

            if( b.x < a.x || ( b.x == a.x && b.y < a.y ) )
                std::swap( a, b );

            ip.kind = item->Type() == PCB_ARC_T ? "ARC" : "SEG";
            ip.pts = { a, b };

            if( item->Type() == PCB_ARC_T )
                ip.pts.push_back( static_cast<const PCB_ARC*>( t )->GetMid() );

            ip.sizes = { t->GetWidth() };
            break;
        }

        case PCB_VIA_T:
        {
            const PCB_VIA* v = static_cast<const PCB_VIA*>( item.get() );
            ip.kind = "VIA";
            ip.pts = { v->GetPosition() };
            ip.sizes = { v->GetWidth( F_Cu ), v->GetDrillValue() };
            break;
        }

        default:
            ip.kind = "OTHER";
            ip.pts = { item->GetPosition() };
            break;
        }

        items.push_back( ip );
    }

    std::sort( items.begin(), items.end() );
    return items;
}

} // namespace


BOOST_FIXTURE_TEST_SUITE( PnsAnyAngleFrame, AA_ROUTING_FIXTURE )


BOOST_AUTO_TEST_CASE( SameRouteInA21DegreeFrame )
{
    for( const ROUTE_SCRIPT* s : { &A, &B, &G } )
    {
        ROUTE_OPTIONS straight = anyAngle();
        ROUTE_OPTIONS turned = anyAngle();
        turned.frameDeg = 21.0;

        ROUTE_RESULT r0 = RunRouteScript( *m_board, *s, straight );
        ROUTE_RESULT r21 = RunRouteScript( *m_board, *s, turned );

        BOOST_CHECK_MESSAGE( r0.fixed && r21.fixed, s->name << ": both runs must finish" );

        const std::vector<ITEM_POINTS> i0 = itemPoints( r0 );
        const std::vector<ITEM_POINTS> i21 = itemPoints( r21 );

        BOOST_REQUIRE_MESSAGE( i0.size() == i21.size(),
                               s->name << ": " << i0.size() << " vs " << i21.size() << " items" );

        double worst = 0.0;

        for( size_t k = 0; k < i0.size(); k++ )
        {
            BOOST_CHECK_EQUAL( i0[k].kind, i21[k].kind );
            BOOST_CHECK( i0[k].sizes == i21[k].sizes );
            BOOST_REQUIRE_EQUAL( i0[k].pts.size(), i21[k].pts.size() );

            for( size_t p = 0; p < i0[k].pts.size(); p++ )
            {
                const double d = ( VECTOR2D( i0[k].pts[p] ) - VECTOR2D( i21[k].pts[p] ) ).EuclideanNorm();
                worst = std::max( worst, d );
                BOOST_CHECK_MESSAGE( d <= 5.0, s->name << " item " << k << " (" << i0[k].kind
                                                       << ") point " << p << " off by " << d
                                                       << " nm" );
            }
        }

        BOOST_TEST_MESSAGE( s->name << ": " << i0.size() << " items, worst " << worst << " nm" );

        // DRC of the turned run on a fresh copy of the board
        SETTINGS_MANAGER       settingsManager;
        std::unique_ptr<BOARD> board;
        LoadBoard( settingsManager, BOARD_NAME, board );
        BOOST_REQUIRE( board );

        ApplyToBoard( *board, r21 );

        for( const std::shared_ptr<DRC_ITEM>& v : CopperDrc( *board ) )
            BOOST_ERROR( s->name << " at 21 degrees: " << v->GetErrorMessage( false ).ToStdString() );
    }
}


BOOST_AUTO_TEST_SUITE_END()


BOOST_FIXTURE_TEST_SUITE( PnsAnyAnglePerf, AA_ROUTING_FIXTURE )


/// Script C's via field, 40 MOVEs spaced evenly along (117,89) -> (121.5,91.5) -> (126,94.5).
BOOST_AUTO_TEST_CASE( ViaFieldMoveTime )
{
    const VECTOR2D path[] = { VECTOR2D( 117, 89 ), VECTOR2D( 121.5, 91.5 ), VECTOR2D( 126, 94.5 ) };
    const double   leg0 = ( path[1] - path[0] ).EuclideanNorm();
    const double   total = leg0 + ( path[2] - path[1] ).EuclideanNorm();
    const int      moves = 40;

    std::vector<ROUTE_STEP> steps;

    for( int k = 1; k <= moves; k++ )
    {
        const double   s = total * k / moves;
        const VECTOR2D p = s <= leg0 ? path[0] + ( path[1] - path[0] ) * ( s / leg0 )
                                     : path[1] + ( path[2] - path[1] ) * ( ( s - leg0 ) / ( total - leg0 ) );
        steps.push_back( { ROUTE_STEP::MOVE, MmPt( p.x, p.y ) } );
    }

    steps.push_back( { ROUTE_STEP::FINISH } );

    ROUTE_RESULT r = RunRouteScript( *m_board, script( "C40", wxS( "TP5" ), wxS( "TP6" ), steps ),
                                     anyAngle() );

    BOOST_REQUIRE_EQUAL( r.moveMs.size(), (size_t) moves );

    std::vector<double> sorted = r.moveMs;
    std::sort( sorted.begin(), sorted.end() );

    const double maxMs = sorted.back();
    const double medianMs = ( sorted[moves / 2 - 1] + sorted[moves / 2] ) / 2.0;

    BOOST_TEST_MESSAGE( "via field, " << moves << " moves: median " << medianMs << " ms, max " << maxMs
                                      << " ms" );
    BOOST_CHECK_LT( maxMs, 150.0 );
    BOOST_CHECK_LT( medianMs, 5.0 );
}


BOOST_AUTO_TEST_SUITE_END()
