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
 * kicad-custom xSignals: chain totals in the tuner (P/N chain extras for the skew and
 * diff-pair tuners; the upstream sibling aggregate keeps its meaning).
 *
 * Chain totals are measured from pad centres (Task 5 ruling): the plan's edge-clipped values
 * move by 0.25 mm per pad entry (TX_P extras 29.5 → 30.0, TX_N 28.1 → 28.6, L2 aggregate
 * 39.0 → 40.0); the P − N skew (−0.6 mm) is unchanged.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include "xsignals_test_board.h"

#include <board.h>
#include <core/minoptmax.h>
#include <drc/drc_item.h>
#include <netinfo.h>
#include <pcb_track.h>
#include <router/pns_dp_meander_placer.h>
#include <router/pns_kicad_iface.h>
#include <router/pns_meander_skew_placer.h>
#include <router/pns_node.h>
#include <router/pns_router.h>
#include <xsignals/net_chain_totals.h>


namespace
{
void AddAcCoupledPair( XSIGNALS_BOARD& aBoard )
{
    aBoard.AddSeriesLine( { wxS( "TX_P" ), wxS( "TX_AC_P" ) }, 0, { 10 }, 40, wxS( "C" ) );
    aBoard.AddSeriesLine( { wxS( "TX_N" ), wxS( "TX_AC_N" ) }, 1, { 12 }, 40.6, wxS( "C" ) );
    aBoard.AddSeriesLine( { wxS( "PLAIN" ) }, 4, {}, 20 );
}


PCB_TRACK* TrackOn( BOARD& aBoard, const wxString& aNet )
{
    for( PCB_TRACK* track : aBoard.Tracks() )
    {
        if( track->GetNet() && track->GetNet()->GetNetname() == aNet )
            return track;
    }

    BOOST_FAIL( "no track on " << aNet );
    return nullptr;
}


/// A router world over the board (the iface outlives the router).  The board gets a DRC engine
/// first (an empty rule set), so the router's rule resolver has the netclass clearances.
struct ROUTER_WORLD
{
    explicit ROUTER_WORLD( XSIGNALS_BOARD& aBoard )
    {
        aBoard.RunDrc( "(version 1)\n", DRCE_CLEARANCE );

        BOARD* board = aBoard.m_board.get();
        m_iface.SetBoard( board );
        m_router.SetInterface( &m_iface );
        m_router.ClearWorld();
        m_router.SyncWorld();
    }

    PNS_KICAD_IFACE_BASE m_iface;
    PNS::ROUTER          m_router;
};


/// Exposes the chain extras a placer caches at Start().
template <typename PLACER>
struct EXTRAS_PROBE : public PLACER
{
    using PLACER::PLACER;

    long long Extras() const { return this->m_chainExtrasLength; }
    long long Offset() const { return this->chainNarrowingOffset(); }
};
} // namespace


BOOST_FIXTURE_TEST_SUITE( XSignalsTuner, XSIGNALS_BOARD )


BOOST_AUTO_TEST_CASE( ChainExtrasPerNet )
{
    AddAcCoupledPair( *this );
    SetMode( XSIGNALS_MODE::AUTO );

    PNS_KICAD_IFACE_BASE iface;
    iface.SetBoard( m_board.get() );

    long long length = 0;
    long long delay = 0;

    // TX_P: the cap (1.0 mm) plus TX_AC_P (29.0 mm).
    BOOST_REQUIRE( iface.GetChainExtras( Net( wxS( "TX_P" ) ), length, delay ) );
    CHECK_IU( length, XsMm( 30.0 ) );

    // TX_N: the cap (1.0 mm) plus TX_AC_N (27.6 mm).
    BOOST_REQUIRE( iface.GetChainExtras( Net( wxS( "TX_N" ) ), length, delay ) );
    CHECK_IU( length, XsMm( 28.6 ) );

    BOOST_CHECK( !iface.GetChainExtras( Net( wxS( "PLAIN" ) ), length, delay ) );
}


BOOST_AUTO_TEST_CASE( SkewReadoutMatchesDrc )
{
    AddAcCoupledPair( *this );
    SetMode( XSIGNALS_MODE::AUTO );
    SetTimeDomainProfile( 6.0, 7.0 );

    PNS_KICAD_IFACE_BASE iface;
    iface.SetBoard( m_board.get() );

    long long extrasP = 0, delayP = 0, extrasN = 0, delayN = 0;
    BOOST_REQUIRE( iface.GetChainExtras( Net( wxS( "TX_P" ) ), extrasP, delayP ) );
    BOOST_REQUIRE( iface.GetChainExtras( Net( wxS( "TX_N" ) ), extrasN, delayN ) );

    int64_t routedDelayP = 0, routedDelayN = 0;
    int64_t routedP = NetRoutedLength( *m_board, Net( wxS( "TX_P" ) )->GetNetCode(), &routedDelayP );
    int64_t routedN = NetRoutedLength( *m_board, Net( wxS( "TX_N" ) )->GetNetCode(), &routedDelayN );

    // (10 + 30) − (12 + 28.6) = −0.6 mm, the same as the DRC chain totals.
    NET_CHAIN_TOTALS totalP = ComputeNetChainTotals( *m_board, Chain( wxS( "TX_P" ) ) );
    NET_CHAIN_TOTALS totalN = ComputeNetChainTotals( *m_board, Chain( wxS( "TX_N" ) ) );

    CHECK_IU( ( routedP + extrasP ) - ( routedN + extrasN ), XsMm( -0.6 ) );
    CHECK_IU( ( routedP + extrasP ) - ( routedN + extrasN ), totalP.length - totalN.length );
    CHECK_IU( ( routedDelayP + delayP ) - ( routedDelayN + delayN ), totalP.delay - totalN.delay );
    CHECK_IU( totalP.delay - totalN.delay, XsPs( -3.6 ) );
}


BOOST_AUTO_TEST_CASE( AggregateKeepsUpstreamMeaning )
{
    AddSeriesLine( { wxS( "L2" ), wxS( "L2_B" ), wxS( "L2_C" ) }, 0, { 10, 31 }, 62 );
    SetMode( XSIGNALS_MODE::AUTO );

    PNS_KICAD_IFACE_BASE iface;
    iface.SetBoard( m_board.get() );

    long long length = 0;
    long long delay = 0;

    // The other members' routed copper (L2 10 mm + L2_C 30 mm); the bridges are not in it.
    BOOST_REQUIRE( iface.GetSignalAggregate( Net( wxS( "L2_B" ) ), Net( wxS( "L2_B" ) ), length, delay ) );
    CHECK_IU( length, XsMm( 40.0 ) );
}


// The skew tuner compares the P chain with the N chain: its readout is the DRC chain skew at
// Start() and stays so while the meander cannot change anything.
BOOST_AUTO_TEST_CASE( SkewPlacerReadsChainSkew )
{
    AddAcCoupledPair( *this );
    SetMode( XSIGNALS_MODE::AUTO );

    ROUTER_WORLD world( *this );
    PCB_TRACK*   track = TrackOn( *m_board, wxS( "TX_P" ) );
    PNS::ITEM*   startItem = world.m_router.GetWorld()->FindItemByParent( track );
    BOOST_REQUIRE( startItem );

    EXTRAS_PROBE<PNS::MEANDER_SKEW_PLACER> placer( &world.m_router );
    VECTOR2I                               start( (int) XsMm( 5.0 ), 0 );
    BOOST_REQUIRE( placer.Start( start, startItem ) );

    CHECK_IU( placer.TuningLengthResult(), XsMm( -0.6 ) );
    CHECK_IU( placer.Extras(), XsMm( 30.0 ) );

    // 0.2 mm leaves no room for a meander: the line keeps its length and so does the skew.
    placer.Move( start + VECTOR2I( (int) XsMm( 0.2 ), 0 ), nullptr );
    CHECK_IU( placer.TuningLengthResult(), XsMm( -0.6 ) );
}


// The diff-pair tuner splits the two chains' extras evenly between the legs.
BOOST_AUTO_TEST_CASE( DiffPairPlacerUsesMeanChainExtras )
{
    AddAcCoupledPair( *this );
    SetMode( XSIGNALS_MODE::AUTO );

    ROUTER_WORLD world( *this );
    PCB_TRACK*   track = TrackOn( *m_board, wxS( "TX_P" ) );
    PNS::ITEM*   startItem = world.m_router.GetWorld()->FindItemByParent( track );
    BOOST_REQUIRE( startItem );

    EXTRAS_PROBE<PNS::DP_MEANDER_PLACER> placer( &world.m_router );
    BOOST_REQUIRE( placer.Start( VECTOR2I( (int) XsMm( 5.0 ), 0 ), startItem ) );

    // The other members' copper only (29.0 and 27.6 mm): the tuning pattern already took the
    // bridges off the chain target, as for the single-track tuner.
    CHECK_IU( placer.Extras(), XsMm( ( 29.0 + 27.6 ) / 2 ) );
}


// xSignals Off: a plain pair with a stub on one leg gets the stock skew target (no offset for
// copper off the tuned line).
BOOST_AUTO_TEST_CASE( SkewPlacerOffModeHasNoOffset )
{
    // DP_P: 0 → 5 → 20 with a 3 mm stub down from the joint at x = 5; DP_N straight.
    EndPad( wxS( "U1" ), 0, 0, wxS( "DP_P" ) );
    EndPad( wxS( "U2" ), 20, 0, wxS( "DP_P" ) );
    Track( 0, 0, 5, 0, wxS( "DP_P" ) );
    PCB_TRACK* track = Track( 5, 0, 20, 0, wxS( "DP_P" ) );
    Track( 5, 0, 5, 3, wxS( "DP_P" ) );
    AddSeriesLine( { wxS( "DP_N" ) }, 1, {}, 20 );

    ROUTER_WORLD world( *this );
    PNS::ITEM*   startItem = world.m_router.GetWorld()->FindItemByParent( track );
    BOOST_REQUIRE( startItem );

    EXTRAS_PROBE<PNS::MEANDER_SKEW_PLACER> placer( &world.m_router );
    BOOST_REQUIRE( placer.Start( VECTOR2I( (int) XsMm( 10.0 ), 0 ), startItem ) );

    BOOST_CHECK_EQUAL( placer.Offset(), 0 );
}


namespace
{
MINOPTMAX<int> Target( std::optional<double> aMin, std::optional<double> aOpt, std::optional<double> aMax,
                       int64_t ( *aUnit )( double ) = XsMm )
{
    MINOPTMAX<int> target;

    if( aMin )
        target.SetMin( (int) aUnit( *aMin ) );

    if( aOpt )
        target.SetOpt( (int) aUnit( *aOpt ) );

    if( aMax )
        target.SetMax( (int) aUnit( *aMax ) );

    return target;
}
} // namespace


// Remaining = target − chain total; the target is opt, else the midpoint of min and max; with one
// bound only, the distance back inside it (0 when inside); no bounds, no row.
BOOST_AUTO_TEST_CASE( ChainRemainingArithmetic )
{
    std::optional<int64_t> r;

    r = ChainRemaining( XsMm( 60.5 ), Target( 60, 61, 62 ) );
    BOOST_REQUIRE( r );
    CHECK_IU( *r, XsMm( 0.5 ) );

    r = ChainRemaining( XsMm( 61.25 ), Target( 60, 61, 62 ) );
    BOOST_REQUIRE( r );
    CHECK_IU( *r, XsMm( -0.25 ) );

    r = ChainRemaining( XsMm( 60.5 ), Target( 60, std::nullopt, 62 ) );
    BOOST_REQUIRE( r );
    CHECK_IU( *r, XsMm( 0.5 ) );

    r = ChainRemaining( XsMm( 63 ), Target( std::nullopt, std::nullopt, 62 ) );
    BOOST_REQUIRE( r );
    CHECK_IU( *r, XsMm( -1.0 ) );

    r = ChainRemaining( XsMm( 61 ), Target( std::nullopt, std::nullopt, 62 ) );
    BOOST_REQUIRE( r );
    CHECK_IU( *r, 0 );

    r = ChainRemaining( XsMm( 59 ), Target( 60, std::nullopt, std::nullopt ) );
    BOOST_REQUIRE( r );
    CHECK_IU( *r, XsMm( 1.0 ) );

    r = ChainRemaining( XsMm( 61 ), Target( 60, std::nullopt, std::nullopt ) );
    BOOST_REQUIRE( r );
    CHECK_IU( *r, 0 );

    BOOST_CHECK( !ChainRemaining( XsMm( 61 ), MINOPTMAX<int>() ) );

    r = ChainRemaining( XsPs( 360 ), Target( std::nullopt, 363, std::nullopt, XsPs ) );
    BOOST_REQUIRE( r );
    CHECK_IU( *r, XsPs( 3 ) );
}


BOOST_AUTO_TEST_SUITE_END()
