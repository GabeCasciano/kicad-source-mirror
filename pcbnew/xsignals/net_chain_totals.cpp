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

#include "net_chain_totals.h"

#include <cmath>
#include <memory>
#include <mutex>
#include <set>
#include <vector>

#include <board.h>
#include <footprint.h>
#include <length_delay_calculation/length_delay_calculation.h>
#include <net_chain_bridging.h>
#include <netinfo.h>
#include <pad.h>
#include <pcb_track.h>
#include <xsignals/net_chains.h>


namespace
{
/// Every track, arc, via and pad of the nets in @a aNets, by net.
std::map<int, std::vector<BOARD_CONNECTED_ITEM*>> itemsOfNets( BOARD& aBoard, const std::set<int>& aNets )
{
    std::map<int, std::vector<BOARD_CONNECTED_ITEM*>> items;

    for( PCB_TRACK* track : aBoard.Tracks() )
    {
        if( aNets.count( track->GetNetCode() ) )
            items[track->GetNetCode()].push_back( track );
    }

    for( FOOTPRINT* fp : aBoard.Footprints() )
    {
        for( PAD* pad : fp->Pads() )
        {
            if( aNets.count( pad->GetNetCode() ) )
                items[pad->GetNetCode()].push_back( pad );
        }
    }

    return items;
}


std::set<int> memberNets( const NET_CHAIN& aChain )
{
    std::set<int> nets;

    for( const NETINFO_ITEM* net : aChain.members )
        nets.insert( net->GetNetCode() );

    return nets;
}


int64_t routedLength( BOARD& aBoard, const std::vector<BOARD_CONNECTED_ITEM*>& aItems, int64_t* aDelay )
{
    LENGTH_DELAY_CALCULATION* calc = aBoard.GetLengthCalculation();

    if( aDelay )
        *aDelay = 0;

    if( !calc || aItems.empty() )
        return 0;

    std::vector<LENGTH_DELAY_CALCULATION_ITEM> lengthItems;

    for( BOARD_CONNECTED_ITEM* item : aItems )
    {
        LENGTH_DELAY_CALCULATION_ITEM lengthItem = calc->GetLengthCalculationItem( item );

        if( lengthItem.Type() != LENGTH_DELAY_CALCULATION_ITEM::TYPE::UNKNOWN )
            lengthItems.emplace_back( lengthItem );
    }

    if( lengthItems.empty() )
        return 0;

    // Same options as DRC_TEST_PROVIDER_MATCHED_LENGTH.
    constexpr PATH_OPTIMISATIONS opts = {
        .OptimiseVias = true, .MergeTracks = true, .OptimiseTracesInPads = true, .InferViaInPad = false
    };

    LENGTH_DELAY_STATS stats = calc->CalculateLengthDetails(
            lengthItems, opts, nullptr, nullptr, LENGTH_DELAY_LAYER_OPT::NO_LAYER_DETAIL,
            aDelay ? LENGTH_DELAY_DOMAIN_OPT::WITH_DELAY_DETAIL : LENGTH_DELAY_DOMAIN_OPT::NO_DELAY_DETAIL );

    if( aDelay )
        *aDelay = stats.TotalDelay();

    return stats.TotalLength();
}
} // namespace


int64_t NetRoutedLength( BOARD& aBoard, int aNetCode, int64_t* aDelay )
{
    if( aDelay )
        *aDelay = 0;

    if( aNetCode <= 0 )
        return 0;

    std::map<int, std::vector<BOARD_CONNECTED_ITEM*>> items = itemsOfNets( aBoard, { aNetCode } );
    return routedLength( aBoard, items[aNetCode], aDelay );
}


std::set<BOARD_CONNECTED_ITEM*> NetChainItems( BOARD& aBoard, const NET_CHAIN& aChain )
{
    std::set<BOARD_CONNECTED_ITEM*> chainItems;

    for( const auto& [net, netItems] : itemsOfNets( aBoard, memberNets( aChain ) ) )
        chainItems.insert( netItems.begin(), netItems.end() );

    return chainItems;
}


/// The totals of a board's own chains for one board state (see NET_CHAINS::TotalsCache()).
struct NET_CHAIN_TOTALS_CACHE
{
    uint64_t                             generation = 0;
    int                                  timeStamp = 0;
    uint64_t                             epoch = 0;
    std::map<wxString, NET_CHAIN_TOTALS> totals;
};


namespace
{
std::mutex g_totalsCacheMutex;   ///< DRC providers may ask from several threads


NET_CHAIN_TOTALS measureNetChain( BOARD& aBoard, const NET_CHAIN& aChain )
{
    NET_CHAIN_TOTALS totals;

    for( const NET_CHAIN_BRIDGE& bridge : aChain.bridges )
    {
        if( !bridge.padA || !bridge.padB )
            continue;

        totals.bridgeLength += bridge.Length();
        totals.bridgeDelay += NetChainBridgeDelay( aBoard, *bridge.padA, *bridge.padB );
    }

    std::map<int, std::vector<BOARD_CONNECTED_ITEM*>> items = itemsOfNets( aBoard, memberNets( aChain ) );

    if( aChain.terminalA == niluuid || aChain.terminalB == niluuid )
    {
        totals.status = CHAIN_TOPOLOGY::STATUS::NO_TERMINAL_PADS;
    }
    else
    {
        std::set<BOARD_CONNECTED_ITEM*> chainItems;

        for( const auto& [net, netItems] : items )
            chainItems.insert( netItems.begin(), netItems.end() );

        CHAIN_TOPOLOGY topology( &aBoard, aChain.name, chainItems );
        totals.status = topology.GetStatus();

        if( topology.IsValid() )
        {
            totals.length = std::llround( topology.TrunkLength() );
            totals.delay = std::llround( topology.TrunkDelay() );
            totals.fromTrunk = true;
            return totals;
        }
    }

    // No ends, a loop or a gap: every member net plus every bridge.
    totals.length = totals.bridgeLength;
    totals.delay = totals.bridgeDelay;

    for( const auto& [net, netItems] : items )
    {
        int64_t delay = 0;
        totals.length += routedLength( aBoard, netItems, &delay );
        totals.delay += delay;
    }

    return totals;
}
} // namespace


NET_CHAIN_TOTALS ComputeNetChainTotals( BOARD& aBoard, const NET_CHAIN& aChain )
{
    const NET_CHAINS& chains = aBoard.GetNetChains();

    // Only the board's own chains are kept (a Board Setup preview chain of that name is not).
    if( chains.Find( aChain.name ) != &aChain )
        return measureNetChain( aBoard, aChain );

    // The net inspector updates and the tuning HUD redraws ask again and again; measure once
    // per board state: this rebuild of the chains, the board time stamp (commits, undo, DRC)
    // and BOARD's change notifications (a commit announces its items before the time stamp).
    const uint64_t generation = chains.Generation();
    const int      timeStamp = aBoard.GetTimeStamp();
    const uint64_t epoch = chains.TotalsEpoch();

    auto isCurrent = [&]( const std::shared_ptr<NET_CHAIN_TOTALS_CACHE>& aCache )
    {
        return aCache && aCache->generation == generation && aCache->timeStamp == timeStamp
               && aCache->epoch == epoch;
    };

    {
        std::lock_guard<std::mutex> lock( g_totalsCacheMutex );
        std::shared_ptr<NET_CHAIN_TOTALS_CACHE>& cache = chains.TotalsCache();

        if( isCurrent( cache ) )
        {
            if( auto it = cache->totals.find( aChain.name ); it != cache->totals.end() )
                return it->second;
        }
    }

    NET_CHAIN_TOTALS totals = measureNetChain( aBoard, aChain );

    std::lock_guard<std::mutex> lock( g_totalsCacheMutex );
    std::shared_ptr<NET_CHAIN_TOTALS_CACHE>& cache = chains.TotalsCache();

    if( !isCurrent( cache ) )
    {
        cache = std::make_shared<NET_CHAIN_TOTALS_CACHE>();
        cache->generation = generation;
        cache->timeStamp = timeStamp;
        cache->epoch = epoch;
    }

    cache->totals[aChain.name] = totals;
    return totals;
}


std::map<wxString, NET_CHAIN_TOTALS> ComputeAllNetChainTotals( BOARD& aBoard )
{
    std::map<wxString, NET_CHAIN_TOTALS> all;

    for( const NET_CHAIN& chain : aBoard.GetNetChains().All() )
        all[chain.name] = ComputeNetChainTotals( aBoard, chain );

    return all;
}


std::optional<int64_t> ChainRemaining( int64_t aTotal, const MINOPTMAX<int>& aTarget )
{
    if( aTarget.HasOpt() )
        return static_cast<int64_t>( aTarget.Opt() ) - aTotal;

    if( aTarget.HasMin() && aTarget.HasMax() )
        return ( static_cast<int64_t>( aTarget.Min() ) + aTarget.Max() ) / 2 - aTotal;

    if( aTarget.HasMax() )
        return aTotal > aTarget.Max() ? aTarget.Max() - aTotal : 0;

    if( aTarget.HasMin() )
        return aTotal < aTarget.Min() ? aTarget.Min() - aTotal : 0;

    return std::nullopt;
}
