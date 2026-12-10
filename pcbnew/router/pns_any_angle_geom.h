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

#include <cstdint>
#include <optional>
#include <vector>

#include <geometry/shape_line_chain.h>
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

/// A tightened string: its pins, and whether the realised path crosses itself.
struct TAUT
{
    std::vector<PIN> pins;
    bool             loop = false;
};


/**
 * Pull the string tight: repeatedly release an inner pin whose neighbours' tangent clears the
 * pin's group and every other group in aGroups (except the neighbours' own).  aPins.front()
 * and aPins.back() are the end points and are always kept.
 */
TAUT Tighten( std::vector<PIN> aPins, const std::vector<GROUP>& aGroups );

/// The angle the string turns round pin aIndex, in the pin's sense, in [0, 2*pi) radians.
double WrapAngle( const std::vector<PIN>& aPins, size_t aIndex );

/// Exact length: tangents plus the arcs round the inner pins.
double Length( const std::vector<PIN>& aPins );

/// A pin whose arc would be shallower than this (nm) becomes a single corner.
constexpr int MIN_ARC_SAGITTA = 1000;

/**
 * One piece of the realised string: the segment along the tangent leaving pins[pin] (it ends
 * at the next pin's arc or corner), or the arc round pins[pin].
 */
struct PIECE
{
    bool      isArc = false;
    SEG       seg;
    SHAPE_ARC arc;
    size_t    pin = 0;
};

/// The realised string, piece by piece, in order (zero-length segments left out).
std::vector<PIECE> BuildPieces( const std::vector<PIN>& aPins );

/// aPieces (all of them, or the first aCount) as one chain starting at aStart.
SHAPE_LINE_CHAIN ChainOf( const VECTOR2I& aStart, const std::vector<PIECE>& aPieces,
                          size_t aCount = SIZE_MAX );

/**
 * The string in integer nm: segments and SHAPE_ARCs.  Each tangent point is rounded once and
 * shared by the segment and the arc it joins, so joints are exact.
 */
SHAPE_LINE_CHAIN Realise( const std::vector<PIN>& aPins );

} // namespace PNS::ANY_ANGLE

#endif // PNS_ANY_ANGLE_GEOM_H
