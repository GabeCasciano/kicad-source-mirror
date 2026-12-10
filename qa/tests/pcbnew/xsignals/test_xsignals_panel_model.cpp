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
 * kicad-custom xSignals: the Board Setup ▸ xSignals page model (XSIGNALS_PANEL_MODEL).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include "xsignals_test_board.h"

#include <algorithm>

#include <board.h>
#include <netinfo.h>
#include <xsignals/net_chain_totals.h>
#include <xsignals/xsignals_panel_model.h>


namespace
{
std::vector<wxString> MemberNames( const NET_CHAIN& aChain )
{
    std::vector<wxString> names;

    for( NETINFO_ITEM* net : aChain.members )
        names.push_back( net->GetNetname() );

    std::sort( names.begin(), names.end() );
    return names;
}


/// L2 → R1 → L2_B → R2 → L2_C (U1.1 … U2.1) and M2 → R3 → M2_B (U1.2 … U2.2).
struct PANEL_MODEL_FIXTURE
{
    PANEL_MODEL_FIXTURE()
    {
        m_xs.AddSeriesLine( { wxS( "L2" ), wxS( "L2_B" ), wxS( "L2_C" ) }, 0, { 10, 31 }, 62 );
        m_xs.AddSeriesLine( { wxS( "M2" ), wxS( "M2_B" ) }, 4, { 10 }, 40 );
        m_auto.m_Mode = XSIGNALS_MODE::AUTO;
    }

    XSIGNALS_BOARD    m_xs;
    XSIGNALS_SETTINGS m_auto;
};
} // namespace


BOOST_FIXTURE_TEST_SUITE( XSignalsPanelModel, PANEL_MODEL_FIXTURE )


BOOST_AUTO_TEST_CASE( RenameStoresOverride )
{
    XSIGNALS_PANEL_MODEL model( *m_xs.m_board, m_auto );
    wxString             error;

    BOOST_REQUIRE( model.Preview().Find( wxS( "L2" ) ) );
    BOOST_CHECK( model.Rename( wxS( "L2" ), wxS( "LANE0" ), &error ) );
    BOOST_CHECK( error.IsEmpty() );

    const NET_CHAIN* renamed = model.Preview().Find( wxS( "LANE0" ) );
    BOOST_REQUIRE( renamed );
    BOOST_CHECK( MemberNames( *renamed )
                 == ( std::vector<wxString>{ wxS( "L2" ), wxS( "L2_B" ), wxS( "L2_C" ) } ) );
    BOOST_CHECK( !model.Preview().Find( wxS( "L2" ) ) );

    BOOST_CHECK( model.Settings().m_ChainNames
                 == ( std::map<wxString, wxString>{ { wxS( "L2" ), wxS( "LANE0" ) } } ) );

    // A second rename replaces the key rather than adding one; ends move with the name.
    BOOST_CHECK( model.SetEnds( wxS( "LANE0" ), wxS( "U1.1, U2.1" ), &error ) );
    BOOST_CHECK( model.Rename( wxS( "LANE0" ), wxS( "LANE1" ), &error ) );
    BOOST_CHECK( model.Settings().m_ChainNames
                 == ( std::map<wxString, wxString>{ { wxS( "L2" ), wxS( "LANE1" ) } } ) );
    BOOST_CHECK( model.Settings().m_Terminals.count( wxS( "LANE1" ) ) == 1 );
    BOOST_CHECK( model.Settings().m_Terminals.count( wxS( "LANE0" ) ) == 0 );

    // The board itself is untouched (its project is still Off).
    BOOST_CHECK( m_xs.m_board->GetNetChains().Empty() );
}


BOOST_AUTO_TEST_CASE( RenameRejectsBadNames )
{
    XSIGNALS_PANEL_MODEL model( *m_xs.m_board, m_auto );

    for( const wxString& bad : { wxString( wxS( "" ) ), wxString( wxS( "A B" ) ),
                                 wxString( wxS( "A'B" ) ), wxString( wxS( "M2" ) ) } )
    {
        wxString error;

        BOOST_CHECK_MESSAGE( !model.Rename( wxS( "L2" ), bad, &error ), "accepted '" << bad << "'" );
        BOOST_CHECK_MESSAGE( !error.IsEmpty(), "no error for '" << bad << "'" );
    }

    BOOST_CHECK( model.Settings().m_ChainNames.empty() );
    BOOST_CHECK( model.Preview().Find( wxS( "L2" ) ) );

    wxString error;
    BOOST_CHECK( !model.Rename( wxS( "NOPE" ), wxS( "X" ), &error ) );
    BOOST_CHECK( !error.IsEmpty() );
}


BOOST_AUTO_TEST_CASE( SetEndsParsesPads )
{
    XSIGNALS_PANEL_MODEL model( *m_xs.m_board, m_auto );
    wxString             error;

    BOOST_CHECK( model.SetEnds( wxS( "L2" ), wxS( "U1.1, U2.1" ), &error ) );
    BOOST_CHECK( error.IsEmpty() );
    BOOST_REQUIRE( model.Settings().m_Terminals.count( wxS( "L2" ) ) );
    BOOST_CHECK( model.Settings().m_Terminals.at( wxS( "L2" ) )
                 == std::make_pair( wxString( wxS( "U1.1" ) ), wxString( wxS( "U2.1" ) ) ) );

    error.clear();
    BOOST_CHECK( !model.SetEnds( wxS( "L2" ), wxS( "U1.1" ), &error ) );
    BOOST_CHECK_MESSAGE( error.Contains( wxS( "two pads" ) ), error );

    error.clear();
    BOOST_CHECK( !model.SetEnds( wxS( "L2" ), wxS( "U9.1, U2.1" ), &error ) );
    BOOST_CHECK_MESSAGE( error.Contains( wxS( "U9.1" ) ), error );

    // A pad that exists but is not on the chain's nets.
    error.clear();
    BOOST_CHECK( !model.SetEnds( wxS( "L2" ), wxS( "U1.2, U2.1" ), &error ) );
    BOOST_CHECK_MESSAGE( error.Contains( wxS( "U1.2" ) ), error );

    // Rejected entries leave the stored ends alone; "" clears them.
    BOOST_CHECK( model.Settings().m_Terminals.count( wxS( "L2" ) ) == 1 );
    BOOST_CHECK( model.SetEnds( wxS( "L2" ), wxS( "" ), &error ) );
    BOOST_CHECK( model.Settings().m_Terminals.empty() );
}


BOOST_AUTO_TEST_CASE( ModeChangeRebuildsPreview )
{
    m_xs.AddSeriesLine( { wxS( "N2" ), wxS( "N2_B" ) }, 8, { 10 }, 40 );

    // Only the L2 line keeps its parts; the others become plain 2-pad parts with a "block" field.
    for( const wxString& ref : { wxS( "R3" ), wxS( "R4" ) } )
        XSIGNALS_BOARD::SetField( m_xs.Fp( ref ), wxS( "xSignal" ), wxS( "block" ) );

    XSIGNALS_SETTINGS    off;
    XSIGNALS_PANEL_MODEL model( *m_xs.m_board, off );

    BOOST_CHECK( model.Preview().All().empty() );

    model.SetMode( XSIGNALS_MODE::AUTO );
    BOOST_CHECK_EQUAL( model.Preview().All().size(), 1 );
    BOOST_CHECK( model.Settings().m_Mode == XSIGNALS_MODE::AUTO );

    model.SetMode( XSIGNALS_MODE::OFF );
    BOOST_CHECK( model.Preview().All().empty() );
    BOOST_CHECK( m_xs.m_board->GetNetChains().Empty() );
}


// A total is shown only for a chain the board already has as previewed (its ends and bridges
// are what the totals read); a changed chain shows its total after OK.
BOOST_AUTO_TEST_CASE( TotalsOnlyForChainsTheBoardHas )
{
    {
        XSIGNALS_PANEL_MODEL model( *m_xs.m_board, m_auto );   // the board is still Off
        BOOST_REQUIRE( model.Preview().Find( wxS( "L2" ) ) );
        BOOST_CHECK( !model.Totals( *model.Preview().Find( wxS( "L2" ) ) ) );
    }

    m_xs.SetMode( XSIGNALS_MODE::AUTO );

    XSIGNALS_PANEL_MODEL model( *m_xs.m_board, m_xs.Settings() );
    const NET_CHAIN*     l2 = model.Preview().Find( wxS( "L2" ) );
    BOOST_REQUIRE( l2 );

    std::optional<NET_CHAIN_TOTALS> totals = model.Totals( *l2 );
    BOOST_REQUIRE( totals );
    BOOST_CHECK_EQUAL( totals->length, ComputeNetChainTotals( *m_xs.m_board, m_xs.Chain( wxS( "L2" ) ) ).length );

    wxString error;
    BOOST_REQUIRE( model.SetEnds( wxS( "L2" ), wxS( "U1.1, R1.1" ), &error ) );
    BOOST_CHECK( !model.Totals( *model.Preview().Find( wxS( "L2" ) ) ) );

    BOOST_REQUIRE( model.SetEnds( wxS( "L2" ), wxS( "" ), &error ) );
    BOOST_REQUIRE( model.Rename( wxS( "L2" ), wxS( "LANE0" ), &error ) );
    BOOST_CHECK( !model.Totals( *model.Preview().Find( wxS( "LANE0" ) ) ) );
}


BOOST_AUTO_TEST_SUITE_END()
