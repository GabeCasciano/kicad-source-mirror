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

#include "pns_any_angle_geom.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <geometry/shape_arc.h>
#include <math/box2.h>
#include <math/util.h>

namespace PNS::ANY_ANGLE
{

namespace
{

double cross( const VECTOR2D& aA, const VECTOR2D& aB )
{
    return aA.x * aB.y - aA.y * aB.x;
}


double dot( const VECTOR2D& aA, const VECTOR2D& aB )
{
    return aA.x * aB.x + aA.y * aB.y;
}


double pointSegDistance( const VECTOR2D& aP, const VECTOR2D& aA, const VECTOR2D& aB )
{
    const VECTOR2D d = aB - aA;
    const double   len2 = dot( d, d );

    if( len2 <= 0.0 )
        return ( aP - aA ).EuclideanNorm();

    const double t = std::clamp( dot( aP - aA, d ) / len2, 0.0, 1.0 );
    return ( aP - ( aA + d * t ) ).EuclideanNorm();
}


/// Proper or touching intersection of two segments.
bool segmentsIntersect( const VECTOR2D& aA, const VECTOR2D& aB, const VECTOR2D& aC,
                        const VECTOR2D& aD )
{
    const double d1 = cross( aB - aA, aC - aA );
    const double d2 = cross( aB - aA, aD - aA );
    const double d3 = cross( aD - aC, aA - aC );
    const double d4 = cross( aD - aC, aB - aC );

    if( ( ( d1 > 0 && d2 < 0 ) || ( d1 < 0 && d2 > 0 ) )
        && ( ( d3 > 0 && d4 < 0 ) || ( d3 < 0 && d4 > 0 ) ) )
    {
        return true;
    }

    // collinear or touching: covered by the end point distances (0 when touching)
    return false;
}


double segSegDistance( const VECTOR2D& aA, const VECTOR2D& aB, const VECTOR2D& aC,
                       const VECTOR2D& aD )
{
    if( segmentsIntersect( aA, aB, aC, aD ) )
        return 0.0;

    return std::min( { pointSegDistance( aA, aC, aD ), pointSegDistance( aB, aC, aD ),
                       pointSegDistance( aC, aA, aB ), pointSegDistance( aD, aA, aB ) } );
}


/// Inside (or on) a convex polygon, whatever its orientation.
bool insideConvex( const std::vector<VECTOR2D>& aHull, const VECTOR2D& aP )
{
    bool pos = false, neg = false;

    for( size_t i = 0; i < aHull.size(); i++ )
    {
        const VECTOR2D& a = aHull[i];
        const VECTOR2D& b = aHull[( i + 1 ) % aHull.size()];
        const double    c = cross( b - a, aP - a );

        pos |= c > 0;
        neg |= c < 0;

        if( pos && neg )
            return false;
    }

    return true;
}


/// The polar angle of aP about aC.
double polar( const VECTOR2D& aC, const VECTOR2D& aP )
{
    return std::atan2( aP.y - aC.y, aP.x - aC.x );
}


VECTOR2I roundPt( const VECTOR2D& aP )
{
    return VECTOR2I( KiROUND( aP.x ), KiROUND( aP.y ) );
}


/// The tangents joining each pin to the next; a missing tangent joins the centres.
std::vector<TANGENT> tangents( const std::vector<PIN>& aPins )
{
    std::vector<TANGENT> result;

    for( size_t k = 0; k + 1 < aPins.size(); k++ )
    {
        std::optional<TANGENT> t = Tangent( aPins[k], aPins[k + 1] );
        result.push_back( t ? *t : TANGENT{ aPins[k].c, aPins[k + 1].c } );
    }

    return result;
}


/// The angle from aArrival to aDeparture round aPin, in the pin's sense, in [0, 2*pi).  A pin
/// the string only just touches (arrival = departure up to rounding) sweeps 0, not ~2*pi.
double sweep( const PIN& aPin, const VECTOR2D& aArrival, const VECTOR2D& aDeparture )
{
    constexpr double SNAP = 1e-9;   // rad: far below a nm at any board size

    double a = polar( aPin.c, aDeparture ) - polar( aPin.c, aArrival );

    if( aPin.dir < 0 )
        a = -a;

    a = std::fmod( a, 2.0 * M_PI );

    if( a < 0.0 )
        a += 2.0 * M_PI;

    if( a < SNAP || a > 2.0 * M_PI - SNAP )
        a = 0.0;

    return a;
}

} // namespace


std::optional<TANGENT> Tangent( const PIN& aFrom, const PIN& aTo )
{
    const VECTOR2D D = aTo.c - aFrom.c;
    const double   d = D.EuclideanNorm();

    if( d <= 0.0 )
        return std::nullopt;

    const VECTOR2D u = D / d;
    const VECTOR2D v( -u.y, u.x );

    // A line n.x = k touching both circles, with the centres at signed distances rho1 and rho2
    // from it, has n.D = rho2 - rho1.  Try every side combination and keep the line whose travel
    // (a -> b) goes round each disk in its pin's sense.
    const double signs[2] = { 1.0, -1.0 };
    const int    nFrom = aFrom.r > 0.0 ? 2 : 1;
    const int    nTo = aTo.r > 0.0 ? 2 : 1;

    for( int i = 0; i < nFrom; i++ )
    {
        for( int j = 0; j < nTo; j++ )
        {
            const double rho1 = signs[i] * aFrom.r;
            const double rho2 = signs[j] * aTo.r;
            const double alpha = ( rho2 - rho1 ) / d;

            if( std::abs( alpha ) >= 1.0 )
                continue;   // nested, overlapping (inner) or an end point inside a disk

            const double beta = std::sqrt( 1.0 - alpha * alpha );

            for( double sb : signs )
            {
                const VECTOR2D n = u * alpha + v * ( sb * beta );
                const VECTOR2D a = aFrom.c - n * rho1;
                const VECTOR2D b = aTo.c - n * rho2;
                const VECTOR2D t = b - a;

                if( t.EuclideanNorm() <= 0.0 )
                    continue;

                if( aFrom.r > 0.0 && ( cross( a - aFrom.c, t ) > 0 ? 1 : -1 ) != aFrom.dir )
                    continue;

                if( aTo.r > 0.0 && ( cross( b - aTo.c, t ) > 0 ? 1 : -1 ) != aTo.dir )
                    continue;

                return TANGENT{ a, b };
            }
        }
    }

    return std::nullopt;
}


double Clearance( const VECTOR2D& aA, const VECTOR2D& aB, const GROUP& aGroup )
{
    const std::vector<VECTOR2D>& hull = aGroup.hull;
    double                       dist = std::numeric_limits<double>::max();

    if( hull.empty() )
        return dist;

    if( hull.size() == 1 )
    {
        dist = pointSegDistance( hull[0], aA, aB );
    }
    else if( hull.size() == 2 )
    {
        dist = segSegDistance( aA, aB, hull[0], hull[1] );
    }
    else if( insideConvex( hull, aA ) || insideConvex( hull, aB ) )
    {
        dist = 0.0;
    }
    else
    {
        for( size_t i = 0; i < hull.size(); i++ )
            dist = std::min( dist, segSegDistance( aA, aB, hull[i], hull[( i + 1 ) % hull.size()] ) );
    }

    return dist - aGroup.r;
}


TAUT Tighten( std::vector<PIN> aPins, const std::vector<GROUP>& aGroups )
{
    // each group's grown bounding box, to skip the far ones quickly
    std::vector<BOX2D> boxes;

    for( const GROUP& g : aGroups )
    {
        BOX2D box;

        if( !g.hull.empty() )
        {
            box = BOX2D( g.hull.front(), VECTOR2D( 0, 0 ) );

            for( const VECTOR2D& v : g.hull )
                box.Merge( v );

            box.Inflate( g.r );
        }

        boxes.push_back( box );
    }

    // The shortcut past pins[i] must clear pins[i]'s group and every other known group (but
    // those of the two neighbours, which it touches by construction): released against its own
    // group alone, a pin can reopen a collision that an earlier release had shortcut.  "Clear"
    // allows RELEASE_TOL: a shortcut that ends on another vertex of the pin's own group, or runs
    // along a row of equal disks, touches it at exactly 0, and the sign of the rounding must not
    // decide (hugs sit HUG_GUARD outside the clearance, and every result is checked exactly).
    constexpr double RELEASE_TOL = 1.0;   // nm

    auto clears = [&]( const TANGENT& aT, size_t aIndex ) -> bool
    {
        BOX2D seg( aT.a, VECTOR2D( 0, 0 ) );
        seg.Merge( aT.b );

        for( size_t g = 0; g < aGroups.size(); g++ )
        {
            const bool own = (int) g == aPins[aIndex].group;

            if( !own && ( (int) g == aPins[aIndex - 1].group || (int) g == aPins[aIndex + 1].group ) )
                continue;

            if( !own && !boxes[g].Intersects( seg ) )
                continue;

            if( Clearance( aT.a, aT.b, aGroups[g] ) < -RELEASE_TOL )
                return false;
        }

        return true;
    };

    bool erased = true;

    while( erased )
    {
        erased = false;

        for( size_t i = 1; i + 1 < aPins.size(); i++ )
        {
            const int g = aPins[i].group;

            if( g < 0 || g >= (int) aGroups.size() )
                continue;

            std::optional<TANGENT> t = Tangent( aPins[i - 1], aPins[i + 1] );

            if( t && clears( *t, i ) )
            {
                aPins.erase( aPins.begin() + i );
                erased = true;
                break;
            }
        }
    }

    // SHAPE_LINE_CHAIN::SelfIntersectingWithArcs() files the segment after an arc under the arc
    // (they share a point) and never tests it, so test the realised path's points instead: the
    // arcs as their polylines.
    const SHAPE_LINE_CHAIN realised = Realise( aPins );
    SHAPE_LINE_CHAIN       poly;

    for( const VECTOR2I& p : realised.CPoints() )
        poly.Append( p );

    TAUT taut;
    taut.loop = poly.SelfIntersecting().has_value();
    taut.pins = std::move( aPins );
    return taut;
}


double WrapAngle( const std::vector<PIN>& aPins, size_t aIndex )
{
    if( aIndex == 0 || aIndex + 1 >= aPins.size() )
        return 0.0;

    std::optional<TANGENT> in = Tangent( aPins[aIndex - 1], aPins[aIndex] );
    std::optional<TANGENT> out = Tangent( aPins[aIndex], aPins[aIndex + 1] );

    if( !in || !out )
        return 0.0;

    return sweep( aPins[aIndex], in->b, out->a );
}


double Length( const std::vector<PIN>& aPins )
{
    const std::vector<TANGENT> t = tangents( aPins );
    double                     len = 0.0;

    for( const TANGENT& tk : t )
        len += ( tk.b - tk.a ).EuclideanNorm();

    for( size_t i = 1; i + 1 < aPins.size(); i++ )
        len += aPins[i].r * sweep( aPins[i], t[i - 1].b, t[i].a );

    return len;
}


std::vector<PIECE> BuildPieces( const std::vector<PIN>& aPins )
{
    std::vector<PIECE> pieces;

    if( aPins.size() < 2 )
        return pieces;

    const std::vector<TANGENT> t = tangents( aPins );
    VECTOR2I                   cur = roundPt( aPins.front().c );

    auto addSeg = [&]( const VECTOR2I& aEnd, size_t aPin )
    {
        if( aEnd != cur )
        {
            PIECE p;
            p.seg = SEG( cur, aEnd );
            p.pin = aPin;
            pieces.push_back( p );
        }

        cur = aEnd;
    };

    for( size_t i = 1; i + 1 < aPins.size(); i++ )
    {
        const PIN&     pin = aPins[i];
        const VECTOR2D arrival = t[i - 1].b;
        const VECTOR2D departure = t[i].a;
        const double   theta = sweep( pin, arrival, departure );

        // the bisector of the wrapped sweep, pointing from the centre outwards
        const double   midAngle = polar( pin.c, arrival ) + pin.dir * theta / 2.0;
        const VECTOR2D uMid( std::cos( midAngle ), std::sin( midAngle ) );
        const double   sagitta = pin.r * ( 1.0 - std::cos( theta / 2.0 ) );

        if( pin.r <= 0.0 || ( sagitta < MIN_ARC_SAGITTA && theta < M_PI / 2.0 ) )
        {
            // Where the two tangent lines meet; 1 nm further out so rounding cannot pull the
            // corner (and the segments through it) into the disk.
            const double dist = pin.r > 0.0 ? pin.r / std::cos( theta / 2.0 ) + 1.0 : 0.0;
            addSeg( roundPt( pin.c + uMid * dist ), i - 1 );
        }
        else
        {
            const VECTOR2I start = roundPt( arrival );
            const VECTOR2I end = roundPt( departure );
            const VECTOR2I mid = roundPt( pin.c + uMid * pin.r );

            addSeg( start, i - 1 );

            PIECE p;
            p.isArc = true;
            p.arc = SHAPE_ARC( start, mid, end, 0 );
            p.pin = i;
            pieces.push_back( p );
            cur = end;
        }
    }

    addSeg( roundPt( aPins.back().c ), aPins.size() - 2 );
    return pieces;
}


SHAPE_LINE_CHAIN ChainOf( const VECTOR2I& aStart, const std::vector<PIECE>& aPieces,
                          size_t aCount )
{
    SHAPE_LINE_CHAIN chain;
    chain.Append( aStart );

    for( size_t k = 0; k < aPieces.size() && k < aCount; k++ )
    {
        const PIECE& p = aPieces[k];

        if( p.isArc )
        {
            chain.Append( p.arc.GetP0() );
            chain.Append( p.arc );
        }
        else
        {
            chain.Append( p.seg.A );
            chain.Append( p.seg.B );
        }
    }

    return chain;
}


SHAPE_LINE_CHAIN Realise( const std::vector<PIN>& aPins )
{
    if( aPins.empty() )
        return SHAPE_LINE_CHAIN();

    return ChainOf( roundPt( aPins.front().c ), BuildPieces( aPins ) );
}

} // namespace PNS::ANY_ANGLE
