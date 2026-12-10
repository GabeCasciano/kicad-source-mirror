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
 * kicad-custom feature 7: obstacle shapes become groups of pins (a convex core grown by a hug
 * radius) for the any-angle router.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <base_units.h>
#include <footprint.h>
#include <pad.h>
#include <geometry/shape_arc.h>
#include <geometry/shape_circle.h>
#include <geometry/shape_compound.h>
#include <geometry/shape_rect.h>
#include <geometry/shape_segment.h>
#include <geometry/shape_simple.h>
#include <router/pns_any_angle_pins.h>

#include <algorithm>
#include <cmath>

using namespace PNS::ANY_ANGLE;

namespace
{

constexpr double INFLATE = 303000.0;

bool hasVertex( const GROUP& aGroup, const VECTOR2D& aP, double aTol = 1.0 )
{
    return std::any_of( aGroup.hull.begin(), aGroup.hull.end(),
                        [&]( const VECTOR2D& v ) { return ( v - aP ).EuclideanNorm() <= aTol; } );
}

} // namespace


BOOST_AUTO_TEST_SUITE( PnsAnyAnglePins )


BOOST_AUTO_TEST_CASE( CirclePad )
{
    SHAPE_CIRCLE       circle( VECTOR2I( 0, 0 ), 500000 );
    std::vector<GROUP> groups = GroupsForShape( &circle, INFLATE );

    BOOST_REQUIRE_EQUAL( groups.size(), 1u );
    BOOST_REQUIRE_EQUAL( groups[0].hull.size(), 1u );
    BOOST_CHECK( hasVertex( groups[0], VECTOR2D( 0, 0 ) ) );
    BOOST_CHECK_EQUAL( groups[0].r, 803000.0 );
}


BOOST_AUTO_TEST_CASE( Segment )
{
    SHAPE_SEGMENT      seg( VECTOR2I( 0, 0 ), VECTOR2I( 1000000, 0 ), 250000 );
    std::vector<GROUP> groups = GroupsForShape( &seg, INFLATE );

    BOOST_REQUIRE_EQUAL( groups.size(), 1u );
    BOOST_REQUIRE_EQUAL( groups[0].hull.size(), 2u );
    BOOST_CHECK( hasVertex( groups[0], VECTOR2D( 0, 0 ) ) );
    BOOST_CHECK( hasVertex( groups[0], VECTOR2D( 1000000, 0 ) ) );
    BOOST_CHECK_EQUAL( groups[0].r, 125000.0 + INFLATE );
}


BOOST_AUTO_TEST_CASE( RectAndRotatedRect )
{
    SHAPE_RECT         rect( VECTOR2I( 0, 0 ), 2000000, 1000000 );
    std::vector<GROUP> groups = GroupsForShape( &rect, INFLATE );

    BOOST_REQUIRE_EQUAL( groups.size(), 1u );
    BOOST_REQUIRE_EQUAL( groups[0].hull.size(), 4u );
    BOOST_CHECK_EQUAL( groups[0].r, INFLATE );

    for( const VECTOR2D& c : { VECTOR2D( 0, 0 ), VECTOR2D( 2e6, 0 ), VECTOR2D( 2e6, 1e6 ),
                               VECTOR2D( 0, 1e6 ) } )
    {
        BOOST_CHECK_MESSAGE( hasVertex( groups[0], c ), "corner " << c );
    }

    // the same rectangle as a polygon, rotated 21 degrees about the origin
    SHAPE_LINE_CHAIN outline = rect.Outline();
    outline.Rotate( EDA_ANGLE( 21.0, DEGREES_T ), VECTOR2I( 0, 0 ) );
    SHAPE_SIMPLE rotated( outline );

    groups = GroupsForShape( &rotated, INFLATE );

    BOOST_REQUIRE_EQUAL( groups.size(), 1u );
    BOOST_REQUIRE_EQUAL( groups[0].hull.size(), 4u );
    BOOST_CHECK_EQUAL( groups[0].r, INFLATE );

    for( const VECTOR2D& c : { VECTOR2D( 0, 0 ), VECTOR2D( 2e6, 0 ), VECTOR2D( 2e6, 1e6 ),
                               VECTOR2D( 0, 1e6 ) } )
    {
        VECTOR2I p( KiROUND( c.x ), KiROUND( c.y ) );
        RotatePoint( p, VECTOR2I( 0, 0 ), EDA_ANGLE( 21.0, DEGREES_T ) );
        BOOST_CHECK_MESSAGE( hasVertex( groups[0], VECTOR2D( p ) ), "rotated corner " << p );
    }
}


BOOST_AUTO_TEST_CASE( RoundRectPadUsesCornerCircles )
{
    FOOTPRINT footprint( nullptr );
    PAD       pad( &footprint );

    pad.SetAttribute( PAD_ATTRIB::SMD );
    pad.SetLayerSet( LSET( { F_Cu } ) );
    pad.SetShape( PADSTACK::ALL_LAYERS, PAD_SHAPE::ROUNDRECT );
    pad.SetSize( PADSTACK::ALL_LAYERS, VECTOR2I( pcbIUScale.mmToIU( 1.5 ), pcbIUScale.mmToIU( 0.6 ) ) );
    pad.SetRoundRectRadiusRatio( PADSTACK::ALL_LAYERS, 0.25 );
    pad.SetPosition( VECTOR2I( 0, 0 ) );

    std::shared_ptr<SHAPE> shape = pad.GetEffectiveShape( F_Cu );
    std::vector<GROUP>     groups = GroupsForShape( shape.get(), INFLATE );

    // corner circles: radius 0.15 mm, centres at (+-0.6, +-0.15) mm
    const std::vector<VECTOR2D> centres = { VECTOR2D( -600000, -150000 ), VECTOR2D( 600000, -150000 ),
                                            VECTOR2D( 600000, 150000 ), VECTOR2D( -600000, 150000 ) };

    BOOST_REQUIRE( !groups.empty() );

    for( const GROUP& g : groups )
    {
        BOOST_CHECK_NE( g.r, INFLATE );
        BOOST_CHECK_EQUAL( g.r, 150000.0 + INFLATE );

        for( const VECTOR2D& v : g.hull )
        {
            BOOST_CHECK_MESSAGE( std::any_of( centres.begin(), centres.end(),
                                              [&]( const VECTOR2D& c )
                                              {
                                                  return ( c - v ).EuclideanNorm() <= 1.0;
                                              } ),
                                 "hull vertex " << v << " is not a corner centre" );
        }
    }
}


BOOST_AUTO_TEST_CASE( ArcTrackLeavesTheBayFree )
{
    SHAPE_ARC arc( VECTOR2I( 0, 0 ), VECTOR2I( 2000000, 0 ), EDA_ANGLE( 180.0, DEGREES_T ), 250000 );
    std::vector<GROUP> groups = GroupsForShape( &arc, INFLATE );

    const SHAPE_LINE_CHAIN chords = arc.ConvertToPolyline( ARC_HIGH_DEF );

    BOOST_CHECK_EQUAL( (int) groups.size(), chords.SegmentCount() );

    for( const GROUP& g : groups )
    {
        BOOST_CHECK_EQUAL( g.r, 125000.0 + 2500.0 + INFLATE );
        BOOST_CHECK_GT( Clearance( VECTOR2D( 0, 0 ), VECTOR2D( 0, 0 ), g ), 0.0 );
    }
}


BOOST_AUTO_TEST_CASE( ConcavePolygonUsesHull )
{
    SHAPE_LINE_CHAIN l( { VECTOR2I( 0, 0 ), VECTOR2I( 2000000, 0 ), VECTOR2I( 2000000, 1000000 ),
                          VECTOR2I( 1000000, 1000000 ), VECTOR2I( 1000000, 2000000 ),
                          VECTOR2I( 0, 2000000 ) } );
    l.SetClosed( true );
    SHAPE_SIMPLE ell( l );

    std::vector<GROUP> groups = GroupsForShape( &ell, INFLATE );

    BOOST_REQUIRE_EQUAL( groups.size(), 1u );
    BOOST_CHECK_EQUAL( groups[0].hull.size(), 5u );
    BOOST_CHECK( !hasVertex( groups[0], VECTOR2D( 1000000, 1000000 ) ) );
}


BOOST_AUTO_TEST_SUITE_END()
