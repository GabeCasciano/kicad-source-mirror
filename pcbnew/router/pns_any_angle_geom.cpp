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

} // namespace PNS::ANY_ANGLE
