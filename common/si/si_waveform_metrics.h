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
 * kicad-custom SI reflection analysis: what a receiver's edge looks like, in numbers.
 */

#ifndef COMMON_SI_SI_WAVEFORM_METRICS_H
#define COMMON_SI_SI_WAVEFORM_METRICS_H

#include <cmath>
#include <vector>


struct SI_EDGE_METRICS
{
    double vInitial = 0;       ///< the first sample
    double vFinal = 0;         ///< the last sample
    double delay = NAN;        ///< s: first crossing of the 50 % level, minus the source's
    double overshootPct = 0;   ///< furthest excursion beyond vFinal in the edge's direction, % of |swing|
    double ringbackPct = 0;    ///< after that peak, furthest excursion back past vFinal, % of |swing|
    double settling = NAN;     ///< s: last time outside vFinal ± aBandPct % of |swing|, minus the source's 50 %;
                               ///< NaN when that is in the last tenth of the run (still ringing)
};


/**
 * Measure one edge.  @a aSourceT50 is when the source crossed its own 50 % level.  A wave with
 * no swing (or no samples) gives NaN delay and settling and no overshoot.
 */
SI_EDGE_METRICS SiMeasureEdge( const std::vector<double>& aT, const std::vector<double>& aV, double aSourceT50,
                               double aBandPct = 5.0 );

#endif // COMMON_SI_SI_WAVEFORM_METRICS_H
