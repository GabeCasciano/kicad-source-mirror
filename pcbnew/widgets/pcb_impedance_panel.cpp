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

#include <widgets/pcb_impedance_panel.h>

#include <algorithm>

#include <wx/button.h>
#include <wx/bmpbuttn.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/choicdlg.h>
#include <wx/collpane.h>
#include <wx/msgdlg.h>
#include <wx/radiobut.h>
#include <wx/scrolwin.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>

#include <bitmaps.h>
#include <board.h>
#include <confirm.h>
#include <grid_tricks.h>
#include <impedance/impedance_cache.h>
#include <impedance/impedance_meter.h>
#include <pcb_edit_frame.h>
#include <pcbnew_settings.h>
#include <project.h>
#include <project/project_file.h>
#include <tools/impedance_tool.h>
#include <widgets/impedance_bar_ctrl.h>
#include <widgets/unit_binder.h>
#include <widgets/wx_grid.h>


namespace
{

const wxString NONE_TEXT = wxString::FromUTF8( "\xE2\x80\x94" );     // —
const wxString BUSY_TEXT = wxString::FromUTF8( "\xE2\x80\xA6" );     // …

/// Selection groups listed at most (a box selection can hold thousands of tracks)
constexpr size_t MAX_GROUPS = 40;


wxString formatMm( int aNm )
{
    return wxString::Format( wxS( "%.3f mm" ), aNm / 1e6 );
}

} // namespace


PCB_IMPEDANCE_PANEL::PCB_IMPEDANCE_PANEL( wxWindow* aParent, PCB_EDIT_FRAME* aFrame ) :
        wxPanel( aParent ),
        m_frame( aFrame )
{
    buildControls();
}


PCB_IMPEDANCE_PANEL::~PCB_IMPEDANCE_PANEL()
{
    {
        // Background solves report through CallAfter(): let them finish before going away
        std::unique_lock<std::mutex> lock( m_asyncMutex );
        m_closing = true;
        m_asyncIdle.wait( lock, [this]() { return m_asyncInFlight == 0; } );
    }

    m_grid->PopEventHandler( true );
}


void PCB_IMPEDANCE_PANEL::buildControls()
{
    wxBoxSizer* mainSizer = new wxBoxSizer( wxVERTICAL );
    const int   gap = FromDIP( 4 );

    // Profile and its buttons
    wxBoxSizer* profileSizer = new wxBoxSizer( wxHORIZONTAL );
    profileSizer->Add( new wxStaticText( this, wxID_ANY, _( "Profile:" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, gap );
    m_profileChoice = new wxChoice( this, wxID_ANY );
    profileSizer->Add( m_profileChoice, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, gap );
    m_newButton = new wxButton( this, wxID_ANY, _( "+ New" ), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT );
    m_duplicateButton = new wxButton( this, wxID_ANY, _( "Duplicate" ), wxDefaultPosition, wxDefaultSize,
                                      wxBU_EXACTFIT );
    m_deleteButton = new wxButton( this, wxID_ANY, _( "Delete" ), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT );
    profileSizer->Add( m_newButton, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, gap );
    profileSizer->Add( m_duplicateButton, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, gap );
    profileSizer->Add( m_deleteButton, 0, wxALIGN_CENTER_VERTICAL );
    mainSizer->Add( profileSizer, 0, wxEXPAND | wxALL, gap );

    // Type, target, tolerance, auto
    wxBoxSizer* targetSizer = new wxBoxSizer( wxHORIZONTAL );
    m_singleRadio = new wxRadioButton( this, wxID_ANY, _( "Single" ), wxDefaultPosition, wxDefaultSize, wxRB_GROUP );
    m_diffRadio = new wxRadioButton( this, wxID_ANY, _( "Differential" ) );
    targetSizer->Add( m_singleRadio, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, gap );
    targetSizer->Add( m_diffRadio, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 2 * gap );
    targetSizer->Add( new wxStaticText( this, wxID_ANY, _( "Target:" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, gap );
    m_targetCtrl = new wxTextCtrl( this, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP( wxSize( 50, -1 ) ),
                                   wxTE_PROCESS_ENTER );
    targetSizer->Add( m_targetCtrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 2 );
    targetSizer->Add( new wxStaticText( this, wxID_ANY, wxString::FromUTF8( "\xCE\xA9" ) ), 0,
                      wxALIGN_CENTER_VERTICAL | wxRIGHT, 2 * gap );
    targetSizer->Add( new wxStaticText( this, wxID_ANY, wxString::FromUTF8( "Tol \xC2\xB1" ) ), 0,
                      wxALIGN_CENTER_VERTICAL | wxRIGHT, gap );
    m_toleranceCtrl = new wxTextCtrl( this, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP( wxSize( 40, -1 ) ),
                                      wxTE_PROCESS_ENTER );
    targetSizer->Add( m_toleranceCtrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 2 );
    targetSizer->Add( new wxStaticText( this, wxID_ANY, wxS( "%" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 2 * gap );
    m_autoCheck = new wxCheckBox( this, wxID_ANY, _( "Auto-update" ) );
    m_autoCheck->SetToolTip( _( "Recompute the widths and gaps when the stackup changes" ) );
    targetSizer->Add( m_autoCheck, 0, wxALIGN_CENTER_VERTICAL );
    mainSizer->Add( targetSizer, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, gap );

    m_netclassesLabel = new wxStaticText( this, wxID_ANY, wxEmptyString );
    mainSizer->Add( m_netclassesLabel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, gap );

    // The banner: what the last recompute changed
    m_banner = new wxPanel( this );
    m_banner->SetBackgroundColour( wxSystemSettings::GetColour( wxSYS_COLOUR_INFOBK ) );
    wxBoxSizer* bannerSizer = new wxBoxSizer( wxHORIZONTAL );
    m_bannerText = new wxStaticText( m_banner, wxID_ANY, wxEmptyString );
    m_bannerText->SetForegroundColour( wxSystemSettings::GetColour( wxSYS_COLOUR_INFOTEXT ) );
    bannerSizer->Add( m_bannerText, 1, wxALIGN_CENTER_VERTICAL | wxALL, gap );
    wxButton* bannerOk = new wxButton( m_banner, wxID_ANY, _( "OK" ), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT );
    bannerSizer->Add( bannerOk, 0, wxALIGN_CENTER_VERTICAL | wxALL, gap );
    m_banner->SetSizer( bannerSizer );
    m_banner->Hide();
    mainSizer->Add( m_banner, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, gap );

    // The rows
    m_grid = new WX_GRID( this, wxID_ANY );
    m_grid->CreateGrid( 0, COL_COUNT );
    m_grid->SetRowLabelSize( 0 );
    m_grid->SetSelectionMode( wxGrid::wxGridSelectRows );
    m_grid->SetUseNativeColLabels();
    m_grid->EnsureColLabelsVisible();

    const wxString colLabels[COL_COUNT] = { _( "Layer" ), wxString::FromUTF8( "Ref \xE2\x86\x91" ),
                                            wxString::FromUTF8( "Ref \xE2\x86\x93" ), _( "Model" ), _( "Width" ),
                                            _( "W lock" ), _( "Gap" ), _( "G lock" ), _( "Z" ), _( "Status" ),
                                            _( "Delay" ) };

    for( int col = 0; col < COL_COUNT; ++col )
        m_grid->SetColLabelValue( col, colLabels[col] );

    for( int col : { COL_LAYER, COL_MODEL, COL_Z, COL_DELAY, COL_STATUS } )
    {
        wxGridCellAttr* attr = new wxGridCellAttr;
        attr->SetReadOnly();
        m_grid->SetColAttr( col, attr );
    }

    for( int col : { COL_WIDTH_LOCK, COL_GAP_LOCK } )
    {
        wxGridCellAttr* attr = new wxGridCellAttr;
        attr->SetRenderer( new wxGridCellBoolRenderer() );
        attr->SetEditor( new wxGridCellBoolEditor() );
        attr->SetAlignment( wxALIGN_CENTER, wxALIGN_CENTER );
        m_grid->SetColAttr( col, attr );
    }

    m_grid->SetUnitsProvider( m_frame );
    m_grid->SetAutoEvalCols( { COL_WIDTH, COL_GAP } );
    m_grid->PushEventHandler( new GRID_TRICKS( m_grid ) );
    m_grid->SetMinSize( FromDIP( wxSize( -1, 120 ) ) );
    mainSizer->Add( m_grid, 1, wxEXPAND | wxLEFT | wxRIGHT, gap );

    wxBoxSizer* rowButtons = new wxBoxSizer( wxHORIZONTAL );
    m_addRowButton = new wxBitmapButton( this, wxID_ANY, KiBitmapBundle( BITMAPS::small_plus ) );
    m_addRowButton->SetToolTip( _( "Add a row for a copper layer" ) );
    m_removeRowButton = new wxBitmapButton( this, wxID_ANY, KiBitmapBundle( BITMAPS::small_trash ) );
    m_removeRowButton->SetToolTip( _( "Remove the selected row" ) );
    rowButtons->Add( m_addRowButton, 0, wxRIGHT, gap );
    rowButtons->Add( m_removeRowButton, 0 );
    mainSizer->Add( rowButtons, 0, wxALL, gap );

    // Fabrication allowances
    m_fabPane = new wxCollapsiblePane( this, wxID_ANY, _( "Fabrication" ) );
    m_fabPane->SetToolTip( _( "Use the dielectric constants of JLCPCB's impedance calculator in the stackup (e.g. "
                              "3313 prepreg 4.3), not its published table (4.1)." ) );
    wxWindow*         fab = m_fabPane->GetPane();
    wxFlexGridSizer*  fabSizer = new wxFlexGridSizer( 3, gap, gap );
    fabSizer->AddGrowableCol( 1 );

    auto addFabRow = [&]( const wxString& aLabel, wxTextCtrl*& aCtrl, std::unique_ptr<UNIT_BINDER>& aBinder )
    {
        wxStaticText* label = new wxStaticText( fab, wxID_ANY, aLabel );
        aCtrl = new wxTextCtrl( fab, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_PROCESS_ENTER );
        wxStaticText* units = new wxStaticText( fab, wxID_ANY, wxEmptyString );
        fabSizer->Add( label, 0, wxALIGN_CENTER_VERTICAL );
        fabSizer->Add( aCtrl, 1, wxEXPAND );
        fabSizer->Add( units, 0, wxALIGN_CENTER_VERTICAL );
        aBinder = std::make_unique<UNIT_BINDER>( m_frame, label, aCtrl, units );

        aCtrl->Bind( wxEVT_TEXT_ENTER, [this]( wxCommandEvent& ) { onFabChanged(); } );
        aCtrl->Bind( wxEVT_KILL_FOCUS,
                     [this]( wxFocusEvent& aEvent )
                     {
                         aEvent.Skip();
                         CallAfter( [this]() { onFabChanged(); } );   // after UNIT_BINDER's own handler
                     } );
    };

    addFabRow( _( "Etch (top narrower by):" ), m_etchCtrl, m_etch );
    addFabRow( _( "Solder mask over trace:" ), m_maskOverCtrl, m_maskOver );
    addFabRow( _( "Solder mask between traces:" ), m_maskBetweenCtrl, m_maskBetween );

    wxButton* jlcButton = new wxButton( fab, wxID_ANY, _( "JLCPCB" ), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT );
    jlcButton->SetToolTip( _( "Reset to JLCPCB's allowances (0.5 mil etch, 0.6 / 1.0 mil solder mask)" ) );
    wxBoxSizer* fabOuter = new wxBoxSizer( wxVERTICAL );
    fabOuter->Add( fabSizer, 0, wxEXPAND | wxALL, gap );
    fabOuter->Add( jlcButton, 0, wxLEFT | wxBOTTOM, gap );
    fab->SetSizer( fabOuter );
    mainSizer->Add( m_fabPane, 0, wxEXPAND | wxLEFT | wxRIGHT, gap );

    m_routingMeterCheck = new wxCheckBox( this, wxID_ANY, _( "Show impedance while routing" ) );
    mainSizer->Add( m_routingMeterCheck, 0, wxALL, gap );

    // The selection
    mainSizer->Add( new wxStaticText( this, wxID_ANY, _( "Selected tracks:" ) ), 0, wxLEFT | wxRIGHT | wxTOP, gap );
    m_selectionWindow = new wxScrolledWindow( this, wxID_ANY, wxDefaultPosition, FromDIP( wxSize( -1, 110 ) ),
                                              wxVSCROLL );
    m_selectionWindow->SetScrollRate( 0, FromDIP( 10 ) );
    m_selectionSizer = new wxFlexGridSizer( 5, FromDIP( 2 ), FromDIP( 8 ) );
    m_selectionSizer->AddGrowableCol( 0 );
    m_selectionWindow->SetSizer( m_selectionSizer );
    mainSizer->Add( m_selectionWindow, 0, wxEXPAND | wxALL, gap );

    SetSizer( mainSizer );

    // Events
    m_profileChoice->Bind( wxEVT_CHOICE, &PCB_IMPEDANCE_PANEL::onProfileChoice, this );
    m_newButton->Bind( wxEVT_BUTTON, &PCB_IMPEDANCE_PANEL::onNewProfile, this );
    m_duplicateButton->Bind( wxEVT_BUTTON, &PCB_IMPEDANCE_PANEL::onDuplicateProfile, this );
    m_deleteButton->Bind( wxEVT_BUTTON, &PCB_IMPEDANCE_PANEL::onDeleteProfile, this );
    m_singleRadio->Bind( wxEVT_RADIOBUTTON, &PCB_IMPEDANCE_PANEL::onType, this );
    m_diffRadio->Bind( wxEVT_RADIOBUTTON, &PCB_IMPEDANCE_PANEL::onType, this );

    for( wxTextCtrl* ctrl : { m_targetCtrl, m_toleranceCtrl } )
    {
        ctrl->Bind( wxEVT_TEXT_ENTER, [this]( wxCommandEvent& ) { onTargetOrTolerance(); } );
        ctrl->Bind( wxEVT_KILL_FOCUS,
                    [this]( wxFocusEvent& aEvent )
                    {
                        aEvent.Skip();
                        CallAfter( [this]() { onTargetOrTolerance(); } );
                    } );
    }

    m_autoCheck->Bind( wxEVT_CHECKBOX, &PCB_IMPEDANCE_PANEL::onAuto, this );
    bannerOk->Bind( wxEVT_BUTTON, &PCB_IMPEDANCE_PANEL::onBannerOk, this );
    m_grid->Bind( wxEVT_GRID_CELL_CHANGED, &PCB_IMPEDANCE_PANEL::onGridChanged, this );
    m_addRowButton->Bind( wxEVT_BUTTON, &PCB_IMPEDANCE_PANEL::onAddRow, this );
    m_removeRowButton->Bind( wxEVT_BUTTON, &PCB_IMPEDANCE_PANEL::onRemoveRow, this );
    jlcButton->Bind( wxEVT_BUTTON, &PCB_IMPEDANCE_PANEL::onFabReset, this );
    m_routingMeterCheck->Bind( wxEVT_CHECKBOX, &PCB_IMPEDANCE_PANEL::onRoutingMeter, this );
    m_fabPane->Bind( wxEVT_COLLAPSIBLEPANE_CHANGED, [this]( wxCollapsiblePaneEvent& ) { Layout(); } );

    // The status column's tooltip carries the solver's message
    m_grid->GetGridWindow()->Bind( wxEVT_MOTION,
            [this]( wxMouseEvent& aEvent )
            {
                aEvent.Skip();

                const wxPoint pos = m_grid->CalcUnscrolledPosition( aEvent.GetPosition() );
                const int     row = m_grid->YToRow( pos.y );
                const int     col = m_grid->XToCol( pos.x );
                wxString      tip;

                if( col == COL_STATUS && row >= 0 && row < (int) m_rowTooltips.size() )
                    tip = m_rowTooltips[row];

                if( m_grid->GetGridWindow()->GetToolTipText() != tip )
                    m_grid->GetGridWindow()->SetToolTip( tip );
            } );
}


void PCB_IMPEDANCE_PANEL::OnBoardChanged()
{
    m_boardGeneration = ++m_solveGeneration;     // results for the old board or stackup are dropped
    m_profileGeneration.clear();
    m_latest.clear();
    m_groups.clear();
    m_model.reset();

    if( BOARD* board = m_frame->GetBoard() )
    {
        m_model = std::make_unique<IMPEDANCE_PANEL_MODEL>( *board );
        m_model->SetPendingChanges( m_frame->GetImpedanceChanges() );
    }

    m_routingMeterCheck->SetValue( m_frame->GetPcbNewSettings()->m_Impedance.show_routing_meter );

    rebuildProfileChoice();
    updateFab();
    showProfile();

    // The pane's state, not IsShownOnScreen(): the project manager loads the board before it
    // shows the frame
    if( m_frame->ImpedancePanelShown() )
        runSolve();

    fillSelection();
}


void PCB_IMPEDANCE_PANEL::OnShowPanel()
{
    if( !m_model )
        OnBoardChanged();
    else
        runSolve();

    OnSelectionChanged( IMPEDANCE_TOOL::SelectedTracks( m_frame->GetToolManager() ) );
}


void PCB_IMPEDANCE_PANEL::SetPendingChanges( std::vector<IMPEDANCE_CHANGE> aChanges )
{
    if( !m_model )
        return;

    m_model->SetPendingChanges( std::move( aChanges ) );
    showProfile();
}


void PCB_IMPEDANCE_PANEL::rebuildProfileChoice()
{
    m_filling = true;
    m_profileChoice->Clear();

    const std::vector<wxString> names = m_model ? m_model->ProfileNames() : std::vector<wxString>();

    for( const wxString& name : names )
        m_profileChoice->Append( name );

    if( std::find( names.begin(), names.end(), m_profile ) == names.end() )
    {
        m_profile = names.empty() ? wxString() : names.front();
        m_latest.clear();
    }

    if( !m_profile.IsEmpty() )
        m_profileChoice->SetStringSelection( m_profile );

    m_filling = false;
}


void PCB_IMPEDANCE_PANEL::showProfile()
{
    m_filling = true;

    const bool             haveProfile = m_model && !m_profile.IsEmpty();
    IMPEDANCE_PROFILE_VIEW view;

    if( haveProfile )
        view = m_model->View( m_profile, m_latest );

    for( wxWindow* ctrl : std::initializer_list<wxWindow*>{ m_duplicateButton, m_singleRadio, m_diffRadio, m_targetCtrl,
                                                            m_toleranceCtrl, m_autoCheck, m_grid, m_addRowButton,
                                                            m_removeRowButton } )
    {
        ctrl->Enable( haveProfile );
    }

    m_newButton->Enable( m_model != nullptr );
    m_deleteButton->Enable( haveProfile && view.CanDelete );
    m_deleteButton->SetToolTip( haveProfile && !view.CanDelete
                                        ? _( "A netclass uses this profile: change it in Board Setup first" )
                                        : wxString() );

    m_singleRadio->SetValue( !view.Differential );
    m_diffRadio->SetValue( view.Differential );
    m_targetCtrl->ChangeValue( haveProfile ? wxString::Format( wxS( "%g" ), view.Target ) : wxString() );
    m_toleranceCtrl->ChangeValue( haveProfile ? wxString::Format( wxS( "%g" ), view.TolerancePct ) : wxString() );
    m_autoCheck->SetValue( view.Auto );

    wxString netclasses;

    for( const wxString& name : view.Netclasses )
        netclasses += ( netclasses.IsEmpty() ? wxString() : wxString( wxS( ", " ) ) ) + name;

    if( !haveProfile )
        m_netclassesLabel->SetLabel( _( "No tuning profiles: add one with + New" ) );
    else if( netclasses.IsEmpty() )
        m_netclassesLabel->SetLabel( _( "No netclass uses this profile (edit in Board Setup)" ) );
    else
        m_netclassesLabel->SetLabel( wxString::Format( _( "Netclasses: %s (edit in Board Setup)" ), netclasses ) );

    const wxString banner = m_model ? m_model->BannerText() : wxString();
    m_bannerText->SetLabel( banner );
    m_banner->Show( !banner.IsEmpty() );

    fillGrid( view );

    m_filling = false;
    Layout();
}


void PCB_IMPEDANCE_PANEL::fillGrid( const IMPEDANCE_PROFILE_VIEW& aView )
{
    BOARD* board = m_frame->GetBoard();

    m_grid->SetAutoEvalColUnits( COL_WIDTH, m_frame->GetUnitsFromType( EDA_DATA_TYPE::DISTANCE ) );
    m_grid->SetAutoEvalColUnits( COL_GAP, m_frame->GetUnitsFromType( EDA_DATA_TYPE::DISTANCE ) );

    m_grid->ClearRows();
    m_rowLayers.clear();
    m_rowTooltips.clear();

    if( aView.Rows.empty() )
        return;

    wxArrayString refChoices;
    refChoices.Add( NONE_TEXT );

    if( board )
    {
        for( PCB_LAYER_ID layer : board->GetEnabledLayers().CuStack() )
            refChoices.Add( board->GetLayerName( layer ) );
    }

    m_grid->AppendRows( (int) aView.Rows.size() );

    for( int r = 0; r < (int) aView.Rows.size(); ++r )
    {
        const IMPEDANCE_ROW_VIEW& row = aView.Rows[r];

        m_rowLayers.push_back( row.Layer );
        m_rowTooltips.push_back( row.Tooltip );

        m_grid->SetCellValue( r, COL_LAYER, row.LayerName );

        for( int col : { COL_TOP_REF, COL_BOTTOM_REF } )
        {
            m_grid->SetCellValue( r, col, col == COL_TOP_REF ? row.TopRef : row.BottomRef );
            m_grid->SetCellEditor( r, col, new wxGridCellChoiceEditor( refChoices ) );
        }

        m_grid->SetCellValue( r, COL_MODEL, row.Model );
        m_grid->SetUnitValue( r, COL_WIDTH, row.Width );
        m_grid->SetCellValue( r, COL_WIDTH_LOCK, row.WidthLocked ? wxS( "1" ) : wxString() );

        if( aView.Differential )
        {
            m_grid->SetUnitValue( r, COL_GAP, row.Gap );
            m_grid->SetCellValue( r, COL_GAP_LOCK, row.GapLocked ? wxS( "1" ) : wxString() );
            m_grid->SetReadOnly( r, COL_GAP, false );
            m_grid->SetReadOnly( r, COL_GAP_LOCK, false );
        }
        else
        {
            m_grid->SetCellValue( r, COL_GAP, wxEmptyString );
            m_grid->SetCellValue( r, COL_GAP_LOCK, wxEmptyString );
            m_grid->SetReadOnly( r, COL_GAP, true );
            m_grid->SetReadOnly( r, COL_GAP_LOCK, true );
        }

        m_grid->SetCellValue( r, COL_Z, row.Impedance ? FormatOhms( *row.Impedance ) : wxString() );
        m_grid->SetCellValue( r, COL_DELAY,
                              row.DelayPsPerMm ? wxString::Format( wxS( "%.2f ps/mm" ), *row.DelayPsPerMm )
                                               : wxString() );
        m_grid->SetCellValue( r, COL_STATUS, row.StatusText );
    }

    m_grid->AutoSizeColumns( false );

    // A single-ended profile has no gap: keep the status in view in a narrow pane
    for( int col : { COL_GAP, COL_GAP_LOCK } )
    {
        if( aView.Differential )
            m_grid->ShowCol( col );
        else
            m_grid->HideCol( col );
    }
}


void PCB_IMPEDANCE_PANEL::updateFab()
{
    m_filling = true;

    IMPEDANCE_FAB_ALLOWANCES fab;

    if( BOARD* board = m_frame->GetBoard(); board && board->GetProject() )
        fab = board->GetProject()->GetProjectFile().m_ImpedanceData.Fab;

    m_etch->SetValue( fab.EtchReduction );
    m_maskOver->SetValue( fab.MaskOverTrace );
    m_maskBetween->SetValue( fab.MaskBetweenTraces );

    m_filling = false;
}


void PCB_IMPEDANCE_PANEL::runSolve()
{
    BOARD* board = m_frame->GetBoard();

    if( !m_model || m_profile.IsEmpty() || !board )
        return;

    const IMPEDANCE_PROFILE_VIEW view = m_model->View( m_profile, {} );
    const bool                   apply = view.Managed && view.Auto;

    IMPEDANCE_RECOMPUTE            recompute( *board );
    std::vector<IMPEDANCE_ROW_JOB> jobs = apply ? recompute.PlanJobs( true, m_profile )
                                                : recompute.PlanEvaluation( m_profile );
    const wxString                 fingerprint = recompute.Impedance()->GetFingerprint();
    const uint64_t                 generation = ++m_solveGeneration;
    const wxString                 profile = m_profile;

    m_profileGeneration[profile] = generation;

    {
        std::lock_guard<std::mutex> lock( m_asyncMutex );
        ++m_asyncInFlight;
    }

    recompute.SolveAllAsync( std::move( jobs ),
            [this, generation, profile, apply, fingerprint]( std::vector<IMPEDANCE_ROW_SOLUTION> aSolutions )
            {
                std::lock_guard<std::mutex> lock( m_asyncMutex );

                if( !m_closing )
                {
                    CallAfter(
                            [this, generation, profile, apply, fingerprint,
                             solutions = std::move( aSolutions )]() mutable
                            {
                                onSolved( generation, profile, apply, fingerprint, std::move( solutions ) );
                            } );
                }

                --m_asyncInFlight;
                m_asyncIdle.notify_all();
            } );
}


void PCB_IMPEDANCE_PANEL::onSolved( uint64_t aGeneration, const wxString& aProfile, bool aApply,
                                    const wxString& aFingerprint, std::vector<IMPEDANCE_ROW_SOLUTION> aSolutions )
{
    BOARD* board = m_frame->GetBoard();

    if( aGeneration <= m_boardGeneration || !m_model || !board || !board->GetProject() )
        return;

    // Only the profile's latest solve counts.  Switching to another profile doesn't drop it: an
    // edit's solve must still be applied
    auto latest = m_profileGeneration.find( aProfile );

    if( latest == m_profileGeneration.end() || latest->second != aGeneration )
        return;

    if( aApply )
    {
        PROJECT_FILE&    file = board->GetProject()->GetProjectFile();
        TUNING_PROFILES* profiles = file.TuningProfileParameters().get();

        if( profiles )
        {
            const std::vector<TUNING_PROFILE>         profilesBefore = profiles->GetTuningProfiles();
            const std::vector<IMPEDANCE_PROFILE_DATA> dataBefore = file.m_ImpedanceData.Profiles;

            IMPEDANCE_RECOMPUTE::Apply( aSolutions, aFingerprint, *profiles, file.m_ImpedanceData );

            // Only a real change marks the board modified (showing a profile changes nothing)
            if( profiles->GetTuningProfiles() != profilesBefore || file.m_ImpedanceData.Profiles != dataBefore )
                m_frame->ApplyImpedanceProfileEdits();
        }
    }

    if( aProfile == m_profile )
    {
        m_latest = std::move( aSolutions );
        showProfile();
    }
}


void PCB_IMPEDANCE_PANEL::afterEdit()
{
    m_frame->ApplyImpedanceProfileEdits();
    rebuildProfileChoice();
    showProfile();
    runSolve();
}


void PCB_IMPEDANCE_PANEL::OnSelectionChanged( const std::vector<const PCB_TRACK*>& aTracks )
{
    std::shared_ptr<const BOARD_IMPEDANCE> impedance = m_frame->GetBoardImpedance();

    m_groups = impedance ? GroupSelectedTracks( *impedance, aTracks ) : std::vector<IMPEDANCE_SELECTION_GROUP>();
    fillSelection();
}


void PCB_IMPEDANCE_PANEL::OnImpedanceResults()
{
    if( m_frame->ImpedancePanelShown() )
        fillSelection();
}


void PCB_IMPEDANCE_PANEL::fillSelection()
{
    BOARD*           board = m_frame->GetBoard();
    IMPEDANCE_CACHE& cache = m_frame->GetImpedanceCache();

    m_selectionWindow->Freeze();
    m_selectionSizer->Clear( true );

    if( m_groups.empty() )
    {
        m_selectionSizer->Add( new wxStaticText( m_selectionWindow, wxID_ANY, _( "No tracks selected" ) ), 0 );

        for( int i = 1; i < 5; ++i )
            m_selectionSizer->AddSpacer( 0 );
    }

    const wxColour dim = wxSystemSettings::GetColour( wxSYS_COLOUR_GRAYTEXT );

    for( size_t i = 0; i < m_groups.size() && i < MAX_GROUPS; ++i )
    {
        const IMPEDANCE_SELECTION_GROUP& g = m_groups[i];

        wxString what = g.Nets + wxS( "  " ) + ( board ? board->GetLayerName( g.Layer ) : wxString() ) + wxS( "  " )
                        + formatMm( g.Width );

        if( g.TrackCount > 1 )
            what += wxString::Format( wxS( " (%d)" ), g.TrackCount );

        const std::optional<LINE_IMPEDANCE> result = cache.Get( g.Key );
        std::optional<double>               z;

        if( result && result->valid )
            z = ( g.Differential && g.Gap ) ? result->zdiff : std::optional<double>( result->z0 );

        wxString value = !result ? BUSY_TEXT : z ? FormatOhms( *z ) : NONE_TEXT;
        wxString percent, target;
        std::optional<IMPEDANCE_METER_STATE> meter;

        if( g.Profile.IsEmpty() )
        {
            target = _( "no profile" );
        }
        else if( g.Uncoupled )
        {
            target = _( "uncoupled" );
        }
        else if( g.Target > 0.0 )
        {
            target = wxString::Format( _( "target %g " ), g.Target ) + wxString::FromUTF8( "\xC2\xB1" )
                     + wxString::Format( wxS( "%g" ), g.Target * g.TolerancePct / 100.0 );

            if( z )
            {
                meter = ComputeImpedanceMeter( *z, g.Target, g.TolerancePct );
                percent = FormatPercentOff( meter->PercentOff );
            }
        }

        wxStaticText* whatText = new wxStaticText( m_selectionWindow, wxID_ANY, what );
        whatText->SetToolTip( result && !result->valid ? result->error : wxString() );
        m_selectionSizer->Add( whatText, 0, wxALIGN_CENTER_VERTICAL );
        m_selectionSizer->Add( new wxStaticText( m_selectionWindow, wxID_ANY, value ), 0, wxALIGN_CENTER_VERTICAL );

        if( !g.Profile.IsEmpty() && !g.Uncoupled && g.Target > 0.0 )
        {
            IMPEDANCE_BAR_CTRL* bar = new IMPEDANCE_BAR_CTRL( m_selectionWindow );
            bar->SetState( meter );
            m_selectionSizer->Add( bar, 0, wxALIGN_CENTER_VERTICAL );
        }
        else
        {
            m_selectionSizer->AddSpacer( 0 );
        }

        m_selectionSizer->Add( new wxStaticText( m_selectionWindow, wxID_ANY, percent ), 0, wxALIGN_CENTER_VERTICAL );

        wxStaticText* targetText = new wxStaticText( m_selectionWindow, wxID_ANY, target );

        if( g.Profile.IsEmpty() || g.Uncoupled )
            targetText->SetForegroundColour( dim );

        m_selectionSizer->Add( targetText, 0, wxALIGN_CENTER_VERTICAL );
    }

    if( m_groups.size() > MAX_GROUPS )
    {
        m_selectionSizer->Add( new wxStaticText( m_selectionWindow, wxID_ANY,
                                                 wxString::Format( _( "and %d more" ),
                                                                   (int) ( m_groups.size() - MAX_GROUPS ) ) ),
                               0 );

        for( int i = 1; i < 5; ++i )
            m_selectionSizer->AddSpacer( 0 );
    }

    m_selectionWindow->FitInside();
    m_selectionWindow->Layout();
    m_selectionWindow->Thaw();
}


PCB_LAYER_ID PCB_IMPEDANCE_PANEL::rowLayer( int aRow ) const
{
    return aRow >= 0 && aRow < (int) m_rowLayers.size() ? m_rowLayers[aRow] : UNDEFINED_LAYER;
}


PCB_LAYER_ID PCB_IMPEDANCE_PANEL::layerFromName( const wxString& aName ) const
{
    BOARD* board = m_frame->GetBoard();

    if( !board || aName.IsEmpty() || aName == NONE_TEXT )
        return UNDEFINED_LAYER;

    const int layer = board->GetLayerID( aName );
    return IsCopperLayer( layer ) ? ToLAYER_ID( layer ) : UNDEFINED_LAYER;
}


void PCB_IMPEDANCE_PANEL::onProfileChoice( wxCommandEvent& aEvent )
{
    if( m_filling )
        return;

    m_profile = m_profileChoice->GetStringSelection();
    m_latest.clear();
    showProfile();
    runSolve();
}


void PCB_IMPEDANCE_PANEL::onNewProfile( wxCommandEvent& aEvent )
{
    if( !m_model )
        return;

    wxTextEntryDialog dlg( this, _( "Name of the new impedance profile:" ), _( "New Impedance Profile" ) );

    if( dlg.ShowModal() != wxID_OK )
        return;

    const wxString name = dlg.GetValue().Trim( true ).Trim( false );

    if( !m_model->AddProfile( name, TUNING_PROFILE::PROFILE_TYPE::SINGLE, 50.0 ) )
    {
        DisplayErrorMessage( this, wxString::Format( _( "Can't add a profile named '%s'." ), name ),
                             _( "The name is empty or already used." ) );
        return;
    }

    m_profile = name;
    m_latest.clear();
    afterEdit();
}


void PCB_IMPEDANCE_PANEL::onDuplicateProfile( wxCommandEvent& aEvent )
{
    if( !m_model || m_profile.IsEmpty() )
        return;

    wxTextEntryDialog dlg( this, _( "Name of the copy:" ), _( "Duplicate Impedance Profile" ),
                           m_profile + wxS( " " ) + _( "copy" ) );

    if( dlg.ShowModal() != wxID_OK )
        return;

    const wxString              name = dlg.GetValue().Trim( true ).Trim( false );
    const std::vector<wxString> names = m_model->ProfileNames();

    if( name.IsEmpty() || std::find( names.begin(), names.end(), name ) != names.end() )
    {
        DisplayErrorMessage( this, wxString::Format( _( "Can't add a profile named '%s'." ), name ),
                             _( "The name is empty or already used." ) );
        return;
    }

    m_model->DuplicateProfile( m_profile, name );
    m_profile = name;
    m_latest.clear();
    afterEdit();
}


void PCB_IMPEDANCE_PANEL::onDeleteProfile( wxCommandEvent& aEvent )
{
    if( !m_model || m_profile.IsEmpty() )
        return;

    if( !IsOK( this, wxString::Format( _( "Delete the impedance profile '%s'?" ), m_profile ) ) )
        return;

    if( m_model->DeleteProfile( m_profile ) )
    {
        m_profile.clear();
        m_latest.clear();
        afterEdit();
    }
}


void PCB_IMPEDANCE_PANEL::onType( wxCommandEvent& aEvent )
{
    if( m_filling || !m_model || m_profile.IsEmpty() )
        return;

    m_model->SetType( m_profile, m_diffRadio->GetValue() ? TUNING_PROFILE::PROFILE_TYPE::DIFFERENTIAL
                                                         : TUNING_PROFILE::PROFILE_TYPE::SINGLE );
    afterEdit();
}


void PCB_IMPEDANCE_PANEL::onTargetOrTolerance()
{
    if( m_filling || !m_model || m_profile.IsEmpty() )
        return;

    const IMPEDANCE_PROFILE_VIEW view = m_model->View( m_profile, {} );
    bool                         edited = false;
    double                       value = 0.0;

    if( m_targetCtrl->GetValue().ToDouble( &value ) && value > 0.0 && value != view.Target )
    {
        m_model->SetTarget( m_profile, value );
        edited = true;
    }

    if( m_toleranceCtrl->GetValue().ToDouble( &value ) && value > 0.0 && value != view.TolerancePct )
    {
        m_model->SetTolerance( m_profile, value );
        edited = true;
    }

    if( edited )
        afterEdit();
    else
        showProfile();     // put back what didn't parse
}


void PCB_IMPEDANCE_PANEL::onAuto( wxCommandEvent& aEvent )
{
    if( m_filling || !m_model || m_profile.IsEmpty() )
        return;

    m_model->SetAuto( m_profile, m_autoCheck->GetValue() );
    afterEdit();
}


void PCB_IMPEDANCE_PANEL::onBannerOk( wxCommandEvent& aEvent )
{
    if( m_model )
        m_model->AcknowledgeChanges();

    m_frame->ClearImpedanceChanges();
    showProfile();
}


void PCB_IMPEDANCE_PANEL::onGridChanged( wxGridEvent& aEvent )
{
    if( m_filling || !m_model || m_profile.IsEmpty() )
        return;

    const int          row = aEvent.GetRow();
    const PCB_LAYER_ID layer = rowLayer( row );

    if( layer == UNDEFINED_LAYER )
        return;

    switch( aEvent.GetCol() )
    {
    case COL_WIDTH:
        m_model->SetWidth( m_profile, layer, m_grid->GetUnitValue( row, COL_WIDTH ) );
        break;

    case COL_GAP:
        m_model->SetGap( m_profile, layer, m_grid->GetUnitValue( row, COL_GAP ) );
        break;

    case COL_WIDTH_LOCK:
        if( m_grid->GetCellValue( row, COL_WIDTH_LOCK ) == wxS( "1" ) )
            m_model->SetWidth( m_profile, layer, m_grid->GetUnitValue( row, COL_WIDTH ) );
        else
            m_model->Unlock( m_profile, layer, true );

        break;

    case COL_GAP_LOCK:
        if( m_grid->GetCellValue( row, COL_GAP_LOCK ) == wxS( "1" ) )
            m_model->SetGap( m_profile, layer, m_grid->GetUnitValue( row, COL_GAP ) );
        else
            m_model->Unlock( m_profile, layer, false );

        break;

    case COL_TOP_REF:
    case COL_BOTTOM_REF:
        m_model->SetReferences( m_profile, layer,
                                { layerFromName( m_grid->GetCellValue( row, COL_TOP_REF ) ),
                                  layerFromName( m_grid->GetCellValue( row, COL_BOTTOM_REF ) ) } );
        break;

    default:
        return;
    }

    // Rebuilding the grid from inside its own event is unsafe: do it afterwards
    CallAfter( [this]() { afterEdit(); } );
}


void PCB_IMPEDANCE_PANEL::onAddRow( wxCommandEvent& aEvent )
{
    BOARD* board = m_frame->GetBoard();

    if( !m_model || m_profile.IsEmpty() || !board )
        return;

    wxArrayString             names;
    std::vector<PCB_LAYER_ID> layers;

    for( PCB_LAYER_ID layer : board->GetEnabledLayers().CuStack() )
    {
        if( std::find( m_rowLayers.begin(), m_rowLayers.end(), layer ) == m_rowLayers.end() )
        {
            names.Add( board->GetLayerName( layer ) );
            layers.push_back( layer );
        }
    }

    if( layers.empty() )
        return;

    wxSingleChoiceDialog dlg( this, _( "Copper layer:" ), _( "Add Row" ), names );

    if( dlg.ShowModal() != wxID_OK )
        return;

    m_model->AddRow( m_profile, layers[dlg.GetSelection()] );
    afterEdit();
}


void PCB_IMPEDANCE_PANEL::onRemoveRow( wxCommandEvent& aEvent )
{
    if( !m_model || m_profile.IsEmpty() )
        return;

    const PCB_LAYER_ID layer = rowLayer( m_grid->GetGridCursorRow() );

    if( layer == UNDEFINED_LAYER )
        return;

    m_model->RemoveRow( m_profile, layer );
    afterEdit();
}


void PCB_IMPEDANCE_PANEL::onFabChanged()
{
    BOARD* board = m_frame->GetBoard();

    if( m_filling || !m_model || !board || !board->GetProject() )
        return;

    IMPEDANCE_FAB_ALLOWANCES fab;
    fab.EtchReduction = std::max( 0, (int) m_etch->GetValue() );
    fab.MaskOverTrace = std::max( 0, (int) m_maskOver->GetValue() );
    fab.MaskBetweenTraces = std::max( 0, (int) m_maskBetween->GetValue() );

    if( fab == board->GetProject()->GetProjectFile().m_ImpedanceData.Fab )
        return;

    const std::vector<wxString> toSolve = m_model->SetFabAllowances( fab );

    m_frame->ApplyImpedanceProfileEdits();

    // The allowances are part of the stackup fingerprint: recompute like a stackup change
    if( !toSolve.empty() )
        m_frame->UpdateImpedanceProfiles( false );

    updateFab();
    showProfile();
    runSolve();
    fillSelection();
}


void PCB_IMPEDANCE_PANEL::onFabReset( wxCommandEvent& aEvent )
{
    const IMPEDANCE_FAB_ALLOWANCES jlc;

    m_filling = true;
    m_etch->SetValue( jlc.EtchReduction );
    m_maskOver->SetValue( jlc.MaskOverTrace );
    m_maskBetween->SetValue( jlc.MaskBetweenTraces );
    m_filling = false;

    onFabChanged();
}


void PCB_IMPEDANCE_PANEL::onRoutingMeter( wxCommandEvent& aEvent )
{
    m_frame->GetPcbNewSettings()->m_Impedance.show_routing_meter = m_routingMeterCheck->GetValue();
}
