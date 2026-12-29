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
 * @file adjust_shape_geometry.h
 * kicad-custom Adjust Shape: replacing part of a polygon's edge with a drawn path.
 */

#ifndef PCBNEW_ADJUST_SHAPE_GEOMETRY_H
#define PCBNEW_ADJUST_SHAPE_GEOMETRY_H

#include <optional>

#include <geometry/shape_line_chain.h>
#include <geometry/shape_poly_set.h>
#include <math/vector2d.h>


namespace ADJUST_SHAPE
{

/// One closed edge of a polygon set: an outer edge or the edge of a hole.
struct CONTOUR
{
    int m_Outline = 0;
    int m_Hole = -1;    ///< -1: the outer edge
};


struct EDGE_POINT
{
    CONTOUR  m_Contour;
    VECTOR2I m_Pos;
};


enum class RESULT
{
    OK,
    SAME_POINT,            ///< the path starts and ends at the same point
    NOT_ON_EDGE,           ///< an end of the path is not on the contour
    CROSSES_ITSELF,        ///< the new contour would cross itself
    CROSSES_OTHER_EDGE,    ///< the new contour would cross another contour of the set
    CUTS_TOO_MUCH,         ///< less than half of the contour's area would remain
    NO_CHANGE              ///< the path only follows the contour
};


/**
 * The polygon set to edit.  Holes that are joined to the outer edge by a slit (as graphic
 * polygons store them) become real holes.  Any other polygon set is returned unchanged,
 * including one with an edge that crosses itself.
 */
SHAPE_POLY_SET PrepareForEdit( const SHAPE_POLY_SET& aPoly );

/// The point nearest to aPos on any contour, or on aOnly if it is given.
std::optional<EDGE_POINT> NearestEdgePoint( const SHAPE_POLY_SET& aPoly, const VECTOR2I& aPos,
                                            const std::optional<CONTOUR>& aOnly = std::nullopt );

/**
 * The path that a click at aEnd completes: the placed points, then the leader line if it
 * leads to aEnd, then aEnd.
 */
SHAPE_LINE_CHAIN FinishPath( const SHAPE_LINE_CHAIN& aLocked, const SHAPE_LINE_CHAIN& aLeader,
                             const VECTOR2I& aEnd );

/**
 * Replace part of a contour with a path whose first and last points are on that contour.  Of
 * the two shapes the path can make with the contour, the larger one is kept.  Holes that are
 * no longer inside the outline (or that a grown hole now covers) are removed.
 *
 * @param aPoly is changed only if the result is RESULT::OK.
 */
RESULT AdjustPolygon( SHAPE_POLY_SET& aPoly, const CONTOUR& aContour,
                      const SHAPE_LINE_CHAIN& aPath );

} // namespace ADJUST_SHAPE

#endif // PCBNEW_ADJUST_SHAPE_GEOMETRY_H
