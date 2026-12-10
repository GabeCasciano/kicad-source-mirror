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
 * @file pcb_edit_frame_pdn.cpp
 * kicad-custom PDN IR drop: showing and hiding the IR Drop panel.
 */

#include <pcb_edit_frame.h>
#include <pcbnew_settings.h>
#include <widgets/pdn_panel.h>
#include <widgets/wx_aui_utils.h>


void PCB_EDIT_FRAME::TogglePdnPanel()
{
    PCBNEW_SETTINGS* settings = GetPcbNewSettings();
    wxAuiPaneInfo&   pane = m_auimgr.GetPane( PdnPanelName() );
    const bool       show = !pane.IsShown();

    if( !show && m_pdnPanel )
        settings->m_AuiPanels.pdn_panel_width = m_pdnPanel->GetSize().x;

    pane.Show( show );

    if( show && settings->m_AuiPanels.pdn_panel_width > 0 )
        SetAuiPaneSize( m_auimgr, pane, settings->m_AuiPanels.pdn_panel_width, -1 );
    else
        m_auimgr.Update();

    if( show && m_pdnPanel )
        m_pdnPanel->OnShowPanel();
}


bool PCB_EDIT_FRAME::PdnPanelShown()
{
    return m_auimgr.GetPane( PdnPanelName() ).IsShown();
}
