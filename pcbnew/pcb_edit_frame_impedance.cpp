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
 * kicad-custom impedance profiles: the frame's recompute hooks.
 */

#include <algorithm>

#include <wx/utils.h>

#include <board.h>
#include <drc/drc_engine.h>
#include <pcb_edit_frame.h>
#include <project.h>
#include <project/project_file.h>
#include <tool/tool_manager.h>
#include <tools/drc_tool.h>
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


void PCB_EDIT_FRAME::UpdateImpedanceProfiles( bool aReinitRulesFirst )
{
    BOARD* board = GetBoard();

    if( !board )
        return;

    // Projects that don't use the panel: refresh the snapshot only (no rule reload, no recompute)
    const bool managed = board->GetProject() && hasManagedAutoProfile( *board->GetProject() );

    if( managed && aReinitRulesFirst )
        initRules( *this, *m_toolManager );

    m_boardImpedance = std::make_shared<const BOARD_IMPEDANCE>( *board );

    if( !managed )
        return;

    std::vector<IMPEDANCE_CHANGE> changes;

    {
        wxBusyCursor busy;
        changes = RecomputeImpedanceProfiles( *board );
    }

    if( changes.empty() )
        return;

    // The tuning profiles' implicit rules carry the new widths
    initRules( *this, *m_toolManager );
    m_boardImpedance = std::make_shared<const BOARD_IMPEDANCE>( *board );
    OnModify();

    m_impedanceChanges.insert( m_impedanceChanges.end(), changes.begin(), changes.end() );

    if( WX_INFOBAR* infobar = GetInfoBar() )
    {
        infobar->RemoveAllButtons();
        infobar->AddCloseButton();
        infobar->ShowMessage( wxString::Format( _( "Impedance profiles were recomputed for the changed stackup "
                                                   "(%d values). See the Impedance panel." ),
                                                (int) changes.size() ),
                              wxICON_INFORMATION );
    }
}


void PCB_EDIT_FRAME::ApplyImpedanceProfileEdits()
{
    BOARD* board = GetBoard();

    if( !board )
        return;

    board->SynchronizeTuningProfileProperties();
    initRules( *this, *m_toolManager );
    m_boardImpedance = std::make_shared<const BOARD_IMPEDANCE>( *board );
    OnModify();

    m_toolManager->PostEvent( { TC_MESSAGE, TA_MODEL_CHANGE, AS_GLOBAL } );
}


std::shared_ptr<const BOARD_IMPEDANCE> PCB_EDIT_FRAME::GetBoardImpedance() const
{
    return m_boardImpedance;
}
