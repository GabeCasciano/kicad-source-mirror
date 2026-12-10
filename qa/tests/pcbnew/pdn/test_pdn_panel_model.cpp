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
 * @file test_pdn_panel_model.cpp
 * kicad-custom PDN IR drop: the panel's model without windows (selection to setup, table rows,
 * CSV, staleness, number formats).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <clocale>
#include <string>

#include <board.h>
#include <board_design_settings.h>
#include <board_stackup_manager/board_stackup.h>
#include <footprint.h>
#include <netinfo.h>
#include <pad.h>
#include <pcb_text.h>
#include <pcb_track.h>

#include <pdn/pdn_analysis.h>
#include <pdn/pdn_panel_model.h>

#include "pdn_test_utils.h"


namespace
{

FOOTPRINT* footprint( const BOARD& aBoard, const wxString& aRef )
{
    for( FOOTPRINT* fp : aBoard.Footprints() )
    {
        if( fp->GetReference() == aRef )
            return fp;
    }

    BOOST_FAIL( "no footprint " << aRef );
    return nullptr;
}


/// A model with one +3V3 analysis on aBoard
struct MODEL_FIXTURE
{
    explicit MODEL_FIXTURE( const BOARD& aBoard ) :
            m_Model( m_Settings )
    {
        m_Analysis = m_Model.AddAnalysis( aBoard, wxS( "+3V3" ) );
    }

    PDN_SETTINGS    m_Settings;
    PDN_PANEL_MODEL m_Model;
    int             m_Analysis = -1;
};


PDN_RESULT stripResult( std::optional<double> aMinVolts )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    PDN_ANALYSIS_SETTINGS  settings = PDN_TEST::StripSettings( *board );
    settings.m_Sinks[0].m_MinVolts = aMinVolts;
    return PdnRun( *board, settings );
}


/// LC_NUMERIC set to a decimal-comma locale for the scope, when one is installed
struct COMMA_LOCALE
{
    COMMA_LOCALE()
    {
        const char* old = std::setlocale( LC_NUMERIC, nullptr );
        m_Old = old ? old : "C";

        for( const char* name : { "de_DE.UTF-8", "de_DE.utf8", "fr_FR.UTF-8", "fr_FR.utf8" } )
        {
            if( std::setlocale( LC_NUMERIC, name ) )
            {
                m_Active = wxString::Format( wxS( "%.1f" ), 1.5 ) == wxS( "1,5" );
                break;
            }
        }
    }

    ~COMMA_LOCALE() { std::setlocale( LC_NUMERIC, m_Old.c_str() ); }

    std::string m_Old;
    bool        m_Active = false;
};

} // namespace


BOOST_AUTO_TEST_SUITE( PdnPanelModel )


BOOST_AUTO_TEST_CASE( FormatValues )
{
    BOOST_CHECK_EQUAL( PDN_PANEL_MODEL::FormatVolts( 0.002457 ), wxS( "2.46 mV" ) );
    BOOST_CHECK_EQUAL( PDN_PANEL_MODEL::FormatVolts( 3.297543 ), wxS( "3.298 V" ) );
    BOOST_CHECK_EQUAL( PDN_PANEL_MODEL::FormatAmps( 0.8 ), wxS( "800 mA" ) );
    BOOST_CHECK_EQUAL( PDN_PANEL_MODEL::FormatAmps( 2.5 ), wxS( "2.50 A" ) );
    BOOST_CHECK_EQUAL( PDN_PANEL_MODEL::FormatCurrentDensity( 2.857 ), wxString::FromUTF8( "2.86 A/mm²" ) );
}


BOOST_AUTO_TEST_CASE( NewAnalysisDefaults )
{
    std::unique_ptr<BOARD> withGnd = PDN_TEST::MakeReturnStripBoard();
    PDN_SETTINGS           settings;
    PDN_PANEL_MODEL        model( settings );

    const int index = model.AddAnalysis( *withGnd, wxS( "+3V3" ) );
    BOOST_REQUIRE_EQUAL( index, 0 );
    BOOST_REQUIRE_EQUAL( settings.m_Analyses.size(), 1u );

    const PDN_ANALYSIS_SETTINGS& analysis = settings.m_Analyses[0];
    BOOST_CHECK_EQUAL( analysis.m_Name, wxS( "+3V3" ) );
    BOOST_CHECK_EQUAL( analysis.m_Net, wxS( "+3V3" ) );
    BOOST_CHECK_EQUAL( analysis.m_ReturnNet, wxS( "GND" ) );
    BOOST_CHECK_CLOSE( analysis.m_TemperatureC, 20.0, 1e-9 );
    BOOST_CHECK_CLOSE( analysis.m_MeshMaxEdgeMm, 0.5, 1e-9 );

    std::unique_ptr<BOARD> withoutGnd = PDN_TEST::MakeStripBoard();
    const int              second = model.AddAnalysis( *withoutGnd, wxS( "+3V3" ) );
    BOOST_REQUIRE_EQUAL( second, 1 );
    BOOST_CHECK( settings.m_Analyses[1].m_ReturnNet.IsEmpty() );
}


BOOST_AUTO_TEST_CASE( GuessVoltage )
{
    BOOST_CHECK_CLOSE( PDN_PANEL_MODEL::GuessVoltage( wxS( "+3V3" ) ).value_or( 0 ), 3.3, 1e-9 );
    BOOST_CHECK_CLOSE( PDN_PANEL_MODEL::GuessVoltage( wxS( "+3.3V" ) ).value_or( 0 ), 3.3, 1e-9 );
    BOOST_CHECK_CLOSE( PDN_PANEL_MODEL::GuessVoltage( wxS( "VCC_1V8" ) ).value_or( 0 ), 1.8, 1e-9 );
    BOOST_CHECK_CLOSE( PDN_PANEL_MODEL::GuessVoltage( wxS( "+5V" ) ).value_or( 0 ), 5.0, 1e-9 );
    BOOST_CHECK_CLOSE( PDN_PANEL_MODEL::GuessVoltage( wxS( "12V" ) ).value_or( 0 ), 12.0, 1e-9 );
    BOOST_CHECK( !PDN_PANEL_MODEL::GuessVoltage( wxS( "/VDD" ) ) );
    BOOST_CHECK( !PDN_PANEL_MODEL::GuessVoltage( wxS( "GND" ) ) );
}


BOOST_AUTO_TEST_CASE( AddFootprintAsSink )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    MODEL_FIXTURE          f( *board );
    FOOTPRINT*             u2 = footprint( *board, wxS( "U2" ) );
    wxString               error;

    BOOST_CHECK( f.m_Model.AddFromSelection( f.m_Analysis, PDN_ROLE::SINK, { u2 }, *board, &error ) );
    BOOST_CHECK( error.IsEmpty() );

    const PDN_ANALYSIS_SETTINGS& analysis = f.m_Settings.m_Analyses[f.m_Analysis];
    BOOST_REQUIRE_EQUAL( analysis.m_Sinks.size(), 1u );
    BOOST_CHECK_EQUAL( analysis.m_Sinks[0].m_Ref, wxS( "U2" ) );
    BOOST_CHECK_EQUAL( analysis.m_Sinks[0].m_Uuid, u2->m_Uuid.AsString() );
    BOOST_CHECK( analysis.m_Sinks[0].m_Pads.empty() );
    BOOST_CHECK_EQUAL( analysis.m_Sinks[0].m_Value, 0.0 );
    BOOST_CHECK( analysis.m_Sources.empty() );
}


BOOST_AUTO_TEST_CASE( AddPadAsSource )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    MODEL_FIXTURE          f( *board );
    PAD*                   pad = PDN_TEST::FindPad( *board, wxS( "U1" ), wxS( "1" ) );
    wxString               error;

    BOOST_REQUIRE( pad );
    BOOST_CHECK( f.m_Model.AddFromSelection( f.m_Analysis, PDN_ROLE::SOURCE, { pad }, *board, &error ) );

    const PDN_ANALYSIS_SETTINGS& analysis = f.m_Settings.m_Analyses[f.m_Analysis];
    BOOST_REQUIRE_EQUAL( analysis.m_Sources.size(), 1u );
    BOOST_CHECK_EQUAL( analysis.m_Sources[0].m_Ref, wxS( "U1" ) );
    BOOST_REQUIRE_EQUAL( analysis.m_Sources[0].m_Pads.size(), 1u );
    BOOST_CHECK_EQUAL( analysis.m_Sources[0].m_Pads[0], wxS( "1" ) );
    BOOST_CHECK_CLOSE( analysis.m_Sources[0].m_Value, 3.3, 1e-9 );
}


BOOST_AUTO_TEST_CASE( AddPartWithoutNetPadsFails )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    NETINFO_ITEM*          gnd = new NETINFO_ITEM( board.get(), wxS( "GND" ) );
    board->Add( gnd );
    PDN_TEST::AddSmdPad( *board, wxS( "U7" ), VECTOR2D( 26, 5 ), VECTOR2D( 1, 1 ), B_Cu, gnd->GetNetCode() );

    MODEL_FIXTURE f( *board );
    wxString      error;

    BOOST_CHECK( !f.m_Model.AddFromSelection( f.m_Analysis, PDN_ROLE::SINK, { footprint( *board, wxS( "U7" ) ) },
                                              *board, &error ) );
    BOOST_CHECK_EQUAL( error, wxS( "U7 has no pads on +3V3" ) );
    BOOST_CHECK( f.m_Settings.m_Analyses[f.m_Analysis].m_Sinks.empty() );
}


BOOST_AUTO_TEST_CASE( AddDuplicateIgnored )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    MODEL_FIXTURE          f( *board );
    FOOTPRINT*             u2 = footprint( *board, wxS( "U2" ) );

    f.m_Model.AddFromSelection( f.m_Analysis, PDN_ROLE::SINK, { u2 }, *board, nullptr );
    f.m_Model.AddFromSelection( f.m_Analysis, PDN_ROLE::SINK, { u2 }, *board, nullptr );

    BOOST_CHECK_EQUAL( f.m_Settings.m_Analyses[f.m_Analysis].m_Sinks.size(), 1u );
}


BOOST_AUTO_TEST_CASE( StaleAfterCopperChange )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    MODEL_FIXTURE          f( *board );

    BOOST_CHECK( !f.m_Model.Result() );
    BOOST_CHECK( !f.m_Model.IsStale() );

    f.m_Model.SetResult( f.m_Analysis, stripResult( std::nullopt ) );
    BOOST_REQUIRE( f.m_Model.Result() );
    BOOST_CHECK( !f.m_Model.IsStale() );

    PCB_TEXT text( board.get() );
    text.SetLayer( F_SilkS );
    f.m_Model.NoteBoardChange( { &text } );
    BOOST_CHECK( !f.m_Model.IsStale() );

    PCB_TRACK track( board.get() );
    track.SetLayer( F_Cu );
    f.m_Model.NoteBoardChange( { &track } );
    BOOST_CHECK( f.m_Model.IsStale() );

    f.m_Model.SetResult( f.m_Analysis, stripResult( std::nullopt ) );
    BOOST_CHECK( !f.m_Model.IsStale() );
}


BOOST_AUTO_TEST_CASE( StaleWhenCopperChangesDuringRun )
{
    // The run reads the board when it starts; an edit while it computes makes its result stale
    // the moment it arrives.
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    MODEL_FIXTURE          f( *board );
    PCB_TRACK              track( board.get() );
    track.SetLayer( F_Cu );

    f.m_Model.BeginRun();
    f.m_Model.SetResult( f.m_Analysis, stripResult( std::nullopt ) );
    BOOST_CHECK( !f.m_Model.IsStale() );

    f.m_Model.BeginRun();
    f.m_Model.NoteBoardChange( { &track } );
    f.m_Model.SetResult( f.m_Analysis, stripResult( std::nullopt ) );
    BOOST_CHECK( f.m_Model.IsStale() );

    f.m_Model.BeginRun();
    f.m_Model.SetResult( f.m_Analysis, stripResult( std::nullopt ) );
    BOOST_CHECK( !f.m_Model.IsStale() );
}


BOOST_AUTO_TEST_CASE( SinkRowsPassFail )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    MODEL_FIXTURE          f( *board );

    f.m_Model.SetResult( f.m_Analysis, stripResult( 3.298 ) );
    std::vector<PDN_SINK_ROW> rows = f.m_Model.SinkRows();
    BOOST_REQUIRE_EQUAL( rows.size(), 1u );
    BOOST_CHECK_EQUAL( rows[0].m_Part, wxS( "U2" ) );
    BOOST_CHECK_EQUAL( rows[0].m_Status, wxS( "FAIL" ) );
    BOOST_CHECK_EQUAL( rows[0].m_Drop, wxS( "2.46 mV" ) );
    BOOST_CHECK_EQUAL( rows[0].m_Volts, wxS( "3.298 V" ) );

    f.m_Model.SetResult( f.m_Analysis, stripResult( std::nullopt ) );
    rows = f.m_Model.SinkRows();
    BOOST_REQUIRE_EQUAL( rows.size(), 1u );
    BOOST_CHECK_EQUAL( rows[0].m_Status, wxString::FromUTF8( "—" ) );
}


BOOST_AUTO_TEST_CASE( CsvExport )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    MODEL_FIXTURE          f( *board );

    f.m_Model.SetResult( f.m_Analysis, stripResult( 3.298 ) );

    wxArrayString lines = wxSplit( f.m_Model.ToCsv().Trim(), '\n' );
    BOOST_REQUIRE_EQUAL( lines.size(), 2u );
    BOOST_CHECK_EQUAL( lines[0], wxS( "part,pads,current_a,worst_pad,worst_v,drop_mv,min_v,status" ) );
    BOOST_CHECK( lines[1].StartsWith( wxS( "U2," ) ) );
    BOOST_CHECK( lines[1].EndsWith( wxS( ",FAIL" ) ) );
}


BOOST_AUTO_TEST_CASE( StaleWhenStackupChanges )
{
    // Board Setup edits fire no item event; the frame reports every modification
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    MODEL_FIXTURE          f( *board );

    f.m_Model.SetResult( f.m_Analysis, PdnRun( *board, PDN_TEST::StripSettings( *board ) ) );
    f.m_Model.NoteBoardModified( *board );
    BOOST_CHECK( !f.m_Model.IsStale() );

    for( BOARD_STACKUP_ITEM* item : board->GetDesignSettings().GetStackupDescriptor().GetList() )
    {
        if( item->GetBrdLayerId() == F_Cu )
            item->SetThickness( pcbIUScale.mmToIU( 0.070 ) );
    }

    f.m_Model.NoteBoardModified( *board );
    BOOST_CHECK( f.m_Model.IsStale() );

    // Dielectrics set the barrel lengths
    f.m_Model.SetResult( f.m_Analysis, PdnRun( *board, PDN_TEST::StripSettings( *board ) ) );
    f.m_Model.NoteBoardModified( *board );
    BOOST_CHECK( !f.m_Model.IsStale() );

    for( BOARD_STACKUP_ITEM* item : board->GetDesignSettings().GetStackupDescriptor().GetList() )
    {
        if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC )
            item->SetThickness( pcbIUScale.mmToIU( 0.8 ) );
    }

    f.m_Model.NoteBoardModified( *board );
    BOOST_CHECK( f.m_Model.IsStale() );
}


BOOST_AUTO_TEST_CASE( StaleAfterSetupEdit )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    MODEL_FIXTURE          f( *board );
    const int              other = f.m_Model.AddAnalysis( *board, wxS( "+3V3" ) );

    f.m_Model.SetResult( f.m_Analysis, stripResult( std::nullopt ) );
    f.m_Model.NoteSetupChange( other );
    BOOST_CHECK( !f.m_Model.IsStale() );

    f.m_Model.NoteSetupChange( f.m_Analysis );
    BOOST_CHECK( f.m_Model.IsStale() );

    // An edit while a run is under way: the result arrives stale
    f.m_Model.BeginRun();
    f.m_Model.NoteSetupChange( f.m_Analysis );
    f.m_Model.SetResult( f.m_Analysis, stripResult( std::nullopt ) );
    BOOST_CHECK( f.m_Model.IsStale() );
}


BOOST_AUTO_TEST_CASE( ZoneCheckFollowsBoardEdits )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    MODEL_FIXTURE          f( *board );
    const int              net = board->FindNet( wxS( "+3V3" ) )->GetNetCode();

    BOOST_CHECK( f.m_Model.NeedsZoneCheck( { net } ) );

    f.m_Model.ZoneCheckDone( { net } );
    BOOST_CHECK( !f.m_Model.NeedsZoneCheck( { net } ) );
    BOOST_CHECK( f.m_Model.NeedsZoneCheck( { net, net + 1 } ) );

    // Setup edits and silkscreen leave the fills alone
    f.m_Model.NoteSetupChange( f.m_Analysis );
    PCB_TEXT text( board.get() );
    text.SetLayer( F_SilkS );
    f.m_Model.NoteBoardChange( { &text } );
    BOOST_CHECK( !f.m_Model.NeedsZoneCheck( { net } ) );

    PCB_TRACK track( board.get() );
    track.SetLayer( F_Cu );
    f.m_Model.NoteBoardChange( { &track } );
    BOOST_CHECK( f.m_Model.NeedsZoneCheck( { net } ) );

    f.m_Model.ZoneCheckDone( { net } );
    f.m_Model.NoteBoardModified( *board );
    BOOST_CHECK( f.m_Model.NeedsZoneCheck( { net } ) );
}


BOOST_AUTO_TEST_CASE( SettingsFollowTheProject )
{
    // The model reads the settings of whichever project is open, never a stale reference
    PDN_SETTINGS a;
    PDN_SETTINGS b;
    a.m_Analyses.emplace_back().m_Name = wxS( "A" );
    b.m_Analyses.emplace_back().m_Name = wxS( "B" );

    PDN_SETTINGS*   project = &a;
    PDN_PANEL_MODEL model( [&]() -> PDN_SETTINGS& { return *project; } );
    BOOST_CHECK( model.Settings().m_Analyses.at( 0 ).m_Name == wxS( "A" ) );

    project = &b;
    BOOST_CHECK( model.Settings().m_Analyses.at( 0 ).m_Name == wxS( "B" ) );
}


BOOST_AUTO_TEST_CASE( GuessVoltageIgnoresLocale )
{
    COMMA_LOCALE locale;

    if( !locale.m_Active )
    {
        BOOST_WARN_MESSAGE( false, "no decimal-comma locale available: skipped" );
        return;
    }

    BOOST_CHECK_CLOSE( PDN_PANEL_MODEL::GuessVoltage( wxS( "+3V3" ) ).value_or( 0.0 ), 3.3, 1e-9 );
    BOOST_CHECK_CLOSE( PDN_PANEL_MODEL::GuessVoltage( wxS( "+3.3V" ) ).value_or( 0.0 ), 3.3, 1e-9 );
}


BOOST_AUTO_TEST_CASE( CsvIgnoresLocale )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    MODEL_FIXTURE          f( *board );
    f.m_Model.SetResult( f.m_Analysis, stripResult( 3.298 ) );

    COMMA_LOCALE locale;

    if( !locale.m_Active )
    {
        BOOST_WARN_MESSAGE( false, "no decimal-comma locale available: skipped" );
        return;
    }

    wxArrayString lines = wxSplit( f.m_Model.ToCsv().Trim(), '\n' );
    BOOST_REQUIRE_EQUAL( lines.size(), 2u );
    BOOST_TEST_MESSAGE( lines[1] );
    BOOST_CHECK_EQUAL( wxSplit( lines[1], ',', '\0' ).size(), 8u );
    BOOST_CHECK( lines[1].Contains( wxS( "3.298" ) ) );
}

BOOST_AUTO_TEST_SUITE_END()
