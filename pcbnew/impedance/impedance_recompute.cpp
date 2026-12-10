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


#include <impedance/impedance_recompute.h>

#include <algorithm>
#include <cmath>
#include <limits>

#include <wx/intl.h>

#include <math/util.h>


namespace
{

/// KiCad's delay unit per ps/mm (pcbIUScale.IU_PER_PS_PER_MM)
constexpr double DELAY_PER_PS_PER_MM = 1e6;


wxString formatMm( int aNm )
{
    return wxString::Format( wxS( "%.3f mm" ), aNm / 1e6 );
}


wxString formatZ( double aOhms )
{
    return wxString::Format( wxS( "%.1f " ), aOhms ) + wxString::FromUTF8( "\xCE\xA9" );
}


bool withinTolerance( double aZ, double aTarget, double aTolerancePct )
{
    return std::abs( aZ - aTarget ) / aTarget <= aTolerancePct / 100.0 + 1e-9;
}

} // namespace


IMPEDANCE_ROW_SOLUTION SolveImpedanceRow( const BOARD_IMPEDANCE& aImpedance, const IMPEDANCE_ROW_JOB& aJob )
{
    using STATUS = IMPEDANCE_ROW_STATUS;

    IMPEDANCE_ROW_SOLUTION s;
    s.Profile = aJob.Profile;
    s.Layer = aJob.Layer;
    s.Mode = aJob.Mode;
    s.Width = aJob.Width;
    s.Gap = aJob.Gap;

    const bool   pair = aJob.Differential;
    const double target = aJob.Target;
    const double tol = std::clamp( std::isfinite( aJob.TolerancePct ) ? aJob.TolerancePct : 10.0,
                                   IMPEDANCE_PROJECT_DATA::MIN_TOLERANCE_PCT,
                                   IMPEDANCE_PROJECT_DATA::MAX_TOLERANCE_PCT );

    if( !std::isfinite( target ) || !( target > 0.0 ) )
    {
        s.Message = _( "No target impedance" );
        return s;
    }

    if( aImpedance.CopperIndex( aJob.Layer ) < 0
        || aImpedance.GetModel( aJob.Layer, aJob.Refs ) == IMPEDANCE_MODEL::NONE )
    {
        const int width = aJob.Width > 0 ? aJob.Width : std::max( aJob.MinWidth, 100000 );
        s.Message = aImpedance.Analyse( aJob.Layer, width, {}, aJob.Refs ).error;
        return s;
    }

    auto analyse = [&]( int aWidth, int aGap )
    {
        return aImpedance.Analyse( aJob.Layer, aWidth, pair ? std::optional<int>( aGap ) : std::nullopt, aJob.Refs );
    };

    auto impedanceOf = [&]( const LINE_IMPEDANCE& aResult )
    {
        if( !aResult.valid )
            return std::numeric_limits<double>::quiet_NaN();

        return pair ? aResult.zdiff.value_or( std::numeric_limits<double>::quiet_NaN() ) : aResult.z0;
    };

    // The final geometry: analysed for the impedance and delay, and the status from the tolerance
    auto finish = [&]( int aWidth, int aGap, STATUS aIfWithin, STATUS aIfNot, const wxString& aWhy )
    {
        const LINE_IMPEDANCE r = analyse( aWidth, aGap );
        const double         z = impedanceOf( r );

        if( !std::isfinite( z ) )
        {
            s.Status = STATUS::INVALID;
            s.Message = r.valid ? wxString( _( "No gap for the pair" ) ) : r.error;
            return s;
        }

        s.Width = aWidth;
        s.Gap = pair ? aGap : aJob.Gap;
        s.Delay = KiROUND( r.delay_ps_per_mm * DELAY_PER_PS_PER_MM );
        s.Impedance = z;
        s.Status = withinTolerance( z, target, tol ) ? aIfWithin : aIfNot;

        if( s.Status == STATUS::OK && aJob.EditedOutside )
            s.Status = STATUS::EDITED_OUTSIDE;

        if( aWhy.IsEmpty() )
        {
            s.Message = wxString::Format( _( "Gives %s (target %s ± %g%%)" ), formatZ( z ), formatZ( target ), tol );
        }
        else
        {
            s.Message = wxString::Format( _( "%s gives %s" ), aWhy, formatZ( z ) );
        }

        if( aJob.EditedOutside )
            s.Message = _( "Edited outside the panel." ) + wxS( " " ) + s.Message;

        return s;
    };

    const wxString minimumText =
            wxString::Format( _( "minimum %s (%s)" ), formatMm( aJob.MinWidth ), aJob.MinWidthSource );

    auto clampWhy = [&]( std::optional<int> aNeeded )
    {
        if( aNeeded )
            return wxString::Format( _( "Needs %s; %s" ), formatMm( *aNeeded ), minimumText );

        return wxString::Format( _( "Needs a narrower trace; %s" ), minimumText );
    };

    // Keep the geometry, only report its impedance
    if( aJob.Mode == IMPEDANCE_JOB_MODE::EVALUATE || ( aJob.WidthLocked && ( !pair || aJob.GapLocked ) ) )
    {
        return finish( aJob.Width, aJob.Gap, STATUS::OK, aJob.AutoOff ? STATUS::STALE : STATUS::OUT_OF_TOLERANCE,
                       wxEmptyString );
    }

    // A pair with a locked width: solve the gap
    if( pair && aJob.WidthLocked )
    {
        const std::optional<int> g = aImpedance.SolveGap( aJob.Layer, aJob.Width, aJob.Refs, target );

        if( g && *g >= aJob.MinGap )
            return finish( aJob.Width, *g, STATUS::OK, STATUS::OUT_OF_TOLERANCE, wxEmptyString );

        if( g )
        {
            return finish( aJob.Width, aJob.MinGap, STATUS::AT_MINIMUM, STATUS::CANT_MEET,
                           wxString::Format( _( "Needs a gap of %s; minimum clearance %s" ), formatMm( *g ),
                                             formatMm( aJob.MinGap ) ) );
        }

        const int gap = std::max( aJob.Gap > 0 ? aJob.Gap : aJob.DefaultGap, aJob.MinGap );
        return finish( aJob.Width, gap, STATUS::OK, STATUS::CANT_MEET,
                       wxString::Format( _( "No gap reaches the target; gap %s" ), formatMm( gap ) ) );
    }

    // The width is solved: a single trace, or a pair at its held gap
    const int gap0 = pair ? ( aJob.GapLocked ? aJob.Gap : std::max( aJob.DefaultGap, aJob.MinGap ) ) : 0;

    if( pair && gap0 <= 0 )
    {
        s.Status = STATUS::INVALID;
        s.Message = _( "No gap for the pair" );
        return s;
    }

    const std::optional<int> w =
            aImpedance.SolveWidth( aJob.Layer, pair ? std::optional<int>( gap0 ) : std::nullopt, aJob.Refs, target );

    if( w && *w >= aJob.MinWidth )
        return finish( *w, gap0, STATUS::OK, STATUS::OUT_OF_TOLERANCE, wxEmptyString );

    const double zAtMin = aJob.MinWidth > 0 ? impedanceOf( analyse( aJob.MinWidth, gap0 ) )
                                            : std::numeric_limits<double>::quiet_NaN();

    if( !w && !( zAtMin < target ) )
    {
        // Only a trace wider than any the stackup allows would do (or nothing could be analysed)
        const int width = aJob.Width > 0 ? aJob.Width : std::max( aJob.MinWidth, 1 );

        return finish( width, pair ? gap0 : aJob.Gap, STATUS::CANT_MEET, STATUS::CANT_MEET,
                       wxString::Format( _( "No width reaches %s on this layer; %s" ), formatZ( target ),
                                         formatMm( width ) ) );
    }

    s.NeededWidth = w;

    if( pair && !aJob.GapLocked )
    {
        // The width is at its minimum: open the gap up to still reach the target
        const std::optional<int> g = aImpedance.SolveGap( aJob.Layer, aJob.MinWidth, aJob.Refs, target );

        if( g && *g >= aJob.MinGap )
        {
            return finish( aJob.MinWidth, *g, STATUS::AT_MINIMUM, STATUS::CANT_MEET,
                           clampWhy( w ) + wxString::Format( _( ", gap %s" ), formatMm( *g ) ) );
        }

        if( g )
        {
            return finish( aJob.MinWidth, aJob.MinGap, STATUS::AT_MINIMUM, STATUS::CANT_MEET,
                           clampWhy( w ) + wxString::Format( _( ", gap at the minimum clearance %s" ),
                                                             formatMm( aJob.MinGap ) ) );
        }
    }

    return finish( aJob.MinWidth, gap0, STATUS::AT_MINIMUM, STATUS::CANT_MEET, clampWhy( w ) );
}
