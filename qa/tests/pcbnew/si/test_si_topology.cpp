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


BOOST_AUTO_TEST_SUITE_END()
