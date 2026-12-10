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
 * kicad-custom feature 7: geometry core of the any-angle ("taut string") router.
 *
 * An obstacle is a convex core grown by a hug radius.  A taut string around such obstacles only
 * ever touches disks centred on core vertices: pins.  A route is start -> pins -> end; each pin
 * is wrapped one way (its dir), neighbouring pins are joined by the line tangent to both, and
 * the string follows each pin's circle between its arrival and departure points.
 *
 * Pure maths, in doubles (nm), except Realise(), which rounds to the board's integer nm.
 */

#ifndef PNS_ANY_ANGLE_GEOM_H
#define PNS_ANY_ANGLE_GEOM_H

#include <optional>
#include <vector>

#include <math/vector2d.h>

namespace PNS
{
class ITEM;
}

namespace PNS::ANY_ANGLE
{

/**
 * A disk the string may wrap.  dir +1: going round it, the polar angle about c (atan2 of the
 * stored x/y) increases; -1: it decreases; 0: an end point (r = 0).  group: index of the GROUP
 * the pin comes from (-1: none).
 */
struct PIN
{
    VECTOR2D c;
    double   r = 0;
    int      dir = 0;
    int      group = -1;
};


/// A convex core (1 point, 2 points or a convex polygon) grown by r.
struct GROUP
{
    std::vector<VECTOR2D> hull;
    double                r = 0;
    const ITEM*           item = nullptr;
};


/// A tangent line: leaves aFrom's circle at a, touches aTo's circle at b.
struct TANGENT
{
    VECTOR2D a, b;
};


/**
 * The line leaving aFrom (wrapped in aFrom.dir) and arriving at aTo (to be wrapped in aTo.dir):
 * an outer tangent if the dirs are equal, an inner one if they are opposite.  nullopt when there
 * is none: an end point inside the other disk, nested disks, overlapping disks (inner).
 */
std::optional<TANGENT> Tangent( const PIN& aFrom, const PIN& aTo );

/// Distance from the segment aA-aB to aGroup's grown hull: < 0 when the segment cuts into it.
double Clearance( const VECTOR2D& aA, const VECTOR2D& aB, const GROUP& aGroup );

} // namespace PNS::ANY_ANGLE

#endif // PNS_ANY_ANGLE_GEOM_H
