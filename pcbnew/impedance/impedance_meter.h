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

#ifndef PCBNEW_IMPEDANCE_IMPEDANCE_METER_H
#define PCBNEW_IMPEDANCE_IMPEDANCE_METER_H

#include <wx/string.h>

#include <gal/color4d.h>


/// kicad-custom impedance profiles: where a value sits against target ± tolerance
enum class IMPEDANCE_ZONE
{
    GREEN,  ///< within tolerance
    AMBER,  ///< within 2 × tolerance
    RED     ///< beyond
};


/// The tolerance bar: positions run 0..1 across target ± 3 × tolerance (0.5 = target)
struct IMPEDANCE_METER_STATE
{
    double         Position = 0.5;     ///< the value's marker, clamped to [0, 1]
    bool           Clamped = false;    ///< the value is off the bar
    IMPEDANCE_ZONE Zone = IMPEDANCE_ZONE::GREEN;
    double         PercentOff = 0.0;   ///< ( value − target ) / target × 100
    double         TolLow = 0.0, TolHigh = 0.0;  ///< positions of target ∓ tolerance
};


/// aTolerancePct is clamped to [0.1, 50] %
IMPEDANCE_METER_STATE ComputeImpedanceMeter( double aValue, double aTarget, double aTolerancePct );

/// The length-tuning meter's colour derivation (hue 0 / 40 / 120, lightness from the background)
KIGFX::COLOR4D ImpedanceZoneColour( IMPEDANCE_ZONE aZone, const KIGFX::COLOR4D& aBackground );

/// "90.1 Ω"
wxString FormatOhms( double aOhms );

/// "+0.1%", "−6.4%" (U+2212 minus)
wxString FormatPercentOff( double aPercent );

#endif // PCBNEW_IMPEDANCE_IMPEDANCE_METER_H
