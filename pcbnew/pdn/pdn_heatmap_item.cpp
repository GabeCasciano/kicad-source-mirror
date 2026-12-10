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


#include <pdn/pdn_heatmap_item.h>

#include <algorithm>
#include <cmath>
#include <limits>

#include <base_units.h>
#include <gal/graphics_abstraction_layer.h>
#include <layer_ids.h>
#include <view/view.h>


std::vector<PDN_RUN> PdnRasterRuns( const PDN_RASTER& aRaster, int aLevels )
{
    std::vector<PDN_RUN> runs;
    const int            step = 256 / std::clamp( aLevels, 1, 256 );

    // The middle of the channel's level, so no pixel is off by more than half a step
    auto quantise = [&]( uint8_t aValue )
    {
        return (uint8_t) std::min( 255, ( aValue / step ) * step + step / 2 );
    };

    for( int y = 0; y < aRaster.m_H; ++y )
    {
        bool open = false;

        for( int x = 0; x < aRaster.m_W; ++x )
        {
            const size_t px = (size_t) y * aRaster.m_W + x;

            if( aRaster.m_Alpha[px] == 0 )
            {
                open = false;
                continue;
            }

            const std::array<uint8_t, 3> rgb = { quantise( aRaster.m_Rgb[px * 3] ),
                                                 quantise( aRaster.m_Rgb[px * 3 + 1] ),
                                                 quantise( aRaster.m_Rgb[px * 3 + 2] ) };

            if( open && runs.back().m_Rgb == rgb )
            {
                runs.back().m_X1 = x;
            }
            else
            {
                runs.push_back( PDN_RUN{ y, x, x, rgb } );
                open = true;
            }
        }
    }

    return runs;
}


std::pair<size_t, size_t> PdnRunsInRows( const std::vector<PDN_RUN>& aRuns, int aRow0, int aRow1 )
{
    auto first = std::lower_bound( aRuns.begin(), aRuns.end(), aRow0,
                                   []( const PDN_RUN& aRun, int aRow ) { return aRun.m_Row < aRow; } );
    auto last = std::upper_bound( first, aRuns.end(), aRow1,
                                  []( int aRow, const PDN_RUN& aRun ) { return aRow < aRun.m_Row; } );

    return { (size_t) ( first - aRuns.begin() ), (size_t) ( last - aRuns.begin() ) };
}


PDN_HEATMAP_ITEM::PDN_HEATMAP_ITEM() :
        EDA_ITEM( NOT_USED )
{
}


PDN_HEATMAP_ITEM::~PDN_HEATMAP_ITEM() = default;


void PDN_HEATMAP_ITEM::invalidate()
{
    std::lock_guard<std::mutex> lock( m_cacheMutex );
    m_cacheValid = false;
    m_runs.clear();
}


void PDN_HEATMAP_ITEM::SetField( std::shared_ptr<const PDN_FIELD> aField )
{
    m_field = std::move( aField );
    invalidate();
}


void PDN_HEATMAP_ITEM::SetQuantity( PDN_QUANTITY aQuantity )
{
    if( aQuantity != m_quantity )
    {
        m_quantity = aQuantity;
        invalidate();
    }
}


void PDN_HEATMAP_ITEM::SetLayer( PCB_LAYER_ID aLayer )
{
    if( aLayer != m_layer )
    {
        m_layer = aLayer;
        invalidate();
    }
}


void PDN_HEATMAP_ITEM::SetOpacity( double aOpacity )
{
    m_opacity = std::clamp( aOpacity, 0.0, 1.0 );
}


const BOX2I PDN_HEATMAP_ITEM::ViewBBox() const
{
    if( !m_field )
        return BOX2I();

    for( const PDN_FIELD::LAYER& layer : m_field->m_Layers )
    {
        if( layer.m_Layer != m_layer || layer.m_Mesh.m_Nodes.empty() )
            continue;

        VECTOR2D lo = layer.m_Mesh.m_Nodes.front();
        VECTOR2D hi = lo;

        for( const VECTOR2D& p : layer.m_Mesh.m_Nodes )
        {
            lo.x = std::min( lo.x, p.x );
            lo.y = std::min( lo.y, p.y );
            hi.x = std::max( hi.x, p.x );
            hi.y = std::max( hi.y, p.y );
        }

        const VECTOR2I origin( pcbIUScale.mmToIU( lo.x ), pcbIUScale.mmToIU( lo.y ) );
        const VECTOR2I end( pcbIUScale.mmToIU( hi.x ), pcbIUScale.mmToIU( hi.y ) );
        return BOX2I( origin, end - origin );
    }

    return BOX2I();
}


std::vector<int> PDN_HEATMAP_ITEM::ViewGetLayers() const
{
    return { LAYER_GP_OVERLAY };
}


void PDN_HEATMAP_ITEM::ViewDraw( int aLayer, KIGFX::VIEW* aView ) const
{
    if( !m_field || !aView )
        return;

    std::lock_guard<std::mutex> lock( m_cacheMutex );

    if( !m_cacheValid )
    {
        m_cacheValid = true;

        const PDN_RASTER raster = m_field->Rasterise( m_layer, m_quantity, MAX_PIXELS );
        m_runs = PdnRasterRuns( raster, COLOUR_LEVELS );
        m_originMm = raster.m_OriginMm;
        m_mmPerPx = raster.m_MmPerPx;
    }

    KIGFX::GAL*  gal = aView->GetGAL();
    const double iuPerMm = pcbIUScale.IU_PER_MM;
    const double px = m_mmPerPx * iuPerMm;
    const double x0 = m_originMm.x * iuPerMm;
    const double y0 = m_originMm.y * iuPerMm;

    if( px <= 0.0 )
        return;

    // Only what the viewport shows: the overlay is redrawn on every router or drag preview
    // (min / max: a flipped view's viewport may come mirrored)
    const BOX2D  viewport = aView->GetViewport();
    const double top = std::min( viewport.GetTop(), viewport.GetBottom() );
    const double bottom = std::max( viewport.GetTop(), viewport.GetBottom() );
    const double left = std::min( viewport.GetLeft(), viewport.GetRight() );
    const double right = std::max( viewport.GetLeft(), viewport.GetRight() );
    const double rowLimit = std::numeric_limits<int>::max() / 2;
    const int    row0 = (int) std::clamp( std::floor( ( top - y0 ) / px ) - 1, -rowLimit, rowLimit );
    const int    row1 = (int) std::clamp( std::ceil( ( bottom - y0 ) / px ) + 1, -rowLimit, rowLimit );
    const int    col0 = (int) std::clamp( std::floor( ( left - x0 ) / px ) - 1, -rowLimit, rowLimit );
    const int    col1 = (int) std::clamp( std::ceil( ( right - x0 ) / px ) + 1, -rowLimit, rowLimit );
    const auto [first, last] = PdnRunsInRows( m_runs, row0, row1 );

    gal->SetIsStroke( false );
    gal->SetIsFill( true );

    for( size_t i = first; i < last; ++i )
    {
        const PDN_RUN& run = m_runs[i];

        if( run.m_X1 < col0 || run.m_X0 > col1 )
            continue;

        gal->SetFillColor( KIGFX::COLOR4D( run.m_Rgb[0] / 255.0, run.m_Rgb[1] / 255.0, run.m_Rgb[2] / 255.0,
                                           m_opacity ) );
        gal->DrawRectangle( VECTOR2D( x0 + run.m_X0 * px, y0 + run.m_Row * px ),
                            VECTOR2D( x0 + ( run.m_X1 + 1 ) * px, y0 + ( run.m_Row + 1 ) * px ) );
    }
}
