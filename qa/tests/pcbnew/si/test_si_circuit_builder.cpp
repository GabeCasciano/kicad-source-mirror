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
 * kicad-custom SI reflection analysis: endpoints and the circuit built from a net.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <pcbnew_utils/board_file_utils.h>
#include <pcbnew_utils/board_test_utils.h>

#include <cstdlib>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>

#include <board.h>
#include <board_design_settings.h>
#include <board_stackup_manager/board_stackup.h>
#include <netinfo.h>
#include <pcb_track.h>
#include <settings/settings_manager.h>

#include <si/si_circuit_builder.h>
#include <si/si_line_params.h>
#include <si/si_netlist_writer.h>
#include <si/si_setup.h>
#include <si/si_topology.h>


namespace
{

const int UM = 1000;

struct SI_CIRCUIT_BUILDER_FIXTURE
{
    SI_CIRCUIT_BUILDER_FIXTURE()
    {
        KI_TEST::LoadBoard( m_settingsManager, wxS( "si/si_topology" ), m_board );

        for( PCB_LAYER_ID layer : { F_Cu, In2_Cu } )
        {
            m_params.Set( layer, 200 * UM, { 50.0, 6.0e-9, 0.0 } );
            m_params.SetPair( layer, 200 * UM, 150 * UM, { { 60.0, 6.0e-9, 0.0 }, { 45.0, 5.6e-9, 0.0 } } );
        }

        m_params.Set( F_Cu, 300 * UM, { 40.0, 6.0e-9, 0.0 } );
        m_params.Set( F_Cu, 150 * UM, { 65.0, 6.0e-9, 0.0 } );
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
        SI_CHAIN chain;
        chain.netCodes = { NetCode( aNet ) };

        if( aPair )
            chain.netCodes.push_back( NetCode( wxS( "DP_N" ) ) );

        m_topology = SiBuildTopology( *m_board, chain.netCodes, aPair );
        SI_SETUP setup = SiDefaultSetup( *m_board, m_topology, chain, aNet, aPair );

        if( aEdit )
            aEdit( setup );

        return SiBuildCircuit( *m_board, m_topology, chain, setup, m_params );
    }

    SETTINGS_MANAGER       m_settingsManager;
    std::unique_ptr<BOARD> m_board;
    SI_FIXED_LINE_PARAMS   m_params;
    SI_TOPOLOGY            m_topology;
};


bool close( double a, double b, double aRel = 1e-6 )
{
    return std::abs( a - b ) <= aRel * std::max( std::abs( a ), std::abs( b ) );
}


int countLumped( const SI_CIRCUIT& aCircuit, SI_LUMPED::KIND aKind, double aValue = -1 )
{
    int n = 0;

    for( const SI_LUMPED& part : aCircuit.lumped )
    {
        if( part.kind == aKind && ( aValue < 0 || close( part.value, aValue ) ) )
            ++n;
    }

    return n;
}


std::set<std::string> probeNames( const SI_CIRCUIT& aCircuit )
{
    std::set<std::string> out;

    for( int node : aCircuit.probes )
        out.insert( aCircuit.NodeName( node ) );

    return out;
}

} // namespace


BOOST_FIXTURE_TEST_SUITE( SiCircuitBuilder, SI_CIRCUIT_BUILDER_FIXTURE )


BOOST_AUTO_TEST_CASE( StraightLine )
{
    SI_BUILD_RESULT r = Build( wxS( "STRAIGHT" ) );
    BOOST_REQUIRE_MESSAGE( r.error.IsEmpty(), r.error );

    BOOST_REQUIRE_EQUAL( r.circuit.lines.size(), 1u );
    BOOST_CHECK( close( r.circuit.lines[0].lengthM, 0.1 ) );
    BOOST_CHECK( close( r.circuit.lines[0].p.l, 3.0e-7 ) );
    BOOST_CHECK( close( r.circuit.lines[0].p.c, 1.2e-10 ) );

    BOOST_REQUIRE_EQUAL( r.circuit.sources.size(), 1u );
    BOOST_CHECK_EQUAL( r.circuit.NodeName( r.circuit.sources[0].node ), "R1_1" );
    BOOST_CHECK_EQUAL( r.circuit.sources[0].rs, 25.0 );
    BOOST_CHECK( close( r.circuit.sources[0].delay, 500e-12 ) );
    BOOST_CHECK_EQUAL( r.circuit.sources[0].vFrom, 0.0 );
    BOOST_CHECK_EQUAL( r.circuit.sources[0].vTo, 3.3 );

    BOOST_REQUIRE_EQUAL( countLumped( r.circuit, SI_LUMPED::KIND::C ), 1 );

    for( const SI_LUMPED& part : r.circuit.lumped )
    {
        BOOST_CHECK( close( part.value, 2e-12 ) );
        BOOST_CHECK_EQUAL( r.circuit.NodeName( part.a ), "R2_1" );
        BOOST_CHECK_EQUAL( part.b, 0 );
    }

    BOOST_CHECK( probeNames( r.circuit ) == std::set<std::string>( { "R1_1", "R2_1" } ) );
    BOOST_CHECK( r.padNodes.count( wxS( "R2-1" ) ) );
    BOOST_CHECK_GE( r.circuit.tStop, 5e-9 );
    BOOST_CHECK( close( r.circuit.tStep, 25e-12 ) );
}


BOOST_AUTO_TEST_CASE( ViaPiModel )
{
    SI_BUILD_RESULT r = Build( wxS( "VIA" ),
                               []( SI_SETUP& s )
                               {
                                   s.tr = 100e-12;
                               } );
    BOOST_REQUIRE_MESSAGE( r.error.IsEmpty(), r.error );
    BOOST_CHECK_EQUAL( r.circuit.lines.size(), 3u );

    const BOARD_STACKUP& stackup = m_board->GetDesignSettings().GetStackupDescriptor();
    const PCB_VIA*       via = nullptr;

    for( PCB_TRACK* track : m_board->Tracks() )
    {
        if( track->Type() == PCB_VIA_T && track->GetNetname() == wxS( "VIA" ) )
            via = static_cast<const PCB_VIA*>( track );
    }

    BOOST_REQUIRE( via );

    // εr: thickness-weighted over the whole through via
    double sumT = 0, sumTEr = 0;

    for( const BOARD_STACKUP_ITEM* item : stackup.GetList() )
    {
        if( item->GetType() != BS_ITEM_TYPE_DIELECTRIC )
            continue;

        for( int i = 0; i < item->GetSublayersCount(); ++i )
        {
            sumT += item->GetThickness( i );
            sumTEr += item->GetThickness( i ) * item->GetEpsilonR( i );
        }
    }

    double er = sumTEr / sumT;
    double pad = 0.6e-3;
    double antipad = pad + 2 * via->GetOwnClearance( F_Cu ) * 1e-9;
    double t = stackup.GetLayerDistance( F_Cu, In2_Cu ) * 1e-9;
    double tStub = stackup.GetLayerDistance( In2_Cu, B_Cu ) * 1e-9;

    SI_VIA_PARASITICS pi = SiViaParasitics( t, pad, antipad, 0.3e-3, er );
    SI_VIA_PARASITICS stub = SiViaParasitics( tStub, pad, antipad, 0.3e-3, er );

    BOOST_CHECK_EQUAL( countLumped( r.circuit, SI_LUMPED::KIND::C, pi.c / 2 ), 4 );
    BOOST_CHECK_EQUAL( countLumped( r.circuit, SI_LUMPED::KIND::L ), 2 );
    BOOST_CHECK_EQUAL( countLumped( r.circuit, SI_LUMPED::KIND::L, pi.l ), 2 );
    BOOST_CHECK_EQUAL( countLumped( r.circuit, SI_LUMPED::KIND::C, stub.c ), 2 );
    BOOST_CHECK_EQUAL( countLumped( r.circuit, SI_LUMPED::KIND::C ), 7 );   // + the receiver's 2 pF
}


BOOST_AUTO_TEST_CASE( CoupledBecomesCpl )
{
    SI_BUILD_RESULT r = Build( wxS( "DP_P" ), {}, true );
    BOOST_REQUIRE_MESSAGE( r.error.IsEmpty(), r.error );

    BOOST_REQUIRE_EQUAL( r.circuit.coupled.size(), 1u );
    BOOST_CHECK( close( r.circuit.coupled[0].lengthM, 0.05 ) );
    BOOST_CHECK( close( r.circuit.coupled[0].m.self.l, 3.06e-7, 1e-3 ) );

    // U2 drives: U2-1 rising, U2-2 falling
    BOOST_REQUIRE_EQUAL( r.circuit.sources.size(), 2u );
    std::set<std::string> driven;

    for( const SI_STEP_SOURCE& src : r.circuit.sources )
    {
        driven.insert( r.circuit.NodeName( src.node ) );
        BOOST_CHECK( r.circuit.NodeName( src.node ) == "U2_1" ? src.vTo > src.vFrom : src.vTo < src.vFrom );
    }

    BOOST_CHECK( driven == std::set<std::string>( { "U2_1", "U2_2" } ) );
    BOOST_CHECK( probeNames( r.circuit ) == std::set<std::string>( { "U2_1", "U2_2", "R18_1", "R18_2" } ) );
}


BOOST_AUTO_TEST_CASE( ShortEdgesLumped )
{
    SI_BUILD_RESULT r = Build( wxS( "NECK" ) );
    BOOST_REQUIRE_MESSAGE( r.error.IsEmpty(), r.error );

    BOOST_CHECK_EQUAL( r.circuit.lines.size(), 2u );
    BOOST_CHECK_EQUAL( countLumped( r.circuit, SI_LUMPED::KIND::L ), 1 );
}


BOOST_AUTO_TEST_CASE( RejectsIncompleteNet )
{
    SI_BUILD_RESULT r = Build( wxS( "UNROUTED" ) );

    BOOST_CHECK_MESSAGE( r.error.Contains( wxS( "R16-1" ) ) || r.error.Contains( wxS( "R17-1" ) ), r.error );
    BOOST_CHECK( r.circuit.lines.empty() );
}


BOOST_AUTO_TEST_CASE( RequiresDriverAndReceiver )
{
    SI_BUILD_RESULT r = Build( wxS( "STRAIGHT" ),
                               []( SI_SETUP& s )
                               {
                                   for( SI_ENDPOINT& ep : s.endpoints )
                                       ep.role = SI_ROLE::RECEIVER;
                               } );

    BOOST_CHECK_MESSAGE( r.error.Lower().Contains( wxS( "driver" ) ), r.error );
    BOOST_CHECK( r.circuit.lines.empty() );

    r = Build( wxS( "STRAIGHT" ),
               []( SI_SETUP& s )
               {
                   for( SI_ENDPOINT& ep : s.endpoints )
                   {
                       if( ep.pad == wxS( "R2-1" ) )
                           ep.role = SI_ROLE::OFF;
                   }
               } );

    BOOST_CHECK_MESSAGE( r.error.Lower().Contains( wxS( "receiver" ) ), r.error );
}


BOOST_AUTO_TEST_CASE( DefaultSetupPicksBiggestPart )
{
    SI_CHAIN chain;
    chain.netCodes = { NetCode( wxS( "TEE" ) ) };
    SI_TOPOLOGY topo = SiBuildTopology( *m_board, chain.netCodes, false );
    SI_SETUP    setup = SiDefaultSetup( *m_board, topo, chain, wxS( "TEE" ), false );

    BOOST_CHECK( setup.net == wxS( "TEE" ) );
    BOOST_REQUIRE_EQUAL( setup.endpoints.size(), 3u );

    for( const SI_ENDPOINT& ep : setup.endpoints )
        BOOST_CHECK( ep.role == ( ep.pad == wxS( "U1-1" ) ? SI_ROLE::DRIVER : SI_ROLE::RECEIVER ) );
}


BOOST_AUTO_TEST_CASE( GoldenStraight )
{
    SI_BUILD_RESULT r = Build( wxS( "STRAIGHT" ) );
    BOOST_REQUIRE_MESSAGE( r.error.IsEmpty(), r.error );

    const std::string netlist = SiWriteNetlist( r.circuit );
    const std::string path = KI_TEST::GetPcbnewTestDataDir() + "si/si_topology_straight.cir";

    if( const char* update = std::getenv( "KICAD_SI_UPDATE_GOLDEN" ); update && std::string( update ) == "1" )
    {
        std::ofstream( path, std::ios::binary ) << netlist;
        BOOST_TEST_MESSAGE( "rewrote " << path );
    }

    std::ifstream     in( path, std::ios::binary );
    std::stringstream golden;
    golden << in.rdbuf();

    BOOST_REQUIRE_MESSAGE( in.good() || in.eof(), "no golden " << path );
    BOOST_CHECK_EQUAL( netlist, golden.str() );
}


BOOST_AUTO_TEST_SUITE_END()
