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

#include "pns_frame.h"

#include <geometry/shape.h>
#include <geometry/shape_arc.h>
#include <geometry/shape_line_chain.h>
#include <geometry/shape_rect.h>
#include <geometry/shape_simple.h>
#include <math/util.h>

namespace PNS
{

void FRAME::Set( const EDA_ANGLE& aRotation, const VECTOR2I& aPivot )
{
    m_rotation = aRotation.Normalized();
    m_pivot = aPivot;
    m_identity = m_rotation.IsZero();
    m_cos = m_rotation.Cos();
    m_sin = m_rotation.Sin();
    ClearSnapBack();
}


bool FRAME::Matches( const EDA_ANGLE& aRotation, const VECTOR2I& aPivot ) const
{
    const EDA_ANGLE rotation = aRotation.Normalized();

    if( rotation.IsZero() && m_identity )
        return true;    // the pivot doesn't matter without a rotation

    return rotation == m_rotation && aPivot == m_pivot;
}


// RotatePoint() convention (positive angles turn counter-clockwise on screen):
//   v' = ( v.x cos + v.y sin, -v.x sin + v.y cos )
// Board -> frame turns by -rotation (pass -m_sin), frame -> board by +rotation (pass m_sin).
VECTOR2D FRAME::rotate( const VECTOR2D& aVector, double aSin ) const
{
    return VECTOR2D( aVector.x * m_cos + aVector.y * aSin, -aVector.x * aSin + aVector.y * m_cos );
}


VECTOR2I FRAME::ToFrame( const VECTOR2I& aBoardPoint ) const
{
    if( m_identity )
        return aBoardPoint;

    if( auto it = m_snapForward.find( aBoardPoint ); it != m_snapForward.end() )
        return it->second;

    const VECTOR2I framePoint =
            KiROUND( VECTOR2D( m_pivot ) + rotate( VECTOR2D( aBoardPoint - m_pivot ), -m_sin ) );

    remember( aBoardPoint, framePoint );
    return framePoint;
}


VECTOR2I FRAME::ToBoard( const VECTOR2I& aFramePoint ) const
{
    if( m_identity )
        return aFramePoint;

    if( auto it = m_snapBack.find( aFramePoint ); it != m_snapBack.end() )
        return it->second;

    const VECTOR2I boardPoint =
            KiROUND( VECTOR2D( m_pivot ) + rotate( VECTOR2D( aFramePoint - m_pivot ), m_sin ) );

    remember( boardPoint, aFramePoint );
    return boardPoint;
}


VECTOR2D FRAME::ToFrame( const VECTOR2D& aBoardPoint ) const
{
    if( m_identity )
        return aBoardPoint;

    return VECTOR2D( m_pivot ) + rotate( aBoardPoint - VECTOR2D( m_pivot ), -m_sin );
}


VECTOR2D FRAME::ToBoard( const VECTOR2D& aFramePoint ) const
{
    if( m_identity )
        return aFramePoint;

    return VECTOR2D( m_pivot ) + rotate( aFramePoint - VECTOR2D( m_pivot ), m_sin );
}


VECTOR2I FRAME::VectorToFrame( const VECTOR2I& aVector ) const
{
    return m_identity ? aVector : KiROUND( rotate( VECTOR2D( aVector ), -m_sin ) );
}


VECTOR2I FRAME::VectorToBoard( const VECTOR2I& aVector ) const
{
    return m_identity ? aVector : KiROUND( rotate( VECTOR2D( aVector ), m_sin ) );
}


SHAPE* FRAME::convertShape( const SHAPE* aShape, const EDA_ANGLE& aAngle ) const
{
    if( !aShape )
        return nullptr;

    SHAPE* shape = nullptr;

    if( m_identity )
        return aShape->Clone();

    if( aShape->Type() == SH_RECT )
    {
        // SHAPE_RECT only represents axis-aligned rectangles (its Rotate() is only right for
        // 90 degree steps), so turn it into a polygon first.
        shape = new SHAPE_SIMPLE( static_cast<const SHAPE_RECT*>( aShape )->Outline() );
    }
    else
    {
        shape = aShape->Clone();
    }

    shape->Rotate( aAngle, m_pivot );
    return shape;
}


SHAPE* FRAME::ShapeToFrame( const SHAPE* aShape ) const
{
    return convertShape( aShape, -m_rotation );
}


SHAPE* FRAME::ShapeToBoard( const SHAPE* aShape ) const
{
    return convertShape( aShape, m_rotation );
}


SHAPE_ARC FRAME::ArcToBoard( const SHAPE_ARC& aArc ) const
{
    if( m_identity )
        return aArc;

    return SHAPE_ARC( ToBoard( aArc.GetP0() ), ToBoard( aArc.GetArcMid() ), ToBoard( aArc.GetP1() ),
                      aArc.GetWidth() );
}


SHAPE_LINE_CHAIN FRAME::ChainToBoard( const SHAPE_LINE_CHAIN& aChain ) const
{
    SHAPE_LINE_CHAIN chain( aChain );

    if( !m_identity )
        chain.Rotate( m_rotation, m_pivot );

    return chain;
}

} // namespace PNS
