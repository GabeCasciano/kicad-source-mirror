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

#include <pcbnew_settings.h>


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


BOOST_AUTO_TEST_SUITE_END()
