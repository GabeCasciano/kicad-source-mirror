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

#ifndef PNS_FRAME_H
#define PNS_FRAME_H

#include <map>
#include <memory>

#include <geometry/eda_angle.h>
#include <math/vector2d.h>

class SHAPE;
class SHAPE_ARC;
class SHAPE_LINE_CHAIN;

namespace PNS
{

/**
 * The router's working frame for a rotated grid.
 *
 * The router (PNS) only knows horizontal, vertical and 45 degree directions.  To route square to
 * a grid that is rotated by an angle about the grid origin, board geometry is turned by -angle
 * about that origin on its way into the router ("frame" coordinates) and by +angle on its way
 * back out ("board" coordinates).  The router itself is untouched.
 *
 * Rotating integer nanometre coordinates there and back can be off by 1 nm, and the router joins
 * items only at exactly equal points, so every board point converted into the frame is
 * remembered: converting that same frame point back returns the original board point exactly.
 *
 * With no rotation the frame is the identity and every conversion returns its input unchanged.
 */
class FRAME
{
public:
    FRAME() = default;

    /// Set the frame: geometry is turned by -aRotation about aPivot on the way in.
    void Set( const EDA_ANGLE& aRotation, const VECTOR2I& aPivot );

    bool IsIdentity() const { return m_identity; }
    const EDA_ANGLE& Rotation() const { return m_rotation; }
    const VECTOR2I& Pivot() const { return m_pivot; }

    /// True if this frame would convert points the same way as one set with these parameters.
    bool Matches( const EDA_ANGLE& aRotation, const VECTOR2I& aPivot ) const;

    /// Number of remembered point pairs (to cap memory in very long sessions).
    size_t SnapBackSize() const { return m_snapBack.size(); }

    /// Forget the remembered point pairs.  Set() does this when the frame changes; keep them
    /// across world re-syncs so committed tracks re-enter the frame exactly where they were.
    void ClearSnapBack()
    {
        m_snapBack.clear();
        m_snapForward.clear();
    }

    /**
     * Points (absolute positions).  Both directions remember the pair they produce, so any point
     * converted one way and back returns exactly: an existing track end stays an existing track
     * end, and a route continued from where the router left off starts exactly there.
     */
    VECTOR2I ToFrame( const VECTOR2I& aBoardPoint ) const;
    VECTOR2I ToBoard( const VECTOR2I& aFramePoint ) const;
    VECTOR2D ToFrame( const VECTOR2D& aBoardPoint ) const;  ///< no rounding, nothing remembered
    VECTOR2D ToBoard( const VECTOR2D& aFramePoint ) const;  ///< no rounding

    // Vectors (offsets, directions): rotated only
    VECTOR2I VectorToFrame( const VECTOR2I& aVector ) const;
    VECTOR2I VectorToBoard( const VECTOR2I& aVector ) const;

    // Angles (e.g. pad orientation)
    EDA_ANGLE AngleToFrame( const EDA_ANGLE& aAngle ) const { return aAngle - m_rotation; }
    EDA_ANGLE AngleToBoard( const EDA_ANGLE& aAngle ) const { return aAngle + m_rotation; }

    /**
     * A copy of a shape in the other frame (caller owns it).  Rectangles become polygons:
     * SHAPE_RECT can only represent axis-aligned rectangles.
     */
    SHAPE* ShapeToFrame( const SHAPE* aShape ) const;
    SHAPE* ShapeToBoard( const SHAPE* aShape ) const;

    SHAPE_ARC        ArcToBoard( const SHAPE_ARC& aArc ) const;
    SHAPE_LINE_CHAIN ChainToBoard( const SHAPE_LINE_CHAIN& aChain ) const;

private:
    VECTOR2D rotate( const VECTOR2D& aVector, double aSin ) const;
    SHAPE*   convertShape( const SHAPE* aShape, const EDA_ANGLE& aAngle ) const;

    EDA_ANGLE m_rotation = ANGLE_0;
    VECTOR2I  m_pivot;
    bool      m_identity = true;
    double    m_cos = 1.0;
    double    m_sin = 0.0;

    /// frame point -> board point, and the reverse; filled by both conversions.  (std::map:
    /// KiCad deliberately deletes std::hash<VECTOR2I>.)
    mutable std::map<VECTOR2I, VECTOR2I> m_snapBack;
    mutable std::map<VECTOR2I, VECTOR2I> m_snapForward;

    void remember( const VECTOR2I& aBoardPoint, const VECTOR2I& aFramePoint ) const
    {
        m_snapBack.emplace( aFramePoint, aBoardPoint );       // first pair wins
        m_snapForward.emplace( aBoardPoint, aFramePoint );
    }
};

} // namespace PNS

#endif // PNS_FRAME_H
