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
 * @file test_pdn_mesher.cpp
 * kicad-custom PDN IR drop: the copper mesher (CDT + Ruppert) and its anchor tagging.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include <pdn/pdn_mesher.h>

#include "pdn_test_utils.h"


namespace
{

double triArea( const PDN_MESH& aMesh, const std::array<int, 3>& aTri )
{
    const VECTOR2D& a = aMesh.m_Nodes[aTri[0]];
    const VECTOR2D& b = aMesh.m_Nodes[aTri[1]];
    const VECTOR2D& c = aMesh.m_Nodes[aTri[2]];
    return 0.5 * std::abs( ( b.x - a.x ) * ( c.y - a.y ) - ( c.x - a.x ) * ( b.y - a.y ) );
}


double minAngleDeg( const PDN_MESH& aMesh, const std::array<int, 3>& aTri )
{
    double best = 180.0;

    for( int k = 0; k < 3; ++k )
    {
        const VECTOR2D& p = aMesh.m_Nodes[aTri[k]];
        VECTOR2D        u = aMesh.m_Nodes[aTri[( k + 1 ) % 3]] - p;
        VECTOR2D        v = aMesh.m_Nodes[aTri[( k + 2 ) % 3]] - p;
        double          ang = std::atan2( std::abs( u.Cross( v ) ), u.Dot( v ) ) * 180.0 / M_PI;
        best = std::min( best, ang );
    }

    return best;
}


double meshArea( const PDN_MESH& aMesh )
{
    double total = 0.0;

    for( const std::array<int, 3>& tri : aMesh.m_Tris )
        total += triArea( aMesh, tri );

    return total;
}


/// Edges used by exactly one triangle (the mesh boundary)
std::vector<std::pair<int, int>> boundaryEdges( const PDN_MESH& aMesh )
{
    std::map<std::pair<int, int>, int> uses;

    for( const std::array<int, 3>& tri : aMesh.m_Tris )
    {
        for( int k = 0; k < 3; ++k )
        {
            int a = tri[k], b = tri[( k + 1 ) % 3];
            uses[{ std::min( a, b ), std::max( a, b ) }]++;
        }
    }

    std::vector<std::pair<int, int>> result;

    for( const auto& [edge, count] : uses )
    {
        if( count == 1 )
            result.push_back( edge );
    }

    return result;
}

} // namespace


BOOST_AUTO_TEST_SUITE( PdnMesher )


BOOST_AUTO_TEST_CASE( MeshCoversArea )
{
    PDN_LAYER_GEOMETRY layer;
    layer.m_Layer = F_Cu;
    layer.m_ThicknessMm = PDN_TEST::T35;
    layer.m_Copper = PDN_TEST::Rect( 0, 0, 52, 10 );

    PDN_MESH_OPTIONS opts;
    opts.m_MaxEdgeMm = 0.5;

    PDN_MESH mesh = PdnMeshLayer( layer, opts );

    BOOST_REQUIRE( !mesh.m_Cancelled );
    BOOST_REQUIRE( !mesh.m_Tris.empty() );
    BOOST_CHECK( mesh.m_FullyRefined );
    BOOST_CHECK_CLOSE_FRACTION( meshArea( mesh ), 520.0, 1e-6 / 520.0 );

    const double maxArea = std::sqrt( 3.0 ) / 4.0 * 0.5 * 0.5;
    double       worstArea = 0.0;
    double       worstAngle = 180.0;

    for( const std::array<int, 3>& tri : mesh.m_Tris )
    {
        worstArea = std::max( worstArea, triArea( mesh, tri ) );
        worstAngle = std::min( worstAngle, minAngleDeg( mesh, tri ) );
    }

    BOOST_CHECK_LE( worstArea, maxArea + 1e-9 );
    BOOST_CHECK_LE( worstArea, 0.10826 + 1e-9 );
    BOOST_CHECK_GE( worstAngle, 20.0 - 1e-6 );
    BOOST_TEST_MESSAGE( "rectangle: " << mesh.m_Nodes.size() << " nodes, " << mesh.m_Tris.size()
                                      << " triangles" );
}


BOOST_AUTO_TEST_CASE( MeshTinyInputFeatureStillFullyRefined )
{
    // A sub-micron jog and a hair-thin spike, as Clipper leaves on real zone fills. Their
    // triangles can never meet the angle bound, but that is the input's fault, not the budget's:
    // the mesh must not report it as cut short.
    PDN_LAYER_GEOMETRY layer;
    layer.m_Layer = F_Cu;
    layer.m_ThicknessMm = PDN_TEST::T35;

    SHAPE_LINE_CHAIN outline;
    auto             mm = []( double x, double y ) { return VECTOR2I( pcbIUScale.mmToIU( x ), pcbIUScale.mmToIU( y ) ); };
    outline.Append( mm( 0, 0 ) );
    outline.Append( mm( 10, 0 ) );
    outline.Append( mm( 10, 5 ) );
    outline.Append( mm( 10.0004, 5.0003 ) );
    outline.Append( mm( 10, 5.0006 ) );
    outline.Append( mm( 10, 10 ) );
    outline.Append( mm( 3, 10 ) );
    outline.Append( mm( 2.9995, 14 ) );
    outline.Append( mm( 2.999, 10 ) );
    outline.Append( mm( 0, 10 ) );
    outline.SetClosed( true );
    layer.m_Copper.AddOutline( outline );

    PDN_MESH_OPTIONS opts;
    opts.m_MaxEdgeMm = 0.5;

    PDN_MESH mesh = PdnMeshLayer( layer, opts );

    BOOST_REQUIRE( mesh.m_Error.IsEmpty() );
    BOOST_REQUIRE( !mesh.m_Tris.empty() );
    BOOST_CHECK( mesh.m_FullyRefined );
}


BOOST_AUTO_TEST_CASE( MeshBudgetExhaustedNotFullyRefined )
{
    PDN_LAYER_GEOMETRY layer;
    layer.m_Layer = F_Cu;
    layer.m_ThicknessMm = PDN_TEST::T35;
    layer.m_Copper = PDN_TEST::Rect( 0, 0, 52, 10 );

    PDN_MESH_OPTIONS opts;
    opts.m_MaxEdgeMm = 0.5;
    opts.m_MaxSteiner = 10;

    PDN_MESH mesh = PdnMeshLayer( layer, opts );

    BOOST_REQUIRE( mesh.m_Error.IsEmpty() );
    BOOST_CHECK( !mesh.m_FullyRefined );
}


BOOST_AUTO_TEST_CASE( MeshHoleNoCrack )
{
    PDN_LAYER_GEOMETRY layer;
    layer.m_Layer = F_Cu;
    layer.m_ThicknessMm = PDN_TEST::T35;
    layer.m_Copper = PDN_TEST::Rect( 0, 0, 20, 20 );
    layer.m_Copper.AddHole( PDN_TEST::Rect( 7.5, 7.5, 12.5, 12.5 ).COutline( 0 ) );

    PDN_MESH mesh = PdnMeshLayer( layer, PDN_MESH_OPTIONS() );

    BOOST_REQUIRE( !mesh.m_Tris.empty() );
    BOOST_CHECK_CLOSE_FRACTION( meshArea( mesh ), 375.0, 1e-6 / 375.0 );

    // The boundary edges form exactly two closed loops (no slit), of total length 100 mm
    std::vector<std::pair<int, int>> edges = boundaryEdges( mesh );
    std::map<int, std::vector<int>>  adjacency;
    double                           length = 0.0;

    for( const auto& [a, b] : edges )
    {
        adjacency[a].push_back( b );
        adjacency[b].push_back( a );
        length += ( mesh.m_Nodes[a] - mesh.m_Nodes[b] ).EuclideanNorm();
    }

    BOOST_CHECK_CLOSE_FRACTION( length, 100.0, 1e-6 / 100.0 );

    bool everyNodeHasTwo = true;

    for( const auto& [node, nbrs] : adjacency )
        everyNodeHasTwo &= nbrs.size() == 2;

    BOOST_CHECK( everyNodeHasTwo );

    int           loops = 0;
    std::set<int> seen;

    for( const auto& [start, nbrs] : adjacency )
    {
        if( seen.count( start ) )
            continue;

        loops++;
        std::vector<int> stack = { start };

        while( !stack.empty() )
        {
            int n = stack.back();
            stack.pop_back();

            if( !seen.insert( n ).second )
                continue;

            for( int m : adjacency[n] )
                stack.push_back( m );
        }
    }

    BOOST_CHECK_EQUAL( loops, 2 );

    for( const std::array<int, 3>& tri : mesh.m_Tris )
    {
        VECTOR2D c = ( mesh.m_Nodes[tri[0]] + mesh.m_Nodes[tri[1]] + mesh.m_Nodes[tri[2]] ) / 3.0;
        BOOST_CHECK( !( c.x > 7.5 && c.x < 12.5 && c.y > 7.5 && c.y < 12.5 ) );
    }
}


BOOST_AUTO_TEST_CASE( MeshTagsAnchors )
{
    PDN_MESH mesh = PdnMeshLayer( PDN_TEST::StripLayer(), PDN_MESH_OPTIONS() );

    BOOST_REQUIRE( !mesh.m_Tris.empty() );
    BOOST_REQUIRE_EQUAL( mesh.m_NodeAnchor.size(), mesh.m_Nodes.size() );
    BOOST_CHECK_CLOSE_FRACTION( meshArea( mesh ), 520.0, 1e-6 / 520.0 );

    int  count0 = 0, count1 = 0;
    bool allRight = true;

    for( size_t i = 0; i < mesh.m_Nodes.size(); ++i )
    {
        const VECTOR2D& p = mesh.m_Nodes[i];
        int             expected = -1;

        if( p.x <= 1.0 + 1e-9 )
            expected = 0;
        else if( p.x >= 51.0 - 1e-9 )
            expected = 1;

        if( mesh.m_NodeAnchor[i] != expected )
        {
            allRight = false;
            BOOST_TEST_MESSAGE( "node at (" << p.x << ", " << p.y << ") tagged " << mesh.m_NodeAnchor[i]
                                            << ", expected " << expected );
        }

        count0 += expected == 0;
        count1 += expected == 1;
    }

    BOOST_CHECK( allRight );
    BOOST_CHECK_GT( count0, 0 );
    BOOST_CHECK_GT( count1, 0 );
}


BOOST_AUTO_TEST_CASE( MeshAnchorEdgesFiner )
{
    PDN_MESH mesh = PdnMeshLayer( PDN_TEST::StripLayer(), PDN_MESH_OPTIONS() );

    BOOST_REQUIRE( !mesh.m_Tris.empty() );

    int    onBoundary = 0;
    double longest = 0.0;

    for( const std::array<int, 3>& tri : mesh.m_Tris )
    {
        for( int k = 0; k < 3; ++k )
        {
            const VECTOR2D& a = mesh.m_Nodes[tri[k]];
            const VECTOR2D& b = mesh.m_Nodes[tri[( k + 1 ) % 3]];

            if( std::abs( a.x - 1.0 ) < 1e-9 && std::abs( b.x - 1.0 ) < 1e-9 )
            {
                onBoundary++;
                longest = std::max( longest, ( a - b ).EuclideanNorm() );
            }
        }
    }

    BOOST_CHECK_GT( onBoundary, 0 );
    BOOST_CHECK_LE( longest, 0.125 + 1e-9 );
}


BOOST_AUTO_TEST_CASE( MeshCancel )
{
    PDN_MESH mesh = PdnMeshLayer( PDN_TEST::StripLayer(), PDN_MESH_OPTIONS(), []() { return true; } );

    BOOST_CHECK( mesh.m_Cancelled );
    BOOST_CHECK( mesh.m_Nodes.empty() );
    BOOST_CHECK( mesh.m_Tris.empty() );
}


BOOST_AUTO_TEST_SUITE_END()
