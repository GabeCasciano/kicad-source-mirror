/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 3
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

#ifndef DRC_RETURN_PATH_H
#define DRC_RETURN_PATH_H

#include <vector>

#include <geometry/shape_line_chain.h>
#include <geometry/shape_poly_set.h>
#include <layer_ids.h>
#include <lset.h>
#include <math/box2.h>
#include <wx/string.h>

class BOARD;
class BOARD_CONNECTED_ITEM;
class BOARD_IMPEDANCE;
class BOARD_STACKUP;
class ZONE;

/**
 * kicad-custom: geometry and reference-layer helpers for the return_path DRC
 * (drc_test_provider_return_path.cpp).  Everything here is free of DRC-engine state, so it can
 * be unit-tested on its own.
 */
namespace RETURN_PATH
{

/// Pieces of an uncovered region narrower than this (in x or y, or on average) are taken as
/// polygon-approximation noise.
constexpr int NOISE_WIDTH = 10000;     // 10 um in IU

/**
 * Sum of every stackup sublayer strictly between the two copper layers (dielectrics and any
 * copper between them), in IU.  Order-independent; 0 if the layers are equal or either is not
 * in the stackup.  This is the impedance adapter's BOARD_IMPEDANCE::DielectricHeight(), so the
 * DRC and the impedance panel use the same h.
 */
int DielectricGap( const BOARD_STACKUP& aStackup, PCB_LAYER_ID aSignal, PCB_LAYER_ID aRef );

/**
 * True for a zone that can act as a reference plane on aLayer: a copper zone (not a rule area,
 * not a teardrop) on that layer whose net matches aNetPattern (wildcards; empty = any net).
 * The pattern is tried against the full and the short net name ("/sheet/GND" matches "GND").
 */
bool IsReferenceZone( const ZONE& aZone, PCB_LAYER_ID aLayer, const wxString& aNetPattern );

/**
 * The copper of one reference plane: the union of the reference zones on a layer.  Filled
 * zones contribute their fill; zones that were never filled contribute their outline, so slots
 * are still found when DRC runs without refilling.
 *
 * Built once, then only read (thread-safe).  Queries clip to a box; there is no whole-layer
 * boolean per query.
 */
class REFERENCE_PLANE
{
public:
    REFERENCE_PLANE( const BOARD& aBoard, PCB_LAYER_ID aLayer, const wxString& aNetPattern );

    PCB_LAYER_ID GetLayer() const { return m_layer; }

    bool IsEmpty() const { return m_polys.empty(); }

    /// The plane's copper inside aBox (holes included).
    SHAPE_POLY_SET FillNear( const BOX2I& aBox ) const;

    /// The plane's extent inside aBox, with every hole filled in.
    SHAPE_POLY_SET OuterNear( const BOX2I& aBox ) const;

private:
    struct CONTOUR
    {
        SHAPE_LINE_CHAIN m_Chain;
        BOX2I            m_BBox;
    };

    struct POLY
    {
        CONTOUR              m_Outline;
        std::vector<CONTOUR> m_Holes;
    };

    SHAPE_POLY_SET near( const BOX2I& aBox, bool aWithHoles ) const;

    PCB_LAYER_ID      m_layer;
    std::vector<POLY> m_polys;
};

/**
 * The parts of aRequired (copper plus margin) that are not over the plane's copper and matter:
 * pieces that touch aCopper, or that reach outside the plane's extent (an edge or a split inside
 * the margin band).  A hole that lies entirely in the margin band, such as another net's
 * antipad, is not a gap.  Pieces narrower than NOISE_WIDTH are dropped.
 */
SHAPE_POLY_SET UncoveredRegion( const SHAPE_POLY_SET& aCopper, const SHAPE_POLY_SET& aRequired,
                                const REFERENCE_PLANE& aPlane );

/**
 * Union-find grouping: regions that touch (after a 1 IU inflate) share a group.  Groups are
 * returned in order of their first region; indices within a group are ascending.
 */
std::vector<std::vector<int>> GroupTouching( const std::vector<SHAPE_POLY_SET>& aRegions );

/**
 * The reference layers of aItem on aSignalLayer, top first.
 *  1. aExplicit, if not empty: those layers minus aSignalLayer (not checked against the board).
 *  2. Else the item's netclass tuning-profile row for aSignalLayer (its defined top and bottom
 *     references), as the impedance panel reads it: aImpedance.GetReferenceLayers().
 *  3. Else (no row, or a row naming no reference), walking the board's copper stack up and down
 *     from aSignalLayer, the first layer each way with a reference zone (any net) whose bounding
 *     box meets the item's.  The adapter's own default, the adjacent copper layers, is not
 *     used: on 6 layers that is often a signal layer.
 */
std::vector<PCB_LAYER_ID> ResolveReferences( const BOARD_IMPEDANCE& aImpedance, const BOARD& aBoard,
                                             const BOARD_CONNECTED_ITEM& aItem, PCB_LAYER_ID aSignalLayer,
                                             const LSET& aExplicit );

/// As above, with an adapter built for this call (prefer the overload above for many items).
std::vector<PCB_LAYER_ID> ResolveReferences( const BOARD& aBoard, const BOARD_CONNECTED_ITEM& aItem,
                                             PCB_LAYER_ID aSignalLayer, const LSET& aExplicit );

/// The reference with the smallest dielectric height from aSignalLayer, as aImpedance has it
/// (the upper one on a tie); UNDEFINED_LAYER if aRefs is empty.
PCB_LAYER_ID PrimaryReference( const BOARD_IMPEDANCE& aImpedance, PCB_LAYER_ID aSignalLayer,
                               const std::vector<PCB_LAYER_ID>& aRefs );

/// As above, with h = DielectricGap() on aStackup.
PCB_LAYER_ID PrimaryReference( const BOARD_STACKUP& aStackup, PCB_LAYER_ID aSignalLayer,
                               const std::vector<PCB_LAYER_ID>& aRefs );

/// The highest-priority zone on aLayer whose outline contains aPos, if its net matches
/// aNetPattern (empty = any net); else nullptr.
const ZONE* ReferenceZoneAt( const BOARD& aBoard, PCB_LAYER_ID aLayer, const VECTOR2I& aPos,
                             const wxString& aNetPattern );

} // namespace RETURN_PATH

#endif // DRC_RETURN_PATH_H
