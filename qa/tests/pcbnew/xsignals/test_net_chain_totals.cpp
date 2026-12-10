/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/**
 * kicad-custom xSignals: one length and one delay per chain (ComputeNetChainTotals).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include "xsignals_test_board.h"

#include <pcbnew_utils/board_test_utils.h>
#include <settings/settings_manager.h>

#include <footprint.h>
#include <netinfo.h>
#include <pad.h>
#include <pcb_track.h>
#include <xsignals/net_chain_totals.h>


namespace
{
void AddL2( XSIGNALS_BOARD& aBoard, double aY = 0 )
{
    aBoard.AddSeriesLine( { wxS( "L2" ), wxS( "L2_B" ), wxS( "L2_C" ) }, aY, { 10, 31 }, 62 );
}


PCB_TRACK* TrackOf( XSIGNALS_BOARD& aBoard, const wxString& aNet )
{
    for( PCB_TRACK* track : aBoard.m_board->Tracks() )
    {
        if( track->Type() == PCB_TRACE_T && track->GetNetname() == aNet )
            return track;
    }

    BOOST_FAIL( "no track on " << aNet );
    return nullptr;
}


PAD* PadOn( XSIGNALS_BOARD& aBoard, const wxString& aRef, const wxString& aNet )
{
    for( PAD* pad : aBoard.Fp( aRef )->Pads() )
    {
        if( pad->GetNetname() == aNet )
            return pad;
    }

    BOOST_FAIL( "no pad on " << aNet << " in " << aRef );
    return nullptr;
}


int64_t SumOfMembers( XSIGNALS_BOARD& aBoard, const wxString& aChain )
{
    int64_t sum = 0;

    for( NETINFO_ITEM* net : aBoard.Chain( aChain ).members )
        sum += NetRoutedLength( *aBoard.m_board, net->GetNetCode() );

    return sum;
}
} // namespace


struct XSIGNALS_TOTALS_BOARD : public XSIGNALS_BOARD
{
    NET_CHAIN_TOTALS Totals( const wxString& aChain )
    {
        m_board->BuildConnectivity();
        return ComputeNetChainTotals( *m_board, Chain( aChain ) );
    }

    int64_t Routed( const wxString& aNet, int64_t* aDelay = nullptr )
    {
        m_board->BuildConnectivity();
        return NetRoutedLength( *m_board, Net( aNet )->GetNetCode(), aDelay );
    }
};


BOOST_FIXTURE_TEST_SUITE( NetChainTotals, XSIGNALS_TOTALS_BOARD )


BOOST_AUTO_TEST_CASE( ZeroOneTwoSeriesParts )
{
    AddSeriesLine( { wxS( "L0" ) }, 0, {}, 62 );
    AddSeriesLine( { wxS( "L1" ), wxS( "L1_B" ) }, 4, { 10 }, 62 );
    AddL2( *this, 8 );
    SetMode( XSIGNALS_MODE::AUTO );

    // kicad-custom: 10.0.8 measures a straight pad entry from the pad centre (OptimiseTraceInPad
    // only straightens in-pad copper), so the plan's 61.5 / 61.0 / 60.5 mm are 62.0 each (Task 5 ruling).
    CHECK_IU( Routed( wxS( "L0" ) ), XsMm( 62.0 ) );

    NET_CHAIN_TOTALS l1 = Totals( wxS( "L1" ) );
    CHECK_IU( l1.length, XsMm( 62.0 ) );
    BOOST_CHECK( l1.fromTrunk );

    NET_CHAIN_TOTALS l2 = Totals( wxS( "L2" ) );
    CHECK_IU( l2.length, XsMm( 62.0 ) );
    CHECK_IU( l2.bridgeLength, XsMm( 2.0 ) );
    BOOST_CHECK( l2.fromTrunk );
    BOOST_CHECK( l2.status == CHAIN_TOPOLOGY::STATUS::OK );
}


BOOST_AUTO_TEST_CASE( ZeroOneTwoSeriesPartsDelay )
{
    AddSeriesLine( { wxS( "L0" ) }, 0, {}, 62 );
    AddSeriesLine( { wxS( "L1" ), wxS( "L1_B" ) }, 4, { 10 }, 62 );
    AddL2( *this, 8 );
    SetMode( XSIGNALS_MODE::AUTO );
    SetTimeDomainProfile( 6.0, 7.0 );

    int64_t l0Delay = 0;
    Routed( wxS( "L0" ), &l0Delay );
    CHECK_AS( l0Delay, XsPs( 372.0 ) );

    CHECK_AS( Totals( wxS( "L1" ) ).delay, XsPs( 372.0 ) );

    NET_CHAIN_TOTALS l2 = Totals( wxS( "L2" ) );
    CHECK_AS( l2.delay, XsPs( 372.0 ) );
    CHECK_AS( l2.bridgeDelay, XsPs( 12.0 ) );
}


BOOST_AUTO_TEST_CASE( TrunkEqualsSumOnUnbranchedChain )
{
    AddL2( *this );

    // Middle net: F.Cu → via (15, 0) → B.Cu → via (25, 0) → F.Cu.
    PCB_TRACK* middle = TrackOf( *this, wxS( "L2_B" ) );
    m_board->Remove( middle );
    delete middle;

    Track( 11, 0, 15, 0, wxS( "L2_B" ) );
    Via( 15, 0, wxS( "L2_B" ) );
    Track( 15, 0, 25, 0, wxS( "L2_B" ), B_Cu );
    Via( 25, 0, wxS( "L2_B" ) );
    Track( 25, 0, 31, 0, wxS( "L2_B" ) );

    // Last net ends 0.15 mm short of U2's pad centre, still inside the pad.
    TrackOf( *this, wxS( "L2_C" ) )->SetEnd( VECTOR2I( (int) XsMm( 61.85 ), 0 ) );

    // Pad-to-die on an end pad and on a bridge pad.
    PadOn( *this, wxS( "U1" ), wxS( "L2" ) )->SetPadToDieLength( (int) XsMm( 1.5 ) );
    PadOn( *this, wxS( "R2" ), wxS( "L2_B" ) )->SetPadToDieLength( (int) XsMm( 0.5 ) );

    SetMode( XSIGNALS_MODE::AUTO );

    NET_CHAIN_TOTALS totals = Totals( wxS( "L2" ) );

    BOOST_CHECK( totals.fromTrunk );
    CHECK_IU( totals.length, SumOfMembers( *this, wxS( "L2" ) ) + totals.bridgeLength );
    CHECK_IU( Routed( wxS( "L2" ) ), XsMm( 11.5 ) );
    CHECK_IU( Routed( wxS( "L2_C" ) ), XsMm( 29.85 ) );
}


BOOST_AUTO_TEST_CASE( StubNotInTotal )
{
    AddL2( *this );
    Track( 20, 0, 20, 5, wxS( "L2_B" ) );
    Part( wxS( "R9" ), { { 20, 5, wxS( "L2_B" ) }, { 21, 5, wxS( "+3V3" ) } } );
    Part( wxS( "U5" ), { { 30, 10, wxS( "+3V3" ), wxS( "power_in" ) },
                         { 31, 10, wxS( "GND" ), wxS( "power_in" ) },
                         { 32, 10, wxS( "U5_X" ) } } );
    SetMode( XSIGNALS_MODE::AUTO );

    NET_CHAIN_TOTALS totals = Totals( wxS( "L2" ) );

    BOOST_CHECK( totals.fromTrunk );
    CHECK_IU( totals.length, XsMm( 62.0 ) );
    CHECK_IU( SumOfMembers( *this, wxS( "L2" ) ), XsMm( 65.0 ) );
}


BOOST_AUTO_TEST_CASE( NoEndsFallsBackToSum )
{
    AddL2( *this );
    Track( 25, 0, 25, 3, wxS( "L2_B" ) );
    Part( wxS( "U3" ), { { 25, 3, wxS( "L2_B" ) }, { 26, 3, wxS( "U3_X" ) }, { 27, 3, wxS( "U3_Y" ) } } );
    SetMode( XSIGNALS_MODE::AUTO );

    NET_CHAIN_TOTALS totals = Totals( wxS( "L2" ) );

    BOOST_CHECK( !totals.fromTrunk );
    BOOST_CHECK( totals.status == CHAIN_TOPOLOGY::STATUS::NO_TERMINAL_PADS );
    CHECK_IU( totals.length, XsMm( 65.0 ) );
    CHECK_IU( totals.bridgeLength, XsMm( 2.0 ) );
}


// The net inspector and the tuning HUD ask for totals on every update and redraw, so a chain is
// measured once per board state: per chain generation, board time stamp (commits, undo, DRC)
// and item change notification.  An edited track's new length shows once the edit is announced.
BOOST_AUTO_TEST_CASE( TotalsCachedUntilTheBoardChanges )
{
    AddSeriesLine( { wxS( "L1" ), wxS( "L1_B" ) }, 0, { 10 }, 62 );

    // L1_B in two segments joined at x = 36, so the joint can be dragged.
    PCB_TRACK* first = TrackOf( *this, wxS( "L1_B" ) );
    first->SetEnd( VECTOR2I( (int) XsMm( 36 ), 0 ) );
    PCB_TRACK* second = Track( 36, 0, 62, 0, wxS( "L1_B" ) );

    SetMode( XSIGNALS_MODE::AUTO );
    CHECK_IU( Totals( wxS( "L1" ) ).length, XsMm( 62.0 ) );

    // An interactive edit changes the items in place, then its commit announces them.
    auto moveJoint = [&]( double aY )
    {
        VECTOR2I joint( (int) XsMm( 36 ), (int) XsMm( aY ) );
        first->SetEnd( joint );
        second->SetStart( joint );
    };

    const double detour = std::hypot( 25.0, 5.0 ) + std::hypot( 26.0, 5.0 ) - 51.0;

    moveJoint( 5 );

    // Not announced yet: nothing is measured again between board changes.
    CHECK_IU( Totals( wxS( "L1" ) ).length, XsMm( 62.0 ) );

    // BOARD_COMMIT::Push announces the change before the frame bumps the time stamp.
    std::vector<BOARD_ITEM*> added, removed, changed = { first, second };
    m_board->OnItemsCompositeUpdate( added, removed, changed );

    CHECK_IU( Totals( wxS( "L1" ) ).length, XsMm( 62.0 + detour ) );
    CHECK_IU( ComputeAllNetChainTotals( *m_board )[wxS( "L1" )].length, XsMm( 62.0 + detour ) );

    // Undo, DRC and the frame's OnModify() bump the board's time stamp.
    moveJoint( 0 );
    m_board->IncrementTimeStamp();
    CHECK_IU( Totals( wxS( "L1" ) ).length, XsMm( 62.0 ) );

    // One changed item.
    moveJoint( 5 );
    m_board->OnItemChanged( first );
    CHECK_IU( Totals( wxS( "L1" ) ).length, XsMm( 62.0 + detour ) );
}


// The net inspector's chain columns come from one ComputeAllNetChainTotals() per rebuild: the
// saved byte lane (project mode auto) gives its nine chains.  kicad-custom: centre-measured
// (Task 5 ruling), DQ5 39.2 mm and the others 40.0 mm (the plan's 38.2 / 39.0).
BOOST_AUTO_TEST_CASE( AllTotalsForInspector )
{
    SETTINGS_MANAGER       settings;
    std::unique_ptr<BOARD> board;

    KI_TEST::LoadBoard( settings, wxS( "xsignals/byte_lane" ), board );

    std::map<wxString, NET_CHAIN_TOTALS> totals = ComputeAllNetChainTotals( *board );

    BOOST_CHECK_EQUAL( totals.size(), 9u );

    for( const wxString& name : { wxS( "DQ0" ), wxS( "DQ1" ), wxS( "DQ2" ), wxS( "DQ3" ), wxS( "DQ4" ),
                                  wxS( "DQ6" ), wxS( "DQ7" ), wxS( "DM0" ) } )
    {
        BOOST_REQUIRE_MESSAGE( totals.count( name ), name );
        CHECK_IU( totals[name].length, XsMm( 40.0 ) );
    }

    BOOST_REQUIRE( totals.count( wxS( "DQ5" ) ) );
    CHECK_IU( totals[wxS( "DQ5" )].length, XsMm( 39.2 ) );

    board->SetProject( nullptr );
}


BOOST_AUTO_TEST_SUITE_END()

