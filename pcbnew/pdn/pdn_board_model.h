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
 * @file pdn_board_model.h
 * kicad-custom PDN IR drop: what the engine needs from a BOARD (stackup spans, via and PTH
 * barrels, the net's copper and ports).  Only this part of the engine reads the board.
 */

#ifndef PDN_BOARD_MODEL_H
#define PDN_BOARD_MODEL_H

#include <map>
#include <set>
#include <string>
#include <vector>

#include <kiid.h>
#include <layer_ids.h>
#include <lset.h>

#include <pdn/pdn_problem.h>

class BOARD;
class BOARD_ITEM;
class BOARD_STACKUP;
class COMMIT;
class PROGRESS_REPORTER;


/// Distance between the middles of two copper layers' thickness, in mm (0 for one layer).
double PdnCopperSpanMm( const BOARD_STACKUP& aStackup, PCB_LAYER_ID aA, PCB_LAYER_ID aB );


/// One plated barrel span between two consecutive landed layers.
struct PDN_BARREL_SEGMENT
{
    PCB_LAYER_ID m_Top = UNDEFINED_LAYER;
    PCB_LAYER_ID m_Bottom = UNDEFINED_LAYER;
    double       m_SpanMm = 0.0;
    double       m_ResistanceOhm = 0.0;
};


/**
 * The barrel of a via (within its layer pair) or a plated through-hole pad (its copper layers),
 * split at each layer in aLandedLayers: R = rho h / (pi (d + t) t), h mid-copper to mid-copper
 * (unlanded layers in between add their span), slots with the mid-plating perimeter
 * pi (w + t) + 2 (l - w).  A segment touching a backdrilled or post-machined layer carries no
 * current and is left out.  Top to bottom.
 */
std::vector<PDN_BARREL_SEGMENT> PdnBarrelSegments( const BOARD_ITEM& aViaOrPad, const BOARD_STACKUP& aStackup,
                                                   const LSET& aLandedLayers, double aRhoOhmM, double aPlatingMm );


/// One net's copper, ports, via / PTH landings and barrels, as taken from the board.
struct PDN_EXTRACTED
{
    std::vector<PDN_LAYER_GEOMETRY> m_Layers;       ///< Copper layers with copper, top to bottom
    std::vector<PDN_BARREL>         m_Barrels;
    std::map<KIID, PDN_TERMINAL>    m_PortPads;     ///< Port pad -> its anchors (one per copper layer)
    std::vector<KIID>               m_StaleZones;   ///< Net zones that need a refill (or were never filled)
};


/**
 * Take net aNetCode's copper from the board: tracks, arcs, flashed vias and pads, net copper
 * shapes and zone fills, per copper layer, unioned (never fractured).  Pads in aPortPads become
 * anchors (the pad shape, one per flashed copper layer).  Vias and the other plated through-hole
 * pads get a landing disc (radius drill / 2 + plating) on every layer whose copper covers it and
 * barrels between consecutive landings.  Anchor ids are unique across the result.  aPlatingMm
 * <= 0 means the board's hole plating thickness.
 */
PDN_EXTRACTED PdnExtractNet( const BOARD& aBoard, int aNetCode, const std::set<KIID>& aPortPads,
                             double aRhoOhmM, double aPlatingMm );


/**
 * Refill the zones of aNetCodes (copper, not rule areas) and list those whose fill changed:
 * their fill did not match the board.  The refill goes into aCommit (push to keep it, revert to
 * drop it); with no commit it stays on the board.  When aReporter is cancelled, aAborted is
 * set and every zone of the nets is listed (none was checked).  UI thread.
 */
std::vector<KIID> PdnRefillNetZones( BOARD& aBoard, const std::set<int>& aNetCodes, COMMIT* aCommit,
                                     PROGRESS_REPORTER* aReporter, bool* aAborted = nullptr );


/// What of the board's setup the analysis reads (the stackup's layers and thicknesses), as text
std::string PdnStackupKey( const BOARD& aBoard );

#endif // PDN_BOARD_MODEL_H
