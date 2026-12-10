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
 * kicad-custom SI reflection analysis: reflection physics of the SI netlists (TXL lines, coupled pairs as modes,
 * lumped parts) against libngspice.  Common setup: 0 → 1 V step, tr 10–90 % 100 ps (a 125 ps PWL
 * ramp), no delay; line 50 Ω, 6.6667 ns/m, 0.15 m (td 1 ns), lossless; tStep 5 ps, tStop 8 ns.
 * Every expected value was checked with ngspice 44.2.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include "si_test_sim.h"

#include <cmath>
#include <fstream>
#include <sstream>

#include <si/si_models.h>
#include <si/si_netlist_writer.h>


namespace
{

const double OPEN = 1e9;
const double NS = 1e-9;


/// The SI_RLGC of a lossless line
SI_RLGC line( double aZ0, double aTdPerM = 6.6667e-9, double aRPerM = 0.0 )
{
    return SiRlgc( { aZ0, aTdPerM, aRPerM } );
}


/// Source behind aRs into node "src", lines src → mid → load as given, aRl at "load"
SI_CIRCUIT twoLines( double aRs, double aRl, double aLen1, double aZ1, double aLen2, double aZ2 )
{
    SI_CIRCUIT c;
    int        src = c.AddNode( "src" );
    int        mid = c.AddNode( "mid" );
    int        load = c.AddNode( "load" );

    c.sources.push_back( { src, 0.0, 1.0, 0.0, 100e-12, aRs, "" } );
    c.lines.push_back( { src, mid, line( aZ1 ), aLen1, "" } );
    c.lines.push_back( { mid, load, line( aZ2 ), aLen2, "" } );
    c.lumped.push_back( { SI_LUMPED::KIND::R, load, 0, aRl, "" } );
    c.probes = { src, mid, load };
    c.tStep = 5e-12;
    c.tStop = 8e-9;
    return c;
}


/// The 60/45 Ω (6.0/5.6 ns/m) pair of the plan, 0.1 m: nodes ap, an → bp, bn
SI_CIRCUIT coupledPair( double aRs, bool aOdd )
{
    SI_CIRCUIT c;
    int        ap = c.AddNode( "ap" ), an = c.AddNode( "an" ), bp = c.AddNode( "bp" ), bn = c.AddNode( "bn" );

    c.coupled.push_back( { ap, an, bp, bn, SiMaxwell( { { 60, 6.0e-9 }, { 45, 5.6e-9 } } ), 0.1, "pair" } );
    c.sources.push_back( { ap, 0.0, 1.0, 0.0, 100e-12, aRs, "" } );
    c.sources.push_back( { an, aOdd ? 1.0 : 0.0, aOdd ? 0.0 : 1.0, 0.0, 100e-12, aRs, "" } );
    c.probes = { ap, an, bp, bn };
    c.tStep = 5e-12;
    c.tStop = 8e-9;
    return c;
}

} // namespace


BOOST_AUTO_TEST_SUITE( SiReflection )


BOOST_AUTO_TEST_CASE( MatchedLineDoesNotRing )
{
    SI_TEST_WAVES w = SiTestSimulate( SiTestLineCircuit( 50, 50 ) );

    BOOST_CHECK_LE( w.Max( "load", 0, 8 * NS ), 0.510 );

    for( double t = 1.2 * NS; t <= 8 * NS; t += 0.05 * NS )
        BOOST_CHECK_SMALL( w.At( "load", t ) - 0.5, 0.010 );

    for( double t = 0.2 * NS; t <= 8 * NS; t += 0.05 * NS )
        BOOST_CHECK_SMALL( w.At( "src", t ) - 0.5, 0.010 );

    BOOST_CHECK_SMALL( w.FirstCrossing( "load", 0.25 ) - 1.0625 * NS, 10e-12 );
}


BOOST_AUTO_TEST_CASE( MismatchedLoadReflection )
{
    for( double rl : { 25.0, 100.0, OPEN } )
    {
        BOOST_TEST_CONTEXT( "RL " << rl )
        {
            double        gamma = ( rl - 50.0 ) / ( rl + 50.0 );
            SI_TEST_WAVES w = SiTestSimulate( SiTestLineCircuit( 50, rl ) );

            BOOST_CHECK_SMALL( w.At( "load", 2 * NS ) - 0.5 * ( 1 + gamma ), 0.01 );
            BOOST_CHECK_SMALL( w.At( "src", 1.5 * NS ) - 0.5, 0.005 );
            BOOST_CHECK_SMALL( w.At( "src", 3 * NS ) - 0.5 * ( 1 + gamma ), 0.01 );
            BOOST_CHECK_SMALL( w.At( "load", 2 * NS ) / 0.5 - 1 - gamma, 0.01 );
        }
    }
}


BOOST_AUTO_TEST_CASE( LowImpedanceSourceBounces )
{
    SI_TEST_WAVES w = SiTestSimulate( SiTestLineCircuit( 10, OPEN ) );

    BOOST_CHECK_SMALL( w.At( "src", 0.5 * NS ) - 0.8333, 0.005 );
    BOOST_CHECK_SMALL( w.At( "load", 1.5 * NS ) - 1.6667, 0.02 );
    BOOST_CHECK_SMALL( w.At( "load", 3.5 * NS ) - 0.5556, 0.02 );
    BOOST_CHECK_SMALL( w.At( "load", 5.5 * NS ) - 1.2963, 0.02 );
}


BOOST_AUTO_TEST_CASE( WidthStepReflects )
{
    SI_TEST_WAVES w = SiTestSimulate( twoLines( 50, 75, 0.075, 50, 0.075, 75 ) );

    BOOST_CHECK_SMALL( w.At( "src", 0.5 * NS ) - 0.500, 0.005 );
    BOOST_CHECK_SMALL( w.At( "src", 2 * NS ) - 0.600, 0.006 );
    BOOST_CHECK_SMALL( w.At( "load", 2 * NS ) - 0.600, 0.006 );
}


BOOST_AUTO_TEST_CASE( ShuntCapacitanceDip )
{
    SI_CIRCUIT c = twoLines( 50, 50, 0.075, 50, 0.075, 50 );
    c.lumped.push_back( { SI_LUMPED::KIND::C, c.probes[1], 0, 0.5e-12, "via" } );

    SI_TEST_WAVES w = SiTestSimulate( c );

    // V_i · Z0 · C / ( 2 · T_ramp ) = 0.5 · 50 · 0.5 pF / 250 ps
    BOOST_CHECK_SMALL( 0.5 - w.Min( "src", 0.8 * NS, 1.6 * NS ) - 0.050, 0.005 );
}


BOOST_AUTO_TEST_CASE( SeriesTerminationIsClean )
{
    SI_CIRCUIT c;
    int        drv = c.AddNode( "drv" );
    int        src = c.AddNode( "src" );
    int        load = c.AddNode( "load" );

    c.sources.push_back( { drv, 0.0, 1.0, 0.0, 100e-12, 15.0, "" } );
    c.lumped.push_back( { SI_LUMPED::KIND::R, drv, src, 35.0, "series R" } );
    c.lines.push_back( { src, load, line( 50 ), 0.15, "" } );
    c.lumped.push_back( { SI_LUMPED::KIND::R, load, 0, OPEN, "" } );
    c.probes = { src, load };
    c.tStep = 5e-12;
    c.tStop = 8e-9;

    SI_TEST_WAVES w = SiTestSimulate( c );

    BOOST_CHECK_LE( w.Max( "load", 0, 8 * NS ), 1.02 );
    BOOST_CHECK_SMALL( w.At( "load", 2 * NS ) - 1.00, 0.01 );
    BOOST_CHECK_SMALL( w.At( "src", 1.5 * NS ) - 0.50, 0.01 );
    BOOST_CHECK_SMALL( w.At( "src", 3 * NS ) - 1.00, 0.01 );
}


BOOST_AUTO_TEST_CASE( CopperLossDcDrop )
{
    SI_CIRCUIT c = SiTestLineCircuit( 50, 50 );
    c.lines[0].p = line( 50, 6.6667e-9, 10.0 );

    SI_TEST_WAVES w = SiTestSimulate( c );

    // 50 / ( 50 + 1.5 + 50 )
    BOOST_CHECK_SMALL( w.At( "load", 7.5 * NS ) - 0.4926, 0.002 );
}


BOOST_AUTO_TEST_CASE( ShortLineLumpedMatchesTxl )
{
    SI_CIRCUIT c;
    int        src = c.AddNode( "src" ), m1 = c.AddNode( "m1" ), m2 = c.AddNode( "m2" ), load = c.AddNode( "load" );

    c.sources.push_back( { src, 0.0, 1.0, 0.0, 100e-12, 50.0, "" } );
    c.lines.push_back( { src, m1, line( 50 ), 0.075, "" } );
    c.lines.push_back( { m1, m2, line( 30 ), 1.2e-3, "neck" } );    // td 8 ps
    c.lines.push_back( { m2, load, line( 50 ), 0.075, "" } );
    c.lumped.push_back( { SI_LUMPED::KIND::R, load, 0, 50.0, "" } );
    c.probes = { src, load };
    c.tStep = 5e-12;
    c.tStop = 4e-9;

    SI_CIRCUIT lumped = c;
    SiLumpShortLines( lumped, 10e-12 );
    BOOST_REQUIRE_EQUAL( lumped.lines.size(), 2u );

    SI_TEST_WAVES a = SiTestSimulate( c );
    SI_TEST_WAVES b = SiTestSimulate( lumped );

    double worst = 0;

    for( double t = 0; t <= 4 * NS; t += 0.05 * NS )
        worst = std::max( worst, std::abs( a.At( "src", t ) - b.At( "src", t ) ) );

    BOOST_TEST_MESSAGE( "largest src difference " << worst );
    BOOST_CHECK_LE( worst, 0.005 );
}


BOOST_AUTO_TEST_CASE( TxlMatchesLtra )
{
    SI_TEST_WAVES txl = SiTestSimulate( SiTestLineCircuit( 50, 25 ) );

    // The same circuit with eeschema's TLINE_Z0 form of LTRA (td = 1 ns)
    SI_TEST_WAVES ltra = SiTestSimulateText( "* LTRA reference\n"
                                             "V1 src__v 0 PWL(0 0 1.25e-10 1)\n"
                                             "RS1 src__v src 50\n"
                                             "O1 src 0 load 0 lmod\n"
                                             ".model lmod LTRA(len=1 R=0 L=5e-8 C=2e-11 G=0)\n"
                                             "R1 load 0 25\n"
                                             ".tran 5e-12 8e-09\n"
                                             ".save v(src) v(load)\n"
                                             ".end\n",
                                             { "src", "load" } );

    for( int i = 0; i < 20; ++i )
    {
        double t = i * 8 * NS / 19;
        BOOST_TEST_CONTEXT( "t = " << t )
        BOOST_CHECK_SMALL( txl.At( "load", t ) - ltra.At( "load", t ), 0.01 );
    }
}


BOOST_AUTO_TEST_CASE( CoupledPairOddMode )
{
    SI_CIRCUIT c = coupledPair( 45, true );
    c.lumped.push_back( { SI_LUMPED::KIND::R, c.probes[2], c.probes[3], 90.0, "" } );

    SI_TEST_WAVES w = SiTestSimulate( c );

    std::vector<double> vdiff;
    double              zeroCrossing = std::nan( "" );

    for( size_t i = 0; i < w.t.size(); ++i )
    {
        vdiff.push_back( w.Wave( "bp" )[i] - w.Wave( "bn" )[i] );

        if( i > 0 && std::isnan( zeroCrossing ) && vdiff[i - 1] < 0 && vdiff[i] >= 0 )
        {
            double f = -vdiff[i - 1] / ( vdiff[i] - vdiff[i - 1] );
            zeroCrossing = w.t[i - 1] + f * ( w.t[i] - w.t[i - 1] );
        }
    }

    BOOST_CHECK_LE( *std::max_element( vdiff.begin(), vdiff.end() ), 0.52 );

    for( size_t i = 0; i < w.t.size(); ++i )
    {
        if( w.t[i] >= 0.8 * NS )
            BOOST_CHECK_SMALL( vdiff[i] - 0.5, 0.02 );
    }

    BOOST_CHECK_SMALL( zeroCrossing - 0.6225 * NS, 15e-12 );
}


BOOST_AUTO_TEST_CASE( CoupledPairEvenModeDelay )
{
    SI_CIRCUIT c = coupledPair( 60, false );
    c.lumped.push_back( { SI_LUMPED::KIND::R, c.probes[2], 0, 60.0, "" } );
    c.lumped.push_back( { SI_LUMPED::KIND::R, c.probes[3], 0, 60.0, "" } );

    SI_TEST_WAVES w = SiTestSimulate( c );

    BOOST_CHECK_SMALL( w.At( "bp", 2 * NS ) - 0.50, 0.01 );
    BOOST_CHECK_SMALL( w.FirstCrossing( "bp", 0.25 ) - 0.6625 * NS, 15e-12 );
}

/// A golden netlist written by qa_pcbnew's SiGolden/LineGoldenNetlists
static std::string boardGolden( const std::string& aFile )
{
    std::ifstream in( KI_TEST::GetEeschemaTestDataDir() + "/../pcbnew/si/" + aFile, std::ios::binary );
    BOOST_REQUIRE_MESSAGE( in.is_open(), "no golden " << aFile );

    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}


BOOST_AUTO_TEST_CASE( BoardLineMatchedDoesNotRing )
{
    SI_TEST_WAVES w = SiTestSimulateText( boardGolden( "si_line_50ohm_matched.cir" ), { "R1_1", "R2_1" } );

    const double t1 = w.FirstCrossing( "R2_1", 0.25 );
    BOOST_REQUIRE( std::isfinite( t1 ) );
    BOOST_CHECK_LE( w.Max( "R2_1", 0, w.t.back() ), 0.51 );

    for( size_t i = 0; i < w.t.size(); ++i )
    {
        if( w.t[i] >= t1 + 0.2e-9 )
            BOOST_CHECK_LE( std::abs( w.Wave( "R2_1" )[i] - 0.5 ), 0.01 );

        if( w.t[i] >= 0.8e-9 )
            BOOST_CHECK_LE( std::abs( w.Wave( "R1_1" )[i] - 0.5 ), 0.01 );
    }
}


BOOST_AUTO_TEST_CASE( BoardLineOpenDoubles )
{
    SI_TEST_WAVES w = SiTestSimulateText( boardGolden( "si_line_50ohm_open.cir" ), { "R1_1", "R2_1" } );

    const double t50 = w.FirstCrossing( "R2_1", 0.5 );
    BOOST_REQUIRE( std::isfinite( t50 ) );
    BOOST_CHECK_CLOSE( w.At( "R2_1", t50 + 0.2e-9 ), 1.0, 2.0 );
    BOOST_CHECK_LE( w.Max( "R2_1", 0, w.t.back() ), 1.02 );
}


BOOST_AUTO_TEST_SUITE_END()
