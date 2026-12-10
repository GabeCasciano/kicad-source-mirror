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

#include <tools/si_tool.h>

#include <board.h>
#include <board_connected_item.h>
#include <dialogs/dialog_si_reflection.h>
#include <netinfo.h>
#include <pcb_edit_frame.h>
#include <tool/tool_manager.h>
#include <tools/pcb_actions.h>
#include <tools/pcb_selection_tool.h>


SI_TOOL::SI_TOOL() :
        PCB_TOOL_BASE( "pcbnew.SiTool" )
{
}


void SI_TOOL::Reset( RESET_REASON aReason )
{
    if( aReason != MODEL_RELOAD && aReason != SHUTDOWN )
        return;

    // The dialog holds pointers into the board
    if( PCB_EDIT_FRAME* frame = getEditFrame<PCB_EDIT_FRAME>() )
    {
        if( wxWindow* dlg = wxWindow::FindWindowByName( DIALOG_SI_REFLECTION::WINDOW_NAME, frame ) )
            dlg->Destroy();
    }
}


wxString SI_TOOL::InitialNet() const
{
    BOARD* board = this->board();

    if( !board )
        return wxEmptyString;

    if( PCB_SELECTION_TOOL* selTool = m_toolMgr->GetTool<PCB_SELECTION_TOOL>() )
    {
        for( EDA_ITEM* item : selTool->GetSelection() )
        {
            if( BOARD_CONNECTED_ITEM* bci = dynamic_cast<BOARD_CONNECTED_ITEM*>( item ) )
            {
                if( bci->GetNetCode() > 0 )
                    return bci->GetNetname();
            }
        }
    }

    for( int code : board->GetHighLightNetCodes() )
    {
        if( NETINFO_ITEM* net = board->FindNet( code ); net && code > 0 )
            return net->GetNetname();
    }

    return wxEmptyString;
}


int SI_TOOL::ShowReflectionAnalysis( const TOOL_EVENT& aEvent )
{
    PCB_EDIT_FRAME* frame = getEditFrame<PCB_EDIT_FRAME>();

    if( !frame )
        return 0;

    wxString net = InitialNet();
    auto*    dlg = dynamic_cast<DIALOG_SI_REFLECTION*>(
            wxWindow::FindWindowByName( DIALOG_SI_REFLECTION::WINDOW_NAME, frame ) );

    if( !dlg )
        dlg = new DIALOG_SI_REFLECTION( frame, net );
    else if( !net.IsEmpty() )
        dlg->SetNet( net );

    dlg->Show( true );
    dlg->Raise();
    return 0;
}


void SI_TOOL::setTransitions()
{
    Go( &SI_TOOL::ShowReflectionAnalysis, PCB_ACTIONS::siReflectionAnalysis.MakeEvent() );
}
