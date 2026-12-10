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

#include <project/grid_angle_presets.h>

#include <base_units.h>
#include <math/util.h>

#include <cmath>
#include <limits>


double NormalizeGridAngleDeg( double aDeg )
{
    if( !std::isfinite( aDeg ) )
        return 0.0;

    double deg = std::fmod( aDeg, 360.0 );     // (-360, 360), no loop for big angles

    if( deg <= -180.0 )
        deg += 360.0;
    else if( deg > 180.0 )
        deg -= 360.0;

    if( deg == 0.0 )
        deg = 0.0;                              // no "-0°"

    return deg;
}


wxString FormatGridAngle( double aDeg )
{
    return wxString::Format( wxS( "%g" ), NormalizeGridAngleDeg( aDeg ) )
           + wxString::FromUTF8( "°" );
}


std::optional<double> ParseGridAngle( const wxString& aText )
{
    wxString text = aText;
    text.Replace( wxString::FromUTF8( "°" ), wxEmptyString );
    text.Trim( true ).Trim( false );

    double degrees = 0.0;

    // Reject inf/nan/huge values: EDA_ANGLE::Normalize() loops on them.
    if( ( !text.ToCDouble( &degrees ) && !text.ToDouble( &degrees ) ) || !std::isfinite( degrees )
        || std::abs( degrees ) > 3600.0 )
    {
        return std::nullopt;
    }

    return degrees;
}


nlohmann::json GridAnglePresetsToJson( const std::vector<GRID_ANGLE_PRESET>& aPresets )
{
    nlohmann::json out = nlohmann::json::array();

    for( const GRID_ANGLE_PRESET& preset : aPresets )
    {
        out.push_back( { { "name", preset.m_Name.utf8_string() },
                         { "angle_deg", preset.m_AngleDeg },
                         { "origin_mm", { pcbIUScale.IUTomm( preset.m_Origin.x ),
                                          pcbIUScale.IUTomm( preset.m_Origin.y ) } } } );
    }

    return out;
}


std::vector<GRID_ANGLE_PRESET> GridAnglePresetsFromJson( const nlohmann::json& aJson )
{
    std::vector<GRID_ANGLE_PRESET> presets;

    if( !aJson.is_array() )
        return presets;

    // An origin must fit board units
    auto toIU =
            []( const nlohmann::json& aMm ) -> std::optional<int>
            {
                if( !aMm.is_number() )
                    return std::nullopt;

                double iu = pcbIUScale.mmToIU( aMm.get<double>() );

                if( !std::isfinite( iu ) || std::abs( iu ) > std::numeric_limits<int>::max() )
                    return std::nullopt;

                return KiROUND( iu );
            };

    for( const nlohmann::json& entry : aJson )
    {
        if( !entry.is_object() )
            continue;

        auto angleIt = entry.find( "angle_deg" );
        auto originIt = entry.find( "origin_mm" );

        if( angleIt == entry.end() || !angleIt->is_number() || originIt == entry.end()
            || !originIt->is_array() || originIt->size() != 2 )
        {
            continue;
        }

        double             angle = angleIt->get<double>();
        std::optional<int> x = toIU( ( *originIt )[0] );
        std::optional<int> y = toIU( ( *originIt )[1] );

        if( !std::isfinite( angle ) || std::abs( angle ) > 3600.0 || !x || !y )
            continue;

        GRID_ANGLE_PRESET preset;
        preset.m_AngleDeg = NormalizeGridAngleDeg( angle );
        preset.m_Origin = VECTOR2I( *x, *y );

        auto nameIt = entry.find( "name" );

        if( nameIt != entry.end() && nameIt->is_string() )
            preset.m_Name = wxString::FromUTF8( nameIt->get<std::string>() ).Trim( true ).Trim( false );

        if( preset.m_Name.IsEmpty() )
            preset.m_Name = FormatGridAngle( preset.m_AngleDeg );

        presets.push_back( preset );
    }

    return presets;
}
