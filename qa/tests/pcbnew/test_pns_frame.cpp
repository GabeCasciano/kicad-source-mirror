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
 * Tests for PNS::FRAME, the router's working frame for a rotated grid.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <cmath>
#include <memory>
#include <random>

#include <geometry/shape_rect.h>
#include <geometry/shape_segment.h>
#include <geometry/shape_simple.h>
#include <router/pns_frame.h>


BOOST_AUTO_TEST_SUITE( PnsRotatedFrame )


BOOST_AUTO_TEST_CASE( IdentityFrameChangesNothing )
{
    PNS::FRAME frame;
    frame.Set( ANGLE_0, VECTOR2I( 123, 456 ) );

    BOOST_CHECK( frame.IsIdentity() );

    const VECTOR2I p( 1234567, -7654321 );
    BOOST_CHECK_EQUAL( frame.ToFrame( p ), p );
    BOOST_CHECK_EQUAL( frame.ToBoard( p ), p );
    BOOST_CHECK_EQUAL( frame.VectorToFrame( p ), p );

    SHAPE_SEGMENT seg( VECTOR2I( 0, 0 ), VECTOR2I( 1000, 0 ), 200 );
    std::unique_ptr<SHAPE> copy( frame.ShapeToFrame( &seg ) );
    BOOST_REQUIRE( copy );
    BOOST_CHECK( copy->Type() == SH_SEGMENT );
    BOOST_CHECK_EQUAL( static_cast<SHAPE_SEGMENT*>( copy.get() )->GetSeg().B, VECTOR2I( 1000, 0 ) );

    // a full turn is no rotation
    frame.Set( EDA_ANGLE( 360.0, DEGREES_T ), VECTOR2I( 0, 0 ) );
    BOOST_CHECK( frame.IsIdentity() );
}


BOOST_AUTO_TEST_CASE( RoundTripsAreExactBothWays )
{
    PNS::FRAME frame;
    frame.Set( EDA_ANGLE( 69.0, DEGREES_T ), VECTOR2I( 1234567, -7654321 ) );
    BOOST_REQUIRE( !frame.IsIdentity() );

    std::mt19937                       rng( 42 );
    std::uniform_int_distribution<int> coord( -200000000, 200000000 );

    for( int i = 0; i < 5000; i++ )
    {
        // board -> frame -> board (an existing track end must stay where it was)
        const VECTOR2I b( coord( rng ), coord( rng ) );
        BOOST_CHECK_EQUAL( frame.ToBoard( frame.ToFrame( b ) ), b );

        // frame -> board -> frame (a route continued from the router's last point)
        const VECTOR2I f( coord( rng ), coord( rng ) );
        BOOST_CHECK_EQUAL( frame.ToFrame( frame.ToBoard( f ) ), f );
    }

    // and the remembered pairs are forgotten on request
    frame.ClearSnapBack();
    const VECTOR2I q( 1000, 1000 );
    BOOST_CHECK_EQUAL( frame.ToBoard( frame.ToFrame( q ) ), q );
}


BOOST_AUTO_TEST_CASE( RotationDirectionMatchesFootprintOrientation )
{
    // A grid rotated 90 degrees counter-clockwise has its x axis pointing up the screen (-y),
    // so a board point straight up from the pivot lands on the frame's +x axis.
    PNS::FRAME frame;
    frame.Set( EDA_ANGLE( 90.0, DEGREES_T ), VECTOR2I( 0, 0 ) );

    BOOST_CHECK_EQUAL( frame.ToFrame( VECTOR2I( 0, -1000 ) ), VECTOR2I( 1000, 0 ) );
    BOOST_CHECK_EQUAL( frame.VectorToBoard( VECTOR2I( 1000, 0 ) ), VECTOR2I( 0, -1000 ) );
}


BOOST_AUTO_TEST_CASE( BaseAngleDirectionBecomesHorizontal )
{
    // A track at the grid angle (counter-clockwise on screen) is horizontal for the router, and
    // one at grid angle + 45 is diagonal: that's what makes the router's 0/45/90 come out
    // square to the rotated grid.
    for( double deg : { 21.0, 69.0, -21.0, 381.0 } )
    {
        PNS::FRAME frame;
        frame.Set( EDA_ANGLE( deg, DEGREES_T ), VECTOR2I( 5000000, 3000000 ) );

        const double   r = deg * M_PI / 180.0;
        const double   len = 10000000.0;
        const VECTOR2I along = KiROUND( VECTOR2D( len * std::cos( r ), -len * std::sin( r ) ) );
        const VECTOR2I v = frame.VectorToFrame( along );

        BOOST_CHECK_SMALL( (double) v.y, 2.0 );
        BOOST_CHECK_CLOSE( (double) v.x, len, 1e-4 );

        const double   r45 = ( deg + 45.0 ) * M_PI / 180.0;
        const VECTOR2I diag = KiROUND( VECTOR2D( len * std::cos( r45 ), -len * std::sin( r45 ) ) );
        const VECTOR2I d = frame.VectorToFrame( diag );

        BOOST_CHECK_SMALL( (double) ( d.x + d.y ), 3.0 );   // frame direction (1, -1): 45 deg
    }
}


BOOST_AUTO_TEST_CASE( RectanglesBecomePolygons )
{
    PNS::FRAME frame;
    frame.Set( EDA_ANGLE( 21.0, DEGREES_T ), VECTOR2I( 0, 0 ) );

    SHAPE_RECT rect( VECTOR2I( 1000000, 2000000 ), 600000, 300000 );
    std::unique_ptr<SHAPE> shape( frame.ShapeToFrame( &rect ) );

    BOOST_REQUIRE( shape );
    BOOST_CHECK( shape->Type() == SH_SIMPLE );

    const SHAPE_SIMPLE*     poly = static_cast<const SHAPE_SIMPLE*>( shape.get() );
    const SHAPE_LINE_CHAIN& outline = rect.Outline();

    BOOST_REQUIRE_EQUAL( poly->PointCount(), outline.PointCount() );

    for( int i = 0; i < outline.PointCount(); i++ )
    {
        const VECTOR2D expected = frame.ToFrame( VECTOR2D( outline.CPoint( i ) ) );
        BOOST_CHECK_LE( ( VECTOR2D( poly->CPoint( i ) ) - expected ).EuclideanNorm(), 1.5 );
    }

    // and back again
    std::unique_ptr<SHAPE> back( frame.ShapeToBoard( shape.get() ) );
    const SHAPE_SIMPLE*    backPoly = static_cast<const SHAPE_SIMPLE*>( back.get() );

    for( int i = 0; i < outline.PointCount(); i++ )
        BOOST_CHECK_LE( ( backPoly->CPoint( i ) - outline.CPoint( i ) ).EuclideanNorm(), 2.0 );
}


BOOST_AUTO_TEST_CASE( AnglesAndMatching )
{
    PNS::FRAME frame;
    frame.Set( EDA_ANGLE( 21.0, DEGREES_T ), VECTOR2I( 10, 20 ) );

    BOOST_CHECK_SMALL( frame.AngleToFrame( EDA_ANGLE( 21.0, DEGREES_T ) ).Normalize180().AsDegrees(),
                       1e-9 );
    BOOST_CHECK_CLOSE( frame.AngleToBoard( ANGLE_0 ).AsDegrees(), 21.0, 1e-9 );

    BOOST_CHECK( frame.Matches( EDA_ANGLE( 381.0, DEGREES_T ), VECTOR2I( 10, 20 ) ) );
    BOOST_CHECK( !frame.Matches( EDA_ANGLE( 21.0, DEGREES_T ), VECTOR2I( 11, 20 ) ) );
    BOOST_CHECK( !frame.Matches( EDA_ANGLE( 22.0, DEGREES_T ), VECTOR2I( 10, 20 ) ) );

    PNS::FRAME identity;
    BOOST_CHECK( identity.Matches( ANGLE_0, VECTOR2I( 999, 999 ) ) );
}


BOOST_AUTO_TEST_SUITE_END()
