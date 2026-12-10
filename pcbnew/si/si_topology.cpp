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
#include <cmath>
#include <functional>
#include <map>
#include <numeric>
#include <set>
#include <tuple>

#include <wx/intl.h>

#include <board.h>
#include <connectivity/connectivity_data.h>
#include <drc/diff_pair_coupling_geometry.h>
#include <drc/drc_engine.h>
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
#include <xsignals/net_chains.h>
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

const int    MIN_COUPLED = 100000;     ///< nm: shorter facing parts don't couple
const double MAX_GAP_RATIO = 3.0;      ///< coupled when gap <= 3 x the wider width
const double PARALLEL_SIN = std::sin( M_PI / 180.0 );   ///< segments within 1° are parallel
const int    CONCENTRIC = 1000;        ///< nm: arcs couple only about one centre


/// One track, or the part of one between split points
struct PIECE
{
    const PCB_TRACK* item = nullptr;
    SHAPE_LINE_CHAIN chain;                 ///< start → end
    int              netCode = 0;
    PCB_LAYER_ID     layer = UNDEFINED_LAYER;
    int              width = 0;
    int              nodeA = -1, nodeB = -1;
    int              partner = -1;          ///< piece index of the coupled piece
    int              gap = 0;
};


/// The part [s0, s1] (distance along the piece from its start) of a piece coupled to another
struct COUPLING
{
    int    piece = -1;
    double s0 = 0, s1 = 0;
    int    id = -1;
    int    gap = 0;
};


/// A piece's arc as centre, radius, start angle, direction (+1 or -1, plain atan2 angles) and sweep
struct ARC_FRAME
{
    VECTOR2D c;
    double   r = 0, start = 0, dir = 1, sweep = 0;

    explicit ARC_FRAME( const SHAPE_ARC& aArc ) :
            c( aArc.GetCenter() ),
            r( aArc.GetRadius() )
    {
        start = angleOf( aArc.GetP0() );
        double mid = norm( angleOf( aArc.GetArcMid() ) - start );
        double end = norm( angleOf( aArc.GetP1() ) - start );

        dir = mid < end ? 1 : -1;
        sweep = dir > 0 ? end : 2 * M_PI - end;
    }

    static double norm( double a )
    {
        a = std::fmod( a, 2 * M_PI );
        return a < 0 ? a + 2 * M_PI : a;
    }

    double angleOf( const VECTOR2I& p ) const { return std::atan2( p.y - c.y, p.x - c.x ); }

    /// Distance along the arc from its start to @a p's angle (the nearer end when outside)
    double DistanceTo( const VECTOR2I& p ) const
    {
        double a = norm( dir * ( angleOf( p ) - start ) );

        if( a > sweep )
            a = ( a - sweep < 2 * M_PI - a ) ? sweep : 0;

        return a * r;
    }

    VECTOR2I At( double s ) const
    {
        double t = start + dir * s / r;
        return KiROUND( c + VECTOR2D( std::cos( t ), std::sin( t ) ) * r );
    }
};


/// Distance along a piece's track (a segment or one arc) from its start to the point nearest @a aPt
double distanceAlong( const PIECE& aPiece, const VECTOR2I& aPt )
{
    if( aPiece.chain.ArcCount() > 0 )
        return ARC_FRAME( aPiece.chain.Arc( 0 ) ).DistanceTo( aPt );

    VECTOR2D a = aPiece.chain.CPoint( 0 );
    VECTOR2D d = VECTOR2D( aPiece.chain.CLastPoint() ) - a;
    double   len = d.EuclideanNorm();

    return len <= 0 ? 0 : std::clamp( ( VECTOR2D( aPt ) - a ).Dot( d ) / len, 0.0, len );
}


double pieceLength( const PIECE& aPiece )
{
    if( aPiece.chain.ArcCount() > 0 )
    {
        ARC_FRAME f( aPiece.chain.Arc( 0 ) );
        return f.sweep * f.r;
    }

    return ( VECTOR2D( aPiece.chain.CLastPoint() ) - VECTOR2D( aPiece.chain.CPoint( 0 ) ) ).EuclideanNorm();
}


/// The part [s0, s1] of a piece's track
SHAPE_LINE_CHAIN subChain( const PIECE& aPiece, double aS0, double aS1 )
{
    SHAPE_LINE_CHAIN out;

    if( aPiece.chain.ArcCount() > 0 )
    {
        ARC_FRAME f( aPiece.chain.Arc( 0 ) );
        out.Append( SHAPE_ARC( f.At( aS0 ), f.At( ( aS0 + aS1 ) / 2 ), f.At( aS1 ), 0 ) );
        return out;
    }

    VECTOR2D a = aPiece.chain.CPoint( 0 );
    VECTOR2D b = aPiece.chain.CLastPoint();
    double   len = ( b - a ).EuclideanNorm();

    auto at = [&]( double s )
    {
        return len <= 0 ? KiROUND( a ) : KiROUND( a + ( b - a ) * ( s / len ) );
    };

    out.Append( at( aS0 ) );
    out.Append( at( aS1 ) );
    return out;
}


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
    int  junctionAt( const VECTOR2I& aPos, PCB_LAYER_ID aLayer, int aNetCode );
    int  padNodeAt( const VECTOR2I& aPos, PCB_LAYER_ID aLayer, int aNetCode ) const;
    int  viaNodeAt( const VECTOR2I& aPos, PCB_LAYER_ID aLayer, int aNetCode ) const;
    void splitAtJunctions();
    void splitCoupled();
    void findPartners();
    void findCouplings( std::vector<COUPLING>& aOut );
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
    std::set<std::pair<int, int>> m_partners;   ///< (P-like, N-like) nets whose runs couple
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

    // A stable order (connectivity's isn't): pads by name, tracks and vias by net and position
    std::sort( m_pads.begin(), m_pads.end(),
               []( const PAD* a, const PAD* b )
               {
                   return StrNumCmp( SiPadName( *a ), SiPadName( *b ), true ) < 0;
               } );

    auto netIndex = [&]( int aNetCode )
    {
        return std::find( m_nets.begin(), m_nets.end(), aNetCode ) - m_nets.begin();
    };

    std::sort( m_vias.begin(), m_vias.end(),
               [&]( const PCB_VIA* a, const PCB_VIA* b )
               {
                   return std::make_tuple( netIndex( a->GetNetCode() ), a->GetPosition().x, a->GetPosition().y )
                          < std::make_tuple( netIndex( b->GetNetCode() ), b->GetPosition().x, b->GetPosition().y );
               } );

    std::sort( m_pieces.begin(), m_pieces.end(),
               [&]( const PIECE& a, const PIECE& b )
               {
                   auto key = [&]( const PIECE& p )
                   {
                       return std::make_tuple( netIndex( p.netCode ), (int) p.layer, p.chain.CPoint( 0 ).x,
                                               p.chain.CPoint( 0 ).y, p.chain.CLastPoint().x,
                                               p.chain.CLastPoint().y );
                   };

                   return key( a ) < key( b );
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

    return junctionAt( aPos, aLayer, aNetCode );
}


int TOPOLOGY_BUILDER::junctionAt( const VECTOR2I& aPos, PCB_LAYER_ID aLayer, int aNetCode )
{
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


void TOPOLOGY_BUILDER::findPartners()
{
    // Two nets: the pair asked for.  More (a pair's chains through series parts): nets at the
    // same place in feature 4's coupled chains, or named as a pair (DP_P / DP_N)
    if( m_nets.size() == 2 )
    {
        m_partners.insert( { m_nets[0], m_nets[1] } );
        return;
    }

    const NET_CHAINS& chains = m_board.GetNetChains();

    for( int a : m_nets )
    {
        for( int b : m_nets )
        {
            if( a == b || m_partners.count( { b, a } ) )
                continue;

            const NET_CHAIN* ca = chains.ForNet( a );
            const NET_CHAIN* cb = chains.ForNet( b );

            if( ca && cb && chains.Coupled( *ca ) == cb && ca->members.size() == cb->members.size() )
            {
                for( size_t i = 0; i < ca->members.size(); ++i )
                {
                    if( ca->members[i] && cb->members[i] && ca->members[i]->GetNetCode() == a
                        && cb->members[i]->GetNetCode() == b )
                    {
                        m_partners.insert( { a, b } );
                    }
                }
            }

            const NETINFO_ITEM* na = m_board.FindNet( a );
            wxString            complement, base;

            if( na && DRC_ENGINE::MatchDpSuffix( na->GetNetname(), complement, base ) != 0 )
            {
                const NETINFO_ITEM* nb = m_board.FindNet( b );

                if( nb && nb->GetNetname() == complement )
                    m_partners.insert( { a, b } );
            }
        }
    }
}


void TOPOLOGY_BUILDER::findCouplings( std::vector<COUPLING>& aOut )
{
    struct COUPLING_CANDIDATE
    {
        COUPLING p, n;
        double   length;
    };

    std::vector<COUPLING_CANDIDATE> candidates;

    for( size_t i = 0; i < m_pieces.size(); ++i )
    {
        const PIECE& p = m_pieces[i];

        for( size_t j = 0; j < m_pieces.size(); ++j )
        {
            const PIECE& n = m_pieces[j];

            if( n.layer != p.layer || !m_partners.count( { p.netCode, n.netCode } ) )
                continue;

            bool pArc = p.chain.ArcCount() > 0;
            bool nArc = n.chain.ArcCount() > 0;

            if( pArc != nArc )
                continue;

            COUPLING_CANDIDATE c;
            int       maxGap = KiROUND( MAX_GAP_RATIO * std::max( p.width, n.width ) );
            double    gap = 0;

            if( !pArc )
            {
                SEG      ps( p.chain.CPoint( 0 ), p.chain.CLastPoint() );
                SEG      ns( n.chain.CPoint( 0 ), n.chain.CLastPoint() );
                VECTOR2D dp = VECTOR2D( ps.B - ps.A );
                VECTOR2D dn = VECTOR2D( ns.B - ns.A );

                if( dp.EuclideanNorm() <= 0 || dn.EuclideanNorm() <= 0 )
                    continue;

                if( std::abs( dp.Cross( dn ) ) > PARALLEL_SIN * dp.EuclideanNorm() * dn.EuclideanNorm() )
                    continue;

                SEG pClip, nClip;

                if( !DiffPairCommonParallelProjection( ps, ns, pClip, nClip ) || pClip.Length() < MIN_COUPLED )
                    continue;

                VECTOR2I mid = ( pClip.A + pClip.B ) / 2;
                gap = ns.LineDistance( mid ) - ( p.width + n.width ) / 2.0;

                c.p = { (int) i, distanceAlong( p, pClip.A ), distanceAlong( p, pClip.B ) };
                c.n = { (int) j, distanceAlong( n, nClip.A ), distanceAlong( n, nClip.B ) };
            }
            else
            {
                const PCB_ARC* pa = static_cast<const PCB_ARC*>( p.item );
                const PCB_ARC* na = static_cast<const PCB_ARC*>( n.item );

                if( ( pa->GetCenter() - na->GetCenter() ).EuclideanNorm() > CONCENTRIC )
                    continue;

                SHAPE_ARC pClip, nClip;

                if( !DiffPairCommonParallelProjection( *pa, *na, pClip, nClip ) || pClip.GetLength() < MIN_COUPLED )
                    continue;

                gap = std::abs( pa->GetRadius() - na->GetRadius() ) - ( p.width + n.width ) / 2.0;

                c.p = { (int) i, distanceAlong( p, pClip.GetP0() ), distanceAlong( p, pClip.GetP1() ) };
                c.n = { (int) j, distanceAlong( n, nClip.GetP0() ), distanceAlong( n, nClip.GetP1() ) };
            }

            if( gap <= 0 || gap > maxGap )
                continue;

            for( COUPLING* side : { &c.p, &c.n } )
            {
                if( side->s1 < side->s0 )
                    std::swap( side->s0, side->s1 );

                side->gap = KiROUND( gap );
            }

            c.length = c.p.s1 - c.p.s0;

            if( c.length >= MIN_COUPLED && c.n.s1 - c.n.s0 >= MIN_COUPLED )
                candidates.push_back( c );
        }
    }

    // The longest couplings win where two would claim the same stretch of track
    std::stable_sort( candidates.begin(), candidates.end(),
                      []( const COUPLING_CANDIDATE& a, const COUPLING_CANDIDATE& b )
                      {
                          return a.length > b.length;
                      } );

    auto overlaps = [&]( const COUPLING& c )
    {
        for( const COUPLING& o : aOut )
        {
            if( o.piece == c.piece && c.s0 < o.s1 - END_MATCH && c.s1 > o.s0 + END_MATCH )
                return true;
        }

        return false;
    };

    int id = 0;

    for( COUPLING_CANDIDATE& c : candidates )
    {
        if( overlaps( c.p ) || overlaps( c.n ) )
            continue;

        c.p.id = c.n.id = id++;
        aOut.push_back( c.p );
        aOut.push_back( c.n );
    }
}


void TOPOLOGY_BUILDER::splitCoupled()
{
    std::vector<COUPLING> couplings;
    findCouplings( couplings );

    if( couplings.empty() )
        return;

    std::map<int, std::vector<COUPLING>> byPiece;

    for( const COUPLING& c : couplings )
        byPiece[c.piece].push_back( c );

    std::vector<PIECE>   out;
    std::map<int, int>   firstOfId;   // coupling id → the first of its two pieces in out

    for( size_t i = 0; i < m_pieces.size(); ++i )
    {
        const PIECE& piece = m_pieces[i];
        auto         it = byPiece.find( (int) i );

        if( it == byPiece.end() )
        {
            out.push_back( piece );
            continue;
        }

        std::vector<COUPLING>& list = it->second;
        std::sort( list.begin(), list.end(),
                   []( const COUPLING& a, const COUPLING& b )
                   {
                       return a.s0 < b.s0;
                   } );

        double length = pieceLength( piece );

        double cursor = 0;
        int    cursorNode = piece.nodeA;

        auto emit = [&]( double s0, double s1, const COUPLING* c )
        {
            PIECE part = piece;
            bool  last = s1 >= length - END_MATCH;

            part.chain = subChain( piece, s0, s1 );
            part.nodeA = cursorNode;
            part.nodeB = last ? piece.nodeB : junctionAt( part.chain.CLastPoint(), piece.layer, piece.netCode );

            if( c )
            {
                part.gap = c->gap;
                auto [first, isNew] = firstOfId.emplace( c->id, (int) out.size() );

                if( !isNew )
                {
                    part.partner = first->second;
                    out[first->second].partner = (int) out.size();
                }
            }

            out.push_back( part );
            cursor = s1;
            cursorNode = part.nodeB;
        };

        for( const COUPLING& c : list )
        {
            double s0 = c.s0 <= END_MATCH ? 0 : c.s0;
            double s1 = c.s1 >= length - END_MATCH ? length : c.s1;

            if( s0 > cursor + END_MATCH )
                emit( cursor, s0, nullptr );

            emit( std::max( s0, cursor ), s1, &c );
        }

        if( cursor < length - END_MATCH )
            emit( cursor, length, nullptr );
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
    std::vector<int>          newIndex( aEdges.size(), -1 );

    for( size_t i = 0; i < aEdges.size(); ++i )
    {
        if( edgeAlive[i] )
        {
            newIndex[i] = (int) kept.size();
            kept.push_back( aEdges[i] );
        }
    }

    for( SI_TOPO_EDGE& edge : kept )
    {
        if( edge.partner >= 0 )
            edge.partner = newIndex[edge.partner];

        if( edge.partner < 0 )
            edge.gap = 0;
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

    if( aDetectCoupling && m_nets.size() >= 2 )
    {
        findPartners();
        splitCoupled();
    }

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
