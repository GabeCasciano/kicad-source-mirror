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
 * kicad-custom SI reflection analysis: golden netlists of a real 50 ohm line (feature 2's
 * stackup impedance), which qa_spice's SiReflection/BoardLine* cases simulate.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <pcbnew_utils/board_file_utils.h>
#include <pcbnew_utils/board_test_utils.h>

#include <cstdlib>
#include <fstream>
#include <sstream>

#include <board.h>
#include <impedance/board_impedance.h>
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

void checkGolden( const std::string& aNetlist, const std::string& aFile )
{
    const std::string path = KI_TEST::GetPcbnewTestDataDir() + "si/" + aFile;

    if( const char* update = std::getenv( "KICAD_SI_UPDATE_GOLDEN" ); update && std::string( update ) == "1" )
    {
        std::ofstream( path, std::ios::binary ) << aNetlist;
        BOOST_TEST_MESSAGE( "rewrote " << path );
    }

    std::ifstream in( path, std::ios::binary );
    BOOST_REQUIRE_MESSAGE( in.is_open(), "no golden " << path );

    std::stringstream golden;
    golden << in.rdbuf();
    BOOST_CHECK_EQUAL( aNetlist, golden.str() );
}

} // namespace


BOOST_AUTO_TEST_SUITE( SiGolden )


BOOST_AUTO_TEST_CASE( LineGoldenNetlists )
{
    SETTINGS_MANAGER       settingsManager;
    std::unique_ptr<BOARD> board;
    KI_TEST::LoadBoard( settingsManager, wxS( "si/si_line_50ohm" ), board );

    NETINFO_ITEM* net = board->FindNet( wxS( "SIG50" ) );
    BOOST_REQUIRE( net );

    // The track is at feature 2's 50 ohm width
    const PCB_TRACK* track = nullptr;

    for( PCB_TRACK* t : board->Tracks() )
        track = t->GetNetCode() == net->GetNetCode() ? t : track;

    BOOST_REQUIRE( track );

    BOARD_IMPEDANCE    imp( *board );
    std::optional<int> width = imp.SolveWidth( F_Cu, {}, imp.GetReferenceLayers( F_Cu ), 50.0 );
    BOOST_REQUIRE( width );
    BOOST_CHECK_MESSAGE( std::abs( track->GetWidth() - *width ) <= 1000, "50 ohm width is " << *width );

    SI_STACKUP_LINE_PARAMS       params( *board, true );
    wxString                     error;
    std::optional<SI_LINE_MODEL> line = params.Single( F_Cu, track->GetWidth(), &error );
    BOOST_REQUIRE_MESSAGE( line, error );
    BOOST_CHECK_CLOSE( line->z0, 50.0, 2.0 );

    SI_CHAIN chain;
    chain.netCodes = { net->GetNetCode() };
    SI_TOPOLOGY topo = SiBuildTopology( *board, chain.netCodes, false );

    for( bool matched : { true, false } )
    {
        SI_SETUP setup = SiDefaultSetup( *board, topo, chain, wxS( "SIG50" ), false );
        setup.vHigh = 1.0;
        setup.tr = 100e-12;

        BOOST_REQUIRE_EQUAL( setup.endpoints.size(), 2u );

        for( SI_ENDPOINT& ep : setup.endpoints )
        {
            if( ep.pad == wxS( "R1-1" ) )
            {
                BOOST_CHECK( ep.role == SI_ROLE::DRIVER );
                ep.rs = line->z0;
            }
            else
            {
                BOOST_CHECK( ep.pad == wxS( "R2-1" ) );
                ep.cIn = 0;

                if( matched )
                    ep.rTerm = line->z0;
            }
        }

        SI_BUILD_RESULT r = SiBuildCircuit( *board, topo, chain, setup, params );
        BOOST_REQUIRE_MESSAGE( r.error.IsEmpty(), r.error );
        BOOST_CHECK_EQUAL( r.circuit.lines.size(), 1u );

        checkGolden( SiWriteNetlist( r.circuit ),
                     matched ? "si_line_50ohm_matched.cir" : "si_line_50ohm_open.cir" );
    }
}


BOOST_AUTO_TEST_SUITE_END()
