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
 * kicad-custom xSignals: which parts bridge nets into chains (NET_CHAIN_BUILDER).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include "xsignals_test_board.h"

#include <algorithm>

#include <board_commit.h>
#include <footprint.h>
#include <netinfo.h>
#include <pad.h>
#include <pcb_track.h>
#include <xsignals/net_chain_builder.h>
#include <pcbnew_utils/board_test_utils.h>
#include <tool/tool_manager.h>


namespace
{
std::vector<wxString> MemberNames( const NET_CHAIN& aChain )
{
    std::vector<wxString> names;

    for( NETINFO_ITEM* net : aChain.members )
        names.push_back( net->GetNetname() );

    std::sort( names.begin(), names.end() );
    return names;
}


std::vector<wxString> BridgeRefs( const NET_CHAIN& aChain )
{
    std::vector<wxString> refs;

    for( const NET_CHAIN_BRIDGE& bridge : aChain.bridges )
        refs.push_back( bridge.footprint->GetReference() );

    std::sort( refs.begin(), refs.end() );
    return refs;
}


bool HasNoteContaining( const std::vector<wxString>& aNotes, const wxString& aText )
{
    return std::any_of( aNotes.begin(), aNotes.end(),
                        [&]( const wxString& aNote )
                        {
                            return aNote.Contains( aText );
                        } );
}


/// RN1: 8 pads, 1–4 at (10, 0/2/4/6) on A0…A3, 8–5 at (11, 0/2/4/6) on A0_R…A3_R.
FOOTPRINT* AddArray( XSIGNALS_BOARD& aBoard, const wxString& aPad5Net = wxS( "A3_R" ) )
{
    FOOTPRINT* rn = aBoard.Part( wxS( "RN1" ), { { 10, 0, wxS( "A0" ) },
                                                 { 10, 2, wxS( "A1" ) },
                                                 { 10, 4, wxS( "A2" ) },
                                                 { 10, 6, wxS( "A3" ) },
                                                 { 11, 6, aPad5Net },
                                                 { 11, 4, wxS( "A2_R" ) },
                                                 { 11, 2, wxS( "A1_R" ) },
                                                 { 11, 0, wxS( "A0_R" ) } } );

    // End pads so the nets are real lines.
    for( int i = 0; i < 4; ++i )
    {
        aBoard.Part( wxString::Format( wxS( "J%d" ), i + 1 ),
                     { { 0, 2.0 * i, wxString::Format( wxS( "A%d" ), i ) },
                       { 0, 2.0 * i + 1, wxS( "GND" ), wxS( "power_in" ) } } );
        aBoard.Part( wxString::Format( wxS( "K%d" ), i + 1 ),
                     { { 20, 2.0 * i, wxString::Format( wxS( "A%d_R" ), i ) },
                       { 20, 2.0 * i + 1, wxS( "GND" ), wxS( "power_in" ) } } );
    }

    return rn;
}
} // namespace


BOOST_FIXTURE_TEST_SUITE( NetChainBuilder, XSIGNALS_BOARD )


BOOST_AUTO_TEST_CASE( ModeOffBuildsNothing )
{
    AddSeriesLine( { wxS( "L1" ), wxS( "L1_B" ) }, 0, { 10 }, 62 );
    SetMode( XSIGNALS_MODE::OFF );

    BOOST_CHECK( m_board->GetNetChains().All().empty() );
    BOOST_CHECK( Net( wxS( "L1" ) )->GetNetChain().IsEmpty() );
    BOOST_CHECK( Net( wxS( "L1_B" ) )->GetNetChain().IsEmpty() );
}


BOOST_AUTO_TEST_CASE( OneSeriesPartJoinsTwoNets )
{
    AddSeriesLine( { wxS( "L1" ), wxS( "L1_B" ) }, 0, { 10 }, 62 );
    SetMode( XSIGNALS_MODE::AUTO );

    BOOST_REQUIRE_EQUAL( m_board->GetNetChains().All().size(), 1u );

    const NET_CHAIN& chain = m_board->GetNetChains().All().front();
    BOOST_CHECK( MemberNames( chain ) == std::vector<wxString>( { wxS( "L1" ), wxS( "L1_B" ) } ) );
    BOOST_CHECK( BridgeRefs( chain ) == std::vector<wxString>( { wxS( "R1" ) } ) );
    BOOST_CHECK_EQUAL( Net( wxS( "L1_B" ) )->GetNetChain(), chain.name );
    BOOST_CHECK_EQUAL( Net( wxS( "L1" ) )->GetNetChain(), chain.name );
    BOOST_CHECK( m_board->GetNetChains().ForNet( Net( wxS( "L1" ) )->GetNetCode() ) == &chain );
    BOOST_CHECK_EQUAL( chain.bridges.front().Length(), XsMm( 1.0 ) );
}


BOOST_AUTO_TEST_CASE( TwoSeriesPartsJoinThreeNets )
{
    AddSeriesLine( { wxS( "L2" ), wxS( "L2_B" ), wxS( "L2_C" ) }, 0, { 10, 31 }, 62 );
    SetMode( XSIGNALS_MODE::AUTO );

    BOOST_REQUIRE_EQUAL( m_board->GetNetChains().All().size(), 1u );

    const NET_CHAIN& chain = m_board->GetNetChains().All().front();
    BOOST_CHECK( MemberNames( chain ) == std::vector<wxString>( { wxS( "L2" ), wxS( "L2_B" ), wxS( "L2_C" ) } ) );
    BOOST_CHECK( BridgeRefs( chain ) == std::vector<wxString>( { wxS( "R1" ), wxS( "R2" ) } ) );
}


BOOST_AUTO_TEST_CASE( PlainNetIsNoChain )
{
    AddSeriesLine( { wxS( "L0" ) }, 0, {}, 62 );
    SetMode( XSIGNALS_MODE::AUTO );

    BOOST_CHECK( m_board->GetNetChains().ForNet( Net( wxS( "L0" ) )->GetNetCode() ) == nullptr );
    BOOST_CHECK( m_board->GetNetChains().All().empty() );
}


BOOST_AUTO_TEST_CASE( PowerNetNeverJoins )
{
    AddSeriesLine( { wxS( "L1" ), wxS( "L1_B" ) }, 0, { 10 }, 62 );

    // R9: L1 to +3V3, where +3V3 has a power_in pin on U5.
    Part( wxS( "R9" ), { { 5, 3, wxS( "L1" ) }, { 6, 3, wxS( "+3V3" ) } } );
    Part( wxS( "U5" ), { { 30, 10, wxS( "+3V3" ), wxS( "power_in" ) },
                         { 31, 10, wxS( "GND" ), wxS( "power_in" ) },
                         { 32, 10, wxS( "U5_X" ) } } );

    // R8: L1_B to VTT, where VTT has no power pins but a copper zone.
    Part( wxS( "R8" ), { { 40, 3, wxS( "L1_B" ) }, { 41, 3, wxS( "VTT" ) } } );
    Zone( wxS( "VTT" ), 50, 10, 60, 20 );

    SetMode( XSIGNALS_MODE::AUTO );

    BOOST_CHECK( NET_CHAIN_BUILDER::IsPowerNet( *m_board, Net( wxS( "+3V3" ) )->GetNetCode() ) );
    BOOST_CHECK( NET_CHAIN_BUILDER::IsPowerNet( *m_board, Net( wxS( "VTT" ) )->GetNetCode() ) );
    BOOST_CHECK( !NET_CHAIN_BUILDER::IsPowerNet( *m_board, Net( wxS( "L1" ) )->GetNetCode() ) );

    BOOST_REQUIRE_EQUAL( m_board->GetNetChains().All().size(), 1u );
    const NET_CHAIN& chain = m_board->GetNetChains().All().front();
    BOOST_CHECK( MemberNames( chain ) == std::vector<wxString>( { wxS( "L1" ), wxS( "L1_B" ) } ) );
    BOOST_CHECK( BridgeRefs( chain ) == std::vector<wxString>( { wxS( "R1" ) } ) );
    BOOST_CHECK( m_board->GetNetChains().ForNet( Net( wxS( "+3V3" ) )->GetNetCode() ) == nullptr );
    BOOST_CHECK( m_board->GetNetChains().ForNet( Net( wxS( "VTT" ) )->GetNetCode() ) == nullptr );
}


BOOST_AUTO_TEST_CASE( DiffPairTerminationNeverJoins )
{
    AddSeriesLine( { wxS( "TX_P" ), wxS( "TX_AC_P" ) }, 0, { 10 }, 40, wxS( "C" ) );
    AddSeriesLine( { wxS( "TX_N" ), wxS( "TX_AC_N" ) }, 1, { 12 }, 40.6, wxS( "C" ) );
    Part( wxS( "R100" ), { { 38, 0, wxS( "TX_AC_P" ) }, { 38, 1, wxS( "TX_AC_N" ) } } );

    SetMode( XSIGNALS_MODE::AUTO );

    BOOST_REQUIRE_EQUAL( m_board->GetNetChains().All().size(), 2u );

    const NET_CHAIN* p = m_board->GetNetChains().ForNet( Net( wxS( "TX_AC_P" ) )->GetNetCode() );
    const NET_CHAIN* n = m_board->GetNetChains().ForNet( Net( wxS( "TX_AC_N" ) )->GetNetCode() );
    BOOST_REQUIRE( p && n );
    BOOST_CHECK( p != n );
    BOOST_CHECK( MemberNames( *p ) == std::vector<wxString>( { wxS( "TX_AC_P" ), wxS( "TX_P" ) } ) );
    BOOST_CHECK( MemberNames( *n ) == std::vector<wxString>( { wxS( "TX_AC_N" ), wxS( "TX_N" ) } ) );
    BOOST_CHECK( BridgeRefs( *p ) == std::vector<wxString>( { wxS( "C1" ) } ) );
    BOOST_CHECK( BridgeRefs( *n ) == std::vector<wxString>( { wxS( "C2" ) } ) );
}


// Review focus 1, beyond a part straight across P and N: termination networks whose parts each
// sit between one leg and a middle net never join P with N.
BOOST_AUTO_TEST_CASE( SplitTerminationNeverJoinsPN )
{
    // RX_P −R1− CT −R2− RX_N, CT −C3− GND (blocked: GND is a power net).
    AddSeriesLine( { wxS( "RX_P" ) }, 0, {}, 40 );
    AddSeriesLine( { wxS( "RX_N" ) }, 1, {}, 40 );
    Part( wxS( "R1" ), { { 38, 0, wxS( "RX_P" ) }, { 38, 3, wxS( "CT" ) } } );
    Part( wxS( "R2" ), { { 39, 1, wxS( "RX_N" ) }, { 39, 3, wxS( "CT" ) } } );
    Part( wxS( "C3" ), { { 40, 3, wxS( "CT" ) }, { 41, 3, wxS( "GND" ) } } );

    SetMode( XSIGNALS_MODE::AUTO );

    BOOST_CHECK( m_board->GetNetChains().All().empty() );
    BOOST_CHECK( HasNoteContaining( m_board->GetNetChains().Notes(), wxS( "R1" ) ) );
    BOOST_CHECK( HasNoteContaining( m_board->GetNetChains().Notes(), wxS( "R2" ) ) );
}


BOOST_AUTO_TEST_CASE( RcTerminationNeverJoinsPN )
{
    // RX_P −R1− MID −C1− RX_N.
    AddSeriesLine( { wxS( "RX_P" ) }, 0, {}, 40 );
    AddSeriesLine( { wxS( "RX_N" ) }, 1, {}, 40 );
    Part( wxS( "R1" ), { { 38, 0, wxS( "RX_P" ) }, { 38, 3, wxS( "MID" ) } } );
    Part( wxS( "C1" ), { { 39, 3, wxS( "MID" ) }, { 39, 1, wxS( "RX_N" ) } } );

    SetMode( XSIGNALS_MODE::AUTO );

    BOOST_CHECK( m_board->GetNetChains().All().empty() );
}


BOOST_AUTO_TEST_CASE( TerminationAfterAcCapsKeepsTwoChains )
{
    // TX_P −C1− Net-(C1-Pad2), TX_N −C2− Net-(C2-Pad2); R100 across the two unnamed nets.
    AddSeriesLine( { wxS( "TX_P" ), wxS( "Net-(C1-Pad2)" ) }, 0, { 10 }, 40, wxS( "C" ) );
    AddSeriesLine( { wxS( "TX_N" ), wxS( "Net-(C2-Pad2)" ) }, 1, { 12 }, 40.6, wxS( "C" ) );
    Part( wxS( "R100" ), { { 38, 0, wxS( "Net-(C1-Pad2)" ) }, { 38, 1, wxS( "Net-(C2-Pad2)" ) } } );

    SetMode( XSIGNALS_MODE::AUTO );

    BOOST_REQUIRE_EQUAL( m_board->GetNetChains().All().size(), 2u );

    const NET_CHAIN* p = m_board->GetNetChains().ForNet( Net( wxS( "TX_P" ) )->GetNetCode() );
    const NET_CHAIN* n = m_board->GetNetChains().ForNet( Net( wxS( "TX_N" ) )->GetNetCode() );
    BOOST_REQUIRE( p && n );
    BOOST_CHECK( p != n );
    BOOST_CHECK( MemberNames( *p ) == std::vector<wxString>( { wxS( "Net-(C1-Pad2)" ), wxS( "TX_P" ) } ) );
    BOOST_CHECK( MemberNames( *n ) == std::vector<wxString>( { wxS( "Net-(C2-Pad2)" ), wxS( "TX_N" ) } ) );
    BOOST_CHECK( BridgeRefs( *p ) == std::vector<wxString>( { wxS( "C1" ) } ) );
    BOOST_CHECK( BridgeRefs( *n ) == std::vector<wxString>( { wxS( "C2" ) } ) );
    BOOST_CHECK_EQUAL( p->coupledChain, n->name );
    BOOST_CHECK_EQUAL( n->coupledChain, p->name );
    BOOST_CHECK( HasNoteContaining( m_board->GetNetChains().Notes(), wxS( "R100" ) ) );
}


BOOST_AUTO_TEST_CASE( DnpNetTieAndThreePadPartsNeverJoin )
{
    AddSeriesLine( { wxS( "L1" ), wxS( "L1_B" ) }, 0, { 10 }, 62 );

    FOOTPRINT* r1 = Fp( wxS( "R1" ) );
    r1->SetAttributes( r1->GetAttributes() | FP_DNP );

    FOOTPRINT* tie = Part( wxS( "NT1" ), { { 20, 3, wxS( "L1" ) }, { 21, 3, wxS( "L1_B" ) } } );
    tie->AddNetTiePadGroup( wxS( "1,2" ) );
    BOOST_REQUIRE( tie->IsNetTie() );

    Part( wxS( "U7" ), { { 30, 3, wxS( "L1" ) }, { 31, 3, wxS( "L1_B" ) }, { 32, 3, wxS( "L1_X" ) } } );

    SetMode( XSIGNALS_MODE::AUTO );

    BOOST_CHECK( m_board->GetNetChains().All().empty() );
    BOOST_CHECK( !NET_CHAIN_BUILDER::IsBridge( *m_board, *r1, XSIGNALS_MODE::AUTO ) );
    BOOST_CHECK( !NET_CHAIN_BUILDER::IsBridge( *m_board, *tie, XSIGNALS_MODE::AUTO ) );
    BOOST_CHECK( !NET_CHAIN_BUILDER::IsBridge( *m_board, *Fp( wxS( "U7" ) ), XSIGNALS_MODE::AUTO ) );
}


BOOST_AUTO_TEST_CASE( FieldOverridesMode )
{
    AddSeriesLine( { wxS( "L1" ), wxS( "L1_B" ) }, 0, { 10 }, 62 );
    FOOTPRINT* r1 = Fp( wxS( "R1" ) );

    SetField( r1, wxS( "xSignal" ), wxS( "Block" ) );
    SetMode( XSIGNALS_MODE::AUTO );
    BOOST_CHECK( m_board->GetNetChains().All().empty() );

    SetField( r1, wxS( "xSignal" ), wxS( "force" ) );
    SetMode( XSIGNALS_MODE::MARKED );
    BOOST_CHECK_EQUAL( m_board->GetNetChains().All().size(), 1u );

    // force skips the power check.
    FOOTPRINT* r9 = Part( wxS( "R9" ), { { 5, 3, wxS( "L1" ) }, { 6, 3, wxS( "+3V3" ) } } );
    Part( wxS( "U5" ), { { 30, 10, wxS( "+3V3" ), wxS( "power_in" ) },
                         { 31, 10, wxS( "GND" ), wxS( "power_in" ) },
                         { 32, 10, wxS( "U5_X" ) } } );
    SetField( r9, wxS( "xSignal" ), wxS( "FORCE" ) );
    SetMode( XSIGNALS_MODE::AUTO );

    const NET_CHAIN* chain = m_board->GetNetChains().ForNet( Net( wxS( "+3V3" ) )->GetNetCode() );
    BOOST_REQUIRE( chain );
    BOOST_CHECK( MemberNames( *chain )
                 == std::vector<wxString>( { wxS( "+3V3" ), wxS( "L1" ), wxS( "L1_B" ) } ) );
}


BOOST_AUTO_TEST_CASE( MarkedModeUsesComponentClass )
{
    AddSeriesLine( { wxS( "L2" ), wxS( "L2_B" ), wxS( "L2_C" ) }, 0, { 10, 31 }, 62 );
    SetComponentClass( Fp( wxS( "R1" ) ), wxS( "xSignal" ) );

    SetMode( XSIGNALS_MODE::MARKED );

    BOOST_REQUIRE_EQUAL( m_board->GetNetChains().All().size(), 1u );
    const NET_CHAIN& chain = m_board->GetNetChains().All().front();
    BOOST_CHECK( MemberNames( chain ) == std::vector<wxString>( { wxS( "L2" ), wxS( "L2_B" ) } ) );
    BOOST_CHECK( BridgeRefs( chain ) == std::vector<wxString>( { wxS( "R1" ) } ) );
}


BOOST_AUTO_TEST_CASE( ParallelPartsCountOnce )
{
    AddSeriesLine( { wxS( "L1" ), wxS( "L1_B" ) }, 0, { 10 }, 62 );
    Part( wxS( "R20" ), { { 20, 3, wxS( "L1" ) }, { 22, 3, wxS( "L1_B" ) } } );

    SetMode( XSIGNALS_MODE::AUTO );

    BOOST_REQUIRE_EQUAL( m_board->GetNetChains().All().size(), 1u );
    const NET_CHAIN& chain = m_board->GetNetChains().All().front();
    BOOST_CHECK( BridgeRefs( chain ) == std::vector<wxString>( { wxS( "R1" ) } ) );
    BOOST_REQUIRE_EQUAL( chain.parallelParts.size(), 1u );
    BOOST_CHECK_EQUAL( chain.parallelParts.front()->GetReference(), wxS( "R20" ) );
}


BOOST_AUTO_TEST_CASE( ResistorArrayBridgesPadPairs )
{
    FOOTPRINT* rn = AddArray( *this );
    SetField( rn, wxS( "xSignal" ), wxS( "array" ) );

    SetMode( XSIGNALS_MODE::AUTO );

    BOOST_CHECK_EQUAL( m_board->GetNetChains().All().size(), 4u );

    const char* pairs[4][2] = { { "1", "8" }, { "2", "7" }, { "3", "6" }, { "4", "5" } };

    for( int i = 0; i < 4; ++i )
    {
        wxString         a = wxString::Format( wxS( "A%d" ), i );
        const NET_CHAIN* chain = m_board->GetNetChains().ForNet( Net( a )->GetNetCode() );
        BOOST_REQUIRE( chain );
        BOOST_CHECK( MemberNames( *chain ) == std::vector<wxString>( { a, a + wxS( "_R" ) } ) );
        BOOST_REQUIRE_EQUAL( chain->bridges.size(), 1u );

        const NET_CHAIN_BRIDGE& br = chain->bridges.front();
        BOOST_CHECK( br.footprint == rn );

        std::vector<wxString> nums = { br.padA->GetNumber(), br.padB->GetNumber() };
        std::sort( nums.begin(), nums.end() );
        std::vector<wxString> expected = { wxString( pairs[i][0] ), wxString( pairs[i][1] ) };
        std::sort( expected.begin(), expected.end() );
        BOOST_CHECK( nums == expected );
        BOOST_CHECK_EQUAL( br.Length(), XsMm( 1.0 ) );
    }
}


BOOST_AUTO_TEST_CASE( ResistorArrayByFootprintName )
{
    FOOTPRINT* rn = AddArray( *this );
    rn->SetFPID( LIB_ID( wxS( "Resistor_SMD" ), wxS( "R_Array_Convex_4x0402" ) ) );

    SetMode( XSIGNALS_MODE::AUTO );
    BOOST_CHECK_EQUAL( m_board->GetNetChains().All().size(), 4u );

    rn->SetFPID( LIB_ID( wxS( "Resistor_SMD" ), wxS( "R_0402_1005Metric" ) ) );
    m_board->RebuildNetChains();
    BOOST_CHECK( m_board->GetNetChains().All().empty() );
}


BOOST_AUTO_TEST_CASE( ArrayElementRulesApplyPerElement )
{
    FOOTPRINT* rn = AddArray( *this, wxS( "+3V3" ) );
    SetField( rn, wxS( "xSignal" ), wxS( "array" ) );
    Part( wxS( "U5" ), { { 30, 10, wxS( "+3V3" ), wxS( "power_in" ) },
                         { 31, 10, wxS( "GND" ), wxS( "power_in" ) },
                         { 32, 10, wxS( "U5_X" ) } } );

    SetMode( XSIGNALS_MODE::AUTO );

    BOOST_CHECK_EQUAL( m_board->GetNetChains().All().size(), 3u );

    for( int i = 0; i < 3; ++i )
        BOOST_CHECK( m_board->GetNetChains().ForNet( Net( wxString::Format( wxS( "A%d" ), i ) )->GetNetCode() ) );

    BOOST_CHECK( m_board->GetNetChains().ForNet( Net( wxS( "A3" ) )->GetNetCode() ) == nullptr );

    rn->SetAttributes( rn->GetAttributes() | FP_DNP );
    m_board->RebuildNetChains();
    BOOST_CHECK( m_board->GetNetChains().All().empty() );
}


BOOST_AUTO_TEST_CASE( MalformedArrayIsNoBridge )
{
    FOOTPRINT* rn = Part( wxS( "RN2" ), { { 10, 0, wxS( "B0" ) },
                                          { 10, 2, wxS( "B1" ) },
                                          { 11, 2, wxS( "B1_R" ) },
                                          { 11, 0, wxS( "B0_R" ) },
                                          { 12, 0, wxS( "B_X" ) } } );
    SetField( rn, wxS( "xSignal" ), wxS( "array" ) );

    SetMode( XSIGNALS_MODE::AUTO );

    BOOST_CHECK( m_board->GetNetChains().All().empty() );

    wxString note;
    BOOST_CHECK( NET_CHAIN_BUILDER::ArrayElements( *rn, &note ).empty() );
    BOOST_CHECK( note.Contains( wxS( "xSignal=array needs pads 1" ) ) );
    BOOST_CHECK( HasNoteContaining( m_board->GetNetChains().Notes(), wxS( "RN2: xSignal=array needs pads 1" ) ) );
}


// ---- Task 3: names, ends, P/N partners, staying current ----

namespace
{
const PAD* PadOf( XSIGNALS_BOARD& aBoard, const wxString& aRef, const wxString& aNet )
{
    for( PAD* pad : aBoard.Fp( aRef )->Pads() )
    {
        if( pad->GetNetname() == aNet )
            return pad;
    }

    BOOST_FAIL( "no pad on " << aNet << " in " << aRef );
    return nullptr;
}


void AddL2( XSIGNALS_BOARD& aBoard )
{
    aBoard.AddSeriesLine( { wxS( "L2" ), wxS( "L2_B" ), wxS( "L2_C" ) }, 0, { 10, 31 }, 62 );
}
} // namespace


BOOST_AUTO_TEST_CASE( EndsAreTheTwoEndPads )
{
    AddL2( *this );
    SetMode( XSIGNALS_MODE::AUTO );

    const NET_CHAIN& chain = Chain( wxS( "L2" ) );
    const PAD*       u1 = PadOf( *this, wxS( "U1" ), wxS( "L2" ) );
    const PAD*       u2 = PadOf( *this, wxS( "U2" ), wxS( "L2_C" ) );

    BOOST_CHECK( chain.terminalA == u1->m_Uuid );
    BOOST_CHECK( chain.terminalB == u2->m_Uuid );

    for( NETINFO_ITEM* net : chain.members )
    {
        BOOST_CHECK( net->GetTerminalPad( 0 ) == u1 );
        BOOST_CHECK( net->GetTerminalPad( 1 ) == u2 );
    }

    // Members and bridges run from end A to end B.
    BOOST_REQUIRE_EQUAL( chain.members.size(), 3u );
    BOOST_CHECK_EQUAL( chain.members[0]->GetNetname(), wxS( "L2" ) );
    BOOST_CHECK_EQUAL( chain.members[1]->GetNetname(), wxS( "L2_B" ) );
    BOOST_CHECK_EQUAL( chain.members[2]->GetNetname(), wxS( "L2_C" ) );
    BOOST_REQUIRE_EQUAL( chain.bridges.size(), 2u );
    BOOST_CHECK_EQUAL( chain.bridges[0].footprint->GetReference(), wxS( "R1" ) );
    BOOST_CHECK_EQUAL( chain.bridges[0].padA->GetNetname(), wxS( "L2" ) );
    BOOST_CHECK_EQUAL( chain.bridges[1].footprint->GetReference(), wxS( "R2" ) );
    BOOST_CHECK_EQUAL( chain.bridges[1].padA->GetNetname(), wxS( "L2_B" ) );
}


BOOST_AUTO_TEST_CASE( ShuntPartPadIsNotAnEnd )
{
    AddL2( *this );
    Part( wxS( "R9" ), { { 20, 3, wxS( "L2_B" ) }, { 21, 3, wxS( "+3V3" ) } } );
    Part( wxS( "U5" ), { { 30, 10, wxS( "+3V3" ), wxS( "power_in" ) },
                         { 31, 10, wxS( "GND" ), wxS( "power_in" ) },
                         { 32, 10, wxS( "U5_X" ) } } );
    SetMode( XSIGNALS_MODE::AUTO );

    const NET_CHAIN& chain = Chain( wxS( "L2" ) );
    BOOST_CHECK( chain.terminalA == PadOf( *this, wxS( "U1" ), wxS( "L2" ) )->m_Uuid );
    BOOST_CHECK( chain.terminalB == PadOf( *this, wxS( "U2" ), wxS( "L2_C" ) )->m_Uuid );
}


BOOST_AUTO_TEST_CASE( ThreeEndPadsGiveNoEnds )
{
    AddL2( *this );
    Part( wxS( "U3" ), { { 25, 3, wxS( "L2_B" ) },
                         { 26, 3, wxS( "GND" ), wxS( "power_in" ) },
                         { 27, 3, wxS( "U3_X" ) } } );
    SetMode( XSIGNALS_MODE::AUTO );

    const NET_CHAIN& chain = Chain( wxS( "L2" ) );
    BOOST_CHECK( chain.terminalA == niluuid );
    BOOST_CHECK( chain.terminalB == niluuid );
    BOOST_CHECK( HasNoteContaining( chain.notes, wxS( "3 end pads" ) ) );
    BOOST_CHECK( Net( wxS( "L2" ) )->GetTerminalPad( 0 ) == nullptr );
}


BOOST_AUTO_TEST_CASE( EndsFromSettings )
{
    AddL2( *this );
    Part( wxS( "U3" ), { { 25, 3, wxS( "L2_B" ) },
                         { 26, 3, wxS( "GND" ), wxS( "power_in" ) },
                         { 27, 3, wxS( "U3_X" ) } } );
    Settings().m_Terminals[wxS( "L2" )] = { wxS( "U1.1" ), wxS( "U3.1" ) };
    SetMode( XSIGNALS_MODE::AUTO );

    const NET_CHAIN& chain = Chain( wxS( "L2" ) );
    BOOST_CHECK( chain.terminalA == PadOf( *this, wxS( "U1" ), wxS( "L2" ) )->m_Uuid );
    BOOST_CHECK( chain.terminalB == PadOf( *this, wxS( "U3" ), wxS( "L2_B" ) )->m_Uuid );

    // An unknown pad falls back to the automatic rule, with a note.
    Settings().m_Terminals[wxS( "L2" )] = { wxS( "U1.1" ), wxS( "U9.1" ) };
    m_board->RebuildNetChains();
    BOOST_CHECK( Chain( wxS( "L2" ) ).terminalA == niluuid );
    BOOST_CHECK( HasNoteContaining( Chain( wxS( "L2" ) ).notes, wxS( "U9.1" ) ) );
}


BOOST_AUTO_TEST_CASE( NamesFromUserNamedNets )
{
    AddSeriesLine( { wxS( "/BUS/DQ0" ), wxS( "/BUS/DQ0_R" ) }, 0, { 10 }, 30 );
    AddSeriesLine( { wxS( "/A/CLK" ), wxS( "/A/CLK_R" ) }, 2, { 10 }, 30 );
    AddSeriesLine( { wxS( "/B/CLK" ), wxS( "/B/CLK_R" ) }, 4, { 10 }, 30 );
    AddSeriesLine( { wxS( "Net-(R1-Pad1)" ), wxS( "Net-(R1-Pad2)" ) }, 6, { 10 }, 30 );
    SetMode( XSIGNALS_MODE::AUTO );

    BOOST_CHECK( m_board->GetNetChains().Find( wxS( "DQ0" ) ) );
    BOOST_CHECK( m_board->GetNetChains().Find( wxS( "/A/CLK" ) ) );
    BOOST_CHECK( m_board->GetNetChains().Find( wxS( "/B/CLK" ) ) );
    BOOST_CHECK( m_board->GetNetChains().Find( wxS( "Chain-Net-(R1-Pad1)" ) ) );
    BOOST_CHECK_EQUAL( Net( wxS( "/BUS/DQ0_R" ) )->GetNetChain(), wxS( "DQ0" ) );

    Settings().m_ChainNames[wxS( "/BUS/DQ0_R" )] = wxS( "BL0_DQ0" );
    m_board->RebuildNetChains();
    BOOST_CHECK( m_board->GetNetChains().Find( wxS( "BL0_DQ0" ) ) );
    BOOST_CHECK( !m_board->GetNetChains().Find( wxS( "DQ0" ) ) );
    BOOST_CHECK_EQUAL( Net( wxS( "/BUS/DQ0" ) )->GetNetChain(), wxS( "BL0_DQ0" ) );
}


BOOST_AUTO_TEST_CASE( CoupledChainsThroughAcCaps )
{
    AddSeriesLine( { wxS( "TX_P" ), wxS( "TX_AC_P" ) }, 0, { 10 }, 40, wxS( "C" ) );
    AddSeriesLine( { wxS( "TX_N" ), wxS( "TX_AC_N" ) }, 1, { 12 }, 40.6, wxS( "C" ) );
    SetMode( XSIGNALS_MODE::AUTO );

    const NET_CHAIN& p = Chain( wxS( "TX_P" ) );
    const NET_CHAIN& n = Chain( wxS( "TX_N" ) );
    BOOST_REQUIRE( m_board->GetNetChains().Coupled( p ) );
    BOOST_CHECK_EQUAL( m_board->GetNetChains().Coupled( p )->name, wxS( "TX_N" ) );
    BOOST_REQUIRE( m_board->GetNetChains().Coupled( n ) );
    BOOST_CHECK_EQUAL( m_board->GetNetChains().Coupled( n )->name, wxS( "TX_P" ) );
}


BOOST_AUTO_TEST_CASE( ChainsSurviveBuildListOfNets )
{
    AddL2( *this );
    SetMode( XSIGNALS_MODE::AUTO );

    m_board->BuildListOfNets();

    const PAD* u2 = PadOf( *this, wxS( "U2" ), wxS( "L2_C" ) );

    for( const wxString& name : { wxS( "L2" ), wxS( "L2_B" ), wxS( "L2_C" ) } )
    {
        BOOST_CHECK_EQUAL( Net( name )->GetNetChain(), wxS( "L2" ) );
        BOOST_CHECK( Net( name )->GetTerminalPad( 1 ) == u2 );
    }
}


// A chain tagged by hand (upstream's net attribute, no builder chain) keeps its end pads when the
// nets are rebuilt: the pad UUIDs survive BuildListOfNets(), the pads are found again from them
// (upstream's ResolveTerminalPads(), which its parser calls after a load).
BOOST_AUTO_TEST_CASE( HandTaggedChainKeepsEndPadsThroughBuildListOfNets )
{
    AddL2( *this );   // mode stays Off: no builder chains

    PAD* u1 = const_cast<PAD*>( PadOf( *this, wxS( "U1" ), wxS( "L2" ) ) );
    PAD* u2 = const_cast<PAD*>( PadOf( *this, wxS( "U2" ), wxS( "L2_C" ) ) );

    for( const wxString& name : { wxS( "L2" ), wxS( "L2_B" ), wxS( "L2_C" ) } )
    {
        Net( name )->SetNetChain( wxS( "X" ) );
        Net( name )->SetTerminal( 0, u1 );
        Net( name )->SetTerminal( 1, u2 );
    }

    BOOST_REQUIRE( m_board->GetNetChains().Empty() );

    m_board->BuildListOfNets();

    for( const wxString& name : { wxS( "L2" ), wxS( "L2_B" ), wxS( "L2_C" ) } )
    {
        BOOST_CHECK_EQUAL( Net( name )->GetNetChain(), wxS( "X" ) );
        BOOST_CHECK_MESSAGE( Net( name )->GetTerminalPad( 0 ) == u1, name );
        BOOST_CHECK_MESSAGE( Net( name )->GetTerminalPad( 1 ) == u2, name );
    }
}


BOOST_AUTO_TEST_CASE( RemovingAnEndFootprintRebuilds )
{
    AddL2( *this );
    SetMode( XSIGNALS_MODE::AUTO );

    FOOTPRINT* u2 = Fp( wxS( "U2" ) );
    KIID       oldB = Chain( wxS( "L2" ) ).terminalB;
    BOOST_REQUIRE( oldB != niluuid );

    m_board->Remove( u2 );

    std::vector<BOARD_ITEM*> added, removed = { u2 }, changed;
    m_board->OnItemsCompositeUpdate( added, removed, changed );

    for( NETINFO_ITEM* net : m_board->GetNetInfo() )
    {
        for( int ii = 0; ii < 2; ++ii )
        {
            if( PAD* pad = net->GetTerminalPad( ii ) )
                BOOST_CHECK( pad->GetParentFootprint() != u2 );
        }
    }

    BOOST_CHECK( Chain( wxS( "L2" ) ).terminalB != oldB );

    delete u2;
}


// Commits that change parts without listing them as board-level adds/removes (a pad taken off
// its footprint; a CHT_DONE removal as the action-plugin path makes) still rebuild the chains.
BOOST_AUTO_TEST_CASE( CommitRemovingABridgePadRebuilds )
{
    AddSeriesLine( { wxS( "L1" ), wxS( "L1_B" ) }, 0, { 10 }, 62 );
    SetMode( XSIGNALS_MODE::AUTO );
    BOOST_REQUIRE_EQUAL( m_board->GetNetChains().All().size(), 1u );

    TOOL_MANAGER mgr;
    mgr.SetEnvironment( m_board.get(), nullptr, nullptr, nullptr, nullptr );
    mgr.RegisterTool( new KI_TEST::DUMMY_TOOL() );

    PAD* pad = Fp( wxS( "R1" ) )->Pads().front();

    {
        BOARD_COMMIT commit( &mgr, true, false );
        commit.Remove( pad );
        commit.Push( wxT( "Delete pad" ), SKIP_UNDO );
    }

    BOOST_CHECK( m_board->GetNetChains().All().empty() );
    delete pad;
}


BOOST_AUTO_TEST_CASE( DoneCommitRemovingABridgeRebuilds )
{
    AddSeriesLine( { wxS( "L1" ), wxS( "L1_B" ) }, 0, { 10 }, 62 );
    SetMode( XSIGNALS_MODE::AUTO );
    BOOST_REQUIRE_EQUAL( m_board->GetNetChains().All().size(), 1u );

    TOOL_MANAGER mgr;
    mgr.SetEnvironment( m_board.get(), nullptr, nullptr, nullptr, nullptr );
    mgr.RegisterTool( new KI_TEST::DUMMY_TOOL() );

    FOOTPRINT* r1 = Fp( wxS( "R1" ) );
    m_board->Remove( r1 );

    {
        BOARD_COMMIT commit( &mgr, true, false );
        commit.Removed( r1 );
        commit.Push( wxT( "Action plugin" ), SKIP_UNDO );
    }

    BOOST_CHECK( m_board->GetNetChains().All().empty() );
    delete r1;
}


BOOST_AUTO_TEST_CASE( TrackOnlyUpdateKeepsChains )
{
    AddL2( *this );
    SetMode( XSIGNALS_MODE::AUTO );

    uint64_t   generation = m_board->GetNetChains().Generation();
    PCB_TRACK* track = Track( 0, 10, 5, 10, wxS( "L2" ) );

    std::vector<BOARD_ITEM*> added, removed, changed = { track };
    m_board->OnItemsCompositeUpdate( added, removed, changed );

    BOOST_CHECK_EQUAL( m_board->GetNetChains().Generation(), generation );
}


BOOST_AUTO_TEST_CASE( RemovingAMemberNetDropsIt )
{
    AddL2( *this );
    SetMode( XSIGNALS_MODE::AUTO );

    NETINFO_ITEM* mid = Net( wxS( "L2_B" ) );
    int           code = mid->GetNetCode();
    m_board->Remove( mid );

    BOOST_CHECK( m_board->GetNetChains().ForNet( code ) == nullptr );

    for( const NET_CHAIN& chain : m_board->GetNetChains().All() )
    {
        for( NETINFO_ITEM* net : chain.members )
            BOOST_CHECK( net != mid );
    }

    delete mid;

    m_board->DeleteAllFootprints();
    BOOST_CHECK( m_board->GetNetChains().All().empty() );
}


BOOST_AUTO_TEST_SUITE_END()
