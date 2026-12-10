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
 * @file test_impedance_meter.cpp
 * kicad-custom impedance profiles: the tolerance bar's maths and colours.
 */

#include <cmath>

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <gal/color4d.h>
#include <impedance/impedance_meter.h>


namespace
{

double lightness( const KIGFX::COLOR4D& aColour )
{
    double h, s, l;
    aColour.ToHSL( h, s, l );
    return l;
}


double hue( const KIGFX::COLOR4D& aColour )
{
    double h, s, l;
    aColour.ToHSL( h, s, l );

    // COLOR4D::ToHSL reports pure red's hue as 360, not 0
    return std::fmod( h, 360.0 );
}

} // namespace


BOOST_AUTO_TEST_SUITE( ImpedanceMeter )


BOOST_AUTO_TEST_CASE( Zones )
{
    IMPEDANCE_METER_STATE s = ComputeImpedanceMeter( 90.0, 90.0, 10.0 );
    BOOST_CHECK_CLOSE( s.Position, 0.5, 1e-9 );
    BOOST_CHECK( s.Zone == IMPEDANCE_ZONE::GREEN );
    BOOST_CHECK_SMALL( s.PercentOff, 1e-12 );
    BOOST_CHECK( !s.Clamped );

    s = ComputeImpedanceMeter( 90.1, 90.0, 10.0 );
    BOOST_CHECK_SMALL( s.Position - ( 0.5 + ( 0.1 / 90.0 * 100.0 ) / 60.0 ), 1e-9 );
    BOOST_CHECK( s.Zone == IMPEDANCE_ZONE::GREEN );
    BOOST_CHECK_EQUAL( FormatPercentOff( s.PercentOff ), wxString( wxS( "+0.1%" ) ) );

    BOOST_CHECK( ComputeImpedanceMeter( 99.0, 90.0, 10.0 ).Zone == IMPEDANCE_ZONE::GREEN );
    BOOST_CHECK( ComputeImpedanceMeter( 81.0, 90.0, 10.0 ).Zone == IMPEDANCE_ZONE::GREEN );
    BOOST_CHECK( ComputeImpedanceMeter( 99.1, 90.0, 10.0 ).Zone == IMPEDANCE_ZONE::AMBER );
    BOOST_CHECK( ComputeImpedanceMeter( 108.0, 90.0, 10.0 ).Zone == IMPEDANCE_ZONE::AMBER );
    BOOST_CHECK( ComputeImpedanceMeter( 108.1, 90.0, 10.0 ).Zone == IMPEDANCE_ZONE::RED );

    BOOST_CHECK_EQUAL( FormatPercentOff( -6.4 ), wxString::FromUTF8( "\xE2\x88\x92" "6.4%" ) );
    BOOST_CHECK_EQUAL( FormatOhms( 90.1 ), wxString::FromUTF8( "90.1 \xCE\xA9" ) );
}


BOOST_AUTO_TEST_CASE( Clamping )
{
    IMPEDANCE_METER_STATE s = ComputeImpedanceMeter( 120.0, 90.0, 10.0 );
    BOOST_CHECK_CLOSE( s.Position, 1.0, 1e-9 );
    BOOST_CHECK( s.Clamped );
    BOOST_CHECK( s.Zone == IMPEDANCE_ZONE::RED );

    s = ComputeImpedanceMeter( 72.0, 90.0, 10.0 );
    BOOST_CHECK_SMALL( s.Position - ( 0.5 - 20.0 / 60.0 ), 1e-9 );
    BOOST_CHECK( !s.Clamped );
    BOOST_CHECK( s.Zone == IMPEDANCE_ZONE::AMBER );
    BOOST_CHECK_SMALL( s.TolLow - 1.0 / 3.0, 1e-9 );
    BOOST_CHECK_SMALL( s.TolHigh - 2.0 / 3.0, 1e-9 );

    s = ComputeImpedanceMeter( 30.0, 90.0, 10.0 );
    BOOST_CHECK_SMALL( s.Position, 1e-12 );
    BOOST_CHECK( s.Clamped );

    // Tolerance 0 is treated as 0.1 %: the bar spans ± 0.3 %
    s = ComputeImpedanceMeter( 90.0 * 1.0015, 90.0, 0.0 );
    BOOST_CHECK_SMALL( s.Position - ( 0.5 + 0.15 / 0.6 ), 1e-9 );
    BOOST_CHECK( s.Zone == IMPEDANCE_ZONE::AMBER );
}


BOOST_AUTO_TEST_CASE( Colours )
{
    const KIGFX::COLOR4D white( 1.0, 1.0, 1.0, 1.0 );
    const KIGFX::COLOR4D black( 0.0, 0.0, 0.0, 1.0 );

    BOOST_CHECK_CLOSE( lightness( ImpedanceZoneColour( IMPEDANCE_ZONE::GREEN, white ) ), 0.2, 1e-6 );
    BOOST_CHECK_CLOSE( hue( ImpedanceZoneColour( IMPEDANCE_ZONE::GREEN, white ) ), 120.0, 1e-6 );
    BOOST_CHECK_CLOSE( lightness( ImpedanceZoneColour( IMPEDANCE_ZONE::GREEN, black ) ), 0.8, 1e-6 );
    BOOST_CHECK_SMALL( hue( ImpedanceZoneColour( IMPEDANCE_ZONE::RED, white ) ), 1e-6 );
    BOOST_CHECK_CLOSE( hue( ImpedanceZoneColour( IMPEDANCE_ZONE::AMBER, black ) ), 40.0, 1e-6 );
}


BOOST_AUTO_TEST_SUITE_END()
