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
 * @file test_pdn_field.cpp
 * kicad-custom PDN IR drop: probing the solved field, rasterising it, the colour map.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <cstdlib>

#include <board.h>

#include <pdn/pdn_analysis.h>
#include <pdn/pdn_field.h>

#include "pdn_test_utils.h"


namespace
{

std::shared_ptr<const PDN_FIELD> stripField()
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    PDN_RESULT             result = PdnRun( *board, PDN_TEST::StripSettings( *board ) );

    BOOST_REQUIRE( result.m_Errors.empty() );
    BOOST_REQUIRE( result.m_PowerField );
    return result.m_PowerField;
}


struct PIXEL
{
    std::array<uint8_t, 3> m_Rgb = { 0, 0, 0 };
    uint8_t                m_Alpha = 0;
};


/// The pixel under aMm; transparent outside the raster
PIXEL pixelAt( const PDN_RASTER& aRaster, const VECTOR2D& aMm )
{
    const int x = (int) std::floor( ( aMm.x - aRaster.m_OriginMm.x ) / aRaster.m_MmPerPx );
    const int y = (int) std::floor( ( aMm.y - aRaster.m_OriginMm.y ) / aRaster.m_MmPerPx );

    if( x < 0 || y < 0 || x >= aRaster.m_W || y >= aRaster.m_H )
        return PIXEL();

    const size_t i = (size_t) y * aRaster.m_W + x;
    PIXEL        pixel;
    pixel.m_Rgb = { aRaster.m_Rgb[3 * i], aRaster.m_Rgb[3 * i + 1], aRaster.m_Rgb[3 * i + 2] };
    pixel.m_Alpha = aRaster.m_Alpha[i];
    return pixel;
}


void checkColour( const PIXEL& aPixel, const std::array<uint8_t, 3>& aExpected, int aTolerance )
{
    BOOST_CHECK_EQUAL( aPixel.m_Alpha, 255 );

    for( int c = 0; c < 3; ++c )
        BOOST_CHECK_LE( std::abs( (int) aPixel.m_Rgb[c] - (int) aExpected[c] ), aTolerance );
}

} // namespace


BOOST_AUTO_TEST_SUITE( PdnField )


BOOST_AUTO_TEST_CASE( ProbeStripLinear )
{
    std::shared_ptr<const PDN_FIELD> field = stripField();

    std::optional<double> volts = field->VoltsAt( F_Cu, VECTOR2D( 26, 5 ) );
    BOOST_REQUIRE( volts );
    BOOST_CHECK_SMALL( *volts - 3.2987714, 1e-6 );

    std::optional<double> j = field->CurrentDensityAt( F_Cu, VECTOR2D( 26, 5 ) );
    BOOST_REQUIRE( j );
    BOOST_CHECK_CLOSE( *j, 2.8571, 0.5 );

    BOOST_CHECK( !field->VoltsAt( F_Cu, VECTOR2D( 60, 5 ) ) );
    BOOST_CHECK( !field->CurrentDensityAt( F_Cu, VECTOR2D( 60, 5 ) ) );
    BOOST_CHECK( !field->VoltsAt( B_Cu, VECTOR2D( 26, 5 ) ) );

    auto [lo, hi] = field->Range( PDN_QUANTITY::DROP );
    BOOST_CHECK_SMALL( lo, 1e-9 );
    BOOST_CHECK_CLOSE( hi, 2.4571428e-3, 0.1 );
}


BOOST_AUTO_TEST_CASE( RasterStripGradient )
{
    std::shared_ptr<const PDN_FIELD> field = stripField();
    PDN_RASTER                       raster = field->Rasterise( F_Cu, PDN_QUANTITY::DROP, 1040 );

    BOOST_CHECK_EQUAL( raster.m_W, 1040 );
    BOOST_CHECK_EQUAL( raster.m_H, 200 );
    BOOST_CHECK_CLOSE( raster.m_MmPerPx, 0.05, 1e-6 );
    BOOST_REQUIRE_EQUAL( raster.m_Rgb.size(), 3u * 1040 * 200 );
    BOOST_REQUIRE_EQUAL( raster.m_Alpha.size(), 1040u * 200 );

    checkColour( pixelAt( raster, VECTOR2D( 26, 5 ) ), PdnColormap( 0.5 ), 3 );
    checkColour( pixelAt( raster, VECTOR2D( 0.5, 5 ) ), PdnColormap( 0.0 ), 1 );
    checkColour( pixelAt( raster, VECTOR2D( 51.5, 5 ) ), PdnColormap( 1.0 ), 1 );

    // A ring 1 mm wide around the copper is transparent
    for( double x = -1.0; x <= 53.0; x += 0.25 )
    {
        BOOST_CHECK_EQUAL( pixelAt( raster, VECTOR2D( x, -0.5 ) ).m_Alpha, 0 );
        BOOST_CHECK_EQUAL( pixelAt( raster, VECTOR2D( x, 10.5 ) ).m_Alpha, 0 );
    }

    for( double y = -1.0; y <= 11.0; y += 0.25 )
    {
        BOOST_CHECK_EQUAL( pixelAt( raster, VECTOR2D( -0.5, y ) ).m_Alpha, 0 );
        BOOST_CHECK_EQUAL( pixelAt( raster, VECTOR2D( 52.5, y ) ).m_Alpha, 0 );
    }

    // Every pixel inside the strip is painted
    int painted = 0;

    for( uint8_t alpha : raster.m_Alpha )
        painted += alpha == 255 ? 1 : 0;

    BOOST_CHECK_EQUAL( painted, 1040 * 200 );
}


BOOST_AUTO_TEST_CASE( ColormapEnds )
{
    BOOST_CHECK( ( PdnColormap( 0.0 ) == std::array<uint8_t, 3>{ 0x44, 0x01, 0x54 } ) );
    BOOST_CHECK( ( PdnColormap( 1.0 ) == std::array<uint8_t, 3>{ 0xFD, 0xE7, 0x25 } ) );
    BOOST_CHECK( ( PdnColormap( -1.0 ) == PdnColormap( 0.0 ) ) );
    BOOST_CHECK( ( PdnColormap( 2.0 ) == PdnColormap( 1.0 ) ) );
}


BOOST_AUTO_TEST_SUITE_END()
