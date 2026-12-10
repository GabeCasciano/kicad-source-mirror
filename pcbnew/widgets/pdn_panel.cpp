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
 * @file pdn_panel.cpp
 * kicad-custom PDN IR drop: the dockable IR Drop panel.
 */

#include <widgets/pdn_panel.h>

#include <algorithm>
#include <map>

#include <wx/button.h>
#include <wx/choice.h>
#include <wx/choicdlg.h>
#include <wx/dcclient.h>
#include <wx/ffile.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/gauge.h>
#include <wx/notebook.h>
#include <wx/sizer.h>
#include <wx/slider.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>
#include <wx/wrapsizer.h>

#include <board_commit.h>
#include <confirm.h>
#include <footprint.h>
#include <netinfo.h>
#include <pad.h>
#include <zone.h>
#include <pcb_edit_frame.h>
#include <project.h>
#include <project/project_file.h>
#include <tool/actions.h>
#include <tool/tool_manager.h>
#include <tools/pcb_selection_tool.h>
#include <widgets/net_selector.h>
#include <widgets/wx_grid.h>

#include <pcb_draw_panel_gal.h>
#include <thread_pool.h>
#include <view/view.h>
#include <view/view_controls.h>
#include <widgets/wx_progress_reporters.h>

#include <pdn/pdn_analysis.h>
#include <pdn/pdn_board_model.h>
#include <pdn/pdn_heatmap_item.h>
#include <pdn/pdn_panel_model.h>


namespace
{

/// The via table lists the busiest this many
constexpr size_t MAX_VIA_ROWS = 500;


/// The leading number of aText ("1.2", "1,2 A", "3.3V"); false if there is none
bool parseNumber( const wxString& aText, double* aValue )
{
    wxString text = aText;
    text.Trim( true ).Trim( false );
    text.Replace( wxS( "," ), wxS( "." ) );

    size_t end = 0;

    while( end < text.length() && wxString( wxS( "+-.0123456789eE" ) ).Find( text[end] ) != wxNOT_FOUND )
        ++end;

    return end > 0 && text.Left( end ).ToCDouble( aValue );
}


wxString number( double aValue )
{
    return wxString::FromCDouble( aValue, -1 );
}


wxString padsText( const std::vector<wxString>& aPads )
{
    if( aPads.empty() )
        return _( "all" );

    wxString text;

    for( const wxString& pad : aPads )
        text += ( text.IsEmpty() ? wxString() : wxString( wxS( ", " ) ) ) + pad;

    return text;
}


std::vector<wxString> parsePads( const wxString& aText )
{
    std::vector<wxString> pads;
    wxString              text = aText;
    text.Trim( true ).Trim( false );

    if( text.IsEmpty() || text.IsSameAs( _( "all" ), false ) || text == wxS( "*" ) )
        return pads;

    text.Replace( wxS( "," ), wxS( " " ) );

    for( const wxString& token : wxSplit( text, ' ' ) )
    {
        if( !token.IsEmpty() && std::find( pads.begin(), pads.end(), token ) == pads.end() )
            pads.push_back( token );
    }

    return pads;
}


WX_GRID* makeGrid( wxWindow* aParent, const std::vector<wxString>& aLabels )
{
    WX_GRID* grid = new WX_GRID( aParent, wxID_ANY );
    grid->CreateGrid( 0, (int) aLabels.size() );
    grid->SetRowLabelSize( 0 );
    grid->SetSelectionMode( wxGrid::wxGridSelectRows );
    grid->SetUseNativeColLabels();
    grid->EnsureColLabelsVisible();

    for( int col = 0; col < (int) aLabels.size(); ++col )
        grid->SetColLabelValue( col, aLabels[col] );

    wxGridCellAttr* readOnly = new wxGridCellAttr;
    readOnly->SetReadOnly();
    grid->SetColAttr( 0, readOnly );
    return grid;
}

} // namespace


struct PDN_PANEL::JOB
{
    int                 m_Analysis = -1;
    PDN_PREPARED        m_Prepared;
    PDN_RESULT          m_Result;
    std::atomic<bool>   m_Cancel = false;
    std::atomic<bool>   m_Done = false;
    std::atomic<double> m_Progress = 0.0;
};


PDN_PANEL::PDN_PANEL( wxWindow* aParent, PCB_EDIT_FRAME* aFrame ) :
        wxPanel( aParent ),
        m_frame( aFrame )
{
    buildControls();
    updateEnabled();
}


PDN_PANEL::~PDN_PANEL()
{
    // The frame calls ClearResults() while its canvas and board still exist; by now they may
    // not, so only stop the worker
    m_timer.Stop();
    cancelJob( true );
}


void PDN_PANEL::buildControls()
{
    wxBoxSizer* mainSizer = new wxBoxSizer( wxVERTICAL );
    const int   gap = FromDIP( 4 );

    auto exactButton = [&]( wxWindow* aParent, const wxString& aLabel )
    {
        return new wxButton( aParent, wxID_ANY, aLabel, wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT );
    };

    // Analysis and its buttons
    wxBoxSizer* analysisSizer = new wxBoxSizer( wxHORIZONTAL );
    analysisSizer->Add( new wxStaticText( this, wxID_ANY, _( "Analysis:" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT,
                        gap );
    m_analysisChoice = new wxChoice( this, wxID_ANY );
    analysisSizer->Add( m_analysisChoice, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, gap );
    m_addAnalysis = exactButton( this, wxS( "+" ) );
    m_addAnalysis->SetToolTip( _( "Add an analysis" ) );
    m_removeAnalysis = exactButton( this, wxString::FromUTF8( "−" ) );
    m_removeAnalysis->SetToolTip( _( "Remove this analysis" ) );
    m_renameAnalysis = exactButton( this, _( "Rename" ) );
    analysisSizer->Add( m_addAnalysis, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, gap );
    analysisSizer->Add( m_removeAnalysis, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, gap );
    analysisSizer->Add( m_renameAnalysis, 0, wxALIGN_CENTER_VERTICAL );
    mainSizer->Add( analysisSizer, 0, wxEXPAND | wxALL, gap );

    m_readOnlyNote = new wxStaticText( this, wxID_ANY, _( "Saved by a newer kicad-custom; read-only" ) );
    m_readOnlyNote->Hide();
    mainSizer->Add( m_readOnlyNote, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, gap );

    // Run, cancel and progress
    wxBoxSizer* runSizer = new wxBoxSizer( wxHORIZONTAL );
    m_run = new wxButton( this, wxID_ANY, _( "Run" ) );
    m_run->SetToolTip( _( "Mesh the net's copper and solve for the DC voltage drop" ) );
    m_cancel = new wxButton( this, wxID_ANY, _( "Cancel" ) );
    m_gauge = new wxGauge( this, wxID_ANY, 1000, wxDefaultPosition, FromDIP( wxSize( -1, 12 ) ) );
    runSizer->Add( m_run, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, gap );
    runSizer->Add( m_cancel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, gap );
    runSizer->Add( m_gauge, 1, wxALIGN_CENTER_VERTICAL );
    mainSizer->Add( runSizer, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, gap );

    // "Out of date" bar
    m_staleBar = new wxPanel( this, wxID_ANY );
    m_staleBar->SetBackgroundColour( wxColour( 255, 191, 0 ) );
    wxBoxSizer*   staleSizer = new wxBoxSizer( wxHORIZONTAL );
    wxStaticText* staleText = new wxStaticText( m_staleBar, wxID_ANY,
                                                wxString::FromUTF8( "Results out of date — Run again" ) );
    staleText->SetForegroundColour( *wxBLACK );
    staleSizer->Add( staleText, 1, wxALL, gap );
    m_staleBar->SetSizer( staleSizer );
    m_staleBar->Hide();
    mainSizer->Add( m_staleBar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, gap );

    m_book = new wxNotebook( this, wxID_ANY );
    mainSizer->Add( m_book, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, gap );

    // ---- Setup page
    wxPanel*    setup = new wxPanel( m_book );
    wxBoxSizer* setupSizer = new wxBoxSizer( wxVERTICAL );

    wxFlexGridSizer* netSizer = new wxFlexGridSizer( 2, gap, gap );
    netSizer->AddGrowableCol( 1 );
    netSizer->Add( new wxStaticText( setup, wxID_ANY, _( "Net:" ) ), 0, wxALIGN_CENTER_VERTICAL );
    m_netSelector = new NET_SELECTOR( setup, wxID_ANY );
    netSizer->Add( m_netSelector, 1, wxEXPAND );
    netSizer->Add( new wxStaticText( setup, wxID_ANY, _( "Return net:" ) ), 0, wxALIGN_CENTER_VERTICAL );
    m_returnSelector = new NET_SELECTOR( setup, wxID_ANY );
    m_returnSelector->SetToolTip( _( "The ground the current returns through; <no net> = an ideal return" ) );
    netSizer->Add( m_returnSelector, 1, wxEXPAND );
    setupSizer->Add( netSizer, 0, wxEXPAND | wxALL, gap );

    // Physics and mesh.  A wrap sizer keeps each label, field and unit together and flows them
    // onto a second row when the pane is narrow.
    wxWrapSizer* settingsSizer = new wxWrapSizer( wxHORIZONTAL );

    auto field = [&]( const wxString& aLabel, const wxString& aUnits, const wxString& aTip, int aWidth )
    {
        wxBoxSizer* group = new wxBoxSizer( wxHORIZONTAL );
        group->Add( new wxStaticText( setup, wxID_ANY, aLabel ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 2 );
        wxTextCtrl* ctrl = new wxTextCtrl( setup, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                           FromDIP( wxSize( aWidth, -1 ) ), wxTE_PROCESS_ENTER );
        ctrl->SetToolTip( aTip );
        group->Add( ctrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 2 );
        group->Add( new wxStaticText( setup, wxID_ANY, aUnits ), 0, wxALIGN_CENTER_VERTICAL );
        settingsSizer->Add( group, 0, wxRIGHT | wxBOTTOM, gap );
        ctrl->Bind( wxEVT_TEXT_ENTER, [this]( wxCommandEvent& ) { onSettingChanged(); } );
        ctrl->Bind( wxEVT_KILL_FOCUS,
                    [this]( wxFocusEvent& aEvent )
                    {
                        onSettingChanged();
                        aEvent.Skip();
                    } );
        return ctrl;
    };

    m_temperature = field( _( "T" ), wxString::FromUTF8( "°C" ), _( "Copper temperature" ), 40 );
    m_resistivity = field( wxString::FromUTF8( "ρ" ), wxString::FromUTF8( "Ω·m" ),
                           _( "Copper resistivity at 20 °C" ), 70 );
    m_plating = field( _( "Plating" ), _( "mm" ), _( "Via and hole plating thickness (empty = the board's)" ), 45 );
    m_plating->SetHint( _( "board" ) );
    m_mesh = field( _( "Mesh" ), _( "mm" ), _( "Largest mesh edge" ), 40 );
    setupSizer->Add( settingsSizer, 0, wxEXPAND | wxLEFT | wxRIGHT, gap );

    // Sources and sinks
    setupSizer->Add( new wxStaticText( setup, wxID_ANY, _( "Sources" ) ), 0, wxLEFT | wxRIGHT, gap );
    m_sources = makeGrid( setup, { _( "Part" ), _( "Pads" ), _( "V" ) } );
    setupSizer->Add( m_sources, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, gap );

    setupSizer->Add( new wxStaticText( setup, wxID_ANY, _( "Sinks" ) ), 0, wxLEFT | wxRIGHT, gap );
    m_sinks = makeGrid( setup, { _( "Part" ), _( "Pads" ), _( "A" ), _( "Min V" ) } );
    setupSizer->Add( m_sinks, 2, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, gap );

    wxBoxSizer* partButtons = new wxBoxSizer( wxHORIZONTAL );
    m_addSource = exactButton( setup, _( "+ Source" ) );
    m_addSource->SetToolTip( _( "Add the selected footprints or pads as sources" ) );
    m_addSink = exactButton( setup, _( "+ Sink" ) );
    m_addSink->SetToolTip( _( "Add the selected footprints or pads as sinks" ) );
    m_removeParts = exactButton( setup, _( "Remove" ) );
    m_removeParts->SetToolTip( _( "Remove the selected rows" ) );
    partButtons->Add( m_addSource, 0, wxRIGHT, gap );
    partButtons->Add( m_addSink, 0, wxRIGHT, gap );
    partButtons->Add( m_removeParts, 0 );
    setupSizer->Add( partButtons, 0, wxLEFT | wxRIGHT | wxBOTTOM, gap );

    setup->SetSizer( setupSizer );
    m_book->AddPage( setup, _( "Setup" ) );

    // ---- Results page
    wxPanel*    results = new wxPanel( m_book );
    wxBoxSizer* resultsSizer = new wxBoxSizer( wxVERTICAL );

    wxWrapSizer* displaySizer = new wxWrapSizer( wxHORIZONTAL );

    auto labelled = [&]( const wxString& aLabel, wxWindow* aCtrl )
    {
        wxBoxSizer* group = new wxBoxSizer( wxHORIZONTAL );
        group->Add( new wxStaticText( results, wxID_ANY, aLabel ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 2 );
        group->Add( aCtrl, 0, wxALIGN_CENTER_VERTICAL );
        displaySizer->Add( group, 0, wxRIGHT | wxBOTTOM, gap );
    };

    m_quantityChoice = new wxChoice( results, wxID_ANY );
    m_quantityChoice->Append( _( "Drop" ) );
    m_quantityChoice->Append( _( "|J|" ) );
    m_quantityChoice->Append( _( "Off" ) );
    m_quantityChoice->SetSelection( 0 );
    m_quantityChoice->SetToolTip( _( "Map the voltage drop or the current density over the copper, or nothing" ) );
    labelled( _( "Show" ), m_quantityChoice );

    m_netChoice = new wxChoice( results, wxID_ANY );
    m_netChoice->Append( _( "Power" ) );
    m_netChoice->Append( _( "Return" ) );
    m_netChoice->SetSelection( 0 );
    labelled( _( "Net" ), m_netChoice );

    m_layerChoice = new wxChoice( results, wxID_ANY );
    labelled( _( "Layer" ), m_layerChoice );

    m_opacity = new wxSlider( results, wxID_ANY, 70, 0, 100, wxDefaultPosition, FromDIP( wxSize( 90, -1 ) ) );
    m_opacity->SetToolTip( _( "Opacity of the map" ) );
    labelled( _( "Opacity" ), m_opacity );
    resultsSizer->Add( displaySizer, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, gap );

    // Colour bar with its range
    m_colourBar = new wxPanel( results, wxID_ANY, wxDefaultPosition, FromDIP( wxSize( -1, 12 ) ) );
    m_colourBar->Bind( wxEVT_PAINT,
                       [this]( wxPaintEvent& )
                       {
                           wxPaintDC dc( m_colourBar );
                           const wxSize size = m_colourBar->GetClientSize();

                           for( int x = 0; x < size.x; ++x )
                           {
                               const auto rgb = PdnColormap( size.x > 1 ? double( x ) / ( size.x - 1 ) : 0.0 );
                               dc.SetPen( wxPen( wxColour( rgb[0], rgb[1], rgb[2] ) ) );
                               dc.DrawLine( x, 0, x, size.y );
                           }
                       } );
    m_colourBar->Bind( wxEVT_SIZE,
                       [this]( wxSizeEvent& aEvent )
                       {
                           m_colourBar->Refresh();
                           aEvent.Skip();
                       } );
    resultsSizer->Add( m_colourBar, 0, wxEXPAND | wxLEFT | wxRIGHT, gap );

    wxBoxSizer* rangeSizer = new wxBoxSizer( wxHORIZONTAL );
    m_rangeMin = new wxStaticText( results, wxID_ANY, wxEmptyString );
    m_rangeMax = new wxStaticText( results, wxID_ANY, wxEmptyString );
    rangeSizer->Add( m_rangeMin, 0 );
    rangeSizer->AddStretchSpacer();
    rangeSizer->Add( m_rangeMax, 0 );
    resultsSizer->Add( rangeSizer, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, gap );

    m_cursorText = new wxStaticText( results, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                                     wxST_NO_AUTORESIZE );
    resultsSizer->Add( m_cursorText, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, gap );

    // Tables
    m_resultsBook = new wxNotebook( results, wxID_ANY );

    // The verdict and the drop first: the pane is narrow
    m_sinkResults = makeGrid( m_resultsBook, { _( "Part" ), _( "Status" ), _( "V" ), _( "Drop" ), _( "Drop %" ),
                                               _( "Min V" ), _( "Current" ), _( "Worst pad" ), _( "Pads" ) } );
    m_sourceResults = makeGrid( m_resultsBook, { _( "Part" ), _( "V" ), _( "Current" ) } );
    m_viaResults = makeGrid( m_resultsBook, { _( "Item" ), _( "X (mm)" ), _( "Y (mm)" ), _( "Current" ) } );

    for( WX_GRID* grid : { m_sinkResults, m_sourceResults, m_viaResults } )
    {
        grid->EnableEditing( false );
        grid->Bind( wxEVT_GRID_SELECT_CELL, &PDN_PANEL::onResultRowSelected, this );
    }

    m_summary = new wxTextCtrl( m_resultsBook, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                                wxTE_MULTILINE | wxTE_READONLY | wxTE_DONTWRAP );

    m_resultsBook->AddPage( m_sinkResults, _( "Sinks" ) );
    m_resultsBook->AddPage( m_sourceResults, _( "Sources" ) );
    m_resultsBook->AddPage( m_viaResults, _( "Vias" ) );
    m_resultsBook->AddPage( m_summary, _( "Summary" ) );
    resultsSizer->Add( m_resultsBook, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, gap );

    m_exportCsv = exactButton( results, _( "Export CSV..." ) );
    resultsSizer->Add( m_exportCsv, 0, wxLEFT | wxRIGHT | wxBOTTOM, gap );

    results->SetSizer( resultsSizer );
    m_book->AddPage( results, _( "Results" ) );

    SetSizer( mainSizer );

    m_analysisChoice->Bind( wxEVT_CHOICE, &PDN_PANEL::onAnalysisChoice, this );
    m_addAnalysis->Bind( wxEVT_BUTTON, &PDN_PANEL::onAddAnalysis, this );
    m_removeAnalysis->Bind( wxEVT_BUTTON, &PDN_PANEL::onRemoveAnalysis, this );
    m_renameAnalysis->Bind( wxEVT_BUTTON, &PDN_PANEL::onRenameAnalysis, this );
    m_netSelector->Bind( FILTERED_ITEM_SELECTED, &PDN_PANEL::onNetChanged, this );
    m_returnSelector->Bind( FILTERED_ITEM_SELECTED, &PDN_PANEL::onNetChanged, this );
    m_sources->Bind( wxEVT_GRID_CELL_CHANGED, &PDN_PANEL::onGridChanged, this );
    m_sinks->Bind( wxEVT_GRID_CELL_CHANGED, &PDN_PANEL::onGridChanged, this );
    m_addSource->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { addFromSelection( PDN_ROLE::SOURCE ); } );
    m_addSink->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { addFromSelection( PDN_ROLE::SINK ); } );
    m_removeParts->Bind( wxEVT_BUTTON, &PDN_PANEL::onRemoveParts, this );

    m_run->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { onRun(); } );
    m_cancel->Bind( wxEVT_BUTTON,
                    [this]( wxCommandEvent& )
                    {
                        cancelJob( false );
                        m_cancel->Disable();
                    } );
    m_exportCsv->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { onExportCsv(); } );
    m_quantityChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& ) { updateHeatmap(); } );
    m_netChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& ) { updateHeatmap(); } );
    m_layerChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& ) { updateHeatmap(); } );
    m_opacity->Bind( wxEVT_SLIDER, [this]( wxCommandEvent& ) { updateHeatmap(); } );
    m_timer.Bind( wxEVT_TIMER, &PDN_PANEL::onTimer, this );

    // Closing the pane (its X, the View menu, a layout change) takes the map off the canvas;
    // showing it again brings the map back
    Bind( wxEVT_SHOW,
          [this]( wxShowEvent& aEvent )
          {
              aEvent.Skip();

              if( !aEvent.IsShown() )
              {
                  removeHeatmap();
                  return;
              }

              updateHeatmap();

              if( m_model && m_model->Result() && !m_timer.IsRunning() )
                  m_timer.Start( 100 );
          } );
}


void PDN_PANEL::OnBoardChanged()
{
    ClearResults();

    m_model.reset();

    BOARD* board = m_frame->GetBoard();

    // Read through the frame on every use: a project switch frees the old settings before the
    // new board arrives here, and a run may finish in between
    m_model = std::make_unique<PDN_PANEL_MODEL>(
            [this]() -> PDN_SETTINGS& { return m_frame->Prj().GetProjectFile().m_PdnSettings; } );
    showResults();

    if( board )
    {
        board->AddListener( this );
        m_netSelector->SetNetInfo( &board->GetNetInfo() );
        m_returnSelector->SetNetInfo( &board->GetNetInfo() );
    }

    m_analysis = m_model->Settings().m_Analyses.empty() ? -1 : 0;
    rebuildAnalysisChoice();
    showAnalysis();
}


void PDN_PANEL::OnShowPanel()
{
    if( !m_model )
        OnBoardChanged();
}


void PDN_PANEL::OnActiveLayerChanged()
{
    if( m_heatmap && m_layerChoice->GetSelection() <= 0 )
        updateHeatmap();
}


void PDN_PANEL::ClearResults()
{
    // Called from the frame's destructor too: touch neither the controls nor the settings
    cancelJob( true );
    removeHeatmap();

    if( m_model )
        m_model->ClearResult();
}


PDN_ANALYSIS_SETTINGS* PDN_PANEL::current()
{
    if( !m_model || m_analysis < 0 || m_analysis >= (int) m_model->Settings().m_Analyses.size() )
        return nullptr;

    return &m_model->Settings().m_Analyses[m_analysis];
}


bool PDN_PANEL::readOnly() const
{
    return m_model && m_model->Settings().IsReadOnly();
}


void PDN_PANEL::rebuildAnalysisChoice()
{
    m_analysisChoice->Clear();

    if( m_model )
    {
        for( const PDN_ANALYSIS_SETTINGS& analysis : m_model->Settings().m_Analyses )
            m_analysisChoice->Append( analysis.m_Name.IsEmpty() ? analysis.m_Net : analysis.m_Name );
    }

    if( m_analysis >= 0 && m_analysis < (int) m_analysisChoice->GetCount() )
        m_analysisChoice->SetSelection( m_analysis );
}


void PDN_PANEL::showAnalysis()
{
    m_updating = true;

    PDN_ANALYSIS_SETTINGS* analysis = current();

    if( analysis )
    {
        m_netSelector->SetSelectedNet( analysis->m_Net );

        if( analysis->m_ReturnNet.IsEmpty() )
            m_returnSelector->SetSelectedNetcode( 0 );
        else
            m_returnSelector->SetSelectedNet( analysis->m_ReturnNet );

        m_temperature->ChangeValue( number( analysis->m_TemperatureC ) );
        m_resistivity->ChangeValue( wxString::Format( wxS( "%.4g" ), analysis->m_ResistivityOhmM ) );
        m_plating->ChangeValue( analysis->m_PlatingMm > 0.0 ? number( analysis->m_PlatingMm ) : wxString() );
        m_mesh->ChangeValue( number( analysis->m_MeshMaxEdgeMm ) );
    }
    else
    {
        m_netSelector->SetSelectedNetcode( 0 );
        m_returnSelector->SetSelectedNetcode( 0 );

        for( wxTextCtrl* ctrl : { m_temperature, m_resistivity, m_plating, m_mesh } )
            ctrl->ChangeValue( wxEmptyString );
    }

    fillGrids();
    m_updating = false;
    updateEnabled();
}


void PDN_PANEL::fillGrids()
{
    PDN_ANALYSIS_SETTINGS* analysis = current();

    auto resize = [&]( WX_GRID* aGrid, size_t aRows )
    {
        if( aGrid->GetNumberRows() > 0 )
            aGrid->DeleteRows( 0, aGrid->GetNumberRows() );

        if( aRows > 0 )
            aGrid->AppendRows( (int) aRows );
    };

    resize( m_sources, analysis ? analysis->m_Sources.size() : 0 );
    resize( m_sinks, analysis ? analysis->m_Sinks.size() : 0 );

    if( !analysis )
        return;

    for( size_t i = 0; i < analysis->m_Sources.size(); ++i )
    {
        const PDN_PART_SETTINGS& part = analysis->m_Sources[i];
        m_sources->SetCellValue( (int) i, SRC_PART, part.m_Ref );
        m_sources->SetCellValue( (int) i, SRC_PADS, padsText( part.m_Pads ) );
        m_sources->SetCellValue( (int) i, SRC_VOLTS, number( part.m_Value ) );
    }

    for( size_t i = 0; i < analysis->m_Sinks.size(); ++i )
    {
        const PDN_PART_SETTINGS& part = analysis->m_Sinks[i];
        m_sinks->SetCellValue( (int) i, SNK_PART, part.m_Ref );
        m_sinks->SetCellValue( (int) i, SNK_PADS, padsText( part.m_Pads ) );
        m_sinks->SetCellValue( (int) i, SNK_AMPS, number( part.m_Value ) );
        m_sinks->SetCellValue( (int) i, SNK_MIN_VOLTS, part.m_MinVolts ? number( *part.m_MinVolts ) : wxString() );
    }

    m_sources->AutoSizeColumns( false );
    m_sinks->AutoSizeColumns( false );
}


void PDN_PANEL::updateEnabled()
{
    const bool haveModel = m_model != nullptr;
    const bool editable = haveModel && !readOnly();
    const bool haveAnalysis = current() != nullptr;

    m_readOnlyNote->Show( readOnly() );
    m_analysisChoice->Enable( haveModel );
    m_addAnalysis->Enable( editable );
    m_removeAnalysis->Enable( editable && haveAnalysis );
    m_renameAnalysis->Enable( editable && haveAnalysis );
    m_netSelector->Enable( editable && haveAnalysis );
    m_returnSelector->Enable( editable && haveAnalysis );

    for( wxTextCtrl* ctrl : { m_temperature, m_resistivity, m_plating, m_mesh } )
        ctrl->Enable( editable && haveAnalysis );

    m_sources->EnableEditing( editable && haveAnalysis );
    m_sinks->EnableEditing( editable && haveAnalysis );
    m_addSource->Enable( editable );
    m_addSink->Enable( editable );
    m_removeParts->Enable( editable && haveAnalysis );

    const bool running = m_job != nullptr;
    const bool haveResult = m_model && m_model->Result();
    m_run->Enable( haveAnalysis && !running );
    m_cancel->Enable( running );
    m_exportCsv->Enable( haveResult && !running );
    m_staleBar->Show( m_model && m_model->IsStale() );
    Layout();
}


void PDN_PANEL::afterEdit()
{
    if( m_model )
        m_model->NoteSetupChange( m_analysis );

    // The setup lives in the project file, saved with the board: mark the board modified, but
    // not through OnModify(), which would also mark every zone fill out of date
    m_frame->GetScreen()->SetContentModified();
    m_frame->UpdateTitle();
    updateEnabled();
}


void PDN_PANEL::OnBoardModified()
{
    BOARD* board = m_frame->GetBoard();

    if( !m_model || !board )
        return;

    const bool wasStale = m_model->IsStale();
    m_model->NoteBoardModified( *board );

    if( m_model->IsStale() != wasStale )
        updateEnabled();
}


void PDN_PANEL::addFromSelection( PDN_ROLE aRole )
{
    BOARD*              board = m_frame->GetBoard();
    PCB_SELECTION_TOOL* selTool = m_frame->GetToolManager()->GetTool<PCB_SELECTION_TOOL>();

    if( !board || !selTool || !m_model || readOnly() )
        return;

    std::vector<BOARD_ITEM*> items;

    for( EDA_ITEM* item : selTool->GetSelection() )
    {
        if( item->Type() == PCB_FOOTPRINT_T || item->Type() == PCB_PAD_T )
            items.push_back( static_cast<BOARD_ITEM*>( item ) );
    }

    if( items.empty() )
    {
        DisplayError( this, _( "Select the footprints or pads to add first." ) );
        return;
    }

    // No analysis yet: one for the selection's supply net (a pad's net, else a footprint pad
    // whose net name holds a voltage, else its first non-ground net)
    if( !current() )
    {
        wxString net;

        for( BOARD_ITEM* item : items )
        {
            if( item->Type() == PCB_PAD_T && static_cast<PAD*>( item )->GetNetCode() > 0 )
            {
                net = static_cast<PAD*>( item )->GetNetname();
                break;
            }
        }

        for( BOARD_ITEM* item : items )
        {
            if( !net.IsEmpty() || item->Type() != PCB_FOOTPRINT_T )
                continue;

            wxString fallback;

            for( PAD* pad : static_cast<FOOTPRINT*>( item )->Pads() )
            {
                if( pad->GetNetCode() <= 0 )
                    continue;

                if( PDN_PANEL_MODEL::GuessVoltage( pad->GetNetname() ) )
                {
                    net = pad->GetNetname();
                    break;
                }

                if( fallback.IsEmpty() && !pad->GetNetname().Upper().Contains( wxS( "GND" ) ) )
                    fallback = pad->GetNetname();
            }

            if( net.IsEmpty() )
                net = fallback;
        }

        if( net.IsEmpty() )
        {
            DisplayError( this, _( "Add an analysis (+) for the net first." ) );
            return;
        }

        m_analysis = m_model->AddAnalysis( *board, net );
        rebuildAnalysisChoice();
        showAnalysis();
    }

    wxString   error;
    const bool ok = m_model->AddFromSelection( m_analysis, aRole, items, *board, &error );

    fillGrids();
    afterEdit();

    if( !ok && !error.IsEmpty() )
        DisplayError( this, error );
}


void PDN_PANEL::onAnalysisChoice( wxCommandEvent& aEvent )
{
    m_analysis = m_analysisChoice->GetSelection();
    showAnalysis();
}


void PDN_PANEL::onAddAnalysis( wxCommandEvent& aEvent )
{
    BOARD* board = m_frame->GetBoard();

    if( !board || !m_model || readOnly() )
        return;

    wxArrayString nets;
    int           guess = -1;

    for( NETINFO_ITEM* net : board->GetNetInfo() )
    {
        if( net->GetNetCode() > 0 && !net->GetNetname().IsEmpty() )
            nets.Add( net->GetNetname() );
    }

    nets.Sort();

    for( size_t i = 0; i < nets.size() && guess < 0; ++i )
    {
        if( PDN_PANEL_MODEL::GuessVoltage( nets[i] ) )
            guess = (int) i;
    }

    if( nets.empty() )
    {
        DisplayError( this, _( "The board has no nets." ) );
        return;
    }

    wxSingleChoiceDialog dlg( this, _( "Net to analyse:" ), _( "New IR-Drop Analysis" ), nets );

    if( guess >= 0 )
        dlg.SetSelection( guess );

    if( dlg.ShowModal() != wxID_OK )
        return;

    m_analysis = m_model->AddAnalysis( *board, dlg.GetStringSelection() );
    rebuildAnalysisChoice();
    showAnalysis();
    afterEdit();
}


void PDN_PANEL::onRemoveAnalysis( wxCommandEvent& aEvent )
{
    PDN_ANALYSIS_SETTINGS* analysis = current();

    if( !analysis || readOnly() )
        return;

    if( !IsOK( this, wxString::Format( _( "Remove the analysis '%s'?" ), analysis->m_Name ) ) )
        return;

    if( m_model->ResultAnalysis() == m_analysis )
        ClearResults();

    std::vector<PDN_ANALYSIS_SETTINGS>& analyses = m_model->Settings().m_Analyses;
    analyses.erase( analyses.begin() + m_analysis );
    m_analysis = std::min( m_analysis, (int) analyses.size() - 1 );
    rebuildAnalysisChoice();
    showAnalysis();
    afterEdit();
}


void PDN_PANEL::onRenameAnalysis( wxCommandEvent& aEvent )
{
    PDN_ANALYSIS_SETTINGS* analysis = current();

    if( !analysis || readOnly() )
        return;

    wxTextEntryDialog dlg( this, _( "Name:" ), _( "Rename Analysis" ), analysis->m_Name );

    if( dlg.ShowModal() != wxID_OK || dlg.GetValue().Trim().IsEmpty() )
        return;

    analysis->m_Name = dlg.GetValue().Trim();
    rebuildAnalysisChoice();
    afterEdit();
}


void PDN_PANEL::onNetChanged( wxCommandEvent& aEvent )
{
    PDN_ANALYSIS_SETTINGS* analysis = current();

    if( m_updating || !analysis || readOnly() )
        return;

    if( m_netSelector->GetSelectedNetcode() > 0 )
        analysis->m_Net = m_netSelector->GetSelectedNetname();

    analysis->m_ReturnNet = m_returnSelector->GetSelectedNetcode() > 0 ? m_returnSelector->GetSelectedNetname()
                                                                       : wxString();
    afterEdit();
}


void PDN_PANEL::onSettingChanged()
{
    PDN_ANALYSIS_SETTINGS* analysis = current();

    if( m_updating || !analysis || readOnly() )
        return;

    PDN_ANALYSIS_SETTINGS before = *analysis;
    double                value = 0.0;

    if( parseNumber( m_temperature->GetValue(), &value ) && value > -273.15 )
        analysis->m_TemperatureC = value;

    if( parseNumber( m_resistivity->GetValue(), &value ) && value > 0.0 )
        analysis->m_ResistivityOhmM = value;

    if( m_plating->GetValue().Trim().IsEmpty() )
        analysis->m_PlatingMm = 0.0;
    else if( parseNumber( m_plating->GetValue(), &value ) && value >= 0.0 )
        analysis->m_PlatingMm = value;

    if( parseNumber( m_mesh->GetValue(), &value ) && value > 0.0 )
        analysis->m_MeshMaxEdgeMm = value;

    if( !( *analysis == before ) )
        afterEdit();

    // Show what was kept (a rejected entry reverts)
    showAnalysis();
}


void PDN_PANEL::onGridChanged( wxGridEvent& aEvent )
{
    PDN_ANALYSIS_SETTINGS* analysis = current();

    if( m_updating || !analysis || readOnly() )
        return;

    const bool                      isSource = aEvent.GetEventObject() == m_sources;
    WX_GRID*                        grid = isSource ? m_sources : m_sinks;
    std::vector<PDN_PART_SETTINGS>& parts = isSource ? analysis->m_Sources : analysis->m_Sinks;
    const int                       row = aEvent.GetRow();
    const int                       col = aEvent.GetCol();

    if( row < 0 || row >= (int) parts.size() )
        return;

    PDN_PART_SETTINGS& part = parts[row];
    const wxString     text = grid->GetCellValue( row, col );
    double             value = 0.0;

    if( col == SRC_PADS )   // the same column in both grids
    {
        part.m_Pads = parsePads( text );
    }
    else if( col == ( isSource ? (int) SRC_VOLTS : (int) SNK_AMPS ) )
    {
        if( parseNumber( text, &value ) )
            part.m_Value = value;
    }
    else if( !isSource && col == SNK_MIN_VOLTS )
    {
        if( wxString( text ).Trim().IsEmpty() )
            part.m_MinVolts.reset();
        else if( parseNumber( text, &value ) )
            part.m_MinVolts = value;
    }

    m_updating = true;
    fillGrids();
    m_updating = false;
    afterEdit();
}


void PDN_PANEL::onRemoveParts( wxCommandEvent& aEvent )
{
    PDN_ANALYSIS_SETTINGS* analysis = current();

    if( !analysis || readOnly() )
        return;

    bool changed = false;

    auto removeRows = [&]( WX_GRID* aGrid, std::vector<PDN_PART_SETTINGS>& aParts )
    {
        wxArrayInt rows = aGrid->GetSelectedRows();

        if( rows.empty() && aGrid->HasFocus() && aGrid->GetGridCursorRow() >= 0 )
            rows.Add( aGrid->GetGridCursorRow() );

        std::vector<int> sorted( rows.begin(), rows.end() );
        std::sort( sorted.rbegin(), sorted.rend() );

        for( int row : sorted )
        {
            if( row >= 0 && row < (int) aParts.size() )
            {
                aParts.erase( aParts.begin() + row );
                changed = true;
            }
        }
    };

    removeRows( m_sources, analysis->m_Sources );
    removeRows( m_sinks, analysis->m_Sinks );

    if( changed )
    {
        fillGrids();
        afterEdit();
    }
}


// ---- Board changes: the result goes stale


void PDN_PANEL::noteChange( const std::vector<BOARD_ITEM*>& aItems )
{
    if( !m_model )
        return;

    const bool wasStale = m_model->IsStale();
    m_model->NoteBoardChange( aItems );

    if( m_model->IsStale() != wasStale )
        updateEnabled();
}


void PDN_PANEL::OnBoardItemAdded( BOARD& aBoard, BOARD_ITEM* aItem )
{
    noteChange( { aItem } );
}


void PDN_PANEL::OnBoardItemsAdded( BOARD& aBoard, std::vector<BOARD_ITEM*>& aItems )
{
    noteChange( aItems );
}


void PDN_PANEL::OnBoardItemRemoved( BOARD& aBoard, BOARD_ITEM* aItem )
{
    noteChange( { aItem } );
}


void PDN_PANEL::OnBoardItemsRemoved( BOARD& aBoard, std::vector<BOARD_ITEM*>& aItems )
{
    noteChange( aItems );
}


void PDN_PANEL::OnBoardItemChanged( BOARD& aBoard, BOARD_ITEM* aItem )
{
    noteChange( { aItem } );
}


void PDN_PANEL::OnBoardItemsChanged( BOARD& aBoard, std::vector<BOARD_ITEM*>& aItems )
{
    noteChange( aItems );
}


void PDN_PANEL::OnBoardCompositeUpdate( BOARD& aBoard, std::vector<BOARD_ITEM*>& aAdded,
                                        std::vector<BOARD_ITEM*>& aRemoved, std::vector<BOARD_ITEM*>& aChanged )
{
    noteChange( aAdded );
    noteChange( aRemoved );
    noteChange( aChanged );
}


// ---- Running


bool PDN_PANEL::prepare( const PDN_ANALYSIS_SETTINGS& aSettings, const std::vector<KIID>& aStaleZones,
                         PDN_PREPARED& aOut )
{
    // Reading the board (the union of every fill of the net on every layer) takes seconds on
    // a big board.  It runs on a worker behind a modal progress window, so the editor repaints
    // but nothing edits the board while it is read; a small board never sees the window.
    const BOARD*      board = m_frame->GetBoard();
    std::future<void> future = GetKiCadThreadPool().submit_task(
            [&]()
            {
                aOut = PdnPrepare( *board, aSettings, &aStaleZones );
            } );

    if( future.wait_for( std::chrono::milliseconds( 300 ) ) != std::future_status::ready )
    {
        WX_PROGRESS_REPORTER reporter( m_frame, _( "IR Drop" ), 1, PR_NO_ABORT );
        reporter.Report( _( "Reading the board..." ) );

        while( future.wait_for( std::chrono::milliseconds( 50 ) ) != std::future_status::ready )
            reporter.KeepRefreshing();
    }

    future.get();
    return true;
}


void PDN_PANEL::onRun()
{
    PDN_ANALYSIS_SETTINGS* analysis = current();
    BOARD*                 board = m_frame->GetBoard();

    if( !analysis || !board || m_job )
        return;

    // The analysed nets' zone fills, unless checked since the board last changed
    std::set<int> nets;

    for( const wxString& name : { analysis->m_Net, analysis->m_ReturnNet } )
    {
        const NETINFO_ITEM* net = name.IsEmpty() ? nullptr : board->FindNet( name );

        if( net && net->GetNetCode() > 0 )
            nets.insert( net->GetNetCode() );
    }

    std::vector<KIID> staleZones;

    if( !nets.empty() && m_model->NeedsZoneCheck( nets ) )
        staleZones = checkZoneFills( nets );

    auto job = std::make_shared<JOB>();
    job->m_Analysis = m_analysis;

    m_model->BeginRun( m_analysis );
    prepare( *analysis, staleZones, job->m_Prepared );

    m_job = job;
    m_gauge->SetValue( 0 );
    updateEnabled();

    m_future = GetKiCadThreadPool().submit_task(
            [job]()
            {
                job->m_Result = PdnCompute( job->m_Prepared,
                                            [job]( double aFraction )
                                            {
                                                job->m_Progress = aFraction;
                                                return !job->m_Cancel.load();
                                            } );
                job->m_Done = true;
            } );

    if( !m_timer.IsRunning() )
        m_timer.Start( 100 );
}


std::vector<KIID> PDN_PANEL::checkZoneFills( const std::set<int>& aNets )
{
    // KiCad flags a zone for refill only when the zone itself is edited, and its own check
    // (ZONE_FILLER_TOOL::CheckAllZones) leaves no trace when its refill is declined: refill
    // these nets' zones here, compare, and keep the refill only if asked to.
    BOARD* board = m_frame->GetBoard();

    const bool anyZone = std::any_of( board->Zones().begin(), board->Zones().end(),
                                      [&]( const ZONE* aZone )
                                      {
                                          return !aZone->GetIsRuleArea() && aNets.count( aZone->GetNetCode() );
                                      } );

    if( !anyZone )
    {
        m_model->ZoneCheckDone( aNets );
        return {};
    }

    BOARD_COMMIT      commit( m_frame );
    bool              aborted = false;
    std::vector<KIID> stale;

    {
        WX_PROGRESS_REPORTER reporter( m_frame, _( "Check Zones" ), 5, PR_CAN_ABORT );
        stale = PdnRefillNetZones( *board, aNets, &commit, &reporter, &aborted );
    }

    bool keep = false;

    if( !aborted && !stale.empty() )
    {
        wxString names;

        for( int netCode : aNets )
        {
            if( const NETINFO_ITEM* net = board->FindNet( netCode ) )
                names += ( names.IsEmpty() ? wxString() : wxString( wxS( ", " ) ) ) + net->GetNetname();
        }

        keep = IsOK( m_frame, wxString::Format( _( "The zone fills of %s are out of date.\n"
                                                   "Refill them before analysing?" ),
                                                names ) );
    }

    if( keep )
        commit.Push( _( "Fill Zone(s)" ), SKIP_CONNECTIVITY | ZONE_FILL_OP );
    else
        commit.Revert();

    // As after KiCad's own check: the fill rebuilt connectivity from the refilled zones
    board->BuildConnectivity();
    m_frame->GetToolManager()->PostEvent( EVENTS::ConnectivityChangedEvent );
    m_frame->GetCanvas()->RedrawRatsnest();
    m_frame->GetCanvas()->Refresh();

    if( aborted || ( !stale.empty() && !keep ) )
        return stale;

    m_model->ZoneCheckDone( aNets );
    return {};
}


void PDN_PANEL::cancelJob( bool aWait )
{
    if( !m_job )
        return;

    m_job->m_Cancel = true;

    if( aWait )
    {
        if( m_future.valid() )
            m_future.wait();

        m_job.reset();
    }
}


void PDN_PANEL::finishRun()
{
    std::shared_ptr<JOB> job = std::move( m_job );

    if( m_future.valid() )
        m_future.get();

    m_gauge->SetValue( 0 );

    if( job->m_Result.m_Cancelled || !m_model )
    {
        updateEnabled();
        return;
    }

    // Keep the map on the same net and quantity; rebuild it from the new field
    removeHeatmap();
    m_model->SetResult( job->m_Analysis, std::move( job->m_Result ) );

    // Board Setup may have changed the stackup while the run was going
    if( m_frame->GetBoard() )
        m_model->CheckStackup( *m_frame->GetBoard() );

    showResults();
    updateHeatmap();
    updateEnabled();
    m_book->SetSelection( 1 );
}


void PDN_PANEL::onTimer( wxTimerEvent& aEvent )
{
    if( m_job )
    {
        if( m_job->m_Done )
            finishRun();
        else
            m_gauge->SetValue( (int) std::lround( 1000.0 * std::clamp( m_job->m_Progress.load(), 0.0, 1.0 ) ) );
    }

    updateCursorReadout();

    if( !m_job && !( m_model && m_model->Result() && IsShown() ) )
        m_timer.Stop();
}


// ---- Results


void PDN_PANEL::showResults()
{
    const PDN_RESULT* result = m_model ? m_model->Result() : nullptr;

    auto resize = [&]( WX_GRID* aGrid, size_t aRows )
    {
        if( aGrid->GetNumberRows() > 0 )
            aGrid->DeleteRows( 0, aGrid->GetNumberRows() );

        if( aRows > 0 )
            aGrid->AppendRows( (int) aRows );
    };

    m_sinkItems.clear();
    m_sourceItems.clear();
    m_viaItems.clear();

    const std::vector<PDN_SINK_ROW> sinks = result ? m_model->SinkRows() : std::vector<PDN_SINK_ROW>();
    resize( m_sinkResults, sinks.size() );

    for( size_t i = 0; i < sinks.size(); ++i )
    {
        const PDN_SINK_ROW& row = sinks[i];
        int                 col = 0;

        for( const wxString& text : { row.m_Part, row.m_Status, row.m_Volts, row.m_Drop, row.m_DropPct, row.m_MinVolts,
                                      row.m_Current, row.m_WorstPad, row.m_Pads } )
        {
            m_sinkResults->SetCellValue( (int) i, col++, text );
        }

        if( row.m_Status == wxS( "FAIL" ) )
            m_sinkResults->SetCellTextColour( (int) i, 1, *wxRED );

        m_sinkItems.push_back( row.m_Item );
    }

    resize( m_sourceResults, result ? result->m_Sources.size() : 0 );

    for( size_t i = 0; result && i < result->m_Sources.size(); ++i )
    {
        const PDN_SOURCE_RESULT& source = result->m_Sources[i];
        m_sourceResults->SetCellValue( (int) i, 0, source.m_Label );
        m_sourceResults->SetCellValue( (int) i, 1, PDN_PANEL_MODEL::FormatVolts( source.m_Volts ) );
        m_sourceResults->SetCellValue( (int) i, 2, PDN_PANEL_MODEL::FormatAmps( source.m_Amps ) );
        m_sourceItems.push_back( source.m_Item );
    }

    // The busiest vias and holes; the rest carry less
    const size_t vias = result ? std::min<size_t>( result->m_Barrels.size(), MAX_VIA_ROWS ) : 0;
    resize( m_viaResults, vias );
    const BOARD* board = m_frame->GetBoard();

    for( size_t i = 0; i < vias; ++i )
    {
        const PDN_BARREL_RESULT& barrel = result->m_Barrels[i];
        wxString                 name = _( "Via" );

        if( board )
        {
            if( BOARD_ITEM* item = board->ResolveItem( barrel.m_Item, true ); item && item->Type() == PCB_PAD_T )
            {
                const PAD* pad = static_cast<const PAD*>( item );
                name = pad->GetParentFootprint() ? pad->GetParentFootprint()->GetReference() + wxS( "." )
                                                           + pad->GetNumber()
                                                 : pad->GetNumber();
            }
        }

        m_viaResults->SetCellValue( (int) i, 0, name );
        m_viaResults->SetCellValue( (int) i, 1, wxString::Format( wxS( "%.3f" ), pcbIUScale.IUTomm( barrel.m_Pos.x ) ) );
        m_viaResults->SetCellValue( (int) i, 2, wxString::Format( wxS( "%.3f" ), pcbIUScale.IUTomm( barrel.m_Pos.y ) ) );
        m_viaResults->SetCellValue( (int) i, 3, PDN_PANEL_MODEL::FormatAmps( barrel.m_Amps ) );
        m_viaItems.push_back( barrel.m_Item );
    }

    for( WX_GRID* grid : { m_sinkResults, m_sourceResults, m_viaResults } )
        grid->AutoSizeColumns( false );

    // Summary
    wxString summary;

    if( result )
    {
        auto line = [&]( const wxString& aText ) { summary << aText << wxS( "\n" ); };

        line( wxString::Format( _( "Total current: %s" ), PDN_PANEL_MODEL::FormatAmps( result->m_TotalAmps ) ) );
        line( wxString::Format( _( "Power lost in copper: %.4g W" ), result->m_LossWatts ) );

        if( result->m_MaxJ > 0.0 && board )
        {
            line( wxString::Format( _( "Max |J|: %s on %s at (%.2f, %.2f) mm" ),
                                    PDN_PANEL_MODEL::FormatCurrentDensity( result->m_MaxJ ),
                                    board->GetLayerName( result->m_MaxJLayer ),
                                    pcbIUScale.IUTomm( result->m_MaxJPos.x ),
                                    pcbIUScale.IUTomm( result->m_MaxJPos.y ) ) );
        }

        line( wxString::Format( _( "Unknowns: %zu" ), result->m_Unknowns ) );
        line( wxString::Format( _( "Time: %.2f s" ), result->m_Seconds ) );

        for( const wxString& error : result->m_Errors )
            line( _( "Error: " ) + error );

        for( const wxString& warning : result->m_Warnings )
            line( _( "Warning: " ) + warning );
    }

    m_summary->ChangeValue( summary );

    // Errors and warnings show on the tab, so they are not missed
    const size_t problems = result ? result->m_Errors.size() + result->m_Warnings.size() : 0;
    m_resultsBook->SetPageText( 3, problems ? wxString::Format( _( "Summary (%zu)" ), problems )
                                            : wxString( _( "Summary" ) ) );

    if( result && !result->m_Errors.empty() )
        m_resultsBook->SetSelection( 3 );

    // Layer choices: the active layer, then the layers the result has copper on
    m_layerIds.clear();
    const int oldLayerSel = m_layerChoice->GetSelection();
    m_layerChoice->Clear();
    m_layerChoice->Append( _( "Active layer" ) );

    if( result && result->m_PowerField && board )
    {
        for( const PDN_FIELD::LAYER& layer : result->m_PowerField->m_Layers )
        {
            m_layerIds.push_back( layer.m_Layer );
            m_layerChoice->Append( board->GetLayerName( layer.m_Layer ) );
        }
    }

    m_layerChoice->SetSelection( oldLayerSel > 0 && oldLayerSel < (int) m_layerChoice->GetCount() ? oldLayerSel : 0 );

    m_netChoice->Enable( result && result->m_ReturnField );

    if( !( result && result->m_ReturnField ) )
        m_netChoice->SetSelection( 0 );
}


void PDN_PANEL::onResultRowSelected( wxGridEvent& aEvent )
{
    aEvent.Skip();

    const std::vector<KIID>* items = nullptr;

    if( aEvent.GetEventObject() == m_sinkResults )
        items = &m_sinkItems;
    else if( aEvent.GetEventObject() == m_sourceResults )
        items = &m_sourceItems;
    else if( aEvent.GetEventObject() == m_viaResults )
        items = &m_viaItems;

    const int row = aEvent.GetRow();

    if( !items || row < 0 || row >= (int) items->size() || !m_frame->GetBoard() )
        return;

    if( BOARD_ITEM* item = m_frame->GetBoard()->ResolveItem( ( *items )[row], true ) )
        m_frame->FocusOnItem( item );
}


void PDN_PANEL::onExportCsv()
{
    if( !m_model || !m_model->Result() )
        return;

    wxFileName fn( m_frame->Prj().GetProjectPath(), m_frame->Prj().GetProjectName() + wxS( "-ir-drop" ), wxS( "csv" ) );
    wxFileDialog dlg( this, _( "Export IR Drop Results" ), fn.GetPath(), fn.GetFullName(),
                      _( "CSV files" ) + wxS( " (*.csv)|*.csv" ), wxFD_SAVE | wxFD_OVERWRITE_PROMPT );

    if( dlg.ShowModal() != wxID_OK )
        return;

    wxFFile file( dlg.GetPath(), wxS( "w" ) );

    if( !file.IsOpened() || !file.Write( m_model->ToCsv() ) )
        DisplayError( this, wxString::Format( _( "Could not write %s" ), dlg.GetPath() ) );
}


// ---- Heatmap and cursor


std::shared_ptr<const PDN_FIELD> PDN_PANEL::shownField() const
{
    const PDN_RESULT* result = m_model ? m_model->Result() : nullptr;

    if( !result )
        return nullptr;

    return m_netChoice->GetSelection() == 1 && result->m_ReturnField ? result->m_ReturnField : result->m_PowerField;
}


PCB_LAYER_ID PDN_PANEL::shownLayer() const
{
    const int sel = m_layerChoice->GetSelection();

    if( sel > 0 && sel - 1 < (int) m_layerIds.size() )
        return m_layerIds[sel - 1];

    return m_frame->GetActiveLayer();
}


void PDN_PANEL::updateHeatmap()
{
    std::shared_ptr<const PDN_FIELD> field = shownField();
    const int                        quantitySel = m_quantityChoice->GetSelection();
    const PDN_QUANTITY quantity = quantitySel == 1 ? PDN_QUANTITY::CURRENT_DENSITY : PDN_QUANTITY::DROP;

    // Colour bar range
    if( field && quantitySel != 2 )
    {
        const auto [lo, hi] = field->Range( quantity );

        if( quantity == PDN_QUANTITY::DROP )
        {
            m_rangeMin->SetLabel( PDN_PANEL_MODEL::FormatVolts( lo ) );
            m_rangeMax->SetLabel( PDN_PANEL_MODEL::FormatVolts( hi ) );
        }
        else
        {
            m_rangeMin->SetLabel( PDN_PANEL_MODEL::FormatCurrentDensity( lo ) );
            m_rangeMax->SetLabel( PDN_PANEL_MODEL::FormatCurrentDensity( hi ) );
        }
    }
    else
    {
        m_rangeMin->SetLabel( wxEmptyString );
        m_rangeMax->SetLabel( wxEmptyString );
    }

    KIGFX::VIEW* view = m_frame->GetCanvas() ? m_frame->GetCanvas()->GetView() : nullptr;

    // No map while the pane is closed: nothing would say what it shows or that it is stale
    if( !field || quantitySel == 2 || !view || !IsShown() )
    {
        removeHeatmap();
        m_rangeMin->GetParent()->Layout();
        return;
    }

    if( !m_heatmap )
        m_heatmap = std::make_unique<PDN_HEATMAP_ITEM>();

    if( m_heatmap->GetField() != field )
        m_heatmap->SetField( field );

    m_heatmap->SetQuantity( quantity );
    m_heatmap->SetLayer( shownLayer() );
    m_heatmap->SetOpacity( m_opacity->GetValue() / 100.0 );

    if( !m_heatmapInView )
    {
        view->Add( m_heatmap.get() );
        m_heatmapInView = true;
    }
    else
    {
        view->Update( m_heatmap.get() );
    }

    m_frame->GetCanvas()->Refresh();
    m_rangeMin->GetParent()->Layout();
}


void PDN_PANEL::removeHeatmap()
{
    if( m_heatmap && m_heatmapInView )
    {
        if( m_frame->GetCanvas() && m_frame->GetCanvas()->GetView() )
        {
            m_frame->GetCanvas()->GetView()->Remove( m_heatmap.get() );
            m_frame->GetCanvas()->Refresh();
        }
    }

    m_heatmapInView = false;
    m_heatmap.reset();
}


void PDN_PANEL::updateCursorReadout()
{
    std::shared_ptr<const PDN_FIELD> field = shownField();
    wxString                         text;

    if( field && m_frame->GetCanvas() && IsShownOnScreen() )
    {
        const VECTOR2D cursor = m_frame->GetCanvas()->GetViewControls()->GetCursorPosition( false );
        const VECTOR2D mm( pcbIUScale.IUTomm( cursor.x ), pcbIUScale.IUTomm( cursor.y ) );
        const PCB_LAYER_ID layer = shownLayer();

        std::optional<double> volts = field->VoltsAt( layer, mm );
        std::optional<double> density = field->CurrentDensityAt( layer, mm );

        if( volts )
        {
            const double drop = field->m_NominalVolts - *volts;
            text = wxString::Format( _( "Cursor: %s (%s%s)" ), PDN_PANEL_MODEL::FormatVolts( *volts ),
                                     drop >= 0.0 ? wxString::FromUTF8( "−" ) : wxString( wxS( "+" ) ),
                                     PDN_PANEL_MODEL::FormatVolts( std::abs( drop ) ) );

            if( density )
                text += wxS( ", " ) + PDN_PANEL_MODEL::FormatCurrentDensity( *density );
        }
        else
        {
            text = _( "Cursor: off the net's copper" );
        }
    }

    if( text != m_cursorText->GetLabel() )
        m_cursorText->SetLabel( text );
}
