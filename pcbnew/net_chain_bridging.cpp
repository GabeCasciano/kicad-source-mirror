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

#include <net_chain_bridging.h>

#include <queue>
#include <unordered_map>

#include <base_units.h>
#include <board.h>
#include <footprint.h>
#include <geometry/shape_line_chain.h>
#include <length_delay_calculation/length_delay_calculation.h>
#include <math/vector2d.h>
#include <netclass.h>
#include <netinfo.h>
#include <pad.h>
#include <pcb_track.h>
#include <xsignals/net_chains.h>


namespace
{
/// The builder's chain called @a aNetChain, or nullptr for hand-tagged (upstream) chains.
const NET_CHAIN* builderChain( const BOARD* aBoard, const wxString& aNetChain )
{
    if( !aBoard || aNetChain.IsEmpty() )
        return nullptr;

    return aBoard->GetNetChains().Find( aNetChain );
}


TUNING_PROFILE_GEOMETRY_CONTEXT bridgeContext( const PAD& aA )
{
    NETINFO_ITEM*       net = aA.GetNet();
    const NETCLASS*     netclass = net ? net->GetNetClass() : nullptr;
    const FOOTPRINT*    footprint = aA.GetParentFootprint();

    TUNING_PROFILE_GEOMETRY_CONTEXT ctx;
    ctx.NetClass = netclass;
    ctx.Layer = footprint ? footprint->GetLayer() : F_Cu;
    ctx.Width = netclass ? netclass->GetTrackWidth() : 0;
    return ctx;
}


int64_t delayOfLine( const BOARD& aBoard, const VECTOR2I& aFrom, const VECTOR2I& aTo,
                     const TUNING_PROFILE_GEOMETRY_CONTEXT& aCtx )
{
    LENGTH_DELAY_CALCULATION* calc = aBoard.GetLengthCalculation();

    if( !calc || !aCtx.NetClass )
        return 0;

    SHAPE_LINE_CHAIN line( { aFrom, aTo } );
    return calc->CalculatePropagationDelayForShapeLineChain( line, aCtx );
}
} // namespace


int64_t NetChainBridgeDelay( const BOARD& aBoard, const PAD& aA, const PAD& aB )
{
    return delayOfLine( aBoard, aA.GetCenter(), aB.GetCenter(), bridgeContext( aA ) );
}


double FootprintChainBridgingLength( const FOOTPRINT* aFootprint, const wxString& aNetChain )
{
    if( !aFootprint || aNetChain.IsEmpty() )
        return 0.0;

    if( const NET_CHAIN* chain = builderChain( aFootprint->GetBoard(), aNetChain ) )
    {
        double length = 0.0;

        for( const NET_CHAIN_BRIDGE& bridge : chain->bridges )
        {
            if( bridge.footprint == aFootprint )
                length += static_cast<double>( bridge.Length() );
        }

        return length;
    }

    std::vector<const PAD*> chainPads;

    for( const PAD* pad : aFootprint->Pads() )
    {
        const NETINFO_ITEM* pn = pad->GetNet();

        if( !pn || pn->GetNetChain() != aNetChain )
            continue;

        chainPads.push_back( pad );
    }

    if( chainPads.size() < 2 )
        return 0.0;

    int firstNet = chainPads.front()->GetNetCode();

    auto crossesNet = [firstNet]( const PAD* p ) { return p->GetNetCode() != firstNet; };

    if( !std::any_of( chainPads.begin() + 1, chainPads.end(), crossesNet ) )
        return 0.0;

    double maxSpan = 0.0;

    for( size_t i = 0; i < chainPads.size(); ++i )
    {
        for( size_t j = i + 1; j < chainPads.size(); ++j )
        {
            if( chainPads[i]->GetNetCode() == chainPads[j]->GetNetCode() )
                continue;

            VECTOR2D delta = VECTOR2D( chainPads[i]->GetCenter() )
                           - VECTOR2D( chainPads[j]->GetCenter() );
            maxSpan = std::max( maxSpan, delta.EuclideanNorm() );
        }
    }

    return maxSpan;
}


double BoardChainBridgingLength( const BOARD* aBoard, const wxString& aNetChain )
{
    if( !aBoard || aNetChain.IsEmpty() )
        return 0.0;

    if( const NET_CHAIN* chain = builderChain( aBoard, aNetChain ) )
    {
        double length = 0.0;

        for( const NET_CHAIN_BRIDGE& bridge : chain->bridges )
            length += static_cast<double>( bridge.Length() );

        return length;
    }

    double total = 0.0;

    for( const FOOTPRINT* fp : aBoard->Footprints() )
        total += FootprintChainBridgingLength( fp, aNetChain );

    return total;
}


double ChainBridgingDelayPerMm( const BOARD* aBoard, const wxString& aNetChain, const double aDefaultBridgeUnitDelay )
{
    // kicad-custom: a builder chain prices its bridges like a track in the first bridge's
    // context (one millimetre of it), 0 without bridges.
    if( const NET_CHAIN* chain = builderChain( aBoard, aNetChain ) )
    {
        if( chain->bridges.empty() || !chain->bridges.front().padA )
            return 0.0;

        return static_cast<double>( delayOfLine( *aBoard, VECTOR2I( 0, 0 ), VECTOR2I( pcbIUScale.mmToIU( 1.0 ), 0 ),
                                                 bridgeContext( *chain->bridges.front().padA ) ) );
    }

    // kicad-custom (port): KiCad 10.0.8 tuning profiles have no net-chain bridge propagation
    // delay field (upstream a5e880ee32), so hand-tagged chains use the caller's default.
    return aDefaultBridgeUnitDelay;
}


std::tuple<double, double> BoardChainBridging( const BOARD* aBoard, const wxString& aNetChain,
                                               const double aDefaultBridgeUnitDelay )
{
    if( !aBoard || aNetChain.IsEmpty() )
        return { 0.0, 0.0 };

    // kicad-custom: a builder chain sums each bridge's own delay (bridges on different
    // layers price differently).
    if( builderChain( aBoard, aNetChain ) )
    {
        double lengthIU = 0.0;
        double delayIU = 0.0;

        for( const CHAIN_BRIDGE& bridge : EnumerateChainBridges( aBoard, aNetChain ) )
        {
            lengthIU += bridge.length;
            delayIU += bridge.delay;
        }

        return { lengthIU, delayIU };
    }

    double lengthIU = BoardChainBridgingLength( aBoard, aNetChain );

    if( lengthIU <= 0.0 )
        return { 0.0, 0.0 };

    double delayIU =
            ChainBridgingDelayPerMm( aBoard, aNetChain, aDefaultBridgeUnitDelay ) * lengthIU / pcbIUScale.IU_PER_MM;

    return { lengthIU, delayIU };
}


std::vector<CHAIN_BRIDGE> EnumerateChainBridges( const BOARD* aBoard, const wxString& aNetChain,
                                                 const double aDefaultBridgeUnitDelay )
{
    std::vector<CHAIN_BRIDGE> bridges;

    if( !aBoard || aNetChain.IsEmpty() )
        return bridges;

    if( const NET_CHAIN* chain = builderChain( aBoard, aNetChain ) )
    {
        for( const NET_CHAIN_BRIDGE& bridge : chain->bridges )
        {
            if( !bridge.padA || !bridge.padB )
                continue;

            // CHAIN_BRIDGE carries mutable pads (upstream API); the builder never changes them.
            bridges.push_back( CHAIN_BRIDGE{ const_cast<PAD*>( bridge.padA ), const_cast<PAD*>( bridge.padB ),
                                             static_cast<double>( bridge.Length() ),
                                             static_cast<double>( NetChainBridgeDelay( *aBoard, *bridge.padA,
                                                                                       *bridge.padB ) ) } );
        }

        return bridges;
    }

    const double delayIUPerMm = ChainBridgingDelayPerMm( aBoard, aNetChain, aDefaultBridgeUnitDelay );

    for( FOOTPRINT* fp : aBoard->Footprints() )
    {
        if( !fp )
            continue;

        std::vector<PAD*> chainPads;

        for( PAD* pad : fp->Pads() )
        {
            const NETINFO_ITEM* pn = pad->GetNet();

            if( pn && pn->GetNetChain() == aNetChain )
                chainPads.push_back( pad );
        }

        if( chainPads.size() < 2 )
            continue;

        for( size_t i = 0; i < chainPads.size(); ++i )
        {
            for( size_t j = i + 1; j < chainPads.size(); ++j )
            {
                if( chainPads[i]->GetNetCode() == chainPads[j]->GetNetCode() )
                    continue;

                VECTOR2D delta = VECTOR2D( chainPads[i]->GetCenter() )
                               - VECTOR2D( chainPads[j]->GetCenter() );
                double   length = delta.EuclideanNorm();
                double   delay = delayIUPerMm * length / pcbIUScale.IU_PER_MM;

                bridges.push_back( CHAIN_BRIDGE{ chainPads[i], chainPads[j], length, delay } );
            }
        }
    }

    return bridges;
}


NET_CHAIN_PARTITION PartitionNetChainAroundNet( const BOARD* aBoard, int aQueryNet,
                                                const PAD* aStartPad, const PAD* aEndPad )
{
    NET_CHAIN_PARTITION result;

    if( !aBoard || !aStartPad || !aEndPad || aStartPad == aEndPad )
    {
        result.status = NET_CHAIN_PARTITION_STATUS::INVALID_INPUT;
        return result;
    }

    // Pads must live on this board.  Cross-board references would silently produce
    // incorrect partitions, since EnumerateChainBridges() walks aBoard's footprints.
    if( aStartPad->GetBoard() != aBoard || aEndPad->GetBoard() != aBoard )
    {
        result.status = NET_CHAIN_PARTITION_STATUS::INVALID_INPUT;
        return result;
    }

    NETINFO_ITEM* queryNetInfo = aBoard->FindNet( aQueryNet );

    if( !queryNetInfo || queryNetInfo->GetNetChain().IsEmpty() )
    {
        result.status = NET_CHAIN_PARTITION_STATUS::QUERY_NET_NOT_IN_CHAIN;
        return result;
    }

    // Compare by NETINFO pointer rather than netcode so a pad with a stale netcode (e.g.
    // copied from another board with the same code) is rejected.
    if( aStartPad->GetNet() != queryNetInfo )
    {
        result.status = NET_CHAIN_PARTITION_STATUS::START_PAD_NOT_ON_QUERY;
        return result;
    }

    if( aEndPad->GetNet() != queryNetInfo )
    {
        result.status = NET_CHAIN_PARTITION_STATUS::END_PAD_NOT_ON_QUERY;
        return result;
    }

    const wxString&           chainName = queryNetInfo->GetNetChain();
    std::vector<CHAIN_BRIDGE> bridges = EnumerateChainBridges( aBoard, chainName );

    // Cut-graph adjacency: every chain bridge becomes an undirected edge between its
    // two pads' netcodes, except edges incident on aQueryNet.  Removing aQueryNet
    // effectively partitions the chain at the inspected net.
    std::unordered_map<int, std::set<int>> adjacency;

    // Multi-pad parts can contribute several cross-net neighbors for one endpoint pad;
    // seed every such neighbor so BFS reaches all of them.
    std::set<int> startSeeds;
    std::set<int> endSeeds;
    bool          queryNetHasBridge = false;

    auto seedIfEndpoint = [&]( const PAD* aBridgePad, int aNeighborNet,
                               const PAD* aQueryPad, std::set<int>& aSeeds )
    {
        if( aBridgePad == aQueryPad && aNeighborNet != aQueryNet )
            aSeeds.insert( aNeighborNet );
    };

    for( const CHAIN_BRIDGE& br : bridges )
    {
        if( !br.padA || !br.padB )
            continue;

        int netA = br.padA->GetNetCode();
        int netB = br.padB->GetNetCode();

        if( netA == aQueryNet || netB == aQueryNet )
        {
            queryNetHasBridge = true;
            seedIfEndpoint( br.padA, netB, aStartPad, startSeeds );
            seedIfEndpoint( br.padB, netA, aStartPad, startSeeds );
            seedIfEndpoint( br.padA, netB, aEndPad, endSeeds );
            seedIfEndpoint( br.padB, netA, aEndPad, endSeeds );
            continue;
        }

        adjacency[netA].insert( netB );
        adjacency[netB].insert( netA );
    }

    // Distinguish "chain has nothing to partition" from "query net is unbridged in this
    // chain".  Both produce empty answers but mean different things to the caller.
    if( !queryNetHasBridge )
    {
        result.status = NET_CHAIN_PARTITION_STATUS::NO_CHAIN_BRIDGES;
        return result;
    }

    auto bfsFill = [&]( const std::set<int>& aSeeds, std::set<int>& aOut )
    {
        std::queue<int> frontier;

        for( int seed : aSeeds )
        {
            if( aOut.insert( seed ).second )
                frontier.push( seed );
        }

        while( !frontier.empty() )
        {
            int cur = frontier.front();
            frontier.pop();

            auto it = adjacency.find( cur );

            if( it == adjacency.end() )
                continue;

            for( int nbr : it->second )
            {
                if( aOut.insert( nbr ).second )
                    frontier.push( nbr );
            }
        }
    };

    bfsFill( startSeeds, result.beforeStart );
    bfsFill( endSeeds, result.afterEnd );

    for( int net : result.beforeStart )
    {
        if( result.afterEnd.count( net ) )
        {
            result.status = NET_CHAIN_PARTITION_STATUS::AMBIGUOUS_OVERLAP;
            return result;
        }
    }

    result.status = NET_CHAIN_PARTITION_STATUS::OK;
    return result;
}
