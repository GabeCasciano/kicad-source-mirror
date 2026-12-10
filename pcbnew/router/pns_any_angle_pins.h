/*
 * KiRouter - a push-and-(sometimes-)shove PCB router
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
 * kicad-custom feature 7: PNS obstacles become groups of pins for the any-angle router.
 *
 * Each group is a convex core (its hull) grown by r = rho + aInflate, where rho is the shape's
 * own rounding (circle radius, segment half width, ...) and aInflate is what the string keeps
 * clear of it: clearance + line half width + HUG_GUARD.
 */

#ifndef PNS_ANY_ANGLE_PINS_H
#define PNS_ANY_ANGLE_PINS_H

#include <vector>

#include "pns_any_angle_geom.h"

class SHAPE;

namespace PNS
{
class LINE;
class NODE;
}

namespace PNS::ANY_ANGLE
{

/// Hug this far (nm) outside the clearance, so the 45-degree line checks, which see arcs as
/// ARC_HIGH_DEF chords dipping 2.5 um inward, never find the hugged obstacle.
constexpr int HUG_GUARD = 3000;

/**
 * Groups for one shape:
 *  - circle: its centre, rho = radius;
 *  - segment: both ends, rho = half width;
 *  - rect, simple polygon, triangle, closed chain, polygon set: convex-hull corners, rho = 0
 *    (a rounded rect: its inset corners, rho = corner radius);
 *  - compound: one group per sub-shape, minus the groups that add nothing (each hull edge
 *    strictly inside another group: a roundrect keeps its four corner-circle edges, drops its
 *    core rectangle);
 *  - arc (and the arcs of an open chain): one group per ARC_HIGH_DEF chord, rho = half width
 *    + ARC_HIGH_DEF / 2, so the inside of a bend stays free;
 *  - open chain: one group per segment, rho = half width.
 */
std::vector<GROUP> GroupsForShape( const SHAPE* aShape, double aInflate );

/**
 * Groups for a PNS obstacle as seen by aLine: inflate = the clearance between them (no DRC
 * epsilon) + aLine's half width + HUG_GUARD; the shape on aLine's layer; group.item =
 * aObstacle.
 */
std::vector<GROUP> GroupsForItem( const ITEM* aObstacle, const LINE& aLine, NODE& aNode );

} // namespace PNS::ANY_ANGLE

#endif // PNS_ANY_ANGLE_PINS_H
