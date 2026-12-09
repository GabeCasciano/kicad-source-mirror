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

#include "net_chain_path.h"

#include <cmath>

#include <board.h>
#include <length_delay_calculation/length_delay_calculation.h>
#include <pad.h>
#include <pcb_track.h>
#include <xsignals/net_chain_totals.h>
#include <xsignals/net_chains.h>


namespace
{
/// A pad's pad-to-die length; its delay in @a aDelay.
int64_t padToDie( BOARD& aBoard, const PAD* aPad, int64_t& aDelay )
{
    aDelay = 0;

    LENGTH_DELAY_CALCULATION* calc = aBoard.GetLengthCalculation();

    if( !aPad || !calc || ( aPad->GetPadToDieLength() == 0 && aPad->GetPadToDieDelay() == 0 ) )
        return 0;

    constexpr PATH_OPTIMISATIONS opts = {
        .OptimiseVias = false, .MergeTracks = false, .OptimiseTracesInPads = false, .InferViaInPad = false
    };

    std::vector<LENGTH_DELAY_CALCULATION_ITEM> items{ calc->GetLengthCalculationItem( aPad ) };
    LENGTH_DELAY_STATS stats = calc->CalculateLengthDetails( items, opts, nullptr, nullptr,
                                                             LENGTH_DELAY_LAYER_OPT::NO_LAYER_DETAIL,
                                                             LENGTH_DELAY_DOMAIN_OPT::WITH_DELAY_DETAIL );
    aDelay = stats.PadToDieDelay;
    return stats.PadToDieLength;
}


NET_CHAIN_SEGMENT padSegment( BOARD& aBoard, const PAD* aPad, PCB_LAYER_ID aLayer )
{
    NET_CHAIN_SEGMENT segment;
    segment.kind = NET_CHAIN_SEGMENT::KIND::PAD;
    segment.item = aPad;
    segment.start = aPad->GetCenter();
    segment.end = aPad->GetCenter();
    segment.layer = aLayer;
    segment.length = padToDie( aBoard, aPad, segment.delay );
    return segment;
}


const NET_CHAIN_BRIDGE* findBridge( const NET_CHAIN& aChain, const PAD* aA, const PAD* aB )
{
    for( const NET_CHAIN_BRIDGE& bridge : aChain.bridges )
    {
        if( ( bridge.padA == aA && bridge.padB == aB ) || ( bridge.padA == aB && bridge.padB == aA ) )
            return &bridge;
    }

    return nullptr;
}


bool isBridgePad( const CHAIN_TOPOLOGY::TRUNK_EDGE& aEdge, const PAD* aPad )
{
    return !aEdge.item && ( aEdge.bridgePadA == aPad || aEdge.bridgePadB == aPad );
}
} // namespace


NET_CHAIN_PATH GetNetChainPath( BOARD& aBoard, const NET_CHAIN& aChain )
{
    NET_CHAIN_PATH path;

    const PAD* endA = aChain.terminalA == niluuid ? nullptr : aBoard.FindPadByUuid( aChain.terminalA );
    const PAD* endB = aChain.terminalB == niluuid ? nullptr : aBoard.FindPadByUuid( aChain.terminalB );

    if( !endA || !endB )
    {
        path.status = CHAIN_TOPOLOGY::STATUS::NO_TERMINAL_PADS;
        return path;
    }

    CHAIN_TOPOLOGY topology( &aBoard, aChain.name, NetChainItems( aBoard, aChain ) );
    path.status = topology.GetStatus();

    if( !topology.IsValid() )
        return path;

    path.stubs = topology.Stubs();

    const std::vector<CHAIN_TOPOLOGY::TRUNK_EDGE>& trunk = topology.Trunk();

    path.trunk.push_back( padSegment( aBoard, endA, trunk.empty() ? UNDEFINED_LAYER : trunk.front().layer ) );

    for( size_t i = 0; i < trunk.size(); ++i )
    {
        const CHAIN_TOPOLOGY::TRUNK_EDGE& edge = trunk[i];
        const int64_t                     length = std::llround( edge.length );
        const int64_t                     delay = std::llround( edge.delay );

        if( !edge.item )
        {
            NET_CHAIN_SEGMENT segment;
            segment.kind = NET_CHAIN_SEGMENT::KIND::BRIDGE;
            segment.bridge = findBridge( aChain, edge.bridgePadA, edge.bridgePadB );
            segment.start = edge.a;
            segment.end = edge.b;
            segment.layer = edge.layer;
            segment.length = length;
            segment.delay = delay;

            for( const PAD* pad : { edge.bridgePadA, edge.bridgePadB } )
            {
                int64_t padDelay = 0;
                segment.length += padToDie( aBoard, pad, padDelay );
                segment.delay += padDelay;
            }

            path.trunk.push_back( segment );
        }
        else if( edge.item->Type() == PCB_VIA_T && path.trunk.back().kind == NET_CHAIN_SEGMENT::KIND::VIA
                 && path.trunk.back().item == edge.item )
        {
            // One via crossing several layer pairs is one segment.
            NET_CHAIN_SEGMENT& via = path.trunk.back();
            via.end = edge.b;
            via.toLayer = edge.toLayer;
            via.length += length;
            via.delay += delay;
        }
        else
        {
            NET_CHAIN_SEGMENT segment;
            segment.item = edge.item;
            segment.start = edge.a;
            segment.end = edge.b;
            segment.layer = edge.layer;
            segment.length = length;
            segment.delay = delay;

            switch( edge.item->Type() )
            {
            case PCB_VIA_T:
                segment.kind = NET_CHAIN_SEGMENT::KIND::VIA;
                segment.toLayer = edge.toLayer;
                break;

            case PCB_ARC_T:  segment.kind = NET_CHAIN_SEGMENT::KIND::ARC;   break;
            default:         segment.kind = NET_CHAIN_SEGMENT::KIND::TRACK; break;
            }

            path.trunk.push_back( segment );
        }

        // A pad the trunk passes through (not a bridge's own pad, not end B).
        if( edge.padAtB && edge.padAtB != endB && !isBridgePad( edge, edge.padAtB )
            && !( i + 1 < trunk.size() && isBridgePad( trunk[i + 1], edge.padAtB ) ) )
        {
            path.trunk.push_back( padSegment( aBoard, edge.padAtB, edge.toLayer ) );
        }
    }

    path.trunk.push_back( padSegment( aBoard, endB, trunk.empty() ? UNDEFINED_LAYER : trunk.back().toLayer ) );
    return path;
}
