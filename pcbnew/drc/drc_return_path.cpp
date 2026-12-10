/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 3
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

#include <drc/drc_return_path.h>

#include <algorithm>
#include <limits>
#include <numeric>

#include <board.h>
#include <board_connected_item.h>
#include <board_stackup_manager/board_stackup.h>
#include <footprint.h>
#include <impedance/board_impedance.h>
#include <string_utils.h>
#include <zone.h>


namespace RETURN_PATH
{

int DielectricGap( const BOARD_STACKUP& aStackup, PCB_LAYER_ID aSignal, PCB_LAYER_ID aRef )
{
    // The impedance panel's h (kicad-custom feature 2): the two must never disagree.
    return BOARD_IMPEDANCE::DielectricHeight( aStackup, aSignal, aRef );
}


bool IsReferenceZone( const ZONE& aZone, PCB_LAYER_ID aLayer, const wxString& aNetPattern )
{
    if( aZone.GetIsRuleArea() || aZone.IsTeardropArea() || !aZone.IsOnLayer( aLayer ) )
        return false;

    if( aNetPattern.IsEmpty() )
        return true;

    return WildCompareString( aNetPattern, aZone.GetNetname() )
           || WildCompareString( aNetPattern, aZone.GetShortNetname() );
}


REFERENCE_PLANE::REFERENCE_PLANE( const BOARD& aBoard, PCB_LAYER_ID aLayer,
                                  const wxString& aNetPattern ) :
        m_layer( aLayer )
{
    SHAPE_POLY_SET merged;

    auto addZone =
            [&]( const ZONE* aZone )
            {
                if( !IsReferenceZone( *aZone, aLayer, aNetPattern ) )
                    return;

                if( aZone->IsFilled() )
                {
                    if( aZone->HasFilledPolysForLayer( aLayer ) )
                        merged.Append( *aZone->GetFilledPolysList( aLayer ) );
                }
                else if( aZone->Outline() )
                {
                    // Not filled (DRC run without refilling): its outline is the best guess.
                    merged.Append( *aZone->Outline() );
                }
            };

    for( const ZONE* zone : aBoard.Zones() )
        addZone( zone );

    for( const FOOTPRINT* footprint : aBoard.Footprints() )
    {
        for( const ZONE* zone : footprint->Zones() )
            addZone( zone );
    }

    if( merged.IsEmpty() )
        return;

    merged.ClearArcs();
    merged.Simplify();      // unfractures fills, merges zones: outlines with holes

    for( const SHAPE_POLY_SET::POLYGON& poly : merged.CPolygons() )
    {
        if( poly.empty() || poly[0].PointCount() < 3 )
            continue;

        POLY entry;
        entry.m_Outline = { poly[0], poly[0].BBox() };

        for( size_t ii = 1; ii < poly.size(); ++ii )
            entry.m_Holes.push_back( { poly[ii], poly[ii].BBox() } );

        m_polys.push_back( std::move( entry ) );
    }
}


SHAPE_POLY_SET REFERENCE_PLANE::near( const BOX2I& aBox, bool aWithHoles ) const
{
    SHAPE_POLY_SET selected;

    for( const POLY& poly : m_polys )
    {
        if( !poly.m_Outline.m_BBox.Intersects( aBox ) )
            continue;

        SHAPE_POLY_SET::POLYGON polygon;
        polygon.push_back( poly.m_Outline.m_Chain );

        if( aWithHoles )
        {
            for( const CONTOUR& hole : poly.m_Holes )
            {
                if( hole.m_BBox.Intersects( aBox ) )
                    polygon.push_back( hole.m_Chain );
            }
        }

        selected.AddPolygon( polygon );
    }

    if( selected.IsEmpty() )
        return selected;

    SHAPE_POLY_SET clip;
    clip.NewOutline();
    clip.Append( aBox.GetLeft(), aBox.GetTop() );
    clip.Append( aBox.GetRight(), aBox.GetTop() );
    clip.Append( aBox.GetRight(), aBox.GetBottom() );
    clip.Append( aBox.GetLeft(), aBox.GetBottom() );

    selected.BooleanIntersection( clip );
    return selected;
}


SHAPE_POLY_SET REFERENCE_PLANE::FillNear( const BOX2I& aBox ) const
{
    return near( aBox, true );
}


SHAPE_POLY_SET REFERENCE_PLANE::OuterNear( const BOX2I& aBox ) const
{
    return near( aBox, false );
}


namespace
{

/// True if the polygon is a real feature, not a sliver left by arc and corner approximation.
bool isSubstantial( const SHAPE_POLY_SET::POLYGON& aPoly )
{
    if( aPoly.empty() )
        return false;

    BOX2I bbox = aPoly[0].BBox();

    if( bbox.GetWidth() < NOISE_WIDTH || bbox.GetHeight() < NOISE_WIDTH )
        return false;

    // A long thin sliver (e.g. along a diagonal plane edge) has a large bbox; its average width
    // is about 2 * area / perimeter.
    double area = std::abs( aPoly[0].Area() );
    double perimeter = (double) aPoly[0].Length();

    for( size_t ii = 1; ii < aPoly.size(); ++ii )
    {
        area -= std::abs( aPoly[ii].Area() );
        perimeter += (double) aPoly[ii].Length();
    }

    return perimeter > 0.0 && 2.0 * area / perimeter >= NOISE_WIDTH / 2.0;
}


bool hasSubstance( const SHAPE_POLY_SET& aSet )
{
    for( const SHAPE_POLY_SET::POLYGON& poly : aSet.CPolygons() )
    {
        if( isSubstantial( poly ) )
            return true;
    }

    return false;
}

} // namespace


SHAPE_POLY_SET UncoveredRegion( const SHAPE_POLY_SET& aCopper, const SHAPE_POLY_SET& aRequired,
                                const REFERENCE_PLANE& aPlane )
{
    SHAPE_POLY_SET result;

    if( aRequired.IsEmpty() )
        return result;

    BOX2I          box = aRequired.BBox();
    SHAPE_POLY_SET missing = aRequired;

    missing.ClearArcs();
    missing.BooleanSubtract( aPlane.FillNear( box ) );

    if( missing.IsEmpty() )
        return result;

    SHAPE_POLY_SET outer = aPlane.OuterNear( box );
    SHAPE_POLY_SET copper = aCopper;
    copper.ClearArcs();

    for( const SHAPE_POLY_SET::POLYGON& poly : missing.CPolygons() )
    {
        if( !isSubstantial( poly ) )
            continue;

        SHAPE_POLY_SET piece;
        piece.AddPolygon( poly );

        SHAPE_POLY_SET underCopper = piece;
        underCopper.BooleanIntersection( copper );

        bool keep = hasSubstance( underCopper );

        if( !keep )
        {
            // Q5: a void enclosed by the plane that stays inside the margin band is not a gap;
            // an edge or a split of the plane inside the band is.
            SHAPE_POLY_SET outside = piece;
            outside.BooleanSubtract( outer );
            keep = hasSubstance( outside );
        }

        if( keep )
            result.AddPolygon( poly );
    }

    return result;
}


std::vector<std::vector<int>> GroupTouching( const std::vector<SHAPE_POLY_SET>& aRegions )
{
    const int        count = (int) aRegions.size();
    std::vector<int> parent( count );
    std::iota( parent.begin(), parent.end(), 0 );

    auto find =
            [&]( int aIdx )
            {
                while( parent[aIdx] != aIdx )
                {
                    parent[aIdx] = parent[parent[aIdx]];
                    aIdx = parent[aIdx];
                }

                return aIdx;
            };

    std::vector<BOX2I> boxes( count );

    for( int ii = 0; ii < count; ++ii )
    {
        boxes[ii] = aRegions[ii].BBox();
        boxes[ii].Inflate( 1 );
    }

    for( int ii = 0; ii < count; ++ii )
    {
        for( int jj = ii + 1; jj < count; ++jj )
        {
            if( find( ii ) == find( jj ) || !boxes[ii].Intersects( boxes[jj] ) )
                continue;

            SHAPE_POLY_SET grown = aRegions[ii];
            grown.ClearArcs();
            grown.Inflate( 1, CORNER_STRATEGY::CHAMFER_ALL_CORNERS, 1 );

            SHAPE_POLY_SET other = aRegions[jj];
            other.ClearArcs();
            grown.BooleanIntersection( other );

            if( !grown.IsEmpty() )
                parent[find( jj )] = find( ii );
        }
    }

    std::vector<std::vector<int>> groups;
    std::vector<int>              groupOfRoot( count, -1 );

    for( int ii = 0; ii < count; ++ii )
    {
        int root = find( ii );

        if( groupOfRoot[root] < 0 )
        {
            groupOfRoot[root] = (int) groups.size();
            groups.emplace_back();
        }

        groups[groupOfRoot[root]].push_back( ii );
    }

    return groups;
}

namespace
{

/// Calls aFunc for every zone of the board, footprint-owned zones included; stops when it
/// returns true.  Returns that zone, or nullptr.
template <typename FUNC>
const ZONE* findZone( const BOARD& aBoard, FUNC aFunc )
{
    for( const ZONE* zone : aBoard.Zones() )
    {
        if( aFunc( zone ) )
            return zone;
    }

    for( const FOOTPRINT* footprint : aBoard.Footprints() )
    {
        for( const ZONE* zone : footprint->Zones() )
        {
            if( aFunc( zone ) )
                return zone;
        }
    }

    return nullptr;
}

} // namespace


std::vector<PCB_LAYER_ID> ResolveReferences( const BOARD_IMPEDANCE& aImpedance, const BOARD& aBoard,
                                             const BOARD_CONNECTED_ITEM& aItem, PCB_LAYER_ID aSignalLayer,
                                             const LSET& aExplicit )
{
    std::vector<PCB_LAYER_ID> result;

    // 1. the rule's (layer ...)s
    if( ( aExplicit & LSET::AllCuMask() ).any() )
    {
        for( PCB_LAYER_ID layer : LSET( aExplicit & LSET::AllCuMask() ).CuStack() )
        {
            if( layer != aSignalLayer )
                result.push_back( layer );
        }

        return result;
    }

    // 2. the netclass's tuning-profile row for this layer, as the impedance panel reads it
    bool                   fromProfile = false;
    const REFERENCE_LAYERS row = aImpedance.GetReferenceLayers( aItem, aSignalLayer, &fromProfile );

    if( fromProfile )
    {
        for( PCB_LAYER_ID ref : { row.first, row.second } )
        {
            if( IsCopperLayer( ref ) && ref != aSignalLayer
                && std::find( result.begin(), result.end(), ref ) == result.end() )
            {
                result.push_back( ref );
            }
        }

        if( !result.empty() )
            return result;
    }

    // 3. the nearest copper layer above and below with a zone under the item
    LSEQ  stack = LSET( aBoard.GetEnabledLayers() & LSET::AllCuMask() ).CuStack();
    BOX2I itemBox = aItem.GetBoundingBox();
    auto  self = std::find( stack.begin(), stack.end(), aSignalLayer );

    if( self == stack.end() )
        return result;

    auto hasZoneUnder =
            [&]( PCB_LAYER_ID aLayer )
            {
                return findZone( aBoard,
                                 [&]( const ZONE* aZone )
                                 {
                                     return IsReferenceZone( *aZone, aLayer, wxEmptyString )
                                            && aZone->GetBoundingBox().Intersects( itemBox );
                                 } ) != nullptr;
            };

    for( auto up = self; up != stack.begin(); )
    {
        --up;

        if( hasZoneUnder( *up ) )
        {
            result.push_back( *up );
            break;
        }
    }

    for( auto down = self + 1; down != stack.end(); ++down )
    {
        if( hasZoneUnder( *down ) )
        {
            result.push_back( *down );
            break;
        }
    }

    return result;
}


std::vector<PCB_LAYER_ID> ResolveReferences( const BOARD& aBoard, const BOARD_CONNECTED_ITEM& aItem,
                                             PCB_LAYER_ID aSignalLayer, const LSET& aExplicit )
{
    return ResolveReferences( BOARD_IMPEDANCE( aBoard ), aBoard, aItem, aSignalLayer, aExplicit );
}


namespace
{

/// The layer of aRefs with the smallest aHeight( layer ); the first one on a tie.
template <typename HEIGHT>
PCB_LAYER_ID nearest( const std::vector<PCB_LAYER_ID>& aRefs, HEIGHT aHeight )
{
    PCB_LAYER_ID best = UNDEFINED_LAYER;
    int          bestGap = std::numeric_limits<int>::max();

    for( PCB_LAYER_ID ref : aRefs )
    {
        int gap = aHeight( ref );

        if( gap < bestGap )
        {
            best = ref;
            bestGap = gap;
        }
    }

    return best;
}

} // namespace


PCB_LAYER_ID PrimaryReference( const BOARD_IMPEDANCE& aImpedance, PCB_LAYER_ID aSignalLayer,
                               const std::vector<PCB_LAYER_ID>& aRefs )
{
    return nearest( aRefs,
                    [&]( PCB_LAYER_ID aRef )
                    {
                        return aImpedance.GetDielectricHeight( aSignalLayer, aRef );
                    } );
}


PCB_LAYER_ID PrimaryReference( const BOARD_STACKUP& aStackup, PCB_LAYER_ID aSignalLayer,
                               const std::vector<PCB_LAYER_ID>& aRefs )
{
    return nearest( aRefs,
                    [&]( PCB_LAYER_ID aRef )
                    {
                        return DielectricGap( aStackup, aSignalLayer, aRef );
                    } );
}


const ZONE* ReferenceZoneAt( const BOARD& aBoard, PCB_LAYER_ID aLayer, const VECTOR2I& aPos,
                             const wxString& aNetPattern )
{
    // The copper at aPos belongs to the highest-priority zone there (as in the zone filler),
    // whatever its net; it is the reference only if it matches the pattern.
    const ZONE* top = nullptr;

    findZone( aBoard,
              [&]( const ZONE* aZone )
              {
                  if( IsReferenceZone( *aZone, aLayer, wxEmptyString )
                      && ( !top || aZone->GetAssignedPriority() > top->GetAssignedPriority() )
                      && aZone->GetBoundingBox().Contains( aPos )
                      && aZone->Outline()->Contains( aPos ) )
                  {
                      top = aZone;
                  }

                  return false;     // visit every zone
              } );

    return top && IsReferenceZone( *top, aLayer, aNetPattern ) ? top : nullptr;
}

} // namespace RETURN_PATH
