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

#include <pdn/pdn_field.h>

#include <algorithm>
#include <cmath>
#include <limits>


namespace
{

/// Viridis at t = 0, 0.1, ..., 1
constexpr std::array<std::array<uint8_t, 3>, 11> VIRIDIS = { {
        { 0x44, 0x01, 0x54 }, { 0x48, 0x25, 0x76 }, { 0x41, 0x44, 0x87 }, { 0x35, 0x60, 0x8D },
        { 0x2A, 0x78, 0x8E }, { 0x21, 0x90, 0x8C }, { 0x22, 0xA8, 0x84 }, { 0x43, 0xBF, 0x71 },
        { 0x7A, 0xD1, 0x51 }, { 0xBB, 0xDF, 0x27 }, { 0xFD, 0xE7, 0x25 } } };

constexpr double BARY_TOL = 1e-9;


/// Barycentric coordinates of aP in triangle (aA, aB, aC); false if degenerate
bool barycentric( const VECTOR2D& aP, const VECTOR2D& aA, const VECTOR2D& aB, const VECTOR2D& aC, double aOut[3] )
{
    const double det = ( aB - aA ).Cross( aC - aA );

    if( det == 0.0 )
        return false;

    aOut[1] = ( aP - aA ).Cross( aC - aA ) / det;
    aOut[2] = ( aB - aA ).Cross( aP - aA ) / det;
    aOut[0] = 1.0 - aOut[1] - aOut[2];
    return true;
}

} // namespace


std::array<uint8_t, 3> PdnColormap( double aT )
{
    if( !( aT > 0.0 ) )
        return VIRIDIS.front();

    if( aT >= 1.0 )
        return VIRIDIS.back();

    const double x = aT * ( VIRIDIS.size() - 1 );
    const size_t k = std::min( (size_t) x, VIRIDIS.size() - 2 );
    const double f = x - k;

    std::array<uint8_t, 3> rgb;

    for( int c = 0; c < 3; ++c )
        rgb[c] = (uint8_t) std::lround( VIRIDIS[k][c] + f * ( VIRIDIS[k + 1][c] - VIRIDIS[k][c] ) );

    return rgb;
}


/// Uniform buckets over the layer's bounding box; each holds the triangles whose bbox meets it
struct PDN_FIELD::GRID
{
    VECTOR2D                      m_Origin;
    double                        m_Cell = 1.0;
    int                           m_Nx = 0;
    int                           m_Ny = 0;
    std::vector<std::vector<int>> m_Cells;

    explicit GRID( const PDN_MESH& aMesh )
    {
        if( aMesh.m_Nodes.empty() || aMesh.m_Tris.empty() )
            return;

        VECTOR2D lo = aMesh.m_Nodes.front();
        VECTOR2D hi = lo;

        for( const VECTOR2D& p : aMesh.m_Nodes )
        {
            lo.x = std::min( lo.x, p.x );
            lo.y = std::min( lo.y, p.y );
            hi.x = std::max( hi.x, p.x );
            hi.y = std::max( hi.y, p.y );
        }

        const double w = std::max( hi.x - lo.x, 1e-6 );
        const double h = std::max( hi.y - lo.y, 1e-6 );

        m_Origin = lo;
        m_Cell = std::sqrt( w * h / std::max<double>( 1.0, aMesh.m_Tris.size() / 2.0 ) );
        m_Nx = std::clamp( (int) std::ceil( w / m_Cell ), 1, 4096 );
        m_Ny = std::clamp( (int) std::ceil( h / m_Cell ), 1, 4096 );
        m_Cell = std::max( w / m_Nx, h / m_Ny );
        m_Cells.resize( (size_t) m_Nx * m_Ny );

        for( int t = 0; t < (int) aMesh.m_Tris.size(); ++t )
        {
            const auto&     tri = aMesh.m_Tris[t];
            const VECTOR2D& a = aMesh.m_Nodes[tri[0]];
            const VECTOR2D& b = aMesh.m_Nodes[tri[1]];
            const VECTOR2D& c = aMesh.m_Nodes[tri[2]];

            const int x0 = cellX( std::min( { a.x, b.x, c.x } ) );
            const int x1 = cellX( std::max( { a.x, b.x, c.x } ) );
            const int y0 = cellY( std::min( { a.y, b.y, c.y } ) );
            const int y1 = cellY( std::max( { a.y, b.y, c.y } ) );

            for( int y = y0; y <= y1; ++y )
            {
                for( int x = x0; x <= x1; ++x )
                    m_Cells[(size_t) y * m_Nx + x].push_back( t );
            }
        }
    }

    int cellX( double aX ) const { return std::clamp( (int) std::floor( ( aX - m_Origin.x ) / m_Cell ), 0, m_Nx - 1 ); }
    int cellY( double aY ) const { return std::clamp( (int) std::floor( ( aY - m_Origin.y ) / m_Cell ), 0, m_Ny - 1 ); }

    bool Covers( const VECTOR2D& aP ) const
    {
        return !m_Cells.empty() && aP.x >= m_Origin.x - BARY_TOL && aP.y >= m_Origin.y - BARY_TOL
               && aP.x <= m_Origin.x + m_Nx * m_Cell + BARY_TOL && aP.y <= m_Origin.y + m_Ny * m_Cell + BARY_TOL;
    }
};


const PDN_FIELD::LAYER* PDN_FIELD::layer( PCB_LAYER_ID aLayer, const GRID** aGrid ) const
{
    for( const LAYER& candidate : m_Layers )
    {
        if( candidate.m_Layer != aLayer )
            continue;

        if( aGrid )
        {
            std::lock_guard<std::mutex> lock( m_gridMutex );
            std::shared_ptr<GRID>&      grid = m_grids[aLayer];

            if( !grid )
                grid = std::make_shared<GRID>( candidate.m_Mesh );

            *aGrid = grid.get();
        }

        return &candidate;
    }

    return nullptr;
}


int PDN_FIELD::triangleAt( const LAYER& aLayer, const GRID& aGrid, const VECTOR2D& aMm, double aBary[3] ) const
{
    if( !aGrid.Covers( aMm ) )
        return -1;

    for( int t : aGrid.m_Cells[(size_t) aGrid.cellY( aMm.y ) * aGrid.m_Nx + aGrid.cellX( aMm.x )] )
    {
        const auto& tri = aLayer.m_Mesh.m_Tris[t];

        if( barycentric( aMm, aLayer.m_Mesh.m_Nodes[tri[0]], aLayer.m_Mesh.m_Nodes[tri[1]],
                         aLayer.m_Mesh.m_Nodes[tri[2]], aBary )
            && aBary[0] >= -BARY_TOL && aBary[1] >= -BARY_TOL && aBary[2] >= -BARY_TOL )
        {
            return t;
        }
    }

    return -1;
}


std::optional<double> PDN_FIELD::VoltsAt( PCB_LAYER_ID aLayer, const VECTOR2D& aMm ) const
{
    const GRID*  grid = nullptr;
    const LAYER* l = layer( aLayer, &grid );
    double       bary[3];

    if( !l )
        return std::nullopt;

    const int t = triangleAt( *l, *grid, aMm, bary );

    if( t < 0 || l->m_NodeVolts.size() != l->m_Mesh.m_Nodes.size() )
        return std::nullopt;

    const auto&  tri = l->m_Mesh.m_Tris[t];
    const double v = bary[0] * l->m_NodeVolts[tri[0]] + bary[1] * l->m_NodeVolts[tri[1]]
                     + bary[2] * l->m_NodeVolts[tri[2]];

    if( std::isnan( v ) )
        return std::nullopt;

    return v;
}


std::optional<double> PDN_FIELD::CurrentDensityAt( PCB_LAYER_ID aLayer, const VECTOR2D& aMm ) const
{
    const GRID*  grid = nullptr;
    const LAYER* l = layer( aLayer, &grid );
    double       bary[3];

    if( !l )
        return std::nullopt;

    const int t = triangleAt( *l, *grid, aMm, bary );

    if( t < 0 || t >= (int) l->m_TriJ.size() || std::isnan( l->m_TriJ[t] ) )
        return std::nullopt;

    return l->m_TriJ[t];
}


std::pair<double, double> PDN_FIELD::Range( PDN_QUANTITY aQuantity ) const
{
    double lo = std::numeric_limits<double>::infinity();
    double hi = -std::numeric_limits<double>::infinity();

    for( const LAYER& l : m_Layers )
    {
        const std::vector<double>& values = aQuantity == PDN_QUANTITY::DROP ? l.m_NodeVolts : l.m_TriJ;

        for( double v : values )
        {
            if( std::isnan( v ) )
                continue;

            const double q = aQuantity == PDN_QUANTITY::DROP ? std::abs( m_NominalVolts - v ) : v;
            lo = std::min( lo, q );
            hi = std::max( hi, q );
        }
    }

    if( lo > hi )
        return { 0.0, 0.0 };

    if( aQuantity == PDN_QUANTITY::CURRENT_DENSITY && m_JScaleMax > 0.0 )
        hi = std::max( lo, std::min( hi, m_JScaleMax ) );

    return { lo, hi };
}


PDN_RASTER PDN_FIELD::Rasterise( PCB_LAYER_ID aLayer, PDN_QUANTITY aQuantity, int aMaxPixels ) const
{
    PDN_RASTER   raster;
    const LAYER* l = layer( aLayer, nullptr );

    if( !l || l->m_Mesh.m_Nodes.empty() || aMaxPixels <= 0 )
        return raster;

    const PDN_MESH& mesh = l->m_Mesh;
    VECTOR2D        lo = mesh.m_Nodes.front();
    VECTOR2D        hi = lo;

    for( const VECTOR2D& p : mesh.m_Nodes )
    {
        lo.x = std::min( lo.x, p.x );
        lo.y = std::min( lo.y, p.y );
        hi.x = std::max( hi.x, p.x );
        hi.y = std::max( hi.y, p.y );
    }

    const double w = std::max( hi.x - lo.x, 1e-6 );
    const double h = std::max( hi.y - lo.y, 1e-6 );

    raster.m_MmPerPx = std::max( w, h ) / aMaxPixels;
    raster.m_W = std::max( 1, (int) std::ceil( w / raster.m_MmPerPx - 1e-9 ) );
    raster.m_H = std::max( 1, (int) std::ceil( h / raster.m_MmPerPx - 1e-9 ) );
    raster.m_OriginMm = lo;
    raster.m_Rgb.assign( (size_t) raster.m_W * raster.m_H * 3, 0 );
    raster.m_Alpha.assign( (size_t) raster.m_W * raster.m_H, 0 );

    const auto [vLo, vHi] = Range( aQuantity );
    const double span = vHi - vLo;
    const double px = raster.m_MmPerPx;

    auto colourOf = [&]( double aValue )
    {
        return PdnColormap( span > 0.0 ? ( aValue - vLo ) / span : 0.0 );
    };

    for( size_t t = 0; t < mesh.m_Tris.size(); ++t )
    {
        const auto&     tri = mesh.m_Tris[t];
        const VECTOR2D& a = mesh.m_Nodes[tri[0]];
        const VECTOR2D& b = mesh.m_Nodes[tri[1]];
        const VECTOR2D& c = mesh.m_Nodes[tri[2]];
        double          vals[3] = { 0.0, 0.0, 0.0 };

        if( aQuantity == PDN_QUANTITY::DROP )
        {
            if( l->m_NodeVolts.size() != mesh.m_Nodes.size() )
                continue;

            for( int k = 0; k < 3; ++k )
                vals[k] = std::abs( m_NominalVolts - l->m_NodeVolts[tri[k]] );
        }
        else
        {
            if( t >= l->m_TriJ.size() )
                continue;

            vals[0] = vals[1] = vals[2] = l->m_TriJ[t];
        }

        if( std::isnan( vals[0] ) || std::isnan( vals[1] ) || std::isnan( vals[2] ) )
            continue;

        // Pixels whose centre lies in the triangle, row by row
        const int y0 = std::max( 0, (int) std::floor( ( std::min( { a.y, b.y, c.y } ) - lo.y ) / px - 0.5 ) );
        const int y1 = std::min( raster.m_H - 1, (int) std::ceil( ( std::max( { a.y, b.y, c.y } ) - lo.y ) / px - 0.5 ) );
        const int x0 = std::max( 0, (int) std::floor( ( std::min( { a.x, b.x, c.x } ) - lo.x ) / px - 0.5 ) );
        const int x1 = std::min( raster.m_W - 1, (int) std::ceil( ( std::max( { a.x, b.x, c.x } ) - lo.x ) / px - 0.5 ) );

        for( int y = y0; y <= y1; ++y )
        {
            const double cy = lo.y + ( y + 0.5 ) * px;

            for( int x = x0; x <= x1; ++x )
            {
                const VECTOR2D centre( lo.x + ( x + 0.5 ) * px, cy );
                double         bary[3];

                if( !barycentric( centre, a, b, c, bary ) || bary[0] < -BARY_TOL || bary[1] < -BARY_TOL
                    || bary[2] < -BARY_TOL )
                {
                    continue;
                }

                const double                 value = bary[0] * vals[0] + bary[1] * vals[1] + bary[2] * vals[2];
                const std::array<uint8_t, 3> rgb = colourOf( value );
                const size_t                 i = (size_t) y * raster.m_W + x;

                raster.m_Rgb[3 * i] = rgb[0];
                raster.m_Rgb[3 * i + 1] = rgb[1];
                raster.m_Rgb[3 * i + 2] = rgb[2];
                raster.m_Alpha[i] = 255;
            }
        }
    }

    return raster;
}
