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

#include "pns_any_angle_walkaround.h"

#include <algorithm>
#include <limits>
#include <map>

#include <advanced_config.h>
#include <geometry/convex_hull.h>
#include <math/util.h>

#include "pns_any_angle_geom.h"
#include "pns_any_angle_pins.h"
#include "pns_arc.h"
#include "pns_node.h"
#include "pns_segment.h"
#include "pns_via.h"
#include "time_limit.h"

namespace PNS
{

using namespace ANY_ANGLE;

namespace
{

double cross( const VECTOR2D& aA, const VECTOR2D& aB )
{
    return aA.x * aB.y - aA.y * aB.x;
}


/// The obstacle aPiece hits first (nearest its start), or nullptr.
const ITEM* firstObstacle( NODE* aWorld, const LINE& aLine, const PIECE& aPiece )
{
    NODE::OBSTACLES obstacles;
    VECTOR2I        start;

    if( aPiece.isArc )
    {
        ARC arc( aLine, aPiece.arc );
        aWorld->QueryColliding( &arc, obstacles );
        start = aPiece.arc.GetP0();
    }
    else
    {
        SEGMENT seg( aLine, aPiece.seg );
        aWorld->QueryColliding( &seg, obstacles );
        start = aPiece.seg.A;
    }

    const ITEM* best = nullptr;
    int         bestDist = std::numeric_limits<int>::max();
    VECTOR2I    bestKey;

    for( const OBSTACLE& obs : obstacles )
    {
        const SHAPE* shape = obs.m_item->Shape( aLine.Layer() );

        if( !shape )
            continue;

        int dist = 0;
        shape->Collide( start, std::numeric_limits<int>::max() / 2, &dist );

        // the obstacle set is ordered by address: break ties by position, for repeatability
        const VECTOR2I key = shape->BBox().GetOrigin();

        if( !best || dist < bestDist
            || ( dist == bestDist && ( key.x < bestKey.x
                                       || ( key.x == bestKey.x && key.y < bestKey.y ) ) ) )
        {
            best = obs.m_item;
            bestDist = dist;
            bestKey = key;
        }
    }

    return best;
}

/**
 * The vertices of aGroup a string from aA to aB must wrap, in order, to pass it on aDir's side
 * (+1: the group on the string's left).  The string's centre line keeps aGroup.r from the
 * core, so this is the core's convex chain seen from the chord moved aGroup.r towards the
 * group: the boundary of conv( { aA', aB' } + core ) from aA' to aB' with the core on the left
 * (+1) or right (-1).  A chord end inside that hull falls back to every vertex on the wrapping
 * side of the chord or within reach of it, in projection order.
 */
std::vector<VECTOR2D> wrapChain( const GROUP& aGroup, const VECTOR2D& aA, const VECTOR2D& aB,
                                 int aDir )
{
    std::vector<VECTOR2D> chain;
    const double          len = ( aB - aA ).EuclideanNorm();

    if( len <= 0.0 || aGroup.hull.empty() )
        return chain;

    const VECTOR2D along = ( aB - aA ) / len;
    const VECTOR2D left( -along.y, along.x );
    const VECTOR2D shift = left * ( aDir * aGroup.r );

    auto toI = []( const VECTOR2D& aP ) { return VECTOR2I( KiROUND( aP.x ), KiROUND( aP.y ) ); };

    const VECTOR2I        a2 = toI( aA + shift );
    const VECTOR2I        b2 = toI( aB + shift );
    std::vector<VECTOR2I> pts = { a2, b2 };

    for( const VECTOR2D& v : aGroup.hull )
        pts.push_back( toI( v ) );

    std::vector<VECTOR2I> hull;
    BuildConvexHull( hull, pts );

    const auto ia = std::find( hull.begin(), hull.end(), a2 );
    const auto ib = std::find( hull.begin(), hull.end(), b2 );

    if( ia != hull.end() && ib != hull.end() && a2 != b2 )
    {
        // BuildConvexHull is counter-clockwise (positive cross): +1 walks forward
        const int n = (int) hull.size();
        int       i = (int) ( ia - hull.begin() );
        const int end = (int) ( ib - hull.begin() );

        for( int guard = 0; guard < n; guard++ )
        {
            i = ( i + ( aDir > 0 ? 1 : n - 1 ) ) % n;

            if( i == end )
                break;

            chain.emplace_back( hull[i] );
        }

        return chain;
    }

    std::vector<std::pair<double, VECTOR2D>> near;

    for( const VECTOR2D& v : aGroup.hull )
    {
        if( aDir * cross( along, v - aA ) < aGroup.r )
            near.emplace_back( ( v - aA ).Dot( along ), v );
    }

    std::stable_sort( near.begin(), near.end(),
                      []( const auto& aX, const auto& aY ) { return aX.first < aY.first; } );

    for( const auto& [proj, v] : near )
        chain.push_back( v );

    return chain;
}

} // namespace


ANY_ANGLE_WALKAROUND::ANY_ANGLE_WALKAROUND( NODE* aWorld, ROUTER* aRouter ) :
        ALGO_BASE( aRouter ),
        m_world( aWorld ),
        m_iterationLimit( 256 ),
        m_timeLimit( ADVANCED_CFG::GetCfg().m_PNSProcessClusterTimeout )
{
}


ANY_ANGLE_WALKAROUND::RESULT ANY_ANGLE_WALKAROUND::RouteSide( const LINE& aInitialPath,
                                                              SIDE        aSide )
{
    TIME_LIMIT limit( m_timeLimit );
    return routeSide( aInitialPath, aSide, limit );
}


ANY_ANGLE_WALKAROUND::RESULT ANY_ANGLE_WALKAROUND::Route( const LINE& aInitialPath )
{
    TIME_LIMIT     limit( m_timeLimit );
    const VECTOR2I target = aInitialPath.CLine().CLastPoint();

    auto closer = [&]( const RESULT& aA, const RESULT& aB ) -> const RESULT&
    {
        const auto distA = ( aA.line.CLine().CLastPoint() - target ).SquaredEuclideanNorm();
        const auto distB = ( aB.line.CLine().CLastPoint() - target ).SquaredEuclideanNorm();
        return distB < distA ? aB : aA;
    };

    if( m_preferredSide )
    {
        RESULT first = routeSide( aInitialPath, *m_preferredSide, limit );

        if( first.status == STATUS::DONE )
            return first;

        const SIDE other = *m_preferredSide == SIDE::POS ? SIDE::NEG : SIDE::POS;
        RESULT     second = routeSide( aInitialPath, other, limit );

        if( second.status == STATUS::DONE )
            return second;

        return closer( first, second );
    }

    RESULT pos = routeSide( aInitialPath, SIDE::POS, limit );
    RESULT neg = routeSide( aInitialPath, SIDE::NEG, limit );

    // Sides within a micrometre are a tie (a symmetric layout gives two mirror paths whose
    // lengths differ by rounding only): POS, the same side in any routing frame.
    constexpr double TIE = 1000.0;   // nm

    if( pos.status == STATUS::DONE && neg.status == STATUS::DONE )
        return neg.line.CLine().Length() < pos.line.CLine().Length() - TIE ? neg : pos;

    if( pos.status == STATUS::DONE )
        return pos;

    if( neg.status == STATUS::DONE )
        return neg;

    return closer( pos, neg );
}


ANY_ANGLE_WALKAROUND::RESULT ANY_ANGLE_WALKAROUND::routeSide( const LINE& aInitialPath,
                                                              SIDE aSide, const TIME_LIMIT& aLimit )
{
    const SHAPE_LINE_CHAIN& initial = aInitialPath.CLine();
    const VECTOR2I          start = initial.CPoint( 0 );
    const int               dir = static_cast<int>( aSide );

    RESULT result;
    result.side = aSide;

    auto finish = [&]( STATUS aStatus, const SHAPE_LINE_CHAIN& aChain ) -> RESULT
    {
        result.status = aStatus;
        result.line = LINE( aInitialPath, aChain );
        return result;
    };

    if( initial.PointCount() < 2 )
        return finish( STATUS::STUCK, initial );

    PIN s, t;
    s.c = VECTOR2D( start );
    t.c = VECTOR2D( initial.CLastPoint() );

    std::vector<PIN>                                 pins = { s, t };
    std::vector<GROUP>                               groups;
    std::map<const ITEM*, std::pair<size_t, size_t>> itemGroups;   // [first, last)
    int                                              insertions = 0;

    while( true )
    {
        const std::vector<PIECE> pieces = BuildPieces( pins );
        size_t                   hitPiece = pieces.size();
        const ITEM*              hit = nullptr;

        for( size_t k = 0; k < pieces.size() && !hit; k++ )
        {
            hit = firstObstacle( m_world, aInitialPath, pieces[k] );
            hitPiece = k;
        }

        if( !hit )
        {
            RESULT done = finish( STATUS::DONE, ChainOf( start, pieces ) );

            if( aInitialPath.EndsWithVia() )
            {
                done.line.AppendVia( aInitialPath.Via() );

                if( m_world->CheckColliding( &done.line.Via() ) )
                {
                    done.status = STATUS::STUCK;
                    done.line.RemoveVia();
                }
            }

            return done;
        }

        const SHAPE_LINE_CHAIN prefix = ChainOf( start, pieces, hitPiece );

        if( insertions >= m_iterationLimit || aLimit.Expired() )
            return finish( STATUS::STUCK, prefix );

        auto known = itemGroups.find( hit );

        if( known == itemGroups.end() )
        {
            const size_t first = groups.size();

            for( GROUP& g : GroupsForItem( hit, aInitialPath, *m_world ) )
            {
                // An end point at the rule clearance is legal but lies inside the hug disk (the
                // guard): shrink this group's radius until the end point lies 1 nm outside it, by
                // at most the guard (+10 nm of rounding), so the string can reach or leave it
                // round the obstacle.
                // An end point deeper inside stays unreachable (STUCK), as before.
                double shrink = 0.0;

                for( const VECTOR2D& end : { s.c, t.c } )
                {
                    const double d = Clearance( end, end, g );

                    if( d < 0.0 && d >= -( HUG_GUARD + 10.0 ) )
                        shrink = std::min( shrink, d - 1.0 );
                }

                g.r += shrink;
                groups.push_back( std::move( g ) );
            }

            known = itemGroups.emplace( hit, std::make_pair( first, groups.size() ) ).first;
        }

        // the hit obstacle's pins the string must wrap on this side of the hit piece
        const PIECE&   piece = pieces[hitPiece];
        const VECTOR2D a( piece.isArc ? piece.arc.GetP0() : piece.seg.A );
        const VECTOR2D b( piece.isArc ? piece.arc.GetP1() : piece.seg.B );
        const double   chordLen = ( b - a ).EuclideanNorm();
        const VECTOR2D along = chordLen > 0.0 ? ( b - a ) / chordLen
                                              : ( t.c - s.c ).Resize( 1.0 );

        std::vector<std::pair<double, PIN>> candidates;

        auto addCandidate = [&]( size_t aGroup, const VECTOR2D& aV, double aOrder )
        {
            auto samePlace = [&]( const PIN& p ) { return p.c == aV && p.r == groups[aGroup].r; };

            if( std::any_of( pins.begin(), pins.end(), samePlace ) )
                return;

            for( const auto& [order, pin] : candidates )
            {
                if( samePlace( pin ) )
                    return;
            }

            PIN p;
            p.c = aV;
            p.r = groups[aGroup].r;
            p.dir = dir;
            p.group = (int) aGroup;
            candidates.emplace_back( aOrder, p );
        };

        for( size_t g = known->second.first; g < known->second.second; g++ )
        {
            const std::vector<VECTOR2D> chain = wrapChain( groups[g], a, b, dir );
            const double first = chain.empty() ? 0.0 : ( chain.front() - a ).Dot( along );

            // within a group, chain order; groups by where their chains start
            for( size_t k = 0; k < chain.size(); k++ )
                addCandidate( g, chain[k], first + k * 1e-6 );
        }

        // nothing new to wrap: the string cannot get round (or the numbers failed)
        if( candidates.empty() )
            return finish( STATUS::STUCK, prefix );

        std::stable_sort( candidates.begin(), candidates.end(),
                          []( const auto& aX, const auto& aY ) { return aX.first < aY.first; } );

        // a segment leaves pins[pin]: insert after it.  An arc wraps pins[pin]: insert before
        // or after it, by where along the arc the obstacle lies.
        size_t at = piece.pin + 1;

        if( piece.isArc )
        {
            double mean = 0.0;

            for( const auto& [proj, pin] : candidates )
                mean += proj;

            mean /= candidates.size();

            if( mean < chordLen / 2.0 )
                at = piece.pin;
        }

        std::vector<PIN> inserted;

        for( const auto& [proj, pin] : candidates )
            inserted.push_back( pin );

        pins.insert( pins.begin() + at, inserted.begin(), inserted.end() );
        insertions++;

        TAUT taut = Tighten( std::move( pins ), groups );

        if( taut.loop )
            return finish( STATUS::STUCK, prefix );

        pins = std::move( taut.pins );
    }
}

} // namespace PNS
