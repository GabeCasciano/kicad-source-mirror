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

/**
 * kicad-custom SI reflection analysis: a routed net (or a diff pair's two nets) as a graph.
 *
 * Nodes are pads, vias, track junctions and dangling ends; edges are runs of track on one
 * layer at one width (and one coupling state), with pad and via ends clipped as the length
 * tuner does.
 */

#ifndef PCBNEW_SI_SI_TOPOLOGY_H
#define PCBNEW_SI_SI_TOPOLOGY_H

#include <cstdint>
#include <vector>

#include <wx/string.h>

#include <layer_ids.h>
#include <math/vector2d.h>

class BOARD;
class BOARD_CONNECTED_ITEM;
class PAD;
class PCB_TRACK;
class PCB_VIA;


enum class SI_NODE_KIND
{
    PAD,
    VIA,
    JUNCTION,
    OPEN
};


struct SI_TOPO_NODE
{
    SI_NODE_KIND                kind = SI_NODE_KIND::JUNCTION;
    const BOARD_CONNECTED_ITEM* item = nullptr;    ///< the pad or via; null for junctions and open ends
    VECTOR2I                    pos;
    PCB_LAYER_ID                layer = UNDEFINED_LAYER;   ///< pads: principal layer; vias: undefined
    std::vector<int>            edges;
    const PCB_VIA*              via = nullptr;     ///< VIA nodes, and PAD nodes with a via in the pad
    int                         netCode = 0;
};


struct SI_TOPO_EDGE
{
    int                            a = -1, b = -1;
    int                            netCode = 0;
    PCB_LAYER_ID                   layer = UNDEFINED_LAYER;
    int                            width = 0;      ///< nm
    int64_t                        length = 0;     ///< nm
    int                            partner = -1;   ///< the coupled edge of the other net
    int                            gap = 0;        ///< nm, edge to edge, when coupled
    std::vector<const PCB_TRACK*>  items;
};


struct SI_TOPOLOGY
{
    std::vector<SI_TOPO_NODE> nodes;
    std::vector<SI_TOPO_EDGE> edges;
    std::vector<const PAD*>   unreachedPads;   ///< pads not joined by copper to the rest of their net
    std::vector<wxString>     warnings;

    /// "R2-1" → the node of that pad, or -1
    int NodeForPad( const wxString& aRefPad ) const;
};


/// "R2-1"
wxString SiPadName( const PAD& aPad );


/**
 * The graph of the nets @a aNetCodes.  With @a aDetectCoupling, parallel
 * runs of a pair's two nets on one layer become partner edges: two nets are the pair; with more
 * (a pair's chains), nets at one place in feature 4's coupled chains or named as a pair.
 */
SI_TOPOLOGY SiBuildTopology( const BOARD& aBoard, const std::vector<int>& aNetCodes, bool aDetectCoupling );

#endif // PCBNEW_SI_SI_TOPOLOGY_H
