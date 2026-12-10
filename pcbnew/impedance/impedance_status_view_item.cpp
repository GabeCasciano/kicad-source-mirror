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

#include <impedance/impedance_status_view_item.h>

#include <algorithm>

#include <wx/settings.h>

#include <font/font.h>
#include <gal/graphics_abstraction_layer.h>
#include <layer_ids.h>
#include <math/util.h>
#include <preview_items/preview_utils.h>
#include <view/view.h>


IMPEDANCE_STATUS_VIEW_ITEM::IMPEDANCE_STATUS_VIEW_ITEM() :
        EDA_ITEM( NOT_USED )     // never added to anything: a preview
{
}


const BOX2I IMPEDANCE_STATUS_VIEW_ITEM::ViewBBox() const
{
    // An edit-time artefact whose size depends on the zoom: always draw it
    BOX2I box;
    box.SetMaximum();
    return box;
}


std::vector<int> IMPEDANCE_STATUS_VIEW_ITEM::ViewGetLayers() const
{
    return { LAYER_UI_START, LAYER_UI_START + 1 };
}


void IMPEDANCE_STATUS_VIEW_ITEM::ViewDraw( int aLayer, KIGFX::VIEW* aView ) const
{
    if( !m_display.Visible )
        return;

    KIGFX::GAL* gal = aView->GetGAL();
    const bool  drawingDropShadows = ( aLayer == LAYER_UI_START );

    gal->Save();
    gal->Scale( { 1., 1. } );

    KIGFX::PREVIEW::TEXT_DIMS headerDims = KIGFX::PREVIEW::GetConstantGlyphHeight( gal, -2 );
    KIGFX::PREVIEW::TEXT_DIMS textDims = KIGFX::PREVIEW::GetConstantGlyphHeight( gal, -1 );
    KIFONT::FONT*             font = KIFONT::FONT::GetFont();
    const KIFONT::METRICS&    fontMetrics = KIFONT::METRICS::Default();
    TEXT_ATTRIBUTES           textAttrs;

    const int glyphWidth = textDims.GlyphSize.x;
    const int barHeight = std::max( textDims.GlyphSize.y / 2, 1 );
    VECTOR2I  margin( KiROUND( glyphWidth * 0.4 ), glyphWidth );
    VECTOR2I  size( glyphWidth * 25 + margin.x * 2,
                    KiROUND( headerDims.LinePitch * 1.3 ) + KiROUND( textDims.GlyphSize.y * 1.3 ) );

    // Below-right of the cursor, clear of the length-tuning status (which sits above it)
    VECTOR2I offset( margin.x * 2, margin.y * 3 );
    VECTOR2I origin = GetPosition() + offset;

    if( drawingDropShadows )
    {
        gal->SetIsFill( true );
        gal->SetIsStroke( true );
        gal->SetLineWidth( gal->GetScreenWorldMatrix().GetScale().x * 2 );
        gal->SetStrokeColor( wxSystemSettings::GetColour( wxSYS_COLOUR_BTNTEXT ) );
        KIGFX::COLOR4D bgColor( wxSystemSettings::GetColour( wxSYS_COLOUR_BTNFACE ) );
        gal->SetFillColor( bgColor.WithAlpha( 0.9 ) );

        gal->DrawRectangle( origin - margin, origin + size + margin );
        gal->Restore();
        return;
    }

    const KIGFX::COLOR4D bg = wxSystemSettings::GetColour( wxSYS_COLOUR_BTNFACE );
    const KIGFX::COLOR4D normal = wxSystemSettings::GetColour( wxSYS_COLOUR_BTNTEXT );
    const KIGFX::COLOR4D zone = m_display.Meter ? ImpedanceZoneColour( m_display.Meter->Zone, bg ) : normal;

    textAttrs.m_Halign = GR_TEXT_H_ALIGN_LEFT;

    // Prevent text flipping when the view is flipped
    if( gal->IsFlippedX() )
    {
        textAttrs.m_Mirrored = true;
        textAttrs.m_Halign = GR_TEXT_H_ALIGN_RIGHT;
    }

    gal->SetIsFill( false );
    gal->SetIsStroke( true );

    // Line 1: profile and layer
    textAttrs.m_Size = headerDims.GlyphSize;
    textAttrs.m_StrokeWidth = headerDims.StrokeWidth;
    gal->SetStrokeColor( normal );

    // Text is centred vertically on its position, as in TUNING_STATUS_VIEW_ITEM
    VECTOR2I textPos = origin;
    font->Draw( gal, m_display.Title, textPos, textAttrs, fontMetrics );

    // Line 2: the value in its zone's colour, then the target
    textAttrs.m_Size = textDims.GlyphSize;
    textAttrs.m_StrokeWidth = textDims.StrokeWidth;
    textPos.y += KiROUND( headerDims.LinePitch * 1.3 );

    gal->SetStrokeColor( zone );
    font->Draw( gal, m_display.ValueText, textPos, textAttrs, fontMetrics );

    textPos.x += glyphWidth * 10 + margin.x;
    gal->SetStrokeColor( normal );
    font->Draw( gal, m_display.TargetText, textPos, textAttrs, fontMetrics );

    // Line 3: the bar (target ± 3 × tolerance), the tolerance band and the marker
    const VECTOR2I barOrigin( origin.x, textPos.y + KiROUND( textDims.GlyphSize.y * 0.8 ) );
    const int      barWidth = glyphWidth * 25;

    auto xAt = [&]( double aPosition )
    {
        return barOrigin.x + KiROUND( std::clamp( aPosition, 0.0, 1.0 ) * barWidth );
    };

    gal->SetLineWidth( std::max( textDims.StrokeWidth / 2, 1 ) );
    gal->SetIsFill( false );
    gal->SetStrokeColor( normal.WithAlpha( 0.6 ) );
    gal->DrawRectangle( barOrigin, barOrigin + VECTOR2I( barWidth, barHeight ) );

    if( m_display.Meter )
    {
        const IMPEDANCE_METER_STATE& m = *m_display.Meter;
        const KIGFX::COLOR4D         green = ImpedanceZoneColour( IMPEDANCE_ZONE::GREEN, bg );

        gal->SetIsFill( true );
        gal->SetIsStroke( false );
        gal->SetFillColor( green.WithAlpha( 0.35 ) );
        gal->DrawRectangle( VECTOR2I( xAt( m.TolLow ), barOrigin.y ),
                            VECTOR2I( xAt( m.TolHigh ), barOrigin.y + barHeight ) );

        const int half = std::max( glyphWidth / 6, 1 );
        const int x = xAt( m.Position );

        gal->SetFillColor( zone );
        gal->DrawRectangle( VECTOR2I( x - half, barOrigin.y - half ),
                            VECTOR2I( x + half, barOrigin.y + barHeight + half ) );
    }

    gal->Restore();
}
