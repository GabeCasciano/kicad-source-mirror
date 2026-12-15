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
 * @file test_net_track_widths.cpp
 * kicad-custom Track Widths panel: the per-layer width rules of a net.
 *
 * Board qa/data/pcbnew/track_widths: 4 copper layers; Default 0.2 mm, Power 0.5 mm (PWR),
 * USB 0.3 mm / diff pair 0.18 mm (USB_D+, USB_D-); custom rules: inner-layer RF 0.15 mm,
 * NOOPT min 0.25 mm only, and 0.09 mm inside the rule area NECK_AREA that covers the board.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <pcbnew_utils/board_test_utils.h>

#include <board.h>
#include <board_design_settings.h>
#include <netinfo.h>
#include <settings/settings_manager.h>
#include <track_widths/net_track_widths.h>


namespace
{

struct TRACK_WIDTHS_FIXTURE
{
    TRACK_WIDTHS_FIXTURE()
    {
        KI_TEST::LoadBoard( m_settingsManager, "track_widths/track_widths", m_board );
    }

    std::vector<NET_LAYER_WIDTH> widths( const wxString& aNetName )
    {
        NETINFO_ITEM* net = m_board->FindNet( aNetName );
        BOOST_REQUIRE_MESSAGE( net, "net " << aNetName << " is on the test board" );
        return ComputeNetTrackWidths( m_board.get(), net->GetNetCode() );
    }

    SETTINGS_MANAGER       m_settingsManager;
    std::unique_ptr<BOARD> m_board;
};


int mm( double aMillimetres )
{
    return pcbIUScale.mmToIU( aMillimetres );
}

} // namespace


BOOST_FIXTURE_TEST_SUITE( TrackWidths, TRACK_WIDTHS_FIXTURE )


BOOST_AUTO_TEST_CASE( NetClassWidthOnEveryLayer )
{
    std::vector<NET_LAYER_WIDTH> rows = widths( wxS( "PWR" ) );

    BOOST_REQUIRE_EQUAL( rows.size(), 4 );
    BOOST_CHECK( rows[0].m_Layer == F_Cu );
    BOOST_CHECK( rows[1].m_Layer == In1_Cu );
    BOOST_CHECK( rows[2].m_Layer == In2_Cu );
    BOOST_CHECK( rows[3].m_Layer == B_Cu );

    for( const NET_LAYER_WIDTH& row : rows )
    {
        BOOST_CHECK( row.m_Value.HasOpt() );
        BOOST_CHECK_EQUAL( row.m_Value.Opt(), mm( 0.5 ) );
        BOOST_CHECK_MESSAGE( row.m_Source.Contains( wxS( "Power" ) ), row.m_Source );
    }
}


BOOST_AUTO_TEST_CASE( DiffPairNetGetsDiffPairWidth )
{
    std::vector<NET_LAYER_WIDTH> rows = widths( wxS( "USB_D+" ) );

    BOOST_REQUIRE_EQUAL( rows.size(), 4 );
    BOOST_CHECK( rows[0].m_Layer == F_Cu );
    BOOST_CHECK_EQUAL( rows[0].m_Value.Opt(), mm( 0.18 ) );
    BOOST_CHECK_MESSAGE( rows[0].m_Source.Contains( wxS( "diff pair" ) ), rows[0].m_Source );
}


BOOST_AUTO_TEST_CASE( LayerRuleOnInnerLayersOnly )
{
    std::vector<NET_LAYER_WIDTH> rows = widths( wxS( "RF" ) );

    BOOST_REQUIRE_EQUAL( rows.size(), 4 );

    for( const NET_LAYER_WIDTH& row : rows )
    {
        if( row.m_Layer == F_Cu || row.m_Layer == B_Cu )
        {
            BOOST_CHECK_EQUAL( row.m_Value.Opt(), mm( 0.2 ) );
        }
        else
        {
            BOOST_CHECK_EQUAL( row.m_Value.Opt(), mm( 0.15 ) );
            BOOST_CHECK_EQUAL( row.m_Value.Min(), mm( 0.1 ) );
            BOOST_CHECK_MESSAGE( row.m_Source.Contains( wxS( "inner_rf" ) ), row.m_Source );
        }
    }
}


// EvalRules layers every matching rule, each overriding only the values it sets: a custom rule
// with just a min keeps the net class's opt.  The panel shows what DRC uses, merge included.
BOOST_AUTO_TEST_CASE( MinOnlyRuleKeepsNetClassOpt )
{
    std::vector<NET_LAYER_WIDTH> rows = widths( wxS( "NOOPT" ) );

    BOOST_REQUIRE_EQUAL( rows.size(), 4 );

    for( const NET_LAYER_WIDTH& row : rows )
    {
        BOOST_CHECK( row.m_Value.HasMin() );
        BOOST_CHECK_EQUAL( row.m_Value.Min(), mm( 0.25 ) );
        BOOST_CHECK( row.m_Value.HasOpt() );
        BOOST_CHECK_EQUAL( row.m_Value.Opt(), mm( 0.2 ) );
        BOOST_CHECK( !row.m_Value.HasMax() );
        BOOST_CHECK_MESSAGE( row.m_Source.Contains( wxS( "noopt" ) ), row.m_Source );
    }
}


BOOST_AUTO_TEST_CASE( RuleAreaRulesDoNotApply )
{
    std::vector<NET_LAYER_WIDTH> rows = widths( wxS( "SIG" ) );

    BOOST_REQUIRE_EQUAL( rows.size(), 4 );

    for( const NET_LAYER_WIDTH& row : rows )
        BOOST_CHECK_EQUAL( row.m_Value.Opt(), mm( 0.2 ) );
}


BOOST_AUTO_TEST_CASE( UnknownNetGivesNothing )
{
    BOOST_CHECK( ComputeNetTrackWidths( m_board.get(), 0 ).empty() );
    BOOST_CHECK( ComputeNetTrackWidths( m_board.get(), -1 ).empty() );
    BOOST_CHECK( ComputeNetTrackWidths( m_board.get(), 9999 ).empty() );
}


BOOST_AUTO_TEST_CASE( NoDrcEngineGivesNothing )
{
    BOARD board;

    BOOST_CHECK( !board.GetDesignSettings().m_DRCEngine );
    BOOST_CHECK( ComputeNetTrackWidths( &board, 1 ).empty() );
    BOOST_CHECK( ComputeNetTrackWidths( nullptr, 1 ).empty() );
}


BOOST_AUTO_TEST_CASE( RepeatableAndDoesNotTouchBoard )
{
    size_t tracksBefore = m_board->Tracks().size();

    std::vector<NET_LAYER_WIDTH> first = widths( wxS( "RF" ) );
    std::vector<NET_LAYER_WIDTH> second = widths( wxS( "RF" ) );

    BOOST_CHECK( first == second );
    BOOST_CHECK_EQUAL( m_board->Tracks().size(), tracksBefore );
}


BOOST_AUTO_TEST_SUITE_END()
