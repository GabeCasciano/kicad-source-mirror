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

#include <tools/impedance_tool.h>

#include <pcb_edit_frame.h>
#include <pcb_track.h>
#include <tool/actions.h>
#include <tool/tool_manager.h>
#include <tools/pcb_actions.h>
#include <tools/pcb_selection_tool.h>
#include <widgets/pcb_impedance_panel.h>


IMPEDANCE_TOOL::IMPEDANCE_TOOL() :
        PCB_TOOL_BASE( "pcbnew.Impedance" )
{
}


std::vector<const PCB_TRACK*> IMPEDANCE_TOOL::SelectedTracks( TOOL_MANAGER* aToolManager )
{
    std::vector<const PCB_TRACK*> tracks;
    PCB_SELECTION_TOOL*           selTool = aToolManager ? aToolManager->GetTool<PCB_SELECTION_TOOL>() : nullptr;

    if( !selTool )
        return tracks;

    for( EDA_ITEM* item : selTool->GetSelection() )
    {
        if( item->Type() == PCB_TRACE_T || item->Type() == PCB_ARC_T )
            tracks.push_back( static_cast<const PCB_TRACK*>( item ) );
    }

    return tracks;
}


int IMPEDANCE_TOOL::UpdateSelection( const TOOL_EVENT& aEvent )
{
    PCB_EDIT_FRAME* editFrame = getEditFrame<PCB_EDIT_FRAME>();

    // Nothing to do (and no analysis to start) while the panel is hidden
    if( !editFrame || !editFrame->ImpedancePanelShown() || !editFrame->GetImpedancePanel() )
        return 0;

    editFrame->GetImpedancePanel()->OnSelectionChanged( SelectedTracks( m_toolMgr ) );
    return 0;
}


int IMPEDANCE_TOOL::TogglePanel( const TOOL_EVENT& aEvent )
{
    if( PCB_EDIT_FRAME* editFrame = getEditFrame<PCB_EDIT_FRAME>() )
        editFrame->ToggleImpedancePanel();

    return 0;
}


void IMPEDANCE_TOOL::setTransitions()
{
    const TOOL_EVENT undoRedoPostEvt = { TC_MESSAGE, TA_UNDO_REDO_POST, AS_GLOBAL };

    Go( &IMPEDANCE_TOOL::UpdateSelection, undoRedoPostEvt );
    Go( &IMPEDANCE_TOOL::UpdateSelection, EVENTS::SelectedEvent );
    Go( &IMPEDANCE_TOOL::UpdateSelection, EVENTS::UnselectedEvent );
    Go( &IMPEDANCE_TOOL::UpdateSelection, EVENTS::ClearedEvent );
    Go( &IMPEDANCE_TOOL::UpdateSelection, EVENTS::SelectedItemsModified );
    Go( &IMPEDANCE_TOOL::TogglePanel, PCB_ACTIONS::showImpedancePanel.MakeEvent() );
}
