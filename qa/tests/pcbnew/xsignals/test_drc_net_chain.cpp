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

/**
 * kicad-custom xSignals: chain rules in DRC (net_chain_length on the chain total, stub_length).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include "xsignals_test_board.h"

#include <drc/drc_item.h>
#include <footprint.h>
#include <pcb_track.h>


namespace
{
void AddL2( XSIGNALS_BOARD& aBoard )
{
    aBoard.AddSeriesLine( { wxS( "L2" ), wxS( "L2_B" ), wxS( "L2_C" ) }, 0, { 10, 31 }, 62 );
}


std::string LengthRule( const std::string& aCondition, const std::string& aMin, const std::string& aMax = "70mm" )
{
    return "(version 1)\n(rule \"len\" (condition \"" + aCondition + "\")\n"
           "  (constraint net_chain_length (min " + aMin + ") (max " + aMax + ")))\n";
}


void AddStub( XSIGNALS_BOARD& aBoard )
{
    aBoard.Track( 20, 0, 20, 5, wxS( "L2_B" ) );
    aBoard.Part( wxS( "R9" ), { { 20, 5, wxS( "L2_B" ) }, { 21, 5, wxS( "+3V3" ) } } );
    aBoard.Part( wxS( "U5" ), { { 30, 10, wxS( "+3V3" ), wxS( "power_in" ) },
                                { 31, 10, wxS( "GND" ), wxS( "power_in" ) },
                                { 32, 10, wxS( "U5_X" ) } } );
}


void AddNoEndsBranch( XSIGNALS_BOARD& aBoard )
{
    aBoard.Track( 25, 0, 25, 3, wxS( "L2_B" ) );
    aBoard.Part( wxS( "U3" ), { { 25, 3, wxS( "L2_B" ) }, { 26, 3, wxS( "U3_X" ) }, { 27, 3, wxS( "U3_Y" ) } } );
}


const std::string STUB_RULE_4 = "(version 1)\n(rule \"stub\" (condition \"A.inNetChain('L2')\")\n"
                                "  (constraint stub_length (max 4mm)))\n";
const std::string STUB_RULE_5 = "(version 1)\n(rule \"stub\" (condition \"A.inNetChain('L2')\")\n"
                                "  (constraint stub_length (max 5mm)))\n";
const std::string HAS_CHAIN_RULE = "(version 1)\n(rule \"has\" (condition \"A.hasNetChain()\")\n"
                                   "  (constraint track_width (min 5mm)))\n";
} // namespace


BOOST_FIXTURE_TEST_SUITE( DRCNetChain, XSIGNALS_BOARD )


// kicad-custom: the L2 total is 62.0 mm / 372 ps (pad entries measured from the pad centre, Task 5
// ruling), so the plan's 60.6 / 60.4 mm and 364 / 362 ps thresholds move to 62.1 / 61.9 mm and
// 373 / 371 ps.
BOOST_AUTO_TEST_CASE( ChainLengthOnTotal )
{
    AddL2( *this );
    SetMode( XSIGNALS_MODE::AUTO );

    BOOST_CHECK_EQUAL( RunDrc( LengthRule( "A.inNetChain('L2')", "62.1mm" ), DRCE_LENGTH_OUT_OF_RANGE ).size(), 1u );
    BOOST_CHECK_EQUAL( RunDrc( LengthRule( "A.inNetChain('L2')", "61.9mm" ), DRCE_LENGTH_OUT_OF_RANGE ).size(), 0u );

    SetTimeDomainProfile( 6.0, 7.0 );

    BOOST_CHECK_EQUAL( RunDrc( LengthRule( "A.inNetChain('L2')", "373ps", "1000ps" ), DRCE_LENGTH_OUT_OF_RANGE ).size(),
                       1u );
    BOOST_CHECK_EQUAL( RunDrc( LengthRule( "A.inNetChain('L2')", "371ps", "1000ps" ), DRCE_LENGTH_OUT_OF_RANGE ).size(),
                       0u );
}


BOOST_AUTO_TEST_CASE( ChainLengthIgnoresWhichNetsMatched )
{
    AddL2( *this );
    SetMode( XSIGNALS_MODE::AUTO );

    std::vector<DRC_ITEM> items = RunDrc( LengthRule( "A.NetName == 'L2'", "62.1mm" ), DRCE_LENGTH_OUT_OF_RANGE );

    BOOST_REQUIRE_EQUAL( items.size(), 1u );
    BOOST_CHECK_MESSAGE( items.front().GetErrorMessage( false ).Contains( wxS( "62.0" ) ),
                         items.front().GetErrorMessage( false ) );
    BOOST_CHECK_MESSAGE( items.front().GetErrorMessage( false ).Contains( wxS( "net chain 'L2'" ) ),
                         items.front().GetErrorMessage( false ) );
}


BOOST_AUTO_TEST_CASE( ChainLengthWithoutEndsIsTheWholeChain )
{
    // Three end pads: no trunk, so the total is every member net plus the bridges (65.0 mm),
    // even when the rule only matched the first net (10 mm of copper).
    AddL2( *this );
    AddNoEndsBranch( *this );
    SetMode( XSIGNALS_MODE::AUTO );

    BOOST_CHECK_EQUAL( RunDrc( LengthRule( "A.NetName == 'L2'", "64.9mm" ), DRCE_LENGTH_OUT_OF_RANGE ).size(), 0u );
    BOOST_CHECK_EQUAL( RunDrc( LengthRule( "A.NetName == 'L2'", "65.1mm" ), DRCE_LENGTH_OUT_OF_RANGE ).size(), 1u );
}


BOOST_AUTO_TEST_CASE( StubLength )
{
    AddL2( *this );
    AddStub( *this );
    SetMode( XSIGNALS_MODE::AUTO );

    // kicad-custom: the stub is 5.0 mm (not 4.75; Task 5 ruling); 5 mm is still not over 5 mm.
    BOOST_CHECK_EQUAL( RunDrc( STUB_RULE_4, DRCE_NET_CHAIN_STUB_TOO_LONG ).size(), 1u );
    BOOST_CHECK_EQUAL( RunDrc( STUB_RULE_5, DRCE_NET_CHAIN_STUB_TOO_LONG ).size(), 0u );
}


BOOST_AUTO_TEST_CASE( StubLengthNeedsEnds )
{
    // Without ends there is no trunk to branch from: no member net is reported as a stub.
    AddL2( *this );
    AddNoEndsBranch( *this );
    SetMode( XSIGNALS_MODE::AUTO );

    BOOST_CHECK_EQUAL( RunDrc( STUB_RULE_4, DRCE_NET_CHAIN_STUB_TOO_LONG ).size(), 0u );
}


BOOST_AUTO_TEST_CASE( ModeOffChainRulesMatchNothing )
{
    AddL2( *this );
    AddStub( *this );

    BOOST_CHECK_EQUAL( RunDrc( LengthRule( "A.inNetChain('L2')", "62.1mm" ), DRCE_LENGTH_OUT_OF_RANGE ).size(), 0u );
    BOOST_CHECK_EQUAL( RunDrc( LengthRule( "A.NetName == 'L2'", "62.1mm" ), DRCE_LENGTH_OUT_OF_RANGE ).size(), 0u );
    BOOST_CHECK_EQUAL( RunDrc( STUB_RULE_4, DRCE_NET_CHAIN_STUB_TOO_LONG ).size(), 0u );
    BOOST_CHECK_EQUAL( RunDrc( HAS_CHAIN_RULE, DRCE_TRACK_WIDTH ).size(), 0u );

    // The same rule flags chain tracks once chains exist (so the check above is not vacuous).
    SetMode( XSIGNALS_MODE::AUTO );
    BOOST_CHECK_GT( RunDrc( HAS_CHAIN_RULE, DRCE_TRACK_WIDTH ).size(), 0u );
}


BOOST_AUTO_TEST_SUITE_END()
