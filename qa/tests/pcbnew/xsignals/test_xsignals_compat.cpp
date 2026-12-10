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
 * kicad-custom xSignals: files saved by this build stay stock KiCad 10 files, and boards
 * without xSignals settings get no chains.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <pcbnew_utils/board_file_utils.h>
#include <pcbnew_utils/board_test_utils.h>

#include "xsignals_test_board.h"

#include <wx/ffile.h>
#include <wx/filename.h>

#include <board.h>
#include <board_design_settings.h>
#include <drc/drc_engine.h>
#include <drc/drc_item.h>
#include <netinfo.h>
#include <pcb_io/kicad_sexpr/pcb_io_kicad_sexpr.h>
#include <project.h>
#include <project/project_file.h>
#include <settings/settings_manager.h>
#include <xsignals/net_chain_totals.h>


BOOST_AUTO_TEST_SUITE( XSignalsCompat )


BOOST_AUTO_TEST_CASE( SavedBoardHasNoChainTokens )
{
    SETTINGS_MANAGER       settings;
    std::unique_ptr<BOARD> board;

    KI_TEST::LoadBoard( settings, wxS( "xsignals/byte_lane" ), board );
    BOOST_REQUIRE_EQUAL( board->GetNetChains().All().size(), 9u );

    std::map<wxString, NET_CHAIN_TOTALS> before = ComputeAllNetChainTotals( *board );

    wxFileName saved( wxFileName::CreateTempFileName( wxS( "xsignals_compat" ) ) );
    wxRemoveFile( saved.GetFullPath() );
    saved.SetExt( wxS( "kicad_pcb" ) );

    PCB_IO_KICAD_SEXPR io;
    io.SaveBoard( saved.GetFullPath(), board.get() );

    wxString text;
    {
        wxFFile file( saved.GetFullPath(), wxS( "rb" ) );
        BOOST_REQUIRE( file.IsOpened() );
        BOOST_REQUIRE( file.ReadAll( &text ) );
    }

    BOOST_CHECK( text.Contains( wxS( "(version 20260206)" ) ) );
    BOOST_CHECK( !text.Contains( wxS( "net_chain" ) ) );
    BOOST_CHECK( !text.Contains( wxS( "xsignal" ) ) );

    // Reload with the same project: the chains come back from the nets, parts and settings.
    std::unique_ptr<BOARD> reloaded( io.LoadBoard( saved.GetFullPath(), nullptr ) );
    BOOST_REQUIRE( reloaded );
    reloaded->SetProject( &settings.Prj() );

    wxFileName rules( KI_TEST::GetPcbnewTestDataDir() + "xsignals/byte_lane.kicad_dru" );
    auto       engine = std::make_shared<DRC_ENGINE>( reloaded.get(), &reloaded->GetDesignSettings() );
    engine->InitEngine( rules );
    reloaded->GetDesignSettings().m_DRCEngine = engine;
    reloaded->BuildListOfNets();
    reloaded->BuildConnectivity();

    std::map<wxString, NET_CHAIN_TOTALS> after = ComputeAllNetChainTotals( *reloaded );

    BOOST_REQUIRE_EQUAL( after.size(), before.size() );

    for( const auto& [name, totals] : before )
    {
        BOOST_REQUIRE_MESSAGE( after.count( name ), name );
        BOOST_CHECK_EQUAL( after.at( name ).length, totals.length );
        BOOST_CHECK_EQUAL( after.at( name ).delay, totals.delay );
    }

    wxRemoveFile( saved.GetFullPath() );
    reloaded->SetProject( nullptr );
    board->SetProject( nullptr );
}


BOOST_AUTO_TEST_CASE( ExistingBoardsHaveNoChains )
{
    SETTINGS_MANAGER       settings;
    std::unique_ptr<BOARD> board;

    // A stock board with series parts and matched-length rules, and no xSignals settings.
    KI_TEST::LoadBoard( settings, wxS( "skew_group_matched_drc" ), board );

    BOOST_CHECK( board->GetNetChains().All().empty() );

    for( NETINFO_ITEM* net : board->GetNetInfo() )
        BOOST_CHECK_MESSAGE( net->GetNetChain().IsEmpty(), net->GetNetname() );

    // Its series parts would chain in Auto: the empty result above is the Off default at work.
    XSIGNALS_SETTINGS& xsignals = board->GetProject()->GetProjectFile().m_XSignals;
    BOOST_CHECK( xsignals.m_Mode == XSIGNALS_MODE::OFF );
    xsignals.m_Mode = XSIGNALS_MODE::AUTO;
    board->RebuildNetChains();
    BOOST_CHECK( !board->GetNetChains().All().empty() );
    xsignals.m_Mode = XSIGNALS_MODE::OFF;

    board->SetProject( nullptr );
}


// The one DRC item the port adds keeps .kicad_pro unchanged while its severity is the default.
BOOST_AUTO_TEST_CASE( OffProjectWritesNoNewSeverityKey )
{
    XSIGNALS_BOARD          xs;
    BOARD_DESIGN_SETTINGS& bds = xs.m_board->GetDesignSettings();

    bds.Store();
    std::optional<nlohmann::json> severities = bds.GetJson( "rule_severities" );
    BOOST_REQUIRE( severities );
    BOOST_CHECK( severities->contains( "length_out_of_range" ) );
    BOOST_CHECK( !severities->contains( "net_chain_stub_length" ) );

    bds.m_DRCSeverities[DRCE_NET_CHAIN_STUB_TOO_LONG] = RPT_SEVERITY_WARNING;
    bds.Store();
    severities = bds.GetJson( "rule_severities" );
    BOOST_REQUIRE( severities );
    BOOST_CHECK( severities->contains( "net_chain_stub_length" ) );
}


BOOST_AUTO_TEST_SUITE_END()
