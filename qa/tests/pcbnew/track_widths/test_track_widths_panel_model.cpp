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
 * @file test_track_widths_panel_model.cpp
 * kicad-custom Track Widths panel: which nets it shows and how they are laid out.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <pcbnew_utils/board_test_utils.h>

#include <board.h>
#include <lset.h>
#include <netinfo.h>
#include <settings/settings_manager.h>
#include <track_widths/track_widths_panel_model.h>


namespace
{

NET_LAYER_WIDTH row( PCB_LAYER_ID aLayer, std::optional<int> aMin, std::optional<int> aOpt,
                     std::optional<int> aMax, const wxString& aSource )
{
    NET_LAYER_WIDTH r;
    r.m_Layer = aLayer;
    r.m_Source = aSource;

    if( aMin )
        r.m_Value.SetMin( *aMin );

    if( aOpt )
        r.m_Value.SetOpt( *aOpt );

    if( aMax )
        r.m_Value.SetMax( *aMax );

    return r;
}


TRACK_WIDTHS_NET net( const wxString& aName, const wxString& aClass, int aOpt )
{
    return { aName, aClass,
             { row( F_Cu, 100, aOpt, std::nullopt, wxS( "netclass 'X'" ) ),
               row( In1_Cu, 100, aOpt, std::nullopt, wxS( "netclass 'X'" ) ),
               row( B_Cu, 100, aOpt, std::nullopt, wxS( "netclass 'X'" ) ) } };
}


TRACK_WIDTHS_VIEW view( const std::vector<TRACK_WIDTHS_NET>& aNets, size_t aTotal,
                        PCB_LAYER_ID aActive = F_Cu )
{
    return BuildTrackWidthsView( aNets, aTotal, aActive,
                                 []( PCB_LAYER_ID aLayer ) { return LSET::Name( aLayer ); },
                                 []( int aValue ) { return wxString::Format( "%d", aValue ); } );
}


struct BOARD_FIXTURE
{
    BOARD_FIXTURE()
    {
        KI_TEST::LoadBoard( m_settingsManager, "track_widths/track_widths", m_board );
    }

    int code( const wxString& aNetName )
    {
        NETINFO_ITEM* item = m_board->FindNet( aNetName );
        BOOST_REQUIRE( item );
        return item->GetNetCode();
    }

    SETTINGS_MANAGER       m_settingsManager;
    std::unique_ptr<BOARD> m_board;
};

} // namespace


BOOST_AUTO_TEST_SUITE( TrackWidthsPanelModel )


BOOST_AUTO_TEST_CASE( HighlightWins )
{
    BOOST_CHECK( TrackWidthsPanelNets( true, { 4, 3 }, { 7 } ) == std::vector<int>( { 3, 4 } ) );
}


BOOST_AUTO_TEST_CASE( HighlightOffFallsBackToSelection )
{
    BOOST_CHECK( TrackWidthsPanelNets( false, { 3 }, { 7 } ) == std::vector<int>( { 7 } ) );
}


BOOST_AUTO_TEST_CASE( SelectionWithTwoNetsShowsNothing )
{
    BOOST_CHECK( TrackWidthsPanelNets( false, {}, { 7, 8 } ).empty() );
}


BOOST_FIXTURE_TEST_CASE( NetZeroAndMissingNetsIgnored, BOARD_FIXTURE )
{
    BOOST_CHECK( TrackWidthsPanelNets( true, { 0 }, {} ).empty() );
    BOOST_CHECK( TrackWidthsPanelNets( true, { 0 }, { 5 } ) == std::vector<int>( { 5 } ) );
    BOOST_CHECK( TrackWidthsPanelNets( false, {}, { 0 } ).empty() );
    BOOST_CHECK( CollectTrackWidthsNets( m_board.get(), { 9999 } ).empty() );
}


BOOST_FIXTURE_TEST_CASE( CollectNamesAndClasses, BOARD_FIXTURE )
{
    std::vector<TRACK_WIDTHS_NET> nets =
            CollectTrackWidthsNets( m_board.get(), { code( wxS( "PWR" ) ), 9999,
                                                     code( wxS( "USB_D+" ) ) } );

    BOOST_REQUIRE_EQUAL( nets.size(), 2 );
    BOOST_CHECK_EQUAL( nets[0].m_NetName, wxS( "PWR" ) );
    BOOST_CHECK_EQUAL( nets[0].m_NetClass, wxS( "Power" ) );
    BOOST_CHECK_EQUAL( nets[0].m_Rows.size(), 4 );
    BOOST_CHECK_EQUAL( nets[1].m_NetName, wxS( "USB_D+" ) );
    BOOST_CHECK_EQUAL( nets[1].m_NetClass, wxS( "USB" ) );
    BOOST_CHECK_EQUAL( nets[1].m_Rows.size(), 4 );
}


BOOST_FIXTURE_TEST_CASE( CollectCapsAtEight, BOARD_FIXTURE )
{
    std::vector<int> codes;

    for( const char* name : { "SIG", "PWR", "USB_D+", "USB_D-", "RF", "NOOPT" } )
        codes.push_back( code( name ) );

    codes.push_back( codes[0] );
    codes.push_back( codes[1] );
    codes.push_back( codes[2] );
    codes.push_back( codes[3] );

    BOOST_CHECK_EQUAL( CollectTrackWidthsNets( m_board.get(), codes ).size(),
                       TRACK_WIDTHS_MAX_NETS );
}


BOOST_AUTO_TEST_CASE( IdenticalNetsMerge )
{
    TRACK_WIDTHS_VIEW v = view( { net( wxS( "USB_D+" ), wxS( "USB" ), 180 ),
                                  net( wxS( "USB_D-" ), wxS( "USB" ), 180 ) }, 2 );

    BOOST_REQUIRE_EQUAL( v.m_Sections.size(), 1 );
    BOOST_CHECK_EQUAL( v.m_Sections[0].m_Nets, wxS( "USB_D+, USB_D-" ) );
    BOOST_CHECK_EQUAL( v.m_Sections[0].m_NetClass, wxS( "USB" ) );
    BOOST_CHECK_EQUAL( v.m_Sections[0].m_Rows.size(), 3 );
    BOOST_CHECK_EQUAL( v.m_MoreNets, 0 );
}


BOOST_AUTO_TEST_CASE( DifferentNetsStack )
{
    TRACK_WIDTHS_VIEW v = view( { net( wxS( "PWR" ), wxS( "Power" ), 500 ),
                                  net( wxS( "SIG" ), wxS( "Default" ), 200 ),
                                  net( wxS( "PWR2" ), wxS( "Power" ), 500 ) }, 3 );

    BOOST_REQUIRE_EQUAL( v.m_Sections.size(), 2 );
    BOOST_CHECK_EQUAL( v.m_Sections[0].m_Nets, wxS( "PWR, PWR2" ) );
    BOOST_CHECK_EQUAL( v.m_Sections[0].m_Rows[0].m_Recommended, wxS( "500" ) );
    BOOST_CHECK_EQUAL( v.m_Sections[1].m_Nets, wxS( "SIG" ) );
    BOOST_CHECK_EQUAL( v.m_Sections[1].m_Rows[0].m_Recommended, wxS( "200" ) );
}


BOOST_AUTO_TEST_CASE( MergedClassesListedOnce )
{
    TRACK_WIDTHS_VIEW v = view( { net( wxS( "A" ), wxS( "Fast" ), 200 ),
                                  net( wxS( "B" ), wxS( "Slow" ), 200 ),
                                  net( wxS( "C" ), wxS( "Fast" ), 200 ) }, 3 );

    BOOST_REQUIRE_EQUAL( v.m_Sections.size(), 1 );
    BOOST_CHECK_EQUAL( v.m_Sections[0].m_NetClass, wxS( "Fast, Slow" ) );
}


BOOST_AUTO_TEST_CASE( MoreNetsCount )
{
    std::vector<TRACK_WIDTHS_NET> nets;

    for( int i = 0; i < 8; ++i )
        nets.push_back( net( wxString::Format( "N%d", i ), wxS( "Default" ), 100 + i ) );

    TRACK_WIDTHS_VIEW v = view( nets, 11 );

    BOOST_CHECK_EQUAL( v.m_Sections.size(), 8 );
    BOOST_CHECK_EQUAL( v.m_MoreNets, 3 );
}


BOOST_AUTO_TEST_CASE( MissingValuesShowDash )
{
    TRACK_WIDTHS_NET n{ wxS( "NOOPT" ), wxS( "Default" ),
                        { row( F_Cu, 250, std::nullopt, std::nullopt, wxS( "rule 'noopt'" ) ) } };

    TRACK_WIDTHS_VIEW v = view( { n }, 1 );

    BOOST_REQUIRE_EQUAL( v.m_Sections.size(), 1 );
    BOOST_REQUIRE_EQUAL( v.m_Sections[0].m_Rows.size(), 1 );

    const TRACK_WIDTHS_ROW& r = v.m_Sections[0].m_Rows[0];

    BOOST_CHECK_EQUAL( r.m_Layer, wxS( "F.Cu" ) );
    BOOST_CHECK_EQUAL( r.m_Recommended, wxS( "—" ) );
    BOOST_CHECK_EQUAL( r.m_Min, wxS( "250" ) );
    BOOST_CHECK_EQUAL( r.m_Max, wxS( "—" ) );
    BOOST_CHECK_EQUAL( r.m_Source, wxS( "rule 'noopt'" ) );
}


BOOST_AUTO_TEST_CASE( ActiveLayerMarked )
{
    TRACK_WIDTHS_VIEW v = view( { net( wxS( "SIG" ), wxS( "Default" ), 200 ) }, 1, In1_Cu );

    int active = 0;

    for( const TRACK_WIDTHS_ROW& r : v.m_Sections[0].m_Rows )
    {
        if( r.m_Active )
        {
            ++active;
            BOOST_CHECK_EQUAL( r.m_Layer, wxS( "In1.Cu" ) );
        }
    }

    BOOST_CHECK_EQUAL( active, 1 );

    TRACK_WIDTHS_VIEW silk = view( { net( wxS( "SIG" ), wxS( "Default" ), 200 ) }, 1, F_SilkS );

    for( const TRACK_WIDTHS_ROW& r : silk.m_Sections[0].m_Rows )
        BOOST_CHECK( !r.m_Active );
}


BOOST_AUTO_TEST_SUITE_END()
