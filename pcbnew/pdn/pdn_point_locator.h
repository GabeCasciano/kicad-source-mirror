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
 * @file pdn_point_locator.h
 * kicad-custom PDN IR drop: even-odd point location in a (simplified, unfractured) polygon set.
 * Edges are bucketed into horizontal bands, so a query walks one band instead of every edge of
 * a zone fill.
 */

#ifndef PDN_POINT_LOCATOR_H
#define PDN_POINT_LOCATOR_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

#include <geometry/shape_poly_set.h>
#include <math/vector2d.h>


class PDN_POINT_LOCATOR
{
public:
    explicit PDN_POINT_LOCATOR( const SHAPE_POLY_SET& aPoly )
    {
        for( int o = 0; o < aPoly.OutlineCount(); ++o )
        {
            for( int h = 0; h <= aPoly.HoleCount( o ); ++h )
            {
                const SHAPE_LINE_CHAIN& chain = h == 0 ? aPoly.COutline( o ) : aPoly.CHole( o, h - 1 );
                const int               n = chain.PointCount();

                for( int i = 0; i < n; ++i )
                {
                    const VECTOR2I& a = chain.CPoint( i );
                    const VECTOR2I& b = chain.CPoint( ( i + 1 ) % n );

                    m_y0 = std::min( m_y0, (int64_t) a.y );
                    m_y1 = std::max( m_y1, (int64_t) a.y );

                    if( a.y != b.y )
                        m_edges.push_back( { a, b } );
                }
            }
        }

        if( m_edges.empty() )
            return;

        const size_t bands = std::clamp<size_t>( (size_t) std::sqrt( (double) m_edges.size() ), 1, 4096 );
        m_bandHeight = std::max<int64_t>( 1, ( m_y1 - m_y0 ) / (int64_t) bands + 1 );
        m_bands.resize( bands );

        for( size_t e = 0; e < m_edges.size(); ++e )
        {
            const auto& [a, b] = m_edges[e];
            const size_t first = band( std::min( a.y, b.y ) );
            const size_t last = band( std::max( a.y, b.y ) );

            for( size_t k = first; k <= last; ++k )
                m_bands[k].push_back( e );
        }
    }

    /// aP in IU; points exactly on an edge may go either way
    bool Contains( const VECTOR2D& aP ) const
    {
        if( m_bands.empty() || aP.y < (double) m_y0 || aP.y > (double) m_y1 )
            return false;

        bool inside = false;

        for( size_t e : m_bands[band( aP.y )] )
        {
            const auto& [a, b] = m_edges[e];

            if( ( a.y > aP.y ) == ( b.y > aP.y ) )
                continue;

            const double x = a.x + ( aP.y - a.y ) * double( b.x - a.x ) / double( b.y - a.y );

            if( aP.x < x )
                inside = !inside;
        }

        return inside;
    }

    bool Contains( const VECTOR2I& aP ) const { return Contains( VECTOR2D( aP.x, aP.y ) ); }

private:
    size_t band( double aY ) const
    {
        const double k = std::floor( ( aY - (double) m_y0 ) / (double) m_bandHeight );
        return (size_t) std::clamp( k, 0.0, (double) ( m_bands.size() - 1 ) );
    }

    std::vector<std::pair<VECTOR2I, VECTOR2I>> m_edges;
    std::vector<std::vector<size_t>>           m_bands;
    int64_t                                    m_y0 = std::numeric_limits<int64_t>::max();
    int64_t                                    m_y1 = std::numeric_limits<int64_t>::min();
    int64_t                                    m_bandHeight = 1;
};

#endif // PDN_POINT_LOCATOR_H
