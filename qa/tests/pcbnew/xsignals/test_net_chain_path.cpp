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
 * kicad-custom xSignals: the ordered path of a chain, end A to end B (GetNetChainPath).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include "xsignals_test_board.h"

#include <footprint.h>
#include <netinfo.h>
#include <pad.h>
#include <pcb_track.h>
#include <xsignals/net_chain_path.h>
#include <xsignals/net_chain_totals.h>


namespace
{
using KIND = NET_CHAIN_SEGMENT::KIND;


void AddL2( XSIGNALS_BOARD& aBoard )
{
    aBoard.AddSeriesLine( { wxS( "L2" ), wxS( "L2_B" ), wxS( "L2_C" ) }, 0, { 10, 31 }, 62 );
}


const PAD* PadOn( XSIGNALS_BOARD& aBoard, const wxString& aRef, const wxString& aNet )
{
    for( PAD* pad : aBoard.Fp( aRef )->Pads() )
    {
        if( pad->GetNetname() == aNet )
            return pad;
    }

    BOOST_FAIL( "no pad on " << aNet << " in " << aRef );
    return nullptr;
}
} // namespace


struct XSIGNALS_PATH_BOARD : public XSIGNALS_BOARD
{
    NET_CHAIN_PATH Path( const wxString& aChain )
    {
        m_board->BuildConnectivity();
        return GetNetChainPath( *m_board, Chain( aChain ) );
    }
};


BOOST_FIXTURE_TEST_SUITE( NetChainPath, XSIGNALS_PATH_BOARD )


BOOST_AUTO_TEST_CASE( PathOfTwoPartChain )
{
    AddL2( *this );
    SetMode( XSIGNALS_MODE::AUTO );

    NET_CHAIN_PATH path = Path( wxS( "L2" ) );

    BOOST_REQUIRE( path.status == CHAIN_TOPOLOGY::STATUS::OK );

    std::vector<KIND> kinds;
    std::vector<int64_t> lengths;
    int64_t sum = 0;

    for( const NET_CHAIN_SEGMENT& segment : path.trunk )
    {
        kinds.push_back( segment.kind );
        lengths.push_back( segment.length );
        sum += segment.length;
    }

    BOOST_CHECK( kinds == std::vector<KIND>( { KIND::PAD, KIND::TRACK, KIND::BRIDGE, KIND::TRACK, KIND::BRIDGE,
                                               KIND::TRACK, KIND::PAD } ) );

    // kicad-custom: pad entries measured from the pad centre (Task 5 ruling), not 9.5 / 19.5 / 29.5.
    std::vector<int64_t> expected = { 0, XsMm( 10 ), XsMm( 1 ), XsMm( 20 ), XsMm( 1 ), XsMm( 30 ), 0 };
    BOOST_REQUIRE_EQUAL( lengths.size(), expected.size() );

    for( size_t i = 0; i < expected.size(); ++i )
        CHECK_IU( lengths[i], expected[i] );

    BOOST_CHECK( path.trunk.front().item == PadOn( *this, wxS( "U1" ), wxS( "L2" ) ) );
    BOOST_CHECK( path.trunk.back().item == PadOn( *this, wxS( "U2" ), wxS( "L2_C" ) ) );
    BOOST_REQUIRE( path.trunk[2].bridge && path.trunk[4].bridge );
    BOOST_CHECK_EQUAL( path.trunk[2].bridge->footprint->GetReference(), wxS( "R1" ) );
    BOOST_CHECK_EQUAL( path.trunk[4].bridge->footprint->GetReference(), wxS( "R2" ) );
    BOOST_CHECK( path.trunk[2].start == PadOn( *this, wxS( "R1" ), wxS( "L2" ) )->GetCenter() );
    BOOST_CHECK( path.stubs.empty() );

    CHECK_IU( sum, ComputeNetChainTotals( *m_board, Chain( wxS( "L2" ) ) ).length );
}


BOOST_AUTO_TEST_CASE( PathWithViaAndStub )
{
    AddL2( *this );

    PCB_TRACK* middle = nullptr;

    for( PCB_TRACK* track : m_board->Tracks() )
    {
        if( track->GetNetname() == wxS( "L2_B" ) )
            middle = track;
    }

    BOOST_REQUIRE( middle );
    m_board->Remove( middle );
    delete middle;

    Track( 11, 0, 15, 0, wxS( "L2_B" ) );
    Via( 15, 0, wxS( "L2_B" ) );
    Track( 15, 0, 25, 0, wxS( "L2_B" ), B_Cu );
    Via( 25, 0, wxS( "L2_B" ) );
    Track( 25, 0, 31, 0, wxS( "L2_B" ) );

    // A stub on L2_C to a shunt part (R9 to a powered rail).
    Track( 40, 0, 40, 5, wxS( "L2_C" ) );
    Part( wxS( "R9" ), { { 40, 5, wxS( "L2_C" ) }, { 41, 5, wxS( "+3V3" ) } } );
    Part( wxS( "U5" ), { { 30, 10, wxS( "+3V3" ), wxS( "power_in" ) },
                         { 31, 10, wxS( "GND" ), wxS( "power_in" ) },
                         { 32, 10, wxS( "U5_X" ) } } );
    SetMode( XSIGNALS_MODE::AUTO );

    NET_CHAIN_PATH path = Path( wxS( "L2" ) );

    BOOST_REQUIRE( path.status == CHAIN_TOPOLOGY::STATUS::OK );

    std::vector<const NET_CHAIN_SEGMENT*> vias;
    int64_t                               sum = 0;

    for( const NET_CHAIN_SEGMENT& segment : path.trunk )
    {
        sum += segment.length;

        if( segment.kind == KIND::VIA )
            vias.push_back( &segment );
    }

    BOOST_REQUIRE_EQUAL( vias.size(), 2u );
    BOOST_CHECK( vias[0]->layer == F_Cu && vias[0]->toLayer == B_Cu );
    BOOST_CHECK( vias[1]->layer == B_Cu && vias[1]->toLayer == F_Cu );
    BOOST_CHECK( vias[0]->start == VECTOR2I( (int) XsMm( 15 ), 0 ) );

    BOOST_REQUIRE_EQUAL( path.stubs.size(), 1u );
    // kicad-custom: 5.0 mm, not 4.75 (pad entries measured from the pad centre, Task 5 ruling).
    CHECK_IU( path.stubs.front().length, XsMm( 5.0 ) );

    CHECK_IU( sum, ComputeNetChainTotals( *m_board, Chain( wxS( "L2" ) ) ).length );
}


BOOST_AUTO_TEST_CASE( NoPathWithoutEnds )
{
    AddL2( *this );
    Track( 25, 0, 25, 3, wxS( "L2_B" ) );
    Part( wxS( "U3" ), { { 25, 3, wxS( "L2_B" ) }, { 26, 3, wxS( "U3_X" ) }, { 27, 3, wxS( "U3_Y" ) } } );
    SetMode( XSIGNALS_MODE::AUTO );

    NET_CHAIN_PATH path = Path( wxS( "L2" ) );

    BOOST_CHECK( path.status == CHAIN_TOPOLOGY::STATUS::NO_TERMINAL_PADS );
    BOOST_CHECK( path.trunk.empty() );
}


BOOST_AUTO_TEST_SUITE_END()
