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
 * kicad-custom feature 7: the any-angle router's geometry core (tangents between clearance
 * disks, clearance of a segment to a grown convex hull).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <router/pns_any_angle_geom.h>

#include <cmath>

using namespace PNS::ANY_ANGLE;

namespace
{

constexpr double MM = 1e6;

VECTOR2D mm( double aX, double aY )
{
    return VECTOR2D( aX * MM, aY * MM );
}


PIN disk( double aX, double aY, double aR, int aDir )
{
    PIN p;
    p.c = mm( aX, aY );
    p.r = aR * MM;
    p.dir = aDir;
    return p;
}


PIN point( double aX, double aY )
{
    return disk( aX, aY, 0.0, 0 );
}


bool near( const VECTOR2D& aA, const VECTOR2D& aB, double aTol )
{
    return ( aA - aB ).EuclideanNorm() <= aTol;
}

} // namespace


BOOST_AUTO_TEST_SUITE( PnsAnyAngleGeom )


BOOST_AUTO_TEST_CASE( PointToCircleTangent )
{
    std::optional<TANGENT> t = Tangent( point( 0, 0 ), disk( 10, 0, 6, +1 ) );
    BOOST_REQUIRE( t );
    BOOST_CHECK_MESSAGE( near( t->b, mm( 6.4, -4.8 ), 1.0 ), "b = " << t->b );
    BOOST_CHECK_CLOSE_FRACTION( ( t->b - t->a ).EuclideanNorm(), 8 * MM, 1.0 / ( 8 * MM ) );

    t = Tangent( point( 0, 0 ), disk( 10, 0, 6, -1 ) );
    BOOST_REQUIRE( t );
    BOOST_CHECK_MESSAGE( near( t->b, mm( 6.4, 4.8 ), 1.0 ), "b = " << t->b );
}


BOOST_AUTO_TEST_CASE( OuterTangentEqualRadii )
{
    std::optional<TANGENT> t = Tangent( disk( 0, 0, 2, +1 ), disk( 10, 0, 2, +1 ) );
    BOOST_REQUIRE( t );
    BOOST_CHECK_MESSAGE( near( t->a, mm( 0, -2 ), 1.0 ), "a = " << t->a );
    BOOST_CHECK_MESSAGE( near( t->b, mm( 10, -2 ), 1.0 ), "b = " << t->b );
}


BOOST_AUTO_TEST_CASE( InnerTangentLength )
{
    std::optional<TANGENT> t = Tangent( disk( 0, 0, 2, +1 ), disk( 10, 0, 2, -1 ) );
    BOOST_REQUIRE( t );
    BOOST_CHECK_LE( std::abs( ( t->b - t->a ).EuclideanNorm() - std::sqrt( 100.0 - 16.0 ) * MM ), 2.0 );

    // crosses y = 0 at x = 5 mm
    const double s = -t->a.y / ( t->b.y - t->a.y );
    const double x = t->a.x + s * ( t->b.x - t->a.x );
    BOOST_CHECK_LE( std::abs( x - 5 * MM ), 1.0 );
}


BOOST_AUTO_TEST_CASE( NoInnerTangentWhenOverlapping )
{
    BOOST_CHECK( !Tangent( disk( 0, 0, 2, +1 ), disk( 3, 0, 2, -1 ) ) );
}


BOOST_AUTO_TEST_CASE( NoOuterTangentWhenNested )
{
    BOOST_CHECK( !Tangent( disk( 0, 0, 5, +1 ), disk( 1, 0, 2, +1 ) ) );
}


BOOST_AUTO_TEST_CASE( NoTangentFromInsideDisk )
{
    BOOST_CHECK( !Tangent( point( 1, 0 ), disk( 0, 0, 2, +1 ) ) );
    BOOST_CHECK( !Tangent( point( 1, 0 ), disk( 0, 0, 2, -1 ) ) );
}


BOOST_AUTO_TEST_CASE( GroupClearance )
{
    GROUP g;
    g.hull = { mm( -1, 0 ), mm( 1, 0 ) };
    g.r = 2 * MM;

    BOOST_CHECK_LE( std::abs( Clearance( mm( -5, 3 ), mm( 5, 3 ), g ) - 1 * MM ), 1.0 );

    g.r = 4 * MM;
    BOOST_CHECK_LE( std::abs( Clearance( mm( -5, 3 ), mm( 5, 3 ), g ) + 1 * MM ), 1.0 );
}


BOOST_AUTO_TEST_SUITE_END()
