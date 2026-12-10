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
 * @file test_grid_angle_panel_model.cpp
 * kicad-custom Grid Angle panel: the saved-angle list without windows (built-in Board axes row,
 * save, rename, delete, which row is current).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <grid_angle/grid_angle_panel_model.h>
#include <pcbnew_settings.h>
#include <widgets/grid_angle_panel.h>

#include <numeric>


namespace
{
const VECTOR2I A( 102500000, 48000000 );
const VECTOR2I B( 157500000, 48000000 );


struct GRID_ANGLE_MODEL_FIXTURE
{
    GRID_ANGLE_MODEL_FIXTURE() :
            model( [this]() -> std::vector<GRID_ANGLE_PRESET>& { return presets; } )
    {
    }

    std::vector<GRID_ANGLE_PRESET> presets;
    GRID_ANGLE_PANEL_MODEL         model;
};
} // namespace


BOOST_FIXTURE_TEST_SUITE( GridAnglePanelModel, GRID_ANGLE_MODEL_FIXTURE )


BOOST_AUTO_TEST_CASE( BuiltInRowIsBoardAxes )
{
    BOOST_CHECK_EQUAL( model.RowCount(), 1 );

    GRID_ANGLE_PRESET row = model.Row( 0 );
    BOOST_CHECK_EQUAL( row.m_Name, wxS( "Board axes" ) );
    BOOST_CHECK_EQUAL( row.m_AngleDeg, 0.0 );
    BOOST_CHECK_EQUAL( row.m_Origin, VECTOR2I( 0, 0 ) );

    BOOST_CHECK( GRID_ANGLE_PANEL_MODEL::IsBuiltIn( 0 ) );
    BOOST_CHECK( !GRID_ANGLE_PANEL_MODEL::IsBuiltIn( 1 ) );
}


BOOST_AUTO_TEST_CASE( SaveCurrentNamesByAngle )
{
    BOOST_CHECK_EQUAL( model.SaveCurrent( 21.0, A ), 1 );
    BOOST_CHECK_EQUAL( presets.size(), 1 );
    BOOST_CHECK_EQUAL( model.Row( 1 ).m_Name, wxString::FromUTF8( "21°" ) );
    BOOST_CHECK_EQUAL( model.Row( 1 ).m_Origin, A );

    BOOST_CHECK_EQUAL( model.SaveCurrent( 200.0, B ), 2 );
    BOOST_CHECK_CLOSE( model.Row( 2 ).m_AngleDeg, -160.0, 1e-9 );
    BOOST_CHECK_EQUAL( model.RowCount(), 3 );
}


BOOST_AUTO_TEST_CASE( SaveDuplicateReturnsExistingRow )
{
    BOOST_CHECK_EQUAL( model.SaveCurrent( 21.0, A ), 1 );
    BOOST_CHECK_EQUAL( model.SaveCurrent( 21.0, A ), 1 );
    BOOST_CHECK_EQUAL( presets.size(), 1 );

    // The board axes are already a row
    BOOST_CHECK_EQUAL( model.SaveCurrent( 0.0, VECTOR2I( 0, 0 ) ), 0 );
    BOOST_CHECK_EQUAL( presets.size(), 1 );

    // Same frame, another way of writing the angle
    BOOST_CHECK_EQUAL( model.SaveCurrent( 381.0, A ), 1 );
    BOOST_CHECK_EQUAL( presets.size(), 1 );
}


BOOST_AUTO_TEST_CASE( RenameRejectsBuiltInAndBlank )
{
    model.SaveCurrent( 21.0, A );

    BOOST_CHECK( model.Rename( 1, wxS( "  Left arm " ) ) );
    BOOST_CHECK_EQUAL( model.Row( 1 ).m_Name, wxS( "Left arm" ) );

    BOOST_CHECK( !model.Rename( 1, wxS( "   " ) ) );
    BOOST_CHECK_EQUAL( model.Row( 1 ).m_Name, wxS( "Left arm" ) );

    BOOST_CHECK( !model.Rename( 0, wxS( "x" ) ) );
    BOOST_CHECK_EQUAL( model.Row( 0 ).m_Name, wxS( "Board axes" ) );

    BOOST_CHECK( !model.Rename( 5, wxS( "x" ) ) );
    BOOST_CHECK( !model.Rename( -1, wxS( "x" ) ) );
}


BOOST_AUTO_TEST_CASE( DeleteKeepsOtherRowsAndShiftsMatch )
{
    model.SaveCurrent( 21.0, A );
    model.SaveCurrent( -21.0, B );

    BOOST_CHECK( !model.Delete( 0 ) );
    BOOST_CHECK( !model.Delete( 3 ) );
    BOOST_CHECK( !model.Delete( -1 ) );
    BOOST_CHECK_EQUAL( model.RowCount(), 3 );

    BOOST_CHECK( model.Delete( 1 ) );
    BOOST_CHECK_EQUAL( model.RowCount(), 2 );
    BOOST_CHECK_EQUAL( model.MatchRow( -21.0, B ), 1 );
    BOOST_CHECK_EQUAL( model.MatchRow( 21.0, A ), -1 );
}


BOOST_AUTO_TEST_CASE( MatchRowNormalises )
{
    model.SaveCurrent( 21.0, A );
    model.SaveCurrent( -21.0, B );

    BOOST_CHECK_EQUAL( model.MatchRow( 21.0, A ), 1 );
    BOOST_CHECK_EQUAL( model.MatchRow( 339.0, B ), 2 );
    BOOST_CHECK_EQUAL( model.MatchRow( 21.0, B ), -1 );
    BOOST_CHECK_EQUAL( model.MatchRow( 0.0, VECTOR2I( 0, 0 ) ), 0 );
    BOOST_CHECK_EQUAL( model.MatchRow( 21.0000001, A ), 1 );
    BOOST_CHECK_EQUAL( model.MatchRow( 21.001, A ), -1 );
}


BOOST_AUTO_TEST_CASE( RowMatchesTheCurrentFrame )
{
    // Clicking the row of the frame already shown must not apply it again (an empty undo step
    // and a modified board), even when a hand-edited file holds the same frame twice
    model.SaveCurrent( 21.0, A );
    presets.push_back( { wxS( "Copy" ), 21.0, A } );

    BOOST_CHECK( model.RowMatches( 1, 21.0, A ) );
    BOOST_CHECK( model.RowMatches( 2, 381.0, A ) );
    BOOST_CHECK( !model.RowMatches( 1, -21.0, A ) );
    BOOST_CHECK( !model.RowMatches( 1, 21.0, B ) );
    BOOST_CHECK( model.RowMatches( 0, 360.0, VECTOR2I( 0, 0 ) ) );
    BOOST_CHECK( !model.RowMatches( 3, 21.0, A ) );
    BOOST_CHECK( !model.RowMatches( -1, 21.0, A ) );
}


BOOST_AUTO_TEST_CASE( ColumnsFitTheDefaultPane )
{
    // At the pane's default width the Origin column is not cut off behind a scrollbar
    const auto& widths = GRID_ANGLE_PANEL::COLUMN_WIDTHS;
    int         total = std::accumulate( widths.begin(), widths.end(), 0 );

    BOOST_CHECK_LE( total + GRID_ANGLE_PANEL::LIST_CHROME, GRID_ANGLE_PANEL::PANE_WIDTH );
}


BOOST_AUTO_TEST_CASE( PanelHiddenByDefault )
{
    PCBNEW_SETTINGS settings;
    BOOST_CHECK( !settings.m_AuiPanels.show_grid_angle_panel );

    settings.ResetToDefaults();
    BOOST_CHECK( !settings.m_AuiPanels.show_grid_angle_panel );
    BOOST_CHECK_EQUAL( settings.m_AuiPanels.grid_angle_panel_height, -1 );

    // A real setting, stored under aui.show_grid_angle_panel
    settings.m_AuiPanels.show_grid_angle_panel = true;
    settings.Store();
    BOOST_CHECK( settings.Get<bool>( "aui.show_grid_angle_panel" ).value_or( false ) );
}


BOOST_AUTO_TEST_SUITE_END()
