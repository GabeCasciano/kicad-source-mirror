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
 * @file test_pdn_solver.cpp
 * kicad-custom PDN IR drop: the FEM solver (P1 sheets, barrels, super-nodes) against analytic
 * plane results.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <cmath>

#include <pdn/pdn_mesher.h>
#include <pdn/pdn_solver.h>

#include "pdn_test_utils.h"


namespace
{

constexpr double STRIP_DROP = 2.4571429e-3;     // rho L / (t W) = 1.72e-8 * 0.05 / (35e-6 * 0.01)

/// Index of the triangle of aMesh containing aPt (mm), or -1
int triangleAt( const PDN_MESH& aMesh, const VECTOR2D& aPt )
{
    for( size_t t = 0; t < aMesh.m_Tris.size(); ++t )
    {
        const VECTOR2D& a = aMesh.m_Nodes[aMesh.m_Tris[t][0]];
        const VECTOR2D& b = aMesh.m_Nodes[aMesh.m_Tris[t][1]];
        const VECTOR2D& c = aMesh.m_Nodes[aMesh.m_Tris[t][2]];

        double d1 = ( b - a ).Cross( aPt - a );
        double d2 = ( c - b ).Cross( aPt - b );
        double d3 = ( a - c ).Cross( aPt - c );

        if( ( d1 >= 0 && d2 >= 0 && d3 >= 0 ) || ( d1 <= 0 && d2 <= 0 && d3 <= 0 ) )
            return (int) t;
    }

    return -1;
}


double sinkDrop( const PDN_PROBLEM& aProblem, const PDN_SOLUTION& aSolution, size_t aSink = 0 )
{
    return aProblem.m_Sources[0].m_Volts - aSolution.m_SinkTerminalVolts[aSink][0];
}

} // namespace


BOOST_AUTO_TEST_SUITE( PdnSolver )


BOOST_AUTO_TEST_CASE( StripResistance )
{
    PDN_PROBLEM           problem = PDN_TEST::StripProblem();
    std::vector<PDN_MESH> meshes = PDN_TEST::MeshProblem( problem );
    PDN_SOLUTION          sol = PdnSolve( problem, meshes, PDN_SOLVER_OPTIONS() );

    BOOST_REQUIRE( !sol.m_Cancelled );
    BOOST_CHECK( sol.m_Errors.empty() );
    BOOST_REQUIRE_EQUAL( sol.m_SinkTerminalVolts.size(), 1u );
    BOOST_REQUIRE_EQUAL( sol.m_SinkTerminalVolts[0].size(), 1u );
    BOOST_CHECK( sol.m_SinkConnected[0] );

    BOOST_CHECK_CLOSE( sinkDrop( problem, sol ), STRIP_DROP, 0.5 );
    BOOST_REQUIRE_EQUAL( sol.m_SourceAmps.size(), 1u );
    BOOST_CHECK_CLOSE_FRACTION( sol.m_SourceAmps[0], 1.0, 1e-9 );

    int tri = triangleAt( meshes[0], VECTOR2D( 26, 5 ) );
    BOOST_REQUIRE_GE( tri, 0 );
    BOOST_CHECK_CLOSE( sol.m_TriJ[0][tri], 2.8571, 0.5 );

    BOOST_CHECK_CLOSE( sol.m_LossWatts, STRIP_DROP * 1.0, 0.5 );
    BOOST_CHECK_GT( sol.m_Unknowns, 0u );
    BOOST_TEST_MESSAGE( "strip: " << sol.m_Unknowns << " unknowns, drop " << sinkDrop( problem, sol ) * 1e3
                                  << " mV" );
}


BOOST_AUTO_TEST_CASE( AnnulusResistance )
{
    const double          exact = 1.72e-8 * std::log( 10.0 ) / ( 2.0 * M_PI * 35e-6 );
    PDN_PROBLEM           problem = PDN_TEST::AnnulusProblem();
    std::vector<PDN_MESH> meshes = PDN_TEST::MeshProblem( problem );
    PDN_SOLUTION          sol = PdnSolve( problem, meshes, PDN_SOLVER_OPTIONS() );

    BOOST_REQUIRE( sol.m_Errors.empty() );

    const double r = sinkDrop( problem, sol ) / 1.0;
    BOOST_TEST_MESSAGE( "annulus: R = " << r * 1e3 << " mohm (exact " << exact * 1e3 << "), "
                                        << sol.m_Unknowns << " unknowns" );
    BOOST_CHECK_CLOSE( exact, 0.180093e-3, 0.01 );
    BOOST_CHECK_CLOSE( r, exact, 2.0 );
    BOOST_CHECK_LE( r, exact * 1.001 );
}


BOOST_AUTO_TEST_CASE( LBendCornerSquares )
{
    const double          rSquare = 1.72e-8 / 35e-6;
    PDN_PROBLEM           problem = PDN_TEST::LBendProblem();
    std::vector<PDN_MESH> meshes = PDN_TEST::MeshProblem( problem );
    PDN_SOLUTION          sol = PdnSolve( problem, meshes, PDN_SOLVER_OPTIONS() );

    BOOST_REQUIRE( sol.m_Errors.empty() );

    const double corner = sinkDrop( problem, sol ) / rSquare - 8.0;
    BOOST_TEST_MESSAGE( "L bend: corner = " << corner << " squares" );
    BOOST_CHECK_SMALL( corner - 0.559, 0.02 );
}


BOOST_AUTO_TEST_CASE( TwoLayerBarrel )
{
    PDN_PROBLEM           problem = PDN_TEST::TwoLayerBarrelProblem();
    std::vector<PDN_MESH> meshes = PDN_TEST::MeshProblem( problem );
    PDN_SOLUTION          sol = PdnSolve( problem, meshes, PDN_SOLVER_OPTIONS() );

    BOOST_REQUIRE( sol.m_Errors.empty() );
    BOOST_CHECK_CLOSE( sinkDrop( problem, sol ), 2.0 * STRIP_DROP + 1.33879e-3, 0.5 );
    BOOST_REQUIRE_EQUAL( sol.m_BarrelAmps.size(), 1u );
    BOOST_CHECK_CLOSE_FRACTION( sol.m_BarrelAmps[0], 1.0, 1e-9 );
}


BOOST_AUTO_TEST_CASE( KirchhoffBalance )
{
    PDN_PROBLEM problem = PDN_TEST::StripProblem();
    PDN_LAYER_GEOMETRY& layer = problem.m_Layers[0];
    layer.m_Anchors.push_back( { 2, PDN_TEST::Rect( 25.5, 0, 26.5, 10 ) } );
    layer.m_Anchors.push_back( { 3, PDN_TEST::Rect( 12.5, 0, 13.5, 10 ) } );

    PDN_SOURCE other = problem.m_Sources[0];
    other.m_Label = wxS( "U9" );
    other.m_Terminals = { PDN_TEST::Terminal( 1 ) };
    problem.m_Sources.push_back( other );

    problem.m_Sinks[0].m_Amps = 0.3;
    problem.m_Sinks[0].m_Terminals = { PDN_TEST::Terminal( 2 ) };

    PDN_SINK quarter = problem.m_Sinks[0];
    quarter.m_Label = wxS( "U3" );
    quarter.m_Amps = 0.7;
    quarter.m_Terminals = { PDN_TEST::Terminal( 3 ) };
    problem.m_Sinks.push_back( quarter );

    std::vector<PDN_MESH> meshes = PDN_TEST::MeshProblem( problem );
    PDN_SOLUTION          sol = PdnSolve( problem, meshes, PDN_SOLVER_OPTIONS() );

    BOOST_REQUIRE( sol.m_Errors.empty() );
    BOOST_REQUIRE_EQUAL( sol.m_SourceAmps.size(), 2u );
    BOOST_CHECK_CLOSE_FRACTION( sol.m_SourceAmps[0] + sol.m_SourceAmps[1], 1.0, 1e-9 );
    BOOST_CHECK_LT( sol.m_KclResidual, 1e-9 );
}


BOOST_AUTO_TEST_CASE( SourcelessIslandReported )
{
    PDN_PROBLEM problem = PDN_TEST::StripProblem();
    PDN_LAYER_GEOMETRY& layer = problem.m_Layers[0];
    layer.m_Copper.BooleanAdd( PDN_TEST::Rect( 0, 20, 52, 30 ) );
    layer.m_Anchors.push_back( { 2, PDN_TEST::Rect( 51, 20, 52, 30 ) } );

    PDN_SINK island;
    island.m_Label = wxS( "U7" );
    island.m_Amps = 0.5;
    island.m_Terminals = { PDN_TEST::Terminal( 2 ) };
    problem.m_Sinks.push_back( island );

    std::vector<PDN_MESH> meshes = PDN_TEST::MeshProblem( problem );
    PDN_SOLUTION          sol = PdnSolve( problem, meshes, PDN_SOLVER_OPTIONS() );

    BOOST_REQUIRE_EQUAL( sol.m_SinkConnected.size(), 2u );
    BOOST_CHECK( sol.m_SinkConnected[0] );
    BOOST_CHECK( !sol.m_SinkConnected[1] );

    bool named = false;

    for( const wxString& err : sol.m_Errors )
        named |= err.Contains( wxS( "U7" ) );

    BOOST_CHECK( named );
    BOOST_CHECK_CLOSE( sinkDrop( problem, sol ), STRIP_DROP, 0.5 );
}


BOOST_AUTO_TEST_CASE( FloatingIslandIgnored )
{
    PDN_PROBLEM problem = PDN_TEST::StripProblem();
    problem.m_Layers[0].m_Copper.BooleanAdd( PDN_TEST::Rect( 0, 20, 52, 30 ) );

    std::vector<PDN_MESH> meshes = PDN_TEST::MeshProblem( problem );
    PDN_SOLUTION          sol = PdnSolve( problem, meshes, PDN_SOLVER_OPTIONS() );

    BOOST_CHECK( sol.m_Errors.empty() );
    BOOST_CHECK_CLOSE( sinkDrop( problem, sol ), STRIP_DROP, 0.5 );

    int nanNodes = 0, islandNodes = 0;

    for( size_t n = 0; n < meshes[0].m_Nodes.size(); ++n )
    {
        if( meshes[0].m_Nodes[n].y >= 20.0 - 1e-9 )
        {
            islandNodes++;
            nanNodes += std::isnan( sol.m_NodeVolts[0][n] ) ? 1 : 0;
        }
        else
        {
            BOOST_CHECK( !std::isnan( sol.m_NodeVolts[0][n] ) );
        }
    }

    BOOST_CHECK_GT( islandNodes, 0 );
    BOOST_CHECK_EQUAL( nanNodes, islandNodes );
}


BOOST_AUTO_TEST_CASE( IterativeMatchesDirect )
{
    PDN_PROBLEM           problem = PDN_TEST::StripProblem();
    std::vector<PDN_MESH> meshes = PDN_TEST::MeshProblem( problem );

    PDN_SOLUTION direct = PdnSolve( problem, meshes, PDN_SOLVER_OPTIONS() );

    PDN_SOLVER_OPTIONS iterativeOpts;
    iterativeOpts.m_DirectLimit = 0;
    PDN_SOLUTION iterative = PdnSolve( problem, meshes, iterativeOpts );

    BOOST_REQUIRE( iterative.m_Errors.empty() );
    BOOST_CHECK_CLOSE( sinkDrop( problem, iterative ), sinkDrop( problem, direct ), 0.1 );
}


BOOST_AUTO_TEST_CASE( IterativeSolveChecksCancelWhileIterating )
{
    // The iterative path is the one big boards take; it must poll for cancel as it iterates,
    // not only around one blocking solve call.
    PDN_PROBLEM           problem = PDN_TEST::StripProblem();
    std::vector<PDN_MESH> meshes = PDN_TEST::MeshProblem( problem, 0.25 );

    int  directCalls = 0;
    auto countDirect = [&]() { ++directCalls; return false; };
    PdnSolve( problem, meshes, PDN_SOLVER_OPTIONS(), countDirect );

    PDN_SOLVER_OPTIONS iterativeOpts;
    iterativeOpts.m_DirectLimit = 0;
    int          iterativeCalls = 0;
    auto         countIterative = [&]() { ++iterativeCalls; return false; };
    PDN_SOLUTION full = PdnSolve( problem, meshes, iterativeOpts, countIterative );

    BOOST_REQUIRE( full.m_Errors.empty() );
    BOOST_TEST_MESSAGE( "cancel polls: direct " << directCalls << ", iterative " << iterativeCalls );
    BOOST_CHECK_GT( iterativeCalls, directCalls + 3 );

    // Cancelling part-way through the iterations stops the solve
    const int stopAt = directCalls + 2;
    int       calls = 0;
    PDN_SOLUTION stopped = PdnSolve( problem, meshes, iterativeOpts, [&]() { return ++calls >= stopAt; } );

    BOOST_CHECK( stopped.m_Cancelled );
    BOOST_CHECK_EQUAL( calls, stopAt );
}


BOOST_AUTO_TEST_CASE( SolveCancel )
{
    PDN_PROBLEM           problem = PDN_TEST::StripProblem();
    std::vector<PDN_MESH> meshes = PDN_TEST::MeshProblem( problem );
    PDN_SOLUTION          sol = PdnSolve( problem, meshes, PDN_SOLVER_OPTIONS(), []() { return true; } );

    BOOST_CHECK( sol.m_Cancelled );
}


BOOST_AUTO_TEST_SUITE_END()
