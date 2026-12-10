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

#include <geometry/eda_angle.h>
#include <geometry/shape_arc.h>
#include <geometry/shape_line_chain.h>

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



namespace
{

/// One group with a single disk, for the pin at aPinIndex.
std::vector<GROUP> diskGroups( std::vector<PIN>& aPins )
{
    std::vector<GROUP> groups;

    for( PIN& p : aPins )
    {
        if( p.r > 0 )
        {
            GROUP g;
            g.hull = { p.c };
            g.r = p.r;
            p.group = (int) groups.size();
            groups.push_back( g );
        }
    }

    return groups;
}


double headingDeg( const VECTOR2I& aFrom, const VECTOR2I& aTo )
{
    return std::atan2( double( aTo.y - aFrom.y ), double( aTo.x - aFrom.x ) ) * 180.0 / M_PI;
}


double headingDiff( double aA, double aB )
{
    double d = std::fmod( std::abs( aA - aB ), 360.0 );
    return std::min( d, 360.0 - d );
}

} // namespace


BOOST_AUTO_TEST_CASE( OneDiskLength )
{
    std::vector<PIN> pins = { point( -10, 0 ), disk( 0, 0, 3, +1 ), point( 10, 0 ) };
    const double     a = 10 * MM, R = 3 * MM;
    const double     expected = 2 * std::sqrt( a * a - R * R ) + R * ( M_PI - 2 * std::acos( R / a ) );

    BOOST_CHECK_LE( std::abs( Length( pins ) - expected ), 2.0 );
    BOOST_TEST_MESSAGE( "length " << Length( pins ) << " nm, expected " << expected );

    SHAPE_LINE_CHAIN chain = Realise( pins );
    BOOST_CHECK_LE( std::abs( double( chain.Length() ) - expected ), 10.0 );
    BOOST_REQUIRE_EQUAL( chain.ArcCount(), 1u );

    // A three-point integer arc's radius moves by about chord^2 / (8 sagitta^2) nm per nm of
    // rounding (~20 here), so the radius itself is only good to ~10 nm.  What matters is that
    // the realised arc, as drawn from its integer centre, follows the ideal circle.
    const SHAPE_ARC& arc = chain.CArcs()[0];
    double           worst = 0.0;

    for( int k = 0; k <= 32; k++ )
    {
        const EDA_ANGLE a = arc.GetStartAngle() + arc.GetCentralAngle() * ( k / 32.0 );
        const VECTOR2D  p = VECTOR2D( arc.GetCenter() )
                           + VECTOR2D( arc.GetRadius() * a.Cos(), arc.GetRadius() * a.Sin() );

        worst = std::max( worst, std::abs( p.EuclideanNorm() - R ) );
    }

    BOOST_TEST_MESSAGE( "arc radius " << arc.GetRadius() << ", worst deviation " << worst );
    BOOST_CHECK_LE( std::abs( arc.GetRadius() - R ), 20.0 );
    BOOST_CHECK_LE( worst, 2.0 );
}


BOOST_AUTO_TEST_CASE( ReleasesPinTheStringClears )
{
    std::vector<PIN>   pins = { point( -10, 0 ), disk( 0, 5, 1, +1 ), point( 10, 0 ) };
    std::vector<GROUP> groups = diskGroups( pins );

    TAUT taut = Tighten( pins, groups );
    BOOST_CHECK_EQUAL( taut.pins.size(), 2u );
    BOOST_CHECK( !taut.loop );

    SHAPE_LINE_CHAIN chain = Realise( taut.pins );
    BOOST_CHECK_EQUAL( chain.SegmentCount(), 1 );
    BOOST_CHECK_EQUAL( chain.ArcCount(), 0u );
}


BOOST_AUTO_TEST_CASE( TouchingDiskGivesNoArc )
{
    std::vector<PIN>   pins = { point( -10, 0 ), disk( 0, 3, 3, +1 ), point( 10, 0 ) };
    std::vector<GROUP> groups = diskGroups( pins );

    SHAPE_LINE_CHAIN chain = Realise( Tighten( pins, groups ).pins );
    BOOST_CHECK_EQUAL( chain.SegmentCount(), 1 );
    BOOST_CHECK_EQUAL( chain.ArcCount(), 0u );
}


BOOST_AUTO_TEST_CASE( SmallSweepBecomesCorner )
{
    const double       cy = 3 - 0.0005;  // 0.5 um into the string
    std::vector<PIN>   pins = { point( -10, 0 ), disk( 0, cy, 3, +1 ), point( 10, 0 ) };
    std::vector<GROUP> groups = diskGroups( pins );

    TAUT taut = Tighten( pins, groups );
    BOOST_REQUIRE_EQUAL( taut.pins.size(), 3u );

    SHAPE_LINE_CHAIN chain = Realise( taut.pins );
    BOOST_CHECK_EQUAL( chain.ArcCount(), 0u );
    BOOST_REQUIRE_EQUAL( chain.SegmentCount(), 2 );

    const VECTOR2D corner( chain.CPoint( 1 ) );
    BOOST_CHECK_GE( ( corner - mm( 0, cy ) ).EuclideanNorm(), 3 * MM );
}


BOOST_AUTO_TEST_CASE( LargeIntrusionGivesArc )
{
    std::vector<PIN>   pins = { point( -10, 0 ), disk( 0, 2, 3, +1 ), point( 10, 0 ) };
    std::vector<GROUP> groups = diskGroups( pins );

    SHAPE_LINE_CHAIN chain = Realise( Tighten( pins, groups ).pins );
    BOOST_CHECK_EQUAL( chain.ArcCount(), 1u );
}


BOOST_AUTO_TEST_CASE( JointsAreExactAndSmooth )
{
    std::vector<PIN>   pins = { point( -15, 0 ), disk( -5, 1, 2, +1 ), disk( 5, -1, 2, -1 ),
                                point( 15, 0 ) };
    std::vector<GROUP> groups = diskGroups( pins );

    TAUT taut = Tighten( pins, groups );
    BOOST_REQUIRE_EQUAL( taut.pins.size(), 4u );
    BOOST_CHECK( !taut.loop );

    SHAPE_LINE_CHAIN chain = Realise( taut.pins );
    BOOST_REQUIRE_EQUAL( chain.ArcCount(), 2u );

    // walk the shapes: segment, arc, segment, arc, segment
    std::vector<std::pair<VECTOR2I, VECTOR2I>> ends;   // (start, end) of each shape
    std::vector<std::pair<double, double>>     headings; // (in, out)

    for( int i = 0; i >= 0 && i < chain.PointCount() - 1; i = chain.NextShape( i ) )
    {
        if( chain.IsArcSegment( i ) )
        {
            const SHAPE_ARC& arc = chain.Arc( chain.ArcIndex( i ) );
            const VECTOR2I   c = arc.GetCenter();
            const double     sign = arc.IsClockwise() ? -1.0 : 1.0;
            const VECTOR2D   r0( arc.GetP0() - c ), r1( arc.GetP1() - c );

            ends.emplace_back( arc.GetP0(), arc.GetP1() );
            headings.emplace_back( std::atan2( sign * r0.x, -sign * r0.y ) * 180.0 / M_PI,
                                   std::atan2( sign * r1.x, -sign * r1.y ) * 180.0 / M_PI );
        }
        else
        {
            const SEG s = chain.CSegment( i );
            ends.emplace_back( s.A, s.B );
            headings.emplace_back( headingDeg( s.A, s.B ), headingDeg( s.A, s.B ) );
        }
    }

    BOOST_REQUIRE_EQUAL( ends.size(), 5u );

    for( size_t k = 0; k + 1 < ends.size(); k++ )
    {
        BOOST_CHECK_EQUAL( ends[k].second, ends[k + 1].first );
        BOOST_CHECK_MESSAGE( headingDiff( headings[k].second, headings[k + 1].first ) < 0.01,
                             "joint " << k << ": " << headings[k].second << " -> "
                                      << headings[k + 1].first );
    }
}


BOOST_AUTO_TEST_CASE( UTurnAroundWallEndIsKept )
{
    std::vector<PIN> pins = { point( -10, -1 ), disk( 0, 0, 0.5, +1 ), point( -10, 1 ) };
    GROUP            wall;

    wall.hull = { mm( -20, 0 ), mm( 0, 0 ) };
    wall.r = 0.5 * MM;
    pins[1].group = 0;

    TAUT taut = Tighten( pins, { wall } );
    BOOST_REQUIRE_EQUAL( taut.pins.size(), 3u );
    BOOST_CHECK( !taut.loop );
    BOOST_CHECK_LE( std::abs( WrapAngle( taut.pins, 1 ) * 180.0 / M_PI - 174.28 ), 0.01 );
}


BOOST_AUTO_TEST_CASE( LoopIsReported )
{
    std::vector<PIN> pins = { point( -10, -1 ), disk( 0, 0, 0.5, -1 ), point( -10, 1 ) };
    GROUP            wall;

    wall.hull = { mm( -20, 0 ), mm( 0, 0 ) };
    wall.r = 0.5 * MM;
    pins[1].group = 0;

    TAUT taut = Tighten( pins, { wall } );
    BOOST_CHECK( taut.loop );
}


BOOST_AUTO_TEST_CASE( ReleaseNeverReopensAKnownCollision )
{
    // Two overlapping disks (a via pair at 1 mm pitch).  Released one by one against their own
    // group only, B goes (the tangent from A clears it), then A goes (the straight line clears
    // A) -- and the straight line cuts B again.  A pin stays while its shortcut cuts any known
    // group.
    std::vector<PIN>   pins = { point( 117, 89 ), disk( 120, 90, 0.603, +1 ),
                                disk( 120, 91, 0.603, +1 ), point( 126, 94.5 ) };
    std::vector<GROUP> groups = diskGroups( pins );

    TAUT taut = Tighten( pins, groups );

    BOOST_REQUIRE_EQUAL( taut.pins.size(), 3u );
    BOOST_CHECK( near( taut.pins[1].c, mm( 120, 90 ), 0.0 ) );

    const std::vector<TANGENT> legs = { *Tangent( taut.pins[0], taut.pins[1] ),
                                        *Tangent( taut.pins[1], taut.pins[2] ) };

    for( const TANGENT& leg : legs )
        BOOST_CHECK_GE( Clearance( leg.a, leg.b, groups[1] ), 0.0 );
}


BOOST_AUTO_TEST_CASE( FarSidePinsOfAPolygonAreReleased )
{
    // A string under a polygon, given all its vertices on the near half in projection order,
    // as the solver does: the shortcut between two adjacent hull vertices runs exactly along
    // the grown hull's edge, so it must count as clear despite rounding, and the far-side
    // vertex must go.
    const EDA_ANGLE       rot( 21.0, DEGREES_T );
    std::vector<VECTOR2D> square = { mm( 0, 0 ), mm( 1, 0 ), mm( 1, 1 ), mm( 0, 1 ) };

    for( VECTOR2D& v : square )
        v = VECTOR2D( v.x * rot.Cos() - v.y * rot.Sin(), v.x * rot.Sin() + v.y * rot.Cos() );

    GROUP g;
    g.hull = square;
    g.r = 0.3 * MM;

    auto pin = [&]( size_t aVertex )
    {
        PIN p;
        p.c = square[aVertex];
        p.r = g.r;
        p.dir = +1;
        p.group = 0;
        return p;
    };

    // under the rotated square: from below-left of v0 to below-right of v1
    const VECTOR2D below( 0.2 * rot.Sin() * MM, -0.2 * rot.Cos() * MM );
    PIN            s, t;
    s.c = square[0] + ( square[0] - square[1] ) * 2.0 + below;
    t.c = square[1] + ( square[1] - square[0] ) * 2.0 + below;

    std::vector<PIN> pins = { s, pin( 0 ), pin( 3 ), pin( 1 ), t };
    TAUT             taut = Tighten( pins, { g } );

    BOOST_CHECK( !taut.loop );
    BOOST_REQUIRE_EQUAL( taut.pins.size(), 4u );
    BOOST_CHECK( taut.pins[1].c == square[0] );
    BOOST_CHECK( taut.pins[2].c == square[1] );
}



namespace
{

/// O + R(aDeg) * (aX, aY) mm, O = (123456789, 87654321) nm: far from the origin, any angle.
VECTOR2D turned( double aDeg, double aX, double aY )
{
    const double   a = aDeg * M_PI / 180.0;
    const VECTOR2D local = mm( aX, aY );
    return VECTOR2D( 123456789, 87654321 )
           + VECTOR2D( local.x * std::cos( a ) - local.y * std::sin( a ),
                       local.x * std::sin( a ) + local.y * std::cos( a ) );
}

} // namespace


// A string under a row of three equal disks touches the middle one exactly (distance 0): the
// middle pin must be released at every rotation, not kept on the sign of the rounding noise.
BOOST_AUTO_TEST_CASE( CollinearRowMiddlePinIsReleasedAtAnyAngle )
{
    int failures = 0;

    for( int deg = 0; deg < 360; deg++ )
    {
        std::vector<GROUP> groups;
        std::vector<PIN>   pins;

        PIN s, t;
        s.c = turned( deg, -3, 1 );
        t.c = turned( deg, 5, 1 );
        pins.push_back( s );

        for( int k = 0; k < 3; k++ )
        {
            GROUP g;
            g.hull = { turned( deg, k, 0 ) };
            g.r = 0.603 * MM;
            groups.push_back( g );

            PIN p;
            p.c = g.hull[0];
            p.r = g.r;
            p.dir = +1;
            p.group = k;
            pins.push_back( p );
        }

        pins.push_back( t );

        const TAUT taut = Tighten( pins, groups );

        if( taut.loop || taut.pins.size() != 4 )
        {
            if( failures++ < 5 )
            {
                BOOST_TEST_MESSAGE( deg << " deg: " << taut.pins.size() << " pins, loop "
                                        << taut.loop );
            }
        }
    }

    BOOST_CHECK_EQUAL( failures, 0 );
}


// A shortcut that ends on another vertex of the released pin's own group touches that group
// exactly there: the pin must still be released at every rotation.
BOOST_AUTO_TEST_CASE( SameGroupNeighbourTouchIsClear )
{
    int failures = 0;

    for( int deg = 0; deg < 360; deg++ )
    {
        GROUP x;
        x.hull = { turned( deg, -1.5, 2.2 ) };
        x.r = 0.3 * MM;

        GROUP sq;
        sq.hull = { turned( deg, 0, 0 ), turned( deg, 1, 0 ), turned( deg, 1, 1 ),
                    turned( deg, 0, 1 ) };
        sq.r = 0.3 * MM;

        PIN s, t, px, c0, c1;
        s.c = turned( deg, -3, 3 );
        t.c = turned( deg, 4, 0 );
        px.c = x.hull[0];
        px.r = x.r;
        px.dir = +1;    // the string passes under x
        px.group = 0;
        c0.c = sq.hull[3];  // top left: redundant once x holds the string up
        c0.r = sq.r;
        c0.dir = -1;    // over the square
        c0.group = 1;
        c1 = c0;
        c1.c = sq.hull[2];  // top right

        const TAUT taut = Tighten( { s, px, c0, c1, t }, { x, sq } );

        const bool ok = !taut.loop && taut.pins.size() == 4 && taut.pins[1].c == px.c
                        && taut.pins[2].c == c1.c;

        if( !ok && failures++ < 5 )
            BOOST_TEST_MESSAGE( deg << " deg: " << taut.pins.size() << " pins, loop " << taut.loop );
    }

    BOOST_CHECK_EQUAL( failures, 0 );
}

BOOST_AUTO_TEST_SUITE_END()
