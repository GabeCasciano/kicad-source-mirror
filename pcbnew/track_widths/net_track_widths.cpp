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
 * @file net_track_widths.cpp
 * kicad-custom Track Widths panel: the track width rules of a net on each copper layer.
 */

#include <track_widths/net_track_widths.h>

#include <base_units.h>
#include <board.h>
#include <board_design_settings.h>
#include <drc/drc_engine.h>
#include <drc/drc_rule.h>
#include <eda_item_flags.h>
#include <lset.h>
#include <netinfo.h>
#include <pcb_track.h>


bool NET_LAYER_WIDTH::operator==( const NET_LAYER_WIDTH& aOther ) const
{
    const MINOPTMAX<int>& a = m_Value;
    const MINOPTMAX<int>& b = aOther.m_Value;

    return m_Layer == aOther.m_Layer && m_Source == aOther.m_Source
           && a.HasMin() == b.HasMin() && ( !a.HasMin() || a.Min() == b.Min() )
           && a.HasOpt() == b.HasOpt() && ( !a.HasOpt() || a.Opt() == b.Opt() )
           && a.HasMax() == b.HasMax() && ( !a.HasMax() || a.Max() == b.Max() );
}


std::vector<NET_LAYER_WIDTH> ComputeNetTrackWidths( const BOARD* aBoard, int aNetCode )
{
    std::vector<NET_LAYER_WIDTH> rows;

    if( !aBoard || aNetCode <= 0 || !aBoard->FindNet( aNetCode ) )
        return rows;

    std::shared_ptr<DRC_ENGINE> engine = aBoard->GetDesignSettings().m_DRCEngine;

    if( !engine )
        return rows;

    // A zero-length track of the net, away from the board and everything on it (rule areas
    // included), so no insideArea()/intersectsArea() condition can match.  ROUTER_TRANSIENT
    // keeps the rule functions from reading or filling the board's area caches with it.
    const VECTOR2I outside = aBoard->ComputeBoundingBox( false ).GetOrigin()
                             - VECTOR2I( pcbIUScale.mmToIU( 10 ), pcbIUScale.mmToIU( 10 ) );

    PCB_TRACK track( const_cast<BOARD*>( aBoard ) );
    track.SetFlags( ROUTER_TRANSIENT );
    track.SetNetCode( aNetCode );
    track.SetStart( outside );
    track.SetEnd( outside );

    for( PCB_LAYER_ID layer : aBoard->GetEnabledLayers().CuStack() )
    {
        track.SetLayer( layer );

        DRC_CONSTRAINT constraint = engine->EvalRules( TRACK_WIDTH_CONSTRAINT, &track, nullptr,
                                                       layer );

        rows.push_back( { layer, constraint.Value(), constraint.GetName() } );
    }

    return rows;
}
