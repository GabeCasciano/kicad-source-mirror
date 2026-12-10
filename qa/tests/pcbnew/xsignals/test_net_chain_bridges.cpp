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
 * kicad-custom xSignals: the bridges upstream's chain code sees, and their delay.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include "xsignals_test_board.h"

#include <algorithm>

#include <footprint.h>
#include <net_chain_bridging.h>
#include <netinfo.h>
#include <pad.h>


namespace
{
const PAD* BridgePad( XSIGNALS_BOARD& aBoard, const wxString& aRef, const wxString& aNet )
{
    for( PAD* pad : aBoard.Fp( aRef )->Pads() )
    {
        if( pad->GetNetname() == aNet )
            return pad;
    }

    BOOST_FAIL( "no pad on " << aNet << " in " << aRef );
    return nullptr;
}


std::vector<wxString> Refs( const std::vector<CHAIN_BRIDGE>& aBridges )
{
    std::vector<wxString> refs;

    for( const CHAIN_BRIDGE& bridge : aBridges )
        refs.push_back( bridge.padA->GetParentFootprint()->GetReference() );

    std::sort( refs.begin(), refs.end() );
    return refs;
}


void AddL2( XSIGNALS_BOARD& aBoard )
{
    aBoard.AddSeriesLine( { wxS( "L2" ), wxS( "L2_B" ), wxS( "L2_C" ) }, 0, { 10, 31 }, 62 );
}
} // namespace


BOOST_FIXTURE_TEST_SUITE( NetChainBridges, XSIGNALS_BOARD )


BOOST_AUTO_TEST_CASE( BuilderBridgesWin )
{
    AddL2( *this );
    // Pads on two chain nets, but three netted pads: upstream would call it a bridge.
    Part( wxS( "U9" ), { { 40, 5, wxS( "L2" ) }, { 42, 5, wxS( "L2_B" ) }, { 41, 6, wxS( "U9_X" ) } } );
    SetMode( XSIGNALS_MODE::AUTO );

    BOOST_REQUIRE( m_board->GetNetChains().Find( wxS( "L2" ) ) );

    std::vector<CHAIN_BRIDGE> bridges = EnumerateChainBridges( m_board.get(), wxS( "L2" ) );

    BOOST_CHECK( Refs( bridges ) == std::vector<wxString>( { wxS( "R1" ), wxS( "R2" ) } ) );

    for( const CHAIN_BRIDGE& bridge : bridges )
        CHECK_IU( bridge.length, XsMm( 1.0 ) );

    auto [length, delay] = BoardChainBridging( m_board.get(), wxS( "L2" ) );

    CHECK_IU( length, XsMm( 2.0 ) );
    CHECK_IU( BoardChainBridgingLength( m_board.get(), wxS( "L2" ) ), XsMm( 2.0 ) );
    BOOST_CHECK_EQUAL( delay, 0.0 );
}


BOOST_AUTO_TEST_CASE( BridgeDelayFollowsLayerProfile )
{
    AddL2( *this );
    SetMode( XSIGNALS_MODE::AUTO );
    SetTimeDomainProfile( 6.0, 7.0 );

    const PAD* a = BridgePad( *this, wxS( "R1" ), wxS( "L2" ) );
    const PAD* b = BridgePad( *this, wxS( "R1" ), wxS( "L2_B" ) );

    CHECK_AS( NetChainBridgeDelay( *m_board, *a, *b ), XsPs( 6.0 ) );
    CHECK_AS( ChainBridgingDelayPerMm( m_board.get(), wxS( "L2" ) ), XsPs( 6.0 ) );

    for( const CHAIN_BRIDGE& bridge : EnumerateChainBridges( m_board.get(), wxS( "L2" ) ) )
        CHECK_AS( bridge.delay, XsPs( 6.0 ) );

    auto [length, delay] = BoardChainBridging( m_board.get(), wxS( "L2" ) );

    CHECK_IU( length, XsMm( 2.0 ) );
    CHECK_AS( delay, XsPs( 12.0 ) );

    FOOTPRINT* r1 = Fp( wxS( "R1" ) );
    r1->Flip( r1->GetPosition(), FLIP_DIRECTION::TOP_BOTTOM );

    CHECK_AS( NetChainBridgeDelay( *m_board, *a, *b ), XsPs( 7.0 ) );

    ClearTimeDomainProfile();

    BOOST_CHECK_EQUAL( NetChainBridgeDelay( *m_board, *a, *b ), 0 );
}


BOOST_AUTO_TEST_CASE( HandTaggedChainsUseUpstreamInference )
{
    AddL2( *this );
    // Mode stays Off: no builder chains, so the hand-set chain name goes the upstream way.
    for( const wxString& name : { wxS( "L2" ), wxS( "L2_B" ), wxS( "L2_C" ) } )
        Net( name )->SetNetChain( wxS( "X" ) );

    BOOST_REQUIRE( m_board->GetNetChains().Empty() );

    const double              perMm = XsPs( 5.9 );
    std::vector<CHAIN_BRIDGE> bridges = EnumerateChainBridges( m_board.get(), wxS( "X" ), perMm );

    BOOST_CHECK( Refs( bridges ) == std::vector<wxString>( { wxS( "R1" ), wxS( "R2" ) } ) );

    for( const CHAIN_BRIDGE& bridge : bridges )
        CHECK_AS( bridge.delay, perMm );

    BOOST_CHECK_EQUAL( ChainBridgingDelayPerMm( m_board.get(), wxS( "X" ), perMm ), perMm );
}


BOOST_AUTO_TEST_SUITE_END()
