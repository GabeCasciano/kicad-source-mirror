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
 * @file test_adjust_shape_geometry.cpp
 * kicad-custom Adjust Shape: replacing part of a polygon's edge with a drawn path.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <adjust_shape/adjust_shape_geometry.h>
#include <base_units.h>
#include <geometry/shape_arc.h>

using namespace ADJUST_SHAPE;


namespace
{

using POINTS = std::vector<VECTOR2D>;    // mm

const POINTS OUTSIDE = { { 10, 2 }, { 14, 2 }, { 14, 6 }, { 10, 6 } };
const POINTS INSIDE = { { 10, 2 }, { 6, 2 }, { 6, 6 }, { 10, 6 } };
const POINTS SQUARE = { { 0, 0 }, { 10, 0 }, { 10, 10 }, { 0, 10 } };

const CONTOUR OUTER = { 0, -1 };
const CONTOUR HOLE = { 0, 0 };


VECTOR2I mm( double aX, double aY )
{
    return VECTOR2I( pcbIUScale.mmToIU( aX ), pcbIUScale.mmToIU( aY ) );
}


SHAPE_LINE_CHAIN chain( const POINTS& aPoints, bool aClosed = false )
{
    SHAPE_LINE_CHAIN c;

    for( const VECTOR2D& p : aPoints )
        c.Append( mm( p.x, p.y ) );

    c.SetClosed( aClosed );
    return c;
}


SHAPE_POLY_SET square()
{
    return SHAPE_POLY_SET( chain( SQUARE, true ) );
}


/// The square with a 2 x 2 mm hole in the middle.
SHAPE_POLY_SET squareWithHole()
{
    SHAPE_POLY_SET poly = square();
    poly.AddHole( chain( { { 4, 4 }, { 6, 4 }, { 6, 6 }, { 4, 6 } }, true ) );
    return poly;
}


/// The square with a 2 mm radius arc on each corner.
SHAPE_POLY_SET roundedSquare()
{
    const double     d = 2.0 - 2.0 * M_SQRT1_2;
    SHAPE_LINE_CHAIN c;

    c.Append( SHAPE_ARC( mm( 8, 0 ), mm( 10 - d, d ), mm( 10, 2 ), 0 ) );
    c.Append( SHAPE_ARC( mm( 10, 8 ), mm( 10 - d, 10 - d ), mm( 8, 10 ), 0 ) );
    c.Append( SHAPE_ARC( mm( 2, 10 ), mm( d, 10 - d ), mm( 0, 8 ), 0 ) );
    c.Append( SHAPE_ARC( mm( 0, 2 ), mm( d, d ), mm( 2, 0 ), 0 ) );
    c.SetClosed( true );

    BOOST_REQUIRE_EQUAL( c.ArcCount(), 4 );
    return SHAPE_POLY_SET( c );
}


/// Net area in mm^2, holes subtracted.
double area( const SHAPE_POLY_SET& aPoly )
{
    double total = 0;

    for( int i = 0; i < aPoly.OutlineCount(); ++i )
    {
        total += aPoly.COutline( i ).Area();

        for( int h = 0; h < aPoly.HoleCount( i ); ++h )
            total -= aPoly.CHole( i, h ).Area();
    }

    return total / ( pcbIUScale.IU_PER_MM * pcbIUScale.IU_PER_MM );
}


void checkArea( const SHAPE_POLY_SET& aPoly, double aExpected, double aTolerance = 0.01 )
{
    BOOST_CHECK_SMALL( area( aPoly ) - aExpected, aTolerance );
}


void checkOk( SHAPE_POLY_SET& aPoly, const CONTOUR& aContour, const POINTS& aPath, double aArea )
{
    BOOST_CHECK( AdjustPolygon( aPoly, aContour, chain( aPath ) ) == RESULT::OK );
    checkArea( aPoly, aArea );
}


void checkRefused( SHAPE_POLY_SET aPoly, const CONTOUR& aContour, const POINTS& aPath,
                   RESULT aExpected )
{
    const HASH_128 before = aPoly.GetHash();

    BOOST_CHECK( AdjustPolygon( aPoly, aContour, chain( aPath ) ) == aExpected );
    BOOST_CHECK( aPoly.GetHash() == before );
}


/// Refused and unchanged, or most of the shape is still there.
void checkNoFragment( const POINTS& aPath )
{
    SHAPE_POLY_SET poly = square();

    if( AdjustPolygon( poly, OUTER, chain( aPath ) ) == RESULT::OK )
        BOOST_CHECK_GE( area( poly ), 50.0 );
    else
        checkArea( poly, 100 );
}

} // namespace


BOOST_AUTO_TEST_SUITE( AdjustShape )


BOOST_AUTO_TEST_CASE( OutsidePathAdds )
{
    SHAPE_POLY_SET poly = square();
    checkOk( poly, OUTER, OUTSIDE, 116 );
    BOOST_CHECK( poly.Contains( mm( 12, 4 ) ) );
}


BOOST_AUTO_TEST_CASE( InsidePathNotches )
{
    SHAPE_POLY_SET poly = square();
    checkOk( poly, OUTER, INSIDE, 84 );
    BOOST_CHECK( !poly.Contains( mm( 8, 4 ) ) );
}


BOOST_AUTO_TEST_CASE( PathDirectionDoesNotMatter )
{
    SHAPE_POLY_SET added = square();
    checkOk( added, OUTER, POINTS( OUTSIDE.rbegin(), OUTSIDE.rend() ), 116 );

    SHAPE_POLY_SET notched = square();
    checkOk( notched, OUTER, POINTS( INSIDE.rbegin(), INSIDE.rend() ), 84 );
}


BOOST_AUTO_TEST_CASE( PathAroundCorner )
{
    SHAPE_POLY_SET poly = square();
    checkOk( poly, OUTER, { { 10, 8 }, { 12, 8 }, { 12, 12 }, { 8, 12 }, { 8, 10 } }, 112 );
    BOOST_CHECK( poly.Contains( mm( 11, 11 ) ) );
}


BOOST_AUTO_TEST_CASE( ChopsCorner )
{
    SHAPE_POLY_SET poly = square();
    checkOk( poly, OUTER, { { 10, 6 }, { 6, 10 } }, 92 );
}


BOOST_AUTO_TEST_CASE( ResultIndependentOfFirstVertex )
{
    for( bool reversed : { false, true } )
    {
        for( int first = 0; first < 4; ++first )
        {
            BOOST_TEST_CONTEXT( "reversed " << reversed << ", first vertex " << first )
            {
                POINTS pts = SQUARE;

                if( reversed )
                    std::reverse( pts.begin(), pts.end() );

                std::rotate( pts.begin(), pts.begin() + first, pts.end() );

                SHAPE_POLY_SET added( chain( pts, true ) );
                checkOk( added, OUTER, OUTSIDE, 116 );

                SHAPE_POLY_SET notched( chain( pts, true ) );
                checkOk( notched, OUTER, INSIDE, 84 );
            }
        }
    }
}


BOOST_AUTO_TEST_CASE( WeavingPathNeverLeavesFragment )
{
    checkNoFragment( { { 10, 2 }, { 14, 2 }, { 14, 4 }, { 6, 4 }, { 6, 6 }, { 10, 6 } } );
}


BOOST_AUTO_TEST_CASE( CrossingFarEdgeRefused )
{
    checkNoFragment( { { 10, 2 }, { -4, 2 }, { -4, 14 }, { 5, 14 }, { 5, 10 } } );
}


BOOST_AUTO_TEST_CASE( SelfCrossingPathRefused )
{
    checkRefused( square(), OUTER, { { 10, 2 }, { 14, 6 }, { 14, 2 }, { 10, 6 } },
                  RESULT::CROSSES_ITSELF );
}


// The only simple outline this path can make is a sliver outside the square.
BOOST_AUTO_TEST_CASE( FragmentRefused )
{
    checkRefused( square(), OUTER,
                  { { 10, 2 }, { 12, 2 }, { 12, 12 }, { 5, 12 }, { 5, 9 }, { 9, 9 }, { 9, 11 },
                    { 11, 11 }, { 11, 6 }, { 10, 6 } },
                  RESULT::CUTS_TOO_MUCH );
}


// The new outline is much bigger than the square, but has little of the square in it.
BOOST_AUTO_TEST_CASE( LosingMostOfTheOriginalRefused )
{
    checkRefused( square(), OUTER,
                  { { 10, 2 }, { 40, 2 }, { 40, 40 }, { 5, 40 }, { 5, 5 }, { 10, 6 } },
                  RESULT::CUTS_TOO_MUCH );
}


BOOST_AUTO_TEST_CASE( PathAlongEdgeIsNoChange )
{
    checkRefused( square(), OUTER, { { 10, 2 }, { 10, 2.1 } }, RESULT::NO_CHANGE );
    checkRefused( square(), OUTER, { { 10, 8 }, { 10, 10 }, { 7, 10 } }, RESULT::NO_CHANGE );
}


// A small notch at the end of a long run along the edge is still a change.
BOOST_AUTO_TEST_CASE( SmallNotchIsAChange )
{
    SHAPE_POLY_SET poly = square();
    checkOk( poly, OUTER, { { 10, 1 }, { 10, 8 }, { 9.8, 8 }, { 9.8, 8.2 }, { 10, 8.2 } }, 99.96 );
}


BOOST_AUTO_TEST_CASE( SamePointRefused )
{
    checkRefused( square(), OUTER, { { 10, 2 }, { 14, 2 }, { 14, 6 }, { 10, 2 } },
                  RESULT::SAME_POINT );
}


BOOST_AUTO_TEST_CASE( OffEdgeRefused )
{
    checkRefused( square(), OUTER, { { 11, 2 }, { 14, 2 }, { 10, 6 } }, RESULT::NOT_ON_EDGE );
}


BOOST_AUTO_TEST_CASE( GrowsHole )
{
    SHAPE_POLY_SET poly = squareWithHole();
    checkOk( poly, HOLE, { { 6, 4.5 }, { 8, 4.5 }, { 8, 5.5 }, { 6, 5.5 } }, 94 );
}


BOOST_AUTO_TEST_CASE( NotchThroughHoleRefused )
{
    checkRefused( squareWithHole(), OUTER, { { 10, 4.5 }, { 5, 4.5 }, { 5, 5.5 }, { 10, 5.5 } },
                  RESULT::CROSSES_OTHER_EDGE );
}


BOOST_AUTO_TEST_CASE( SwallowedHoleRemoved )
{
    SHAPE_POLY_SET poly = squareWithHole();
    checkOk( poly, OUTER, { { 10, 3 }, { 3, 3 }, { 3, 7 }, { 10, 7 } }, 72 );
    BOOST_CHECK_EQUAL( poly.HoleCount( 0 ), 0 );
}


BOOST_AUTO_TEST_CASE( HoleThroughOuterEdgeRefused )
{
    checkRefused( squareWithHole(), HOLE, { { 6, 4.5 }, { 12, 4.5 }, { 12, 5.5 }, { 6, 5.5 } },
                  RESULT::CROSSES_OTHER_EDGE );
}


BOOST_AUTO_TEST_CASE( UntouchedArcsSurvive )
{
    SHAPE_POLY_SET poly = roundedSquare();
    const double   before = area( poly );

    checkOk( poly, OUTER, { { 10, 4 }, { 12, 4 }, { 12, 6 }, { 10, 6 } }, before + 4 );
    BOOST_CHECK_EQUAL( poly.COutline( 0 ).ArcCount(), 4 );
}


BOOST_AUTO_TEST_CASE( PathEndingOnArc )
{
    // On a vertex of the arc's polyline, and between two of them.  Each corner in turn, as the
    // outline's first and last points are on arcs.
    for( const VECTOR2I& corner : { mm( 9.4, 0.6 ), mm( 9.4, 9.4 ), mm( 0.6, 9.4 ), mm( 0.6, 0.6 ) } )
    {
        for( bool onVertex : { true, false } )
        {
            BOOST_TEST_CONTEXT( "corner " << corner << ", on vertex " << onVertex )
            {
                SHAPE_POLY_SET poly = roundedSquare();
                const SHAPE_LINE_CHAIN& edge = poly.COutline( 0 );
                VECTOR2I end = edge.NearestPoint( corner );

                if( onVertex )
                {
                    end = edge.CPoint( 0 );

                    for( const VECTOR2I& p : edge.CPoints() )
                    {
                        if( ( p - corner ).EuclideanNorm() < ( end - corner ).EuclideanNorm() )
                            end = p;
                    }
                }

                SHAPE_LINE_CHAIN path = chain( { { 5, 0 }, { 5, 5 } } );
                path.Append( end );

                SHAPE_POLY_SET flat = poly;
                flat.ClearArcs();

                BOOST_CHECK( AdjustPolygon( flat, OUTER, path ) == RESULT::OK );
                BOOST_CHECK( AdjustPolygon( poly, OUTER, path ) == RESULT::OK );
                checkArea( poly, area( flat ), 0.05 );

                // The arcs that are left still match the points of the outline.
                const SHAPE_LINE_CHAIN& result = poly.COutline( 0 );

                for( size_t i = 0; i < result.ArcCount(); ++i )
                {
                    BOOST_CHECK_GE( result.Find( result.Arc( i ).GetP0() ), 0 );
                    BOOST_CHECK_GE( result.Find( result.Arc( i ).GetP1() ), 0 );
                }

                BOOST_CHECK_GE( result.ArcCount(), 1 );
            }
        }
    }
}


BOOST_AUTO_TEST_CASE( FracturedPolygonIsEditable )
{
    SHAPE_POLY_SET fractured = squareWithHole();
    fractured.Fracture();
    BOOST_REQUIRE_EQUAL( fractured.HoleCount( 0 ), 0 );

    SHAPE_POLY_SET poly = PrepareForEdit( fractured );
    BOOST_REQUIRE_EQUAL( poly.OutlineCount(), 1 );
    BOOST_CHECK_EQUAL( poly.HoleCount( 0 ), 1 );
    checkOk( poly, OUTER, OUTSIDE, 112 );
}


// A zone whose edge touches or crosses itself somewhere must not lose its cutouts.
BOOST_AUTO_TEST_CASE( PrepareKeepsHolesOfSelfCrossingOutline )
{
    SHAPE_POLY_SET poly( chain( { { 0, 0 }, { 10, 0 }, { 10, 10 }, { 0.2, 10 }, { 0, 9.8 },
                                  { 0.2, 9.8 }, { 0, 10 } }, true ) );
    poly.AddHole( chain( { { 4, 4 }, { 6, 4 }, { 6, 6 }, { 4, 6 } }, true ) );
    BOOST_REQUIRE( poly.COutline( 0 ).SelfIntersecting() );

    SHAPE_POLY_SET prepared = PrepareForEdit( poly );
    BOOST_REQUIRE_EQUAL( prepared.OutlineCount(), 1 );
    BOOST_CHECK_EQUAL( prepared.HoleCount( 0 ), 1 );
}


// Only the first outline of a zone or polygon is saved, so splitting one would lose the rest.
BOOST_AUTO_TEST_CASE( PrepareNeverSplitsAnOutline )
{
    SHAPE_POLY_SET bowTie( chain( { { 0, 0 }, { 10, 10 }, { 10, 0 }, { 0, 10 } }, true ) );
    BOOST_CHECK_EQUAL( PrepareForEdit( bowTie ).OutlineCount(), 1 );
}


BOOST_AUTO_TEST_CASE( PrepareKeepsArcs )
{
    SHAPE_POLY_SET poly = PrepareForEdit( roundedSquare() );
    BOOST_REQUIRE_EQUAL( poly.OutlineCount(), 1 );
    BOOST_CHECK_EQUAL( poly.COutline( 0 ).ArcCount(), 4 );
}


BOOST_AUTO_TEST_CASE( NearestPointPicksHoleEdge )
{
    std::optional<EDGE_POINT> pt = NearestEdgePoint( squareWithHole(), mm( 6.2, 5 ) );

    BOOST_REQUIRE( pt );
    BOOST_CHECK_EQUAL( pt->m_Contour.m_Outline, 0 );
    BOOST_CHECK_EQUAL( pt->m_Contour.m_Hole, 0 );
    BOOST_CHECK_EQUAL( pt->m_Pos, mm( 6, 5 ) );
}


BOOST_AUTO_TEST_CASE( NearestPointHonoursContour )
{
    std::optional<EDGE_POINT> pt = NearestEdgePoint( squareWithHole(), mm( 6.2, 5 ), OUTER );

    BOOST_REQUIRE( pt );
    BOOST_CHECK_EQUAL( pt->m_Contour.m_Hole, -1 );
    BOOST_CHECK_EQUAL( pt->m_Pos, mm( 10, 5 ) );
}


BOOST_AUTO_TEST_CASE( NearestPointOfNothing )
{
    BOOST_CHECK( !NearestEdgePoint( SHAPE_POLY_SET(), mm( 0, 0 ) ) );
}


BOOST_AUTO_TEST_CASE( FinishPathUsesLeader )
{
    SHAPE_LINE_CHAIN path = FinishPath( chain( { { 0, 0 } } ),
                                        chain( { { 0, 0 }, { 2, 0 }, { 4, 2 } } ), mm( 4, 2 ) );

    BOOST_REQUIRE_EQUAL( path.PointCount(), 3 );
    BOOST_CHECK_EQUAL( path.CPoint( 0 ), mm( 0, 0 ) );
    BOOST_CHECK_EQUAL( path.CPoint( 1 ), mm( 2, 0 ) );
    BOOST_CHECK_EQUAL( path.CPoint( 2 ), mm( 4, 2 ) );
}


BOOST_AUTO_TEST_CASE( FinishPathIgnoresShortLeader )
{
    SHAPE_LINE_CHAIN path = FinishPath( chain( { { 0, 0 } } ), chain( { { 0, 0 }, { 3, 3 } } ),
                                        mm( 4, 2 ) );

    BOOST_REQUIRE_EQUAL( path.PointCount(), 2 );
    BOOST_CHECK_EQUAL( path.CPoint( 1 ), mm( 4, 2 ) );
}


BOOST_AUTO_TEST_SUITE_END()
