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

#include <impedance/impedance_meter.h>

#include <algorithm>
#include <cmath>

#include <project/impedance_settings.h>


namespace
{

/// Relative slack on the zone boundaries (a value exactly at tolerance is inside it)
constexpr double ZONE_SLACK = 1e-9;

/// The bar spans target ± BAR_SPAN × tolerance
constexpr double BAR_SPAN = 3.0;

} // namespace


IMPEDANCE_METER_STATE ComputeImpedanceMeter( double aValue, double aTarget, double aTolerancePct )
{
    IMPEDANCE_METER_STATE state;

    const double tol = std::clamp( std::isfinite( aTolerancePct ) ? aTolerancePct : 10.0,
                                   IMPEDANCE_PROJECT_DATA::MIN_TOLERANCE_PCT,
                                   IMPEDANCE_PROJECT_DATA::MAX_TOLERANCE_PCT );
    const double halfSpan = BAR_SPAN * tol;

    state.TolLow = 0.5 - tol / ( 2.0 * halfSpan );
    state.TolHigh = 0.5 + tol / ( 2.0 * halfSpan );

    if( !std::isfinite( aValue ) || !std::isfinite( aTarget ) || !( aTarget > 0.0 ) )
    {
        state.Zone = IMPEDANCE_ZONE::RED;
        return state;
    }

    state.PercentOff = ( aValue - aTarget ) / aTarget * 100.0;

    const double off = std::abs( state.PercentOff );

    if( off <= tol * ( 1.0 + ZONE_SLACK ) )
        state.Zone = IMPEDANCE_ZONE::GREEN;
    else if( off <= 2.0 * tol * ( 1.0 + ZONE_SLACK ) )
        state.Zone = IMPEDANCE_ZONE::AMBER;
    else
        state.Zone = IMPEDANCE_ZONE::RED;

    const double position = 0.5 + state.PercentOff / ( 2.0 * halfSpan );

    state.Clamped = position < 0.0 || position > 1.0;
    state.Position = std::clamp( position, 0.0, 1.0 );
    return state;
}


KIGFX::COLOR4D ImpedanceZoneColour( IMPEDANCE_ZONE aZone, const KIGFX::COLOR4D& aBackground )
{
    double h, s, l;
    aBackground.ToHSL( h, s, l );

    const bool     dark = l < 0.5;
    KIGFX::COLOR4D colour;

    switch( aZone )
    {
    case IMPEDANCE_ZONE::GREEN: colour.FromHSL( 120.0, 1.0, dark ? 0.8 : 0.2 ); break;
    case IMPEDANCE_ZONE::AMBER: colour.FromHSL( 40.0, 1.0, dark ? 0.7 : 0.3 ); break;
    case IMPEDANCE_ZONE::RED:   colour.FromHSL( 0.0, 1.0, dark ? 0.7 : 0.3 ); break;
    }

    return colour;
}


wxString FormatOhms( double aOhms )
{
    return wxString::Format( wxS( "%.1f " ), aOhms ) + wxString::FromUTF8( "\xCE\xA9" );
}


wxString FormatPercentOff( double aPercent )
{
    // Round first so a value that prints as 0.0 doesn't carry a sign
    const double rounded = std::round( aPercent * 10.0 ) / 10.0;

    if( rounded > 0.0 )
        return wxString::Format( wxS( "+%.1f%%" ), rounded );

    if( rounded < 0.0 )
        return wxString::FromUTF8( "\xE2\x88\x92" ) + wxString::Format( wxS( "%.1f%%" ), -rounded );

    return wxS( "0.0%" );
}
