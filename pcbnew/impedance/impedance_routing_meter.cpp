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

#include <impedance/impedance_routing_meter.h>

#include <algorithm>

#include <impedance/impedance_cache.h>
#include <netclass.h>
#include <netinfo.h>


IMPEDANCE_ROUTING_METER::IMPEDANCE_ROUTING_METER( IMPEDANCE_CACHE& aCache ) :
        m_cache( aCache )
{
}


const TUNING_PROFILE* IMPEDANCE_ROUTING_METER::profileFor( const BOARD_IMPEDANCE&         aImpedance,
                                                           const IMPEDANCE_ROUTING_STATE& aState,
                                                           const NETCLASS**               aNetclass ) const
{
    if( aState.Nets.empty() || !aState.Nets.front() )
        return nullptr;

    // NETINFO_ITEM::GetNetClass() has no const overload; it only reads
    const NETCLASS*       netclass = const_cast<NETINFO_ITEM*>( aState.Nets.front() )->GetNetClass();
    const TUNING_PROFILE* profile = aImpedance.FindProfile( netclass );

    if( !profile || !( profile->m_TargetImpedance > 0.0 ) || !aImpedance.FindProfileData( profile->m_ProfileName ) )
        return nullptr;

    const bool differential = profile->m_Type == TUNING_PROFILE::PROFILE_TYPE::DIFFERENTIAL;

    if( differential != aState.DiffPair )
        return nullptr;

    if( aNetclass )
        *aNetclass = netclass;

    return profile;
}


IMPEDANCE_ROUTING_DISPLAY IMPEDANCE_ROUTING_METER::Update( const BOARD_IMPEDANCE&         aImpedance,
                                                           const IMPEDANCE_ROUTING_STATE& aState, bool aEnabled )
{
    IMPEDANCE_ROUTING_DISPLAY display;
    const NETCLASS*           netclass = nullptr;
    const TUNING_PROFILE*     profile = aEnabled ? profileFor( aImpedance, aState, &netclass ) : nullptr;

    if( !profile || aState.Width <= 0 )
        return display;

    const IMPEDANCE_PROFILE_DATA* data = aImpedance.FindProfileData( profile->m_ProfileName );
    const double                  tol = data ? data->TolerancePct : 10.0;
    const double                  target = profile->m_TargetImpedance;

    display.Visible = true;
    display.Title = profile->m_ProfileName + wxString::FromUTF8( " \xC2\xB7 " ) + aImpedance.LayerName( aState.Layer );
    display.TargetText = wxString::Format( wxS( "%g " ), target ) + wxString::FromUTF8( "\xCE\xA9 \xC2\xB1 " )
                         + wxString::Format( wxS( "%g%%" ), tol );

    const REFERENCE_LAYERS refs = aImpedance.GetReferenceLayers( aState.Layer, netclass );

    IMPEDANCE_KEY key;
    key.Layer = aState.Layer;
    key.Width = aState.Width;
    key.Gap = aState.DiffPair ? std::max( aState.Gap, 0 ) : 0;
    key.TopRef = refs.first;
    key.BottomRef = refs.second;

    const std::optional<LINE_IMPEDANCE> result = m_cache.Get( key );

    if( !result )
    {
        display.ValueText = wxString::FromUTF8( "\xE2\x80\xA6" );     // …
        return display;
    }

    const std::optional<double> z = aState.DiffPair ? result->zdiff : std::optional<double>( result->z0 );

    if( !result->valid || !z )
    {
        display.ValueText = wxString::FromUTF8( "\xE2\x80\x94" );     // —
        return display;
    }

    display.ValueText = FormatOhms( *z );
    display.Meter = ComputeImpedanceMeter( *z, target, tol );
    return display;
}


void IMPEDANCE_ROUTING_METER::Prewarm( const BOARD_IMPEDANCE& aImpedance, const IMPEDANCE_ROUTING_STATE& aState )
{
    const NETCLASS*       netclass = nullptr;
    const TUNING_PROFILE* profile = profileFor( aImpedance, aState, &netclass );

    if( !profile )
        return;

    const bool differential = profile->m_Type == TUNING_PROFILE::PROFILE_TYPE::DIFFERENTIAL;

    for( const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& entry : profile->m_TrackPropagationEntries )
    {
        if( entry.GetWidth() <= 0 )
            continue;

        const REFERENCE_LAYERS refs = aImpedance.GetReferenceLayers( entry.GetSignalLayer(), netclass );

        IMPEDANCE_KEY key;
        key.Layer = entry.GetSignalLayer();
        key.Width = entry.GetWidth();
        key.Gap = differential ? std::max( entry.GetDiffPairGap(), 0 ) : 0;
        key.TopRef = refs.first;
        key.BottomRef = refs.second;

        (void) m_cache.Get( key );
    }
}
