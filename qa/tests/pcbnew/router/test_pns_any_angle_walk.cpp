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
 * kicad-custom feature 7: the any-angle solver (ANY_ANGLE_WALKAROUND) on the hug_obstacles
 * board, straight on a synced PNS world.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <board.h>
#include <footprint.h>
#include <pad.h>
#include <pcbnew_utils/board_test_utils.h>
#include <settings/settings_manager.h>
#include <router/pns_any_angle_walkaround.h>
#include <router/pns_kicad_iface.h>
#include <router/pns_line.h>
#include <router/pns_node.h>
#include <router/pns_router.h>
#include <router/pns_routing_settings.h>

#include <chrono>
#include <cmath>
#include <memory>

namespace
{

VECTOR2I mmPt( double aX, double aY )
{
    return VECTOR2I( pcbIUScale.mmToIU( aX ), pcbIUScale.mmToIU( aY ) );
}


struct AA_NODE_FIXTURE
{
    SETTINGS_MANAGER       m_settingsManager;
    std::unique_ptr<BOARD> m_board;

    // settings and interface outlive the router: ~ROUTER tears down nodes that use them
    PNS::ROUTING_SETTINGS m_settings{ nullptr, "" };
    PNS_KICAD_IFACE_BASE  m_iface;
    PNS::ROUTER           m_router;

    AA_NODE_FIXTURE()
    {
        KI_TEST::LoadBoard( m_settingsManager, "any_angle/hug_obstacles", m_board );
        BOOST_REQUIRE( m_board );

        m_settings.SetMode( PNS::RM_Walkaround );

        m_iface.SetBoard( m_board.get() );
        m_router.SetInterface( &m_iface );
        m_router.ClearWorld();
        m_router.SyncWorld();
        m_router.LoadSettings( &m_settings );
        m_router.SetMode( PNS::PNS_MODE_ROUTE_SINGLE );
    }

    PNS::NODE* world() { return m_router.GetWorld(); }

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

    /// A two-point line from aFromRef's pad to aTo, on the pad's net, 0.2 mm wide, on F.Cu.
    PNS::LINE makeLine( const wxString& aFromRef, const VECTOR2I& aTo )
    {
        PAD* pad = padOf( aFromRef );
        BOOST_REQUIRE( pad );

        PNS::ITEM* item = world()->FindItemByParent( pad );
        BOOST_REQUIRE( item );

        PNS::LINE line;
        line.SetShape( SHAPE_LINE_CHAIN( { pad->GetPosition(), aTo } ) );
        line.SetNet( item->Net() );
        line.SetWidth( pcbIUScale.mmToIU( 0.2 ) );
        line.SetLayer( m_iface.GetPNSLayerFromBoardLayer( F_Cu ) );
        return line;
    }
};


bool collides( PNS::NODE* aWorld, const PNS::LINE& aLine )
{
    return aWorld->CheckColliding( &aLine ).has_value();
}

} // namespace


BOOST_FIXTURE_TEST_SUITE( PnsAnyAngleWalk, AA_NODE_FIXTURE )


BOOST_AUTO_TEST_CASE( HugsRoundPadExactly )
{
    PNS::ANY_ANGLE_WALKAROUND walker( world(), &m_router );
    PNS::LINE                 line = makeLine( wxS( "TP1" ), posOf( wxS( "TP2" ) ) );

    PNS::ANY_ANGLE_WALKAROUND::RESULT res = walker.Route( line );

    BOOST_REQUIRE( res.status == PNS::ANY_ANGLE_WALKAROUND::STATUS::DONE );
    BOOST_CHECK( !collides( world(), res.line ) );
    BOOST_REQUIRE_EQUAL( res.line.CLine().ArcCount(), 1u );

    const VECTOR2D s( posOf( wxS( "TP1" ) ) ), t( posOf( wxS( "TP2" ) ) ), c( mmPt( 105, 90.1 ) );
    const double   R = 803000.0;
    const double   ds = ( s - c ).EuclideanNorm(), dt = ( t - c ).EuclideanNorm();
    const double   expected = std::sqrt( ds * ds - R * R ) + std::sqrt( dt * dt - R * R )
                            + R * ( M_PI - 2 * std::atan( 0.1 / 5 ) - std::acos( R / ds )
                                    - std::acos( R / dt ) );

    BOOST_TEST_MESSAGE( "length " << res.line.CLine().Length() << " nm, expected " << expected );
    BOOST_CHECK_LE( std::abs( double( res.line.CLine().Length() ) - expected ), 10.0 );
    BOOST_CHECK_EQUAL( res.line.CLine().CPoint( 0 ), posOf( wxS( "TP1" ) ) );
    BOOST_CHECK_EQUAL( res.line.CLine().CLastPoint(), posOf( wxS( "TP2" ) ) );
}


BOOST_AUTO_TEST_CASE( SidesDifferAndRouteTakesTheShorter )
{
    PNS::ANY_ANGLE_WALKAROUND walker( world(), &m_router );
    PNS::LINE                 line = makeLine( wxS( "TP1" ), posOf( wxS( "TP2" ) ) );

    using AAW = PNS::ANY_ANGLE_WALKAROUND;

    AAW::RESULT neg = walker.RouteSide( line, AAW::SIDE::NEG );
    AAW::RESULT pos = walker.RouteSide( line, AAW::SIDE::POS );

    BOOST_REQUIRE( neg.status == AAW::STATUS::DONE );
    BOOST_REQUIRE( pos.status == AAW::STATUS::DONE );

    const long long negLen = neg.line.CLine().Length();
    const long long posLen = pos.line.CLine().Length();

    BOOST_TEST_MESSAGE( "NEG " << negLen << " nm, POS " << posLen << " nm" );
    BOOST_CHECK_GT( std::abs( negLen - posLen ), 1000 );

    AAW::RESULT best = walker.Route( line );
    BOOST_REQUIRE( best.status == AAW::STATUS::DONE );
    BOOST_CHECK_EQUAL( (long long) best.line.CLine().Length(), std::min( negLen, posLen ) );
    BOOST_CHECK( best.side == ( negLen < posLen ? AAW::SIDE::NEG : AAW::SIDE::POS ) );
}


BOOST_AUTO_TEST_CASE( GoesAroundOverlappingClearances )
{
    PNS::ANY_ANGLE_WALKAROUND walker( world(), &m_router );
    PNS::LINE                 line = makeLine( wxS( "TP7" ), posOf( wxS( "TP8" ) ) );

    PNS::ANY_ANGLE_WALKAROUND::RESULT res = walker.Route( line );

    BOOST_REQUIRE( res.status == PNS::ANY_ANGLE_WALKAROUND::STATUS::DONE );
    BOOST_CHECK( !collides( world(), res.line ) );
    BOOST_CHECK( !res.line.CLine().Collide( SEG( posOf( wxS( "P2" ) ), posOf( wxS( "P3" ) ) ), 0 ) );
    BOOST_CHECK_EQUAL( res.line.CLine().CLastPoint(), posOf( wxS( "TP8" ) ) );
}


BOOST_AUTO_TEST_CASE( EndInsideForeignClearanceIsStuck )
{
    PNS::ANY_ANGLE_WALKAROUND walker( world(), &m_router );
    const VECTOR2I            target = posOf( wxS( "P1" ) );
    PNS::LINE                 line = makeLine( wxS( "TP1" ), target );

    PNS::ANY_ANGLE_WALKAROUND::RESULT res = walker.Route( line );

    BOOST_CHECK( res.status == PNS::ANY_ANGLE_WALKAROUND::STATUS::STUCK );
    BOOST_CHECK( !collides( world(), res.line ) );
    BOOST_REQUIRE_GT( res.line.PointCount(), 0 );
    BOOST_CHECK_EQUAL( res.line.CLine().CPoint( 0 ), posOf( wxS( "TP1" ) ) );
    BOOST_CHECK_NE( res.line.CLine().CLastPoint(), target );
}


BOOST_AUTO_TEST_CASE( TimeLimitGivesValidPrefix )
{
    PNS::ANY_ANGLE_WALKAROUND walker( world(), &m_router );
    PNS::LINE                 line = makeLine( wxS( "TP5" ), posOf( wxS( "TP6" ) ) );

    walker.SetTimeLimit( 0 );
    PNS::ANY_ANGLE_WALKAROUND::RESULT res = walker.Route( line );

    BOOST_CHECK( res.status == PNS::ANY_ANGLE_WALKAROUND::STATUS::STUCK );
    BOOST_REQUIRE_GT( res.line.PointCount(), 0 );
    BOOST_CHECK_EQUAL( res.line.CLine().CPoint( 0 ), posOf( wxS( "TP5" ) ) );
    BOOST_CHECK( !collides( world(), res.line ) );
}


BOOST_AUTO_TEST_CASE( IterationLimitRespected )
{
    PNS::ANY_ANGLE_WALKAROUND walker( world(), &m_router );
    PNS::LINE                 line = makeLine( wxS( "TP5" ), posOf( wxS( "TP6" ) ) );

    walker.SetIterationLimit( 1 );
    PNS::ANY_ANGLE_WALKAROUND::RESULT res = walker.Route( line );

    BOOST_CHECK( res.status == PNS::ANY_ANGLE_WALKAROUND::STATUS::STUCK );
    BOOST_CHECK( !collides( world(), res.line ) );

    // and without the limit the via field is crossed
    PNS::ANY_ANGLE_WALKAROUND free( world(), &m_router );

    const auto                        t0 = std::chrono::steady_clock::now();
    PNS::ANY_ANGLE_WALKAROUND::RESULT done = free.Route( line );
    const auto                        t1 = std::chrono::steady_clock::now();

    const double ms = std::chrono::duration<double, std::milli>( t1 - t0 ).count();

    BOOST_TEST_MESSAGE( "via field: " << ms << " ms, " << done.line.CLine().Length() << " nm, "
                                      << done.line.CLine().ArcCount() << " arcs" );

    BOOST_CHECK( done.status == PNS::ANY_ANGLE_WALKAROUND::STATUS::DONE );
    BOOST_CHECK( !collides( world(), done.line ) );
}


BOOST_AUTO_TEST_CASE( RoutesThroughRoundRectPadRow )
{
    // area B: roundrect pads are SHAPE_SIMPLE polygons in the router
    PNS::ANY_ANGLE_WALKAROUND walker( world(), &m_router );
    PNS::LINE                 line = makeLine( wxS( "TP3" ), posOf( wxS( "TP4" ) ) );

    PNS::ANY_ANGLE_WALKAROUND::RESULT res = walker.Route( line );

    BOOST_TEST_MESSAGE( "B: " << res.line.PointCount() << " points, "
                              << res.line.CLine().Length() << " nm" );
    BOOST_CHECK( res.status == PNS::ANY_ANGLE_WALKAROUND::STATUS::DONE );
    BOOST_CHECK( !collides( world(), res.line ) );
    BOOST_CHECK_EQUAL( res.line.CLine().CLastPoint(), posOf( wxS( "TP4" ) ) );
}


BOOST_AUTO_TEST_SUITE_END()
