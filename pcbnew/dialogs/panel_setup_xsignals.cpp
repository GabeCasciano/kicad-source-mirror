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

#include <dialogs/panel_setup_xsignals.h>

#include <wx/radiobut.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include <board.h>
#include <confirm.h>
#include <footprint.h>
#include <grid_tricks.h>
#include <netinfo.h>
#include <pad.h>
#include <pcb_edit_frame.h>
#include <project.h>
#include <project/project_file.h>
#include <string_utils.h>
#include <widgets/ui_common.h>
#include <widgets/wx_grid.h>
#include <xsignals/net_chain_builder.h>
#include <xsignals/net_chain_totals.h>
#include <xsignals/xsignals_panel_model.h>


PANEL_SETUP_XSIGNALS::PANEL_SETUP_XSIGNALS( wxWindow* aParent, PCB_EDIT_FRAME* aFrame ) :
        wxPanel( aParent ),
        m_frame( aFrame )
{
    wxBoxSizer* mainSizer = new wxBoxSizer( wxVERTICAL );

    m_readOnlyNotice = new wxStaticText( this, wxID_ANY,
                                         _( "This project's xSignals settings come from a newer "
                                            "version of KiCad.  They are kept as they are and "
                                            "cannot be edited here." ) );
    m_readOnlyNotice->SetForegroundColour( *wxRED );
    mainSizer->Add( m_readOnlyNotice, 0, wxEXPAND | wxALL, 5 );

    wxStaticText* modeLabel = new wxStaticText( this, wxID_ANY,
                                                _( "Chain nets through series parts:" ) );
    mainSizer->Add( modeLabel, 0, wxLEFT | wxRIGHT | wxTOP, 5 );

    m_modeOff = new wxRadioButton( this, wxID_ANY, _( "Off" ), wxDefaultPosition, wxDefaultSize,
                                   wxRB_GROUP );
    m_modeAuto = new wxRadioButton( this, wxID_ANY, _( "Auto: every eligible 2-pad part" ) );
    m_modeMarked = new wxRadioButton( this, wxID_ANY, _( "Only marked parts" ) );

    wxBoxSizer* modeSizer = new wxBoxSizer( wxHORIZONTAL );

    for( wxRadioButton* button : { m_modeOff, m_modeAuto, m_modeMarked } )
    {
        modeSizer->Add( button, 0, wxRIGHT | wxALIGN_CENTER_VERTICAL, 15 );
        button->Bind( wxEVT_RADIOBUTTON, &PANEL_SETUP_XSIGNALS::onModeChanged, this );
    }

    mainSizer->Add( modeSizer, 0, wxALL, 5 );

    // Short lines: a wxStaticText that has to wrap reports the wrong height and widens the dialog.
    wxString help = wxString::Format(
            _( "A series part bridges two nets: two signal pads, or one element of an isolated "
               "resistor array.\n"
               "Footprint field '%s' = force, block or array overrides the mode for one part.\n"
               "Component class '%s' marks a part for 'Only marked parts'.\n"
               "Rule examples:\n"
               "    (rule \"DQ length\" (condition \"A.inNetChain('DQ*')\")\n"
               "        (constraint net_chain_length (min 39.8mm) (max 40.2mm)))\n"
               "    (rule \"Byte lane\" (condition \"A.inNetChain('DQ*')\")\n"
               "        (constraint net_chain_skew (max 0.5mm)))" ),
            XSIGNALS_FIELD, XSIGNALS_COMPONENT_CLASS );

    wxStaticText* helpText = new wxStaticText( this, wxID_ANY, help );
    helpText->SetFont( KIUI::GetInfoFont( this ) );
    mainSizer->Add( helpText, 0, wxEXPAND | wxALL, 5 );

    m_grid = new WX_GRID( this, wxID_ANY );
    m_grid->CreateGrid( 0, COL_COUNT );
    m_grid->SetColLabelValue( COL_CHAIN, _( "Chain" ) );
    m_grid->SetColLabelValue( COL_MEMBERS, _( "Members" ) );
    m_grid->SetColLabelValue( COL_PARTS, _( "Parts" ) );
    m_grid->SetColLabelValue( COL_ENDS, _( "Ends" ) );
    m_grid->SetColLabelValue( COL_PAIR, _( "Pair" ) );
    m_grid->SetColLabelValue( COL_TOTAL, _( "Total" ) );
    m_grid->SetColLabelValue( COL_NOTES, _( "Notes" ) );
    m_grid->SetRowLabelSize( 0 );
    m_grid->EnableDragRowSize( false );

    for( int col : { COL_MEMBERS, COL_PARTS, COL_PAIR, COL_TOTAL, COL_NOTES } )
    {
        wxGridCellAttr* attr = new wxGridCellAttr;
        attr->SetReadOnly();
        m_grid->SetColAttr( col, attr );
    }

    // The grid scrolls; don't let long member lists or notes widen the dialog.
    m_grid->SetMinSize( FromDIP( wxSize( 400, 150 ) ) );

    m_grid->PushEventHandler( new GRID_TRICKS( m_grid ) );
    m_grid->Bind( wxEVT_GRID_CELL_CHANGED, &PANEL_SETUP_XSIGNALS::onCellChanged, this );
    mainSizer->Add( m_grid, 1, wxEXPAND | wxALL, 5 );

    m_boardNotes = new wxStaticText( this, wxID_ANY, wxEmptyString );
    mainSizer->Add( m_boardNotes, 0, wxEXPAND | wxALL, 5 );

    SetSizer( mainSizer );
    Layout();
}


PANEL_SETUP_XSIGNALS::~PANEL_SETUP_XSIGNALS()
{
    m_grid->Unbind( wxEVT_GRID_CELL_CHANGED, &PANEL_SETUP_XSIGNALS::onCellChanged, this );

    // Delete the GRID_TRICKS.
    m_grid->PopEventHandler( true );
}


bool PANEL_SETUP_XSIGNALS::TransferDataToWindow()
{
    loadModel( m_frame->Prj().GetProjectFile().m_XSignals );
    return true;
}


bool PANEL_SETUP_XSIGNALS::TransferDataFromWindow()
{
    if( !m_grid->CommitPendingChanges() )
        return false;

    if( m_readOnly || !m_model )
        return true;

    XSIGNALS_SETTINGS& settings = m_frame->Prj().GetProjectFile().m_XSignals;

    if( !( settings == m_model->Settings() ) )
    {
        settings = m_model->Settings();
        m_frame->GetBoard()->RebuildNetChains();
    }

    return true;
}


void PANEL_SETUP_XSIGNALS::ImportSettingsFrom( const XSIGNALS_SETTINGS& aSettings )
{
    if( !m_grid->CommitPendingChanges( true ) )
        return;

    loadModel( aSettings );
}


void PANEL_SETUP_XSIGNALS::loadModel( const XSIGNALS_SETTINGS& aSettings )
{
    m_model = std::make_unique<XSIGNALS_PANEL_MODEL>( *m_frame->GetBoard(), aSettings );
    m_readOnly = aSettings.IsReadOnly();

    m_readOnlyNotice->Show( m_readOnly );
    m_modeOff->SetValue( aSettings.m_Mode == XSIGNALS_MODE::OFF );
    m_modeAuto->SetValue( aSettings.m_Mode == XSIGNALS_MODE::AUTO );
    m_modeMarked->SetValue( aSettings.m_Mode == XSIGNALS_MODE::MARKED );

    for( wxRadioButton* button : { m_modeOff, m_modeAuto, m_modeMarked } )
        button->Enable( !m_readOnly );

    m_grid->EnableEditing( !m_readOnly );

    fillGrid();
    Layout();
}


void PANEL_SETUP_XSIGNALS::fillGrid()
{
    BOARD*            board = m_frame->GetBoard();
    const NET_CHAINS& chains = m_model->Preview();

    if( m_grid->GetNumberRows() > 0 )
        m_grid->DeleteRows( 0, m_grid->GetNumberRows() );

    m_rowChains.clear();
    m_grid->AppendRows( (int) chains.All().size() );

    auto padName = [&]( const KIID& aPad ) -> wxString
    {
        if( aPad == niluuid )
            return wxEmptyString;

        const PAD* pad = dynamic_cast<const PAD*>( board->ResolveItem( aPad, true ) );

        if( !pad || !pad->GetParentFootprint() )
            return wxEmptyString;

        return pad->GetParentFootprint()->GetReference() + wxS( "." ) + pad->GetNumber();
    };

    int row = 0;

    for( const NET_CHAIN& chain : chains.All() )
    {
        wxString members;
        wxString parts;
        wxString notes;

        for( NETINFO_ITEM* net : chain.members )
            members << ( members.IsEmpty() ? wxS( "" ) : wxS( ", " ) ) << UnescapeString( net->GetNetname() );

        for( const NET_CHAIN_BRIDGE& bridge : chain.bridges )
        {
            if( bridge.footprint )
                parts << ( parts.IsEmpty() ? wxS( "" ) : wxS( ", " ) ) << bridge.footprint->GetReference();
        }

        for( const FOOTPRINT* fp : chain.parallelParts )
            parts << ( parts.IsEmpty() ? wxS( "" ) : wxS( ", " ) ) << fp->GetReference();

        for( const wxString& note : chain.notes )
            notes << ( notes.IsEmpty() ? wxS( "" ) : wxS( "; " ) ) << note;

        wxString ends = padName( chain.terminalA );

        if( wxString endB = padName( chain.terminalB ); !endB.IsEmpty() )
            ends << ( ends.IsEmpty() ? wxS( "" ) : wxS( ", " ) ) << endB;

        std::optional<NET_CHAIN_TOTALS> totals = m_model->Totals( chain );
        wxString                        total = _( "after OK" );

        if( totals )
        {
            total = m_frame->MessageTextFromValue( (double) totals->length );

            if( totals->delay > 0 )
            {
                total << wxS( " / " )
                      << m_frame->MessageTextFromValue( (double) totals->delay, true, EDA_DATA_TYPE::TIME );
            }
        }

        m_grid->SetCellValue( row, COL_CHAIN, chain.name );
        m_grid->SetCellValue( row, COL_MEMBERS, members );
        m_grid->SetCellValue( row, COL_PARTS, parts );
        m_grid->SetCellValue( row, COL_ENDS, ends );
        m_grid->SetCellValue( row, COL_PAIR, chain.coupledChain );
        m_grid->SetCellValue( row, COL_TOTAL, total );
        m_grid->SetCellValue( row, COL_NOTES, notes );

        m_rowChains.push_back( chain.name );
        row++;
    }

    wxString boardNotes;

    for( const wxString& note : chains.Notes() )
        boardNotes << ( boardNotes.IsEmpty() ? wxS( "" ) : wxS( "\n" ) ) << note;

    m_boardNotes->SetLabel( boardNotes );
    m_boardNotes->Wrap( FromDIP( 600 ) );
    m_boardNotes->Show( !boardNotes.IsEmpty() );

    m_grid->AutoSizeColumns( false );
    Layout();
}


void PANEL_SETUP_XSIGNALS::onModeChanged( wxCommandEvent& aEvent )
{
    if( !m_model || m_readOnly )
        return;

    if( !m_grid->CommitPendingChanges( true ) )
        return;

    if( m_modeOff->GetValue() )
        m_model->SetMode( XSIGNALS_MODE::OFF );
    else if( m_modeAuto->GetValue() )
        m_model->SetMode( XSIGNALS_MODE::AUTO );
    else
        m_model->SetMode( XSIGNALS_MODE::MARKED );

    fillGrid();
}


void PANEL_SETUP_XSIGNALS::onCellChanged( wxGridEvent& aEvent )
{
    int row = aEvent.GetRow();
    int col = aEvent.GetCol();

    if( !m_model || row < 0 || row >= (int) m_rowChains.size() )
        return;

    wxString chain = m_rowChains[row];
    wxString value = m_grid->GetCellValue( row, col ).Strip( wxString::both );
    wxString error;
    bool     ok = true;

    if( col == COL_CHAIN )
        ok = m_model->Rename( chain, value, &error );
    else if( col == COL_ENDS )
        ok = m_model->SetEnds( chain, value, &error );

    // Refill after the grid has finished with the edit; a rejected edit shows the old value.
    CallAfter(
            [this, ok, error]()
            {
                fillGrid();

                if( !ok )
                    DisplayErrorMessage( this, error );
            } );
}
