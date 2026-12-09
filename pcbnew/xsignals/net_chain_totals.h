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

#ifndef PCBNEW_XSIGNALS_NET_CHAIN_TOTALS_H
#define PCBNEW_XSIGNALS_NET_CHAIN_TOTALS_H

#include <cstdint>
#include <map>
#include <optional>
#include <set>

#include <wx/string.h>

#include <core/minoptmax.h>
#include <drc/drc_chain_topology.h>

class BOARD;
class BOARD_CONNECTED_ITEM;
struct NET_CHAIN;


/**
 * kicad-custom xSignals: the one length and one delay of a chain.
 *
 * With two ends and a tree between them, the trunk from end A to end B (copper measured like a
 * net's routed length, plus bridges and pad-to-die; stubs left out).  Otherwise the sum of every
 * member net's routed length plus every bridge.
 */
struct NET_CHAIN_TOTALS
{
    int64_t                length = 0;       ///< IU
    int64_t                delay = 0;        ///< attoseconds
    int64_t                bridgeLength = 0; ///< all bridges of the chain
    int64_t                bridgeDelay = 0;
    bool                   fromTrunk = false; ///< false: Σ member nets + bridges
    CHAIN_TOPOLOGY::STATUS status = CHAIN_TOPOLOGY::STATUS::NO_ITEMS;
};


NET_CHAIN_TOTALS ComputeNetChainTotals( BOARD& aBoard, const NET_CHAIN& aChain );

/// Totals of every chain of BOARD::GetNetChains(), by chain name.
std::map<wxString, NET_CHAIN_TOTALS> ComputeAllNetChainTotals( BOARD& aBoard );

/// Every track, arc, via and pad of the chain's member nets (what CHAIN_TOPOLOGY is given).
std::set<BOARD_CONNECTED_ITEM*> NetChainItems( BOARD& aBoard, const NET_CHAIN& aChain );

/**
 * A net's routed length (and delay) as the matched-length DRC measures it: every track, arc,
 * via and pad of the net, vias optimised, tracks merged and clipped in pads.
 */
int64_t NetRoutedLength( BOARD& aBoard, int aNetCode, int64_t* aDelay = nullptr );

/**
 * What a chain still needs to reach its target, target − @a aTotal (same units as the target).
 * The target is opt, else the midpoint of min and max; with one bound only, the distance back
 * inside that bound (0 when inside).  No bounds: nullopt.
 */
std::optional<int64_t> ChainRemaining( int64_t aTotal, const MINOPTMAX<int>& aTarget );

#endif // PCBNEW_XSIGNALS_NET_CHAIN_TOTALS_H
