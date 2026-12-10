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

#include <impedance/impedance_selection.h>

#include <algorithm>
#include <map>
#include <tuple>

#include <drc/drc_engine.h>
#include <netclass.h>
#include <pcb_track.h>


std::vector<IMPEDANCE_SELECTION_GROUP> GroupSelectedTracks( const BOARD_IMPEDANCE&              aImpedance,
                                                            const std::vector<const PCB_TRACK*>& aTracks )
{
    struct ACCUMULATOR
    {
        IMPEDANCE_SELECTION_GROUP Group;
        wxString                  PositiveNet, NegativeNet, OtherNet;
    };

    // (net or pair base, layer, width, gap or -1)
    std::map<std::tuple<wxString, int, int, int>, ACCUMULATOR> groups;

    for( const PCB_TRACK* track : aTracks )
    {
        if( !track || ( track->Type() != PCB_TRACE_T && track->Type() != PCB_ARC_T ) )
            continue;

        const wxString netname = track->GetNetname();
        wxString       complement, base;
        const int      polarity = netname.IsEmpty() ? 0 : DRC_ENGINE::MatchDpSuffix( netname, complement, base );

        const TUNING_PROFILE* profile = aImpedance.FindProfile( track->GetEffectiveNetClass() );
        const bool            differential =
                profile ? profile->m_Type == TUNING_PROFILE::PROFILE_TYPE::DIFFERENTIAL : polarity != 0;

        IMPEDANCE_KEY key = aImpedance.TrackKey( *track );

        // A single-ended profile is met by the trace alone
        if( !differential )
            key.Gap = 0;

        const auto groupKey =
                std::make_tuple( polarity != 0 ? base : netname, (int) key.Layer, key.Width, key.Gap > 0 ? key.Gap : -1 );

        ACCUMULATOR& acc = groups[groupKey];

        if( acc.Group.TrackCount == 0 )
        {
            IMPEDANCE_SELECTION_GROUP& g = acc.Group;
            g.Layer = key.Layer;
            g.Width = key.Width;
            g.Gap = key.Gap > 0 ? std::optional<int>( key.Gap ) : std::nullopt;
            g.Differential = differential;
            g.Uncoupled = differential && !g.Gap;
            g.Key = key;

            if( profile )
            {
                g.Profile = profile->m_ProfileName;
                g.Target = profile->m_TargetImpedance;

                if( const IMPEDANCE_PROFILE_DATA* data = aImpedance.FindProfileData( profile->m_ProfileName ) )
                    g.TolerancePct = data->TolerancePct;
            }
        }

        acc.Group.TrackCount++;

        if( polarity > 0 )
            acc.PositiveNet = netname;
        else if( polarity < 0 )
            acc.NegativeNet = netname;
        else
            acc.OtherNet = netname;
    }

    std::vector<IMPEDANCE_SELECTION_GROUP> result;

    for( auto& [groupKey, acc] : groups )
    {
        wxString nets = acc.OtherNet;

        for( const wxString& net : { acc.PositiveNet, acc.NegativeNet } )
        {
            if( net.IsEmpty() )
                continue;

            nets = nets.IsEmpty() ? net : nets + wxS( " / " ) + net;
        }

        acc.Group.Nets = nets;
        result.push_back( std::move( acc.Group ) );
    }

    std::stable_sort( result.begin(), result.end(),
                      [&]( const IMPEDANCE_SELECTION_GROUP& a, const IMPEDANCE_SELECTION_GROUP& b )
                      {
                          return std::make_tuple( a.Nets, aImpedance.CopperIndex( a.Layer ), a.Width,
                                                  a.Gap.value_or( 0 ) )
                                 < std::make_tuple( b.Nets, aImpedance.CopperIndex( b.Layer ), b.Width,
                                                    b.Gap.value_or( 0 ) );
                      } );

    return result;
}
