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

#include <si/si_waveform_metrics.h>

#include <algorithm>
#include <cmath>


SI_EDGE_METRICS SiMeasureEdge( const std::vector<double>& aT, const std::vector<double>& aV, double aSourceT50,
                               double aBandPct )
{
    SI_EDGE_METRICS m;
    size_t          n = std::min( aT.size(), aV.size() );

    if( n == 0 )
        return m;

    m.vInitial = aV.front();
    m.vFinal = aV[n - 1];

    double swing = m.vFinal - m.vInitial;
    double scale = std::max( { 1.0, std::abs( m.vInitial ), std::abs( m.vFinal ) } );

    if( std::abs( swing ) <= 1e-9 * scale )
        return m;

    double dir = swing > 0 ? 1.0 : -1.0;
    double mag = std::abs( swing );

    // delay: first crossing of the 50 % level
    double half = m.vInitial + swing / 2;
    size_t cross = n;

    for( size_t i = 1; i < n; ++i )
    {
        if( dir * ( aV[i] - half ) >= 0 )
        {
            double a = aV[i - 1] - half;
            double b = aV[i] - half;
            double f = ( a != b ) ? a / ( a - b ) : 1.0;

            m.delay = aT[i - 1] + f * ( aT[i] - aT[i - 1] ) - aSourceT50;
            cross = i;
            break;
        }
    }

    if( cross == n )
        return m;

    // overshoot: the furthest excursion beyond vFinal after the crossing
    size_t peak = cross;

    for( size_t i = cross; i < n; ++i )
    {
        if( dir * ( aV[i] - m.vFinal ) > dir * ( aV[peak] - m.vFinal ) )
            peak = i;
    }

    m.overshootPct = std::max( 0.0, dir * ( aV[peak] - m.vFinal ) ) / mag * 100.0;

    // ringback: after the peak, the furthest excursion back past vFinal
    double back = 0.0;

    for( size_t i = peak; i < n; ++i )
        back = std::max( back, dir * ( m.vFinal - aV[i] ) );

    m.ringbackPct = back / mag * 100.0;

    // settling: where the wave enters the band for the last time
    double band = aBandPct / 100.0 * mag;
    size_t last = n;

    for( size_t i = n; i-- > 0; )
    {
        if( std::abs( aV[i] - m.vFinal ) > band )
        {
            last = i;
            break;
        }
    }

    if( last == n )
    {
        m.settling = aT.front() - aSourceT50;
    }
    else if( last + 1 < n )
    {
        double a = std::abs( aV[last] - m.vFinal ) - band;
        double b = std::abs( aV[last + 1] - m.vFinal ) - band;
        double f = ( a != b ) ? a / ( a - b ) : 1.0;

        m.settling = aT[last] + f * ( aT[last + 1] - aT[last] ) - aSourceT50;
    }

    // Still leaving the band in the last tenth of the run: not settled (vFinal is just the last
    // sample of a ringing wave)
    if( last < n && aT[last] >= aT[n - 1] - 0.1 * ( aT[n - 1] - aT.front() ) )
        m.settling = NAN;

    return m;
}
