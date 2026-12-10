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

#include "pns_any_angle_pins.h"

#include <base_units.h>
#include <geometry/convex_hull.h>
#include <geometry/shape_arc.h>
#include <geometry/shape_circle.h>
#include <geometry/shape_compound.h>
#include <geometry/shape_line_chain.h>
#include <geometry/shape_poly_set.h>
#include <geometry/shape_rect.h>
#include <geometry/shape_segment.h>
#include <geometry/shape_simple.h>

#include "pns_item.h"
#include "pns_line.h"
#include "pns_node.h"

namespace PNS::ANY_ANGLE
{

namespace
{

GROUP hullGroup( const std::vector<VECTOR2I>& aPoints, double aR )
{
    std::vector<VECTOR2I> hull;

    if( aPoints.size() >= 2 )
        BuildConvexHull( hull, aPoints );

    if( hull.empty() && !aPoints.empty() )
        hull.push_back( aPoints.front() );

    GROUP g;
    g.r = aR;

    for( const VECTOR2I& p : hull )
    {
        if( g.hull.empty() || VECTOR2D( p ) != g.hull.back() )
            g.hull.emplace_back( p );
    }

    while( g.hull.size() > 1 && g.hull.back() == g.hull.front() )
        g.hull.pop_back();

    return g;
}


GROUP segGroup( const VECTOR2I& aA, const VECTOR2I& aB, double aR )
{
    GROUP g;
    g.r = aR;
    g.hull.emplace_back( aA );

    if( aB != aA )
        g.hull.emplace_back( aB );

    return g;
}


void addArc( std::vector<GROUP>& aGroups, const SHAPE_ARC& aArc, double aHalfWidth,
             double aInflate )
{
    const SHAPE_LINE_CHAIN chords = aArc.ConvertToPolyline( ARC_HIGH_DEF );
    const double           r = aHalfWidth + ARC_HIGH_DEF / 2.0 + aInflate;

    for( int i = 0; i < chords.SegmentCount(); i++ )
        aGroups.push_back( segGroup( chords.CPoint( i ), chords.CPoint( i + 1 ), r ) );
}


std::vector<VECTOR2I> chainPoints( const SHAPE_LINE_CHAIN_BASE& aChain )
{
    std::vector<VECTOR2I> pts;

    for( size_t i = 0; i < aChain.GetPointCount(); i++ )
        pts.push_back( aChain.GetPoint( (int) i ) );

    return pts;
}


/// The disk (aP, aR) lies strictly inside aOther's grown hull.
bool diskInside( const VECTOR2D& aP, double aR, const GROUP& aOther )
{
    return Clearance( aP, aP, aOther ) < -aR;
}


/**
 * aG adds nothing to the other groups: each of its edges (both end disks, hence by convexity
 * the whole edge grown by aG.r) lies strictly inside one other group.  Then the boundary of
 * aG's grown hull is covered, and a string cannot reach its inside without hitting another
 * group first.
 */
bool covered( size_t aIndex, const std::vector<GROUP>& aGroups )
{
    const GROUP& g = aGroups[aIndex];
    const size_t n = g.hull.size();

    for( size_t e = 0; e < n; e++ )
    {
        const VECTOR2D& a = g.hull[e];
        const VECTOR2D& b = g.hull[( e + 1 ) % n];
        bool            inside = false;

        for( size_t j = 0; j < aGroups.size() && !inside; j++ )
        {
            inside = j != aIndex && diskInside( a, g.r, aGroups[j] )
                     && diskInside( b, g.r, aGroups[j] );
        }

        if( !inside )
            return false;
    }

    return true;
}

} // namespace


std::vector<GROUP> GroupsForShape( const SHAPE* aShape, double aInflate )
{
    std::vector<GROUP> groups;

    if( !aShape )
        return groups;

    switch( aShape->Type() )
    {
    case SH_CIRCLE:
    {
        const SHAPE_CIRCLE* c = static_cast<const SHAPE_CIRCLE*>( aShape );
        GROUP               g;
        g.hull.emplace_back( c->GetCenter() );
        g.r = c->GetRadius() + aInflate;
        groups.push_back( g );
        break;
    }

    case SH_SEGMENT:
    {
        const SHAPE_SEGMENT* s = static_cast<const SHAPE_SEGMENT*>( aShape );
        groups.push_back( segGroup( s->GetSeg().A, s->GetSeg().B,
                                    s->GetWidth() / 2.0 + aInflate ) );
        break;
    }

    case SH_RECT:
    {
        const SHAPE_RECT* rect = static_cast<const SHAPE_RECT*>( aShape );
        const int         rho = std::min( { rect->GetRadius(), rect->GetWidth() / 2,
                                            rect->GetHeight() / 2 } );
        const VECTOR2I    p0 = rect->GetPosition() + VECTOR2I( rho, rho );
        const VECTOR2I    p1 = rect->GetPosition() + rect->GetSize() - VECTOR2I( rho, rho );

        groups.push_back( hullGroup( { p0, VECTOR2I( p1.x, p0.y ), p1, VECTOR2I( p0.x, p1.y ) },
                                     rho + aInflate ) );
        break;
    }

    case SH_SIMPLE:
    case SH_POLY_SET_TRIANGLE:
        groups.push_back( hullGroup(
                chainPoints( *static_cast<const SHAPE_LINE_CHAIN_BASE*>( aShape ) ), aInflate ) );
        break;

    case SH_LINE_CHAIN:
    {
        const SHAPE_LINE_CHAIN* chain = static_cast<const SHAPE_LINE_CHAIN*>( aShape );
        const double            halfWidth = chain->Width() / 2.0;

        if( chain->IsClosed() )
        {
            groups.push_back( hullGroup( chain->CPoints(), halfWidth + aInflate ) );
            break;
        }

        for( int i = 0; i >= 0 && i < chain->PointCount() - 1; i = chain->NextShape( i ) )
        {
            if( chain->IsArcSegment( i ) )
                addArc( groups, chain->Arc( chain->ArcIndex( i ) ), halfWidth, aInflate );
            else
                groups.push_back( segGroup( chain->CPoint( i ), chain->CPoint( i + 1 ),
                                            halfWidth + aInflate ) );
        }

        break;
    }

    case SH_ARC:
    {
        const SHAPE_ARC* arc = static_cast<const SHAPE_ARC*>( aShape );
        addArc( groups, *arc, arc->GetWidth() / 2.0, aInflate );
        break;
    }

    case SH_POLY_SET:
    {
        std::vector<VECTOR2I> hull;
        BuildConvexHull( hull, *static_cast<const SHAPE_POLY_SET*>( aShape ) );
        groups.push_back( hullGroup( hull, aInflate ) );
        break;
    }

    case SH_COMPOUND:
    {
        std::vector<GROUP> parts;

        for( const SHAPE* sub : static_cast<const SHAPE_COMPOUND*>( aShape )->Shapes() )
        {
            for( GROUP& g : GroupsForShape( sub, aInflate ) )
                parts.push_back( std::move( g ) );
        }

        for( size_t i = 0; i < parts.size(); i++ )
        {
            if( !covered( i, parts ) )
                groups.push_back( parts[i] );
        }

        break;
    }

    default:
    {
        // anything else: its bounding box, which contains it
        const BOX2I bbox = aShape->BBox();
        groups.push_back( hullGroup( { bbox.GetOrigin(), VECTOR2I( bbox.GetRight(), bbox.GetTop() ),
                                       bbox.GetEnd(), VECTOR2I( bbox.GetLeft(), bbox.GetBottom() ) },
                                     aInflate ) );
        break;
    }
    }

    std::erase_if( groups, []( const GROUP& g ) { return g.hull.empty(); } );
    return groups;
}


std::vector<GROUP> GroupsForItem( const ITEM* aObstacle, const LINE& aLine, NODE& aNode )
{
    const double inflate = aNode.GetClearance( aObstacle, &aLine, false ) + aLine.Width() / 2.0
                           + HUG_GUARD;

    std::vector<GROUP> groups = GroupsForShape( aObstacle->Shape( aLine.Layer() ), inflate );

    for( GROUP& g : groups )
        g.item = aObstacle;

    return groups;
}

} // namespace PNS::ANY_ANGLE
