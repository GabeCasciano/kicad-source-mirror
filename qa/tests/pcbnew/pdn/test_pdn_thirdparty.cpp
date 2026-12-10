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
 * @file test_pdn_thirdparty.cpp
 * kicad-custom PDN IR drop: the vendored Eigen (sparse LDLT) and CDT (constrained Delaunay
 * with Ruppert refinement) work as the engine uses them.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <cmath>

#include <Eigen/SparseCholesky>
#include <Eigen/SparseCore>
#include <Eigen/OrderingMethods>

#include <CDT.h>


BOOST_AUTO_TEST_SUITE( PdnThirdParty )


BOOST_AUTO_TEST_CASE( EigenLdltSolvesSpd )
{
    using SPMAT = Eigen::SparseMatrix<double>;

    std::vector<Eigen::Triplet<double>> trips = {
        { 0, 0, 4.0 }, { 0, 1, -1.0 }, { 1, 0, -1.0 }, { 1, 1, 4.0 },
        { 1, 2, -1.0 }, { 2, 1, -1.0 }, { 2, 2, 4.0 }
    };

    SPMAT k( 3, 3 );
    k.setFromTriplets( trips.begin(), trips.end() );

    Eigen::VectorXd expected( 3 );
    expected << 1.0, 2.0, 3.0;
    Eigen::VectorXd b = k * expected;

    Eigen::SimplicialLDLT<SPMAT, Eigen::Lower, Eigen::AMDOrdering<int>> ldlt;
    ldlt.compute( k );
    BOOST_REQUIRE( ldlt.info() == Eigen::Success );

    Eigen::VectorXd x = ldlt.solve( b );
    BOOST_REQUIRE( ldlt.info() == Eigen::Success );

    for( int i = 0; i < 3; ++i )
        BOOST_CHECK_SMALL( x[i] - expected[i], 1e-12 );
}


BOOST_AUTO_TEST_CASE( CdtRefinesSquareWithHole )
{
    // 10x10 square with a centred 2x2 hole
    std::vector<CDT::V2d<double>> pts = {
        { 0, 0 }, { 10, 0 }, { 10, 10 }, { 0, 10 },
        { 4, 4 }, { 6, 4 }, { 6, 6 }, { 4, 6 }
    };
    std::vector<CDT::Edge> edges = {
        { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 },
        { 4, 5 }, { 5, 6 }, { 6, 7 }, { 7, 4 }
    };

    CDT::Triangulation<double> cdt;
    cdt.insertVertices( pts );
    cdt.insertEdges( edges );

    CDT::TriIndUSet toErase = cdt.collectOuterTrianglesAndHoles();
    cdt.refineTriangles( CDT::VertInd( 10000 ), CDT::RefinementCriterion::SmallestAngle,
                         CDT::degToRad( 20.0 ), &toErase );
    cdt.finalizeTriangulation( toErase );

    BOOST_REQUIRE( !cdt.triangles.empty() );

    double total = 0.0;

    for( const CDT::Triangle& t : cdt.triangles )
    {
        const CDT::V2d<double>& a = cdt.vertices[t.vertices[0]];
        const CDT::V2d<double>& b = cdt.vertices[t.vertices[1]];
        const CDT::V2d<double>& c = cdt.vertices[t.vertices[2]];

        double area = 0.5 * std::abs( ( b.x - a.x ) * ( c.y - a.y ) - ( c.x - a.x ) * ( b.y - a.y ) );
        total += area;

        BOOST_CHECK_GE( CDT::smallestAngle( a, b, c ), CDT::degToRad( 20.0 ) - 1e-6 );

        double cx = ( a.x + b.x + c.x ) / 3.0;
        double cy = ( a.y + b.y + c.y ) / 3.0;
        BOOST_CHECK_MESSAGE( !( cx > 4.0 && cx < 6.0 && cy > 4.0 && cy < 6.0 ),
                             "triangle centroid inside the hole" );
    }

    BOOST_CHECK_CLOSE_FRACTION( total, 96.0, 1e-9 / 96.0 );
}


BOOST_AUTO_TEST_SUITE_END()
