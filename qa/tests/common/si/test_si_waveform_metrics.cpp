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
 * kicad-custom SI reflection analysis: edge metrics (delay, overshoot, ringback, settling).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <si/si_waveform_metrics.h>

#include <cmath>


namespace
{

/// The PWL (0,0) (1.0n,0) (1.1n,1.2) (1.3n,0.9) (1.5n,1.0) (3n,1.0), sampled every 1 ps
void risingWave( std::vector<double>& aT, std::vector<double>& aV )
{
    const std::vector<std::pair<double, double>> pwl = {
        { 0.0, 0.0 }, { 1.0e-9, 0.0 }, { 1.1e-9, 1.2 }, { 1.3e-9, 0.9 }, { 1.5e-9, 1.0 }, { 3.0e-9, 1.0 }
    };

    aT.clear();
    aV.clear();

    for( int i = 0; i <= 3000; ++i )
    {
        double t = i * 1e-12;
        double v = pwl.back().second;

        for( size_t k = 1; k < pwl.size(); ++k )
        {
            if( t <= pwl[k].first )
            {
                double f = ( t - pwl[k - 1].first ) / ( pwl[k].first - pwl[k - 1].first );
                v = pwl[k - 1].second + f * ( pwl[k].second - pwl[k - 1].second );
                break;
            }
        }

        aT.push_back( t );
        aV.push_back( v );
    }
}


void checkEdge( const SI_EDGE_METRICS& m )
{
    BOOST_CHECK_CLOSE( m.delay, 1.04167e-9, 0.1 );      // ± 1 ps
    BOOST_CHECK_SMALL( m.overshootPct - 20.0, 0.1 );
    BOOST_CHECK_SMALL( m.ringbackPct - 10.0, 0.1 );
    BOOST_CHECK_SMALL( m.settling - 1.4e-9, 1e-12 );
}

} // namespace


BOOST_AUTO_TEST_SUITE( SiWaveformMetrics )


BOOST_AUTO_TEST_CASE( RisingEdge )
{
    std::vector<double> t, v;
    risingWave( t, v );

    SI_EDGE_METRICS m = SiMeasureEdge( t, v, 0.0 );
    BOOST_CHECK_EQUAL( m.vInitial, 0.0 );
    BOOST_CHECK_EQUAL( m.vFinal, 1.0 );
    checkEdge( m );
}


BOOST_AUTO_TEST_CASE( FallingEdge )
{
    std::vector<double> t, v;
    risingWave( t, v );

    for( double& x : v )
        x = 1.0 - x;

    checkEdge( SiMeasureEdge( t, v, 0.0 ) );
}


BOOST_AUTO_TEST_CASE( SourceT50IsSubtracted )
{
    std::vector<double> t, v;
    risingWave( t, v );

    SI_EDGE_METRICS m = SiMeasureEdge( t, v, 0.5e-9 );
    BOOST_CHECK_SMALL( m.delay - 0.54167e-9, 1e-12 );
    BOOST_CHECK_SMALL( m.settling - 0.9e-9, 1e-12 );
}


// A wave still ringing when the run ends (an unterminated net) has not settled: no settling time
BOOST_AUTO_TEST_CASE( StillRingingHasNoSettling )
{
    std::vector<double> t, v;

    for( int i = 0; i <= 4000; ++i )
    {
        double ti = i * 1e-12;
        t.push_back( ti );
        v.push_back( ti < 1e-9 ? 0.0 : 1.0 + 0.2 * std::sin( 2 * M_PI * ( ti - 1e-9 ) / 0.4e-9 ) );
    }

    SI_EDGE_METRICS m = SiMeasureEdge( t, v, 0.0 );
    BOOST_CHECK( !std::isnan( m.delay ) );
    BOOST_CHECK_MESSAGE( std::isnan( m.settling ), "settling " << m.settling );
}


BOOST_AUTO_TEST_CASE( FlatLine )
{
    std::vector<double> t = { 0.0, 1e-9, 2e-9 };
    std::vector<double> v = { 0.7, 0.7, 0.7 };

    SI_EDGE_METRICS m = SiMeasureEdge( t, v, 0.0 );
    BOOST_CHECK( std::isnan( m.delay ) );
    BOOST_CHECK( std::isnan( m.settling ) );
    BOOST_CHECK_EQUAL( m.overshootPct, 0.0 );
    BOOST_CHECK_EQUAL( m.ringbackPct, 0.0 );

    SI_EDGE_METRICS empty = SiMeasureEdge( {}, {}, 0.0 );
    BOOST_CHECK( std::isnan( empty.delay ) );
}


BOOST_AUTO_TEST_SUITE_END()
