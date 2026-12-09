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

#ifndef PCBNEW_DRC_CHAIN_TOPOLOGY_H
#define PCBNEW_DRC_CHAIN_TOPOLOGY_H

#include <set>
#include <vector>

#include <wx/string.h>

#include <layer_ids.h>
#include <math/vector2d.h>

class BOARD;
class BOARD_CONNECTED_ITEM;
class PAD;


/**
 * Build a topological view of a single named net chain's routed copper.
 *
 * The chain is modeled as a graph with (x, y, layer) nodes.  Tracks and arcs
 * contribute one edge each between their endpoints; vias contribute one edge
 * per adjacent copper layer pair within their layer span; series passives
 * (enumerated via EnumerateChainBridges) contribute one edge between their
 * cross-net pads on the footprint placement layer.  Mid-segment T-junctions
 * are detected via shape collision and the trunk track is split at the
 * contact point so the stub branches off the actual junction.
 *
 * When both terminal pads (NETINFO_ITEM::GetTerminalPad(0/1)) are present and
 * connected by a unique simple path, GetStatus() returns OK and:
 *   - TrunkLength() / TrunkDelay() give the terminal-to-terminal sum,
 *   - Stubs() gives the off-trunk branches with their branch points,
 *     contributing items, lengths, and delays.
 *
 * When the topology cannot be reduced to a tree with both terminals reachable,
 * callers fall back to legacy aggregate / proxy semantics.
 *
 * kicad-custom (xSignals): tracks are measured like a net's routed length in the matched-length
 * DRC — a track end at a pad's position, or inside a via, loses the copper inside it
 * (LENGTH_DELAY_CALCULATION::OptimiseTraceInPad / OptimiseTraceInVia), except where two
 * same-layer tracks simply join; a dangling track end inside a pad's copper but off its centre
 * joins that pad through a zero-length edge; the pad-to-die length and delay of every pad on
 * the trunk are added.  Trunk() lists the trunk's edges from end A to end B.
 */
class CHAIN_TOPOLOGY
{
public:
    struct STUB
    {
        VECTOR2I                           branchPoint;
        PCB_LAYER_ID                       branchLayer;
        std::vector<BOARD_CONNECTED_ITEM*> items;
        double                             length;
        double                             delay;
    };

    /// kicad-custom: one trunk edge, in walk order from terminal A to terminal B.
    struct TRUNK_EDGE
    {
        BOARD_CONNECTED_ITEM* item = nullptr;       ///< track, arc or via; nullptr for a bridge
        const PAD*            bridgePadA = nullptr; ///< bridge: the pad nearer terminal A
        const PAD*            bridgePadB = nullptr;
        VECTOR2I              a;                    ///< where the walk enters the edge
        VECTOR2I              b;                    ///< where the walk leaves it
        PCB_LAYER_ID          layer = UNDEFINED_LAYER;   ///< layer at a
        PCB_LAYER_ID          toLayer = UNDEFINED_LAYER; ///< layer at b (differs for vias)
        const PAD*            padAtB = nullptr;     ///< the pad the walk reaches at b, if any
        double                length = 0.0;
        double                delay = 0.0;
    };

    enum class STATUS
    {
        OK,
        NO_ITEMS,
        NO_TERMINAL_PADS,
        DISCONNECTED,
        CYCLE_DETECTED
    };

    CHAIN_TOPOLOGY( BOARD* aBoard, const wxString& aChainName, const std::set<BOARD_CONNECTED_ITEM*>& aChainItems,
                    double aDefaultUnitDelay = 0.0 );

    STATUS GetStatus() const { return m_status; }
    bool   IsValid() const { return m_status == STATUS::OK; }

    double TrunkLength() const { return m_trunkLength; }
    double TrunkDelay() const { return m_trunkDelay; }

    const std::vector<STUB>& Stubs() const { return m_stubs; }

    /// kicad-custom: the trunk's copper and bridge edges, end A → end B (empty unless OK).
    const std::vector<TRUNK_EDGE>& Trunk() const { return m_trunk; }

    const wxString& GetChainName() const { return m_chainName; }

private:
    wxString          m_chainName;
    STATUS            m_status = STATUS::NO_ITEMS;
    double            m_trunkLength = 0.0;
    double            m_trunkDelay = 0.0;
    std::vector<STUB> m_stubs;
    std::vector<TRUNK_EDGE> m_trunk;
};

#endif // PCBNEW_DRC_CHAIN_TOPOLOGY_H
