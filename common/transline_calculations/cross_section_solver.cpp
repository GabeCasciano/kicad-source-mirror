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

#include <transline_calculations/cross_section_solver.h>
#include <transline_calculations/units.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>


namespace TC = TRANSLINE_CALCULATIONS;


namespace
{

/// A mesh line position with the cell size wanted around it
struct MESH_KEY
{
    double Pos;
    double Size;
};


/**
 * Mesh lines through every key position, graded geometrically (ratio aGrowth, at most aMaxCell)
 * from each key's local cell size towards the middle of the interval between keys.
 */
std::vector<double> buildMeshLines( std::vector<MESH_KEY> aKeys, double aGrowth, double aMaxCell )
{
    std::sort( aKeys.begin(), aKeys.end(),
               []( const MESH_KEY& a, const MESH_KEY& b )
               {
                   return a.Pos < b.Pos;
               } );

    // Merge keys closer than a fraction of their cell size, keeping the finer size
    std::vector<MESH_KEY> keys;

    for( const MESH_KEY& key : aKeys )
    {
        if( !keys.empty() && key.Pos - keys.back().Pos < 0.05 * std::min( key.Size, keys.back().Size ) )
            keys.back().Size = std::min( keys.back().Size, key.Size );
        else
            keys.push_back( key );
    }

    std::vector<double> lines;

    for( size_t k = 0; k < keys.size(); ++k )
    {
        lines.push_back( keys[k].Pos );

        if( k + 1 == keys.size() )
            break;

        const double length = keys[k + 1].Pos - keys[k].Pos;
        double       sizeLeft = std::min( keys[k].Size, aMaxCell );
        double       sizeRight = std::min( keys[k + 1].Size, aMaxCell );
        double       sumLeft = 0.0;
        double       sumRight = 0.0;

        std::vector<double> left, right;

        while( sumLeft + sumRight + std::min( sizeLeft, sizeRight ) < length )
        {
            if( sumLeft <= sumRight )
            {
                left.push_back( sizeLeft );
                sumLeft += sizeLeft;
                sizeLeft = std::min( sizeLeft * aGrowth, aMaxCell );
            }
            else
            {
                right.push_back( sizeRight );
                sumRight += sizeRight;
                sizeRight = std::min( sizeRight * aGrowth, aMaxCell );
            }
        }

        // Stretch the cells to fill the interval exactly (the last cell left a gap smaller
        // than the next cell size)
        const double total = sumLeft + sumRight;

        if( total <= 0.0 )
            continue;

        const double scale = length / total;
        double       pos = keys[k].Pos;

        right.insert( right.end(), left.rbegin(), left.rend() );

        // The last cell ends on the next key, which the next pass adds
        for( auto it = right.rbegin(); it != right.rend(); ++it )
        {
            pos += *it * scale;

            if( keys[k + 1].Pos - pos > 1e-6 * length )
                lines.push_back( pos );
        }
    }

    return lines;
}


/// Rectilinear mesh, potentials on the nodes, permittivities on the cells
class CROSS_SECTION_MESH
{
public:
    CROSS_SECTION_MESH( const TRANSLINE_CROSS_SECTION& aSection, TRANSLINE_MODE aMode,
                        double aCellsPerFeature );

    bool IsValid() const { return m_valid; }

    /// Capacitance per length of the half cross-section's trace, in units of eps0
    double SolveCharge( bool aVacuum ) const;

private:
    double halfWidthAt( double aY ) const;
    bool   isInTrace( double aX, double aY, double aTol ) const;
    bool   isInCoat( double aX, double aY ) const;
    double permittivityAt( double aX, double aY ) const;

    const TRANSLINE_CROSS_SECTION& m_s;
    TRANSLINE_MODE                 m_mode;
    bool                           m_valid = false;

    double m_traceCentre = 0.0; ///< x of the trace centre line in the half cross-section
    double m_w1 = 0.0;          ///< base width
    double m_w2 = 0.0;          ///< top width
    double m_t = 0.0;           ///< thickness
    bool   m_coated = false;
    double m_coatBetween = 0.0;
    double m_innerEdge = 0.0;   ///< x of the base edge facing the pair's symmetry plane

    std::vector<double> m_x;
    std::vector<double> m_y;
    std::vector<char>   m_isTrace; ///< per node
    std::vector<char>   m_isFixed; ///< per node: trace, plane or Dirichlet boundary
};


CROSS_SECTION_MESH::CROSS_SECTION_MESH( const TRANSLINE_CROSS_SECTION& aSection,
                                        TRANSLINE_MODE aMode, double aCellsPerFeature ) :
        m_s( aSection ),
        m_mode( aMode )
{
    const TRANSLINE_CROSS_SECTION& s = m_s;
    const bool                     pair = aMode != TRANSLINE_MODE::SINGLE;

    m_t = std::max( 0.0, s.Thickness );
    m_w1 = s.WidthBase;
    m_w2 = m_t > 0.0 ? s.WidthTop : s.WidthBase;

    if( !( m_w1 > 0.0 ) || !( m_w2 > 0.0 ) || !std::isfinite( m_w1 ) || !std::isfinite( m_w2 )
        || !std::isfinite( m_t ) )
    {
        return;
    }

    if( pair && !( s.Gap > 0.0 && std::isfinite( s.Gap ) ) )
        return;

    if( !s.PlaneBelow && !s.PlaneAbove )
        return;

    double depthBelow = 0.0;
    double heightAbove = 0.0;

    for( const auto& layers : { &s.Below, &s.Above } )
    {
        for( const TRANSLINE_CROSS_SECTION::DIELECTRIC& d : *layers )
        {
            if( !( d.Thickness > 0.0 ) || !std::isfinite( d.Thickness ) || !( d.EpsilonR >= 1.0 )
                || !std::isfinite( d.EpsilonR ) )
            {
                return;
            }
        }
    }

    for( const TRANSLINE_CROSS_SECTION::DIELECTRIC& d : s.Below )
        depthBelow += d.Thickness;

    for( const TRANSLINE_CROSS_SECTION::DIELECTRIC& d : s.Above )
        heightAbove += d.Thickness;

    if( ( s.PlaneBelow && !( depthBelow > 0.0 ) ) || ( s.PlaneAbove && !( heightAbove > 0.0 ) ) )
        return;

    if( !( s.FillEpsilonR >= 1.0 ) )
        return;

    m_coated = s.Above.empty() && !s.PlaneAbove && s.CoatEpsilonR > 1.0
               && ( s.CoatOverSubstrate > 0.0 || s.CoatOverTrace > 0.0
                    || ( pair && s.CoatBetweenTraces > 0.0 ) );
    m_coatBetween = s.CoatBetweenTraces >= 0.0 ? s.CoatBetweenTraces : s.CoatOverSubstrate;

    // Distance from the trace to its nearest reference plane sets the scale of the field
    double hRef = std::numeric_limits<double>::infinity();

    if( s.PlaneBelow )
        hRef = std::min( hRef, depthBelow );

    if( s.PlaneAbove )
        hRef = std::min( hRef, heightAbove );

    // Half cross-section: x = 0 is the symmetry plane (the trace centre line for a single
    // trace, the middle of the gap for a pair)
    m_traceCentre = pair ? 0.5 * s.Gap + 0.5 * m_w1 : 0.0;
    m_innerEdge = m_traceCentre - 0.5 * m_w1;
    const double outerEdge = m_traceCentre + 0.5 * std::max( m_w1, m_w2 );

    // Smallest feature sets the fine cell size
    double feature = std::min( { m_w1, m_w2, hRef } );

    if( m_t > 0.0 )
        feature = std::min( feature, m_t );

    if( pair )
        feature = std::min( feature, s.Gap );

    if( m_coated )
    {
        for( double c : { s.CoatOverSubstrate, s.CoatOverTrace, pair ? m_coatBetween : 0.0 } )
        {
            if( c > 0.0 )
                feature = std::min( feature, c );
        }
    }

    const double scale = std::max( { m_w1, hRef, pair ? s.Gap : 0.0 } );
    const double fine = std::max( feature / aCellsPerFeature, scale / 400.0 );
    const double growth = 1.2;

    // Charge piles up at the trace corners (singular field): refine there
    const double cornerFine = fine / 8.0;

    // Extent: a plane on each side confines the field (it decays as exp( -pi x / b )); a single
    // plane leaves an open region that is truncated far away
    const bool   stripline = s.PlaneBelow && s.PlaneAbove;
    const double span = stripline ? depthBelow + m_t + heightAbove : hRef;
    const double openExtent = 60.0 * hRef + 10.0 * outerEdge;
    const double sideExtent = stripline ? 10.0 * span : openExtent;
    const double maxCell = std::max( openExtent, sideExtent ) / 8.0;

    const double yBottom = s.PlaneBelow ? -depthBelow : -depthBelow - openExtent;
    const double yTop = s.PlaneAbove ? m_t + heightAbove : m_t + heightAbove + openExtent;
    const double xRight = outerEdge + sideExtent;

    // Cell size grows with the distance from the trace
    const double traceLeft = pair ? m_innerEdge : 0.0;

    auto keySizeX = [&]( double x )
    {
        const double d = x < traceLeft ? traceLeft - x : ( x > outerEdge ? x - outerEdge : 0.0 );
        return fine + ( growth - 1.0 ) * d;
    };

    auto keySizeY = [&]( double y )
    {
        const double d = y < 0.0 ? -y : ( y > m_t ? y - m_t : 0.0 );
        return fine + ( growth - 1.0 ) * d;
    };

    std::vector<MESH_KEY> xKeys, yKeys;

    auto addX = [&]( double x, double size )
    {
        if( x >= 0.0 && x <= xRight )
            xKeys.push_back( { x, std::min( size, keySizeX( x ) ) } );
    };

    auto addY = [&]( double y, double size )
    {
        if( y >= yBottom && y <= yTop )
            yKeys.push_back( { y, std::min( size, keySizeY( y ) ) } );
    };

    addX( 0.0, maxCell );
    xKeys.push_back( { xRight, maxCell } );

    for( double halfW : { 0.5 * m_w1, 0.5 * m_w2 } )
    {
        addX( m_traceCentre - halfW, cornerFine );
        addX( m_traceCentre + halfW, cornerFine );

        if( m_coated && s.CoatOverTrace > 0.0 )
        {
            addX( m_traceCentre - halfW - s.CoatOverTrace, maxCell );
            addX( m_traceCentre + halfW + s.CoatOverTrace, maxCell );
        }
    }

    yKeys.push_back( { yBottom, s.PlaneBelow ? keySizeY( yBottom ) : maxCell } );
    yKeys.push_back( { yTop, s.PlaneAbove ? keySizeY( yTop ) : maxCell } );
    addY( 0.0, cornerFine );
    addY( m_t, cornerFine );

    double y = 0.0;

    for( const TRANSLINE_CROSS_SECTION::DIELECTRIC& d : s.Below )
    {
        y -= d.Thickness;
        addY( y, maxCell );
    }

    y = m_t;

    for( const TRANSLINE_CROSS_SECTION::DIELECTRIC& d : s.Above )
    {
        y += d.Thickness;
        addY( y, maxCell );
    }

    if( m_coated )
    {
        addY( s.CoatOverSubstrate, maxCell );
        addY( m_t + s.CoatOverTrace, maxCell );

        if( pair )
            addY( m_coatBetween, maxCell );
    }

    m_x = buildMeshLines( xKeys, growth, maxCell );
    m_y = buildMeshLines( yKeys, growth, maxCell );

    const size_t nx = m_x.size();
    const size_t ny = m_y.size();

    if( nx < 3 || ny < 3 )
        return;

    m_isTrace.assign( nx * ny, 0 );
    m_isFixed.assign( nx * ny, 0 );

    const double tol = 1e-6 * fine;
    bool         anyTrace = false;

    for( size_t i = 0; i < nx; ++i )
    {
        for( size_t j = 0; j < ny; ++j )
        {
            const size_t n = i * ny + j;

            if( isInTrace( m_x[i], m_y[j], tol ) )
            {
                m_isTrace[n] = 1;
                m_isFixed[n] = 1;
                anyTrace = true;
            }
            else if( j == 0 || j == ny - 1 )
            {
                // Reference planes, or far boundaries of an open region held at 0 V
                m_isFixed[n] = 1;
            }
            else if( i == 0 && aMode == TRANSLINE_MODE::ODD )
            {
                // The symmetry plane of an odd-mode pair is at 0 V
                m_isFixed[n] = 1;
            }
        }
    }

    m_valid = anyTrace;
}


double CROSS_SECTION_MESH::halfWidthAt( double aY ) const
{
    if( m_t <= 0.0 )
        return 0.5 * m_w1;

    const double f = std::clamp( aY / m_t, 0.0, 1.0 );
    return 0.5 * ( m_w1 + ( m_w2 - m_w1 ) * f );
}


bool CROSS_SECTION_MESH::isInTrace( double aX, double aY, double aTol ) const
{
    if( aY < -aTol || aY > m_t + aTol )
        return false;

    return std::abs( aX - m_traceCentre ) <= halfWidthAt( aY ) + aTol;
}


bool CROSS_SECTION_MESH::isInCoat( double aX, double aY ) const
{
    // Layer on the dielectric surface, thicker or thinner between the traces of a pair
    const bool   between = m_mode != TRANSLINE_MODE::SINGLE && aX < m_innerEdge;
    const double surface = between ? m_coatBetween : m_s.CoatOverSubstrate;

    if( aY >= 0.0 && aY <= surface )
        return true;

    // Conformal layer on the trace top and sides
    const double c2 = m_s.CoatOverTrace;

    if( c2 <= 0.0 || aY < 0.0 || aY > m_t + c2 )
        return false;

    return std::abs( aX - m_traceCentre ) <= halfWidthAt( aY ) + c2;
}


double CROSS_SECTION_MESH::permittivityAt( double aX, double aY ) const
{
    if( aY < 0.0 )
    {
        double y = 0.0;

        for( const TRANSLINE_CROSS_SECTION::DIELECTRIC& d : m_s.Below )
        {
            y -= d.Thickness;

            if( aY >= y )
                return d.EpsilonR;
        }

        return 1.0;
    }

    if( aY > m_t || m_coated )
    {
        if( m_coated && isInCoat( aX, aY ) )
            return m_s.CoatEpsilonR;

        if( aY <= m_t )
            return m_s.FillEpsilonR;

        double y = m_t;

        for( const TRANSLINE_CROSS_SECTION::DIELECTRIC& d : m_s.Above )
        {
            y += d.Thickness;

            if( aY <= y )
                return d.EpsilonR;
        }

        return 1.0;
    }

    return m_s.FillEpsilonR;
}


double CROSS_SECTION_MESH::SolveCharge( bool aVacuum ) const
{
    const size_t nx = m_x.size();
    const size_t ny = m_y.size();
    const size_t nodes = nx * ny;

    // Cell permittivities
    std::vector<double> eps( ( nx - 1 ) * ( ny - 1 ), 1.0 );

    if( !aVacuum )
    {
        for( size_t i = 0; i + 1 < nx; ++i )
        {
            for( size_t j = 0; j + 1 < ny; ++j )
            {
                eps[i * ( ny - 1 ) + j] = permittivityAt( 0.5 * ( m_x[i] + m_x[i + 1] ),
                                                          0.5 * ( m_y[j] + m_y[j + 1] ) );
            }
        }
    }

    auto cellEps = [&]( long i, long j ) -> double
    {
        if( i < 0 || j < 0 || i + 1 >= (long) nx || j + 1 >= (long) ny )
            return 0.0;

        return eps[i * ( ny - 1 ) + j];
    };

    // Box-integration coupling of each node to its east (i+1) and north (j+1) neighbour
    std::vector<double> cEast( nodes, 0.0 );
    std::vector<double> cNorth( nodes, 0.0 );

    for( size_t i = 0; i < nx; ++i )
    {
        for( size_t j = 0; j < ny; ++j )
        {
            const size_t n = i * ny + j;
            const long   li = (long) i;
            const long   lj = (long) j;

            if( i + 1 < nx )
            {
                const double dyN = j + 1 < ny ? m_y[j + 1] - m_y[j] : 0.0;
                const double dyS = j > 0 ? m_y[j] - m_y[j - 1] : 0.0;
                cEast[n] = ( cellEps( li, lj ) * dyN + cellEps( li, lj - 1 ) * dyS )
                           / ( 2.0 * ( m_x[i + 1] - m_x[i] ) );
            }

            if( j + 1 < ny )
            {
                const double dxE = i + 1 < nx ? m_x[i + 1] - m_x[i] : 0.0;
                const double dxW = i > 0 ? m_x[i] - m_x[i - 1] : 0.0;
                cNorth[n] = ( cellEps( li, lj ) * dxE + cellEps( li - 1, lj ) * dxW )
                            / ( 2.0 * ( m_y[j + 1] - m_y[j] ) );
            }
        }
    }

    // Linear system over all nodes; fixed nodes are identity rows and their couplings move
    // to the right-hand side, which keeps the matrix symmetric positive definite
    std::vector<double> diag( nodes, 1.0 );
    std::vector<double> offE( nodes, 0.0 ); // A( n, n + ny )
    std::vector<double> offN( nodes, 0.0 ); // A( n, n + 1 )
    std::vector<double> rhs( nodes, 0.0 );
    std::vector<double> v( nodes, 0.0 );

    auto fixedValue = [&]( size_t n )
    {
        return m_isTrace[n] ? 1.0 : 0.0;
    };

    for( size_t n = 0; n < nodes; ++n )
    {
        if( m_isFixed[n] )
        {
            v[n] = fixedValue( n );
            rhs[n] = v[n];
        }
        else
        {
            diag[n] = 0.0;
        }
    }

    auto couple = [&]( size_t a, size_t b, double c, std::vector<double>& off )
    {
        if( c == 0.0 )
            return;

        if( !m_isFixed[a] )
            diag[a] += c;

        if( !m_isFixed[b] )
            diag[b] += c;

        if( !m_isFixed[a] && !m_isFixed[b] )
            off[a] = -c;
        else if( !m_isFixed[a] )
            rhs[a] += c * fixedValue( b );
        else if( !m_isFixed[b] )
            rhs[b] += c * fixedValue( a );
    };

    for( size_t i = 0; i < nx; ++i )
    {
        for( size_t j = 0; j < ny; ++j )
        {
            const size_t n = i * ny + j;

            if( i + 1 < nx )
                couple( n, n + ny, cEast[n], offE );

            if( j + 1 < ny )
                couple( n, n + 1, cNorth[n], offN );
        }
    }

    // Incomplete Cholesky IC(0) of the 5-point matrix, in its diagonal form (D-ILU)
    std::vector<double> d( nodes );

    for( size_t n = 0; n < nodes; ++n )
    {
        double dn = diag[n];

        if( n >= 1 && offN[n - 1] != 0.0 )
            dn -= offN[n - 1] * offN[n - 1] / d[n - 1];

        if( n >= ny && offE[n - ny] != 0.0 )
            dn -= offE[n - ny] * offE[n - ny] / d[n - ny];

        d[n] = dn > 0.0 ? dn : diag[n];
    }

    auto multiply = [&]( const std::vector<double>& aIn, std::vector<double>& aOut )
    {
        for( size_t n = 0; n < nodes; ++n )
        {
            double sum = diag[n] * aIn[n];

            if( n + 1 < nodes )
                sum += offN[n] * aIn[n + 1];

            if( n >= 1 )
                sum += offN[n - 1] * aIn[n - 1];

            if( n + ny < nodes )
                sum += offE[n] * aIn[n + ny];

            if( n >= ny )
                sum += offE[n - ny] * aIn[n - ny];

            aOut[n] = sum;
        }
    };

    auto precondition = [&]( const std::vector<double>& aIn, std::vector<double>& aOut )
    {
        for( size_t n = 0; n < nodes; ++n )
        {
            double sum = aIn[n];

            if( n >= 1 )
                sum -= offN[n - 1] * aOut[n - 1];

            if( n >= ny )
                sum -= offE[n - ny] * aOut[n - ny];

            aOut[n] = sum / d[n];
        }

        for( size_t n = nodes; n-- > 0; )
        {
            double sum = 0.0;

            if( n + 1 < nodes )
                sum += offN[n] * aOut[n + 1];

            if( n + ny < nodes )
                sum += offE[n] * aOut[n + ny];

            aOut[n] -= sum / d[n];
        }
    };

    // Preconditioned conjugate gradients
    std::vector<double> r( nodes ), z( nodes ), p( nodes ), q( nodes );

    multiply( v, q );

    double rhsNorm = 0.0;

    for( size_t n = 0; n < nodes; ++n )
    {
        r[n] = rhs[n] - q[n];
        rhsNorm += rhs[n] * rhs[n];
    }

    precondition( r, z );
    p = z;

    double rz = 0.0;

    for( size_t n = 0; n < nodes; ++n )
        rz += r[n] * z[n];

    const double tolerance = 1e-24 * rhsNorm;

    for( int iter = 0; iter < 20000; ++iter )
    {
        double rr = 0.0;

        for( size_t n = 0; n < nodes; ++n )
            rr += r[n] * r[n];

        if( rr <= tolerance )
            break;

        multiply( p, q );

        double pq = 0.0;

        for( size_t n = 0; n < nodes; ++n )
            pq += p[n] * q[n];

        if( pq <= 0.0 )
            break;

        const double alpha = rz / pq;

        for( size_t n = 0; n < nodes; ++n )
        {
            v[n] += alpha * p[n];
            r[n] -= alpha * q[n];
        }

        precondition( r, z );

        double rzNew = 0.0;

        for( size_t n = 0; n < nodes; ++n )
            rzNew += r[n] * z[n];

        const double beta = rzNew / rz;
        rz = rzNew;

        for( size_t n = 0; n < nodes; ++n )
            p[n] = z[n] + beta * p[n];
    }

    // Charge on the trace = flux leaving it through every coupling to a non-trace node
    double charge = 0.0;

    for( size_t i = 0; i < nx; ++i )
    {
        for( size_t j = 0; j < ny; ++j )
        {
            const size_t n = i * ny + j;

            if( i + 1 < nx && m_isTrace[n] != m_isTrace[n + ny] )
                charge += cEast[n] * std::abs( v[n] - v[n + ny] );

            if( j + 1 < ny && m_isTrace[n] != m_isTrace[n + 1] )
                charge += cNorth[n] * std::abs( v[n] - v[n + 1] );
        }
    }

    return charge;
}

} // namespace


TRANSLINE_FIELD_RESULT TRANSLINE_FIELD_SOLVER::Solve( const TRANSLINE_CROSS_SECTION& aSection,
                                                      TRANSLINE_MODE                 aMode ) const
{
    TRANSLINE_FIELD_RESULT result;

    CROSS_SECTION_MESH mesh( aSection, aMode, m_cellsPerFeature );

    if( !mesh.IsValid() )
        return result;

    // Both solves give the charge of the half cross-section's trace in units of eps0 (V = 1)
    double charge = mesh.SolveCharge( false );
    double charge0 = mesh.SolveCharge( true );

    if( !( charge > 0.0 ) || !( charge0 > 0.0 ) )
        return result;

    // A single trace is split by the symmetry plane: the half mesh holds half its charge
    if( aMode == TRANSLINE_MODE::SINGLE )
    {
        charge *= 2.0;
        charge0 *= 2.0;
    }

    const double eps0 = 1.0 / ( TC::C0 * TC::ZF0 );

    result.Capacitance = charge * eps0;
    result.Inductance = 1.0 / ( TC::C0 * TC::C0 * charge0 * eps0 );
    result.EpsilonEff = charge / charge0;
    result.Z0 = TC::ZF0 / std::sqrt( charge * charge0 );
    result.Valid = std::isfinite( result.Z0 ) && result.Z0 > 0.0;

    return result;
}
