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

#include <pdn/pdn_board_model.h>

#include <algorithm>
#include <cmath>
#include <functional>

#include <base_units.h>
#include <board_stackup_manager/board_stackup.h>
#include <pad.h>
#include <pcb_track.h>


namespace
{

/// The stackup's copper layers, top to bottom
std::vector<PCB_LAYER_ID> copperOrder( const BOARD_STACKUP& aStackup )
{
    std::vector<PCB_LAYER_ID> order;

    for( const BOARD_STACKUP_ITEM* item : aStackup.GetList() )
    {
        if( item->GetType() == BS_ITEM_TYPE_COPPER && IsCopperLayer( item->GetBrdLayerId() ) )
            order.push_back( item->GetBrdLayerId() );
    }

    return order;
}


double itemThicknessIu( const BOARD_STACKUP_ITEM* aItem )
{
    double total = 0.0;

    for( int sub = 0; sub < std::max( 1, aItem->GetSublayersCount() ); ++sub )
        total += aItem->GetThickness( sub );

    return total;
}

} // namespace


double PdnCopperSpanMm( const BOARD_STACKUP& aStackup, PCB_LAYER_ID aA, PCB_LAYER_ID aB )
{
    if( aA == aB )
        return 0.0;

    double total = 0.0;
    int    found = 0;

    for( const BOARD_STACKUP_ITEM* item : aStackup.GetList() )
    {
        const BOARD_STACKUP_ITEM_TYPE type = item->GetType();

        if( type == BS_ITEM_TYPE_COPPER )
        {
            const PCB_LAYER_ID layer = item->GetBrdLayerId();

            if( layer == aA || layer == aB )
            {
                total += itemThicknessIu( item ) / 2.0;

                if( ++found == 2 )
                    break;
            }
            else if( found == 1 )
            {
                total += itemThicknessIu( item );
            }
        }
        else if( type == BS_ITEM_TYPE_DIELECTRIC && found == 1 )
        {
            total += itemThicknessIu( item );
        }
    }

    return found == 2 ? pcbIUScale.IUTomm( total ) : 0.0;
}


std::vector<PDN_BARREL_SEGMENT> PdnBarrelSegments( const BOARD_ITEM& aViaOrPad, const BOARD_STACKUP& aStackup,
                                                   const LSET& aLandedLayers, double aRhoOhmM, double aPlatingMm )
{
    std::vector<PDN_BARREL_SEGMENT> segments;
    const std::vector<PCB_LAYER_ID> order = copperOrder( aStackup );
    std::vector<PCB_LAYER_ID>       span;
    double                          perimeterMm = 0.0;
    std::function<bool( PCB_LAYER_ID )> machined;
    const double                    t = aPlatingMm;

    if( aViaOrPad.Type() == PCB_VIA_T )
    {
        const PCB_VIA& via = static_cast<const PCB_VIA&>( aViaOrPad );
        PCB_LAYER_ID   top = UNDEFINED_LAYER;
        PCB_LAYER_ID   bottom = UNDEFINED_LAYER;

        via.LayerPair( &top, &bottom );

        auto first = std::find( order.begin(), order.end(), top );
        auto last = std::find( order.begin(), order.end(), bottom );

        if( first == order.end() || last == order.end() )
            return segments;

        if( first > last )
            std::swap( first, last );

        span.assign( first, last + 1 );
        perimeterMm = M_PI * ( pcbIUScale.IUTomm( via.GetDrillValue() ) + t );
        machined = [&via]( PCB_LAYER_ID aLayer ) { return via.IsBackdrilledOrPostMachined( aLayer ); };
    }
    else if( aViaOrPad.Type() == PCB_PAD_T )
    {
        const PAD& pad = static_cast<const PAD&>( aViaOrPad );

        if( pad.GetAttribute() != PAD_ATTRIB::PTH || !pad.HasHole() )
            return segments;

        const LSET padLayers = pad.GetLayerSet();

        for( PCB_LAYER_ID layer : order )
        {
            if( padLayers.Contains( layer ) )
                span.push_back( layer );
        }

        const double sx = pcbIUScale.IUTomm( pad.GetDrillSizeX() );
        const double sy = pcbIUScale.IUTomm( pad.GetDrillSizeY() );
        const double w = std::min( sx, sy );
        const double l = std::max( sx, sy );

        perimeterMm = M_PI * ( w + t ) + 2.0 * ( l - w );
        machined = [&pad]( PCB_LAYER_ID aLayer ) { return pad.IsBackdrilledOrPostMachined( aLayer ); };
    }
    else
    {
        return segments;
    }

    if( perimeterMm <= 0.0 || t <= 0.0 )
        return segments;

    std::vector<size_t> landed;

    for( size_t i = 0; i < span.size(); ++i )
    {
        if( aLandedLayers.Contains( span[i] ) )
            landed.push_back( i );
    }

    const double rhoOhmMm = aRhoOhmM * 1e3;

    for( size_t k = 0; k + 1 < landed.size(); ++k )
    {
        bool removed = false;

        for( size_t i = landed[k]; i <= landed[k + 1]; ++i )
            removed |= machined( span[i] );

        if( removed )
            continue;

        PDN_BARREL_SEGMENT seg;
        seg.m_Top = span[landed[k]];
        seg.m_Bottom = span[landed[k + 1]];
        seg.m_SpanMm = PdnCopperSpanMm( aStackup, seg.m_Top, seg.m_Bottom );
        seg.m_ResistanceOhm = rhoOhmMm * seg.m_SpanMm / ( perimeterMm * t );
        segments.push_back( seg );
    }

    return segments;
}
