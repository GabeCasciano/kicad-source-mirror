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
 * The 2D field solver against closed-form exact results.
 *
 * Exact references exist for zero-thickness strips (conformal mapping), which are the hardest
 * case for a finite-difference mesh: the field is singular at a knife edge.  The solver
 * converges slowly there (error roughly halves for every fourfold refinement; -0.5 to -1 % at
 * the densities used here) and from below: the box-integration scheme is the linear
 * finite-element one, whose capacitance is an upper bound (Dirichlet principle) when the
 * conductors lie on mesh lines, as these flat strips do, so its impedance is a lower bound.  Real traces have thickness and converge much faster.  Its
 * agreement with a fabricator's field solver on real stackups is in test_stackup_impedance.cpp.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <cmath>

#include <transline_calculations/cross_section_solver.h>
#include <transline_calculations/units.h>


namespace TC = TRANSLINE_CALCULATIONS;

namespace
{

/// K(k) / K(k'), complete elliptic integrals of the first kind, by the AGM
double ellipticRatio( double aK )
{
    auto ellipticK = []( double k )
    {
        double a = 1.0;
        double b = std::sqrt( 1.0 - k * k );

        for( int i = 0; i < 40; ++i )
        {
            const double an = 0.5 * ( a + b );
            b = std::sqrt( a * b );
            a = an;
        }

        return M_PI / ( 2.0 * a );
    };

    return ellipticK( aK ) / ellipticK( std::sqrt( 1.0 - aK * aK ) );
}


/// Zero-thickness strip centred between planes b apart, Cohn 1954:
/// Z0 = ( eta0 / 4 sqrt( er ) ) K( k ) / K( k' ),  k = sech( pi w / 2b )
double cohnStripline( double aWOverB )
{
    return TC::ZF0 / 4.0 * ellipticRatio( 1.0 / std::cosh( M_PI * aWOverB / 2.0 ) );
}


/// Zero-thickness edge-coupled strips centred between planes, Cohn 1955:
/// Z0e,o = ( eta0 / 4 sqrt( er ) ) K( k'e,o ) / K( ke,o ),
/// ke = tanh( pi w / 2b ) tanh( pi ( w + s ) / 2b ), ko = tanh( pi w / 2b ) coth( pi ( w + s ) / 2b )
double cohnCoupledStripline( double aWOverB, double aSOverB, bool aOdd )
{
    const double a = std::tanh( M_PI * aWOverB / 2.0 );
    const double c = std::tanh( M_PI * ( aWOverB + aSOverB ) / 2.0 );
    const double k = aOdd ? a / c : a * c;

    return TC::ZF0 / 4.0 / ellipticRatio( k );
}


/// Zero-thickness microstrip in air, Hammerstad and Jensen 1980 (stated within 0.01 % for
/// w/h <= 1 and 0.03 % for w/h <= 1000)
double hammerstadJensenAir( double aU )
{
    const double f = 6.0 + ( 2.0 * M_PI - 6.0 ) * std::exp( -std::pow( 30.666 / aU, 0.7528 ) );
    return TC::ZF0 / ( 2.0 * M_PI ) * std::log( f / aU + std::sqrt( 1.0 + 4.0 / ( aU * aU ) ) );
}


TRANSLINE_CROSS_SECTION makeStripline( double aB, double aW, double aEpsR = 1.0 )
{
    TRANSLINE_CROSS_SECTION s;
    s.Below = { { 0.5 * aB, aEpsR } };
    s.Above = { { 0.5 * aB, aEpsR } };
    s.PlaneBelow = true;
    s.PlaneAbove = true;
    s.FillEpsilonR = aEpsR;
    s.Thickness = 0.0;
    s.WidthBase = aW;
    s.WidthTop = aW;
    return s;
}


TRANSLINE_CROSS_SECTION makeMicrostrip( double aH, double aW, double aEpsR, double aT )
{
    TRANSLINE_CROSS_SECTION s;
    s.Below = { { aH, aEpsR } };
    s.PlaneBelow = true;
    s.Thickness = aT;
    s.WidthBase = aW;
    s.WidthTop = aW;
    return s;
}

} // namespace


BOOST_AUTO_TEST_SUITE( TranslineFieldSolver )


BOOST_AUTO_TEST_CASE( ZeroThicknessStriplineMatchesCohn )
{
    TRANSLINE_FIELD_SOLVER solver;
    solver.SetMeshDensity( 16 );

    for( double wOverB : { 0.1, 0.5, 1.0, 2.0 } )
    {
        BOOST_TEST_CONTEXT( "w/b = " << wOverB )
        {
            const TRANSLINE_FIELD_RESULT r =
                    solver.Solve( makeStripline( 1e-3, wOverB * 1e-3 ), TRANSLINE_MODE::SINGLE );

            BOOST_REQUIRE( r.Valid );
            BOOST_CHECK_CLOSE( r.Z0, cohnStripline( wOverB ), 1.2 );
            BOOST_CHECK_CLOSE( r.EpsilonEff, 1.0, 1e-6 );
        }
    }
}


BOOST_AUTO_TEST_CASE( ZeroThicknessCoupledStriplineMatchesCohn )
{
    // Four knife edges, with as much width as gap: the slowest case (-1.35 % odd mode at
    // density 16, -0.94 % at 32)
    TRANSLINE_FIELD_SOLVER solver;
    solver.SetMeshDensity( 32 );

    TRANSLINE_CROSS_SECTION s = makeStripline( 1e-3, 0.5e-3 );

    for( double sOverB : { 0.1, 0.5 } )
    {
        BOOST_TEST_CONTEXT( "s/b = " << sOverB )
        {
            s.Gap = sOverB * 1e-3;

            const TRANSLINE_FIELD_RESULT odd = solver.Solve( s, TRANSLINE_MODE::ODD );
            const TRANSLINE_FIELD_RESULT even = solver.Solve( s, TRANSLINE_MODE::EVEN );

            BOOST_REQUIRE( odd.Valid && even.Valid );
            BOOST_CHECK_CLOSE( odd.Z0, cohnCoupledStripline( 0.5, sOverB, true ), 1.2 );
            BOOST_CHECK_CLOSE( even.Z0, cohnCoupledStripline( 0.5, sOverB, false ), 1.2 );
        }
    }
}


// The knife-edge error shrinks as the mesh refines, and stays on the low side
BOOST_AUTO_TEST_CASE( ConvergesFromBelow )
{
    TRANSLINE_CROSS_SECTION s = makeStripline( 1e-3, 0.5e-3 );
    s.Gap = 0.5e-3;

    const double exact = cohnCoupledStripline( 0.5, 0.5, true );
    double       last = 0.0;

    for( double density : { 8.0, 16.0, 32.0 } )
    {
        BOOST_TEST_CONTEXT( "density " << density )
        {
            TRANSLINE_FIELD_SOLVER solver;
            solver.SetMeshDensity( density );

            const TRANSLINE_FIELD_RESULT r = solver.Solve( s, TRANSLINE_MODE::ODD );

            BOOST_REQUIRE( r.Valid );
            BOOST_TEST( r.Z0 > last );
            BOOST_TEST( r.Z0 < exact );
            last = r.Z0;
        }
    }
}


BOOST_AUTO_TEST_CASE( AirMicrostripMatchesHammerstadJensen )
{
    TRANSLINE_FIELD_SOLVER solver;
    solver.SetMeshDensity( 16 );

    for( double u : { 0.5, 1.0, 2.0, 5.0 } )
    {
        BOOST_TEST_CONTEXT( "w/h = " << u )
        {
            const TRANSLINE_FIELD_RESULT r =
                    solver.Solve( makeMicrostrip( 1e-3, u * 1e-3, 1.0, 0.0 ), TRANSLINE_MODE::SINGLE );

            BOOST_REQUIRE( r.Valid );
            BOOST_CHECK_CLOSE( r.Z0, hammerstadJensenAir( u ), 1.2 );
        }
    }
}


// The quasi-static method is exact in a homogeneous dielectric: C = er C0 on the same mesh
BOOST_AUTO_TEST_CASE( HomogeneousDielectricScalesExactly )
{
    TRANSLINE_FIELD_SOLVER solver;

    TRANSLINE_CROSS_SECTION s = makeStripline( 0.4e-3, 0.15e-3, 4.3 );
    s.Thickness = 35e-6;
    s.WidthTop = 0.13e-3;
    s.Above = { { 0.4e-3 / 2.0 - 35e-6, 4.3 } };

    TRANSLINE_CROSS_SECTION air = s;
    air.Below[0].EpsilonR = 1.0;
    air.Above[0].EpsilonR = 1.0;
    air.FillEpsilonR = 1.0;

    const TRANSLINE_FIELD_RESULT r = solver.Solve( s, TRANSLINE_MODE::SINGLE );
    const TRANSLINE_FIELD_RESULT r0 = solver.Solve( air, TRANSLINE_MODE::SINGLE );

    BOOST_REQUIRE( r.Valid && r0.Valid );
    BOOST_CHECK_CLOSE( r.EpsilonEff, 4.3, 1e-6 );
    BOOST_CHECK_CLOSE( r.Z0, r0.Z0 / std::sqrt( 4.3 ), 1e-6 );

    // Z0 = sqrt( L / C )
    BOOST_CHECK_CLOSE( r.Z0, std::sqrt( r.Inductance / r.Capacitance ), 1e-6 );
}


// A trace whose base faces away from its only plane is the same microstrip upside down
BOOST_AUTO_TEST_CASE( PlaneAboveMirrorsPlaneBelow )
{
    TRANSLINE_FIELD_SOLVER solver;

    const TRANSLINE_CROSS_SECTION below = makeMicrostrip( 0.2e-3, 0.3e-3, 4.4, 0.0 );

    TRANSLINE_CROSS_SECTION above = below;
    above.Above = above.Below;
    above.Below.clear();
    above.PlaneAbove = true;
    above.PlaneBelow = false;

    const TRANSLINE_FIELD_RESULT r1 = solver.Solve( below, TRANSLINE_MODE::SINGLE );
    const TRANSLINE_FIELD_RESULT r2 = solver.Solve( above, TRANSLINE_MODE::SINGLE );

    BOOST_REQUIRE( r1.Valid && r2.Valid );
    BOOST_CHECK_CLOSE( r1.Z0, r2.Z0, 0.1 );
    BOOST_CHECK_CLOSE( r1.EpsilonEff, r2.EpsilonEff, 0.1 );
}


BOOST_AUTO_TEST_CASE( PairModesBracketSingleTrace )
{
    TRANSLINE_FIELD_SOLVER solver;

    TRANSLINE_CROSS_SECTION s = makeMicrostrip( 0.2e-3, 0.2e-3, 4.4, 35e-6 );
    s.WidthTop = 0.18e-3;
    s.Gap = 0.15e-3;

    const TRANSLINE_FIELD_RESULT single = solver.Solve( s, TRANSLINE_MODE::SINGLE );
    const TRANSLINE_FIELD_RESULT odd = solver.Solve( s, TRANSLINE_MODE::ODD );
    const TRANSLINE_FIELD_RESULT even = solver.Solve( s, TRANSLINE_MODE::EVEN );

    BOOST_REQUIRE( single.Valid && odd.Valid && even.Valid );
    BOOST_TEST( odd.Z0 < single.Z0 );
    BOOST_TEST( even.Z0 > single.Z0 );

    // Far apart, the traces no longer see each other
    s.Gap = 5e-3;

    const TRANSLINE_FIELD_RESULT farOdd = solver.Solve( s, TRANSLINE_MODE::ODD );
    const TRANSLINE_FIELD_RESULT farEven = solver.Solve( s, TRANSLINE_MODE::EVEN );

    BOOST_REQUIRE( farOdd.Valid && farEven.Valid );
    BOOST_CHECK_CLOSE( farOdd.Z0, single.Z0, 0.5 );
    BOOST_CHECK_CLOSE( farEven.Z0, single.Z0, 0.5 );
}


BOOST_AUTO_TEST_CASE( SolderMaskLowersImpedance )
{
    TRANSLINE_FIELD_SOLVER solver;

    TRANSLINE_CROSS_SECTION bare = makeMicrostrip( 0.1e-3, 0.15e-3, 4.1, 35e-6 );
    bare.WidthTop = 0.137e-3;

    TRANSLINE_CROSS_SECTION thin = bare;
    thin.CoatOverSubstrate = 10e-6;
    thin.CoatOverTrace = 10e-6;
    thin.CoatEpsilonR = 3.8;

    TRANSLINE_CROSS_SECTION thick = thin;
    thick.CoatOverSubstrate = 30e-6;
    thick.CoatOverTrace = 15e-6;

    const TRANSLINE_FIELD_RESULT r0 = solver.Solve( bare, TRANSLINE_MODE::SINGLE );
    const TRANSLINE_FIELD_RESULT r1 = solver.Solve( thin, TRANSLINE_MODE::SINGLE );
    const TRANSLINE_FIELD_RESULT r2 = solver.Solve( thick, TRANSLINE_MODE::SINGLE );

    BOOST_REQUIRE( r0.Valid && r1.Valid && r2.Valid );
    BOOST_TEST( r1.Z0 < r0.Z0 );
    BOOST_TEST( r2.Z0 < r1.Z0 );
    BOOST_TEST( r1.EpsilonEff > r0.EpsilonEff );
    BOOST_TEST( r2.EpsilonEff > r1.EpsilonEff );

    // A coating of permittivity 1 is no coating
    TRANSLINE_CROSS_SECTION airCoat = thick;
    airCoat.CoatEpsilonR = 1.0;

    BOOST_CHECK_CLOSE( solver.Solve( airCoat, TRANSLINE_MODE::SINGLE ).Z0, r0.Z0, 1e-9 );
}


BOOST_AUTO_TEST_CASE( RejectsUnusableCrossSections )
{
    TRANSLINE_FIELD_SOLVER        solver;
    const TRANSLINE_CROSS_SECTION good = makeMicrostrip( 0.2e-3, 0.3e-3, 4.4, 35e-6 );

    BOOST_TEST( solver.Solve( good, TRANSLINE_MODE::SINGLE ).Valid );

    TRANSLINE_CROSS_SECTION s = good;
    s.PlaneBelow = false;
    BOOST_TEST( !solver.Solve( s, TRANSLINE_MODE::SINGLE ).Valid ); // no reference plane

    s = good;
    s.WidthBase = 0.0;
    BOOST_TEST( !solver.Solve( s, TRANSLINE_MODE::SINGLE ).Valid );

    s = good;
    s.WidthTop = -1e-6;
    BOOST_TEST( !solver.Solve( s, TRANSLINE_MODE::SINGLE ).Valid );

    s = good;
    s.Below[0].Thickness = 0.0;
    BOOST_TEST( !solver.Solve( s, TRANSLINE_MODE::SINGLE ).Valid ); // trace on the plane

    s = good;
    s.Below[0].EpsilonR = 0.5;
    BOOST_TEST( !solver.Solve( s, TRANSLINE_MODE::SINGLE ).Valid );

    s = good;
    s.Gap = 0.0;
    BOOST_TEST( !solver.Solve( s, TRANSLINE_MODE::ODD ).Valid ); // a pair needs a gap
}


BOOST_AUTO_TEST_SUITE_END()
