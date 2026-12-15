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
 * @file pcb_edit_frame_track_widths.cpp
 * kicad-custom Track Widths panel: showing and hiding it, and telling it what changed.
 */

#include <pcb_edit_frame.h>
#include <pcbnew_settings.h>
#include <widgets/track_widths_panel.h>
#include <widgets/wx_aui_utils.h>


void PCB_EDIT_FRAME::ToggleTrackWidthsPanel()
{
    PCBNEW_SETTINGS* settings = GetPcbNewSettings();
    wxAuiPaneInfo&   pane = m_auimgr.GetPane( TrackWidthsPanelName() );
    const bool       show = !pane.IsShown();

    if( !show && m_trackWidthsPanel )
        settings->m_AuiPanels.track_widths_panel_height = m_trackWidthsPanel->GetSize().y;

    pane.Show( show );

    if( show && settings->m_AuiPanels.track_widths_panel_height > 0 )
        SetAuiPaneSize( m_auimgr, pane, -1, settings->m_AuiPanels.track_widths_panel_height );
    else
        m_auimgr.Update();

    if( show && m_trackWidthsPanel )
        m_trackWidthsPanel->ScheduleRecompute();   // coalesces with the pane's own show event
}


bool PCB_EDIT_FRAME::TrackWidthsPanelShown()
{
    return m_auimgr.GetPane( TrackWidthsPanelName() ).IsShown();
}


void PCB_EDIT_FRAME::OnHighlightOrSelectionChanged()
{
    if( m_trackWidthsPanel )
        m_trackWidthsPanel->OnNetsMayHaveChanged();
}
