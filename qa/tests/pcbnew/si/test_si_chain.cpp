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
 * kicad-custom SI reflection analysis: simulating through feature 4's chains (series parts).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <pcbnew_utils/board_test_utils.h>

#include <functional>

#include <board.h>
#include <footprint.h>
#include <netinfo.h>
#include <settings/settings_manager.h>

#include <si/si_chain.h>
#include <si/si_circuit_builder.h>
#include <si/si_line_params.h>
#include <si/si_setup.h>
#include <si/si_topology.h>


namespace
{

const int UM = 1000;

struct SI_CHAIN_FIXTURE
{
    SI_CHAIN_FIXTURE()
    {
        KI_TEST::LoadBoard( m_settingsManager, wxS( "si/si_chain" ), m_board );

        m_params.Set( F_Cu, 200 * UM, { 50.0, 6.0e-9, 0.0 } );
        m_params.SetPair( F_Cu, 200 * UM, 150 * UM, { { 60.0, 6.0e-9, 0.0 }, { 45.0, 5.6e-9, 0.0 } } );
    }

    int NetCode( const wxString& aNet )
    {
        NETINFO_ITEM* net = m_board->FindNet( aNet );
        BOOST_REQUIRE_MESSAGE( net, "no net " << aNet );
        return net->GetNetCode();
    }

    SI_BUILD_RESULT Build( const wxString& aNet, const std::function<void( SI_SETUP& )>& aEdit = {},
                           bool aPair = false )
    {
        m_chain = aPair ? SiChainForPair( *m_board, NetCode( aNet ), NetCode( wxS( "DP_N" ) ) )
                        : SiChainForNet( *m_board, NetCode( aNet ) );
        m_topology = SiBuildTopology( *m_board, m_chain.netCodes, aPair );
        m_setup = SiDefaultSetup( *m_board, m_topology, m_chain, aNet, aPair );

        if( aEdit )
            aEdit( m_setup );

        return SiBuildCircuit( *m_board, m_topology, m_chain, m_setup, m_params );
    }

    SETTINGS_MANAGER       m_settingsManager;
    std::unique_ptr<BOARD> m_board;
    SI_FIXED_LINE_PARAMS   m_params;
    SI_CHAIN               m_chain;
    SI_TOPOLOGY            m_topology;
    SI_SETUP               m_setup;
};


std::vector<const SI_LUMPED*> lumped( const SI_CIRCUIT& aCircuit, SI_LUMPED::KIND aKind, double aValue )
{
    std::vector<const SI_LUMPED*> out;

    for( const SI_LUMPED& part : aCircuit.lumped )
    {
        if( part.kind == aKind && std::abs( part.value - aValue ) <= 1e-9 * aValue )
            out.push_back( &part );
    }

    return out;
}

} // namespace


BOOST_FIXTURE_TEST_SUITE( SiChain, SI_CHAIN_FIXTURE )


BOOST_AUTO_TEST_CASE( ChainThroughSeriesResistor )
{
    SI_BUILD_RESULT r = Build( wxS( "NET_A" ) );
    BOOST_REQUIRE_MESSAGE( r.error.IsEmpty(), r.error );

    BOOST_CHECK_EQUAL( m_chain.netCodes.size(), 2u );
    BOOST_REQUIRE_EQUAL( m_chain.parts.size(), 1u );
    BOOST_CHECK_EQUAL( m_chain.parts[0].part->GetReference(), wxS( "R1" ) );

    std::vector<const SI_LUMPED*> r33 = lumped( r.circuit, SI_LUMPED::KIND::R, 33.0 );
    BOOST_REQUIRE_EQUAL( r33.size(), 1u );

    std::set<std::string> ends = { r.circuit.NodeName( r33[0]->a ), r.circuit.NodeName( r33[0]->b ) };
    BOOST_CHECK( ends == std::set<std::string>( { "R1_1", "R1_2" } ) );

    std::vector<double> lengths;

    for( const SI_LINE& line : r.circuit.lines )
        lengths.push_back( line.lengthM );

    std::sort( lengths.begin(), lengths.end() );
    BOOST_REQUIRE_EQUAL( lengths.size(), 2u );
    BOOST_CHECK_CLOSE( lengths[0], 0.02, 1e-6 );
    BOOST_CHECK_CLOSE( lengths[1], 0.03, 1e-6 );

    std::set<wxString> pads;

    for( const SI_ENDPOINT& ep : m_setup.endpoints )
        pads.insert( ep.pad );

    BOOST_CHECK( pads == std::set<wxString>( { wxS( "U1-1" ), wxS( "U2-1" ) } ) );
}


BOOST_AUTO_TEST_CASE( ZeroOhmIsShort )
{
    SI_BUILD_RESULT r = Build( wxS( "NET_C" ) );
    BOOST_REQUIRE_MESSAGE( r.error.IsEmpty(), r.error );
    BOOST_CHECK_EQUAL( lumped( r.circuit, SI_LUMPED::KIND::R, 1e-3 ).size(), 1u );
}


BOOST_AUTO_TEST_CASE( UnparseableValueNeedsOverride )
{
    SI_BUILD_RESULT r = Build( wxS( "NET_E" ) );
    BOOST_CHECK_MESSAGE( r.error.Contains( wxS( "R3" ) ), r.error );
    BOOST_CHECK( r.circuit.lines.empty() );

    r = Build( wxS( "NET_E" ),
               []( SI_SETUP& s )
               {
                   s.seriesValues[wxS( "R3" )] = 22.0;
               } );
    BOOST_REQUIRE_MESSAGE( r.error.IsEmpty(), r.error );
    BOOST_CHECK_EQUAL( lumped( r.circuit, SI_LUMPED::KIND::R, 22.0 ).size(), 1u );
}


// Resistor networks and arrays (RN, RA, RP, …) are resistors, not shorts
BOOST_AUTO_TEST_CASE( ResistorNetworkIsResistor )
{
    FOOTPRINT* part = m_board->FindFootprintByReference( wxS( "R1" ) );
    BOOST_REQUIRE( part );
    part->SetReference( wxS( "RN1" ) );

    SI_BUILD_RESULT r = Build( wxS( "NET_A" ) );
    BOOST_REQUIRE_MESSAGE( r.error.IsEmpty(), r.error );
    BOOST_CHECK_EQUAL( lumped( r.circuit, SI_LUMPED::KIND::R, 33.0 ).size(), 1u );
    BOOST_CHECK( lumped( r.circuit, SI_LUMPED::KIND::R, 1e-3 ).empty() );
}


// Another part is a short, unless the user gives it a value
BOOST_AUTO_TEST_CASE( OverrideAppliesToAnyPart )
{
    FOOTPRINT* part = m_board->FindFootprintByReference( wxS( "R1" ) );
    BOOST_REQUIRE( part );
    part->SetReference( wxS( "FB1" ) );

    SI_BUILD_RESULT r = Build( wxS( "NET_A" ) );
    BOOST_REQUIRE_MESSAGE( r.error.IsEmpty(), r.error );
    BOOST_CHECK_EQUAL( lumped( r.circuit, SI_LUMPED::KIND::R, 1e-3 ).size(), 1u );

    r = Build( wxS( "NET_A" ),
               []( SI_SETUP& s )
               {
                   s.seriesValues[wxS( "FB1" )] = 10.0;
               } );
    BOOST_REQUIRE_MESSAGE( r.error.IsEmpty(), r.error );
    BOOST_CHECK_EQUAL( lumped( r.circuit, SI_LUMPED::KIND::R, 10.0 ).size(), 1u );
    BOOST_CHECK( lumped( r.circuit, SI_LUMPED::KIND::R, 1e-3 ).empty() );
}


BOOST_AUTO_TEST_CASE( DnpPartSplitsChain )
{
    SI_CHAIN chain = SiChainForNet( *m_board, NetCode( wxS( "NET_G" ) ) );

    BOOST_CHECK( chain.parts.empty() );
    BOOST_REQUIRE_EQUAL( chain.netCodes.size(), 1u );
    BOOST_CHECK_EQUAL( chain.netCodes[0], NetCode( wxS( "NET_G" ) ) );
}


BOOST_AUTO_TEST_CASE( PairThroughAcCaps )
{
    SI_BUILD_RESULT r = Build( wxS( "DP_P" ), {}, true );
    BOOST_REQUIRE_MESSAGE( r.error.IsEmpty(), r.error );

    BOOST_CHECK_EQUAL( m_chain.netCodes.size(), 4u );
    BOOST_CHECK_EQUAL( lumped( r.circuit, SI_LUMPED::KIND::C, 1e-7 ).size(), 2u );
    BOOST_REQUIRE_EQUAL( r.circuit.coupled.size(), 2u );

    for( const SI_COUPLED& c : r.circuit.coupled )
        BOOST_CHECK_CLOSE( c.lengthM, 0.02, 1e-6 );

    std::set<wxString> pads;

    for( const SI_ENDPOINT& ep : m_setup.endpoints )
        pads.insert( ep.pad );

    BOOST_CHECK( pads == std::set<wxString>( { wxS( "U9-1" ), wxS( "U10-1" ) } ) );
}


BOOST_AUTO_TEST_SUITE_END()
