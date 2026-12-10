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
 * kicad-custom xSignals: with xSignals off the net inspector's saved column layout is stock
 * KiCad 10's, so switching between stock 10 and this build never resets it.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <project/board_project_settings.h>
#include <xsignals/xsignals_inspector_columns.h>

#include <vector>

using namespace XSIGNALS_INSPECTOR;


namespace
{
/**
 * A layout stock KiCad 10 saved for a 2-layer board, as a user left it: Netclass moved after
 * Total Length, Via Count hidden, the F.Cu column before Pad Count, sorted by Total Length.
 * Stock numbers: Name 0, Netclass 1, Total 2, Via Count 3, Via 4, Track 5, Die 6, Pad Count 7,
 * F.Cu 8, B.Cu 9.
 */
PANEL_NET_INSPECTOR_SETTINGS StockLayout()
{
    PANEL_NET_INSPECTOR_SETTINGS cfg;
    cfg.col_order = { 0, 2, 1, 3, 4, 5, 6, 8, 7, 9 };
    cfg.col_hidden = { false, false, false, true, false, false, false, false, false, false };
    cfg.col_widths = { 100, 101, 102, 103, 104, 105, 106, 107, 108, 109 };
    cfg.sorting_column = 2;
    return cfg;
}


void CheckSameLayout( const PANEL_NET_INSPECTOR_SETTINGS& aA, const PANEL_NET_INSPECTOR_SETTINGS& aB )
{
    BOOST_CHECK( aA.col_order == aB.col_order );
    BOOST_CHECK( aA.col_hidden == aB.col_hidden );
    BOOST_CHECK( aA.col_widths == aB.col_widths );
    BOOST_CHECK_EQUAL( aA.sorting_column, aB.sorting_column );
}
} // namespace


BOOST_AUTO_TEST_SUITE( XSignalsInspectorColumns )


BOOST_AUTO_TEST_CASE( StockColumnNumbers )
{
    // Stock column s is model column model[s].
    const std::vector<int> model = { 0, 2, 3, 5, 6, 7, 8, 9, 10, 11 };

    for( int stock = 0; stock < (int) model.size(); ++stock )
    {
        BOOST_CHECK_EQUAL( ModelFromSaved( stock, false ), model[stock] );
        BOOST_CHECK_EQUAL( SavedFromModel( model[stock], false ), stock );
        BOOST_CHECK_EQUAL( ModelFromSaved( model[stock], true ), model[stock] );
        BOOST_CHECK_EQUAL( SavedFromModel( model[stock], true ), model[stock] );
    }

    BOOST_CHECK_EQUAL( SavedFromModel( NET_CHAIN_COLUMN, false ), -1 );
    BOOST_CHECK_EQUAL( SavedFromModel( NET_CHAIN_LENGTH_COLUMN, false ), -1 );
    BOOST_CHECK_EQUAL( ModelFromSaved( -1, false ), -1 );
    BOOST_CHECK_EQUAL( SavedFromModel( -1, false ), -1 );

    BOOST_CHECK( IsChainColumn( NET_CHAIN_COLUMN ) );
    BOOST_CHECK( IsChainColumn( NET_CHAIN_LENGTH_COLUMN ) );

    for( int other : { 0, 2, 3, 5, 9, 10 } )
        BOOST_CHECK( !IsChainColumn( other ) );

    BOOST_CHECK_EQUAL( SavedStaticColumns( false ), 8 );
    BOOST_CHECK_EQUAL( SavedStaticColumns( true ), 10 );
}


// What stock KiCad 10 saved stays exactly as it is while xSignals is off.
BOOST_AUTO_TEST_CASE( StockLayoutKeptWhenOff )
{
    PANEL_NET_INSPECTOR_SETTINGS cfg = StockLayout();

    BOOST_CHECK( !ConvertLayout( cfg, false, 2 ) );
    CheckSameLayout( cfg, StockLayout() );
}


// Switching xSignals on keeps the user's layout and adds the chain columns after Name and Total.
BOOST_AUTO_TEST_CASE( StockLayoutGainsChainColumnsWhenOn )
{
    PANEL_NET_INSPECTOR_SETTINGS cfg = StockLayout();

    BOOST_CHECK( ConvertLayout( cfg, true, 2 ) );

    BOOST_CHECK( cfg.col_order == std::vector<int>( { 0, 1, 3, 4, 2, 5, 6, 7, 8, 10, 9, 11 } ) );
    BOOST_CHECK( cfg.col_hidden
                 == std::vector<bool>( { false, false, false, false, false, true, false, false, false, false, false,
                                         false } ) );
    BOOST_CHECK( cfg.col_widths == std::vector<int>( { 100, 0, 101, 0, 102, 103, 104, 105, 106, 107, 108, 109 } ) );
    BOOST_CHECK_EQUAL( cfg.sorting_column, 3 );
}


// ...and switching it off again gives stock's layout back, unchanged.
BOOST_AUTO_TEST_CASE( LayoutRoundTrip )
{
    PANEL_NET_INSPECTOR_SETTINGS cfg = StockLayout();

    BOOST_REQUIRE( ConvertLayout( cfg, true, 2 ) );
    BOOST_CHECK( ConvertLayout( cfg, false, 2 ) );
    CheckSameLayout( cfg, StockLayout() );
}


// Sorted by a chain column when xSignals goes off: no sorting column, as stock's default.
BOOST_AUTO_TEST_CASE( ChainSortColumnDroppedWhenOff )
{
    PANEL_NET_INSPECTOR_SETTINGS cfg;
    cfg.col_order = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
    cfg.col_hidden.assign( 12, false );
    cfg.col_hidden[1] = true;
    cfg.col_widths.assign( 12, 50 );
    cfg.sorting_column = NET_CHAIN_LENGTH_COLUMN;

    BOOST_CHECK( ConvertLayout( cfg, false, 2 ) );

    BOOST_CHECK( cfg.col_order == std::vector<int>( { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9 } ) );
    BOOST_CHECK( cfg.col_hidden == std::vector<bool>( 10, false ) );
    BOOST_CHECK( cfg.col_widths == std::vector<int>( 10, 50 ) );
    BOOST_CHECK_EQUAL( cfg.sorting_column, -1 );
}


// A layout of neither size (another layer count) is left for the inspector's own reset; one
// without widths converts order and visibility and keeps no widths (the inspector's defaults).
BOOST_AUTO_TEST_CASE( OtherSizesLeftAlone )
{
    PANEL_NET_INSPECTOR_SETTINGS cfg = StockLayout();

    BOOST_CHECK( !ConvertLayout( cfg, true, 4 ) );
    BOOST_CHECK( !ConvertLayout( cfg, false, 4 ) );
    CheckSameLayout( cfg, StockLayout() );

    cfg.col_widths.clear();
    BOOST_CHECK( ConvertLayout( cfg, true, 2 ) );
    BOOST_CHECK_EQUAL( cfg.col_order.size(), 12u );
    BOOST_CHECK_EQUAL( cfg.col_hidden.size(), 12u );
    BOOST_CHECK( cfg.col_widths.empty() );
}


BOOST_AUTO_TEST_SUITE_END()
