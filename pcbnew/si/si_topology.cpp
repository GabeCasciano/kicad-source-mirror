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

#include <si/si_topology.h>

#include <algorithm>
#include <map>
#include <numeric>
#include <set>
#include <tuple>

#include <wx/intl.h>

#include <board.h>
#include <connectivity/connectivity_data.h>
#include <footprint.h>
#include <geometry/seg.h>
#include <geometry/shape_arc.h>
#include <geometry/shape_line_chain.h>
#include <geometry/shape_poly_set.h>
#include <length_delay_calculation/length_delay_calculation.h>
#include <netinfo.h>
#include <pad.h>
#include <pcb_track.h>
#include <string_utils.h>
#include <zone.h>


wxString SiPadName( const PAD& aPad )
{
    const FOOTPRINT* fp = aPad.GetParentFootprint();
    return ( fp ? fp->GetReference() : wxString( wxS( "?" ) ) ) + wxS( "-" ) + aPad.GetNumber();
}


int SI_TOPOLOGY::NodeForPad( const wxString& aRefPad ) const
{
    for( size_t i = 0; i < nodes.size(); ++i )
    {
        if( nodes[i].kind == SI_NODE_KIND::PAD && nodes[i].item
            && SiPadName( *static_cast<const PAD*>( nodes[i].item ) ) == aRefPad )
        {
            return (int) i;
        }
    }

    return -1;
}


namespace
{

const int SHORT_EDGE = 1000;    ///< nm: edges shorter than 1 µm are dropped
const int END_MATCH = 1000;     ///< nm: track ends this close are one node


/// One track, or the part of one between split points
struct PIECE
{
    const PCB_TRACK* item = nullptr;
    SHAPE_LINE_CHAIN chain;                 ///< start → end
    int              netCode = 0;
    PCB_LAYER_ID     layer = UNDEFINED_LAYER;
    int              width = 0;
    int              nodeA = -1, nodeB = -1;
    int              partner = -1;          ///< piece index (Task 9)
    int              gap = 0;
};


class TOPOLOGY_BUILDER
{
public:
    TOPOLOGY_BUILDER( const BOARD& aBoard, const std::vector<int>& aNetCodes ) :
            m_board( aBoard ),
            m_nets( aNetCodes )
    {
    }

    SI_TOPOLOGY Build( bool aDetectCoupling );

private:
    void collect();
    void addPadAndViaNodes();
    int  attach( const VECTOR2I& aPos, PCB_LAYER_ID aLayer, int aNetCode );
    int  padNodeAt( const VECTOR2I& aPos, PCB_LAYER_ID aLayer, int aNetCode ) const;
    int  viaNodeAt( const VECTOR2I& aPos, PCB_LAYER_ID aLayer, int aNetCode ) const;
    void splitAtJunctions();
    void clipAndMeasure( std::vector<SI_TOPO_EDGE>& aEdges );
    void simplify( std::vector<SI_TOPO_EDGE>& aEdges );
    void finish( std::vector<SI_TOPO_EDGE>& aEdges );
    void findUnreached();
    void zoneWarnings();

    const BOARD&            m_board;
    std::vector<int>        m_nets;
    std::vector<const PAD*> m_pads;
    std::vector<const PCB_VIA*> m_vias;
    std::vector<PIECE>      m_pieces;
    std::map<const PAD*, int>     m_padNode;
    std::map<const PCB_VIA*, int> m_viaNode;
    SI_TOPOLOGY             m_topo;
};


void TOPOLOGY_BUILDER::collect()
{
    std::shared_ptr<CONNECTIVITY_DATA> conn = m_board.GetConnectivity();

    for( int net : m_nets )
    {
        for( BOARD_CONNECTED_ITEM* item : conn->GetNetItems( net, { PCB_TRACE_T, PCB_ARC_T, PCB_VIA_T, PCB_PAD_T } ) )
        {
            switch( item->Type() )
            {
            case PCB_PAD_T: m_pads.push_back( static_cast<const PAD*>( item ) ); break;
            case PCB_VIA_T: m_vias.push_back( static_cast<const PCB_VIA*>( item ) ); break;

            case PCB_TRACE_T:
            case PCB_ARC_T:
            {
                const PCB_TRACK* track = static_cast<const PCB_TRACK*>( item );
                PIECE            piece;

                piece.item = track;
                piece.netCode = net;
                piece.layer = track->GetLayer();
                piece.width = track->GetWidth();

                if( item->Type() == PCB_ARC_T )
                {
                    const PCB_ARC* arc = static_cast<const PCB_ARC*>( track );
                    piece.chain = SHAPE_LINE_CHAIN( SHAPE_ARC( arc->GetStart(), arc->GetMid(), arc->GetEnd(), 0 ) );
                }
                else
                {
                    piece.chain.Append( track->GetStart() );
                    piece.chain.Append( track->GetEnd() );
                }

                m_pieces.push_back( std::move( piece ) );
                break;
            }

            default: break;
            }
        }
    }

    // A stable order (connectivity's isn't): pads by name, tracks and vias by position
    std::sort( m_pads.begin(), m_pads.end(),
               []( const PAD* a, const PAD* b )
               {
                   return StrNumCmp( SiPadName( *a ), SiPadName( *b ), true ) < 0;
               } );
}


void TOPOLOGY_BUILDER::addPadAndViaNodes()
{
    for( const PAD* pad : m_pads )
    {
        SI_TOPO_NODE node;
        node.kind = SI_NODE_KIND::PAD;
        node.item = pad;
        node.pos = pad->GetPosition();
        node.layer = pad->GetPrincipalLayer();
        node.netCode = pad->GetNetCode();
        m_padNode[pad] = (int) m_topo.nodes.size();
        m_topo.nodes.push_back( node );
    }

    for( const PCB_VIA* via : m_vias )
    {
        // A via inside a pad of its net is part of that pad's node
        int padNode = -1;

        for( PCB_LAYER_ID layer : via->GetLayerSet().CuStack() )
        {
            padNode = padNodeAt( via->GetPosition(), layer, via->GetNetCode() );

            if( padNode >= 0 )
                break;
        }

        if( padNode >= 0 )
        {
            m_topo.nodes[padNode].via = via;
            m_viaNode[via] = padNode;
            continue;
        }

        SI_TOPO_NODE node;
        node.kind = SI_NODE_KIND::VIA;
        node.item = via;
        node.via = via;
        node.pos = via->GetPosition();
        node.netCode = via->GetNetCode();
        m_viaNode[via] = (int) m_topo.nodes.size();
        m_topo.nodes.push_back( node );
    }
}


int TOPOLOGY_BUILDER::padNodeAt( const VECTOR2I& aPos, PCB_LAYER_ID aLayer, int aNetCode ) const
{
    int    best = -1;
    double bestDist = 0;

    for( const PAD* pad : m_pads )
    {
        if( pad->GetNetCode() != aNetCode || !pad->FlashLayer( aLayer ) )
            continue;

        if( !pad->GetEffectivePolygon( aLayer, ERROR_INSIDE )->Contains( aPos ) )
            continue;

        double dist = ( aPos - pad->GetPosition() ).EuclideanNorm();

        if( best < 0 || dist < bestDist )
        {
            best = m_padNode.at( pad );
            bestDist = dist;
        }
    }

    return best;
}


int TOPOLOGY_BUILDER::viaNodeAt( const VECTOR2I& aPos, PCB_LAYER_ID aLayer, int aNetCode ) const
{
    for( const PCB_VIA* via : m_vias )
    {
        if( via->GetNetCode() != aNetCode || !via->IsOnLayer( aLayer ) )
            continue;

        if( ( aPos - via->GetPosition() ).EuclideanNorm() <= via->GetWidth( aLayer ) / 2.0 )
            return m_viaNode.at( via );
    }

    return -1;
}


int TOPOLOGY_BUILDER::attach( const VECTOR2I& aPos, PCB_LAYER_ID aLayer, int aNetCode )
{
    int node = padNodeAt( aPos, aLayer, aNetCode );

    if( node < 0 )
        node = viaNodeAt( aPos, aLayer, aNetCode );

    if( node >= 0 )
        return node;

    // A track end: the junction node at that point (within END_MATCH), else a new one
    for( size_t i = 0; i < m_topo.nodes.size(); ++i )
    {
        const SI_TOPO_NODE& n = m_topo.nodes[i];

        if( n.kind == SI_NODE_KIND::JUNCTION && n.layer == aLayer && n.netCode == aNetCode
            && ( n.pos - aPos ).EuclideanNorm() <= END_MATCH )
        {
            return (int) i;
        }
    }

    SI_TOPO_NODE junction;
    junction.kind = SI_NODE_KIND::JUNCTION;
    junction.pos = aPos;
    junction.layer = aLayer;
    junction.netCode = aNetCode;
    m_topo.nodes.push_back( junction );
    return (int) m_topo.nodes.size() - 1;
}


void TOPOLOGY_BUILDER::splitAtJunctions()
{
    // Track ends lying on another track's interior split that track there (T-junctions)
    std::vector<PIECE> out;

    for( size_t i = 0; i < m_pieces.size(); ++i )
    {
        PIECE& p = m_pieces[i];

        if( p.item->Type() != PCB_TRACE_T )
        {
            out.push_back( p );
            continue;
        }

        SEG                                 seg( p.chain.CPoint( 0 ), p.chain.CLastPoint() );
        std::vector<std::pair<double, VECTOR2I>> splits;   // (position along seg, the other track's end)

        for( size_t j = 0; j < m_pieces.size(); ++j )
        {
            const PIECE& q = m_pieces[j];

            if( j == i || q.netCode != p.netCode || q.layer != p.layer )
                continue;

            for( const VECTOR2I& end : { q.chain.CPoint( 0 ), q.chain.CLastPoint() } )
            {
                if( ( end - seg.A ).EuclideanNorm() <= END_MATCH || ( end - seg.B ).EuclideanNorm() <= END_MATCH )
                    continue;

                if( seg.Distance( end ) > p.width / 2 )
                    continue;

                // an end in a pad or via belongs to it, not to this track
                if( padNodeAt( end, p.layer, p.netCode ) >= 0 || viaNodeAt( end, p.layer, p.netCode ) >= 0 )
                    continue;

                VECTOR2I proj = seg.NearestPoint( end );
                double   t = ( proj - seg.A ).EuclideanNorm();

                if( t <= END_MATCH || t >= seg.Length() - END_MATCH )
                    continue;

                splits.emplace_back( t, end );
            }
        }

        if( splits.empty() )
        {
            out.push_back( p );
            continue;
        }

        std::sort( splits.begin(), splits.end(),
                   []( const auto& a, const auto& b )
                   {
                       return a.first < b.first;
                   } );

        VECTOR2I from = seg.A;
        int      fromNode = -1;

        for( const auto& [t, end] : splits )
        {
            VECTOR2I proj = seg.NearestPoint( end );
            int      node = attach( end, p.layer, p.netCode );

            if( ( proj - from ).EuclideanNorm() <= END_MATCH )
                continue;   // two ends at one point

            PIECE part = p;
            part.chain.Clear();
            part.chain.Append( from );
            part.chain.Append( proj );
            part.nodeA = fromNode;
            part.nodeB = node;
            out.push_back( part );

            from = proj;
            fromNode = node;
        }

        PIECE last = p;
        last.chain.Clear();
        last.chain.Append( from );
        last.chain.Append( seg.B );
        last.nodeA = fromNode;
        last.nodeB = -1;
        out.push_back( last );
    }

    m_pieces = std::move( out );
}


void TOPOLOGY_BUILDER::clipAndMeasure( std::vector<SI_TOPO_EDGE>& aEdges )
{
    for( PIECE& p : m_pieces )
    {
        if( p.nodeA < 0 )
            p.nodeA = attach( p.chain.CPoint( 0 ), p.layer, p.netCode );

        if( p.nodeB < 0 )
            p.nodeB = attach( p.chain.CLastPoint(), p.layer, p.netCode );
    }

    for( size_t i = 0; i < m_pieces.size(); ++i )
    {
        PIECE&           p = m_pieces[i];
        SHAPE_LINE_CHAIN chain = p.chain;

        // As the length tuner: the part inside a pad or via counts from its centre
        for( int nodeIdx : { p.nodeA, p.nodeB } )
        {
            const SI_TOPO_NODE& node = m_topo.nodes[nodeIdx];

            if( chain.PointCount() < 2 )
                break;

            if( node.kind == SI_NODE_KIND::PAD )
                LENGTH_DELAY_CALCULATION::OptimiseTraceInPad( chain, static_cast<const PAD*>( node.item ),
                                                              p.layer );

            if( node.via && chain.PointCount() >= 2 )
                LENGTH_DELAY_CALCULATION::OptimiseTraceInVia( chain, node.via, p.layer );
        }

        SI_TOPO_EDGE edge;
        edge.a = p.nodeA;
        edge.b = p.nodeB;
        edge.netCode = p.netCode;
        edge.layer = p.layer;
        edge.width = p.width;
        edge.length = chain.Length();
        edge.partner = p.partner;
        edge.gap = p.gap;
        edge.items.push_back( p.item );
        aEdges.push_back( edge );
    }
}


void TOPOLOGY_BUILDER::simplify( std::vector<SI_TOPO_EDGE>& aEdges )
{
    std::vector<bool> edgeAlive( aEdges.size(), true );
    std::vector<int>  nodeOf( m_topo.nodes.size() );
    std::iota( nodeOf.begin(), nodeOf.end(), 0 );

    auto find = [&]( int aNode )
    {
        while( nodeOf[aNode] != aNode )
            aNode = nodeOf[aNode] = nodeOf[nodeOf[aNode]];

        return aNode;
    };

    auto isTrackEnd = [&]( int aNode )
    {
        return m_topo.nodes[aNode].kind == SI_NODE_KIND::JUNCTION;
    };

    // Self-loops (a track inside one pad) and edges shorter than 1 µm go; a short edge's ends
    // become one node (a pad or via keeps its identity).  Their tracks join a neighbouring edge.
    std::map<int, std::vector<const PCB_TRACK*>> orphans;

    for( size_t i = 0; i < aEdges.size(); ++i )
    {
        int a = find( aEdges[i].a );
        int b = find( aEdges[i].b );

        if( a == b )
        {
            edgeAlive[i] = false;
            orphans[a].insert( orphans[a].end(), aEdges[i].items.begin(), aEdges[i].items.end() );
            continue;
        }

        if( aEdges[i].length < SHORT_EDGE && aEdges[i].partner < 0 && ( isTrackEnd( a ) || isTrackEnd( b ) ) )
        {
            edgeAlive[i] = false;

            if( isTrackEnd( b ) )
                nodeOf[b] = a;
            else
                nodeOf[a] = b;

            int kept = find( a );
            orphans[kept].insert( orphans[kept].end(), aEdges[i].items.begin(), aEdges[i].items.end() );
        }
    }

    for( size_t i = 0; i < aEdges.size(); ++i )
    {
        aEdges[i].a = find( aEdges[i].a );
        aEdges[i].b = find( aEdges[i].b );

        if( edgeAlive[i] && aEdges[i].a == aEdges[i].b )
        {
            edgeAlive[i] = false;
            orphans[aEdges[i].a].insert( orphans[aEdges[i].a].end(), aEdges[i].items.begin(),
                                         aEdges[i].items.end() );
        }
    }

    for( auto& [node, items] : orphans )
    {
        int n = find( node );

        for( size_t i = 0; i < aEdges.size(); ++i )
        {
            if( edgeAlive[i] && ( aEdges[i].a == n || aEdges[i].b == n ) )
            {
                aEdges[i].items.insert( aEdges[i].items.end(), items.begin(), items.end() );
                break;
            }
        }
    }

    // Join runs through degree-2 track-end nodes with the same layer, width, net and no coupling
    bool changed = true;

    while( changed )
    {
        changed = false;
        std::map<int, std::vector<int>> incident;

        for( size_t i = 0; i < aEdges.size(); ++i )
        {
            if( edgeAlive[i] )
            {
                incident[aEdges[i].a].push_back( (int) i );
                incident[aEdges[i].b].push_back( (int) i );
            }
        }

        for( const auto& [node, list] : incident )
        {
            if( list.size() != 2 || !isTrackEnd( node ) )
                continue;

            SI_TOPO_EDGE& e1 = aEdges[list[0]];
            SI_TOPO_EDGE& e2 = aEdges[list[1]];

            if( list[0] == list[1] || e1.layer != e2.layer || e1.width != e2.width || e1.netCode != e2.netCode
                || e1.partner >= 0 || e2.partner >= 0 )
            {
                continue;
            }

            int other1 = e1.a == node ? e1.b : e1.a;
            int other2 = e2.a == node ? e2.b : e2.a;

            if( other1 == other2 )
                continue;   // a loop

            // e1 becomes other1 → other2
            e1.a = other1;
            e1.b = other2;
            e1.length += e2.length;
            e1.items.insert( e1.items.end(), e2.items.begin(), e2.items.end() );
            edgeAlive[list[1]] = false;
            changed = true;
            break;
        }
    }

    std::vector<SI_TOPO_EDGE> kept;

    for( size_t i = 0; i < aEdges.size(); ++i )
    {
        if( edgeAlive[i] )
            kept.push_back( aEdges[i] );
    }

    aEdges = std::move( kept );
}


void TOPOLOGY_BUILDER::finish( std::vector<SI_TOPO_EDGE>& aEdges )
{
    // Keep pads, vias and the track-end nodes still in use; renumber
    std::vector<int> degree( m_topo.nodes.size(), 0 );

    for( const SI_TOPO_EDGE& e : aEdges )
    {
        ++degree[e.a];
        ++degree[e.b];
    }

    std::vector<int>          newIndex( m_topo.nodes.size(), -1 );
    std::vector<SI_TOPO_NODE> nodes;

    for( size_t i = 0; i < m_topo.nodes.size(); ++i )
    {
        SI_TOPO_NODE node = m_topo.nodes[i];

        if( node.kind == SI_NODE_KIND::JUNCTION )
        {
            if( degree[i] == 0 )
                continue;

            if( degree[i] == 1 )
                node.kind = SI_NODE_KIND::OPEN;
        }

        node.edges.clear();
        newIndex[i] = (int) nodes.size();
        nodes.push_back( node );
    }

    for( size_t i = 0; i < aEdges.size(); ++i )
    {
        aEdges[i].a = newIndex[aEdges[i].a];
        aEdges[i].b = newIndex[aEdges[i].b];
        nodes[aEdges[i].a].edges.push_back( (int) i );
        nodes[aEdges[i].b].edges.push_back( (int) i );
    }

    m_topo.nodes = std::move( nodes );
    m_topo.edges = std::move( aEdges );
}


void TOPOLOGY_BUILDER::findUnreached()
{
    std::vector<int> comp( m_topo.nodes.size() );
    std::iota( comp.begin(), comp.end(), 0 );

    std::function<int( int )> find = [&]( int aNode )
    {
        return comp[aNode] == aNode ? aNode : comp[aNode] = find( comp[aNode] );
    };

    for( const SI_TOPO_EDGE& e : m_topo.edges )
        comp[find( e.a )] = find( e.b );

    for( int net : m_nets )
    {
        // The component with the most pads of this net is the net; the rest are unreached
        std::map<int, int>      padCount;
        std::vector<const PAD*> pads;

        for( const SI_TOPO_NODE& node : m_topo.nodes )
        {
            if( node.kind == SI_NODE_KIND::PAD && node.netCode == net )
                pads.push_back( static_cast<const PAD*>( node.item ) );
        }

        int main = -1;

        for( size_t i = 0; i < m_topo.nodes.size(); ++i )
        {
            const SI_TOPO_NODE& node = m_topo.nodes[i];

            if( node.kind != SI_NODE_KIND::PAD || node.netCode != net )
                continue;

            int c = find( (int) i );

            if( ++padCount[c] > ( main < 0 ? 0 : padCount[main] ) )
                main = c;
        }

        for( size_t i = 0; i < m_topo.nodes.size(); ++i )
        {
            const SI_TOPO_NODE& node = m_topo.nodes[i];

            if( node.kind == SI_NODE_KIND::PAD && node.netCode == net && find( (int) i ) != main )
                m_topo.unreachedPads.push_back( static_cast<const PAD*>( node.item ) );
        }
    }
}


void TOPOLOGY_BUILDER::zoneWarnings()
{
    std::set<int> warned;

    auto check = [&]( const ZONE* aZone )
    {
        if( aZone->GetIsRuleArea() || aZone->IsTeardropArea() || !aZone->IsOnCopperLayer() )
            return;

        int net = aZone->GetNetCode();

        if( std::find( m_nets.begin(), m_nets.end(), net ) == m_nets.end() || !warned.insert( net ).second )
            return;

        m_topo.warnings.push_back( wxString::Format( _( "Copper zone on %s ignored" ), aZone->GetNetname() ) );
    };

    for( const ZONE* zone : m_board.Zones() )
        check( zone );

    for( const FOOTPRINT* fp : m_board.Footprints() )
    {
        for( const ZONE* zone : fp->Zones() )
            check( zone );
    }
}


SI_TOPOLOGY TOPOLOGY_BUILDER::Build( bool aDetectCoupling )
{
    collect();
    addPadAndViaNodes();
    splitAtJunctions();

    std::vector<SI_TOPO_EDGE> edges;
    clipAndMeasure( edges );
    simplify( edges );
    finish( edges );
    findUnreached();
    zoneWarnings();

    return std::move( m_topo );
}

} // namespace


SI_TOPOLOGY SiBuildTopology( const BOARD& aBoard, const std::vector<int>& aNetCodes, bool aDetectCoupling )
{
    TOPOLOGY_BUILDER builder( aBoard, aNetCodes );
    return builder.Build( aDetectCoupling );
}
