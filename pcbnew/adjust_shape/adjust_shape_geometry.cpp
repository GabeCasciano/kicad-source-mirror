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

#include <adjust_shape/adjust_shape_geometry.h>

#include <algorithm>
#include <cmath>
#include <limits>

#include <base_units.h>
#include <geometry/shape_arc.h>


namespace ADJUST_SHAPE
{

namespace
{

const SHAPE_LINE_CHAIN& contourOf( const SHAPE_POLY_SET& aPoly, const CONTOUR& aContour )
{
    if( aContour.m_Hole < 0 )
        return aPoly.COutline( aContour.m_Outline );

    return aPoly.CHole( aContour.m_Outline, aContour.m_Hole );
}


/// Calls aVisitor( CONTOUR, const SHAPE_LINE_CHAIN& ) for every contour of the set.
template <typename VISITOR>
void forEachContour( const SHAPE_POLY_SET& aPoly, VISITOR aVisitor )
{
    for( int outline = 0; outline < aPoly.OutlineCount(); ++outline )
    {
        for( int hole = -1; hole < aPoly.HoleCount( outline ); ++hole )
        {
            const CONTOUR contour = { outline, hole };
            aVisitor( contour, contourOf( aPoly, contour ) );
        }
    }
}


/**
 * Append the part of a closed contour that leads forward from point aFrom to point aTo,
 * passing the last point if needed.  Arcs that are completely in that part stay arcs; the
 * rest of an arc that aFrom or aTo cuts is appended as segments.
 */
void appendStretch( SHAPE_LINE_CHAIN& aChain, const SHAPE_LINE_CHAIN& aContour, int aFrom, int aTo )
{
    const int count = aContour.PointCount();
    int       remaining = ( aTo - aFrom + count ) % count;
    int       idx = aFrom;

    aChain.Append( aContour.CPoint( idx ) );

    while( remaining > 0 )
    {
        int steps = 1;

        if( aContour.IsArcStart( idx ) )
        {
            const SHAPE_ARC& arc = aContour.Arc( aContour.ArcIndex( idx ) );
            int              arcSteps = 1;

            while( arcSteps <= remaining
                   && aContour.CPoint( ( idx + arcSteps ) % count ) != arc.GetP1() )
            {
                ++arcSteps;
            }

            if( arcSteps <= remaining )
            {
                aChain.Append( arc );
                steps = arcSteps;
            }
        }

        idx = ( idx + steps ) % count;
        remaining -= steps;
        aChain.Append( aContour.CPoint( idx ) );
    }
}


/// The closed contour made of aPath and the part of aContour from the path's end to its start.
SHAPE_LINE_CHAIN joinPath( const SHAPE_LINE_CHAIN& aContour, const SHAPE_LINE_CHAIN& aPath )
{
    SHAPE_LINE_CHAIN joined( aPath );

    joined.SetClosed( false );
    appendStretch( joined, aContour, aContour.Find( aPath.CLastPoint() ),
                   aContour.Find( aPath.CPoint( 0 ) ) );
    joined.SetClosed( true );

    return joined;
}


/// joinPath(), with segments only if the arcs did not survive the cuts intact.
SHAPE_LINE_CHAIN joinPathChecked( const SHAPE_LINE_CHAIN& aContour, const SHAPE_LINE_CHAIN& aPath )
{
    SHAPE_LINE_CHAIN joined = joinPath( aContour, aPath );

    if( aContour.ArcCount() == 0 )
        return joined;

    SHAPE_LINE_CHAIN flatContour( aContour );
    flatContour.ClearArcs();

    SHAPE_LINE_CHAIN flat = joinPath( flatContour, aPath );
    const double     tolerance = 0.05 * pcbIUScale.IU_PER_MM * pcbIUScale.IU_PER_MM;

    return std::abs( joined.Area() - flat.Area() ) > tolerance ? flat : joined;
}


/// The area that is inside both closed contours.
double commonArea( const SHAPE_LINE_CHAIN& aA, const SHAPE_LINE_CHAIN& aB )
{
    SHAPE_POLY_SET a( aA );
    SHAPE_POLY_SET b( aB );

    a.ClearArcs();
    b.ClearArcs();
    a.BooleanIntersection( b );

    return a.Area();
}


/// True if aPath runs along aContour, to within the accuracy of an arc's segments.
bool followsContour( const SHAPE_LINE_CHAIN& aPath, const SHAPE_LINE_CHAIN& aContour,
                     double aChangedArea )
{
    const double accuracy = pcbIUScale.mmToIU( 0.005 );

    for( const VECTOR2I& pt : aPath.CPoints() )
    {
        if( ( VECTOR2D( aContour.NearestPoint( pt ) ) - VECTOR2D( pt ) ).EuclideanNorm() > accuracy )
            return false;
    }

    return aChangedArea <= accuracy * aPath.Length();
}

} // namespace


SHAPE_POLY_SET PrepareForEdit( const SHAPE_POLY_SET& aPoly )
{
    bool fractured = false;
    bool hasHoles = false;

    forEachContour( aPoly,
                    [&]( const CONTOUR& aContour, const SHAPE_LINE_CHAIN& aChain )
                    {
                        hasHoles |= aContour.m_Hole >= 0;
                        fractured |= aChain.SelfIntersecting().has_value();
                    } );

    // Unfracture() drops arcs, and any real holes
    if( !fractured || hasHoles )
        return aPoly;

    SHAPE_POLY_SET poly( aPoly );
    poly.Unfracture();

    // More outlines: the edge crossed itself rather than following a slit.  Zones and graphic
    // polygons are saved with one outline, so the others would be lost.
    return poly.OutlineCount() == aPoly.OutlineCount() ? poly : aPoly;
}


std::optional<EDGE_POINT> NearestEdgePoint( const SHAPE_POLY_SET& aPoly, const VECTOR2I& aPos,
                                            const std::optional<CONTOUR>& aOnly )
{
    std::optional<EDGE_POINT> nearest;
    double                    nearestDist = std::numeric_limits<double>::max();

    forEachContour( aPoly,
                    [&]( const CONTOUR& aContour, const SHAPE_LINE_CHAIN& aChain )
                    {
                        if( aChain.PointCount() == 0
                            || ( aOnly
                                 && ( aOnly->m_Outline != aContour.m_Outline
                                      || aOnly->m_Hole != aContour.m_Hole ) ) )
                        {
                            return;
                        }

                        const VECTOR2I pos = aChain.NearestPoint( aPos );
                        const double   dist = ( VECTOR2D( pos ) - VECTOR2D( aPos ) ).EuclideanNorm();

                        if( dist < nearestDist )
                        {
                            nearestDist = dist;
                            nearest = EDGE_POINT{ aContour, pos };
                        }
                    } );

    return nearest;
}


SHAPE_LINE_CHAIN FinishPath( const SHAPE_LINE_CHAIN& aLocked, const SHAPE_LINE_CHAIN& aLeader,
                             const VECTOR2I& aEnd )
{
    SHAPE_LINE_CHAIN path( aLocked );

    path.SetClosed( false );

    // The first 45 degree leader follows the nearest 45 degree line, which can miss the cursor
    if( aLeader.PointCount() > 0 && aLeader.CLastPoint() == aEnd )
    {
        for( const VECTOR2I& pt : aLeader.CPoints() )
            path.Append( pt );
    }

    path.Append( aEnd );
    return path;
}


RESULT AdjustPolygon( SHAPE_POLY_SET& aPoly, const CONTOUR& aContour, const SHAPE_LINE_CHAIN& aPath )
{
    if( aPath.PointCount() < 2 || aPath.CPoint( 0 ) == aPath.CLastPoint() )
        return RESULT::SAME_POINT;

    SHAPE_LINE_CHAIN contour( contourOf( aPoly, aContour ) );
    const double     oldArea = contour.Area();

    if( contour.Split( aPath.CPoint( 0 ), true ) < 0 || contour.Split( aPath.CLastPoint(), true ) < 0 )
        return RESULT::NOT_ON_EDGE;

    // The path replaces one of the two parts of the contour between its ends
    std::optional<SHAPE_LINE_CHAIN> best;

    for( const SHAPE_LINE_CHAIN& path : { aPath, aPath.Reverse() } )
    {
        SHAPE_LINE_CHAIN candidate = joinPathChecked( contour, path );

        if( candidate.PointCount() < 3 || candidate.SelfIntersecting() )
            continue;

        if( !best || candidate.Area() > best->Area() )
            best = candidate;
    }

    if( !best )
        return RESULT::CROSSES_ITSELF;

    // What is kept of the old shape, not the new area: a path that also adds a lot could
    // otherwise replace the shape with a different one
    const double kept = commonArea( contour, *best );

    if( kept < oldArea / 2 )
        return RESULT::CUTS_TOO_MUCH;

    if( followsContour( aPath, contour, oldArea + best->Area() - 2 * kept ) )
        return RESULT::NO_CHANGE;

    bool             crosses = false;
    std::vector<int> coveredHoles;

    forEachContour( aPoly,
                    [&]( const CONTOUR& aOther, const SHAPE_LINE_CHAIN& aChain )
                    {
                        const bool sameOutline = aOther.m_Outline == aContour.m_Outline;

                        if( ( sameOutline && aOther.m_Hole == aContour.m_Hole )
                            || aChain.PointCount() == 0 )
                        {
                            return;
                        }

                        SHAPE_LINE_CHAIN::INTERSECTIONS intersections;

                        if( best->Intersect( aChain, intersections ) > 0 )
                        {
                            crosses = true;
                        }
                        else if( sameOutline && aOther.m_Hole >= 0 )
                        {
                            const bool inside = best->PointInside( aChain.CPoint( 0 ) );
                            const bool editingHole = aContour.m_Hole >= 0;

                            if( inside == editingHole )
                                coveredHoles.push_back( aOther.m_Hole );
                        }
                    } );

    if( crosses )
        return RESULT::CROSSES_OTHER_EDGE;

    if( aContour.m_Hole < 0 )
        aPoly.Outline( aContour.m_Outline ) = *best;
    else
        aPoly.Hole( aContour.m_Outline, aContour.m_Hole ) = *best;

    // Last one first, so the other indices stay valid.  Contour 0 is the outer edge.
    for( auto it = coveredHoles.rbegin(); it != coveredHoles.rend(); ++it )
        aPoly.RemoveContour( *it + 1, aContour.m_Outline );

    return RESULT::OK;
}

} // namespace ADJUST_SHAPE
