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

#include "pdn_test_utils.h"

#include <cmath>

#include <base_units.h>


namespace PDN_TEST
{

static VECTOR2I toIu( double aXmm, double aYmm )
{
    return VECTOR2I( pcbIUScale.mmToIU( aXmm ), pcbIUScale.mmToIU( aYmm ) );
}


SHAPE_POLY_SET Rect( double aX0, double aY0, double aX1, double aY1 )
{
    SHAPE_POLY_SET poly;
    poly.NewOutline();
    poly.Append( toIu( aX0, aY0 ) );
    poly.Append( toIu( aX1, aY0 ) );
    poly.Append( toIu( aX1, aY1 ) );
    poly.Append( toIu( aX0, aY1 ) );
    return poly;
}


static SHAPE_LINE_CHAIN circleChain( const VECTOR2D& aCentreMm, double aRadiusMm, int aSegments )
{
    SHAPE_LINE_CHAIN chain;

    for( int i = 0; i < aSegments; ++i )
    {
        double a = 2.0 * M_PI * i / aSegments;
        chain.Append( toIu( aCentreMm.x + aRadiusMm * std::cos( a ), aCentreMm.y + aRadiusMm * std::sin( a ) ) );
    }

    chain.SetClosed( true );
    return chain;
}


SHAPE_POLY_SET Disc( const VECTOR2D& aCentreMm, double aRadiusMm, int aSegments )
{
    SHAPE_POLY_SET poly;
    poly.AddOutline( circleChain( aCentreMm, aRadiusMm, aSegments ) );
    return poly;
}


SHAPE_POLY_SET Ring( const VECTOR2D& aCentreMm, double aInnerMm, double aOuterMm, int aSegments )
{
    SHAPE_POLY_SET poly;
    poly.AddOutline( circleChain( aCentreMm, aOuterMm, aSegments ) );
    poly.AddHole( circleChain( aCentreMm, aInnerMm, aSegments ) );
    return poly;
}


PDN_LAYER_GEOMETRY StripLayer()
{
    PDN_LAYER_GEOMETRY layer;
    layer.m_Layer = F_Cu;
    layer.m_ThicknessMm = T35;
    layer.m_Copper = Rect( 0, 0, 52, 10 );
    layer.m_Anchors.push_back( { 0, Rect( 0, 0, 1, 10 ) } );
    layer.m_Anchors.push_back( { 1, Rect( 51, 0, 52, 10 ) } );
    return layer;
}

} // namespace PDN_TEST
