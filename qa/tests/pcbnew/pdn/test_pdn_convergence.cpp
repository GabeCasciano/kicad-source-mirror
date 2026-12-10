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
 * @file test_pdn_convergence.cpp
 * kicad-custom PDN IR drop: mesh convergence against analytic values, independence of the
 * minimum angle, a real plane with holes, real zone fills, and the demo board.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>

#include <wx/utils.h>

#include <board.h>
#include <footprint.h>
#include <project.h>
#include <project/project_file.h>
#include <settings/settings_manager.h>
#include <zone.h>
#include <pcbnew_utils/board_file_utils.h>
#include <pcbnew_utils/board_test_utils.h>

#include <pdn/pdn_analysis.h>
#include <pdn/pdn_mesher.h>
#include <pdn/pdn_solver.h>

#include "pdn_test_utils.h"


namespace
{

constexpr double ANNULUS_EXACT = 0.180093e-3;           // ohm: rho ln(10) / (2 pi t)
constexpr double R_SQUARE = 1.72e-8 / 35e-6;            // ohm per square


/// The single sink's drop over its current, after meshing at aMaxEdgeMm
double solveResistance( const PDN_PROBLEM& aProblem, double aMaxEdgeMm, double aMinAngleDeg = 20.0 )
{
    const auto            start = std::chrono::steady_clock::now();
    std::vector<PDN_MESH> meshes = PDN_TEST::MeshProblem( aProblem, aMaxEdgeMm, aMinAngleDeg );
    PDN_SOLUTION          sol = PdnSolve( aProblem, meshes, PDN_SOLVER_OPTIONS() );
    const double          seconds = std::chrono::duration<double>( std::chrono::steady_clock::now() - start ).count();

    BOOST_REQUIRE( sol.m_Errors.empty() );

    const double r = ( aProblem.m_Sources[0].m_Volts - sol.m_SinkTerminalVolts[0][0] ) / aProblem.m_Sinks[0].m_Amps;

    BOOST_TEST_MESSAGE( "h = " << aMaxEdgeMm << " mm, min angle " << aMinAngleDeg << ": R = " << r * 1e3
                               << " mohm, " << sol.m_Unknowns << " unknowns, " << seconds << " s" );
    return r;
}


double worstDrop( const BOARD& aBoard, double aMaxEdgeMm )
{
    PDN_ANALYSIS_SETTINGS settings = PDN_TEST::PlaneSettings( aBoard );
    settings.m_MeshMaxEdgeMm = aMaxEdgeMm;

    PDN_RESULT result = PdnRun( aBoard, settings );

    for( const wxString& error : result.m_Errors )
        BOOST_TEST_MESSAGE( "error: " << error );

    BOOST_REQUIRE( result.m_Errors.empty() );
    BOOST_REQUIRE_EQUAL( result.m_Sinks.size(), 3u );
    BOOST_CHECK_LT( result.m_KclResidual, 1e-9 );

    double worst = 0.0;

    for( const PDN_SINK_RESULT& sink : result.m_Sinks )
    {
        BOOST_REQUIRE( sink.m_Connected );
        worst = std::max( worst, sink.m_DropVolts );
    }

    BOOST_TEST_MESSAGE( "plane h = " << aMaxEdgeMm << " mm: worst drop " << worst * 1e3 << " mV, "
                                     << result.m_Unknowns << " unknowns, " << result.m_Seconds << " s" );
    return worst;
}

} // namespace


BOOST_AUTO_TEST_SUITE( PdnConvergence )


BOOST_AUTO_TEST_CASE( AnnulusConverges )
{
    const PDN_PROBLEM problem = PDN_TEST::AnnulusProblem();
    const double      r1 = solveResistance( problem, 1.0 );
    const double      r05 = solveResistance( problem, 0.5 );
    const double      r025 = solveResistance( problem, 0.25 );

    const double e1 = std::abs( r1 - ANNULUS_EXACT ) / ANNULUS_EXACT;
    const double e05 = std::abs( r05 - ANNULUS_EXACT ) / ANNULUS_EXACT;
    const double e025 = std::abs( r025 - ANNULUS_EXACT ) / ANNULUS_EXACT;
    const double order = std::log2( ( r05 - r1 ) / ( r025 - r05 ) );

    BOOST_TEST_MESSAGE( "annulus errors " << e1 * 100 << "%, " << e05 * 100 << "%, " << e025 * 100
                                          << "%; observed order " << order );
    BOOST_CHECK_LT( e05, e1 );
    BOOST_CHECK_LT( e025, e05 );
    BOOST_CHECK_LT( e025, 0.005 );
    BOOST_CHECK_GE( order, 1.5 );
}


BOOST_AUTO_TEST_CASE( LBendConverges )
{
    const PDN_PROBLEM problem = PDN_TEST::LBendProblem();
    const double      c1 = solveResistance( problem, 1.0 ) / R_SQUARE - 8.0;
    const double      c05 = solveResistance( problem, 0.5 ) / R_SQUARE - 8.0;
    const double      c025 = solveResistance( problem, 0.25 ) / R_SQUARE - 8.0;

    BOOST_TEST_MESSAGE( "L bend corner " << c1 << ", " << c05 << ", " << c025 << " squares" );
    BOOST_CHECK_LT( std::abs( c025 - c05 ), std::abs( c05 - c1 ) );
    BOOST_CHECK_SMALL( c025 - 0.559, 0.015 );
}


BOOST_AUTO_TEST_CASE( MinAngleIndependence )
{
    const PDN_PROBLEM problem = PDN_TEST::AnnulusProblem();
    const double      r15 = solveResistance( problem, 0.5, 15.0 );
    const double      r20 = solveResistance( problem, 0.5, 20.0 );
    const double      r28 = solveResistance( problem, 0.5, 28.0 );

    BOOST_CHECK_CLOSE( r15, r20, 0.5 );
    BOOST_CHECK_CLOSE( r28, r20, 0.5 );
    BOOST_CHECK_CLOSE( r15, r28, 0.5 );
}


BOOST_AUTO_TEST_CASE( PlaneWithHolesConverges )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakePlaneBoard();

    const double d1 = worstDrop( *board, 1.0 );
    const double d05 = worstDrop( *board, 0.5 );
    const double d025 = worstDrop( *board, 0.25 );

    BOOST_CHECK_LT( std::abs( d025 - d05 ), 0.01 * d025 );
    BOOST_CHECK_GE( std::abs( d05 - d1 ), std::abs( d025 - d05 ) );
}


BOOST_AUTO_TEST_CASE( RealFillsMeshWithoutFailure )
{
    SETTINGS_MANAGER       settingsManager;
    std::unique_ptr<BOARD> board;
    KI_TEST::LoadBoard( settingsManager, wxS( "bad_triangulation_case" ), board );
    BOOST_REQUIRE( board );

    PDN_MESH_OPTIONS options;
    options.m_MaxEdgeMm = 1.0;
    int meshed = 0;

    for( const ZONE* zone : board->Zones() )
    {
        for( PCB_LAYER_ID layer : zone->GetLayerSet().CuStack() )
        {
            if( !zone->HasFilledPolysForLayer( layer ) )
                continue;

            SHAPE_POLY_SET fill = *zone->GetFilledPolysList( layer );

            if( fill.OutlineCount() == 0 )
                continue;

            fill.Unfracture();

            PDN_LAYER_GEOMETRY geometry;
            geometry.m_Layer = layer;
            geometry.m_Copper = fill;

            const auto start = std::chrono::steady_clock::now();
            PDN_MESH   mesh;
            BOOST_CHECK_NO_THROW( mesh = PdnMeshLayer( geometry, options ) );
            const double seconds = std::chrono::duration<double>( std::chrono::steady_clock::now() - start ).count();

            BOOST_CHECK_MESSAGE( mesh.m_Error.IsEmpty(), "mesh error: " << mesh.m_Error );

            double triArea = 0.0;

            for( const auto& tri : mesh.m_Tris )
            {
                const VECTOR2D& a = mesh.m_Nodes[tri[0]];
                const VECTOR2D& b = mesh.m_Nodes[tri[1]];
                const VECTOR2D& c = mesh.m_Nodes[tri[2]];
                triArea += 0.5 * std::abs( ( b - a ).Cross( c - a ) );
            }

            const double fillArea = fill.Area() / 1e12;

            BOOST_TEST_MESSAGE( "zone " << zone->GetNetname() << " on " << LayerName( layer ) << ": "
                                        << mesh.m_Nodes.size() << " nodes, " << mesh.m_Tris.size()
                                        << " triangles, " << seconds << " s, area " << triArea << " / "
                                        << fillArea << " mm2"
                                        << ( mesh.m_FullyRefined ? "" : " (not fully refined)" ) );
            BOOST_CHECK_CLOSE( triArea, fillArea, 0.1 );
            ++meshed;
        }
    }

    BOOST_CHECK_GT( meshed, 0 );
}


// Writes qa/data/pcbnew/pdn/pdn_demo.* (new UUIDs every time).  Boost runs a disabled case when
// its suite is named, so it also needs KICAD_PDN_WRITE_DEMO=1:
//   KICAD_PDN_WRITE_DEMO=1 qa_pcbnew -t PdnConvergence/PdnWriteDemoBoard
BOOST_AUTO_TEST_CASE( PdnWriteDemoBoard, *boost::unit_test::disabled() )
{
    namespace fs = std::filesystem;

    if( !wxGetEnv( wxS( "KICAD_PDN_WRITE_DEMO" ), nullptr ) )
    {
        BOOST_TEST_MESSAGE( "KICAD_PDN_WRITE_DEMO is not set: not writing the demo board" );
        return;
    }

    std::unique_ptr<BOARD> board = PDN_TEST::MakePlaneBoard();
    const fs::path         dir = fs::path( KI_TEST::GetPcbnewTestDataDir() ) / "pdn";
    const fs::path         pcbPath = dir / "pdn_demo.kicad_pcb";
    const fs::path         proPath = dir / "pdn_demo.kicad_pro";

    fs::create_directories( dir );

    {
        std::ofstream proFile( proPath );
        proFile << R"({ "meta": { "filename": "pdn_demo.kicad_pro", "version": 3 } })";
    }

    SETTINGS_MANAGER settingsManager;
    BOOST_REQUIRE( settingsManager.LoadProject( wxString( proPath.string() ) ) );
    settingsManager.Prj().GetProjectFile().m_PdnSettings.m_Analyses = { PDN_TEST::PlaneSettings( *board ) };
    BOOST_REQUIRE( settingsManager.SaveProject() );

    KI_TEST::DumpBoardToFile( *board, pcbPath.string() );
    BOOST_TEST_MESSAGE( "wrote " << pcbPath.string() << " and " << proPath.string() );
}


BOOST_AUTO_TEST_SUITE_END()
