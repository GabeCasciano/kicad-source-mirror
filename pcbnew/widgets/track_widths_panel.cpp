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
 * @file track_widths_panel.cpp
 * kicad-custom Track Widths panel: the recommended track width of the highlighted net on every
 * copper layer.
 */

#include <widgets/track_widths_panel.h>

#include <algorithm>

#include <board_connected_item.h>
#include <board_design_settings.h>
#include <drc/drc_engine.h>
#include <eda_units.h>
#include <gal/painter.h>
#include <pcb_draw_panel_gal.h>
#include <pcb_edit_frame.h>
#include <render_settings.h>
#include <string_utils.h>
#include <tool/selection.h>
#include <ui_events.h>
#include <view/view.h>
#include <widgets/html_window.h>
#include <wx/sizer.h>


TRACK_WIDTHS_PANEL::TRACK_WIDTHS_PANEL( wxWindow* aParent, PCB_EDIT_FRAME* aFrame ) :
        wxPanel( aParent ),
        m_frame( aFrame ),
        m_updateTimer( this )
{
    wxBoxSizer* sizer = new wxBoxSizer( wxVERTICAL );

    m_html = new HTML_WINDOW( this, wxID_ANY );
    sizer->Add( m_html, 1, wxEXPAND, 0 );
    SetSizer( sizer );

    if( BOARD* brd = board() )
        brd->AddListener( this );

    m_frame->Bind( EDA_EVT_UNITS_CHANGED, &TRACK_WIDTHS_PANEL::onUnitsChanged, this );
    m_frame->Bind( EDA_EVT_BOARD_CHANGED, &TRACK_WIDTHS_PANEL::onFrameBoardChanged, this );
    Bind( wxEVT_SHOW, &TRACK_WIDTHS_PANEL::onShow, this );
    Bind( wxEVT_TIMER, &TRACK_WIDTHS_PANEL::onUpdateTimer, this, m_updateTimer.GetId() );
}


TRACK_WIDTHS_PANEL::~TRACK_WIDTHS_PANEL()
{
    // No RemoveListener: the frame drops every board listener before its child windows go
    // (~PCB_EDIT_FRAME), and a replaced board is deleted with its listeners (as for the net
    // inspector).
    m_frame->Unbind( EDA_EVT_UNITS_CHANGED, &TRACK_WIDTHS_PANEL::onUnitsChanged, this );
    m_frame->Unbind( EDA_EVT_BOARD_CHANGED, &TRACK_WIDTHS_PANEL::onFrameBoardChanged, this );
}


BOARD* TRACK_WIDTHS_PANEL::board() const
{
    return m_frame->GetBoard();
}


void TRACK_WIDTHS_PANEL::OnBoardChanged()
{
    if( BOARD* brd = board() )
        brd->AddListener( this );   // ignores a listener it already has

    m_netCodes.clear();
    m_nets.clear();
    ScheduleRecompute();
}


void TRACK_WIDTHS_PANEL::Recompute()
{
    if( !IsShownOnScreen() )
    {
        m_stale = true;
        return;
    }

    m_netCodes = currentNets();
    m_nets = CollectTrackWidthsNets( board(), m_netCodes );
    m_stale = false;

    Redisplay();
}


void TRACK_WIDTHS_PANEL::ScheduleRecompute()
{
    requestUpdate( true );
}


void TRACK_WIDTHS_PANEL::OnNetsMayHaveChanged()
{
    if( !IsShownOnScreen() )
    {
        m_stale = true;
        return;
    }

    requestUpdate( false );
}


void TRACK_WIDTHS_PANEL::requestUpdate( bool aForce )
{
    if( aForce )
        m_stale = true;

    // After the current event: the highlight, the selection and the rules are then complete
    // (InitEngine notifies board listeners before it has compiled the rules; some callers
    // signal the board before they set the view's highlight).  A timer rather than CallAfter:
    // pending calls wait for the app to go idle, which can take seconds.  The timer dies with
    // the panel.
    if( !m_updateTimer.IsRunning() )
        m_updateTimer.StartOnce( 30 );
}


void TRACK_WIDTHS_PANEL::onUpdateTimer( wxTimerEvent& aEvent )
{
    if( !IsShownOnScreen() )
        m_stale = true;
    else if( m_stale || currentNets() != m_netCodes )
        Recompute();
}


void TRACK_WIDTHS_PANEL::Redisplay()
{
    if( !IsShownOnScreen() )
        return;

    if( m_stale )
    {
        ScheduleRecompute();
        return;
    }

    BOARD* brd = board();

    auto layerName =
            [brd]( PCB_LAYER_ID aLayer )
            {
                return brd ? brd->GetLayerName( aLayer ) : LSET::Name( aLayer );
            };

    auto format =
            [this]( int aValue )
            {
                return m_frame->MessageTextFromValue( aValue, false );   // units said once below
            };

    m_html->SetPage( renderHtml( BuildTrackWidthsView( m_nets, m_netCodes.size(),
                                                       m_frame->GetActiveLayer(), layerName,
                                                       format ) ) );
}


void TRACK_WIDTHS_PANEL::OnBoardHighlightNetChanged( BOARD& aBoard )
{
    OnNetsMayHaveChanged();
}


void TRACK_WIDTHS_PANEL::OnBoardNetSettingsChanged( BOARD& aBoard )
{
    // Also sent from inside DRC_ENGINE::InitEngine, before the rules are compiled
    ScheduleRecompute();
}


std::vector<int> TRACK_WIDTHS_PANEL::currentNets() const
{
    KIGFX::RENDER_SETTINGS* rs = m_frame->GetCanvas()->GetView()->GetPainter()->GetSettings();
    std::set<int>           selectionNets;

    for( EDA_ITEM* item : m_frame->GetCurrentSelection() )
    {
        if( BOARD_CONNECTED_ITEM* connected = dynamic_cast<BOARD_CONNECTED_ITEM*>( item ) )
            selectionNets.insert( connected->GetNetCode() );
    }

    return TrackWidthsPanelNets( rs->IsHighlightEnabled(), rs->GetHighlightNetCodes(),
                                 selectionNets );
}


wxString TRACK_WIDTHS_PANEL::renderHtml( const TRACK_WIDTHS_VIEW& aView ) const
{
    BOARD* brd = board();

    if( !brd || !brd->GetDesignSettings().m_DRCEngine )
        return wxString::Format( wxS( "<p>%s</p>" ), _( "Design rules unavailable." ) );

    if( aView.m_Sections.empty() )
        return wxString::Format( wxS( "<p>%s</p>" ), _( "Highlight a net to see its track widths." ) );

    wxString html;

    for( const TRACK_WIDTHS_SECTION& section : aView.m_Sections )
    {
        bool several = section.m_Nets.Contains( wxS( ", " ) );

        // The rule is usually the same on every layer: then say it once, above the table,
        // and keep the table narrow enough for the pane
        bool oneSource = std::all_of( section.m_Rows.begin(), section.m_Rows.end(),
                                      [&]( const TRACK_WIDTHS_ROW& aRow )
                                      {
                                          return aRow.m_Source == section.m_Rows.front().m_Source;
                                      } );

        html += wxString::Format( wxS( "<p><b>%s</b> %s<br><b>%s</b> %s" ),
                                  several ? _( "Nets:" ) : _( "Net:" ),
                                  EscapeHTML( section.m_Nets ),
                                  _( "Net class:" ),
                                  EscapeHTML( section.m_NetClass ) );

        if( oneSource && !section.m_Rows.empty() )
        {
            html += wxString::Format( wxS( "<br><b>%s</b> %s" ), _( "From:" ),
                                      EscapeHTML( section.m_Rows.front().m_Source ) );
        }

        // Rules that differ by layer are numbered in the table and named under it (the names
        // are too wide for a column in a narrow pane)
        std::vector<wxString> sources;

        for( const TRACK_WIDTHS_ROW& row : section.m_Rows )
        {
            if( std::find( sources.begin(), sources.end(), row.m_Source ) == sources.end() )
                sources.push_back( row.m_Source );
        }

        html += wxS( "</p><table cellspacing='0' cellpadding='3'>" );
        html += wxString::Format( wxS( "<tr><th align='left'>%s</th><th align='right'>%s</th>"
                                       "<th align='right'>%s</th><th align='right'>%s</th>" ),
                                  _( "Layer" ), _( "Recommended" ), _( "Min" ), _( "Max" ) );

        if( !oneSource )
            html += wxString::Format( wxS( "<th align='left'>%s</th>" ), _( "From" ) );

        html += wxS( "</tr>" );

        for( const TRACK_WIDTHS_ROW& row : section.m_Rows )
        {
            wxString open = row.m_Active ? wxS( "<b>" ) : wxString();
            wxString close = row.m_Active ? wxS( "</b>" ) : wxString();
            wxString marker = row.m_Active ? wxS( "\u25B6&nbsp;" ) : wxS( "&nbsp;&nbsp;&nbsp;" );

            html += wxString::Format( wxS( "<tr><td nowrap>%s%s%s%s</td>"
                                           "<td align='right' nowrap>%s%s%s</td>"
                                           "<td align='right' nowrap>%s%s%s</td>"
                                           "<td align='right' nowrap>%s%s%s</td>" ),
                                      marker, open, EscapeHTML( row.m_Layer ), close,
                                      open, EscapeHTML( row.m_Recommended ), close,
                                      open, EscapeHTML( row.m_Min ), close,
                                      open, EscapeHTML( row.m_Max ), close );

            if( !oneSource )
            {
                size_t index = std::find( sources.begin(), sources.end(), row.m_Source )
                               - sources.begin();

                html += wxString::Format( wxS( "<td align='center'>%s%zu%s</td>" ), open,
                                          index + 1, close );
            }

            html += wxS( "</tr>" );
        }

        html += wxS( "</table>" );

        if( !oneSource )
        {
            html += wxS( "<p>" );

            for( size_t ii = 0; ii < sources.size(); ++ii )
            {
                html += wxString::Format( wxS( "%s%zu: %s" ), ii ? wxS( "<br>" ) : wxS( "" ),
                                          ii + 1, EscapeHTML( sources[ii] ) );
            }

            html += wxS( "</p>" );
        }
    }

    html += wxString::Format( wxS( "<p>%s</p>" ),
                              wxString::Format( _( "Widths in %s" ),
                                                EDA_UNIT_UTILS::GetLabel( m_frame->GetUserUnits() ) ) );

    if( aView.m_MoreNets > 0 )
    {
        html += wxString::Format( wxS( "<p>%s</p>" ),
                                  wxString::Format( _( "…and %d more nets" ),
                                                    aView.m_MoreNets ) );
    }

    return html;
}


void TRACK_WIDTHS_PANEL::onUnitsChanged( wxCommandEvent& aEvent )
{
    Redisplay();
    aEvent.Skip();
}


void TRACK_WIDTHS_PANEL::onFrameBoardChanged( wxCommandEvent& aEvent )
{
    // The previous board is already deleted and the new one's rules are not loaded yet: forget
    // what was shown and evaluate nothing until OnBoardChanged (or the next notification).
    m_netCodes.clear();
    m_nets.clear();
    m_stale = true;

    if( BOARD* brd = board() )
        brd->AddListener( this );

    aEvent.Skip();
}


void TRACK_WIDTHS_PANEL::onShow( wxShowEvent& aEvent )
{
    // The pane can be reopened by AUI (its close button, a saved layout) as well as by the
    // View menu: catch up once it is really on screen
    if( aEvent.IsShown() )
        ScheduleRecompute();

    aEvent.Skip();
}
