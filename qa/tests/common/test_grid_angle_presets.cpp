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

// kicad-custom Grid Angle panel: the saved grid angles' helpers (angle text, JSON in mm).

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <base_units.h>
#include <project/grid_angle_presets.h>

#include <json_common.h>


BOOST_AUTO_TEST_SUITE( GridAnglePresets )


BOOST_AUTO_TEST_CASE( NormaliseAndFormat )
{
    BOOST_CHECK_CLOSE( NormalizeGridAngleDeg( 200.0 ), -160.0, 1e-9 );
    BOOST_CHECK_CLOSE( NormalizeGridAngleDeg( -180.0 ), 180.0, 1e-9 );
    BOOST_CHECK_CLOSE( NormalizeGridAngleDeg( 381.0 ), 21.0, 1e-9 );
    BOOST_CHECK_EQUAL( FormatGridAngle( 21.0 ), wxString::FromUTF8( "21°" ) );
    BOOST_CHECK_EQUAL( FormatGridAngle( -21.5 ), wxString::FromUTF8( "-21.5°" ) );
    BOOST_CHECK_EQUAL( FormatGridAngle( 339.0 ), wxString::FromUTF8( "-21°" ) );
}


BOOST_AUTO_TEST_CASE( ParseAcceptsWhatTheDialogAccepts )
{
    BOOST_REQUIRE( ParseGridAngle( wxS( "21" ) ) );
    BOOST_CHECK_CLOSE( *ParseGridAngle( wxS( "21" ) ), 21.0, 1e-9 );

    BOOST_REQUIRE( ParseGridAngle( wxString::FromUTF8( " -21° " ) ) );
    BOOST_CHECK_CLOSE( *ParseGridAngle( wxString::FromUTF8( " -21° " ) ), -21.0, 1e-9 );

    BOOST_REQUIRE( ParseGridAngle( wxS( "21.5" ) ) );
    BOOST_CHECK_CLOSE( *ParseGridAngle( wxS( "21.5" ) ), 21.5, 1e-9 );

    BOOST_CHECK( !ParseGridAngle( wxS( "abc" ) ) );
    BOOST_CHECK( !ParseGridAngle( wxS( "" ) ) );
    BOOST_CHECK( !ParseGridAngle( wxS( "inf" ) ) );
    BOOST_CHECK( !ParseGridAngle( wxS( "nan" ) ) );
    BOOST_CHECK( !ParseGridAngle( wxS( "4000" ) ) );
}


BOOST_AUTO_TEST_CASE( JsonRoundTripInMm )
{
    std::vector<GRID_ANGLE_PRESET> in = {
        { wxS( "Left arm" ), 21.0,
          VECTOR2I( pcbIUScale.mmToIU( 102.5 ), pcbIUScale.mmToIU( 48.0 ) ) } };

    nlohmann::json j = GridAnglePresetsToJson( in );

    BOOST_CHECK_EQUAL( j[0]["name"].get<std::string>(), "Left arm" );
    BOOST_CHECK_CLOSE( j[0]["angle_deg"].get<double>(), 21.0, 1e-9 );
    BOOST_CHECK_CLOSE( j[0]["origin_mm"][0].get<double>(), 102.5, 1e-9 );
    BOOST_CHECK_CLOSE( j[0]["origin_mm"][1].get<double>(), 48.0, 1e-9 );

    std::vector<GRID_ANGLE_PRESET> out = GridAnglePresetsFromJson( j );

    BOOST_REQUIRE_EQUAL( out.size(), 1 );
    BOOST_CHECK_EQUAL( out[0].m_Name, wxS( "Left arm" ) );
    BOOST_CHECK_CLOSE( out[0].m_AngleDeg, 21.0, 1e-9 );
    BOOST_CHECK_EQUAL( out[0].m_Origin, in[0].m_Origin );

    BOOST_CHECK_EQUAL( GridAnglePresetsToJson( {} ), nlohmann::json::array() );
}


BOOST_AUTO_TEST_SUITE_END()
