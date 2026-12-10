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

#ifndef PCBNEW_XSIGNALS_NET_CHAIN_PATH_H
#define PCBNEW_XSIGNALS_NET_CHAIN_PATH_H

#include <cstdint>
#include <vector>

#include <drc/drc_chain_topology.h>
#include <layer_ids.h>
#include <math/vector2d.h>

class BOARD;
class BOARD_CONNECTED_ITEM;
struct NET_CHAIN;
struct NET_CHAIN_BRIDGE;


/**
 * kicad-custom xSignals: one piece of a chain's path from end A to end B.
 *
 * PAD: an end pad, or a pad the trunk passes through (length/delay: its pad-to-die).
 * TRACK / ARC: a track or arc, or the part of one on the trunk when a stub splits it (the two
 * halves are two segments with the same item).  VIA: a via, start == end, from layer to toLayer.
 * BRIDGE: a series part, pad to pad (length/delay include its two pads' pad-to-die).
 * Lengths and delays are what the chain total counts; their sum is ComputeNetChainTotals().
 */
struct NET_CHAIN_SEGMENT
{
    enum class KIND
    {
        PAD,
        TRACK,
        ARC,
        VIA,
        BRIDGE
    };

    KIND                        kind = KIND::PAD;
    const BOARD_CONNECTED_ITEM* item = nullptr;   ///< PAD / PCB_TRACK / PCB_ARC / PCB_VIA; null for BRIDGE
    const NET_CHAIN_BRIDGE*     bridge = nullptr; ///< BRIDGE only; points into the NET_CHAIN passed in
    VECTOR2I                    start;
    VECTOR2I                    end;
    PCB_LAYER_ID                layer = UNDEFINED_LAYER;
    PCB_LAYER_ID                toLayer = UNDEFINED_LAYER; ///< VIA only
    int64_t                     length = 0;                ///< IU
    int64_t                     delay = 0;                 ///< attoseconds
};


struct NET_CHAIN_PATH
{
    CHAIN_TOPOLOGY::STATUS            status = CHAIN_TOPOLOGY::STATUS::NO_ITEMS;
    std::vector<NET_CHAIN_SEGMENT>    trunk; ///< end A → end B; empty unless status is OK
    std::vector<CHAIN_TOPOLOGY::STUB> stubs;
};


/// The ordered path of @a aChain (a chain of aBoard.GetNetChains()); NO_TERMINAL_PADS without ends.
NET_CHAIN_PATH GetNetChainPath( BOARD& aBoard, const NET_CHAIN& aChain );

#endif // PCBNEW_XSIGNALS_NET_CHAIN_PATH_H
