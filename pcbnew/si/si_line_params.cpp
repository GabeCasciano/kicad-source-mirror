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

#include <si/si_line_params.h>

#include <wx/intl.h>

#include <board.h>
#include <board_design_settings.h>
#include <board_stackup_manager/board_stackup.h>
#include <impedance/board_impedance.h>


namespace
{

const int DEFAULT_COPPER = 35000;   ///< nm, when the stackup doesn't say

} // namespace


SI_STACKUP_LINE_PARAMS::SI_STACKUP_LINE_PARAMS( const BOARD& aBoard, bool aCopperLoss ) :
        m_impedance( std::make_unique<BOARD_IMPEDANCE>( aBoard ) ),
        m_copperLoss( aCopperLoss )
{
    const BOARD_STACKUP& stackup = aBoard.GetDesignSettings().GetStackupDescriptor();

    for( const BOARD_STACKUP_ITEM* item : stackup.GetList() )
    {
        if( item->GetType() == BS_ITEM_TYPE_COPPER && item->GetThickness() > 0 )
            m_copperThickness[item->GetBrdLayerId()] = item->GetThickness();
    }
}


SI_STACKUP_LINE_PARAMS::~SI_STACKUP_LINE_PARAMS() = default;


const SI_STACKUP_LINE_PARAMS::RESULT& SI_STACKUP_LINE_PARAMS::analyse( PCB_LAYER_ID aLayer, int aWidth,
                                                                       int aGap ) const
{
    std::lock_guard<std::mutex> lock( m_mutex );

    auto key = std::make_tuple( aLayer, aWidth, aGap );
    auto it = m_cache.find( key );

    if( it != m_cache.end() )
        return it->second;

    // Analyse blocks for tens of ms; the board's few (layer, width, gap) keys are cached
    std::optional<int>   gap = aGap > 0 ? std::optional<int>( aGap ) : std::nullopt;
    const LINE_IMPEDANCE r = m_impedance->Analyse( aLayer, aWidth, gap, m_impedance->GetReferenceLayers( aLayer ) );
    RESULT               result;

    if( !r.valid || r.z0_even <= 0 || r.z0_odd <= 0 )
    {
        result.error = r.error.IsEmpty() ? wxString::Format( _( "Can't analyse a %g mm track on %s" ), aWidth / 1e6,
                                                             m_impedance->LayerName( aLayer ) )
                                         : r.error;
        return m_cache.emplace( key, result ).first->second;
    }

    double rPerM = 0.0;

    if( m_copperLoss )
    {
        auto thick = m_copperThickness.find( aLayer );
        int  t = thick == m_copperThickness.end() ? DEFAULT_COPPER : thick->second;
        rPerM = SiCopperRPerM( aWidth * 1e-9, t * 1e-9 );
    }

    result.ok = true;
    result.model.even = { r.z0_even, r.delay_even_ps_per_mm * 1e-9, rPerM };
    result.model.odd = { r.z0_odd, r.delay_odd_ps_per_mm * 1e-9, rPerM };
    return m_cache.emplace( key, result ).first->second;
}


std::optional<SI_LINE_MODEL> SI_STACKUP_LINE_PARAMS::Single( PCB_LAYER_ID aLayer, int aWidth,
                                                             wxString* aError ) const
{
    const RESULT& r = analyse( aLayer, aWidth, 0 );

    if( !r.ok )
    {
        if( aError )
            *aError = r.error;

        return std::nullopt;
    }

    return r.model.odd;
}


std::optional<SI_PAIR_MODEL> SI_STACKUP_LINE_PARAMS::Coupled( PCB_LAYER_ID aLayer, int aWidth, int aGap,
                                                              wxString* aError ) const
{
    const RESULT& r = analyse( aLayer, aWidth, aGap );

    if( !r.ok )
    {
        if( aError )
            *aError = r.error;

        return std::nullopt;
    }

    return r.model;
}


void SI_FIXED_LINE_PARAMS::Set( PCB_LAYER_ID aLayer, int aWidth, const SI_LINE_MODEL& aModel )
{
    m_single[{ aLayer, aWidth }] = aModel;
}


void SI_FIXED_LINE_PARAMS::SetPair( PCB_LAYER_ID aLayer, int aWidth, int aGap, const SI_PAIR_MODEL& aModel )
{
    m_pairs[{ aLayer, aWidth, aGap }] = aModel;
}


std::optional<SI_LINE_MODEL> SI_FIXED_LINE_PARAMS::Single( PCB_LAYER_ID aLayer, int aWidth, wxString* aError ) const
{
    auto it = m_single.find( { aLayer, aWidth } );

    if( it != m_single.end() )
        return it->second;

    if( aError )
        *aError = wxString::Format( wxS( "No line model for a %g mm track on %s" ), aWidth / 1e6,
                                    LayerName( aLayer ) );

    return std::nullopt;
}


std::optional<SI_PAIR_MODEL> SI_FIXED_LINE_PARAMS::Coupled( PCB_LAYER_ID aLayer, int aWidth, int aGap,
                                                            wxString* aError ) const
{
    auto it = m_pairs.find( { aLayer, aWidth, aGap } );

    if( it != m_pairs.end() )
        return it->second;

    if( aError )
        *aError = wxString::Format( wxS( "No line model for a %g mm pair, %g mm apart, on %s" ), aWidth / 1e6,
                                    aGap / 1e6, LayerName( aLayer ) );

    return std::nullopt;
}
