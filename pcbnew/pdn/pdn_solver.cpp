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

#include <pdn/pdn_solver.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>

#include <wx/intl.h>

// Built with EIGEN_MPL2_ONLY (see pcbnew/CMakeLists.txt)
#include <Eigen/IterativeLinearSolvers>
#include <Eigen/OrderingMethods>
#include <Eigen/SparseCholesky>
#include <Eigen/SparseCore>


namespace
{

constexpr double NaN = std::numeric_limits<double>::quiet_NaN();


class UNION_FIND
{
public:
    explicit UNION_FIND( size_t aCount ) : m_parent( aCount )
    {
        std::iota( m_parent.begin(), m_parent.end(), 0 );
    }

    int Find( int aItem )
    {
        while( m_parent[aItem] != aItem )
        {
            m_parent[aItem] = m_parent[m_parent[aItem]];
            aItem = m_parent[aItem];
        }

        return aItem;
    }

    void Unite( int aA, int aB )
    {
        aA = Find( aA );
        aB = Find( aB );

        if( aA != aB )
            m_parent[std::max( aA, aB )] = std::min( aA, aB );
    }

private:
    std::vector<int> m_parent;
};


/// One conductance between two unknowns (i != j)
struct STAMP
{
    int    i;
    int    j;
    double g;
};

} // namespace


/// The iterative solve polls for cancel this often
constexpr int CANCEL_POLL_ITERATIONS = 4;


PDN_SOLUTION PdnSolve( const PDN_PROBLEM& aProblem, const std::vector<PDN_MESH>& aMeshes,
                       const PDN_SOLVER_OPTIONS& aOptions, const std::function<bool()>& aCancelled )
{
    PDN_SOLUTION sol;

    auto cancelled = [&]() -> bool
    {
        if( aCancelled && aCancelled() )
        {
            sol.m_Cancelled = true;
            return true;
        }

        return false;
    };

    const size_t layerCount = std::min( aProblem.m_Layers.size(), aMeshes.size() );

    sol.m_NodeVolts.resize( layerCount );
    sol.m_TriJ.resize( layerCount );

    for( size_t l = 0; l < layerCount; ++l )
    {
        sol.m_NodeVolts[l].assign( aMeshes[l].m_Nodes.size(), NaN );
        sol.m_TriJ[l].assign( aMeshes[l].m_Tris.size(), NaN );
    }

    sol.m_BarrelAmps.assign( aProblem.m_Barrels.size(), 0.0 );
    sol.m_SourceAmps.assign( aProblem.m_Sources.size(), 0.0 );
    sol.m_SinkConnected.assign( aProblem.m_Sinks.size(), true );
    sol.m_SinkTerminalVolts.resize( aProblem.m_Sinks.size() );

    for( size_t k = 0; k < aProblem.m_Sinks.size(); ++k )
        sol.m_SinkTerminalVolts[k].assign( aProblem.m_Sinks[k].m_Terminals.size(), NaN );

    if( cancelled() )
        return sol;

    // Elements: every mesh node, then every anchor id
    std::vector<size_t> nodeOffset( layerCount + 1, 0 );

    for( size_t l = 0; l < layerCount; ++l )
        nodeOffset[l + 1] = nodeOffset[l] + aMeshes[l].m_Nodes.size();

    std::map<int, int> anchorElem;

    auto anchorElement = [&]( int aId ) -> int
    {
        auto it = anchorElem.find( aId );

        if( it != anchorElem.end() )
            return it->second;

        int elem = (int) ( nodeOffset[layerCount] + anchorElem.size() );
        anchorElem.emplace( aId, elem );
        return elem;
    };

    for( const PDN_LAYER_GEOMETRY& layer : aProblem.m_Layers )
    {
        for( const PDN_ANCHOR& anchor : layer.m_Anchors )
            anchorElement( anchor.m_Id );
    }

    for( const PDN_BARREL& barrel : aProblem.m_Barrels )
    {
        anchorElement( barrel.m_AnchorA );
        anchorElement( barrel.m_AnchorB );
    }

    auto addTerminalAnchors = [&]( const std::vector<PDN_TERMINAL>& aTerminals )
    {
        for( const PDN_TERMINAL& terminal : aTerminals )
        {
            for( int id : terminal.m_Anchors )
                anchorElement( id );
        }
    };

    for( const PDN_SOURCE& source : aProblem.m_Sources )
        addTerminalAnchors( source.m_Terminals );

    for( const PDN_SINK& sink : aProblem.m_Sinks )
        addTerminalAnchors( sink.m_Terminals );

    for( size_t l = 0; l < layerCount; ++l )
    {
        for( int id : aMeshes[l].m_NodeAnchor )
        {
            if( id >= 0 )
                anchorElement( id );
        }
    }

    const size_t elementCount = nodeOffset[layerCount] + anchorElem.size();
    UNION_FIND   merge( elementCount );

    // Nodes inside an anchor, anchors that overlap, and the anchors of one terminal are one unknown
    for( size_t l = 0; l < layerCount; ++l )
    {
        const PDN_MESH& mesh = aMeshes[l];

        for( size_t n = 0; n < mesh.m_NodeAnchor.size(); ++n )
        {
            if( mesh.m_NodeAnchor[n] >= 0 )
                merge.Unite( (int) ( nodeOffset[l] + n ), anchorElement( mesh.m_NodeAnchor[n] ) );
        }

        for( const auto& [a, b] : mesh.m_AnchorLinks )
            merge.Unite( anchorElement( a ), anchorElement( b ) );
    }

    auto tieTerminals = [&]( const std::vector<PDN_TERMINAL>& aTerminals )
    {
        for( const PDN_TERMINAL& terminal : aTerminals )
        {
            for( size_t a = 1; a < terminal.m_Anchors.size(); ++a )
                merge.Unite( anchorElement( terminal.m_Anchors[0] ), anchorElement( terminal.m_Anchors[a] ) );
        }
    };

    for( const PDN_SOURCE& source : aProblem.m_Sources )
        tieTerminals( source.m_Terminals );

    for( const PDN_SINK& sink : aProblem.m_Sinks )
        tieTerminals( sink.m_Terminals );

    // Unknowns
    std::vector<int> unknownOfRoot( elementCount, -1 );
    std::vector<int> unknownOf( elementCount, -1 );
    int              unknownCount = 0;

    for( size_t e = 0; e < elementCount; ++e )
    {
        int root = merge.Find( (int) e );

        if( unknownOfRoot[root] < 0 )
            unknownOfRoot[root] = unknownCount++;

        unknownOf[e] = unknownOfRoot[root];
    }

    auto terminalUnknown = [&]( const PDN_TERMINAL& aTerminal ) -> int
    {
        return aTerminal.m_Anchors.empty() ? -1 : unknownOf[anchorElement( aTerminal.m_Anchors[0] )];
    };

    if( cancelled() )
        return sol;

    // Conductances: cotangent weights of each P1 triangle, and the barrels
    std::vector<STAMP> stamps;
    UNION_FIND         islands( std::max( unknownCount, 1 ) );

    for( size_t l = 0; l < layerCount; ++l )
    {
        const PDN_MESH& mesh = aMeshes[l];
        const double    g = aProblem.m_Layers[l].m_ThicknessMm * 1e-3 / aProblem.m_ResistivityOhmM;

        stamps.reserve( stamps.size() + mesh.m_Tris.size() * 3 );

        for( const std::array<int, 3>& tri : mesh.m_Tris )
        {
            int u[3];

            for( int k = 0; k < 3; ++k )
                u[k] = unknownOf[nodeOffset[l] + tri[k]];

            islands.Unite( u[0], u[1] );
            islands.Unite( u[1], u[2] );

            for( int k = 0; k < 3; ++k )
            {
                // Edge (i, j) opposite vertex k
                const int i = ( k + 1 ) % 3;
                const int j = ( k + 2 ) % 3;

                if( u[i] == u[j] )
                    continue;

                const VECTOR2D e1 = mesh.m_Nodes[tri[i]] - mesh.m_Nodes[tri[k]];
                const VECTOR2D e2 = mesh.m_Nodes[tri[j]] - mesh.m_Nodes[tri[k]];
                const double   cross = std::abs( e1.Cross( e2 ) );

                if( cross <= 0.0 )
                    continue;

                stamps.push_back( { u[i], u[j], 0.5 * g * e1.Dot( e2 ) / cross } );
            }
        }
    }

    for( const PDN_BARREL& barrel : aProblem.m_Barrels )
    {
        const int a = unknownOf[anchorElement( barrel.m_AnchorA )];
        const int b = unknownOf[anchorElement( barrel.m_AnchorB )];

        if( a != b && barrel.m_ConductanceS > 0.0 )
        {
            stamps.push_back( { a, b, barrel.m_ConductanceS } );
            islands.Unite( a, b );
        }
    }

    // Fixed voltages (relative to the highest source, so the solve works on the drop itself)
    double vRef = 0.0;

    for( size_t s = 0; s < aProblem.m_Sources.size(); ++s )
        vRef = s == 0 ? aProblem.m_Sources[s].m_Volts : std::max( vRef, aProblem.m_Sources[s].m_Volts );

    std::vector<double> fixed( unknownCount, NaN );
    std::vector<int>    fixedBy( unknownCount, -1 );
    std::vector<bool>   powered( unknownCount, false );

    for( size_t s = 0; s < aProblem.m_Sources.size(); ++s )
    {
        const PDN_SOURCE& source = aProblem.m_Sources[s];

        for( const PDN_TERMINAL& terminal : source.m_Terminals )
        {
            const int u = terminalUnknown( terminal );

            if( u < 0 )
                continue;

            if( fixedBy[u] < 0 )
            {
                fixed[u] = source.m_Volts - vRef;
                fixedBy[u] = (int) s;
            }
            else if( aProblem.m_Sources[fixedBy[u]].m_Volts != source.m_Volts )
            {
                sol.m_Errors.push_back( wxString::Format( _( "%s and %s are connected but set to different "
                                                             "voltages" ),
                                                          aProblem.m_Sources[fixedBy[u]].m_Label,
                                                          source.m_Label ) );
            }
        }
    }

    for( int u = 0; u < unknownCount; ++u )
    {
        if( fixedBy[u] >= 0 )
            powered[islands.Find( u )] = true;
    }

    auto isPowered = [&]( int aU ) -> bool
    {
        return aU >= 0 && powered[islands.Find( aU )];
    };

    // Sink currents
    std::vector<double> drawn( unknownCount, 0.0 );
    double              totalDrawn = 0.0;

    for( size_t k = 0; k < aProblem.m_Sinks.size(); ++k )
    {
        const PDN_SINK& sink = aProblem.m_Sinks[k];
        const size_t    n = sink.m_Terminals.size();
        bool            connected = n > 0;

        for( const PDN_TERMINAL& terminal : sink.m_Terminals )
        {
            const int u = terminalUnknown( terminal );

            if( !isPowered( u ) )
            {
                connected = false;
                continue;
            }

            drawn[u] += sink.m_Amps / n;
            totalDrawn += sink.m_Amps / n;
        }

        sol.m_SinkConnected[k] = connected;

        if( !connected )
        {
            sol.m_Errors.push_back( wxString::Format( _( "%s is not connected to a source" ), sink.m_Label ) );
        }
    }

    if( cancelled() )
        return sol;

    // Reduced system over the free unknowns of powered islands
    std::vector<int> freeIndex( unknownCount, -1 );
    int              freeCount = 0;

    for( int u = 0; u < unknownCount; ++u )
    {
        if( fixedBy[u] < 0 && isPowered( u ) )
            freeIndex[u] = freeCount++;
    }

    sol.m_Unknowns = (size_t) freeCount;

    std::vector<Eigen::Triplet<double>> triplets;
    Eigen::VectorXd                     rhs = Eigen::VectorXd::Zero( freeCount );

    triplets.reserve( stamps.size() * 4 );

    for( int u = 0; u < unknownCount; ++u )
    {
        if( freeIndex[u] >= 0 )
            rhs[freeIndex[u]] = -drawn[u];
    }

    for( const STAMP& s : stamps )
    {
        const int fi = freeIndex[s.i];
        const int fj = freeIndex[s.j];

        if( fi >= 0 )
            triplets.emplace_back( fi, fi, s.g );

        if( fj >= 0 )
            triplets.emplace_back( fj, fj, s.g );

        if( fi >= 0 && fj >= 0 )
        {
            triplets.emplace_back( fi, fj, -s.g );
            triplets.emplace_back( fj, fi, -s.g );
        }
        else if( fi >= 0 && fixedBy[s.j] >= 0 )
        {
            rhs[fi] += s.g * fixed[s.j];
        }
        else if( fj >= 0 && fixedBy[s.i] >= 0 )
        {
            rhs[fj] += s.g * fixed[s.i];
        }
    }

    Eigen::VectorXd x = Eigen::VectorXd::Zero( freeCount );

    if( freeCount > 0 )
    {
        Eigen::SparseMatrix<double> k( freeCount, freeCount );
        k.setFromTriplets( triplets.begin(), triplets.end() );
        triplets.clear();
        triplets.shrink_to_fit();

        if( cancelled() )
            return sol;

        if( (size_t) freeCount <= aOptions.m_DirectLimit )
        {
            Eigen::SimplicialLDLT<Eigen::SparseMatrix<double>, Eigen::Lower, Eigen::AMDOrdering<int>> ldlt;
            ldlt.compute( k );

            if( cancelled() )
                return sol;

            if( ldlt.info() == Eigen::Success )
                x = ldlt.solve( rhs );

            if( ldlt.info() != Eigen::Success )
            {
                sol.m_Errors.push_back( _( "The solver failed (singular system)" ) );
                return sol;
            }
        }
        else
        {
            // Preconditioned conjugate gradients, written out so that cancel is polled as it
            // iterates: a big board takes thousands of iterations, which Eigen's
            // ConjugateGradient runs as one blocking call.
            Eigen::IncompleteCholesky<double, Eigen::Lower, Eigen::AMDOrdering<int>> ic;
            ic.compute( k );

            if( cancelled() )
                return sol;

            if( ic.info() != Eigen::Success )
            {
                sol.m_Errors.push_back( _( "The solver failed (singular system)" ) );
                return sol;
            }

            const double rhsNorm = rhs.norm();
            const int    maxIterations = std::max( 2000, 20 * (int) std::sqrt( (double) freeCount ) );
            double       residual = 0.0;
            int          iteration = 0;

            if( rhsNorm > 0.0 )
            {
                Eigen::VectorXd r = rhs;
                Eigen::VectorXd z = ic.solve( r );
                Eigen::VectorXd p = z;
                Eigen::VectorXd q( freeCount );
                double          rz = r.dot( z );

                residual = 1.0;

                for( ; iteration < maxIterations; ++iteration )
                {
                    if( iteration % CANCEL_POLL_ITERATIONS == 0 && cancelled() )
                        return sol;

                    q.noalias() = k * p;
                    const double alpha = rz / p.dot( q );
                    x += alpha * p;
                    r -= alpha * q;
                    residual = r.norm() / rhsNorm;

                    if( residual < aOptions.m_IterativeTolerance )
                        break;

                    z = ic.solve( r );
                    const double rzNext = r.dot( z );
                    p = z + ( rzNext / rz ) * p;
                    rz = rzNext;
                }
            }

            if( !( residual < aOptions.m_IterativeTolerance ) && rhsNorm > 0.0 )
            {
                sol.m_Errors.push_back( wxString::Format( _( "The iterative solver did not converge (residual "
                                                             "%g after %d iterations)" ),
                                                          residual, iteration ) );
                return sol;
            }
        }
    }

    if( cancelled() )
        return sol;

    // Post-processing
    std::vector<double> value( unknownCount, NaN );

    for( int u = 0; u < unknownCount; ++u )
    {
        if( fixedBy[u] >= 0 )
            value[u] = fixed[u];
        else if( freeIndex[u] >= 0 )
            value[u] = x[freeIndex[u]];
    }

    // Source currents are the reactions at the fixed unknowns: net outflow plus any sink there
    std::vector<double> outflow( unknownCount, 0.0 );
    double              energy = 0.0;

    for( const STAMP& s : stamps )
    {
        if( std::isnan( value[s.i] ) || std::isnan( value[s.j] ) )
            continue;

        const double dv = value[s.i] - value[s.j];
        outflow[s.i] += s.g * dv;
        outflow[s.j] -= s.g * dv;
        energy += s.g * dv * dv;
    }

    double totalSourced = 0.0;

    for( int u = 0; u < unknownCount; ++u )
    {
        if( fixedBy[u] >= 0 && isPowered( u ) )
        {
            const double amps = outflow[u] + drawn[u];
            sol.m_SourceAmps[fixedBy[u]] += amps;
            totalSourced += amps;
        }
    }

    // Dissipation sum G dV^2 over every conductance, equal to sum(V_s I_s) - sum(V_k I_k) at the
    // solution, without the cancellation of subtracting two powers of the order of watts
    sol.m_LossWatts = energy;
    sol.m_KclResidual = totalDrawn != 0.0 ? std::abs( totalSourced - totalDrawn ) / std::abs( totalDrawn )
                                          : std::abs( totalSourced );

    for( size_t k = 0; k < aProblem.m_Sinks.size(); ++k )
    {
        for( size_t t = 0; t < aProblem.m_Sinks[k].m_Terminals.size(); ++t )
        {
            const int u = terminalUnknown( aProblem.m_Sinks[k].m_Terminals[t] );

            if( u >= 0 && !std::isnan( value[u] ) )
                sol.m_SinkTerminalVolts[k][t] = value[u] + vRef;
        }
    }

    for( size_t b = 0; b < aProblem.m_Barrels.size(); ++b )
    {
        const PDN_BARREL& barrel = aProblem.m_Barrels[b];
        const double      va = value[unknownOf[anchorElement( barrel.m_AnchorA )]];
        const double      vb = value[unknownOf[anchorElement( barrel.m_AnchorB )]];

        if( !std::isnan( va ) && !std::isnan( vb ) )
            sol.m_BarrelAmps[b] = barrel.m_ConductanceS * ( va - vb );
    }

    const double rhoOhmMm = aProblem.m_ResistivityOhmM * 1e3;

    for( size_t l = 0; l < layerCount; ++l )
    {
        const PDN_MESH& mesh = aMeshes[l];

        for( size_t n = 0; n < mesh.m_Nodes.size(); ++n )
        {
            const double v = value[unknownOf[nodeOffset[l] + n]];

            if( !std::isnan( v ) )
                sol.m_NodeVolts[l][n] = v + vRef;
        }

        for( size_t t = 0; t < mesh.m_Tris.size(); ++t )
        {
            const std::array<int, 3>& tri = mesh.m_Tris[t];
            const double              v0 = sol.m_NodeVolts[l][tri[0]];
            const double              v1 = sol.m_NodeVolts[l][tri[1]];
            const double              v2 = sol.m_NodeVolts[l][tri[2]];

            if( std::isnan( v0 ) || std::isnan( v1 ) || std::isnan( v2 ) )
                continue;

            const VECTOR2D& p0 = mesh.m_Nodes[tri[0]];
            const VECTOR2D  d1 = mesh.m_Nodes[tri[1]] - p0;
            const VECTOR2D  d2 = mesh.m_Nodes[tri[2]] - p0;
            const double    twiceArea = d1.Cross( d2 );

            if( twiceArea == 0.0 )
            {
                sol.m_TriJ[l][t] = 0.0;
                continue;
            }

            const double gx = ( ( v1 - v0 ) * d2.y - ( v2 - v0 ) * d1.y ) / twiceArea;
            const double gy = ( ( v2 - v0 ) * d1.x - ( v1 - v0 ) * d2.x ) / twiceArea;

            sol.m_TriJ[l][t] = std::hypot( gx, gy ) / rhoOhmMm;
        }
    }

    return sol;
}
