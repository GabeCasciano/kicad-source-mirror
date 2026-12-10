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
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/**
 * kicad-custom SI reflection analysis: line, via and value maths (common/si/si_models).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <si/si_models.h>


BOOST_AUTO_TEST_SUITE( SiModels )


BOOST_AUTO_TEST_CASE( RlgcFromZ0AndDelay )
{
    SI_RLGC p = SiRlgc( { 50.0, 6.6667e-9, 1.4 } );
    BOOST_CHECK_CLOSE( p.l, 3.33335e-7, 1e-3 );
    BOOST_CHECK_CLOSE( p.c, 1.33334e-10, 1e-3 );
    BOOST_CHECK_EQUAL( p.r, 1.4 );
    BOOST_CHECK_EQUAL( p.g, 0.0 );
}


BOOST_AUTO_TEST_CASE( MaxwellFromEvenOdd )
{
    // Z0e 60 Ω / 6.0 ns/m, Z0o 45 Ω / 5.6 ns/m
    SI_MAXWELL m = SiMaxwell( { { 60, 6.0e-9 }, { 45, 5.6e-9 } } );
    BOOST_CHECK_CLOSE( m.self.l, 3.06e-7, 1e-3 );
    BOOST_CHECK_CLOSE( m.mutual.l, 5.4e-8, 1e-3 );
    BOOST_CHECK_CLOSE( m.self.c, 1.12222e-10, 1e-2 );
    BOOST_CHECK_CLOSE( m.mutual.c, -1.22222e-11, 1e-2 );
    BOOST_CHECK_EQUAL( m.mutual.r, 0.0 );
    BOOST_CHECK_EQUAL( m.mutual.g, 0.0 );
}


BOOST_AUTO_TEST_CASE( ViaParasiticsMatchCalculator )
{
    // pcb_calculator panel_via_size.cpp, eq. 7.6 (C) and 7.9 (L)
    SI_VIA_PARASITICS v = SiViaParasitics( 1.6e-3, 0.6e-3, 1.0e-3, 0.3e-3, 4.5 );
    BOOST_CHECK_CLOSE( v.c, 5.99508e-13, 1e-2 );
    BOOST_CHECK_CLOSE( v.l, 1.29929e-9, 1e-2 );
}


BOOST_AUTO_TEST_CASE( CopperResistance )
{
    BOOST_CHECK_CLOSE( SiCopperRPerM( 0.35e-3, 35e-6 ), 1.40408, 1e-2 );
}


BOOST_AUTO_TEST_CASE( ParseComponentValue )
{
    const std::vector<std::pair<std::string, std::optional<double>>> cases = {
        { "33", 33.0 },          { "33R", 33.0 },        { "4k7", 4700.0 },
        { "4R7", 4.7 },          { "0R", 0.0 },          { "1M", 1e6 },
        { "1m", 1e-3 },          { "100n", 1e-7 },       { "100nF", 1e-7 },
        { "2.2u", 2.2e-6 },      { "2.2\xC2\xB5" "F", 2.2e-6 },
        { "10p", 1e-11 },        { "33R 1%", 33.0 },     { "DNP", std::nullopt },
        { "", std::nullopt },
        // a space before the prefix or unit
        { "4.7 k", 4700.0 },     { "1 k", 1000.0 },      { "100 nF", 1e-7 },
        { "33 \xCE\xA9", 33.0 }, { "100 10%", 100.0 },   { "10 5", 10.0 },
    };

    for( const auto& [text, expected] : cases )
    {
        BOOST_TEST_CONTEXT( "value '" << text << "'" )
        {
            std::optional<double> v = SiParseComponentValue( text );

            if( !expected )
            {
                BOOST_CHECK( !v.has_value() );
                continue;
            }

            BOOST_REQUIRE( v.has_value() );

            if( *expected == 0.0 )
                BOOST_CHECK_EQUAL( *v, 0.0 );
            else
                BOOST_CHECK_CLOSE( *v, *expected, 1e-6 );
        }
    }
}


BOOST_AUTO_TEST_SUITE_END()
