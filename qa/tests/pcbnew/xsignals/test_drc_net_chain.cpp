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
 * kicad-custom xSignals: chain rules in DRC (net_chain_length on the chain total, stub_length,
 * net_chain_skew).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include "xsignals_test_board.h"

#include <board.h>
#include <drc/drc_item.h>
#include <footprint.h>
#include <lib_id.h>
#include <pcb_track.h>
#include <xsignals/net_chain_totals.h>

#include <wx/filename.h>
#include <wx/utils.h>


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


std::string SkewRule( const std::string& aCondition, const std::string& aConstraint )
{
    return "(version 1)\n(rule \"skew\" (condition \"" + aCondition + "\")\n  (constraint " + aConstraint
           + "))\n";
}


/// CH0…CH3: parts at 10 and 31; every chain ends at 62 except CH2 (61), so CH2 is 1 mm short.
void AddMatchedGroup( XSIGNALS_BOARD& aBoard )
{
    for( int i = 0; i < 4; ++i )
    {
        wxString n = wxString::Format( wxS( "CH%d" ), i );
        aBoard.AddSeriesLine( { n, n + wxS( "_B" ), n + wxS( "_C" ) }, 2.0 * i, { 10, 31 }, i == 2 ? 61 : 62 );
    }
}


/**
 * A DDR byte lane: DQ0…DQ7 and DM0 (nets DQi / DQi_R) at y = 0, 2, …, 16 with one series
 * resistor at x = 5 + 3i, ending at 40 except DQ5 (39.2); DQS0_P / DQS0_N are plain nets at
 * y = 18, 19 ending at 40.  With @a aArrays, DQ0–DQ3 go through RN1 and DQ4–DQ7 through RN2
 * (R_Array_Convex_4x0402: element k is pads k and 9 − k), DM0 through a 2-pad resistor.
 */
void AddByteLane( XSIGNALS_BOARD& aBoard, bool aArrays )
{
    auto laneName = []( int i )
    {
        return i < 8 ? wxString::Format( wxS( "DQ%d" ), i ) : wxString( wxS( "DM0" ) );
    };

    for( int i = 0; i < 9; ++i )
    {
        wxString n = laneName( i );
        double   y = 2.0 * i;
        double   x = 5.0 + 3.0 * i;
        double   end = i == 5 ? 39.2 : 40.0;

        if( !aArrays || i == 8 )
        {
            aBoard.AddSeriesLine( { n, n + wxS( "_R" ) }, y, { x }, end );
            continue;
        }

        aBoard.EndPad( wxS( "U1" ), 0.0, y, n );
        aBoard.Track( 0.0, y, x, y, n );
        aBoard.Track( x + 1.0, y, end, y, n + wxS( "_R" ) );
        aBoard.EndPad( wxS( "U2" ), end, y, n + wxS( "_R" ) );
    }

    if( aArrays )
    {
        for( int first : { 0, 4 } )
        {
            std::vector<XSIGNALS_BOARD::PAD_SPEC> pads;

            for( int k = 0; k < 4; ++k )      // pads 1…4
                pads.push_back( { 5.0 + 3.0 * ( first + k ), 2.0 * ( first + k ), laneName( first + k ) } );

            for( int k = 3; k >= 0; --k )     // pads 5…8: pad 9 − (k + 1) pairs with pad k + 1
                pads.push_back( { 6.0 + 3.0 * ( first + k ), 2.0 * ( first + k ), laneName( first + k ) + wxS( "_R" ) } );

            FOOTPRINT* rn = aBoard.Part( first == 0 ? wxS( "RN1" ) : wxS( "RN2" ), pads );
            rn->SetFPID( LIB_ID( wxS( "Resistor_SMD" ), wxS( "R_Array_Convex_4x0402" ) ) );
        }
    }

    aBoard.AddSeriesLine( { wxS( "DQS0_P" ) }, 18, {}, 40 );
    aBoard.AddSeriesLine( { wxS( "DQS0_N" ) }, 19, {}, 40 );
}


const std::string LANE_CONDITION = "A.inNetChain('DQ*') || A.inNetChain('DM0') || A.NetName == 'DQS0_*'";


/// Every item of a violation is on a net of chain @a aChain, and every item of the chain is there.
void CheckOnChainItems( XSIGNALS_BOARD& aBoard, const DRC_ITEM& aItem, const wxString& aChain )
{
    std::set<BOARD_CONNECTED_ITEM*> expected = NetChainItems( *aBoard.m_board, aBoard.Chain( aChain ) );
    std::set<BOARD_CONNECTED_ITEM*> actual;

    for( const KIID& id : aItem.GetIDs() )
    {
        BOARD_ITEM* item = aBoard.m_board->ResolveItem( id, true );
        BOOST_REQUIRE( item && item->IsConnected() );
        actual.insert( static_cast<BOARD_CONNECTED_ITEM*>( item ) );
    }

    BOOST_CHECK( actual == expected );
}


void CheckByteLane( XSIGNALS_BOARD& aBoard )
{
    std::vector<DRC_ITEM> items =
            aBoard.RunDrc( SkewRule( LANE_CONDITION, "net_chain_skew (max 0.5mm)" ), DRCE_SKEW_OUT_OF_RANGE );

    BOOST_REQUIRE_EQUAL( items.size(), 1u );
    BOOST_CHECK_MESSAGE( items.front().GetErrorMessage( false ).Contains( wxS( "net chain 'DQ5'" ) ),
                         items.front().GetErrorMessage( false ) );
    CheckOnChainItems( aBoard, items.front(), wxS( "DQ5" ) );

    BOOST_CHECK_EQUAL( aBoard.RunDrc( SkewRule( LANE_CONDITION, "skew (max 0.5mm)" ), DRCE_SKEW_OUT_OF_RANGE ).size(),
                       18u );

    aBoard.SetTimeDomainProfile( 6.0, 7.0 );

    BOOST_CHECK_EQUAL(
            aBoard.RunDrc( SkewRule( LANE_CONDITION, "net_chain_skew (max 3ps)" ), DRCE_SKEW_OUT_OF_RANGE ).size(),
            1u );
    BOOST_CHECK_EQUAL(
            aBoard.RunDrc( SkewRule( LANE_CONDITION, "net_chain_skew (max 5ps)" ), DRCE_SKEW_OUT_OF_RANGE ).size(),
            0u );

    aBoard.ClearTimeDomainProfile();
}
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


// kicad-custom: chain totals are measured from pad centres (Task 5 ruling), so CH0/1/3 are
// 62.0 mm and CH2 61.0 mm (the plan's 60.5 / 59.5); the skew between them is still 1 mm.
BOOST_AUTO_TEST_CASE( MatchedGroupOfChains )
{
    AddMatchedGroup( *this );
    SetMode( XSIGNALS_MODE::AUTO );

    std::vector<DRC_ITEM> items =
            RunDrc( SkewRule( "A.inNetChain('CH*')", "net_chain_skew (max 0.5mm)" ), DRCE_SKEW_OUT_OF_RANGE );

    BOOST_REQUIRE_EQUAL( items.size(), 1u );
    BOOST_CHECK_MESSAGE( items.front().GetErrorMessage( false ).Contains( wxS( "net chain 'CH2'" ) ),
                         items.front().GetErrorMessage( false ) );
    CheckOnChainItems( *this, items.front(), wxS( "CH2" ) );

    BOOST_CHECK_EQUAL(
            RunDrc( SkewRule( "A.inNetChain('CH*')", "net_chain_skew (max 1.1mm)" ), DRCE_SKEW_OUT_OF_RANGE ).size(),
            0u );

    // Stock skew compares the twelve nets one by one: 10 / 20 / 30 mm (CH2_C 29 mm).
    BOOST_CHECK_EQUAL( RunDrc( SkewRule( "A.inNetChain('CH*')", "skew (max 0.5mm)" ), DRCE_SKEW_OUT_OF_RANGE ).size(),
                       9u );
}


// kicad-custom: TX_P is 40.0 mm and TX_N 40.6 mm end to end (centre-measured; the plan's 39.0 /
// 39.6); per net 10 / 29 and 12 / 27.6 mm.
BOOST_AUTO_TEST_CASE( DiffPairThroughAcCaps )
{
    AddSeriesLine( { wxS( "TX_P" ), wxS( "TX_AC_P" ) }, 0, { 10 }, 40, wxS( "C" ) );
    AddSeriesLine( { wxS( "TX_N" ), wxS( "TX_AC_N" ) }, 1, { 12 }, 40.6, wxS( "C" ) );
    SetMode( XSIGNALS_MODE::AUTO );

    const std::string cond = "A.inNetChain('TX_*')";

    BOOST_CHECK_EQUAL(
            RunDrc( SkewRule( cond, "net_chain_skew (max 0.5mm) (within_diff_pairs)" ), DRCE_SKEW_OUT_OF_RANGE ).size(),
            1u );
    BOOST_CHECK_EQUAL(
            RunDrc( SkewRule( cond, "net_chain_skew (max 0.7mm) (within_diff_pairs)" ), DRCE_SKEW_OUT_OF_RANGE ).size(),
            0u );
    BOOST_CHECK_EQUAL(
            RunDrc( SkewRule( cond, "skew (max 0.7mm) (within_diff_pairs)" ), DRCE_SKEW_OUT_OF_RANGE ).size(), 2u );
}


// kicad-custom: every lane entry is 40.0 mm (centre-measured; the plan's 39.0) and DQ5 39.2 mm;
// DQS0_P / DQS0_N end at 40 (not 39.5) so they stay equal to the other entries.
BOOST_AUTO_TEST_CASE( DdrByteLane )
{
    AddByteLane( *this, false );
    SetMode( XSIGNALS_MODE::AUTO );

    CheckByteLane( *this );
}


BOOST_AUTO_TEST_CASE( DdrByteLaneWithArrays )
{
    AddByteLane( *this, true );
    SetMode( XSIGNALS_MODE::AUTO );

    BOOST_REQUIRE_EQUAL( Chain( wxS( "DQ3" ) ).bridges.size(), 1u );
    BOOST_CHECK_EQUAL( Chain( wxS( "DQ3" ) ).bridges.front().footprint, Fp( wxS( "RN1" ) ) );
    BOOST_CHECK_EQUAL( Chain( wxS( "DQ4" ) ).bridges.front().footprint, Fp( wxS( "RN2" ) ) );

    CheckByteLane( *this );
}


/**
 * The DdrByteLane board as qa/data/pcbnew/xsignals/byte_lane.* (used by the tuner, inspector,
 * Board Setup and compatibility checks).  Always written to a temp dir; set
 * KICAD_CUSTOM_XSIGNALS_DATA_DIR to (re)write the checked-in copy.
 *
 * kicad-custom: the chain totals are 40.0 mm (DQ5 39.2 mm), centre-measured (Task 5 ruling), so
 * the plan's net_chain_length window 38.8 / 39 / 39.2 mm moves to 39.8 / 40 / 40.2 mm.
 */
BOOST_AUTO_TEST_CASE( ByteLaneBoard )
{
    AddByteLane( *this, false );
    SetMode( XSIGNALS_MODE::AUTO );

    const std::string dru = "(version 1)\n"
                            "(rule \"byte lane skew\"\n"
                            "  (condition \"" + LANE_CONDITION + "\")\n"
                            "  (constraint net_chain_skew (max 0.5mm)))\n"
                            "(rule \"DQ chain length\"\n"
                            "  (condition \"A.inNetChain('DQ*')\")\n"
                            "  (constraint net_chain_length (min 39.8mm) (opt 40mm) (max 40.2mm)))\n";

    wxFileName tmp( wxFileName::GetTempDir(), wxEmptyString );
    tmp.AppendDir( wxS( "kicad_xsignals_byte_lane" ) );
    tmp.Mkdir( wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL );
    tmp.SetName( wxS( "byte_lane" ) );

    Save( tmp.GetFullPath(), dru );

    for( const wxString& ext : { wxS( "kicad_pcb" ), wxS( "kicad_pro" ), wxS( "kicad_dru" ) } )
    {
        wxFileName fn( tmp );
        fn.SetExt( ext );
        BOOST_CHECK_MESSAGE( fn.FileExists(), fn.GetFullPath() );
    }

    wxString dataDir;

    if( wxGetEnv( wxS( "KICAD_CUSTOM_XSIGNALS_DATA_DIR" ), &dataDir ) && !dataDir.IsEmpty() )
    {
        wxFileName out( dataDir, wxS( "byte_lane" ) );
        Save( out.GetFullPath(), dru );
    }
}


BOOST_AUTO_TEST_SUITE_END()
