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

#include <widgets/grid_angle_panel.h>

#include <board.h>
#include <board_design_settings.h>
#include <confirm.h>
#include <dialogs/dialog_text_entry.h>
#include <gal/graphics_abstraction_layer.h>
#include <grid_angle/grid_angle_panel_model.h>
#include <origin_transforms.h>
#include <pcb_draw_panel_gal.h>
#include <pcb_edit_frame.h>
#include <project.h>
#include <project/project_file.h>
#include <tool/tool_manager.h>
#include <tools/pcb_actions.h>
#include <tools/pcb_control.h>

#include <wx/button.h>
#include <wx/listctrl.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>


namespace
{
enum COLUMNS
{
    COL_MARK = 0,
    COL_NAME,
    COL_ANGLE,
    COL_ORIGIN
};
} // namespace


GRID_ANGLE_PANEL::GRID_ANGLE_PANEL( wxWindow* aParent, PCB_EDIT_FRAME* aFrame ) :
        wxPanel( aParent ),
        m_frame( aFrame ),
        m_syncing( false )
{
    m_model = std::make_unique<GRID_ANGLE_PANEL_MODEL>(
            [this]() -> std::vector<GRID_ANGLE_PRESET>&
            {
                return m_frame->Prj().GetProjectFile().m_GridAnglePresets;
            } );

    wxBoxSizer* mainSizer = new wxBoxSizer( wxVERTICAL );

    m_nowText = new wxStaticText( this, wxID_ANY, wxEmptyString );
    mainSizer->Add( m_nowText, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 5 ) );

    wxBoxSizer* angleSizer = new wxBoxSizer( wxHORIZONTAL );
    angleSizer->Add( new wxStaticText( this, wxID_ANY, _( "Angle:" ) ), 0,
                     wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );

    m_angleCtrl = new wxTextCtrl( this, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                  FromDIP( wxSize( 70, -1 ) ), wxTE_PROCESS_ENTER );
    m_angleCtrl->SetToolTip( _( "Type an angle and press Enter to rotate the grid to it" ) );
    angleSizer->Add( m_angleCtrl, 0, wxALIGN_CENTER_VERTICAL );
    angleSizer->Add( new wxStaticText( this, wxID_ANY, wxString::FromUTF8( "°" ) ), 0,
                     wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 2 ) );
    angleSizer->AddStretchSpacer();

    m_alignButton = new wxButton( this, wxID_ANY, _( "Align to Footprint" ) );
    m_alignButton->SetToolTip( _( "Move the grid origin to the selected footprint and rotate the "
                                  "grid to its orientation" ) );
    angleSizer->Add( m_alignButton, 0, wxALIGN_CENTER_VERTICAL );
    mainSizer->Add( angleSizer, 0, wxEXPAND | wxALL, FromDIP( 5 ) );

    m_list = new wxListCtrl( this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                             wxLC_REPORT | wxLC_SINGLE_SEL );
    m_list->SetToolTip( _( "Click to set the grid angle and origin; double-click to rename" ) );
    m_list->AppendColumn( wxEmptyString, wxLIST_FORMAT_CENTER, FromDIP( COLUMN_WIDTHS[COL_MARK] ) );
    m_list->AppendColumn( _( "Name" ), wxLIST_FORMAT_LEFT, FromDIP( COLUMN_WIDTHS[COL_NAME] ) );
    m_list->AppendColumn( _( "Angle" ), wxLIST_FORMAT_RIGHT, FromDIP( COLUMN_WIDTHS[COL_ANGLE] ) );
    m_list->AppendColumn( _( "Origin" ), wxLIST_FORMAT_LEFT, FromDIP( COLUMN_WIDTHS[COL_ORIGIN] ) );
    mainSizer->Add( m_list, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP( 5 ) );

    wxBoxSizer* buttonSizer = new wxBoxSizer( wxHORIZONTAL );
    m_saveButton = new wxButton( this, wxID_ANY, _( "Save Current" ) );
    m_saveButton->SetToolTip( _( "Save the current grid angle and origin" ) );
    m_deleteButton = new wxButton( this, wxID_ANY, _( "Delete" ) );
    m_resetButton = new wxButton( this, wxID_ANY, _( "Reset Angle" ) );
    m_resetButton->SetToolTip( _( "Return the grid to the board axes (the origin stays)" ) );
    buttonSizer->Add( m_saveButton, 0, wxRIGHT, FromDIP( 4 ) );
    buttonSizer->Add( m_deleteButton, 0, wxRIGHT, FromDIP( 4 ) );
    buttonSizer->AddStretchSpacer();
    buttonSizer->Add( m_resetButton, 0 );
    mainSizer->Add( buttonSizer, 0, wxEXPAND | wxALL, FromDIP( 5 ) );

    SetSizer( mainSizer );

    m_angleCtrl->Bind( wxEVT_TEXT_ENTER, &GRID_ANGLE_PANEL::onAngleEnter, this );
    m_alignButton->Bind( wxEVT_BUTTON, &GRID_ANGLE_PANEL::onAlign, this );
    m_saveButton->Bind( wxEVT_BUTTON, &GRID_ANGLE_PANEL::onSave, this );
    m_deleteButton->Bind( wxEVT_BUTTON, &GRID_ANGLE_PANEL::onDelete, this );
    m_resetButton->Bind( wxEVT_BUTTON, &GRID_ANGLE_PANEL::onReset, this );
    m_list->Bind( wxEVT_LIST_ITEM_SELECTED, &GRID_ANGLE_PANEL::onItemSelected, this );
    m_list->Bind( wxEVT_LIST_ITEM_ACTIVATED, &GRID_ANGLE_PANEL::onItemActivated, this );

    updateButtons();
}


GRID_ANGLE_PANEL::~GRID_ANGLE_PANEL() = default;


double GRID_ANGLE_PANEL::currentAngleDeg() const
{
    return m_frame->GetCanvas()->GetGAL()->GetGridRotation().AsDegrees();
}


VECTOR2I GRID_ANGLE_PANEL::currentOrigin() const
{
    return m_frame->GetDesignSettings().GetGridOrigin();
}


wxString GRID_ANGLE_PANEL::formatOrigin( const VECTOR2I& aOrigin ) const
{
    VECTOR2I shown = m_frame->GetOriginTransforms().ToDisplayAbs( aOrigin );

    return wxString::Format( wxS( "(%s, %s)" ), m_frame->MessageTextFromValue( shown.x, false ),
                             m_frame->MessageTextFromValue( shown.y ) );
}


int GRID_ANGLE_PANEL::selectedRow() const
{
    return static_cast<int>( m_list->GetNextItem( -1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED ) );
}


void GRID_ANGLE_PANEL::SyncFromFrame()
{
    // Called from the frame's constructor path and on every board / project load
    if( !m_frame->GetBoard() || !m_frame->GetCanvas() || !m_frame->GetCanvas()->GetGAL() )
        return;

    m_syncing = true;

    const double   angle = currentAngleDeg();
    const VECTOR2I origin = currentOrigin();
    const int      rows = m_model->RowCount();
    const int      match = m_model->MatchRow( angle, origin );

    m_nowText->SetLabel( wxString::Format( _( "Now: %s   origin %s" ), FormatGridAngle( angle ),
                                           formatOrigin( origin ) ) );

    if( !m_angleCtrl->HasFocus() )
        m_angleCtrl->ChangeValue( wxString::Format( wxS( "%g" ), NormalizeGridAngleDeg( angle ) ) );

    // Rows are refilled in place when the count is unchanged, so a click being handled never
    // sees its row disappear
    if( m_list->GetItemCount() != rows )
    {
        m_list->DeleteAllItems();

        for( int row = 0; row < rows; ++row )
            m_list->InsertItem( row, wxEmptyString );
    }

    for( int row = 0; row < rows; ++row )
    {
        GRID_ANGLE_PRESET preset = m_model->Row( row );

        m_list->SetItem( row, COL_MARK, row == match ? wxString::FromUTF8( "▶" ) : wxString() );
        m_list->SetItem( row, COL_NAME, preset.m_Name );
        m_list->SetItem( row, COL_ANGLE, FormatGridAngle( preset.m_AngleDeg ) );
        m_list->SetItem( row, COL_ORIGIN, formatOrigin( preset.m_Origin ) );
    }

    // The selection follows the current frame, so clicking any other row applies it
    for( int row = 0; row < rows; ++row )
    {
        long state = row == match ? wxLIST_STATE_SELECTED : 0;

        if( ( m_list->GetItemState( row, wxLIST_STATE_SELECTED ) & wxLIST_STATE_SELECTED ) != state )
            m_list->SetItemState( row, state, wxLIST_STATE_SELECTED );
    }

    m_syncing = false;
    updateButtons();
}


void GRID_ANGLE_PANEL::updateButtons()
{
    m_deleteButton->Enable( selectedRow() >= 1 );
}


void GRID_ANGLE_PANEL::applyRow( int aRow )
{
    // Clicking the frame already shown (GTK sends a click on the selected row again) changes
    // nothing, so it must not leave an undo step or mark the board modified
    if( aRow < 0 || aRow >= m_model->RowCount()
        || m_model->RowMatches( aRow, currentAngleDeg(), currentOrigin() ) )
    {
        return;
    }

    PCB_CONTROL* control = m_frame->GetToolManager()->GetTool<PCB_CONTROL>();

    if( !control )
        return;

    GRID_ANGLE_PRESET preset = m_model->Row( aRow );
    control->ApplyGridFrame( EDA_ANGLE( preset.m_AngleDeg, DEGREES_T ), preset.m_Origin );
}


void GRID_ANGLE_PANEL::afterListEdit()
{
    // The entries live in the project file, saved with the board: mark the board modified, but
    // not through OnModify(), which would also mark every zone fill out of date
    m_frame->GetScreen()->SetContentModified();
    m_frame->UpdateTitle();
    SyncFromFrame();
}


void GRID_ANGLE_PANEL::onAngleEnter( wxCommandEvent& aEvent )
{
    wxString              text = m_angleCtrl->GetValue();
    std::optional<double> degrees = ParseGridAngle( text );

    if( !degrees )
    {
        DisplayErrorMessage( m_frame, wxString::Format( _( "'%s' is not an angle." ),
                                                        text.Trim( true ).Trim( false ) ) );
        return;
    }

    PCB_CONTROL::DoSetGridRotation( m_frame->GetCanvas()->GetView(), m_frame,
                                    EDA_ANGLE( *degrees, DEGREES_T ) );
}


void GRID_ANGLE_PANEL::onAlign( wxCommandEvent& aEvent )
{
    m_frame->GetToolManager()->RunAction( PCB_ACTIONS::gridAlignToFootprint );
}


void GRID_ANGLE_PANEL::onSave( wxCommandEvent& aEvent )
{
    m_model->SaveCurrent( currentAngleDeg(), currentOrigin() );
    afterListEdit();    // the saved row matches the current frame, so it is marked and selected
}


void GRID_ANGLE_PANEL::onDelete( wxCommandEvent& aEvent )
{
    if( m_model->Delete( selectedRow() ) )
        afterListEdit();
}


void GRID_ANGLE_PANEL::onReset( wxCommandEvent& aEvent )
{
    m_frame->GetToolManager()->RunAction( PCB_ACTIONS::gridResetAngle );
}


void GRID_ANGLE_PANEL::onItemSelected( wxListEvent& aEvent )
{
    updateButtons();

    if( m_syncing )
        return;

    // After the event: applying refills the list
    int row = static_cast<int>( aEvent.GetIndex() );
    CallAfter( [this, row]() { applyRow( row ); } );
}


void GRID_ANGLE_PANEL::onItemActivated( wxListEvent& aEvent )
{
    int row = static_cast<int>( aEvent.GetIndex() );

    if( GRID_ANGLE_PANEL_MODEL::IsBuiltIn( row ) || row >= m_model->RowCount() )
        return;

    WX_TEXT_ENTRY_DIALOG dlg( m_frame, _( "Name:" ), _( "Rename Grid Angle" ),
                              m_model->Row( row ).m_Name );

    if( dlg.ShowModal() == wxID_OK && m_model->Rename( row, dlg.GetValue() ) )
        afterListEdit();
}
