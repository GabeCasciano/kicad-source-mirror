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

#include <widgets/impedance_bar_ctrl.h>

#include <algorithm>

#include <wx/dcbuffer.h>
#include <wx/settings.h>

#include <math/util.h>


IMPEDANCE_BAR_CTRL::IMPEDANCE_BAR_CTRL( wxWindow* aParent, wxWindowID aId ) :
        wxWindow( aParent, aId, wxDefaultPosition, wxDefaultSize, wxFULL_REPAINT_ON_RESIZE )
{
    SetBackgroundStyle( wxBG_STYLE_PAINT );
    Bind( wxEVT_PAINT, &IMPEDANCE_BAR_CTRL::onPaint, this );
}


void IMPEDANCE_BAR_CTRL::SetState( const std::optional<IMPEDANCE_METER_STATE>& aState )
{
    m_state = aState;
    Refresh();
}


wxSize IMPEDANCE_BAR_CTRL::DoGetBestSize() const
{
    return FromDIP( wxSize( 90, 12 ) );
}


void IMPEDANCE_BAR_CTRL::onPaint( wxPaintEvent& aEvent )
{
    wxAutoBufferedPaintDC dc( this );

    const wxColour background = GetParent()->GetBackgroundColour();
    const wxColour foreground = wxSystemSettings::GetColour( wxSYS_COLOUR_WINDOWTEXT );

    dc.SetBackground( wxBrush( background ) );
    dc.Clear();

    const wxSize size = GetClientSize();
    const int    margin = FromDIP( 1 );
    const wxRect bar( margin, margin, std::max( size.x - 2 * margin, 4 ), std::max( size.y - 2 * margin, 4 ) );

    const KIGFX::COLOR4D bg4( background );
    const KIGFX::COLOR4D fg4( foreground );

    // The track: a faint mix of the text and background colours
    dc.SetPen( wxPen( fg4.Mix( bg4, 0.5 ).ToColour() ) );
    dc.SetBrush( wxBrush( fg4.Mix( bg4, 0.12 ).ToColour() ) );
    dc.DrawRectangle( bar );

    if( !m_state )
        return;

    auto xAt = [&]( double aPosition )
    {
        return bar.x + KiROUND( std::clamp( aPosition, 0.0, 1.0 ) * ( bar.width - 1 ) );
    };

    // The tolerance band and the target
    const KIGFX::COLOR4D green = ImpedanceZoneColour( IMPEDANCE_ZONE::GREEN, bg4 );
    const int            bandLeft = xAt( m_state->TolLow );
    const int            bandRight = xAt( m_state->TolHigh );

    dc.SetPen( *wxTRANSPARENT_PEN );
    dc.SetBrush( wxBrush( green.Mix( bg4, 0.35 ).ToColour() ) );
    dc.DrawRectangle( bandLeft, bar.y + 1, std::max( bandRight - bandLeft, 1 ), bar.height - 2 );

    dc.SetPen( wxPen( fg4.Mix( bg4, 0.6 ).ToColour() ) );
    dc.DrawLine( xAt( 0.5 ), bar.y, xAt( 0.5 ), bar.GetBottom() + 1 );

    // The value
    const wxColour marker = ImpedanceZoneColour( m_state->Zone, bg4 ).ToColour();
    const int      x = xAt( m_state->Position );
    const int      half = std::max( FromDIP( 2 ), 1 );

    dc.SetPen( *wxTRANSPARENT_PEN );
    dc.SetBrush( wxBrush( marker ) );

    if( m_state->Clamped )
    {
        // An arrow head pointing off the end of the bar
        const int  dir = m_state->Position >= 0.5 ? 1 : -1;
        const int  tip = dir > 0 ? bar.GetRight() : bar.x;
        const int  base = tip - dir * bar.height;
        wxPoint    head[3] = { wxPoint( tip, bar.y + bar.height / 2 ), wxPoint( base, bar.y ),
                               wxPoint( base, bar.GetBottom() ) };
        dc.DrawPolygon( 3, head );
    }
    else
    {
        dc.DrawRectangle( x - half, bar.y - margin, 2 * half + 1, bar.height + 2 * margin );
    }
}
