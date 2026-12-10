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

#include <pdn/pdn_mesher.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include <math/util.h>

#include <CDT.h>


namespace
{

using SEG_IU = std::pair<VECTOR2I, VECTOR2I>;

/// Anchor and copper outlines within this many IU are the same line (Clipper rounds to 1 IU).
constexpr double ON_BOUNDARY_TOL = 3.0;

/// Chunk of Steiner points per CDT refinement call, so cancellation is checked between chunks.
constexpr size_t MIN_REFINE_CHUNK = 20000;


double distToSegment( const VECTOR2D& aP, const VECTOR2D& aA, const VECTOR2D& aB, double* aParam = nullptr )
{
    VECTOR2D ab = aB - aA;
    double   len2 = ab.SquaredEuclideanNorm();
    double   t = len2 > 0.0 ? ( aP - aA ).Dot( ab ) / len2 : 0.0;

    t = std::clamp( t, 0.0, 1.0 );

    if( aParam )
        *aParam = t;

    return ( aP - ( aA + ab * t ) ).EuclideanNorm();
}


double distToLine( const VECTOR2D& aP, const VECTOR2D& aA, const VECTOR2D& aB )
{
    VECTOR2D ab = aB - aA;
    double   len = ab.EuclideanNorm();

    if( len == 0.0 )
        return ( aP - aA ).EuclideanNorm();

    return std::abs( ab.Cross( aP - aA ) ) / len;
}


VECTOR2D toD( const VECTOR2I& aP )
{
    return VECTOR2D( aP.x, aP.y );
}


/// A uniform grid of items with bounding boxes (IU), for proximity queries.
class BOX_GRID
{
public:
    BOX_GRID( const BOX2I& aArea, size_t aItemCount )
    {
        m_origin = aArea.GetOrigin();
        double w = std::max<double>( aArea.GetWidth(), 1.0 );
        double h = std::max<double>( aArea.GetHeight(), 1.0 );
        int    n = std::clamp( (int) std::sqrt( (double) aItemCount ) * 2, 1, 1024 );

        m_cell = std::max( std::max( w, h ) / n, 1000.0 );
        m_nx = (int) ( w / m_cell ) + 1;
        m_ny = (int) ( h / m_cell ) + 1;
        m_cells.resize( (size_t) m_nx * m_ny );
    }

    void Add( int aItem, const BOX2D& aBox )
    {
        int x0, y0, x1, y1;
        cellRange( aBox, x0, y0, x1, y1 );

        for( int y = y0; y <= y1; ++y )
        {
            for( int x = x0; x <= x1; ++x )
                m_cells[(size_t) y * m_nx + x].push_back( aItem );
        }
    }

    /// Items whose cells touch the box (may repeat)
    void Query( const BOX2D& aBox, std::vector<int>& aOut ) const
    {
        aOut.clear();
        int x0, y0, x1, y1;
        cellRange( aBox, x0, y0, x1, y1 );

        for( int y = y0; y <= y1; ++y )
        {
            for( int x = x0; x <= x1; ++x )
            {
                const std::vector<int>& cell = m_cells[(size_t) y * m_nx + x];
                aOut.insert( aOut.end(), cell.begin(), cell.end() );
            }
        }
    }

private:
    void cellRange( const BOX2D& aBox, int& aX0, int& aY0, int& aX1, int& aY1 ) const
    {
        auto cx = [&]( double aX ) { return std::clamp( (int) std::floor( ( aX - m_origin.x ) / m_cell ), 0, m_nx - 1 ); };
        auto cy = [&]( double aY ) { return std::clamp( (int) std::floor( ( aY - m_origin.y ) / m_cell ), 0, m_ny - 1 ); };

        aX0 = cx( aBox.GetLeft() );
        aX1 = cx( aBox.GetRight() );
        aY0 = cy( aBox.GetTop() );
        aY1 = cy( aBox.GetBottom() );
    }

    VECTOR2I                      m_origin;
    double                        m_cell = 1.0;
    int                           m_nx = 1;
    int                           m_ny = 1;
    std::vector<std::vector<int>> m_cells;
};


BOX2D segBox( const VECTOR2D& aA, const VECTOR2D& aB, double aGrow )
{
    BOX2D box( aA, VECTOR2D( 0, 0 ) );
    box.Merge( aB );
    box.Normalize();
    box.Inflate( aGrow );
    return box;
}


void addChainSegments( const SHAPE_LINE_CHAIN& aChain, std::vector<SEG_IU>& aOut )
{
    const int n = aChain.PointCount();

    for( int i = 0; i < n; ++i )
    {
        const VECTOR2I& a = aChain.CPoint( i );
        const VECTOR2I& b = aChain.CPoint( ( i + 1 ) % n );

        if( a != b )
            aOut.emplace_back( a, b );
    }
}


void addPolySegments( const SHAPE_POLY_SET& aPoly, std::vector<SEG_IU>& aOut )
{
    for( int o = 0; o < aPoly.OutlineCount(); ++o )
    {
        addChainSegments( aPoly.COutline( o ), aOut );

        for( int h = 0; h < aPoly.HoleCount( o ); ++h )
            addChainSegments( aPoly.CHole( o, h ), aOut );
    }
}

} // namespace


PDN_MESH PdnMeshLayer( const PDN_LAYER_GEOMETRY& aLayer, const PDN_MESH_OPTIONS& aOptions,
                       const std::function<bool()>& aCancelled )
{
    PDN_MESH mesh;

    auto cancelled = [&]() -> bool
    {
        if( aCancelled && aCancelled() )
        {
            mesh = PDN_MESH();
            mesh.m_Cancelled = true;
            return true;
        }

        return false;
    };

    auto markCancelled = [&]() -> PDN_MESH
    {
        mesh = PDN_MESH();
        mesh.m_Cancelled = true;
        return mesh;
    };

    if( cancelled() )
        return mesh;

    const SHAPE_POLY_SET& copper = aLayer.m_Copper;

    if( copper.OutlineCount() == 0 )
        return mesh;

    const double hMm = std::max( aOptions.m_MaxEdgeMm, 1e-4 );
    const double hAnchorMm = std::max( hMm * aOptions.m_AnchorEdgeFactor, 2.0 * aOptions.m_MinEdgeMm );

    // 1. Constraint segments: the copper outlines and holes, and the anchors' outlines
    std::vector<SEG_IU> copperSegs;
    addPolySegments( copper, copperSegs );

    const BOX2I bbox = copper.BBox();
    BOX_GRID    copperGrid( bbox, copperSegs.size() );

    for( int i = 0; i < (int) copperSegs.size(); ++i )
        copperGrid.Add( i, segBox( toD( copperSegs[i].first ), toD( copperSegs[i].second ), ON_BOUNDARY_TOL ) );

    std::vector<int> candidates;

    auto onCopperBoundary = [&]( const VECTOR2D& aP ) -> bool
    {
        copperGrid.Query( segBox( aP, aP, ON_BOUNDARY_TOL ), candidates );

        for( int c : candidates )
        {
            if( distToSegment( aP, toD( copperSegs[c].first ), toD( copperSegs[c].second ) ) <= ON_BOUNDARY_TOL )
                return true;
        }

        return false;
    };

    std::vector<SEG_IU>   anchorSegs;
    std::set<VECTOR2I>    anchorVerts;

    for( const PDN_ANCHOR& anchor : aLayer.m_Anchors )
    {
        std::vector<SEG_IU> segs;
        addPolySegments( anchor.m_Shape, segs );

        for( const SEG_IU& seg : segs )
        {
            anchorVerts.insert( seg.first );

            // 2. An anchor edge running along the copper boundary is that boundary already
            const VECTOR2D p = toD( seg.first );
            const VECTOR2D r = toD( seg.second );
            const VECTOR2D m = ( p + r ) / 2.0;
            bool           alongBoundary = false;

            if( onCopperBoundary( p ) && onCopperBoundary( r ) )
            {
                copperGrid.Query( segBox( m, m, ON_BOUNDARY_TOL ), candidates );

                for( int c : candidates )
                {
                    const VECTOR2D a = toD( copperSegs[c].first );
                    const VECTOR2D b = toD( copperSegs[c].second );

                    if( distToSegment( m, a, b ) <= ON_BOUNDARY_TOL && distToLine( p, a, b ) <= ON_BOUNDARY_TOL
                        && distToLine( r, a, b ) <= ON_BOUNDARY_TOL )
                    {
                        alongBoundary = true;
                        break;
                    }
                }
            }

            if( !alongBoundary )
                anchorSegs.push_back( seg );
        }
    }

    if( cancelled() )
        return mesh;

    // 3. Split copper segments where an anchor vertex lies on them
    std::vector<std::vector<std::pair<double, VECTOR2I>>> splits( copperSegs.size() );

    for( const VECTOR2I& v : anchorVerts )
    {
        const VECTOR2D vd = toD( v );
        copperGrid.Query( segBox( vd, vd, ON_BOUNDARY_TOL ), candidates );

        for( int c : candidates )
        {
            const SEG_IU& seg = copperSegs[c];

            if( v == seg.first || v == seg.second )
                continue;

            double t = 0.0;

            if( distToSegment( vd, toD( seg.first ), toD( seg.second ), &t ) <= ON_BOUNDARY_TOL && t > 0.0
                && t < 1.0 )
            {
                splits[c].emplace_back( t, v );
            }
        }
    }

    // 4. Vertices and constraint edges (subdivided), in mm relative to the bounding box origin
    const VECTOR2I origin = bbox.GetOrigin();
    const double   iuToMm = 1e-6;

    std::vector<CDT::V2d<double>>        pts;
    std::map<VECTOR2I, CDT::VertInd>     vertexOf;
    std::set<std::pair<CDT::VertInd, CDT::VertInd>> segmentsSeen;
    std::vector<CDT::Edge>               edges;
    std::vector<bool>                    edgeIsCopper;

    auto vertex = [&]( const VECTOR2I& aP ) -> CDT::VertInd
    {
        auto it = vertexOf.find( aP );

        if( it != vertexOf.end() )
            return it->second;

        CDT::VertInd idx = (CDT::VertInd) pts.size();
        pts.push_back( CDT::V2d<double>( ( aP.x - origin.x ) * iuToMm, ( aP.y - origin.y ) * iuToMm ) );
        vertexOf.emplace( aP, idx );
        return idx;
    };

    auto addSegment = [&]( const VECTOR2I& aA, const VECTOR2I& aB, double aMaxMm, bool aCopper )
    {
        CDT::VertInd ia = vertex( aA );
        CDT::VertInd ib = vertex( aB );

        if( ia == ib || !segmentsSeen.insert( { std::min( ia, ib ), std::max( ia, ib ) } ).second )
            return;

        const double lenMm = ( toD( aB ) - toD( aA ) ).EuclideanNorm() * iuToMm;
        const int    pieces = std::max( 1, (int) std::ceil( lenMm / aMaxMm - 1e-9 ) );
        CDT::VertInd prev = ia;

        for( int k = 1; k <= pieces; ++k )
        {
            CDT::VertInd next = ib;

            if( k < pieces )
            {
                const double t = (double) k / pieces;
                next = (CDT::VertInd) pts.size();
                pts.push_back( CDT::V2d<double>( pts[ia].x + ( pts[ib].x - pts[ia].x ) * t,
                                                       pts[ia].y + ( pts[ib].y - pts[ia].y ) * t ) );
            }

            edges.emplace_back( prev, next );
            edgeIsCopper.push_back( aCopper );
            prev = next;
        }
    };

    for( size_t c = 0; c < copperSegs.size(); ++c )
    {
        std::vector<std::pair<double, VECTOR2I>>& cuts = splits[c];
        std::sort( cuts.begin(), cuts.end(),
                   []( const auto& aL, const auto& aR ) { return aL.first < aR.first; } );

        VECTOR2I prev = copperSegs[c].first;

        for( const auto& [t, p] : cuts )
        {
            if( p != prev )
            {
                addSegment( prev, p, hMm, true );
                prev = p;
            }
        }

        addSegment( prev, copperSegs[c].second, hMm, true );
    }

    for( const SEG_IU& seg : anchorSegs )
        addSegment( seg.first, seg.second, hAnchorMm, false );

    // Subdivision points of different segments can coincide only on degenerate input; CDT
    // refuses exact duplicates, so merge them
    {
        std::map<std::pair<double, double>, CDT::VertInd> unique;
        std::vector<CDT::VertInd>                          remap( pts.size() );
        std::vector<CDT::V2d<double>>                      kept;

        for( size_t i = 0; i < pts.size(); ++i )
        {
            auto [it, inserted] = unique.emplace( std::make_pair( pts[i].x, pts[i].y ), (CDT::VertInd) kept.size() );

            if( inserted )
                kept.push_back( pts[i] );

            remap[i] = it->second;
        }

        if( kept.size() != pts.size() )
        {
            std::vector<CDT::Edge> remapped;
            std::vector<bool>      remappedCopper;

            for( size_t e = 0; e < edges.size(); ++e )
            {
                CDT::VertInd a = remap[edges[e].v1()];
                CDT::VertInd b = remap[edges[e].v2()];

                if( a != b )
                {
                    remapped.emplace_back( a, b );
                    remappedCopper.push_back( edgeIsCopper[e] );
                }
            }

            pts = std::move( kept );
            edges = std::move( remapped );
            edgeIsCopper = std::move( remappedCopper );
        }
    }

    if( cancelled() )
        return mesh;

    // 5. Triangulate and refine
    CDT::Triangulation<double> cdt( CDT::VertexInsertionOrder::Auto, CDT::IntersectingConstraintEdges::TryResolve,
                                    aOptions.m_MinEdgeMm );
    CDT::TriIndUSet            toErase;
    bool                       budgetLeftOver = true;
    CDT::Unrefined             lastAngle, lastArea;

    // CDT counts the super-triangle's three vertices first
    const CDT::VertInd superVerts = 3;

    try
    {
        cdt.insertVertices( pts );

        if( cancelled() )
            return mesh;

        cdt.insertEdges( edges );

        if( cancelled() )
            return mesh;

        // Outside/inside by crossing copper outlines only: anchor outlines are constraints too,
        // so CDT's own depth peeling would take an anchor for a hole
        CDT::EdgeUSet copperEdges;

        for( size_t e = 0; e < edges.size(); ++e )
        {
            if( edgeIsCopper[e] )
                copperEdges.insert( CDT::Edge( edges[e].v1() + superVerts, edges[e].v2() + superVerts ) );
        }

        auto isCopperEdge = [&]( const CDT::Edge& aEdge ) -> bool
        {
            if( !cdt.fixedEdges.count( aEdge ) )
                return false;

            if( copperEdges.count( aEdge ) )
                return true;

            auto it = cdt.pieceToOriginals.find( aEdge );

            if( it != cdt.pieceToOriginals.end() )
            {
                for( const CDT::Edge& orig : it->second )
                {
                    if( copperEdges.count( orig ) )
                        return true;
                }
            }

            return false;
        };

        const size_t              nTris = cdt.triangles.size();
        std::vector<signed char>  inside( nTris, -1 );
        std::vector<CDT::TriInd>  queue;

        for( CDT::TriInd t = 0; t < (CDT::TriInd) nTris; ++t )
        {
            const CDT::VerticesArr3& vv = cdt.triangles[t].vertices;

            if( vv[0] < superVerts || vv[1] < superVerts || vv[2] < superVerts )
            {
                inside[t] = 0;
                queue.push_back( t );
            }
        }

        while( !queue.empty() )
        {
            CDT::TriInd t = queue.back();
            queue.pop_back();

            const CDT::Triangle& tri = cdt.triangles[t];

            for( int k = 0; k < 3; ++k )
            {
                CDT::TriInd n = tri.neighbors[k];

                if( n == CDT::noNeighbor || inside[n] >= 0 )
                    continue;

                const bool cross = isCopperEdge( CDT::Edge( tri.vertices[k], tri.vertices[( k + 1 ) % 3] ) );
                inside[n] = inside[t] ^ ( cross ? 1 : 0 );
                queue.push_back( n );
            }
        }

        for( CDT::TriInd t = 0; t < (CDT::TriInd) nTris; ++t )
        {
            if( inside[t] != 1 )
                toErase.insert( t );
        }

        if( cancelled() )
            return mesh;

        size_t budget = aOptions.m_MaxSteiner;

        // One criterion to completion, in chunks; false when cancelled
        auto refine = [&]( CDT::RefinementCriterion::Enum aCriterion, double aThreshold, CDT::Unrefined& aLeft,
                           size_t& aInserted ) -> bool
        {
            aInserted = 0;
            aLeft = CDT::Unrefined();

            while( true )
            {
                const size_t chunk = std::min( budget, std::max( MIN_REFINE_CHUNK, cdt.vertices.size() / 4 ) );

                if( chunk == 0 )
                {
                    budgetLeftOver = false;
                    return true;
                }

                const size_t   before = cdt.vertices.size();
                CDT::Unrefined left = cdt.refineTriangles( (CDT::VertInd) chunk, aCriterion, aThreshold, &toErase,
                                                           aOptions.m_MinEdgeMm );
                const size_t   added = cdt.vertices.size() - before;

                aInserted += added;
                budget -= std::min( budget, added );
                aLeft = left;

                if( aCancelled && aCancelled() )
                    return false;

                if( added < chunk )
                    return true;
            }
        };

        const double angle = CDT::degToRad( aOptions.m_MinAngleDeg );
        const double area = std::sqrt( 3.0 ) / 4.0 * hMm * hMm;
        size_t       inserted = 0;

        for( int pass = 0; pass < 8; ++pass )
        {
            if( !refine( CDT::RefinementCriterion::SmallestAngle, angle, lastAngle, inserted ) )
                return markCancelled();

            if( !refine( CDT::RefinementCriterion::LargestArea, area, lastArea, inserted ) )
                return markCancelled();

            if( inserted == 0 || !budgetLeftOver )
                break;
        }

        if( inserted != 0 )
            budgetLeftOver = false;

        cdt.finalizeTriangulation( toErase );
    }
    catch( const std::exception& e )
    {
        mesh = PDN_MESH();
        mesh.m_FullyRefined = false;
        mesh.m_Error = wxString::FromUTF8( e.what() );
        return mesh;
    }

    auto leftOver = []( const CDT::Unrefined& aU )
    {
        // Sharp corners of the input itself can never be refined: not a mesher failure
        return aU.shortEdgeTriangles + aU.circumcenterOutside + aU.circumcenterOnVertex + aU.shortEdges
               + aU.splitVertexInvalid;
    };

    mesh.m_FullyRefined = budgetLeftOver && leftOver( lastAngle ) == 0 && leftOver( lastArea ) == 0;

    if( cancelled() )
        return mesh;

    // 6. Compact to the vertices the copper triangles use, back in board millimetres
    const VECTOR2D           originMm( origin.x * iuToMm, origin.y * iuToMm );
    std::vector<int>         nodeOf( cdt.vertices.size(), -1 );

    mesh.m_Tris.reserve( cdt.triangles.size() );

    for( const CDT::Triangle& tri : cdt.triangles )
    {
        std::array<int, 3> t;

        for( int k = 0; k < 3; ++k )
        {
            CDT::VertInd v = tri.vertices[k];

            if( nodeOf[v] < 0 )
            {
                nodeOf[v] = (int) mesh.m_Nodes.size();
                mesh.m_Nodes.emplace_back( cdt.vertices[v].x + originMm.x, cdt.vertices[v].y + originMm.y );
            }

            t[k] = nodeOf[v];
        }

        const VECTOR2D& a = mesh.m_Nodes[t[0]];
        const VECTOR2D& b = mesh.m_Nodes[t[1]];
        const VECTOR2D& c = mesh.m_Nodes[t[2]];

        if( ( b - a ).Cross( c - a ) < 0.0 )
            std::swap( t[1], t[2] );

        mesh.m_Tris.push_back( t );
    }

    if( cancelled() )
        return mesh;

    // 7. Tag the nodes inside (or on the outline of) each anchor
    mesh.m_NodeAnchor.assign( mesh.m_Nodes.size(), -1 );

    if( !aLayer.m_Anchors.empty() )
    {
        BOX_GRID           anchorGrid( bbox, aLayer.m_Anchors.size() * 4 );
        std::vector<BOX2D> anchorBoxes;

        for( int a = 0; a < (int) aLayer.m_Anchors.size(); ++a )
        {
            BOX2I    b = aLayer.m_Anchors[a].m_Shape.BBox();
            BOX2D    box( VECTOR2D( b.GetOrigin() ), VECTOR2D( b.GetSize() ) );
            box.Inflate( ON_BOUNDARY_TOL );
            anchorBoxes.push_back( box );
            anchorGrid.Add( a, box );
        }

        std::set<std::pair<int, int>> links;

        for( size_t n = 0; n < mesh.m_Nodes.size(); ++n )
        {
            const VECTOR2D rel = mesh.m_Nodes[n] - originMm;
            const VECTOR2D iu( rel.x / iuToMm + origin.x, rel.y / iuToMm + origin.y );
            const VECTOR2I p( KiROUND( iu.x ), KiROUND( iu.y ) );

            anchorGrid.Query( segBox( iu, iu, 0.0 ), candidates );
            std::sort( candidates.begin(), candidates.end() );
            candidates.erase( std::unique( candidates.begin(), candidates.end() ), candidates.end() );

            int first = -1;

            for( int a : candidates )
            {
                if( !anchorBoxes[a].Contains( iu ) )
                    continue;

                const PDN_ANCHOR& anchor = aLayer.m_Anchors[a];

                if( !anchor.m_Shape.Contains( p, -1, (int) ON_BOUNDARY_TOL ) )
                    continue;

                if( first < 0 )
                {
                    first = anchor.m_Id;
                    mesh.m_NodeAnchor[n] = first;
                }
                else if( anchor.m_Id != first )
                {
                    links.insert( { std::min( first, anchor.m_Id ), std::max( first, anchor.m_Id ) } );
                }
            }
        }

        mesh.m_AnchorLinks.assign( links.begin(), links.end() );
    }

    if( cancelled() )
        return mesh;

    return mesh;
}
