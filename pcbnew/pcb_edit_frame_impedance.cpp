/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */


/**
 * @file pcb_edit_frame_impedance.cpp
 * kicad-custom impedance profiles: the frame's recompute hooks, the panel and the result cache.
 */

#include <algorithm>

#include <wx/hyperlink.h>
#include <wx/utils.h>

#include <board.h>
#include <drc/drc_engine.h>
#include <pcb_edit_frame.h>
#include <pcbnew_settings.h>
#include <project.h>
#include <project/project_file.h>
#include <tool/tool_manager.h>
#include <router/router_tool.h>
#include <tools/drc_tool.h>
#include <widgets/pcb_impedance_panel.h>
#include <widgets/wx_aui_utils.h>
#include <widgets/wx_infobar.h>


namespace
{

bool hasManagedAutoProfile( PROJECT& aProject )
{
    const IMPEDANCE_PROJECT_DATA& data = aProject.GetProjectFile().m_ImpedanceData;

    return std::any_of( data.Profiles.begin(), data.Profiles.end(),
                        []( const IMPEDANCE_PROFILE_DATA& aProfile ) { return aProfile.Auto; } );
}


void initRules( PCB_EDIT_FRAME& aFrame, TOOL_MANAGER& aToolManager )
{
    try
    {
        aToolManager.GetTool<DRC_TOOL>()->GetDRCEngine()->InitEngine( aFrame.GetDesignRulesPath() );
    }
    catch( PARSE_ERROR& )
    {
        // Reported by the regular rule loads; the minimums fall back to the board's
    }
}

} // namespace


void PCB_EDIT_FRAME::refreshBoardImpedance( bool aForceCacheReset )
{
    m_boardImpedance = std::make_shared<const BOARD_IMPEDANCE>( *GetBoard() );

    // Results depend only on the stackup and the allowances (the fingerprint); a new board
    // restarts the cache anyway
    if( aForceCacheReset || m_impedanceCache.GetFingerprint() != m_boardImpedance->GetFingerprint() )
    {
        std::shared_ptr<const BOARD_IMPEDANCE> impedance = m_boardImpedance;

        m_impedanceCache.Reset( [impedance]( const IMPEDANCE_KEY& aKey ) { return impedance->Analyse( aKey ); },
                                impedance->GetFingerprint() );

        // One UI refresh for a burst of results
        m_impedanceCache.SetReadyCallback(
                [this]()
                {
                    if( m_impedanceRefreshPending.exchange( true ) )
                        return;

                    CallAfter(
                            [this]()
                            {
                                m_impedanceRefreshPending = false;

                                if( m_impedancePanel )
                                    m_impedancePanel->OnImpedanceResults();

                                if( ROUTER_TOOL* router = m_toolManager->GetTool<ROUTER_TOOL>() )
                                    router->RefreshImpedanceMeter();
                            } );
                } );
    }
}


void PCB_EDIT_FRAME::UpdateImpedanceProfiles( bool aReinitRulesFirst )
{
    BOARD* board = GetBoard();

    if( !board )
        return;

    // Projects that don't use the panel: refresh the snapshot only (no rule reload, no recompute)
    const bool managed = board->GetProject() && hasManagedAutoProfile( *board->GetProject() );

    if( managed && aReinitRulesFirst )
        initRules( *this, *m_toolManager );

    refreshBoardImpedance( !aReinitRulesFirst );

    if( managed )
    {
        std::vector<IMPEDANCE_CHANGE> changes;

        {
            wxBusyCursor busy;
            // After Board Setup, re-plan every managed auto profile: minimum widths, custom rules and
            // netclass gaps can change there, and the stackup fingerprint doesn't cover them
            changes = RecomputeImpedanceProfiles( *board, aReinitRulesFirst );
        }

        if( !changes.empty() )
        {
            // The tuning profiles' implicit rules carry the new widths
            initRules( *this, *m_toolManager );
            refreshBoardImpedance( false );
            OnModify();

            m_impedanceChanges.insert( m_impedanceChanges.end(), changes.begin(), changes.end() );

            if( WX_INFOBAR* infobar = GetInfoBar() )
            {
                wxHyperlinkCtrl* button = new wxHyperlinkCtrl( infobar, wxID_ANY, _( "Show" ), wxEmptyString );

                button->Bind( wxEVT_COMMAND_HYPERLINK,
                              [this]( wxHyperlinkEvent& )
                              {
                                  if( !ImpedancePanelShown() )
                                      ToggleImpedancePanel();

                                  GetInfoBar()->Dismiss();
                              } );

                infobar->RemoveAllButtons();
                infobar->AddButton( button );
                infobar->AddCloseButton();
                infobar->ShowMessage( wxString::Format( _( "Impedance profiles were recomputed for the changed "
                                                           "stackup (%d values). See the Impedance panel." ),
                                                        (int) changes.size() ),
                                      wxICON_INFORMATION );
            }
        }
    }

    if( m_impedancePanel )
        m_impedancePanel->OnBoardChanged();
}


void PCB_EDIT_FRAME::ApplyImpedanceProfileEdits()
{
    BOARD* board = GetBoard();

    if( !board )
        return;

    board->SynchronizeTuningProfileProperties();
    initRules( *this, *m_toolManager );
    refreshBoardImpedance( false );
    OnModify();

    m_toolManager->PostEvent( { TC_MESSAGE, TA_MODEL_CHANGE, AS_GLOBAL } );
}


std::shared_ptr<const BOARD_IMPEDANCE> PCB_EDIT_FRAME::GetBoardImpedance() const
{
    return m_boardImpedance;
}


void PCB_EDIT_FRAME::ToggleImpedancePanel()
{
    PCBNEW_SETTINGS* settings = GetPcbNewSettings();
    wxAuiPaneInfo&   pane = m_auimgr.GetPane( ImpedancePanelName() );
    const bool       show = !pane.IsShown();

    if( !show && m_impedancePanel )
        settings->m_AuiPanels.impedance_panel_width = m_impedancePanel->GetSize().x;

    pane.Show( show );

    if( show && settings->m_AuiPanels.impedance_panel_width > 0 )
        SetAuiPaneSize( m_auimgr, pane, settings->m_AuiPanels.impedance_panel_width, -1 );
    else
        m_auimgr.Update();

    if( show && m_impedancePanel )
        m_impedancePanel->OnShowPanel();
}


bool PCB_EDIT_FRAME::ImpedancePanelShown()
{
    return m_auimgr.GetPane( ImpedancePanelName() ).IsShown();
}
