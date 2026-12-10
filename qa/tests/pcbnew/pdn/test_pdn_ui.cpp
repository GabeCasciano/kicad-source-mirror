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
 * @file test_pdn_ui.cpp
 * kicad-custom PDN IR drop: the editor-side pieces that can be checked without a frame (the
 * panel's settings, the canvas heatmap item).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <algorithm>

#include <base_units.h>
#include <board.h>
#include <layer_ids.h>
#include <pcbnew_settings.h>

#include <pdn/pdn_analysis.h>
#include <pdn/pdn_heatmap_item.h>

#include "pdn_test_utils.h"


BOOST_AUTO_TEST_SUITE( PdnUi )


BOOST_AUTO_TEST_CASE( PdnPanelHiddenByDefault )
{
    PCBNEW_SETTINGS settings;
    BOOST_CHECK( !settings.m_AuiPanels.show_pdn_panel );

    settings.ResetToDefaults();
    BOOST_CHECK( !settings.m_AuiPanels.show_pdn_panel );

    // A real setting, stored under aui.show_pdn_panel
    settings.m_AuiPanels.show_pdn_panel = true;
    settings.Store();
    BOOST_CHECK( settings.Get<bool>( "aui.show_pdn_panel" ).value_or( false ) );
}


BOOST_AUTO_TEST_CASE( HeatmapItemBBox )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    PDN_RESULT             result = PdnRun( *board, PDN_TEST::StripSettings( *board ) );
    BOOST_REQUIRE( result.m_PowerField );

    PDN_HEATMAP_ITEM item;
    item.SetField( result.m_PowerField );
    item.SetLayer( F_Cu );

    const BOX2I  bbox = item.ViewBBox();
    const double tol = pcbIUScale.mmToIU( 0.05 );

    BOOST_CHECK_SMALL( (double) bbox.GetLeft(), tol );
    BOOST_CHECK_SMALL( (double) bbox.GetTop(), tol );
    BOOST_CHECK_SMALL( (double) bbox.GetRight() - pcbIUScale.mmToIU( 52 ), tol );
    BOOST_CHECK_SMALL( (double) bbox.GetBottom() - pcbIUScale.mmToIU( 10 ), tol );

    // The overlay: never cached, so the canvas never recolours it to one colour, and drawn on
    // top of the copper whatever the layer
    BOOST_CHECK( item.ViewGetLayers() == std::vector<int>{ LAYER_GP_OVERLAY } );
}


BOOST_AUTO_TEST_CASE( HeatmapItemFollowsLayer )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    PDN_RESULT             result = PdnRun( *board, PDN_TEST::StripSettings( *board ) );
    BOOST_REQUIRE( result.m_PowerField );

    PDN_HEATMAP_ITEM item;
    item.SetField( result.m_PowerField );
    item.SetLayer( B_Cu );

    BOOST_CHECK_EQUAL( item.DrawnLayer(), B_Cu );
    BOOST_CHECK_EQUAL( result.m_PowerField->Rasterise( B_Cu, PDN_QUANTITY::DROP, 2048 ).m_W, 0 );
    BOOST_CHECK_EQUAL( item.ViewBBox().GetWidth(), 0 );

    item.SetLayer( F_Cu );
    BOOST_CHECK_EQUAL( item.DrawnLayer(), F_Cu );
    BOOST_CHECK_GT( item.ViewBBox().GetWidth(), 0 );
}


BOOST_AUTO_TEST_CASE( HeatmapRunsCoverCopper )
{
    // The map is drawn as rectangles, one per run of equal colour along a raster row
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    PDN_RESULT             result = PdnRun( *board, PDN_TEST::StripSettings( *board ) );
    BOOST_REQUIRE( result.m_PowerField );

    const PDN_RASTER raster = result.m_PowerField->Rasterise( F_Cu, PDN_QUANTITY::DROP, 1024 );
    BOOST_REQUIRE_GT( raster.m_W, 0 );

    const int                 levels = 32;
    const std::vector<PDN_RUN> runs = PdnRasterRuns( raster, levels );

    std::vector<int> covered( (size_t) raster.m_W * raster.m_H, 0 );
    int              worstChannelError = 0;

    for( const PDN_RUN& run : runs )
    {
        BOOST_REQUIRE( run.m_Row >= 0 && run.m_Row < raster.m_H );
        BOOST_REQUIRE( run.m_X0 >= 0 && run.m_X0 <= run.m_X1 && run.m_X1 < raster.m_W );

        for( int x = run.m_X0; x <= run.m_X1; ++x )
        {
            const size_t px = (size_t) run.m_Row * raster.m_W + x;
            covered[px]++;

            for( int c = 0; c < 3; ++c )
                worstChannelError = std::max( worstChannelError,
                                              std::abs( int( raster.m_Rgb[px * 3 + c] ) - int( run.m_Rgb[c] ) ) );
        }
    }

    int opaque = 0;
    int wrong = 0;

    for( size_t px = 0; px < covered.size(); ++px )
    {
        if( raster.m_Alpha[px] > 0 )
            ++opaque;

        if( covered[px] != ( raster.m_Alpha[px] > 0 ? 1 : 0 ) )
            ++wrong;
    }

    BOOST_CHECK_EQUAL( wrong, 0 );

    BOOST_TEST_MESSAGE( runs.size() << " runs for " << opaque << " pixels, worst channel error "
                                    << worstChannelError );
    BOOST_CHECK_GT( opaque, 0 );
    BOOST_CHECK_LE( worstChannelError, 256 / levels );
    BOOST_CHECK_LT( runs.size(), (size_t) opaque / 4 );
}


BOOST_AUTO_TEST_CASE( HeatmapRunsInRows )
{
    // The map draws only the rows inside the viewport: runs come sorted by row
    std::vector<PDN_RUN> runs;

    for( int row = 0; row < 10; ++row )
    {
        runs.push_back( { row, 0, 4, { 1, 2, 3 } } );
        runs.push_back( { row, 6, 9, { 4, 5, 6 } } );
    }

    const auto [first, last] = PdnRunsInRows( runs, 3, 5 );
    BOOST_CHECK_EQUAL( last - first, 6u );

    for( size_t i = first; i < last; ++i )
        BOOST_CHECK( runs[i].m_Row >= 3 && runs[i].m_Row <= 5 );

    const auto [belowFirst, belowLast] = PdnRunsInRows( runs, 20, 30 );
    BOOST_CHECK_EQUAL( belowLast - belowFirst, 0u );

    const auto [aboveFirst, aboveLast] = PdnRunsInRows( runs, -5, 0 );
    BOOST_CHECK_EQUAL( aboveFirst, 0u );
    BOOST_CHECK_EQUAL( aboveLast, 2u );

    // PdnRasterRuns emits rows in order
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    PDN_RESULT             result = PdnRun( *board, PDN_TEST::StripSettings( *board ) );
    BOOST_REQUIRE( result.m_PowerField );

    const std::vector<PDN_RUN> raster =
            PdnRasterRuns( result.m_PowerField->Rasterise( F_Cu, PDN_QUANTITY::DROP, 1024 ), 32 );
    BOOST_CHECK( std::is_sorted( raster.begin(), raster.end(),
                                 []( const PDN_RUN& a, const PDN_RUN& b ) { return a.m_Row < b.m_Row; } ) );
}

BOOST_AUTO_TEST_SUITE_END()
