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
 * Rotated grid: the router, given a frame turned by the grid angle, routes square to it.
 *
 * Board: qa/data/pcbnew/rotated_grid/rotated_pads.kicad_pcb, two single-pad footprints rotated
 * 21 degrees (U1 at 100,100 mm and U2 at 106,98.5 mm, net SIG); the line between them is not
 * at 21 + k*45 degrees, so the route needs a bend.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <board.h>
#include <footprint.h>
#include <pad.h>
#include <pcbnew_utils/board_test_utils.h>
#include <settings/settings_manager.h>
#include <router/pns_item.h>
#include <router/pns_kicad_iface.h>
#include <router/pns_line.h>
#include <router/pns_placement_algo.h>
#include <router/pns_router.h>
#include <router/pns_routing_settings.h>
#include <router/pns_sizes_settings.h>

#include <algorithm>
#include <cmath>
#include <memory>


namespace
{

struct ROTATED_ROUTING_FIXTURE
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


/// Screen angle (degrees, counter-clockwise) of a board-space segment.
double screenAngle( const VECTOR2I& aA, const VECTOR2I& aB )
{
    return std::atan2( -double( aB.y - aA.y ), double( aB.x - aA.x ) ) * 180.0 / M_PI;
}


/// Off by how many degrees from the nearest base + k*45 direction.
double offClean( double aAngle, double aBase )
{
    double off = std::fmod( aAngle - aBase + 3600.0, 45.0 );
    return std::min( off, 45.0 - off );
}


/**
 * Route from U1's pad towards U2's pad in a frame turned by aGridDegrees (pivot away from both
 * pads, like a real grid origin, so the pad points really go through the frame conversion), and
 * check every planned segment (in board coordinates) against aGridDegrees + k*45.
 */
void routeAndCheck( ROTATED_ROUTING_FIXTURE& aFx, double aGridDegrees )
{
    KI_TEST::LoadBoard( aFx.m_settingsManager, "rotated_grid/rotated_pads", aFx.m_board );
    BOOST_REQUIRE( aFx.m_board );

    PAD* padA = aFx.padOf( wxS( "U1" ) );
    PAD* padB = aFx.padOf( wxS( "U2" ) );
    BOOST_REQUIRE( padA && padB );

    // The interface must outlive the router: ~ROUTER tears down nodes that still use the
    // interface's rule resolver.
    PNS::ROUTING_SETTINGS settings( nullptr, "" );
    PNS_KICAD_IFACE_BASE  iface;
    PNS::ROUTER           router;

    settings.SetMode( PNS::RM_Walkaround );
    settings.SetSmartPads( true );

    const VECTOR2I pivot( pcbIUScale.mmToIU( 3.3 ), pcbIUScale.mmToIU( 7.7 ) );

    iface.SetBoard( aFx.m_board.get() );
    iface.SetRoutingFrame( EDA_ANGLE( aGridDegrees, DEGREES_T ), pivot );
    router.SetInterface( &iface );
    router.ClearWorld();
    router.SyncWorld();
    router.LoadSettings( &settings );
    router.SetMode( PNS::PNS_MODE_ROUTE_SINGLE );

    const PNS::FRAME& frame = iface.RoutingFrame();
    BOOST_CHECK_EQUAL( frame.IsIdentity(), EDA_ANGLE( aGridDegrees, DEGREES_T ).Normalized().IsZero() );

    PNS::ITEM* startItem = router.GetWorld()->FindItemByParent( padA );
    PNS::ITEM* endItem = router.GetWorld()->FindItemByParent( padB );
    BOOST_REQUIRE( startItem && endItem );

    PNS::SIZES_SETTINGS sizes( router.Sizes() );
    sizes.SetTrackWidth( pcbIUScale.mmToIU( 0.2 ) );
    router.UpdateSizes( sizes );

    const int layer = iface.GetPNSLayerFromBoardLayer( F_Cu );

    BOOST_REQUIRE_MESSAGE( router.StartRouting( frame.ToFrame( padA->GetPosition() ), startItem, layer ),
                           router.FailureReason() );
    router.Move( frame.ToFrame( padB->GetPosition() ), endItem );

    int      checked = 0;
    bool     first = true;
    VECTOR2I lastBoardPoint;

    // (keep the ITEM_SET alive: iterating a member of a temporary would dangle)
    const PNS::ITEM_SET traces = router.Placer()->Traces();

    for( const PNS::ITEM* item : traces.CItems() )
    {
        const PNS::LINE* line = dynamic_cast<const PNS::LINE*>( item );

        if( !line || line->PointCount() < 2 )
            continue;

        const SHAPE_LINE_CHAIN& chain = line->CLine();

        if( first )
        {
            // The route starts exactly on U1's pad, back in board coordinates.
            BOOST_CHECK_EQUAL( frame.ToBoard( chain.CPoint( 0 ) ), padA->GetPosition() );
            first = false;
        }

        for( int i = 0; i < chain.SegmentCount(); i++ )
        {
            const VECTOR2I a = frame.ToBoard( chain.CSegment( i ).A );
            const VECTOR2I b = frame.ToBoard( chain.CSegment( i ).B );

            if( ( b - a ).EuclideanNorm() < 10000 )  // tiny stubs carry no reliable direction
                continue;

            BOOST_CHECK_MESSAGE( offClean( screenAngle( a, b ), aGridDegrees ) < 0.05,
                                 "segment at " << screenAngle( a, b ) << " deg, grid "
                                               << aGridDegrees );
            checked++;
        }

        lastBoardPoint = frame.ToBoard( chain.CPoint( -1 ) );
    }

    BOOST_CHECK_GT( checked, 0 );

    // ... and ends exactly on U2's pad.
    BOOST_CHECK_EQUAL( lastBoardPoint, padB->GetPosition() );

    router.StopRouting();
}

} // namespace


BOOST_FIXTURE_TEST_SUITE( PnsRotatedRouting, ROTATED_ROUTING_FIXTURE )


BOOST_AUTO_TEST_CASE( RouteIsSquareToA21DegreeGrid )
{
    routeAndCheck( *this, 21.0 );
}


BOOST_AUTO_TEST_CASE( RouteIsSquareToA69DegreeGrid )
{
    routeAndCheck( *this, 69.0 );
}


BOOST_AUTO_TEST_CASE( UnrotatedGridRoutesLikeStock )
{
    routeAndCheck( *this, 0.0 );
}


BOOST_AUTO_TEST_SUITE_END()
