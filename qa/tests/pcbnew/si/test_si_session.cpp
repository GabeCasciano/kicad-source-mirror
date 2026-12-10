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
 * kicad-custom SI reflection analysis: the dialog's session (net, setup, build, results).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <pcbnew_utils/board_test_utils.h>

#include <board.h>
#include <json_common.h>
#include <pcb_track.h>
#include <project.h>
#include <project/project_file.h>
#include <settings/settings_manager.h>
#include <tool/action_manager.h>
#include <tool/tool_action.h>

#include <si/si_line_params.h>
#include <si/si_netlist_writer.h>
#include <si/si_session.h>
#include <si/si_spice_client.h>


namespace
{

const int UM = 1000;

struct SI_SESSION_FIXTURE
{
    SI_SESSION_FIXTURE()
    {
        KI_TEST::LoadBoard( m_settingsManager, wxS( "si/si_topology" ), m_board );

        for( PCB_LAYER_ID layer : { F_Cu, In2_Cu } )
        {
            m_params.Set( layer, 200 * UM, { 50.0, 6.0e-9, 0.0 } );
            m_params.SetPair( layer, 200 * UM, 150 * UM, { { 60.0, 6.0e-9, 0.0 }, { 45.0, 5.6e-9, 0.0 } } );
        }
    }

    PROJECT& Project() { return *m_board->GetProject(); }

    SETTINGS_MANAGER       m_settingsManager;
    std::unique_ptr<BOARD> m_board;
    SI_FIXED_LINE_PARAMS   m_params;
};


bool anyContains( const std::vector<wxString>& aList, const wxString& aText )
{
    for( const wxString& s : aList )
    {
        if( s.Contains( aText ) )
            return true;
    }

    return false;
}

} // namespace


BOOST_FIXTURE_TEST_SUITE( SiSession, SI_SESSION_FIXTURE )


BOOST_AUTO_TEST_CASE( SetNetLoadsDefault )
{
    SI_SESSION session( *m_board, Project() );
    wxString   error;

    BOOST_REQUIRE_MESSAGE( session.SetNet( wxS( "STRAIGHT" ), false, &error ), error );
    BOOST_REQUIRE_EQUAL( session.Setup().endpoints.size(), 2u );
    BOOST_CHECK( session.Setup().endpoints[0].pad == wxS( "R1-1" ) );
    BOOST_CHECK( session.Setup().endpoints[0].role == SI_ROLE::DRIVER );
    BOOST_CHECK( session.Setup().endpoints[1].role == SI_ROLE::RECEIVER );
    BOOST_CHECK_EQUAL( session.Topology().edges.size(), 1u );
    BOOST_CHECK_EQUAL( session.Chain().netCodes.size(), 1u );

    SI_BUILD_RESULT r = session.Build( m_params, nullptr );
    BOOST_CHECK_MESSAGE( r.error.IsEmpty(), r.error );
    BOOST_CHECK_EQUAL( r.circuit.lines.size(), 1u );
}


BOOST_AUTO_TEST_CASE( SavedSetupReconciled )
{
    SI_SETUP saved;
    saved.net = wxS( "STRAIGHT" );
    saved.tr = 123e-12;

    SI_ENDPOINT a;
    a.pad = wxS( "R2-1" );
    a.role = SI_ROLE::DRIVER;
    a.rs = 10.0;

    SI_ENDPOINT b;
    b.pad = wxS( "R99-1" );

    saved.endpoints = { a, b };
    Project().GetProjectFile().m_SiSetups = SiSetupsToJson( { saved } ).dump();

    SI_SESSION session( *m_board, Project() );
    wxString   error;
    BOOST_REQUIRE_MESSAGE( session.SetNet( wxS( "STRAIGHT" ), false, &error ), error );

    const SI_SETUP& s = session.Setup();
    BOOST_CHECK_EQUAL( s.tr, 123e-12 );
    BOOST_REQUIRE_EQUAL( s.endpoints.size(), 2u );

    for( const SI_ENDPOINT& ep : s.endpoints )
    {
        BOOST_CHECK( ep.pad != wxS( "R99-1" ) );

        if( ep.pad == wxS( "R2-1" ) )
        {
            BOOST_CHECK( ep.role == SI_ROLE::DRIVER );
            BOOST_CHECK_EQUAL( ep.rs, 10.0 );
        }
        else
        {
            BOOST_CHECK( ep.pad == wxS( "R1-1" ) );       // new on the net: a receiver
            BOOST_CHECK( ep.role == SI_ROLE::RECEIVER );
        }
    }

    BOOST_CHECK( anyContains( session.Warnings(), wxS( "R99-1" ) ) );
}


BOOST_AUTO_TEST_CASE( SaveSetupStoresPerNet )
{
    SI_SESSION session( *m_board, Project() );
    wxString   error;
    BOOST_REQUIRE( session.SetNet( wxS( "STRAIGHT" ), false, &error ) );

    session.Setup().tr = 77e-12;
    BOOST_CHECK( session.SaveSetup() );

    BOOST_REQUIRE( session.SetNet( wxS( "TEE" ), false, &error ) );
    BOOST_CHECK( session.SaveSetup() );

    std::vector<SI_SETUP> saved =
            SiSetupsFromJson( nlohmann::json::parse( Project().GetProjectFile().m_SiSetups ), nullptr );
    BOOST_REQUIRE_EQUAL( saved.size(), 2u );
    BOOST_CHECK( saved[0].net == wxS( "STRAIGHT" ) );
    BOOST_CHECK_EQUAL( saved[0].tr, 77e-12 );

    // A newer version's section is left alone
    Project().GetProjectFile().m_SiSetups = R"({"version":9})";
    BOOST_REQUIRE( session.SetNet( wxS( "STRAIGHT" ), false, &error ) );
    BOOST_CHECK( !session.SaveSetup() );
    BOOST_CHECK_EQUAL( Project().GetProjectFile().m_SiSetups, std::string( R"({"version":9})" ) );
}


BOOST_AUTO_TEST_CASE( PairModeNeedsPartner )
{
    SI_SESSION session( *m_board, Project() );
    wxString   error;

    BOOST_CHECK( !session.SetNet( wxS( "STRAIGHT" ), true, &error ) );
    BOOST_CHECK_MESSAGE( error.Contains( wxS( "complementary" ) ), error );

    BOOST_CHECK( !session.SetNet( wxS( "NO_SUCH_NET" ), false, &error ) );
    BOOST_CHECK_MESSAGE( error.Contains( wxS( "NO_SUCH_NET" ) ), error );

    // Either half selects the pair, P first
    BOOST_REQUIRE_MESSAGE( session.SetNet( wxS( "DP_N" ), true, &error ), error );
    BOOST_CHECK( session.Setup().net == wxS( "DP_P" ) );
    BOOST_CHECK( session.Setup().diffPair );
}


BOOST_AUTO_TEST_CASE( AnalyseDifferential )
{
    SI_SESSION session( *m_board, Project() );
    wxString   error;
    BOOST_REQUIRE_MESSAGE( session.SetNet( wxS( "DP_P" ), true, &error ), error );

    SI_BUILD_RESULT build = session.Build( m_params, nullptr );
    BOOST_REQUIRE_MESSAGE( build.error.IsEmpty(), build.error );

    SI_RUN_RESULT run;
    run.ok = true;
    run.time = { 0.0, 1e-9, 2e-9, 3e-9 };

    for( const std::string& vec : SiProbeVectors( build.circuit ) )
        run.vectors[vec] = std::vector<double>( 4, 0.0 );

    run.vectors["v(R18_1)"] = std::vector<double>( 4, 1.0 );
    run.vectors["v(R18_2)"] = std::vector<double>( 4, 0.2 );

    std::vector<SI_PROBE_RESULT> probes = session.Analyse( build, run );
    BOOST_REQUIRE_EQUAL( probes.size(), 2u );   // U2 (driver) and R18, one each

    const SI_PROBE_RESULT* rx = nullptr;

    for( const SI_PROBE_RESULT& p : probes )
    {
        if( p.label == wxS( "R18 (diff)" ) )
            rx = &p;
    }

    BOOST_REQUIRE( rx );
    BOOST_CHECK( !rx->isDriver );
    BOOST_REQUIRE_EQUAL( rx->v.size(), 4u );

    for( double v : rx->v )
        BOOST_CHECK_CLOSE( v, 0.8, 1e-9 );

    BOOST_CHECK( probes[0].isDriver );
    BOOST_CHECK( probes[0].label == wxS( "U2 (diff)" ) );
}


BOOST_AUTO_TEST_CASE( AnalyseSingleEnded )
{
    SI_SESSION session( *m_board, Project() );
    wxString   error;
    BOOST_REQUIRE( session.SetNet( wxS( "STRAIGHT" ), false, &error ) );

    SI_BUILD_RESULT build = session.Build( m_params, nullptr );
    BOOST_REQUIRE( build.error.IsEmpty() );

    // A clean step at the receiver: 0 → 3.3 V crossing half way at 1.5 ns
    SI_RUN_RESULT run;
    run.ok = true;

    for( int i = 0; i <= 100; ++i )
    {
        double t = i * 0.05e-9;
        run.time.push_back( t );
        run.vectors["v(R1_1)"].push_back( t < 0.5e-9 ? 0.0 : 1.65 );
        run.vectors["v(R2_1)"].push_back( std::clamp( ( t - 1.0e-9 ) / 1e-9, 0.0, 1.0 ) * 3.3 );
    }

    std::vector<SI_PROBE_RESULT> probes = session.Analyse( build, run );
    BOOST_REQUIRE_EQUAL( probes.size(), 2u );
    BOOST_CHECK( probes[0].label == wxS( "R1-1" ) && probes[0].isDriver );
    BOOST_CHECK( probes[1].label == wxS( "R2-1" ) && !probes[1].isDriver );

    // Source 50 % at delay + t_r / 0.8 / 2 = 500 ps + 312.5 ps; receiver 50 % at 1.5 ns
    BOOST_CHECK_CLOSE( probes[1].metrics.delay, 1.5e-9 - 0.8125e-9, 1e-6 );
}


BOOST_AUTO_TEST_CASE( BuildSeesBoardEdits )
{
    SI_SESSION session( *m_board, Project() );
    wxString   error;
    BOOST_REQUIRE_MESSAGE( session.SetNet( wxS( "STRAIGHT" ), false, &error ), error );
    BOOST_REQUIRE( session.Build( m_params, nullptr ).error.IsEmpty() );

    session.Setup().endpoints[0].rs = 33.0;    // an edit in the dialog, not saved

    // Unroute the net after loading it (the dialog is modeless)
    std::vector<std::unique_ptr<PCB_TRACK>> removed;
    std::vector<PCB_TRACK*>                 tracks( m_board->Tracks().begin(), m_board->Tracks().end() );

    for( PCB_TRACK* track : tracks )
    {
        if( track->GetNetname() == wxS( "STRAIGHT" ) )
        {
            m_board->Remove( track );
            removed.emplace_back( track );
        }
    }

    BOOST_REQUIRE( !removed.empty() );

    SI_BUILD_RESULT r = session.Build( m_params, nullptr );
    BOOST_CHECK_MESSAGE( !r.error.IsEmpty(), "built from the copper as it was when the net was loaded" );
    BOOST_CHECK( session.Topology().edges.empty() );
    BOOST_REQUIRE_EQUAL( session.Setup().endpoints.size(), 2u );
    BOOST_CHECK( session.Setup().endpoints[0].pad == wxS( "R1-1" ) );
    BOOST_CHECK_EQUAL( session.Setup().endpoints[0].rs, 33.0 );   // the dialog's setup, not the saved one
}

BOOST_AUTO_TEST_CASE( ActionRegistered )
{
    const TOOL_ACTION* found = nullptr;

    for( const TOOL_ACTION* action : ACTION_MANAGER::GetActionList() )
    {
        if( action->GetName() == "pcbnew.SiTool.ReflectionAnalysis" )
            found = action;
    }

    BOOST_REQUIRE( found );
    BOOST_CHECK( found->GetScope() == AS_GLOBAL );
}


BOOST_AUTO_TEST_SUITE_END()
