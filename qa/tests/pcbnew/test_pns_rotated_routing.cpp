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
 *
 * Also: dragging an existing track in a rotated frame (rotated_track.kicad_pcb: the same pads,
 * joined by a three-segment track drawn square to a 21 degree grid), and routing a differential
 * pair between two rotated 2-pad footprints (rotated_diff_pair.kicad_pcb: J1 and J2 as U1 and U2,
 * pads DP_P above DP_N at 1 mm pitch, rotated 21 degrees).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <board.h>
#include <footprint.h>
#include <pad.h>
#include <pcb_track.h>
#include <pcbnew_utils/board_test_utils.h>
#include <settings/settings_manager.h>
#include <router/pns_drag_algo.h>
#include <router/pns_item.h>
#include <router/pns_kicad_iface.h>
#include <router/pns_line.h>
#include <router/pns_placement_algo.h>
#include <router/pns_router.h>
#include <router/pns_routing_settings.h>
#include <router/pns_segment.h>
#include <router/pns_sizes_settings.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <vector>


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

    PAD* padOf( const wxString& aRef, const wxString& aNumber ) const
    {
        for( FOOTPRINT* fp : m_board->Footprints() )
        {
            if( fp->GetReference() == aRef )
                return fp->FindPadByNumber( aNumber );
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

/**
 * Check every segment of a router line (frame coordinates) that is long enough to have a reliable
 * direction: back in board coordinates it must run at aGridDegrees + k*45.  Returns the number of
 * segments checked.
 */
int checkSquareToGrid( const PNS::FRAME& aFrame, const SHAPE_LINE_CHAIN& aChain, double aGridDegrees )
{
    int checked = 0;

    for( int i = 0; i < aChain.SegmentCount(); i++ )
    {
        const VECTOR2I a = aFrame.ToBoard( aChain.CSegment( i ).A );
        const VECTOR2I b = aFrame.ToBoard( aChain.CSegment( i ).B );

        if( ( b - a ).EuclideanNorm() < 10000 )  // tiny stubs carry no reliable direction
            continue;

        BOOST_CHECK_MESSAGE( offClean( screenAngle( a, b ), aGridDegrees ) < 0.05,
                             "segment " << i << " at " << screenAngle( a, b ) << " deg, grid "
                                        << aGridDegrees );
        checked++;
    }

    return checked;
}


/// Shortest distance from a point to a line chain.
int distanceToChain( const SHAPE_LINE_CHAIN& aChain, const VECTOR2I& aP )
{
    int best = std::numeric_limits<int>::max();

    for( int i = 0; i < aChain.SegmentCount(); i++ )
        best = std::min( best, aChain.CSegment( i ).Distance( aP ) );

    return best;
}


/**
 * Drag the middle (diagonal) segment of the existing U1-U2 track sideways in a 21 degree frame,
 * in router mode aMode, and check the dragged line: all of it still square to the grid (board
 * coordinates), still running exactly from pad to pad, and really moved to the cursor.
 */
void dragAndCheck( ROTATED_ROUTING_FIXTURE& aFx, PNS::PNS_MODE aMode )
{
    const double gridDegrees = 21.0;

    KI_TEST::LoadBoard( aFx.m_settingsManager, "rotated_grid/rotated_track", aFx.m_board );
    BOOST_REQUIRE( aFx.m_board );

    PAD* padA = aFx.padOf( wxS( "U1" ) );
    PAD* padB = aFx.padOf( wxS( "U2" ) );
    BOOST_REQUIRE( padA && padB );

    PCB_TRACK& middle = static_cast<PCB_TRACK&>( KI_TEST::RequireBoardItemWithTypeAndId(
            *aFx.m_board, PCB_TRACE_T, KIID( "3b7c2f0e-5a41-4c8e-9a51-6f0d2b1e7a02" ) ) );

    // The interface must outlive the router (see routeAndCheck)
    PNS::ROUTING_SETTINGS settings( nullptr, "" );
    PNS_KICAD_IFACE_BASE  iface;
    PNS::ROUTER           router;

    settings.SetMode( aMode );
    settings.SetSmartPads( true );

    const VECTOR2I pivot( pcbIUScale.mmToIU( 3.3 ), pcbIUScale.mmToIU( 7.7 ) );

    iface.SetBoard( aFx.m_board.get() );
    iface.SetRoutingFrame( EDA_ANGLE( gridDegrees, DEGREES_T ), pivot );
    router.SetInterface( &iface );
    router.ClearWorld();
    router.SyncWorld();
    router.LoadSettings( &settings );
    router.SetMode( PNS::PNS_MODE_ROUTE_SINGLE );

    const PNS::FRAME& frame = iface.RoutingFrame();

    PNS::ITEM* item = router.GetWorld()->FindItemByParent( &middle );
    BOOST_REQUIRE( item && item->Kind() == PNS::ITEM::SEGMENT_T );

    // Grab the segment in the middle and pull it 0.4 mm sideways (square to it, in the frame)
    const SEG      seg = static_cast<PNS::SEGMENT*>( item )->Seg();
    const VECTOR2I grab = seg.Center();
    const VECTOR2I target = grab + ( seg.B - seg.A ).Perpendicular().Resize( pcbIUScale.mmToIU( 0.4 ) );

    BOOST_REQUIRE_MESSAGE( router.StartDragging( grab, item, PNS::DM_ANY ), router.FailureReason() );
    BOOST_CHECK_MESSAGE( router.Move( target, item ), router.FailureReason() );

    int lines = 0;
    int checked = 0;

    // (keep the ITEM_SET alive: iterating a member of a temporary would dangle)
    const PNS::ITEM_SET dragged = router.GetDragger()->Traces();

    for( const PNS::ITEM* draggedItem : dragged.CItems() )
    {
        const PNS::LINE* line = dynamic_cast<const PNS::LINE*>( draggedItem );

        if( !line || line->PointCount() < 2 )
            continue;

        lines++;

        const SHAPE_LINE_CHAIN& chain = line->CLine();
        const VECTOR2I          first = frame.ToBoard( chain.CPoint( 0 ) );
        const VECTOR2I          last = frame.ToBoard( chain.CPoint( -1 ) );

        // still attached to both pads, exactly at their centres where the track started and ended
        BOOST_CHECK_MESSAGE( ( first == padA->GetPosition() && last == padB->GetPosition() )
                                     || ( first == padB->GetPosition() && last == padA->GetPosition() ),
                             "dragged line runs " << first << " -> " << last << ", pads at "
                                                  << padA->GetPosition() << " and "
                                                  << padB->GetPosition() );

        checked += checkSquareToGrid( frame, chain, gridDegrees );

        // the dragged segment went where it was pulled
        BOOST_CHECK_LE( distanceToChain( chain, target ), 1000 );
    }

    BOOST_CHECK_EQUAL( lines, 1 );
    BOOST_CHECK_GE( checked, 3 );

    router.StopRouting();
}


/**
 * Route the DP_P/DP_N pair from J1 to J2 in a 21 degree frame, in router mode aMode, and check
 * both lines: every segment square to the grid (board coordinates), each line from its own pad
 * on J1 to its own pad on J2, and wherever the two run side by side, exactly the pair's gap
 * apart (centre-to-centre gap + width, measured in board coordinates).
 */
void routeDiffPairAndCheck( ROTATED_ROUTING_FIXTURE& aFx, PNS::PNS_MODE aMode )
{
    const double gridDegrees = 21.0;
    const int    width = pcbIUScale.mmToIU( 0.2 );
    const int    gap = pcbIUScale.mmToIU( 0.25 );

    KI_TEST::LoadBoard( aFx.m_settingsManager, "rotated_grid/rotated_diff_pair", aFx.m_board );
    BOOST_REQUIRE( aFx.m_board );

    PAD* startP = aFx.padOf( wxS( "J1" ), wxS( "1" ) );
    PAD* startN = aFx.padOf( wxS( "J1" ), wxS( "2" ) );
    PAD* endP = aFx.padOf( wxS( "J2" ), wxS( "1" ) );
    PAD* endN = aFx.padOf( wxS( "J2" ), wxS( "2" ) );
    BOOST_REQUIRE( startP && startN && endP && endN );

    PNS::ROUTING_SETTINGS settings( nullptr, "" );
    PNS_KICAD_IFACE_BASE  iface;
    PNS::ROUTER           router;

    settings.SetMode( aMode );
    settings.SetSmartPads( true );

    const VECTOR2I pivot( pcbIUScale.mmToIU( 3.3 ), pcbIUScale.mmToIU( 7.7 ) );

    iface.SetBoard( aFx.m_board.get() );
    iface.SetRoutingFrame( EDA_ANGLE( gridDegrees, DEGREES_T ), pivot );
    router.SetInterface( &iface );
    router.ClearWorld();
    router.SyncWorld();
    router.LoadSettings( &settings );
    router.SetMode( PNS::PNS_MODE_ROUTE_DIFF_PAIR );

    const PNS::FRAME& frame = iface.RoutingFrame();

    PNS::ITEM* startItem = router.GetWorld()->FindItemByParent( startP );
    PNS::ITEM* endItem = router.GetWorld()->FindItemByParent( endP );
    BOOST_REQUIRE( startItem && endItem );

    PNS::SIZES_SETTINGS sizes( router.Sizes() );
    sizes.SetTrackWidth( width );
    sizes.SetDiffPairWidth( width );
    sizes.SetDiffPairGap( gap );
    router.UpdateSizes( sizes );

    const int layer = iface.GetPNSLayerFromBoardLayer( F_Cu );

    BOOST_REQUIRE_MESSAGE( router.StartRouting( frame.ToFrame( startP->GetPosition() ), startItem, layer ),
                           router.FailureReason() );
    router.Move( frame.ToFrame( endP->GetPosition() ), endItem );

    // Both lines, in board coordinates
    std::vector<VECTOR2I> pLine, nLine;
    int                   checked = 0;

    const PNS::ITEM_SET traces = router.Placer()->Traces();

    for( const PNS::ITEM* item : traces.CItems() )
    {
        const PNS::LINE* line = dynamic_cast<const PNS::LINE*>( item );

        if( !line || line->PointCount() < 2 )
            continue;

        const bool isP = line->Net() == startP->GetNet();
        BOOST_TEST_CONTEXT( ( isP ? "DP_P" : "DP_N" ) << " line" )
        {
            checked += checkSquareToGrid( frame, line->CLine(), gridDegrees );

            std::vector<VECTOR2I>& pts = isP ? pLine : nLine;

            for( int i = 0; i < line->PointCount(); i++ )
                pts.push_back( frame.ToBoard( line->CLine().CPoint( i ) ) );

            // from its own pad on J1 to its own pad on J2
            PAD* from = isP ? startP : startN;
            PAD* to = isP ? endP : endN;

            BOOST_CHECK_MESSAGE( from->HitTest( pts.front() ),
                                 "starts at " << pts.front() << ", pad at " << from->GetPosition() );
            BOOST_CHECK_MESSAGE( to->HitTest( pts.back() ),
                                 "ends at " << pts.back() << ", pad at " << to->GetPosition() );
        }
    }

    BOOST_REQUIRE( pLine.size() >= 2 && nLine.size() >= 2 );
    BOOST_CHECK_GE( checked, 4 );

    // Coupled stretches: P and N segments that are parallel, overlap along their length and lie
    // near the pair's pitch (not, say, the 1 mm apart pad exits).  Each must be at the pitch.
    const double pitch = gap + width;
    double       coupledLength = 0.0;
    double       worst = 0.0;

    for( size_t i = 0; i + 1 < pLine.size(); i++ )
    {
        const VECTOR2D pa( pLine[i] ), pb( pLine[i + 1] );
        const VECTOR2D dir = pb - pa;
        const double   len = dir.EuclideanNorm();

        if( len < 10000 )
            continue;

        const VECTOR2D u = dir / len;

        for( size_t j = 0; j + 1 < nLine.size(); j++ )
        {
            const VECTOR2D na( nLine[j] ), nb( nLine[j + 1] );
            const VECTOR2D ndir = nb - na;

            if( ndir.EuclideanNorm() < 10000 )
                continue;

            const double sinAngle = std::abs( u.Cross( ndir / ndir.EuclideanNorm() ) );

            if( sinAngle > std::sin( 0.05 * M_PI / 180.0 ) )
                continue;  // not parallel

            const double t0 = std::max( 0.0, std::min( ( na - pa ).Dot( u ), ( nb - pa ).Dot( u ) ) );
            const double t1 = std::min( len, std::max( ( na - pa ).Dot( u ), ( nb - pa ).Dot( u ) ) );

            if( t1 - t0 < 50000 )
                continue;  // no common stretch

            const double distance = std::abs( u.Cross( na - pa ) );

            if( distance < 0.5 * pitch || distance > 1.5 * pitch )
                continue;  // parallel, but not running as a pair

            coupledLength += t1 - t0;
            worst = std::max( worst, std::abs( distance - pitch ) );

            BOOST_CHECK_MESSAGE( std::abs( distance - pitch ) <= 10.0,
                                 "P segment " << i << " and N segment " << j << " are " << distance
                                              << " nm apart, pitch " << pitch );
        }
    }

    BOOST_TEST_MESSAGE( "coupled length " << coupledLength / 1e6 << " mm, worst pitch error "
                                          << worst << " nm" );
    BOOST_CHECK_GT( coupledLength, pcbIUScale.mmToIU( 2.0 ) );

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


BOOST_AUTO_TEST_CASE( DragKeepsTrackSquareToA21DegreeGridWalkaround )
{
    dragAndCheck( *this, PNS::RM_Walkaround );
}


BOOST_AUTO_TEST_CASE( DragKeepsTrackSquareToA21DegreeGridShove )
{
    dragAndCheck( *this, PNS::RM_Shove );
}


BOOST_AUTO_TEST_CASE( DiffPairIsSquareToA21DegreeGridWalkaround )
{
    routeDiffPairAndCheck( *this, PNS::RM_Walkaround );
}


BOOST_AUTO_TEST_CASE( DiffPairIsSquareToA21DegreeGridShove )
{
    routeDiffPairAndCheck( *this, PNS::RM_Shove );
}


BOOST_AUTO_TEST_SUITE_END()
