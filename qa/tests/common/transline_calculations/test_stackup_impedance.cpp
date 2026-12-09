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
 * Stackup-driven impedance against JLCPCB's impedance calculator
 * (https://jlcpcb.com/pcb-impedance-calculator).
 *
 * JLCPCB's calculator sends each case to a Polar Si9000 field solver: "CoatedMicrostrip1B" and
 * "DiffEdgeCoupledCoatedMicrostrip1B" for outer layers, "OffsetStripline1B1A" and
 * "DiffOffsetStripline1B1A" for inner layers.  Its inputs are not the dielectric constants on
 * https://jlcpcb.com/impedance: the calculator uses its own (e.g. 4.3 for 3313 prepreg where the
 * page says 4.1), outer 1 oz copper as 1.6 mil, inner 0.5 oz as 0.6 mil, a trapezoidal trace
 * (top = base - 0.5 mil; its user guide still says 0.7 mil) and solder mask of 1.0 mil on the
 * laminate and between traces, 0.6 mil on the trace, er 3.8 (the guide says 1.2 / 0.6 / 1.2).
 * Each stackup below is entered with the values the calculator used for that case, as recorded by
 * the source, and every expected value is a JLCPCB calculator result, never one of ours.
 *
 * Sources (all third-party records of JLCPCB calculator runs; none of the numbers is ours):
 *
 * [APE] JLCPCB calculator, run 2026-10-17, JLC06161H-3313 (JLCPCB's free standard 6-layer
 *       1.6 mm stackup); widths for 50 / 90 / 100 ohm on L1 and L3, calculator Dk 4.3 (3313 and
 *       cores) / 4.2 (2116), mask 1.0 / 0.6 mil, top width = base - 0.5 mil:
 *       https://github.com/shikhakath/APE-SingleBoardComputer/blob/main/docs/research/bom/jlcpcb-stackup-and-cost.md
 *       sections 2.2, 3.1 and 5.
 *
 * [K1]  JLCPCB calculator, raw Si9000 responses, retrieved 2026-09-07, JLC06161H-3313E:
 *       https://github.com/synqing/K1-CORE-VAL-REV2/blob/main/reference/usb-impedance/jlc06161h-3313e-polar-2026-09-07.json
 *       ("help" cases use the user guide's mask 1.2 / 0.6 / 1.2 mil and top = base - 0.7 mil,
 *       "livecoverlay" the live calculator's 1.0 / 0.6 / 1.0 mil and top = base - 0.5 mil).
 *
 * [YS]  JLCPCB calculator, 2026-11-16, JLC061611-3313A, Si9000 inputs and outputs recorded in
 *       https://github.com/yotasage/yotasage.github.io/blob/main/docs/em-sim/facts-cases.md
 *       (cases C39 and C41).
 *
 * JLC04161H-7628 (the default 4-layer stackup) has no recorded calculator results we could
 * find; its cases are written out below with the expected values left as TODO.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <cmath>
#include <limits>
#include <optional>

#include <transline_calculations/stackup_impedance.h>
#include <transline_calculations/units.h>
#include <transline_calculations/units_scales.h>


namespace TC = TRANSLINE_CALCULATIONS;
using namespace STACKUP_IMPEDANCE;

using ITEM = IMPEDANCE_STACKUP_ITEM;

namespace
{

constexpr double MIL = TC::UNIT_MIL;
constexpr double MM = TC::UNIT_MM;


ITEM copper( double aThickness )
{
    return { ITEM::TYPE::COPPER, aThickness };
}


ITEM prepreg( double aThickness, double aEpsR )
{
    return { ITEM::TYPE::DIELECTRIC, aThickness, aEpsR, 0.02, false };
}


ITEM core( double aThickness, double aEpsR )
{
    return { ITEM::TYPE::DIELECTRIC, aThickness, aEpsR, 0.02, true };
}


ITEM mask( double aThickness, double aEpsR = 3.8 )
{
    return { ITEM::TYPE::SOLDERMASK, aThickness, aEpsR, 0.025, false };
}


/// JLC06161H-3313 as JLCPCB's calculator models it [APE]
IMPEDANCE_STACKUP jlc06161h3313()
{
    IMPEDANCE_STACKUP s;
    s.Items = { mask( 1.0 * MIL ),
                copper( 1.6 * MIL ),           // L1
                prepreg( 0.0994 * MM, 4.3 ),   // 3313
                copper( 0.6 * MIL ),           // L2
                core( 0.55 * MM, 4.3 ),
                copper( 0.6 * MIL ),           // L3
                prepreg( 0.1088 * MM, 4.2 ),   // 2116
                copper( 0.6 * MIL ),           // L4
                core( 0.55 * MM, 4.3 ),
                copper( 0.6 * MIL ),           // L5
                prepreg( 0.0994 * MM, 4.3 ),   // 3313
                copper( 1.6 * MIL ),           // L6
                mask( 1.0 * MIL ) };
    s.EtchReduction = 0.5 * MIL;
    s.SolderMaskOverTrace = 0.6 * MIL;
    return s;
}


/// JLC06161H-3313E as JLCPCB's calculator modelled it on 2026-09-07 [K1], with the user guide's
/// mask and etch ("help" cases)
IMPEDANCE_STACKUP jlc06161h3313e()
{
    IMPEDANCE_STACKUP s;
    s.Items = { mask( 1.2 * MIL ),
                copper( 1.6 * MIL ),           // L1
                prepreg( 0.0994 * MM, 4.1 ),   // 3313
                copper( 0.6 * MIL ),           // L2
                core( 0.1 * MM, 4.36 ),
                copper( 0.6 * MIL ),           // L3
                prepreg( 1.1208 * MM, 4.44 ),  // 7628 + 0.7 mm core + 7628, as one Si9000 layer
                copper( 0.6 * MIL ),           // L4
                core( 0.1 * MM, 4.36 ),
                copper( 0.6 * MIL ),           // L5
                prepreg( 0.0994 * MM, 4.1 ),   // 3313
                copper( 1.6 * MIL ),           // L6
                mask( 1.2 * MIL ) };
    s.EtchReduction = 0.7 * MIL;
    s.SolderMaskOverTrace = 0.6 * MIL;
    return s;
}


/// JLC061611-3313A, outer layers as JLCPCB's calculator modelled them on 2026-11-16 [YS]
IMPEDANCE_STACKUP jlc061611h3313a()
{
    IMPEDANCE_STACKUP s;
    s.Items = { mask( 1.0 * MIL ),
                copper( 1.6 * MIL ),          // L1
                prepreg( 0.092 * MM, 4.3 ),   // 3313
                copper( 0.03 * MM ),          // L2
                core( 0.13 * MM, 4.17 ),
                copper( 0.03 * MM ),          // L3
                prepreg( 1.003 * MM, 4.3 ),
                copper( 0.03 * MM ),          // L4
                core( 0.13 * MM, 4.17 ),
                copper( 0.03 * MM ),          // L5
                prepreg( 0.092 * MM, 4.3 ),   // 3313
                copper( 1.6 * MIL ),          // L6
                mask( 1.0 * MIL ) };
    s.EtchReduction = 0.5 * MIL;
    s.SolderMaskOverTrace = 0.6 * MIL;
    return s;
}


/// JLC04161H-7628 (JLCPCB's default 4-layer 1.6 mm stackup), thicknesses and Dk from
/// https://jlcpcb.com/impedance, copper and mask as in the calculator's current model.
/// The calculator's own Dk for 7628 and the core are not known yet (see the TODO cases).
IMPEDANCE_STACKUP jlc04161h7628()
{
    IMPEDANCE_STACKUP s;
    s.Items = { mask( 1.0 * MIL ),
                copper( 1.6 * MIL ),           // L1
                prepreg( 0.2104 * MM, 4.4 ),   // 7628
                copper( 0.6 * MIL ),           // L2
                core( 1.065 * MM, 4.6 ),
                copper( 0.6 * MIL ),           // L3
                prepreg( 0.2104 * MM, 4.4 ),   // 7628
                copper( 1.6 * MIL ),           // L4
                mask( 1.0 * MIL ) };
    s.EtchReduction = 0.5 * MIL;
    s.SolderMaskOverTrace = 0.6 * MIL;
    return s;
}


IMPEDANCE_LINE line( int aSignal, int aTopRef, int aBottomRef, double aWidth, double aGap = 0.0 )
{
    IMPEDANCE_LINE l;
    l.SignalLayer = aSignal;
    l.TopReference = aTopRef;
    l.BottomReference = aBottomRef;
    l.Width = aWidth;
    l.Gap = aGap;
    return l;
}


/// One JLCPCB calculator result: the impedance the calculator gives for this width and gap
struct JLC_CASE
{
    const char* Name;
    int         Signal;
    int         TopRef;
    int         BottomRef;
    double      WidthMil;
    double      GapMil;    ///< 0: single trace
    double      Impedance; ///< Z0, or Zdiff for a pair
};


double impedanceOf( const IMPEDANCE_RESULT& aResult, bool aPair )
{
    return aPair ? aResult.Zdiff : aResult.Z0;
}


void checkCases( const IMPEDANCE_STACKUP& aStackup, const std::vector<JLC_CASE>& aCases )
{
    for( const JLC_CASE& c : aCases )
    {
        BOOST_TEST_CONTEXT( c.Name )
        {
            const bool             pair = c.GapMil > 0.0;
            const IMPEDANCE_LINE   l = line( c.Signal, c.TopRef, c.BottomRef, c.WidthMil * MIL,
                                             c.GapMil * MIL );
            const IMPEDANCE_RESULT r = Analyse( aStackup, l );

            BOOST_REQUIRE( r.Valid );
            BOOST_TEST_MESSAGE( c.Name << ": " << impedanceOf( r, pair ) << " ohm, JLCPCB "
                                       << c.Impedance << " ohm ("
                                       << 100.0 * ( impedanceOf( r, pair ) / c.Impedance - 1.0 )
                                       << " %)" );
            BOOST_CHECK_CLOSE( impedanceOf( r, pair ), c.Impedance, 2.0 );
        }
    }
}

} // namespace


BOOST_AUTO_TEST_SUITE( StackupImpedance )


BOOST_AUTO_TEST_CASE( OuterLayerIsCoatedMicrostrip )
{
    const IMPEDANCE_STACKUP stackup = jlc06161h3313();
    const auto              cs = BuildCrossSection( stackup, line( 0, -1, 1, 6.0 * MIL ) );

    BOOST_REQUIRE( cs.has_value() );
    BOOST_TEST( cs->PlaneBelow );
    BOOST_TEST( !cs->PlaneAbove );
    BOOST_TEST( cs->Above.empty() );
    BOOST_REQUIRE_EQUAL( cs->Below.size(), 1u );
    BOOST_CHECK_CLOSE( cs->Below[0].Thickness, 0.0994 * MM, 1e-9 );
    BOOST_CHECK_CLOSE( cs->Below[0].EpsilonR, 4.3, 1e-9 );
    BOOST_CHECK_CLOSE( cs->Thickness, 1.6 * MIL, 1e-9 );
    BOOST_CHECK_CLOSE( cs->WidthBase, 6.0 * MIL, 1e-9 );
    BOOST_CHECK_CLOSE( cs->WidthTop, 5.5 * MIL, 1e-9 );
    BOOST_CHECK_CLOSE( cs->FillEpsilonR, 1.0, 1e-9 );
    BOOST_CHECK_CLOSE( cs->CoatOverSubstrate, 1.0 * MIL, 1e-9 );
    BOOST_CHECK_CLOSE( cs->CoatOverTrace, 0.6 * MIL, 1e-9 );
    BOOST_CHECK_CLOSE( cs->CoatBetweenTraces, 1.0 * MIL, 1e-9 );
    BOOST_CHECK_CLOSE( cs->CoatEpsilonR, 3.8, 1e-9 );
}


BOOST_AUTO_TEST_CASE( BottomLayerIsMirrored )
{
    const IMPEDANCE_STACKUP stackup = jlc06161h3313();
    const auto              top = BuildCrossSection( stackup, line( 0, -1, 1, 6.0 * MIL ) );
    const auto              bottom = BuildCrossSection( stackup, line( 5, 4, -1, 6.0 * MIL ) );

    BOOST_REQUIRE( top.has_value() && bottom.has_value() );
    BOOST_TEST( bottom->PlaneBelow );
    BOOST_TEST( !bottom->PlaneAbove );
    BOOST_REQUIRE_EQUAL( bottom->Below.size(), 1u );
    BOOST_CHECK_CLOSE( bottom->Below[0].Thickness, top->Below[0].Thickness, 1e-9 );
    BOOST_CHECK_CLOSE( bottom->CoatOverSubstrate, top->CoatOverSubstrate, 1e-9 );

    const IMPEDANCE_RESULT rTop = Analyse( stackup, line( 0, -1, 1, 6.0 * MIL ) );
    const IMPEDANCE_RESULT rBottom = Analyse( stackup, line( 5, 4, -1, 6.0 * MIL ) );

    BOOST_REQUIRE( rTop.Valid && rBottom.Valid );
    BOOST_CHECK_CLOSE( rTop.Z0, rBottom.Z0, 1e-9 );
}


// JLC06161H-3313's L3 is etched on the L2-L3 core and the 2116 prepreg is pressed around it
BOOST_AUTO_TEST_CASE( InnerLayerSitsOnItsCore )
{
    const IMPEDANCE_STACKUP stackup = jlc06161h3313();
    const auto              cs = BuildCrossSection( stackup, line( 2, 1, 3, 5.0 * MIL ) );

    BOOST_REQUIRE( cs.has_value() );
    BOOST_TEST( cs->PlaneBelow );
    BOOST_TEST( cs->PlaneAbove );
    BOOST_REQUIRE_EQUAL( cs->Below.size(), 1u );
    BOOST_REQUIRE_EQUAL( cs->Above.size(), 1u );
    BOOST_CHECK_CLOSE( cs->Below[0].Thickness, 0.55 * MM, 1e-9 ); // the core, under the base
    BOOST_CHECK_CLOSE( cs->Below[0].EpsilonR, 4.3, 1e-9 );
    BOOST_CHECK_CLOSE( cs->Above[0].Thickness, 0.1088 * MM, 1e-9 );
    BOOST_CHECK_CLOSE( cs->Above[0].EpsilonR, 4.2, 1e-9 );
    BOOST_CHECK_CLOSE( cs->FillEpsilonR, 4.2, 1e-9 );
    BOOST_CHECK_CLOSE( cs->Thickness, 0.6 * MIL, 1e-9 );
    BOOST_CHECK_CLOSE( cs->WidthTop, 4.5 * MIL, 1e-9 );
}


// Without a plane on one side, the field sees everything out to the board surface and air
BOOST_AUTO_TEST_CASE( OneSidedInnerLayerReachesTheSurface )
{
    const IMPEDANCE_STACKUP stackup = jlc04161h7628();

    // L2 referenced to L1 only: L3 is not a plane, the stack goes on through L3 and L4 to the mask
    const auto cs = BuildCrossSection( stackup, line( 1, 0, -1, 8.0 * MIL ) );

    BOOST_REQUIRE( cs.has_value() );
    BOOST_TEST( cs->PlaneAbove );
    BOOST_TEST( !cs->PlaneBelow );

    double below = 0.0;

    for( const TRANSLINE_CROSS_SECTION::DIELECTRIC& d : cs->Below )
        below += d.Thickness;

    BOOST_CHECK_CLOSE( below, 1.065 * MM + 0.6 * MIL + 0.2104 * MM + 1.6 * MIL + 1.0 * MIL, 1e-9 );
    BOOST_TEST( Analyse( stackup, line( 1, 0, -1, 8.0 * MIL ) ).Valid );
}


BOOST_AUTO_TEST_CASE( BareOuterLayerHasNoCoating )
{
    IMPEDANCE_STACKUP stackup = jlc06161h3313();
    stackup.Items.erase( stackup.Items.begin() );

    const auto cs = BuildCrossSection( stackup, line( 0, -1, 1, 6.0 * MIL ) );

    BOOST_REQUIRE( cs.has_value() );
    BOOST_CHECK_EQUAL( cs->CoatOverSubstrate, 0.0 );
    BOOST_CHECK_EQUAL( cs->CoatOverTrace, 0.0 );

    // The mask lowers the impedance
    BOOST_TEST( Analyse( stackup, line( 0, -1, 1, 6.0 * MIL ) ).Z0
                > Analyse( jlc06161h3313(), line( 0, -1, 1, 6.0 * MIL ) ).Z0 );
}


BOOST_AUTO_TEST_CASE( RejectsUnusableLines )
{
    const IMPEDANCE_STACKUP stackup = jlc06161h3313();

    BOOST_TEST( !BuildCrossSection( stackup, line( 6, 5, -1, 6.0 * MIL ) ) );  // no such layer
    BOOST_TEST( !BuildCrossSection( stackup, line( -1, -1, 0, 6.0 * MIL ) ) );
    BOOST_TEST( !BuildCrossSection( stackup, line( 2, -1, -1, 6.0 * MIL ) ) ); // no reference
    BOOST_TEST( !BuildCrossSection( stackup, line( 2, 2, 3, 6.0 * MIL ) ) );   // itself
    BOOST_TEST( !BuildCrossSection( stackup, line( 2, 3, -1, 6.0 * MIL ) ) );  // "top" below it
    BOOST_TEST( !BuildCrossSection( stackup, line( 2, -1, 1, 6.0 * MIL ) ) );  // "bottom" above it
    BOOST_TEST( !BuildCrossSection( stackup, line( 0, -1, 1, 0.0 ) ) );        // no width
    BOOST_TEST( !BuildCrossSection( stackup, line( 0, -1, 1, 0.4 * MIL ) ) );  // etched away

    // Nothing between the trace and the next copper layer, plane or not
    IMPEDANCE_STACKUP shorted = stackup;
    shorted.Items[4].Thickness = 0.0; // the core between L2 and L3
    BOOST_TEST( !BuildCrossSection( shorted, line( 2, 1, 3, 6.0 * MIL ) ) );
    BOOST_TEST( !BuildCrossSection( shorted, line( 2, -1, 3, 6.0 * MIL ) ) );

    BOOST_TEST( !Analyse( stackup, line( 2, -1, -1, 6.0 * MIL ) ).Valid );
    BOOST_TEST( !SolveWidth( stackup, line( 2, -1, -1, 0.0 ), 50.0 ) );

    // No width makes a 500 ohm single trace on this stackup
    BOOST_TEST( !SolveWidth( stackup, line( 0, -1, 1, 0.0 ), 500.0 ) );
}


// A pair's even mode has more of its field in the dielectric than its odd mode
BOOST_AUTO_TEST_CASE( EvenModeOfPair )
{
    const IMPEDANCE_RESULT r = Analyse( jlc06161h3313(), line( 0, -1, 1, 5.34 * MIL, 6.0 * MIL ) );

    BOOST_REQUIRE( r.Valid );
    BOOST_TEST( r.EpsilonEffEven > r.EpsilonEff );
    BOOST_CHECK_CLOSE( r.PropagationDelayEven, std::sqrt( r.EpsilonEffEven ) / TC::C0, 1e-9 );
}


BOOST_AUTO_TEST_CASE( EvenModeOfSingle )
{
    const IMPEDANCE_RESULT r = Analyse( jlc06161h3313(), line( 0, -1, 1, 5.94 * MIL ) );

    BOOST_REQUIRE( r.Valid );
    BOOST_TEST( r.EpsilonEffEven == r.EpsilonEff );
    BOOST_TEST( r.PropagationDelayEven == r.PropagationDelay );
}


// In a homogeneous dielectric both modes travel at the speed of light in that dielectric
BOOST_AUTO_TEST_CASE( HomogeneousStriplineModesAgree )
{
    IMPEDANCE_STACKUP stackup = jlc06161h3313();

    for( ITEM& item : stackup.Items )
    {
        if( item.Type == ITEM::TYPE::DIELECTRIC )
            item.EpsilonR = 4.0;
    }

    const IMPEDANCE_RESULT r = Analyse( stackup, line( 2, 1, 3, 5.03 * MIL, 6.0 * MIL ) );

    BOOST_REQUIRE( r.Valid );
    BOOST_CHECK_CLOSE( r.EpsilonEff, 4.0, 1.0 );
    BOOST_CHECK_CLOSE( r.EpsilonEffEven, 4.0, 1.0 );
}


// The gap that gives a pair of JLCPCB's width its Zdiff is JLCPCB's gap
BOOST_AUTO_TEST_CASE( SolveGapRoundTrip )
{
    const IMPEDANCE_STACKUP stackup = jlc06161h3313();

    struct CASE
    {
        const char* Name;
        int         Signal;
        int         TopRef;
        int         BottomRef;
        double      WidthMil;
    };

    for( const CASE& c : { CASE{ "L1", 0, -1, 1, 5.34 }, CASE{ "L3", 2, 1, 3, 5.03 } } )
    {
        BOOST_TEST_CONTEXT( c.Name )
        {
            const IMPEDANCE_LINE        l = line( c.Signal, c.TopRef, c.BottomRef, c.WidthMil * MIL );
            const std::optional<double> g = SolveGap( stackup, l, 90.0 );

            BOOST_REQUIRE( g.has_value() );
            BOOST_TEST_MESSAGE( c.Name << ": gap " << *g / MIL << " mil, JLCPCB 6.0 mil" );
            BOOST_CHECK_CLOSE( *g, 6.0 * MIL, 10.0 );

            IMPEDANCE_LINE solved = l;
            solved.Gap = *g;
            BOOST_CHECK_CLOSE( Analyse( stackup, solved ).Zdiff, 90.0, 0.1 );
        }
    }
}


BOOST_AUTO_TEST_CASE( SolveGapUnreachable )
{
    const IMPEDANCE_STACKUP stackup = jlc06161h3313();
    const IMPEDANCE_LINE    l = line( 0, -1, 1, 5.34 * MIL );

    // Above twice the single-trace Z0: no gap is wide enough
    BOOST_TEST( !SolveGap( stackup, l, 200.0 ) );
    BOOST_TEST( !SolveGap( stackup, l, 0.0 ) );
    BOOST_TEST( !SolveGap( stackup, l, std::numeric_limits<double>::quiet_NaN() ) );
}


// [APE] JLC06161H-3313, JLCPCB calculator 2026-10-17: the widths it gives for each target
BOOST_AUTO_TEST_CASE( JLC06161H_3313 )
{
    // clang-format off
    checkCases( jlc06161h3313(), {
        { "L1 50 ohm",        0, -1, 1, 5.94, 0.0,  50.0 },
        { "L6 50 ohm",        5,  4, -1, 5.94, 0.0, 50.0 },
        { "L3 50 ohm",        2,  1, 3, 5.59, 0.0,  50.0 },
        { "L1 90 ohm S6",     0, -1, 1, 5.34, 6.0,  90.0 },
        { "L3 90 ohm S6",     2,  1, 3, 5.03, 6.0,  90.0 },
        { "L1 100 ohm S8",    0, -1, 1, 4.69, 8.0, 100.0 },
        { "L3 100 ohm S8",    2,  1, 3, 4.33, 8.0, 100.0 },
        { "L1 90 ohm S5",     0, -1, 1, 4.86, 5.0,  90.0 },
        { "L3 90 ohm S5",     2,  1, 3, 4.61, 5.0,  90.0 },
        { "L1 90 ohm S7",     0, -1, 1, 5.77, 7.0,  90.0 },
        { "L3 90 ohm S7",     2,  1, 3, 5.31, 7.0,  90.0 },
        { "L1 100 ohm S5",    0, -1, 1, 3.68, 5.0, 100.0 },
        { "L3 100 ohm S5",    2,  1, 3, 3.48, 5.0, 100.0 },
        { "L1 100 ohm S7",    0, -1, 1, 4.44, 7.0, 100.0 },
        { "L3 100 ohm S7",    2,  1, 3, 4.19, 7.0, 100.0 },
    } );
    // clang-format on
}


// [APE] The inverse: the width we solve for each target is JLCPCB's width
BOOST_AUTO_TEST_CASE( JLC06161H_3313_SolveWidth )
{
    const IMPEDANCE_STACKUP stackup = jlc06161h3313();

    // clang-format off
    const std::vector<JLC_CASE> cases = {
        { "L1 50 ohm",     0, -1, 1, 5.94, 0.0,  50.0 },
        { "L3 50 ohm",     2,  1, 3, 5.59, 0.0,  50.0 },
        { "L1 90 ohm S6",  0, -1, 1, 5.34, 6.0,  90.0 },
        { "L3 90 ohm S6",  2,  1, 3, 5.03, 6.0,  90.0 },
        { "L1 100 ohm S8", 0, -1, 1, 4.69, 8.0, 100.0 },
        { "L3 100 ohm S8", 2,  1, 3, 4.33, 8.0, 100.0 },
    };
    // clang-format on

    for( const JLC_CASE& c : cases )
    {
        BOOST_TEST_CONTEXT( c.Name )
        {
            const IMPEDANCE_LINE        l = line( c.Signal, c.TopRef, c.BottomRef, 0.0, c.GapMil * MIL );
            const std::optional<double> w = SolveWidth( stackup, l, c.Impedance );

            BOOST_REQUIRE( w.has_value() );
            BOOST_TEST_MESSAGE( c.Name << ": " << *w / MIL << " mil, JLCPCB " << c.WidthMil
                                       << " mil" );

            // A 2 % impedance error is about 3 to 4 % of width on these lines
            BOOST_CHECK_CLOSE( *w, c.WidthMil * MIL, 4.0 );

            // And the solved width gives the target
            IMPEDANCE_LINE solved = l;
            solved.Width = *w;
            BOOST_CHECK_CLOSE( impedanceOf( Analyse( stackup, solved ), c.GapMil > 0.0 ), c.Impedance,
                               0.1 );
        }
    }
}


// [K1] JLC06161H-3313E, raw Si9000 results from JLCPCB's calculator, 2026-09-07
BOOST_AUTO_TEST_CASE( JLC06161H_3313E )
{
    const IMPEDANCE_STACKUP help = jlc06161h3313e();

    // clang-format off
    checkCases( help, {
        { "se50_help_W6.16",        0, -1, 1, 6.16, 0.0, 50.0019760332 },
        { "outer90_help_W5.10_S5",  0, -1, 1, 5.10, 5.0, 90.002990443 },
        { "outer90_help_W5.00_S5",  0, -1, 1, 5.00, 5.0, 90.701 },
        { "outer90_help_W5.20_S5",  0, -1, 1, 5.20, 5.0, 89.3176 },
        { "outer90_help_W6.20_S8",  0, -1, 1, 6.20, 8.0, 90.1814 },
    } );
    // clang-format on

    // The live calculator's mask and etch
    IMPEDANCE_STACKUP live = help;
    live.Items.front().Thickness = 1.0 * MIL;
    live.Items.back().Thickness = 1.0 * MIL;
    live.EtchReduction = 0.5 * MIL;

    checkCases( live, { { "outer90_livecoverlay_W5.10_S5", 0, -1, 1, 5.10, 5.0, 90.101 } } );

    // Inner L3 (DiffOffsetStripline1B1A, H1 3.937 mil er 4.36, H2 44.126 mil er 4.44, T 0.6 mil);
    // the source doesn't record W2, the live etch is assumed
    checkCases( live, { { "innerL3_3313table_W4.67_S5.5", 2, 1, 3, 4.67, 5.5, 88.0476 } } );

    // Delay and effective permittivity of the odd mode: dErEff 3.00265552475,
    // dDelay 5780.05527813 ps/m
    const IMPEDANCE_RESULT r = Analyse( help, line( 0, -1, 1, 5.10 * MIL, 5.0 * MIL ) );

    BOOST_REQUIRE( r.Valid );
    BOOST_CHECK_CLOSE( r.EpsilonEff, 3.00265552475, 2.0 );
    BOOST_CHECK_CLOSE( r.PropagationDelay * 1e12, 5780.05527813, 1.0 );
}


// [YS] JLC061611-3313A, JLCPCB calculator 2026-11-16 (Si9000 "Coated Microstrip 1B" and
// "Diff Edge-Coupled Coated Microstrip 1B")
BOOST_AUTO_TEST_CASE( JLC061611_3313A )
{
    // clang-format off
    checkCases( jlc061611h3313a(), {
        { "C39 L1 50 ohm",   0, -1, 1, 5.421875, 0.0, 49.958 },
        { "C41 L1 100 ohm",  0, -1, 1, 4.35625,  8.0, 99.951 },
    } );
    // clang-format on
}


/**
 * JLC04161H-7628, JLCPCB's default 4-layer stackup.  TODO: expected widths from
 * https://jlcpcb.com/pcb-impedance-calculator (4 layers, 1.6 mm, outer 1 oz, inner 0.5 oz,
 * JLC04161H-7628), one run per case; also note the H1 / Er1 / W2 / C1 / C2 / C3 values the
 * calculator shows, and correct jlc04161h7628() if they differ.  Until then this only checks
 * that every case can be computed, and prints our widths.
 */
BOOST_AUTO_TEST_CASE( JLC04161H_7628 )
{
    const IMPEDANCE_STACKUP stackup = jlc04161h7628();
    const double            TODO = std::numeric_limits<double>::quiet_NaN();

    struct TARGET
    {
        const char* Name;
        int         Signal;
        int         TopRef;
        int         BottomRef;
        double      GapMil;
        double      Impedance;
        double      JlcWidthMil; ///< TODO: from JLCPCB's calculator
    };

    // clang-format off
    const std::vector<TARGET> targets = {
        { "L1 50 ohm (ref L2)",            0, -1, 1, 0.0,  50.0, TODO },
        { "L2 50 ohm (refs L1, L3)",       1,  0, 2, 0.0,  50.0, TODO },
        { "L1 90 ohm S5 (ref L2)",         0, -1, 1, 5.0,  90.0, TODO },
        { "L2 90 ohm S5 (refs L1, L3)",    1,  0, 2, 5.0,  90.0, TODO },
        { "L1 100 ohm S5 (ref L2)",        0, -1, 1, 5.0, 100.0, TODO },
        { "L2 100 ohm S5 (refs L1, L3)",   1,  0, 2, 5.0, 100.0, TODO },
    };
    // clang-format on

    for( const TARGET& t : targets )
    {
        BOOST_TEST_CONTEXT( t.Name )
        {
            const IMPEDANCE_LINE        l = line( t.Signal, t.TopRef, t.BottomRef, 0.0, t.GapMil * MIL );
            const std::optional<double> w = SolveWidth( stackup, l, t.Impedance );

            BOOST_REQUIRE( w.has_value() );
            BOOST_TEST_MESSAGE( "JLC04161H-7628 " << t.Name << ": width " << *w / MIL << " mil" );

            if( std::isnan( t.JlcWidthMil ) )
                continue;

            IMPEDANCE_LINE atJlc = l;
            atJlc.Width = t.JlcWidthMil * MIL;
            BOOST_CHECK_CLOSE( impedanceOf( Analyse( stackup, atJlc ), t.GapMil > 0.0 ), t.Impedance,
                               2.0 );
        }
    }
}


BOOST_AUTO_TEST_SUITE_END()
