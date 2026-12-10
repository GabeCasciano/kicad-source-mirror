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

#include <dialogs/dialog_si_reflection.h>

#include <algorithm>
#include <cmath>
#include <set>

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/ffile.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/sizer.h>
#include <wx/splitter.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <board.h>
#include <footprint.h>
#include <netinfo.h>
#include <pad.h>
#include <pcb_edit_frame.h>
#include <project.h>
#include <si/si_ibis_provider.h>
#include <si/si_line_params.h>
#include <si/si_models.h>
#include <si/si_netlist_writer.h>
#include <si/si_spice_client.h>
#include <widgets/grid_text_button_helpers.h>
#include <widgets/mathplot.h>
#include <widgets/net_selector.h>
#include <widgets/wx_grid.h>
#include <widgets/wx_infobar.h>
#include <widgets/wx_progress_reporters.h>


const wxString DIALOG_SI_REFLECTION::WINDOW_NAME = wxS( "DialogSiReflection" );


namespace
{

// Non-ASCII text stays out of _(): a narrow literal converts through the C library's locale,
// and gives an empty string where that isn't UTF-8
const wxString OHM = wxS( "Ω" );


enum ENDPOINT_COL
{
    COL_PAD = 0,
    COL_ROLE,
    COL_MODEL,
    COL_R,
    COL_CIN,
    COL_RDIFF,
    COL_VTERM,
    COL_IBIS_FILE,
    COL_IBIS_COMPONENT,
    COL_IBIS_MODEL,
    COL_CORNER,
    COL_COUNT
};


enum METRICS_COL
{
    MCOL_PROBE = 0,
    MCOL_DELAY,
    MCOL_OVERSHOOT,
    MCOL_RINGBACK,
    MCOL_SETTLING,
    MCOL_COUNT
};


wxArrayString roleNames()
{
    return { _( "Driver" ), _( "Receiver" ), _( "Off" ) };
}


wxArrayString modelNames()
{
    return { _( "Simple" ), _( "IBIS" ) };
}


wxArrayString cornerNames()
{
    return { wxS( "typ" ), wxS( "min" ), wxS( "max" ) };
}


/// A number for a cell: up to 6 significant digits, C locale
wxString formatNumber( double aValue )
{
    return wxString::FromCDouble( aValue );
}


/// "33", "4.7k", "100n": SI prefixes, readable by SiParseComponentValue
wxString formatValue( double aValue )
{
    static const struct
    {
        double      scale;
        const char* prefix;
    } prefixes[] = { { 1e9, "G" }, { 1e6, "M" }, { 1e3, "k" }, { 1, "" },
                     { 1e-3, "m" }, { 1e-6, "u" }, { 1e-9, "n" }, { 1e-12, "p" } };

    if( aValue == 0.0 || !std::isfinite( aValue ) )
        return formatNumber( aValue );

    for( const auto& p : prefixes )
    {
        if( std::fabs( aValue ) >= p.scale * 0.9999999 )
            return formatNumber( aValue / p.scale ) + wxString( p.prefix );
    }

    return formatNumber( aValue );
}


/// A plain number, in the C locale or the user's; false for anything else
bool parseNumber( const wxString& aText, double* aValue )
{
    wxString text = aText;
    text.Trim().Trim( false );

    return !text.IsEmpty() && ( text.ToCDouble( aValue ) || text.ToDouble( aValue ) )
           && std::isfinite( *aValue );
}


wxString formatTime( double aSeconds )
{
    if( !std::isfinite( aSeconds ) )
        return wxS( "—" );

    return wxString::Format( wxS( "%.3f ns" ), aSeconds * 1e9 );
}


wxString formatPercent( double aPct )
{
    if( !std::isfinite( aPct ) )
        return wxS( "—" );

    return wxString::Format( wxS( "%.1f %%" ), aPct );
}


/// A linear axis whose tick labels carry just enough decimals for the tick spacing
template <typename T_PARENT>
class SI_SCALE : public T_PARENT
{
public:
    SI_SCALE( const wxString& aName, int aFlags ) :
            T_PARENT( aName, aFlags, false )
    {}

private:
    void formatLabels() override
    {
        std::vector<mpScaleBase::TICK_LABEL>& labels = T_PARENT::m_tickLabels;
        double                                step = 0;

        for( size_t i = 1; i < labels.size(); ++i )
            step = std::max( step, std::fabs( labels[i].pos - labels[i - 1].pos ) );

        int digits = 2;

        if( step > 0 )
        {
            // Enough decimals for the step itself (0.8 → 1, 0.25 → 2, 0.1833 → 3), within reason
            int first = std::max( 0, (int) -std::floor( std::log10( step ) + 1e-9 ) );

            for( digits = first; digits < first + 2 && digits < 6; ++digits )
            {
                double scaled = step * std::pow( 10.0, digits );

                if( std::fabs( scaled - std::round( scaled ) ) < 1e-3 * scaled )
                    break;
            }
        }

        for( mpScaleBase::TICK_LABEL& label : labels )
        {
            double pos = std::fabs( label.pos ) < step * 1e-6 ? 0.0 : label.pos;

            label.label = wxString::Format( wxS( "%.*f" ), digits, pos );
            label.visible = true;
        }
    }
};


/// Widen @a aGrid's columns to show their labels too
void sizeColumns( WX_GRID* aGrid )
{
    aGrid->AutoSizeColumns( false );

    for( int col = 0; col < aGrid->GetNumberCols(); ++col )
        aGrid->SetColSize( col, aGrid->GetVisibleWidth( col, true, true, false ) );
}


const wxColour TRACE_COLOURS[] = { wxColour( 31, 119, 180 ),  wxColour( 255, 127, 14 ), wxColour( 44, 160, 44 ),
                                   wxColour( 214, 39, 40 ),   wxColour( 148, 103, 189 ), wxColour( 140, 86, 75 ),
                                   wxColour( 227, 119, 194 ), wxColour( 23, 190, 207 ) };


wxString safeFileName( const wxString& aName )
{
    wxString name = aName;

    for( wxUniChar c : wxFileName::GetForbiddenChars() + wxS( "/\\{}" ) )
        name.Replace( wxString( c ), wxS( "_" ) );

    return name.IsEmpty() ? wxString( wxS( "net" ) ) : name;
}

} // namespace


DIALOG_SI_REFLECTION::DIALOG_SI_REFLECTION( PCB_EDIT_FRAME* aFrame, const wxString& aNet ) :
        DIALOG_SHIM( aFrame, wxID_ANY, _( "Reflection Analysis" ), wxDefaultPosition, wxDefaultSize,
                     wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxMAXIMIZE_BOX | wxMINIMIZE_BOX, WINDOW_NAME ),
        m_frame( aFrame ),
        m_net( aNet ),
        m_session( *aFrame->GetBoard(), aFrame->Prj() )
{
    m_ibisDir = aFrame->Prj().GetProjectPath();

    buildLayout();

    Bind( wxEVT_CLOSE_WINDOW, &DIALOG_SI_REFLECTION::onClose, this );

    if( !aNet.IsEmpty() )
        loadNet( aNet, false );
    else
        setupToControls();

    finishDialogSettings();
}


void DIALOG_SI_REFLECTION::buildLayout()
{
    wxBoxSizer* mainSizer = new wxBoxSizer( wxVERTICAL );

    m_infoBar = new WX_INFOBAR( this );
    mainSizer->Add( m_infoBar, 0, wxEXPAND, 0 );

    // Net, pair and chain
    wxBoxSizer* netSizer = new wxBoxSizer( wxHORIZONTAL );
    netSizer->Add( new wxStaticText( this, wxID_ANY, _( "Net:" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 5 );

    m_netSelector = new NET_SELECTOR( this, wxID_ANY, wxDefaultPosition, wxSize( 220, -1 ) );
    m_netSelector->SetNetInfo( &m_frame->GetBoard()->GetNetInfo() );
    netSizer->Add( m_netSelector, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10 );

    m_diffPair = new wxCheckBox( this, wxID_ANY, _( "Differential pair" ) );
    netSizer->Add( m_diffPair, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 15 );

    m_chainLabel = new wxStaticText( this, wxID_ANY, wxEmptyString );
    netSizer->Add( m_chainLabel, 1, wxALIGN_CENTER_VERTICAL, 0 );
    mainSizer->Add( netSizer, 0, wxEXPAND | wxALL, 5 );

    // Endpoints and series parts
    wxBoxSizer* gridSizer = new wxBoxSizer( wxHORIZONTAL );

    m_endpointGrid = new WX_GRID( this, wxID_ANY );
    m_endpointGrid->CreateGrid( 0, COL_COUNT );
    m_endpointGrid->SetColLabelValue( COL_PAD, _( "Pad" ) );
    m_endpointGrid->SetColLabelValue( COL_ROLE, _( "Role" ) );
    m_endpointGrid->SetColLabelValue( COL_MODEL, _( "Model" ) );
    m_endpointGrid->SetColLabelValue( COL_R, wxString::Format( _( "Rs / R term (%s)" ), OHM ) );
    m_endpointGrid->SetColLabelValue( COL_CIN, _( "C in (pF)" ) );
    m_endpointGrid->SetColLabelValue( COL_RDIFF, wxString::Format( _( "R diff (%s)" ), OHM ) );
    m_endpointGrid->SetColLabelValue( COL_VTERM, _( "V term" ) );
    m_endpointGrid->SetColLabelValue( COL_IBIS_FILE, _( "IBIS file" ) );
    m_endpointGrid->SetColLabelValue( COL_IBIS_COMPONENT, _( "IBIS component" ) );
    m_endpointGrid->SetColLabelValue( COL_IBIS_MODEL, _( "IBIS model" ) );
    m_endpointGrid->SetColLabelValue( COL_CORNER, _( "Corner" ) );
    m_endpointGrid->HideRowLabels();
    m_endpointGrid->SetColLabelSize( wxGRID_AUTOSIZE );

    wxGridCellAttr* attr = new wxGridCellAttr;
    attr->SetReadOnly();
    m_endpointGrid->SetColAttr( COL_PAD, attr );

    attr = new wxGridCellAttr;
    attr->SetEditor( new wxGridCellChoiceEditor( roleNames() ) );
    m_endpointGrid->SetColAttr( COL_ROLE, attr );

    attr = new wxGridCellAttr;
    attr->SetEditor( new wxGridCellChoiceEditor( modelNames() ) );
    m_endpointGrid->SetColAttr( COL_MODEL, attr );

    attr = new wxGridCellAttr;
    attr->SetEditor( new GRID_CELL_PATH_EDITOR( this, m_endpointGrid, &m_ibisDir,
                                                _( "IBIS files" ) + wxS( " (*.ibs)|*.ibs;*.IBS" ), true,
                                                m_frame->Prj().GetProjectPath() ) );
    m_endpointGrid->SetColAttr( COL_IBIS_FILE, attr );

    attr = new wxGridCellAttr;
    attr->SetEditor( new wxGridCellChoiceEditor( cornerNames() ) );
    m_endpointGrid->SetColAttr( COL_CORNER, attr );

    m_endpointGrid->SetMinSize( wxSize( 820, 120 ) );
    m_endpointGrid->Bind( wxEVT_GRID_CELL_CHANGED, &DIALOG_SI_REFLECTION::onEndpointChanged, this );
    gridSizer->Add( m_endpointGrid, 4, wxEXPAND | wxRIGHT, 5 );

    m_seriesGrid = new WX_GRID( this, wxID_ANY );
    m_seriesGrid->CreateGrid( 0, 2 );
    m_seriesGrid->SetColLabelValue( 0, _( "Ref" ) );
    m_seriesGrid->SetColLabelValue( 1, _( "Value" ) );
    m_seriesGrid->HideRowLabels();
    m_seriesGrid->SetColLabelSize( wxGRID_AUTOSIZE );

    attr = new wxGridCellAttr;
    attr->SetReadOnly();
    m_seriesGrid->SetColAttr( 0, attr );
    m_seriesGrid->SetMinSize( wxSize( 160, 120 ) );
    gridSizer->Add( m_seriesGrid, 1, wxEXPAND, 0 );

    mainSizer->Add( gridSizer, 0, wxEXPAND | wxLEFT | wxRIGHT, 5 );

    // Stimulus and buttons
    wxBoxSizer* stimSizer = new wxBoxSizer( wxHORIZONTAL );

    m_edge = new wxChoice( this, wxID_ANY );
    m_edge->Append( _( "Rising" ) );
    m_edge->Append( _( "Falling" ) );
    stimSizer->Add( m_edge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10 );

    stimSizer->Add( new wxStaticText( this, wxID_ANY, _( "V high (V):" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 3 );
    m_vHigh = new wxTextCtrl( this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize( 60, -1 ) );
    stimSizer->Add( m_vHigh, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10 );

    stimSizer->Add( new wxStaticText( this, wxID_ANY, _( "t_r 10-90 % (ps):" ) ), 0,
                    wxALIGN_CENTER_VERTICAL | wxRIGHT, 3 );
    m_tr = new wxTextCtrl( this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize( 70, -1 ) );
    stimSizer->Add( m_tr, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10 );

    m_copperLoss = new wxCheckBox( this, wxID_ANY, _( "Copper loss" ) );
    stimSizer->Add( m_copperLoss, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10 );

    stimSizer->AddStretchSpacer();

    m_runButton = new wxButton( this, wxID_ANY, _( "Run" ) );
    stimSizer->Add( m_runButton, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 5 );

    m_exportButton = new wxButton( this, wxID_ANY, _( "Export Netlist..." ) );
    stimSizer->Add( m_exportButton, 0, wxALIGN_CENTER_VERTICAL, 0 );

    mainSizer->Add( stimSizer, 0, wxEXPAND | wxALL, 5 );

    // Plot
    m_plot = new mpWindow( this, wxID_ANY );
    m_plot->SetMinSize( wxSize( 700, 300 ) );
    m_plot->LimitView( true );
    m_plot->SetMargins( 30, 70, 45, 70 );
    m_plot->SetColourTheme( wxSystemSettings::GetColour( wxSYS_COLOUR_WINDOW ),
                            wxSystemSettings::GetColour( wxSYS_COLOUR_WINDOWTEXT ),
                            wxSystemSettings::GetColour( wxSYS_COLOUR_GRAYTEXT ) );

    m_axisX = new SI_SCALE<mpScaleX>( _( "Time (ns)" ), mpALIGN_BOTTOM );
    m_axisX->SetNameAlign( mpALIGN_BOTTOM );
    m_plot->AddLayer( m_axisX );

    m_axisY = new SI_SCALE<mpScaleY>( _( "Voltage (V)" ), mpALIGN_LEFT );
    m_axisY->SetNameAlign( mpALIGN_LEFT );
    m_plot->AddLayer( m_axisY );

    // Inside the plot area, clear of the axis names
    m_legend = new mpInfoLegend( wxRect( 85, 40, 200, 40 ), wxTRANSPARENT_BRUSH );
    m_legend->SetVisible( false );
    m_plot->AddLayer( m_legend );

    m_plot->EnableDoubleBuffer( true );
    m_plot->UpdateAll();
    mainSizer->Add( m_plot, 1, wxEXPAND | wxLEFT | wxRIGHT, 5 );

    // Metrics and log
    wxBoxSizer* resultSizer = new wxBoxSizer( wxHORIZONTAL );

    m_metricsGrid = new WX_GRID( this, wxID_ANY );
    m_metricsGrid->CreateGrid( 0, MCOL_COUNT );
    m_metricsGrid->SetColLabelValue( MCOL_PROBE, _( "Probe" ) );
    m_metricsGrid->SetColLabelValue( MCOL_DELAY, _( "Delay" ) );
    m_metricsGrid->SetColLabelValue( MCOL_OVERSHOOT, _( "Overshoot" ) );
    m_metricsGrid->SetColLabelValue( MCOL_RINGBACK, _( "Ringback" ) );
    m_metricsGrid->SetColLabelValue( MCOL_SETTLING, wxString::Format( _( "Settling %s5 %%" ), wxS( "±" ) ) );
    m_metricsGrid->HideRowLabels();
    m_metricsGrid->EnableEditing( false );
    m_metricsGrid->SetColLabelSize( wxGRID_AUTOSIZE );
    m_metricsGrid->SetMinSize( wxSize( 420, 110 ) );
    resultSizer->Add( m_metricsGrid, 1, wxEXPAND | wxRIGHT, 5 );

    m_log = new wxTextCtrl( this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize( 300, 110 ),
                            wxTE_MULTILINE | wxTE_READONLY | wxTE_DONTWRAP );
    resultSizer->Add( m_log, 1, wxEXPAND, 0 );

    mainSizer->Add( resultSizer, 0, wxEXPAND | wxALL, 5 );

    // Close
    wxBoxSizer* buttonSizer = new wxBoxSizer( wxHORIZONTAL );
    buttonSizer->AddStretchSpacer();
    wxButton* closeButton = new wxButton( this, wxID_CLOSE, _( "Close" ) );
    buttonSizer->Add( closeButton, 0, 0, 0 );
    mainSizer->Add( buttonSizer, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 5 );

    SetSizer( mainSizer );
    Layout();
    mainSizer->Fit( this );

    m_netSelector->Bind( FILTERED_ITEM_SELECTED, &DIALOG_SI_REFLECTION::onNetSelected, this );
    m_diffPair->Bind( wxEVT_CHECKBOX, &DIALOG_SI_REFLECTION::onDiffPair, this );
    m_runButton->Bind( wxEVT_BUTTON, &DIALOG_SI_REFLECTION::onRun, this );
    m_exportButton->Bind( wxEVT_BUTTON, &DIALOG_SI_REFLECTION::onExport, this );
    closeButton->Bind( wxEVT_BUTTON, &DIALOG_SI_REFLECTION::onCloseButton, this );
}


void DIALOG_SI_REFLECTION::SetNet( const wxString& aNet )
{
    if( aNet.IsEmpty() )
        return;

    loadNet( aNet, m_diffPair->GetValue() );
}


bool DIALOG_SI_REFLECTION::loadNet( const wxString& aNet, bool aDiffPair )
{
    wxString error;

    m_infoBar->Dismiss();
    clearResults();

    if( !m_session.SetNet( aNet, aDiffPair, &error ) )
    {
        showError( error );

        // Keep what was shown before, if anything (as the board is now)
        if( m_haveNet && !m_session.Refresh( nullptr ) )
            m_haveNet = false;

        if( m_haveNet )
        {
            m_netSelector->SetSelectedNet( m_session.Setup().net );
            m_diffPair->SetValue( m_session.Setup().diffPair );
        }
        else
        {
            m_diffPair->SetValue( aDiffPair );
        }

        setupToControls();
        return false;
    }

    m_haveNet = true;
    m_net = m_session.Setup().net;

    for( const wxString& warning : m_session.Warnings() )
        appendLog( warning );

    setupToControls();
    return true;
}


void DIALOG_SI_REFLECTION::setupToControls()
{
    const SI_SETUP& setup = m_session.Setup();

    if( m_haveNet )
        m_netSelector->SetSelectedNet( setup.net );
    else if( !m_net.IsEmpty() )
        m_netSelector->SetSelectedNet( m_net );

    m_diffPair->SetValue( m_haveNet ? setup.diffPair : m_diffPair->GetValue() );
    m_chainLabel->SetLabel( m_haveNet ? chainText() : wxString() );

    m_edge->SetSelection( setup.rising ? 0 : 1 );
    m_vHigh->SetValue( formatNumber( setup.vHigh ) );
    m_tr->SetValue( formatNumber( std::round( setup.tr * 1e12 * 1000 ) / 1000 ) );
    m_copperLoss->SetValue( setup.copperLoss );

    fillEndpointGrid();
    fillSeriesGrid();
    m_shownSignature = m_haveNet ? boardSignature() : wxString();

    m_runButton->Enable( m_haveNet );
    m_exportButton->Enable( m_haveNet );
}


void DIALOG_SI_REFLECTION::fillEndpointGrid()
{
    const SI_SETUP& setup = m_session.Setup();
    const bool      pair = setup.diffPair;

    m_endpointGrid->ClearRows();

    if( !m_haveNet )
        return;

    m_endpointGrid->AppendRows( (int) setup.endpoints.size() );

    wxColour disabled = wxSystemSettings::GetColour( wxSYS_COLOUR_BTNFACE );

    for( int row = 0; row < (int) setup.endpoints.size(); ++row )
    {
        const SI_ENDPOINT& ep = setup.endpoints[row];
        const bool         driver = ep.role == SI_ROLE::DRIVER;
        const bool         receiver = ep.role == SI_ROLE::RECEIVER;
        const bool         ibis = ep.kind == SI_MODEL_KIND::IBIS;

        m_endpointGrid->SetCellValue( row, COL_PAD, ep.pad );
        m_endpointGrid->SetCellValue( row, COL_ROLE, roleNames()[(int) ep.role] );
        m_endpointGrid->SetCellValue( row, COL_MODEL, modelNames()[ibis ? 1 : 0] );

        wxString r;

        if( driver && !ibis )
            r = formatNumber( ep.rs );
        else if( receiver && ep.rTerm )
            r = formatNumber( *ep.rTerm );

        m_endpointGrid->SetCellValue( row, COL_R, r );
        m_endpointGrid->SetCellValue( row, COL_CIN,
                                      receiver && !ibis ? formatNumber( ep.cIn * 1e12 ) : wxString() );
        m_endpointGrid->SetCellValue( row, COL_RDIFF,
                                      receiver && pair && ep.rDiff ? formatNumber( *ep.rDiff ) : wxString() );
        m_endpointGrid->SetCellValue( row, COL_VTERM, receiver ? formatNumber( ep.vTerm ) : wxString() );
        m_endpointGrid->SetCellValue( row, COL_IBIS_FILE, ep.ibis.file );
        m_endpointGrid->SetCellValue( row, COL_IBIS_COMPONENT, ep.ibis.component );
        m_endpointGrid->SetCellValue( row, COL_IBIS_MODEL, ep.ibis.model );
        m_endpointGrid->SetCellValue( row, COL_CORNER, ibis ? ep.ibis.corner : wxString() );

        auto setEnabled = [&]( int aCol, bool aEnabled )
        {
            m_endpointGrid->SetReadOnly( row, aCol, !aEnabled );
            m_endpointGrid->SetCellBackgroundColour( row, aCol, aEnabled ? m_endpointGrid->GetDefaultCellBackgroundColour()
                                                                         : disabled );
        };

        bool on = ep.role != SI_ROLE::OFF;

        setEnabled( COL_MODEL, on );
        setEnabled( COL_R, ( driver && !ibis ) || receiver );
        setEnabled( COL_CIN, receiver && !ibis );
        setEnabled( COL_RDIFF, receiver && pair );
        setEnabled( COL_VTERM, receiver );
        setEnabled( COL_IBIS_FILE, on && ibis );
        setEnabled( COL_IBIS_COMPONENT, on && ibis );
        setEnabled( COL_IBIS_MODEL, on && ibis );
        setEnabled( COL_CORNER, on && ibis );
    }

    sizeColumns( m_endpointGrid );
}


void DIALOG_SI_REFLECTION::fillSeriesGrid()
{
    const SI_SETUP& setup = m_session.Setup();

    m_seriesGrid->ClearRows();
    m_seriesBoardValues.clear();

    if( !m_haveNet )
        return;

    for( const SI_SERIES_PART& part : m_session.Chain().parts )
    {
        if( !part.part )
            continue;

        wxString ref = part.part->GetReference();
        m_seriesBoardValues[ref] = part.part->GetValue();

        auto     it = setup.seriesValues.find( ref );
        int      row = m_seriesGrid->GetNumberRows();

        m_seriesGrid->AppendRows( 1 );
        m_seriesGrid->SetCellValue( row, 0, ref );
        m_seriesGrid->SetCellValue( row, 1, it != setup.seriesValues.end() ? formatValue( it->second )
                                                                           : part.part->GetValue() );
    }

    sizeColumns( m_seriesGrid );
}


bool DIALOG_SI_REFLECTION::controlsToSetup( wxString* aError )
{
    auto fail = [&]( const wxString& aMessage )
    {
        *aError = aMessage;
        return false;
    };

    if( !m_endpointGrid->CommitPendingChanges() || !m_seriesGrid->CommitPendingChanges() )
        return fail( _( "Finish editing the tables first." ) );

    SI_SETUP setup = m_session.Setup();
    double   value = 0;

    for( int row = 0; row < m_endpointGrid->GetNumberRows() && row < (int) setup.endpoints.size(); ++row )
    {
        SI_ENDPOINT& ep = setup.endpoints[row];

        int role = roleNames().Index( m_endpointGrid->GetCellValue( row, COL_ROLE ) );
        int model = modelNames().Index( m_endpointGrid->GetCellValue( row, COL_MODEL ) );

        SI_ROLE       newRole = role == 0 ? SI_ROLE::DRIVER : role == 2 ? SI_ROLE::OFF : SI_ROLE::RECEIVER;
        SI_MODEL_KIND newKind = model == 1 ? SI_MODEL_KIND::IBIS : SI_MODEL_KIND::SIMPLE;

        // The value cells were laid out for the old role and model: keep the values they had
        bool changed = newRole != ep.role || newKind != ep.kind;

        ep.role = newRole;
        ep.kind = newKind;

        auto cell = [&]( int aCol )
        {
            return m_endpointGrid->GetCellValue( row, aCol ).Strip( wxString::both );
        };

        auto number = [&]( int aCol, const wxString& aWhat, double* aValue )
        {
            if( parseNumber( cell( aCol ), aValue ) )
                return true;

            *aError = wxString::Format( _( "%s: enter a number for %s." ), ep.pad, aWhat );
            return false;
        };

        if( changed )
        {
            // nothing: the row is redrawn for its new role and model
        }
        else if( ep.role == SI_ROLE::DRIVER && ep.kind == SI_MODEL_KIND::SIMPLE )
        {
            if( !number( COL_R, _( "Rs" ), &value ) )
                return false;

            if( value < 0 )
                return fail( wxString::Format( _( "%s: Rs can't be negative." ), ep.pad ) );

            ep.rs = value;
        }
        else if( ep.role == SI_ROLE::RECEIVER )
        {
            if( cell( COL_R ).IsEmpty() )
                ep.rTerm.reset();
            else if( !number( COL_R, _( "R term" ), &value ) )
                return false;
            else if( value <= 0 )
                return fail( wxString::Format( _( "%s: R term must be above 0 %s (leave it empty for none)." ),
                                               ep.pad, OHM ) );
            else
                ep.rTerm = value;

            if( ep.kind == SI_MODEL_KIND::SIMPLE && !cell( COL_CIN ).IsEmpty() )
            {
                if( !number( COL_CIN, _( "C in" ), &value ) )
                    return false;

                if( value < 0 )
                    return fail( wxString::Format( _( "%s: C in can't be negative." ), ep.pad ) );

                ep.cIn = value * 1e-12;
            }

            if( setup.diffPair )
            {
                if( cell( COL_RDIFF ).IsEmpty() )
                    ep.rDiff.reset();
                else if( !number( COL_RDIFF, _( "R diff" ), &value ) )
                    return false;
                else if( value <= 0 )
                    return fail( wxString::Format( _( "%s: R diff must be above 0 %s (leave it empty for none)." ),
                                                   ep.pad, OHM ) );
                else
                    ep.rDiff = value;
            }

            if( !cell( COL_VTERM ).IsEmpty() )
            {
                if( !number( COL_VTERM, _( "V term" ), &value ) )
                    return false;

                ep.vTerm = value;
            }
        }

        ep.ibis.file = cell( COL_IBIS_FILE );
        ep.ibis.component = cell( COL_IBIS_COMPONENT );
        ep.ibis.model = cell( COL_IBIS_MODEL );

        if( !changed && ep.role != SI_ROLE::OFF && ep.kind == SI_MODEL_KIND::IBIS )
        {
            if( ep.ibis.file.IsEmpty() )
                return fail( wxString::Format( _( "%s: choose an IBIS file." ), ep.pad ) );

            if( ep.ibis.component.IsEmpty() )
                return fail( wxString::Format( _( "%s: enter the IBIS component." ), ep.pad ) );
        }

        // The corner is only shown for IBIS endpoints; a blank one keeps what it was
        wxString corner = cell( COL_CORNER );

        if( cornerNames().Index( corner ) != wxNOT_FOUND )
            ep.ibis.corner = corner;
        else if( cornerNames().Index( ep.ibis.corner ) == wxNOT_FOUND )
            ep.ibis.corner = wxS( "typ" );
    }

    // Series values: an override only when it differs from the footprint's (as shown: the board
    // may have changed since)
    for( int row = 0; row < m_seriesGrid->GetNumberRows(); ++row )
    {
        wxString ref = m_seriesGrid->GetCellValue( row, 0 );
        wxString text = m_seriesGrid->GetCellValue( row, 1 ).Strip( wxString::both );
        auto     it = m_seriesBoardValues.find( ref );

        if( it != m_seriesBoardValues.end() && text == it->second )
        {
            setup.seriesValues.erase( ref );
            continue;
        }

        std::optional<double> parsed = SiParseComponentValue( text.ToStdString() );

        if( !parsed )
            return fail( wxString::Format( _( "Set a value for %s." ), ref ) );

        setup.seriesValues[ref] = *parsed;
    }

    // Stimulus
    setup.rising = m_edge->GetSelection() != 1;

    if( !parseNumber( m_vHigh->GetValue(), &value ) || value == 0 )
        return fail( _( "Enter a non-zero V high." ) );

    setup.vHigh = value;

    if( !parseNumber( m_tr->GetValue(), &value ) || value <= 0 )
        return fail( _( "Enter a rise time above 0 ps." ) );

    setup.tr = value * 1e-12;
    setup.copperLoss = m_copperLoss->GetValue();

    m_session.Setup() = setup;
    return true;
}


wxString DIALOG_SI_REFLECTION::boardSignature() const
{
    wxString sig;

    for( const SI_ENDPOINT& ep : m_session.Setup().endpoints )
        sig << ep.pad << wxS( ";" );

    sig << wxS( "|" );

    for( const SI_SERIES_PART& part : m_session.Chain().parts )
    {
        if( part.part )
            sig << part.part->GetReference() << wxS( "=" ) << part.part->GetValue() << wxS( ";" );
    }

    sig << wxS( "|" );

    for( int net : m_session.Chain().netCodes )
        sig << net << wxS( "," );

    return sig;
}


void DIALOG_SI_REFLECTION::showBoardChanges()
{
    if( !m_haveNet )
        return;

    // After Build's refresh: the net may be gone, or have new pads, parts or nets
    if( m_session.Chain().netCodes.empty() )
    {
        m_chainLabel->SetLabel( wxString() );
        m_seriesGrid->ClearRows();
        m_seriesBoardValues.clear();
        m_shownSignature.clear();
        return;
    }

    if( boardSignature() != m_shownSignature )
        setupToControls();
}


wxString DIALOG_SI_REFLECTION::chainText() const
{
    const BOARD&    board = *m_frame->GetBoard();
    const SI_SETUP& setup = m_session.Setup();
    const SI_CHAIN& chain = m_session.Chain();
    std::set<int>   side = SiSideNets( board, chain, setup.net );
    wxString        text = setup.net;

    const NETINFO_ITEM* start = board.FindNet( setup.net );

    if( start )
    {
        std::set<int>                     visited = { start->GetNetCode() };
        std::set<const SI_SERIES_PART*>   used;
        int                               current = start->GetNetCode();
        bool                              advanced = true;

        while( advanced )
        {
            advanced = false;

            for( const SI_SERIES_PART& part : chain.parts )
            {
                if( !part.part || !part.a || !part.b || used.count( &part ) )
                    continue;

                const PAD* near = part.a->GetNetCode() == current ? part.a
                                  : part.b->GetNetCode() == current ? part.b
                                                                    : nullptr;

                if( !near )
                    continue;

                const PAD* far = near == part.a ? part.b : part.a;

                if( !side.count( far->GetNetCode() ) || visited.count( far->GetNetCode() ) )
                    continue;

                used.insert( &part );
                visited.insert( far->GetNetCode() );
                current = far->GetNetCode();
                text << wxS( " → " ) << part.part->GetReference() << wxS( " → " ) << far->GetNetname();
                advanced = true;
                break;
            }
        }
    }

    if( setup.diffPair )
        text << wxS( "  " ) << _( "(and its N side)" );

    return text;
}


void DIALOG_SI_REFLECTION::showError( const wxString& aMessage )
{
    m_infoBar->ShowMessage( aMessage, wxICON_ERROR );
}


void DIALOG_SI_REFLECTION::appendLog( const wxString& aText )
{
    m_log->AppendText( aText );

    if( !aText.EndsWith( wxS( "\n" ) ) )
        m_log->AppendText( wxS( "\n" ) );
}


void DIALOG_SI_REFLECTION::clearResults()
{
    for( mpFXYVector* trace : m_traces )
        m_plot->DelLayer( trace, true, false );

    m_traces.clear();

    // The axes keep the data range of every trace they have seen: start again
    m_axisX->ResetDataRange();
    m_axisY->ResetDataRange();
    m_legend->SetVisible( false );
    m_plot->UpdateAll();

    m_metricsGrid->ClearRows();
    m_log->Clear();
}


void DIALOG_SI_REFLECTION::showResults( const std::vector<SI_PROBE_RESULT>& aProbes )
{
    size_t colour = 0;

    for( const SI_PROBE_RESULT& probe : aProbes )
    {
        std::vector<double> tNs( probe.t.size() );

        for( size_t i = 0; i < probe.t.size(); ++i )
            tNs[i] = probe.t[i] * 1e9;

        mpFXYVector* trace = new mpFXYVector( probe.label );
        trace->SetContinuity( true );
        trace->ShowName( false );
        trace->SetData( tNs, probe.v );
        trace->SetPen( wxPen( TRACE_COLOURS[colour++ % std::size( TRACE_COLOURS )], 2,
                              probe.isDriver ? wxPENSTYLE_LONG_DASH : wxPENSTYLE_SOLID ) );
        trace->SetScale( m_axisX, m_axisY );

        m_plot->AddLayer( trace, false );
        m_traces.push_back( trace );

        int row = m_metricsGrid->GetNumberRows();
        m_metricsGrid->AppendRows( 1 );
        m_metricsGrid->SetCellValue( row, MCOL_PROBE, probe.label + ( probe.isDriver ? _( " (driver)" ) : wxString() ) );
        m_metricsGrid->SetCellValue( row, MCOL_DELAY, formatTime( probe.metrics.delay ) );
        m_metricsGrid->SetCellValue( row, MCOL_OVERSHOOT, formatPercent( probe.metrics.overshootPct ) );
        m_metricsGrid->SetCellValue( row, MCOL_RINGBACK, formatPercent( probe.metrics.ringbackPct ) );
        m_metricsGrid->SetCellValue( row, MCOL_SETTLING, formatTime( probe.metrics.settling ) );

        if( !std::isnan( probe.metrics.delay ) && std::isnan( probe.metrics.settling ) )
        {
            appendLog( wxString::Format( _( "%s is still ringing when the run ends: its overshoot and ringback are "
                                            "measured from its last value." ),
                                         probe.label ) );
        }
    }

    sizeColumns( m_metricsGrid );
    m_legend->SetVisible( !m_traces.empty() );
    m_plot->Fit();
    m_plot->UpdateAll();
}


void DIALOG_SI_REFLECTION::onNetSelected( wxCommandEvent& aEvent )
{
    wxString net = m_netSelector->GetSelectedNetname();

    if( !net.IsEmpty() && ( !m_haveNet || net != m_session.Setup().net ) )
        loadNet( net, m_diffPair->GetValue() );
}


void DIALOG_SI_REFLECTION::onDiffPair( wxCommandEvent& aEvent )
{
    wxString net = m_haveNet ? m_session.Setup().net : m_netSelector->GetSelectedNetname();

    if( net.IsEmpty() )
        return;

    if( !loadNet( net, m_diffPair->GetValue() ) && m_haveNet )
        m_diffPair->SetValue( m_session.Setup().diffPair );
}


void DIALOG_SI_REFLECTION::onEndpointChanged( wxGridEvent& aEvent )
{
    int col = aEvent.GetCol();
    aEvent.Skip();

    if( col != COL_ROLE && col != COL_MODEL )
        return;

    // A new role or model changes which cells apply; redraw once the editor has gone
    CallAfter(
            [this]()
            {
                wxString error;

                if( controlsToSetup( &error ) )
                    fillEndpointGrid();
                else
                    showError( error );
            } );
}


void DIALOG_SI_REFLECTION::onRun( wxCommandEvent& aEvent )
{
    wxString error;

    m_infoBar->Dismiss();

    if( !m_haveNet )
        return;

    if( !controlsToSetup( &error ) )
    {
        showError( error );
        return;
    }

    clearResults();

    // Build refreshes the session from the board as it is now
    SI_STACKUP_LINE_PARAMS params( *m_frame->GetBoard(), m_session.Setup().copperLoss );
    SI_KIWAY_IBIS_PROVIDER ibis( m_frame->Kiway(), m_frame->Prj() );
    SI_BUILD_RESULT        build = m_session.Build( params, &ibis );

    showBoardChanges();

    for( const wxString& warning : m_session.Warnings() )
        appendLog( warning );

    if( !m_session.SaveSetup() )
        appendLog( _( "The setup isn't saved: the project's reflection analysis settings are from a newer version." ) );

    for( const wxString& warning : build.warnings )
        appendLog( warning );

    if( !build.error.IsEmpty() )
    {
        showError( build.error );
        return;
    }

    SI_RUN_RESULT run;

    {
        WX_PROGRESS_REPORTER progress( this, _( "Reflection Analysis" ), 1, PR_CAN_ABORT );
        progress.Report( _( "Simulating..." ) );

        run = SiRunSpice( m_frame->Kiway(), build.circuit, &progress );
    }

    if( !run.ok )
    {
        if( !run.log.IsEmpty() )
            appendLog( run.log );

        if( run.error == wxS( "busy" ) )
            showError( _( "The schematic simulator is running; try again when it finishes." ) );
        else if( run.error == wxS( "cancelled" ) )
            m_infoBar->ShowMessage( _( "The simulation was cancelled." ), wxICON_INFORMATION );
        else
            showError( run.message.IsEmpty() ? run.error : run.message );

        return;
    }

    showResults( m_session.Analyse( build, run ) );
}


void DIALOG_SI_REFLECTION::onExport( wxCommandEvent& aEvent )
{
    wxString error;

    m_infoBar->Dismiss();

    if( !m_haveNet )
        return;

    if( !controlsToSetup( &error ) )
    {
        showError( error );
        return;
    }

    SI_STACKUP_LINE_PARAMS params( *m_frame->GetBoard(), m_session.Setup().copperLoss );
    SI_KIWAY_IBIS_PROVIDER ibis( m_frame->Kiway(), m_frame->Prj() );
    SI_BUILD_RESULT        build = m_session.Build( params, &ibis );

    showBoardChanges();

    if( !build.error.IsEmpty() )
    {
        showError( build.error );
        return;
    }

    wxFileDialog dlg( this, _( "Export Netlist" ), m_frame->Prj().GetProjectPath(),
                      safeFileName( m_session.Setup().net ) + wxS( ".cir" ),
                      _( "SPICE netlists" ) + wxS( " (*.cir)|*.cir" ), wxFD_SAVE | wxFD_OVERWRITE_PROMPT );

    if( dlg.ShowModal() != wxID_OK )
        return;

    wxFFile     file( dlg.GetPath(), wxS( "wb" ) );
    std::string text = SiWriteNetlist( build.circuit, true );

    if( !file.IsOpened() || !file.Write( text.data(), text.size() ) || !file.Close() )
    {
        showError( wxString::Format( _( "Could not write %s." ), dlg.GetPath() ) );
        return;
    }

    m_infoBar->ShowMessageFor( wxString::Format( _( "Netlist written to %s." ), dlg.GetPath() ), 5000 );
}


void DIALOG_SI_REFLECTION::onCloseButton( wxCommandEvent& aEvent )
{
    Close();
}


void DIALOG_SI_REFLECTION::onClose( wxCloseEvent& aEvent )
{
    Destroy();
}
