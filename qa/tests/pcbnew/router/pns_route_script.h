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
 * along with this program; if not, you may find one here:
 * http://www.gnu.org/licenses/old-licenses/gpl-2.0.html
 * or you may search the http://www.gnu.org website for the version 2 license,
 * or you may write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA
 */

/**
 * kicad-custom: headless scripted routing for router tests.
 *
 * A script starts at one footprint's pad and replays mouse moves, clicks, via toggles, posture
 * flips and Backspace through the real PNS::ROUTER, the way ROUTER_TOOL drives it.  What the
 * router commits is recorded (one sorted text line per added, removed or updated board item, in
 * board coordinates) and can be applied to the board afterwards, e.g. to run DRC on it.
 */

#ifndef QA_PCBNEW_PNS_ROUTE_SCRIPT_H
#define QA_PCBNEW_PNS_ROUTE_SCRIPT_H

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <geometry/direction45.h>
#include <geometry/shape_line_chain.h>
#include <layer_ids.h>
#include <math/vector2d.h>
#include <router/pns_routing_settings.h>
#include <wx/string.h>

class BOARD;
class BOARD_ITEM;
class DRC_ITEM;

namespace KI_TEST
{

struct ROUTE_STEP
{
    enum KIND { MOVE, FIX, FINISH, VIA, FLIP, UNFIX, MODE } kind;
    VECTOR2I      pos;                     // board nm: MOVE, FIX
    PCB_LAYER_ID  layer = UNDEFINED_LAYER; // VIA: target layer
    PNS::PNS_MODE mode = PNS::RM_Walkaround; // MODE: the router mode from here on (no Move)
};


struct ROUTE_SCRIPT
{
    std::string             name;    // "R2"
    wxString                board;   // "any_angle/hug_obstacles"
    wxString                startRef, endRef;
    std::vector<ROUTE_STEP> steps;
};


struct ROUTE_OPTIONS
{
    PNS::PNS_MODE             mode = PNS::RM_Walkaround;
    DIRECTION_45::CORNER_MODE corner = DIRECTION_45::CORNER_MODE::MITERED_45;
    double                    frameDeg = 0.0; // pivot (3.3 mm, 7.7 mm), as test_pns_rotated_routing.cpp
    int                       trackWidth = 200000;
    bool                      anyAngle = false; // ROUTING_SETTINGS::SetAnyAngle
};


struct ROUTE_RESULT
{
    bool                                     fixed = false; // last FIX/FINISH returned true
    std::vector<std::string>                 log;           // golden lines, sorted
    std::vector<std::unique_ptr<BOARD_ITEM>> added;         // PCB_TRACK/PCB_ARC/PCB_VIA, board coords
    std::vector<BOARD_ITEM*>                 removed;       // parents the commit removed
    std::vector<SHAPE_LINE_CHAIN>            planned;       // Placer()->Traces() after the last MOVE, board coords
    std::vector<double>                      moveMs;        // wall time of each MOVE

    /// Board items the commit changed in place: (the board's item, its new version)
    std::vector<std::pair<BOARD_ITEM*, std::unique_ptr<BOARD_ITEM>>> updated;
};


/// Board nm from millimetres
inline VECTOR2I MmPt( double aX, double aY )
{
    return VECTOR2I( KiROUND( aX * 1e6 ), KiROUND( aY * 1e6 ) );
}


/**
 * Route aScript on aBoard (not modified) and record the commit.  Starts at aScript.startRef's
 * first pad on F.Cu; a MOVE or FIX exactly at aScript.endRef's pad centre ends on that pad.
 */
ROUTE_RESULT RunRouteScript( BOARD& aBoard, const ROUTE_SCRIPT& aScript, const ROUTE_OPTIONS& aOpts );

/**
 * Drag aItem (a board track or arc) with the router: grab it at aGrab, Move through aMoves (board
 * nm), then FixRoute; record the commit.  aOpts gives the router mode and corner style.
 */
ROUTE_RESULT RunDragScript( BOARD& aBoard, BOARD_ITEM* aItem, const VECTOR2I& aGrab,
                            const std::vector<VECTOR2I>& aMoves, const ROUTE_OPTIONS& aOpts );

/// Apply a recorded commit to the board (ownership of added and updated items moves to it).
void ApplyToBoard( BOARD& aBoard, ROUTE_RESULT& aResult );

/// Copper DRC: only CLEARANCE, HOLE_CLEARANCE, EDGE_CLEARANCE, SHORTING_ITEMS, TRACKS_CROSSING
/// and ALLOWED_ITEMS (keepouts) violations.
std::vector<std::shared_ptr<DRC_ITEM>> CopperDrc( BOARD& aBoard );

/// One golden line for a board item ("SEG x1 y1 x2 y2 w=<w> L=<layer>", "ARC ...", "VIA ...").
std::string DescribeBoardItem( const BOARD_ITEM* aItem );

} // namespace KI_TEST

#endif // QA_PCBNEW_PNS_ROUTE_SCRIPT_H
