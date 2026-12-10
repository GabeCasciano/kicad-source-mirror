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
 * kicad-custom SI reflection analysis: a routed net as a graph of pads, vias, junctions and
 * runs (fixture qa/data/pcbnew/si/si_topology, written by make_fixtures.py there).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <pcbnew_utils/board_test_utils.h>

#include <board.h>
#include <footprint.h>
#include <netinfo.h>
#include <pad.h>
#include <pcb_track.h>
#include <settings/settings_manager.h>

#include <si/si_topology.h>


namespace
{

const int UM = 1000;      // nm
const int MM = 1000000;   // nm

struct SI_TOPOLOGY_FIXTURE
{
    SI_TOPOLOGY_FIXTURE() { KI_TEST::LoadBoard( m_settingsManager, wxS( "si/si_topology" ), m_board ); }

    int NetCode( const wxString& aNet )
    {
        NETINFO_ITEM* net = m_board->FindNet( aNet );
        BOOST_REQUIRE_MESSAGE( net, "no net " << aNet );
        return net->GetNetCode();
    }

    SI_TOPOLOGY Build( const wxString& aNet, bool aCoupling = false )
    {
        return SiBuildTopology( *m_board, { NetCode( aNet ) }, aCoupling );
    }

    SI_TOPOLOGY BuildPair( bool aCoupling )
    {
        return SiBuildTopology( *m_board, { NetCode( wxS( "DP_P" ) ), NetCode( wxS( "DP_N" ) ) }, aCoupling );
    }

    SETTINGS_MANAGER       m_settingsManager;
    std::unique_ptr<BOARD> m_board;
};


int countNodes( const SI_TOPOLOGY& aTopo, SI_NODE_KIND aKind )
{
    int n = 0;

    for( const SI_TOPO_NODE& node : aTopo.nodes )
    {
        if( node.kind == aKind )
            ++n;
    }

    return n;
}


std::vector<int64_t> sortedLengths( const SI_TOPOLOGY& aTopo, int aNetCode = -1 )
{
    std::vector<int64_t> out;

    for( const SI_TOPO_EDGE& edge : aTopo.edges )
    {
        if( aNetCode < 0 || edge.netCode == aNetCode )
            out.push_back( edge.length );
    }

    std::sort( out.begin(), out.end() );
    return out;
}

} // namespace


BOOST_FIXTURE_TEST_SUITE( SiTopology, SI_TOPOLOGY_FIXTURE )


BOOST_AUTO_TEST_CASE( Straight )
{
    SI_TOPOLOGY t = Build( wxS( "STRAIGHT" ) );

    BOOST_CHECK_EQUAL( countNodes( t, SI_NODE_KIND::PAD ), 2 );
    BOOST_REQUIRE_EQUAL( t.edges.size(), 1u );
    BOOST_CHECK_LE( std::abs( t.edges[0].length - 100 * (int64_t) MM ), UM );
    BOOST_CHECK_EQUAL( t.edges[0].width, 200 * UM );
    BOOST_CHECK_EQUAL( t.edges[0].layer, F_Cu );
    BOOST_CHECK_GE( t.NodeForPad( wxS( "R1-1" ) ), 0 );
    BOOST_CHECK_GE( t.NodeForPad( wxS( "R2-1" ) ), 0 );
    BOOST_CHECK_EQUAL( t.NodeForPad( wxS( "R2-2" ) ), -1 );
    BOOST_CHECK( t.unreachedPads.empty() );
    BOOST_CHECK( t.warnings.empty() );
}


BOOST_AUTO_TEST_CASE( BentRunMerged )
{
    SI_TOPOLOGY t = Build( wxS( "BENT" ) );

    BOOST_REQUIRE_EQUAL( t.edges.size(), 1u );
    BOOST_CHECK_LE( std::abs( (double) t.edges[0].length - ( 50.0 + 30 * std::sqrt( 2.0 ) + 30.0 ) * MM ), UM );
    BOOST_CHECK_EQUAL( t.edges[0].items.size(), 4u );
}


BOOST_AUTO_TEST_CASE( ZeroLengthDropped )
{
    for( const wxString& net : { wxS( "BENT" ), wxS( "STRAIGHT" ), wxS( "VIA" ), wxS( "TEE" ), wxS( "NECK" ) } )
    {
        for( const SI_TOPO_EDGE& edge : Build( net ).edges )
            BOOST_CHECK_GE( edge.length, UM );
    }
}


BOOST_AUTO_TEST_CASE( ArcLength )
{
    SI_TOPOLOGY t = Build( wxS( "ARC" ) );

    BOOST_REQUIRE_EQUAL( t.edges.size(), 1u );
    BOOST_CHECK_LE( std::abs( (double) t.edges[0].length - M_PI / 2 * 10 * MM ), UM );
}


BOOST_AUTO_TEST_CASE( ViaSplitsLayers )
{
    SI_TOPOLOGY t = Build( wxS( "VIA" ) );

    BOOST_CHECK_EQUAL( countNodes( t, SI_NODE_KIND::VIA ), 2 );
    BOOST_REQUIRE_EQUAL( t.edges.size(), 3u );

    std::map<int64_t, PCB_LAYER_ID> byLength;

    for( const SI_TOPO_EDGE& edge : t.edges )
        byLength[( edge.length + MM / 2 ) / MM] = edge.layer;

    BOOST_CHECK_EQUAL( byLength[30], F_Cu );
    BOOST_CHECK_EQUAL( byLength[40], In2_Cu );
    BOOST_CHECK_EQUAL( byLength[10], F_Cu );

    for( const SI_TOPO_NODE& node : t.nodes )
    {
        if( node.kind == SI_NODE_KIND::VIA )
        {
            BOOST_CHECK( node.via != nullptr );
            BOOST_CHECK_EQUAL( node.edges.size(), 2u );
        }
    }

    for( const SI_TOPO_EDGE& edge : t.edges )
        BOOST_CHECK_LE( std::abs( edge.length - ( edge.length + MM / 2 ) / MM * MM ), UM );
}


BOOST_AUTO_TEST_CASE( TeeSplitsTrunk )
{
    SI_TOPOLOGY t = Build( wxS( "TEE" ) );

    std::vector<int64_t> lengths = sortedLengths( t );
    BOOST_REQUIRE_EQUAL( lengths.size(), 3u );
    BOOST_CHECK_LE( std::abs( lengths[0] - 10 * (int64_t) MM ), UM );
    BOOST_CHECK_LE( std::abs( lengths[1] - 20 * (int64_t) MM ), UM );
    BOOST_CHECK_LE( std::abs( lengths[2] - 30 * (int64_t) MM ), UM );

    BOOST_REQUIRE_EQUAL( countNodes( t, SI_NODE_KIND::JUNCTION ), 1 );

    for( const SI_TOPO_NODE& node : t.nodes )
    {
        if( node.kind == SI_NODE_KIND::JUNCTION )
        {
            BOOST_CHECK_EQUAL( node.edges.size(), 3u );
            BOOST_CHECK_EQUAL( node.pos, VECTOR2I( 20 * MM, 30 * MM ) );
        }
    }
}


BOOST_AUTO_TEST_CASE( NeckDownWidths )
{
    SI_TOPOLOGY t = Build( wxS( "NECK" ) );
    BOOST_REQUIRE_EQUAL( t.edges.size(), 3u );

    std::map<int, int64_t> byWidth;     // the two 0.3 mm edges are both 40 mm
    int                    wide = 0;

    for( const SI_TOPO_EDGE& edge : t.edges )
    {
        byWidth[edge.width] = edge.length;
        wide += edge.width == 300 * UM;
    }

    BOOST_CHECK_EQUAL( wide, 2 );
    BOOST_CHECK_LE( std::abs( byWidth[300 * UM] - 40 * (int64_t) MM ), UM );
    BOOST_CHECK_LE( std::abs( byWidth[150 * UM] - 5 * (int64_t) MM ), UM );
}


BOOST_AUTO_TEST_CASE( DanglingStubOpen )
{
    SI_TOPOLOGY t = Build( wxS( "STUB" ) );

    BOOST_CHECK_EQUAL( countNodes( t, SI_NODE_KIND::PAD ), 1 );
    BOOST_CHECK_EQUAL( countNodes( t, SI_NODE_KIND::OPEN ), 1 );
    BOOST_REQUIRE_EQUAL( t.edges.size(), 1u );
    BOOST_CHECK_LE( std::abs( t.edges[0].length - 20 * (int64_t) MM ), UM );
}


BOOST_AUTO_TEST_CASE( ViaInPadMerges )
{
    SI_TOPOLOGY t = Build( wxS( "VIP" ) );

    BOOST_REQUIRE_EQUAL( t.edges.size(), 1u );
    BOOST_CHECK_EQUAL( t.edges[0].layer, In2_Cu );
    BOOST_CHECK_EQUAL( countNodes( t, SI_NODE_KIND::VIA ), 0 );
    BOOST_CHECK_EQUAL( countNodes( t, SI_NODE_KIND::PAD ), 2 );

    for( const SI_TOPO_NODE& node : t.nodes )
    {
        if( node.kind == SI_NODE_KIND::PAD )
            BOOST_CHECK( node.via != nullptr );
    }
}


BOOST_AUTO_TEST_CASE( UnroutedPadReported )
{
    SI_TOPOLOGY t = Build( wxS( "UNROUTED" ) );

    BOOST_REQUIRE_EQUAL( t.unreachedPads.size(), 1u );
    wxString name = t.unreachedPads[0]->GetParentFootprint()->GetReference();
    BOOST_CHECK( name == wxS( "R16" ) || name == wxS( "R17" ) );
}


BOOST_AUTO_TEST_CASE( ZonesIgnored )
{
    SI_TOPOLOGY t = Build( wxS( "ZONED" ) );

    BOOST_REQUIRE_EQUAL( t.warnings.size(), 1u );
    BOOST_CHECK( t.warnings[0].Contains( wxS( "ZONED" ) ) );
    BOOST_REQUIRE_EQUAL( t.edges.size(), 1u );
    BOOST_CHECK_LE( std::abs( t.edges[0].length - 100 * (int64_t) MM ), UM );
}

BOOST_AUTO_TEST_CASE( DiffPairCoupledSpan )
{
    SI_TOPOLOGY t = BuildPair( true );
    int         p = NetCode( wxS( "DP_P" ) );
    int         n = NetCode( wxS( "DP_N" ) );
    int         coupled = 0;

    for( const SI_TOPO_EDGE& edge : t.edges )
    {
        if( edge.netCode != p || edge.partner < 0 )
            continue;

        ++coupled;
        BOOST_REQUIRE_LT( edge.partner, (int) t.edges.size() );
        const SI_TOPO_EDGE& other = t.edges[edge.partner];

        BOOST_CHECK_EQUAL( other.netCode, n );
        BOOST_CHECK_EQUAL( other.partner, &edge - t.edges.data() );
        BOOST_CHECK_LE( std::abs( edge.length - 50 * (int64_t) MM ), UM );
        BOOST_CHECK_LE( std::abs( other.length - 50 * (int64_t) MM ), UM );
        BOOST_CHECK_LE( std::abs( edge.gap - 150 * UM ), UM );
        BOOST_CHECK_LE( std::abs( other.gap - 150 * UM ), UM );
    }

    BOOST_CHECK_EQUAL( coupled, 1 );

    std::vector<int64_t> pFree, nFree;

    for( const SI_TOPO_EDGE& edge : t.edges )
    {
        if( edge.partner < 0 )
            ( edge.netCode == p ? pFree : nFree ).push_back( edge.length );
    }

    BOOST_REQUIRE_EQUAL( pFree.size(), 1u );
    BOOST_REQUIRE_EQUAL( nFree.size(), 1u );
    BOOST_CHECK_LE( std::abs( pFree[0] - 5 * (int64_t) MM ), UM );
    BOOST_CHECK_LE( std::abs( nFree[0] - 4650 * (int64_t) UM ), UM );
    BOOST_CHECK( t.unreachedPads.empty() );
}


BOOST_AUTO_TEST_CASE( CouplingOffKeepsRuns )
{
    SI_TOPOLOGY t = BuildPair( false );
    int         p = NetCode( wxS( "DP_P" ) );

    std::vector<int64_t> lengths = sortedLengths( t, p );
    BOOST_REQUIRE_EQUAL( lengths.size(), 1u );
    BOOST_CHECK_LE( std::abs( lengths[0] - 55 * (int64_t) MM ), UM );

    for( const SI_TOPO_EDGE& edge : t.edges )
        BOOST_CHECK_EQUAL( edge.partner, -1 );
}

/// Two quarter arcs about (0,0) of radius 10 mm and 10 mm + aDr, the second about (aShift, 0)
static std::unique_ptr<BOARD> arcPair( int aDr, int aShift )
{
    auto board = std::make_unique<BOARD>();
    int  code = 1;

    for( int r : { 10 * MM, 10 * MM + aDr } )
    {
        NETINFO_ITEM* net = new NETINFO_ITEM( board.get(), r == 10 * MM ? wxS( "AP" ) : wxS( "AN" ), code++ );
        board->Add( net );

        VECTOR2I c( r == 10 * MM ? 0 : aShift, 0 );
        PCB_ARC* arc = new PCB_ARC( board.get() );
        arc->SetStart( c + VECTOR2I( r, 0 ) );
        arc->SetMid( c + VECTOR2I( KiROUND( r * M_SQRT1_2 ), KiROUND( r * M_SQRT1_2 ) ) );
        arc->SetEnd( c + VECTOR2I( 0, r ) );
        arc->SetWidth( 200 * UM );
        arc->SetLayer( F_Cu );
        arc->SetNet( net );
        board->Add( arc );
    }

    board->BuildConnectivity();
    return board;
}


BOOST_AUTO_TEST_CASE( ConcentricArcsCouple )
{
    std::unique_ptr<BOARD> board = arcPair( 350 * UM, 0 );
    SI_TOPOLOGY            t = SiBuildTopology( *board, { 1, 2 }, true );

    BOOST_REQUIRE_EQUAL( t.edges.size(), 2u );

    for( const SI_TOPO_EDGE& edge : t.edges )
    {
        BOOST_CHECK_GE( edge.partner, 0 );
        BOOST_CHECK_LE( std::abs( edge.gap - 150 * UM ), UM );
    }

    const SI_TOPO_EDGE& inner = t.edges[0].netCode == 1 ? t.edges[0] : t.edges[1];
    BOOST_CHECK_LE( std::abs( (double) inner.length - M_PI / 2 * 10 * MM ), 2 * UM );

    std::unique_ptr<BOARD> shifted = arcPair( 350 * UM, 20 * UM );

    for( const SI_TOPO_EDGE& edge : SiBuildTopology( *shifted, { 1, 2 }, true ).edges )
        BOOST_CHECK_EQUAL( edge.partner, -1 );
}


BOOST_AUTO_TEST_SUITE_END()
